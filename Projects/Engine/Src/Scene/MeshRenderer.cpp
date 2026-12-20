#include "PreCompiled.h"
#include "Scene/MeshRenderer.h"

#include "Core/Console.h"
#include "Core/JobSystem.h"
#include "Graphics/RenderCore.h"
#include "Profiler/Profiler.h"
#include "Render/Renderer.h"
#include "Scene/Components.h"

#include <bit>
#include <mutex>
#include <optional>
#include <unordered_map>

RS_ADD_GLOBAL_CONSOLE_VAR(bool, "r.meshCulling", g_MeshCulling, true, "Frustum culling of meshes on the GPU (MeshCull.rshader). 0: every mesh is drawn.");

namespace RS
{
	namespace
	{
		// The layouts of MeshInstance and MeshBatch in Mesh.rshader and MeshCull.rshader.
		struct GpuMeshInstance
		{
			glm::vec4 world[3];		// The top three rows of the world matrix.
			glm::vec4 color;
			uint32 batch;
			uint32 padding[3];
		};
		static_assert(sizeof(GpuMeshInstance) == 80);

		struct GpuMeshBatch
		{
			glm::vec3 boundsCenter;
			uint32 firstInstance;
			glm::vec3 boundsExtents;
			uint32 indexCount;
		};
		static_assert(sizeof(GpuMeshBatch) == 32);

		constexpr uint32 ArgsStride = 16; // { vertexCountPerInstance, instanceCount, startVertex, startInstance }

		struct MeshBindings : public RHI::ShaderBindings
		{
			RSE_BUFFER_BINDING(positions);
			RSE_BUFFER_BINDING(attributes);
			RSE_BUFFER_BINDING(indices);
			RSE_BUFFER_BINDING(instances);
			RSE_BUFFER_BINDING(visible);
			RSE_TEXTURE_BINDING(albedo);
			RSE_SCALAR_BINDING(glm::mat4, viewProjection);
			RSE_SCALAR_BINDING(glm::vec3, lightDirection);
			RSE_SCALAR_BINDING(float, ambient);
			RSE_SCALAR_BINDING(uint32, vertexOffset);
			RSE_SCALAR_BINDING(uint32, indexOffset);
			RSE_SCALAR_BINDING(uint32, firstInstance);
		};

		struct MeshCullBindings : public RHI::ShaderBindings
		{
			RSE_BUFFER_BINDING(instances);
			RSE_BUFFER_BINDING(batches);
			RSE_BUFFER_RW_BINDING(visible);
			RSE_BUFFER_RW_BINDING(args);
			RSE_SCALAR_BINDING(uint32, instanceCount);
			RSE_SCALAR_BINDING(uint32, cullEnabled);
			RSE_SCALAR_BINDING(glm::vec4, plane0);
			RSE_SCALAR_BINDING(glm::vec4, plane1);
			RSE_SCALAR_BINDING(glm::vec4, plane2);
			RSE_SCALAR_BINDING(glm::vec4, plane3);
			RSE_SCALAR_BINDING(glm::vec4, plane4);
			RSE_SCALAR_BINDING(glm::vec4, plane5);
		};

		// The six planes of the frustum of 'viewProjection' (D3D clip space, 0 <= z <= w), pointing inwards and
		// normalized: left, right, bottom, top, z = 0 and z = w (near and far, swapped with reversed depth).
		std::array<glm::vec4, 6> GetFrustumPlanes(const glm::mat4& m)
		{
			auto row = [&](int i) { return glm::vec4(m[0][i], m[1][i], m[2][i], m[3][i]); };
			std::array<glm::vec4, 6> planes = { row(3) + row(0), row(3) - row(0), row(3) + row(1), row(3) - row(1), row(2), row(3) - row(2) };
			for (glm::vec4& plane : planes)
			{
				const float length = glm::length(glm::vec3(plane));
				if (length > 0.f)
					plane /= length;
			}
			return planes;
		}

		// Transient buffers are reused by the graph's pool when their description matches: sizes grow in powers of two.
		uint64 RoundUpCount(uint64 count) { return std::bit_ceil(std::max<uint64>(count, 64)); }
	}

	// The data the "Mesh Instances" pass uploads, made by Extract.
	struct MeshUploadData
	{
		std::vector<GpuMeshInstance> instances;
		std::vector<GpuMeshBatch> batches;
		std::vector<uint32> args;			// 4 per batch.
		std::array<glm::vec4, 6> planes;
		bool cull = true;
	};

	bool MeshRenderer::Init(Format targetFormat, Format depthFormat)
	{
		RHI::Device* pDevice = RHI::GetDevice();
		RS_ASSERT(pDevice, "MeshRenderer: the RHI device must be created first.");
		if (!pDevice->GetCapabilities().supportsBindlessResources)
		{
			RS_LOG_ERROR("MeshRenderer: the GPU has no bindless support. Meshes will not render.");
			return false;
		}

		RHI::ShaderDesc cullDesc;
		cullDesc.path = "MeshCull.rshader";
		cullDesc.bindings = &RHI::ShaderBindingLayout::Get<MeshCullBindings>();
		cullDesc.isInternalPath = true;
		cullDesc.typeFlags = ShaderTypeFlag::Compute;
		RHI::ComputePipelineDesc cullPipelineDesc;
		cullPipelineDesc.name = "Mesh Culling Pipeline";
		cullPipelineDesc.shader = pDevice->CreateShader(cullDesc);
		if (cullPipelineDesc.shader)
			m_pCullPipeline = pDevice->CreateComputePipeline(cullPipelineDesc);
		if (!m_pCullPipeline)
		{
			RS_LOG_ERROR("MeshRenderer: failed to create the culling pipeline from '{}'. Meshes will not render.", cullDesc.path);
			return false;
		}

		RHI::ShaderDesc shaderDesc;
		shaderDesc.path = "Mesh.rshader";
		shaderDesc.bindings = &RHI::ShaderBindingLayout::Get<MeshBindings>();
		shaderDesc.isInternalPath = true;
		shaderDesc.typeFlags = ShaderTypeFlag::Pixel | ShaderTypeFlag::Vertex;
		RHI::Ref<RHI::Shader> pShader = pDevice->CreateShader(shaderDesc);
		if (!pShader)
		{
			RS_LOG_ERROR("MeshRenderer: failed to compile '{}'. Meshes will not render.", shaderDesc.path);
			m_pCullPipeline.reset();
			return false;
		}

		RHI::GraphicsPipelineDesc pipelineDesc;
		pipelineDesc.name = "Mesh Pipeline";
		pipelineDesc.shader = pShader; // Bindless: no binding layout and no input layout (vertices are fetched).
		pipelineDesc.blendState = RenderCore::BlendDisable;
		pipelineDesc.depthStencilState = RenderCore::DepthStateDisabled;
		// Two sided: model files do not agree on their winding, and planes are seen from both sides.
		pipelineDesc.rasterizerState = RenderCore::RasterizerTwoSided;
		pipelineDesc.renderTargetFormats = { targetFormat };
		m_pPipeline = pDevice->CreateGraphicsPipeline(pipelineDesc);
		if (!m_pPipeline)
		{
			RS_LOG_ERROR("MeshRenderer: failed to create the pipeline. Meshes will not render.");
			m_pCullPipeline.reset();
			return false;
		}

		if (depthFormat != Format::UNKNOWN)
		{
			pipelineDesc.name = "Mesh Pipeline (Depth)";
			pipelineDesc.depthStencilState = RenderCore::DepthStateReadWrite;
			pipelineDesc.depthStencilFormat = depthFormat;
			m_pDepthPipeline = pDevice->CreateGraphicsPipeline(pipelineDesc);
			if (!m_pDepthPipeline)
				RS_LOG_ERROR("MeshRenderer: failed to create the depth tested pipeline. Meshes draw without a depth test.");
		}
		return true;
	}

	void MeshRenderer::Release()
	{
		m_pPipeline.reset();
		m_pDepthPipeline.reset();
		m_pCullPipeline.reset();
	}

	std::shared_ptr<const MeshDrawList> MeshRenderer::Extract(RenderGraph& graph, const Level& level, const glm::mat4& viewProjection,
		const MeshRenderOptions& options)
	{
		RS_PROFILE_SCOPE_G("Renderer", "Extract Meshes", 0);
		auto pList = std::make_shared<MeshDrawList>();
		m_LastMeshCount = 0;
		m_LastBatchCount = 0;
		if (!m_pPipeline)
			return pList;

		Renderer* pRenderer = Renderer::Get();
		MeshRegistry& meshes = pRenderer->GetMeshes();
		TextureCache& textures = pRenderer->GetTextures();
		const ECS::Registry& registry = level.GetRegistry();

		// The meshes, grouped by mesh and texture. Batches make the draw order irrelevant, so the entities come straight
		// from the component pool, in ranges processed in parallel.
		struct Group
		{
			std::shared_ptr<const MeshGpuInfo> pMesh;
			RHI::Ref<RHI::Texture> pTexture;
			uint32 count = 0;
			uint32 firstBatch = 0;
		};
		struct Key
		{
			const MeshGpuInfo* pMesh;
			const RHI::Texture* pTexture;
			bool operator==(const Key&) const = default;
		};
		struct KeyHash
		{
			size_t operator()(const Key& key) const { return std::hash<const void*>()(key.pMesh) * 31 ^ std::hash<const void*>()(key.pTexture); }
		};
		struct Entry
		{
			const glm::mat4* pWorld;
			glm::vec4 color;
			uint32 group;
		};
		constexpr uint32 NoGroup = ~0u;
		static const glm::mat4 s_Identity(1.f);

#if RS_PROFILER_ENABLED
		RS_PROFILE_DEFINE(collectTimer, "Renderer", "Extract Meshes: Collect", 0);
		std::optional<Profiler::ScopeGuard> collectScope;
		collectScope.emplace(collectTimer);
#endif
		std::vector<LayerId> hiddenLayers;
		for (const Layer& layer : level.GetLayers())
		{
			if (!layer.visible)
				hiddenLayers.push_back(layer.id);
		}

		// Mesh and texture names to groups. Loading is not thread safe: the ranges share this behind a mutex, and each
		// range keeps the names it has seen, so the lock is only taken for names new to the range.
		std::mutex groupMutex;
		std::vector<Group> groups;
		std::unordered_map<Key, uint32, KeyHash> groupOfKey;
		std::unordered_map<std::string, uint32> groupOfNames;
		auto findGroup = [&](const MeshComponent& component) -> uint32
			{
				std::lock_guard lock(groupMutex);
				std::string names = component.mesh + '\n' + component.texture;
				if (auto it = groupOfNames.find(names); it != groupOfNames.end())
					return it->second;
				uint32 group = NoGroup;
				if (std::shared_ptr<const MeshGpuInfo> pInfo = meshes.GetInfo(meshes.Load(component.mesh)))
				{
					RHI::Ref<RHI::Texture> pTexture = component.texture.empty() ? textures.GetWhite() : textures.Get(component.texture);
					auto [it, inserted] = groupOfKey.try_emplace(Key{ pInfo.get(), pTexture.get() }, (uint32)groups.size());
					if (inserted)
						groups.push_back(Group{ std::move(pInfo), std::move(pTexture) });
					group = it->second;
				}
				groupOfNames.emplace(std::move(names), group); // NoGroup: could not be loaded (logged once).
				return group;
			};

		const std::vector<ECS::Entity>& candidates = registry.GetEntitiesWith<MeshComponent>();
		constexpr uint32 RangeSize = 1024;
		std::vector<std::vector<Entry>> rangeEntries(((uint32)candidates.size() + RangeSize - 1) / RangeSize);
		JobSystem::Get()->ParallelFor((uint32)rangeEntries.size(), 1, [&](uint32 firstRange, uint32 endRange)
			{
				RS_PROFILE_SCOPE_G("Renderer", "Extract Meshes: Collect Ranges", 0);
				for (uint32 range = firstRange; range < endRange; ++range)
				{
					std::vector<Entry>& entries = rangeEntries[range];
					const uint32 begin = range * RangeSize;
					const uint32 end = std::min(begin + RangeSize, (uint32)candidates.size());
					entries.reserve(end - begin);
					// The (few) mesh and texture names the range has seen.
					struct Seen { const MeshComponent* pComponent; uint32 group; };
					std::vector<Seen> seen;
					for (uint32 i = begin; i < end; ++i)
					{
						const ECS::Entity entity = candidates[i];
						const MeshComponent& mesh = *registry.TryGet<MeshComponent>(entity);
						if (!mesh.visible || mesh.mesh.empty())
							continue;
						const HierarchyComponent* pHierarchy = registry.TryGet<HierarchyComponent>(entity);
						if (!pHierarchy || std::find(hiddenLayers.begin(), hiddenLayers.end(), pHierarchy->layer) != hiddenLayers.end())
							continue; // Only entities in a visible layer are drawn.
						uint32 group = NoGroup;
						auto it = std::find_if(seen.begin(), seen.end(), [&](const Seen& s)
							{ return s.pComponent->mesh == mesh.mesh && s.pComponent->texture == mesh.texture; });
						if (it != seen.end())
						{
							group = it->group;
						}
						else
						{
							group = findGroup(mesh);
							seen.push_back(Seen{ &mesh, group });
						}
						if (group == NoGroup)
							continue;
						const WorldTransformComponent* pWorld = registry.TryGet<WorldTransformComponent>(entity);
						entries.push_back(Entry{ pWorld ? &pWorld->matrix : &s_Identity, mesh.color, group });
					}
				}
			});

		uint32 meshCount = 0;
		for (const std::vector<Entry>& entries : rangeEntries)
		{
			meshCount += (uint32)entries.size();
			for (const Entry& entry : entries)
				++groups[entry.group].count;
		}
		if (meshCount == 0)
			return pList;

#if RS_PROFILER_ENABLED
		collectScope.reset();
#endif
		RS_PROFILE_SCOPE_G("Renderer", "Extract Meshes: Instances", 0);
		// One batch per group and submesh, each with its range of instances.
		auto pData = std::make_shared<MeshUploadData>();
		MeshDrawList& list = *pList;
		uint32 instanceCount = 0;
		for (Group& group : groups)
		{
			group.firstBatch = (uint32)list.batches.size();
			const MeshGpuInfo& mesh = *group.pMesh;
			const glm::vec3 center = (mesh.boundsMin + mesh.boundsMax) * 0.5f;
			const glm::vec3 extents = (mesh.boundsMax - mesh.boundsMin) * 0.5f;
			for (uint32 submesh = 0; submesh < (uint32)mesh.submeshes.size(); ++submesh)
			{
				MeshDrawList::Batch batch;
				batch.pMesh = group.pMesh;
				batch.pTexture = group.pTexture;
				batch.submesh = submesh;
				batch.firstInstance = instanceCount;
				batch.instanceCount = group.count;
				list.batches.push_back(batch);
				pData->batches.push_back(GpuMeshBatch{ center, instanceCount, extents, mesh.submeshes[submesh].indexCount });
				pData->args.insert(pData->args.end(), { mesh.submeshes[submesh].indexCount, 0u, 0u, 0u });
				instanceCount += group.count;
			}
		}

		// Each range writes its instances after those of the ranges before it, so the order is the same every frame.
		std::vector<uint32> rangeStarts(rangeEntries.size() * groups.size(), 0);
		std::vector<uint32> written(groups.size(), 0);
		for (size_t range = 0; range < rangeEntries.size(); ++range)
		{
			std::copy(written.begin(), written.end(), rangeStarts.begin() + range * groups.size());
			for (const Entry& entry : rangeEntries[range])
				++written[entry.group];
		}
		pData->instances.resize(instanceCount);
		JobSystem::Get()->ParallelFor((uint32)rangeEntries.size(), 1, [&](uint32 firstRange, uint32 endRange)
			{
				RS_PROFILE_SCOPE_G("Renderer", "Extract Meshes: Instance Ranges", 0);
				std::vector<uint32> cursor(groups.size());
				for (uint32 range = firstRange; range < endRange; ++range)
				{
					std::copy_n(rangeStarts.begin() + range * groups.size(), groups.size(), cursor.begin());
					for (const Entry& entry : rangeEntries[range])
					{
						const Group& group = groups[entry.group];
						const glm::mat4& m = *entry.pWorld;
						GpuMeshInstance instance;
						instance.world[0] = glm::vec4(m[0][0], m[1][0], m[2][0], m[3][0]);
						instance.world[1] = glm::vec4(m[0][1], m[1][1], m[2][1], m[3][1]);
						instance.world[2] = glm::vec4(m[0][2], m[1][2], m[2][2], m[3][2]);
						instance.color = entry.color;
						instance.padding[0] = instance.padding[1] = instance.padding[2] = 0;
						const uint32 index = cursor[entry.group]++;
						const uint32 submeshes = (uint32)group.pMesh->submeshes.size();
						for (uint32 submesh = 0; submesh < submeshes; ++submesh)
						{
							instance.batch = group.firstBatch + submesh;
							pData->instances[list.batches[instance.batch].firstInstance + index] = instance;
						}
					}
				}
			});

		pData->planes = GetFrustumPlanes(viewProjection);
		pData->cull = g_MeshCulling;
		list.pPipeline = options.depthTest && m_pDepthPipeline ? m_pDepthPipeline : m_pPipeline;
		list.pPositions = meshes.GetPositionBuffer();
		list.pAttributes = meshes.GetAttributeBuffer();
		list.pIndices = meshes.GetIndexBuffer();
		list.viewProjection = viewProjection;
		list.lightDirection = glm::normalize(options.lightDirection);
		list.ambient = options.ambient;
		list.meshCount = meshCount;
		list.instanceCount = instanceCount;
		m_LastMeshCount = list.meshCount;
		m_LastBatchCount = (uint32)list.batches.size();

		AddPasses(graph, list, std::move(pData));
		return pList;
	}

	void MeshRenderer::AddPasses(RenderGraph& graph, MeshDrawList& list, std::shared_ptr<const MeshUploadData> pData)
	{
		const uint64 instanceCapacity = RoundUpCount(list.instanceCount);
		const uint64 batchCapacity = RoundUpCount(list.batches.size());

		// The instances, batches and draw arguments (instance counts of 0) for this frame.
		struct UploadPassData { RGBuffer instances, batches, args; };
		const UploadPassData& upload = graph.AddPass<UploadPassData>("Mesh Instances", RGQueue::Copy,
			[&](RGBuilder& builder, UploadPassData& data)
			{
				RHI::BufferDesc argsDesc = RHI::BufferDesc::RawBuffer("Mesh Draw Arguments", batchCapacity * ArgsStride, true);
				argsDesc.usage |= RHI::BufferUsage::IndirectArgs;
				data.instances = builder.Write(builder.Create(RHI::BufferDesc::StructuredBuffer("Mesh Instances", instanceCapacity, sizeof(GpuMeshInstance))),
					RHI::ResourceState::CopyDest);
				data.batches = builder.Write(builder.Create(RHI::BufferDesc::StructuredBuffer("Mesh Batches", batchCapacity, sizeof(GpuMeshBatch))),
					RHI::ResourceState::CopyDest);
				data.args = builder.Write(builder.Create(argsDesc), RHI::ResourceState::CopyDest);
			},
			[pData](const UploadPassData& data, RGContext& ctx)
			{
				ctx->UpdateBuffer(ctx.Get(data.instances), 0, pData->instances.data(), pData->instances.size() * sizeof(GpuMeshInstance));
				ctx->UpdateBuffer(ctx.Get(data.batches), 0, pData->batches.data(), pData->batches.size() * sizeof(GpuMeshBatch));
				ctx->UpdateBuffer(ctx.Get(data.args), 0, pData->args.data(), pData->args.size() * sizeof(uint32));
			});

		// Each visible instance is appended to its batch and counted in the batch's draw arguments.
		struct CullPassData { RGBuffer instances, batches, visible, args; };
		const CullPassData& cull = graph.AddPass<CullPassData>("Mesh Culling", RGQueue::AsyncCompute,
			[&](RGBuilder& builder, CullPassData& data)
			{
				data.instances = builder.Read(upload.instances, RHI::ResourceState::NonPixelShaderResource);
				data.batches = builder.Read(upload.batches, RHI::ResourceState::NonPixelShaderResource);
				data.visible = builder.Write(builder.Create(RHI::BufferDesc::StructuredBuffer("Mesh Visible Instances", instanceCapacity, sizeof(uint32), true)));
				data.args = builder.Write(upload.args);
			},
			[pData, pPipeline = m_pCullPipeline, count = list.instanceCount](const CullPassData& data, RGContext& ctx)
			{
				MeshCullBindings bindings;
				bindings.instances = ctx.GetRef(data.instances);
				bindings.batches = ctx.GetRef(data.batches);
				bindings.visible = ctx.GetRef(data.visible);
				bindings.args = ctx.GetRef(data.args);
				bindings.instanceCount = count;
				bindings.cullEnabled = pData->cull ? 1u : 0u;
				bindings.plane0 = pData->planes[0];
				bindings.plane1 = pData->planes[1];
				bindings.plane2 = pData->planes[2];
				bindings.plane3 = pData->planes[3];
				bindings.plane4 = pData->planes[4];
				bindings.plane5 = pData->planes[5];
				ctx->SetPipeline(*pPipeline);
				ctx->SetBindings(bindings);
				ctx->Dispatch1D(count, 64);
			});

		list.instances = cull.instances;
		list.visible = cull.visible;
		list.args = cull.args;
	}

	void MeshRenderer::Draw(RGContext& context, const MeshDrawList& list)
	{
		if (list.IsEmpty())
			return;

		RHI::CommandContext& ctx = context.GetCommandContext();
		RS_RHI_SCOPED_EVENT(ctx, "Meshes");
		ctx.SetPipeline(*list.pPipeline);
		ctx.SetPrimitiveTopology(RHI::PrimitiveTopology::TriangleList);
		MeshBindings bindings;
		bindings.positions = list.pPositions;
		bindings.attributes = list.pAttributes;
		bindings.indices = list.pIndices;
		bindings.instances = context.GetRef(list.instances);
		bindings.visible = context.GetRef(list.visible);
		bindings.viewProjection = list.viewProjection;
		bindings.lightDirection = list.lightDirection;
		bindings.ambient = list.ambient;
		RHI::Buffer& args = context.Get(list.args);
		for (uint32 i = 0; i < (uint32)list.batches.size(); ++i)
		{
			const MeshDrawList::Batch& batch = list.batches[i];
			const MeshGpuInfo& mesh = *batch.pMesh;
			if (!mesh.uploaded.load(std::memory_order_acquire))
				continue; // Its upload pass has not run yet: drawn from the next frame.
			bindings.albedo = batch.pTexture;
			bindings.vertexOffset = mesh.vertexOffset;
			bindings.indexOffset = mesh.indexOffset + mesh.submeshes[batch.submesh].indexOffset;
			bindings.firstInstance = batch.firstInstance;
			ctx.SetBindings(bindings);
			ctx.DrawIndirect(args, (uint64)i * ArgsStride);
		}
	}

	void MeshRenderer::DeclareReads(RGBuilder& builder, const MeshDrawList& list)
	{
		if (list.IsEmpty())
			return;
		builder.Read(list.pPositions);
		builder.Read(list.pAttributes);
		builder.Read(list.pIndices);
		builder.Read(list.instances);	// ShaderResource: graphics bindings are checked against every shader stage.
		builder.Read(list.visible);
		builder.Read(list.args, RHI::ResourceState::IndirectArgument);
		const RHI::Texture* pLast = nullptr;
		for (const MeshDrawList::Batch& batch : list.batches)
		{
			if (batch.pTexture.get() != pLast)
				builder.Read(batch.pTexture);
			pLast = batch.pTexture.get();
		}
	}
}
