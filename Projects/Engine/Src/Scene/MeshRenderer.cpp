#include "PreCompiled.h"
#include "Scene/MeshRenderer.h"

#include "Core/Console.h"
#include "Core/JobSystem.h"
#include "Graphics/RenderCore.h"
#include "Graphics/RHI/ShaderPack.h"
#include "Profiler/Profiler.h"
#include "Render/Material.h"
#include "Render/Renderer.h"
#include "Scene/AnimationSystem.h"
#include "Scene/Components.h"
#include "Scene/Lighting.h"

#include <bit>
#include <map>
#include <mutex>
#include <optional>
#include <unordered_map>

RS_ADD_GLOBAL_CONSOLE_VAR(bool, "r.meshCulling", g_MeshCulling, true, "Frustum culling of meshes on the GPU (MeshCull.rshader). 0: every mesh is drawn.");
RS_ADD_GLOBAL_CONSOLE_VAR(bool, "r.raytracedShadows", g_RaytracedShadows, true, "Ray traced shadows of meshes (needs inline ray tracing, DXR 1.1). 0: no shadows and no acceleration structures.");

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
			uint32 flags;			// GpuMeshInstanceFlag_*.
			uint32 padding[2];
		};
		static_assert(sizeof(GpuMeshInstance) == 80);
		constexpr uint32 GpuMeshInstanceFlag_CastShadows = 1;	// Kept in the ray tracing structure's mask.

		struct GpuMeshBatch
		{
			glm::vec3 boundsCenter;
			uint32 firstInstance;
			glm::vec3 boundsExtents;
			uint32 indexCount;
		};
		static_assert(sizeof(GpuMeshBatch) == 32);

		// The layout of Light in Mesh.rshader.
		struct GpuLight
		{
			glm::vec3 position;
			float range;
			glm::vec3 direction;
			uint32 type;			// LightType.
			glm::vec3 color;
			uint32 castShadows;
			float cosOuter;
			float coneScale;		// 1 / (cosInner - cosOuter)
			float padding[2];
		};
		static_assert(sizeof(GpuLight) == 64);

		std::vector<GpuLight> MakeGpuLights(const std::vector<SceneLight>& lights)
		{
			std::vector<GpuLight> gpuLights;
			gpuLights.reserve(lights.size());
			for (const SceneLight& light : lights)
			{
				gpuLights.push_back({ light.position, light.range, light.direction, (uint32)light.type, light.color, light.castShadows ? 1u : 0u,
					light.cosOuter, 1.f / std::max(light.cosInner - light.cosOuter, 1e-4f), {} });
			}
			return gpuLights;
		}

		// The layout of JointMatrix in MeshSkinning.rshader: the top three rows, from the bind pose to the pose.
		struct GpuJointMatrix
		{
			glm::vec4 rows[3];
		};
		static_assert(sizeof(GpuJointMatrix) == 48);

		constexpr uint32 ArgsStride = 16; // { vertexCountPerInstance, instanceCount, startVertex, startInstance }

		// The layout of RaytracingBatch in MeshRaytracingInstances.rshader.
		struct GpuRaytracingBatch
		{
			uint32 structure[2];			// GPU address of the batch's BLAS.
			uint32 firstRaytracingInstance;	// NoRaytracingInstance: the batch has no BLAS yet.
			uint32 padding;
		};
		static_assert(sizeof(GpuRaytracingBatch) == 16);
		constexpr uint32 NoRaytracingInstance = ~0u;
		constexpr uint32 MaxBottomLevelBuildsPerFrame = 32;
		constexpr uint64 BottomLevelUnusedLifetime = 600;	// Extracts. Then the BLAS of a mesh no longer drawn is freed.
		constexpr uint64 SkinnedUnusedLifetime = 60;		// The same for animated entities. Theirs are larger, and one each.
		constexpr uint64 StructureAlignment = 256;
		uint64 AlignStructure(uint64 size) { return (size + StructureAlignment - 1) & ~(StructureAlignment - 1); }

		struct MeshBindings : public RHI::ShaderBindings
		{
			RSE_BUFFER_BINDING(positions);
			RSE_BUFFER_BINDING(attributes);
			RSE_BUFFER_BINDING(indices);
			RSE_BUFFER_BINDING(instances);
			RSE_BUFFER_BINDING(visible);
			RSE_BUFFER_BINDING(lights);
			RSE_TEXTURE_BINDING(baseColorTexture);
			RSE_TEXTURE_BINDING(metallicRoughnessTexture);
			RSE_TEXTURE_BINDING(normalTexture);
			RSE_TEXTURE_BINDING(emissiveTexture);
			RSE_ACCELERATION_STRUCTURE_BINDING(scene);
			RSE_SCALAR_BINDING(glm::mat4, viewProjection);
			RSE_SCALAR_BINDING(glm::vec4, eye);
			RSE_SCALAR_BINDING(glm::vec3, ambientSky);
			RSE_SCALAR_BINDING(uint32, lightCount);
			RSE_SCALAR_BINDING(glm::vec3, ambientGround);
			RSE_SCALAR_BINDING(float, shadowBias);
			RSE_SCALAR_BINDING(uint32, vertexOffset);
			RSE_SCALAR_BINDING(uint32, indexOffset);
			RSE_SCALAR_BINDING(uint32, firstInstance);
			RSE_SCALAR_BINDING(float, metallic);
			RSE_SCALAR_BINDING(glm::vec3, baseColor);
			RSE_SCALAR_BINDING(float, roughness);
			RSE_SCALAR_BINDING(glm::vec3, emissive);
			RSE_SCALAR_BINDING(float, normalStrength);
			RSE_SCALAR_BINDING(glm::vec2, tiling);
		};

		struct MeshRaytracingBindings : public RHI::ShaderBindings
		{
			RSE_BUFFER_BINDING(instances);
			RSE_BUFFER_BINDING(batches);
			RSE_BUFFER_BINDING(raytracingBatches);
			RSE_BUFFER_RW_BINDING(raytracingInstances);
			RSE_SCALAR_BINDING(uint32, instanceCount);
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

		struct MeshSkinningBindings : public RHI::ShaderBindings
		{
			RSE_BUFFER_BINDING(positions);
			RSE_BUFFER_BINDING(attributes);
			RSE_BUFFER_BINDING(skin);
			RSE_BUFFER_BINDING(joints);
			RSE_BUFFER_RW_BINDING(skinnedPositions);
			RSE_BUFFER_RW_BINDING(skinnedAttributes);
			RSE_SCALAR_BINDING(uint32, vertexOffset);
			RSE_SCALAR_BINDING(uint32, vertexCount);
			RSE_SCALAR_BINDING(uint32, firstJoint);
			RSE_SCALAR_BINDING(uint32, skinnedOffset);
		};

		// Whether the pose fits the mesh. They are loaded apart, so for a moment one can be of an older file.
		bool CanSkin(const MeshGpuInfo& mesh, const SkeletalPoseComponent& pose)
		{
			return mesh.pSkeleton && pose.matrices.size() == mesh.pSkeleton->joints.size();
		}

		// All submeshes of an animated mesh, with the vertices from 'vertexOffset'.
		RHI::AccelerationStructureInputs MakeSkinnedStructureInputs(const MeshGpuInfo& mesh, RHI::Buffer* pPositions, uint32 vertexOffset, RHI::Buffer* pIndices)
		{
			RHI::AccelerationStructureInputs inputs;
			inputs.type = RHI::AccelerationStructureType::BottomLevel;
			inputs.flags = RHI::AccelerationStructureFlags::PreferFastTrace | RHI::AccelerationStructureFlags::AllowUpdate; // Built once per mesh.
			for (const Submesh& submesh : mesh.submeshes)
			{
				RHI::RaytracingTriangles triangles;
				triangles.pVertices = pPositions;
				triangles.vertexOffset = (uint64)vertexOffset * sizeof(glm::vec3);
				triangles.vertexStride = sizeof(glm::vec3);
				triangles.vertexCount = mesh.vertexCount;
				triangles.pIndices = pIndices;
				triangles.indexOffset = ((uint64)mesh.indexOffset + submesh.indexOffset) * sizeof(uint32);
				triangles.indexCount = submesh.indexCount;
				inputs.triangles.push_back(triangles);
			}
			return inputs;
		}

		std::shared_ptr<const MeshMaterial> MakeMeshMaterial(const Material& material, TextureCache& textures)
		{
			const auto getTexture = [&](const std::string& name) { return name.empty() ? textures.GetWhite() : textures.GetWithMips(name); };
			auto pMaterial = std::make_shared<MeshMaterial>();
			pMaterial->pBaseColor = getTexture(material.baseColorTexture);
			pMaterial->pMetallicRoughness = getTexture(material.metallicRoughnessTexture);
			pMaterial->pNormal = getTexture(material.normalTexture);
			pMaterial->pEmissive = getTexture(material.emissiveTexture);
			pMaterial->baseColor = SRGBToLinear(material.baseColor);
			pMaterial->emissive = SRGBToLinear(material.emissiveColor) * std::max(material.emissiveIntensity, 0.f);
			pMaterial->tiling = material.tiling;
			pMaterial->metallic = std::clamp(material.metallic, 0.f, 1.f);
			pMaterial->roughness = std::clamp(material.roughness, 0.f, 1.f);
			pMaterial->normalStrength = material.normalTexture.empty() ? 0.f : material.normalStrength;
			return pMaterial;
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
		std::vector<std::vector<GpuLight>> lights;	// Per view.
		bool cull = true;

		// Animated meshes.
		struct Skinning
		{
			std::shared_ptr<const MeshGpuInfo> pMesh;
			uint32 firstJoint = 0;		// In 'joints'.
			uint32 skinnedOffset = 0;	// In the skinned buffers, in vertices.
			ECS::Entity entity;
			uint32 firstBatch = 0;
			bool castShadows = true;
			RHI::Ref<RHI::Buffer> pStructure;	// Its BLAS, if it is updated in this frame.
			RHI::Ref<RHI::Buffer> pBindPose;	// What it is updated from.
		};
		std::vector<Skinning> skinnings;
		std::vector<GpuJointMatrix> joints;
		uint32 skinnedVertexCount = 0;
		RHI::Ref<RHI::Buffer> pSkin;

		// Ray traced shadows.
		bool raytracing = false;
		std::vector<GpuRaytracingBatch> raytracingBatches;	// One per batch.
		uint32 raytracingInstanceCount = 0;
		struct BottomLevelBuild
		{
			RHI::AccelerationStructureInputs inputs;
			RHI::Ref<RHI::Buffer> pStructure;
			uint64 scratchOffset = 0;
		};
		std::vector<BottomLevelBuild> bottomLevelBuilds;
		uint64 bottomLevelScratchSize = 0;
		uint64 skinnedScratchSize = 0;		// Of the largest: they are updated one after the other. 0: none is.
		std::vector<RHI::Ref<RHI::Buffer>> usedBottomLevel;	// Each BLAS the TLAS points to, once.
	};

	bool MeshRenderer::Init(Format targetFormat, Format depthFormat)
	{
		m_TargetFormat = targetFormat;
		m_DepthFormat = depthFormat;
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

		RHI::ShaderDesc skinningDesc;
		skinningDesc.path = "MeshSkinning.rshader";
		skinningDesc.bindings = &RHI::ShaderBindingLayout::Get<MeshSkinningBindings>();
		skinningDesc.isInternalPath = true;
		skinningDesc.typeFlags = ShaderTypeFlag::Compute;
		RHI::ComputePipelineDesc skinningPipelineDesc;
		skinningPipelineDesc.name = "Mesh Skinning Pipeline";
		skinningPipelineDesc.shader = pDevice->CreateShader(skinningDesc);
		if (skinningPipelineDesc.shader)
			m_pSkinningPipeline = pDevice->CreateComputePipeline(skinningPipelineDesc);
		if (!m_pSkinningPipeline)
			RS_LOG_ERROR("MeshRenderer: failed to create the skinning pipeline from '{}'. Animated meshes stay in their bind pose.", skinningDesc.path);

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

		// Ray traced shadows: the same shader with RS_RAYTRACED_SHADOWS, and the pass that makes the TLAS instances.
		// A shader pack gets them too on a GPU that cannot use them: the player's may.
		const bool useRaytracing = pDevice->GetCapabilities().supportsInlineRaytracing;
		if (useRaytracing || RHI::ShaderPack::IsRecording())
		{
			RHI::ShaderDesc raytracingDesc;
			raytracingDesc.path = "MeshRaytracingInstances.rshader";
			raytracingDesc.bindings = &RHI::ShaderBindingLayout::Get<MeshRaytracingBindings>();
			raytracingDesc.isInternalPath = true;
			raytracingDesc.typeFlags = ShaderTypeFlag::Compute;
			RHI::ComputePipelineDesc raytracingPipelineDesc;
			raytracingPipelineDesc.name = "Mesh Ray Tracing Instances Pipeline";
			raytracingPipelineDesc.shader = pDevice->CreateShader(raytracingDesc);

			shaderDesc.typeFlags = ShaderTypeFlag::Vertex;
			RHI::Ref<RHI::Shader> pVertexShader = pDevice->CreateShader(shaderDesc);
			shaderDesc.typeFlags = ShaderTypeFlag::Pixel | ShaderTypeFlag::Vertex;
			shaderDesc.defines = { "RS_RAYTRACED_SHADOWS" };
			RHI::GraphicsPipelineDesc raytracedDesc = pipelineDesc;
			raytracedDesc.shader = pDevice->CreateShader(shaderDesc);
			if (!useRaytracing)
				return true;
			if (raytracingPipelineDesc.shader && raytracedDesc.shader)
			{
				raytracedDesc.name = "Mesh Pipeline (Ray Traced Shadows)";
				raytracedDesc.depthStencilState = RenderCore::DepthStateDisabled;
				raytracedDesc.depthStencilFormat = Format::UNKNOWN;
				m_pRaytracedPipeline = pDevice->CreateGraphicsPipeline(raytracedDesc);
				if (m_pDepthPipeline)
				{
					raytracedDesc.name = "Mesh Pipeline (Depth, Ray Traced Shadows)";
					raytracedDesc.depthStencilState = RenderCore::DepthStateReadWrite;
					raytracedDesc.depthStencilFormat = depthFormat;
					m_pRaytracedDepthPipeline = pDevice->CreateGraphicsPipeline(raytracedDesc);
					raytracedDesc.name = "Mesh Pipeline (Depth Only)";
					raytracedDesc.shader = pVertexShader;
					if (pVertexShader)
						m_pPrepassPipeline = pDevice->CreateGraphicsPipeline(raytracedDesc);
				}
				m_pRaytracingPipeline = pDevice->CreateComputePipeline(raytracingPipelineDesc);
			}
			if (!m_pRaytracingPipeline || !m_pRaytracedPipeline || (m_pDepthPipeline && !m_pRaytracedDepthPipeline))
			{
				RS_LOG_ERROR("MeshRenderer: failed to create the ray traced shadow pipelines. Meshes draw without shadows.");
				m_pRaytracingPipeline.reset();
				m_pRaytracedPipeline.reset();
				m_pRaytracedDepthPipeline.reset();
			}
		}
		return true;
	}

	bool MeshRenderer::InitSurface()
	{
		if (m_pSurfacePipeline)
			return true;
		if (!m_pDepthPipeline)
			return false;
		RHI::Device* pDevice = RHI::GetDevice();
		RHI::ShaderDesc shaderDesc;
		shaderDesc.path = "Mesh.rshader";
		shaderDesc.bindings = &RHI::ShaderBindingLayout::Get<MeshBindings>();
		shaderDesc.isInternalPath = true;
		shaderDesc.typeFlags = ShaderTypeFlag::Pixel | ShaderTypeFlag::Vertex;
		shaderDesc.defines = { "RS_SURFACE_TARGET" };
		RHI::GraphicsPipelineDesc pipelineDesc;
		pipelineDesc.name = "Mesh Pipeline (Surface)";
		pipelineDesc.shader = pDevice->CreateShader(shaderDesc);
		pipelineDesc.blendState = RenderCore::BlendDisable;
		pipelineDesc.depthStencilState = RenderCore::DepthStateReadWrite;
		pipelineDesc.rasterizerState = RenderCore::RasterizerTwoSided;
		pipelineDesc.renderTargetFormats = { m_TargetFormat, SurfaceFormat };
		pipelineDesc.depthStencilFormat = m_DepthFormat;
		if (pipelineDesc.shader)
			m_pSurfacePipeline = pDevice->CreateGraphicsPipeline(pipelineDesc);
		if (m_pRaytracedDepthPipeline || RHI::ShaderPack::IsRecording()) // As in Init: the player's GPU may use it.
		{
			shaderDesc.defines = { "RS_SURFACE_TARGET", "RS_RAYTRACED_SHADOWS" };
			pipelineDesc.name = "Mesh Pipeline (Surface, Ray Traced Shadows)";
			pipelineDesc.shader = pDevice->CreateShader(shaderDesc);
			if (pipelineDesc.shader && m_pRaytracedDepthPipeline)
				m_pRaytracedSurfacePipeline = pDevice->CreateGraphicsPipeline(pipelineDesc);
			if (m_pPrepassPipeline)
			{
				pipelineDesc.name = "Mesh Pipeline (Surface, Depth Only)";
				pipelineDesc.shader = m_pPrepassPipeline->GetDesc().shader;
				m_pSurfacePrepassPipeline = pDevice->CreateGraphicsPipeline(pipelineDesc);
			}
		}
		if (!m_pSurfacePipeline || (m_pRaytracedDepthPipeline && !m_pRaytracedSurfacePipeline))
		{
			RS_LOG_ERROR("MeshRenderer: failed to create the pipelines for post processes. They are not used.");
			m_pSurfacePipeline.reset();
			m_pRaytracedSurfacePipeline.reset();
			return false;
		}
		return true;
	}

	void MeshRenderer::Release()
	{
		m_pSurfacePipeline.reset();
		m_pRaytracedSurfacePipeline.reset();
		m_pPrepassPipeline.reset();
		m_pSurfacePrepassPipeline.reset();
		m_pPipeline.reset();
		m_pDepthPipeline.reset();
		m_pCullPipeline.reset();
		m_pSkinningPipeline.reset();
		m_pRaytracedPipeline.reset();
		m_pRaytracedDepthPipeline.reset();
		m_pRaytracingPipeline.reset();
		m_BottomLevel.clear();
		m_SkinnedBottomLevel.clear();
	}

	std::shared_ptr<const MeshDrawList> MeshRenderer::Extract(RenderGraph& graph, const Level& level, const glm::mat4& viewProjection,
		const MeshRenderOptions& options)
	{
		return Extract(graph, level, std::vector<MeshView>{ { viewProjection, options.depthTest } }, options).front();
	}

	std::vector<std::shared_ptr<const MeshDrawList>> MeshRenderer::Extract(RenderGraph& graph, const Level& level, const std::vector<MeshView>& views,
		const MeshRenderOptions& options)
	{
		RS_PROFILE_SCOPE_G("Renderer", "Extract Meshes", 0);
		// The first view's list is filled below, and then copied for the others.
		auto pList = std::make_shared<MeshDrawList>();
		const auto emptyLists = [&]() { return std::vector<std::shared_ptr<const MeshDrawList>>(views.size(), pList); };
		m_LastMeshCount = 0;
		m_LastBatchCount = 0;
		m_LastSkinnedMeshCount = 0;
		m_LastStructureUpdateCount = 0;
		m_LastLightCount = 0;
		m_LastRaytracingInstanceCount = 0;
		++m_ExtractCount;
		if (!m_pPipeline || views.empty())
			return emptyLists();

		Renderer* pRenderer = Renderer::Get();
		MeshRegistry& meshes = pRenderer->GetMeshes();
		TextureCache& textures = pRenderer->GetTextures();
		const ECS::Registry& registry = level.GetRegistry();

		// The meshes, grouped by mesh and materials. Batches make the draw order irrelevant, so the entities come straight
		// from the component pool, in ranges processed in parallel.
		struct Group
		{
			std::shared_ptr<const MeshGpuInfo> pMesh;
			std::vector<std::shared_ptr<const MeshMaterial>> materials;	// One per submesh.
			uint32 count = 0;
			uint32 firstBatch = 0;
			const SkeletalPoseComponent* pPose = nullptr;	// Of one animated entity. Its vertices are not shared.
			ECS::Entity entity;			// Only of an animated one, as is the next.
			bool castShadows = true;
		};
		struct Entry
		{
			const glm::mat4* pWorld;
			glm::vec4 color;
			uint32 group;
			bool castShadows;
			const SkeletalPoseComponent* pPose;	// Null: not animated.
			ECS::Entity entity;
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

		// Mesh, material and texture names to groups. Loading is not thread safe: the ranges share this behind a mutex, and
		// each range keeps the names it has seen, so the lock is only taken for names new to the range.
		std::mutex groupMutex;
		std::vector<Group> groups;
		std::map<std::vector<const void*>, uint32> groupOfKey;	// The mesh and its materials.
		std::unordered_map<std::string, uint32> groupOfNames;
		std::unordered_map<std::string, std::shared_ptr<const MeshMaterial>> materialOfName;
		std::unordered_map<std::string, std::shared_ptr<const MeshMaterial>> materialOfTexture;	// Plain ones.
		auto findMaterial = [&](const MeshComponent& component, uint32 slot) -> const std::shared_ptr<const MeshMaterial>&
			{
				if (!component.materials.empty())
				{
					const std::string& name = component.materials[std::min<size_t>(slot, component.materials.size() - 1)];
					if (!name.empty())
					{
						std::shared_ptr<const MeshMaterial>& pMaterial = materialOfName[name];
						if (!pMaterial)
							pMaterial = MakeMeshMaterial(*Materials::Get(name), textures);
						return pMaterial;
					}
				}
				std::shared_ptr<const MeshMaterial>& pMaterial = materialOfTexture[component.texture];
				if (!pMaterial)
				{
					Material plain;
					plain.roughness = 0.8f;
					plain.baseColorTexture = component.texture;
					pMaterial = MakeMeshMaterial(plain, textures);
				}
				return pMaterial;
			};
		auto findGroup = [&](const MeshComponent& component) -> uint32
			{
				std::lock_guard lock(groupMutex);
				std::string names = component.mesh + '\n' + component.texture;
				for (const std::string& material : component.materials)
					names += '\n' + material;
				if (auto it = groupOfNames.find(names); it != groupOfNames.end())
					return it->second;
				uint32 group = NoGroup;
				if (std::shared_ptr<const MeshGpuInfo> pInfo = meshes.GetInfo(meshes.Load(component.mesh)))
				{
					std::vector<std::shared_ptr<const MeshMaterial>> materials;
					std::vector<const void*> key{ pInfo.get() };
					for (const Submesh& submesh : pInfo->submeshes)
					{
						materials.push_back(findMaterial(component, submesh.materialSlot));
						key.push_back(materials.back().get());
					}
					auto [it, inserted] = groupOfKey.try_emplace(std::move(key), (uint32)groups.size());
					if (inserted)
						groups.push_back(Group{ std::move(pInfo), std::move(materials) });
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
					// The (few) names the range has seen.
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
							{ return s.pComponent->mesh == mesh.mesh && s.pComponent->texture == mesh.texture && s.pComponent->materials == mesh.materials; });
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
						const RenderTransformComponent* pRender = registry.TryGet<RenderTransformComponent>(entity);
						entries.push_back(Entry{ pRender ? &pRender->matrix : pWorld ? &pWorld->matrix : &s_Identity, mesh.color, group, mesh.castShadows,
							registry.TryGet<SkeletalPoseComponent>(entity), entity });
					}
				}
			});

		uint32 meshCount = 0;
		std::vector<uint32> skinnedGroups;
		for (std::vector<Entry>& entries : rangeEntries)
		{
			meshCount += (uint32)entries.size();
			for (Entry& entry : entries)
			{
				if (entry.pPose && m_pSkinningPipeline && CanSkin(*groups[entry.group].pMesh, *entry.pPose))
				{
					Group skinned = groups[entry.group];
					skinned.count = 0;
					skinned.pPose = entry.pPose;
					skinned.entity = entry.entity;
					skinned.castShadows = entry.castShadows;
					entry.group = (uint32)groups.size();
					skinnedGroups.push_back(entry.group);
					groups.push_back(std::move(skinned));
				}
				++groups[entry.group].count;
			}
		}
		if (meshCount == 0)
			return emptyLists();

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
			if (group.count == 0)
				continue; // Every entity with it is animated.
			group.firstBatch = (uint32)list.batches.size();
			const MeshGpuInfo& mesh = *group.pMesh;
			Bounds bounds{ mesh.boundsMin, mesh.boundsMax };
			uint32 skinnedOffset = MeshDrawList::Batch::NotSkinned;
			if (group.pPose)
			{
				skinnedOffset = pData->skinnedVertexCount;
				pData->skinnings.push_back({ group.pMesh, (uint32)pData->joints.size(), skinnedOffset, group.entity, group.firstBatch, group.castShadows });
				pData->skinnedVertexCount += mesh.vertexCount;
				pData->joints.resize(pData->joints.size() + mesh.pSkeleton->joints.size());
				if (const Bounds posed = GetPosedBounds(mesh.jointBounds, group.pPose->matrices); !posed.IsEmpty())
					bounds = posed;
			}
			const glm::vec3 center = (bounds.min + bounds.max) * 0.5f;
			const glm::vec3 extents = (bounds.max - bounds.min) * 0.5f;
			for (uint32 submesh = 0; submesh < (uint32)mesh.submeshes.size(); ++submesh)
			{
				MeshDrawList::Batch batch;
				batch.pMesh = group.pMesh;
				batch.pMaterial = group.materials[submesh];
				batch.submesh = submesh;
				batch.firstInstance = instanceCount;
				batch.instanceCount = group.count;
				batch.skinnedOffset = skinnedOffset;
				list.batches.push_back(batch);
				pData->batches.push_back(GpuMeshBatch{ center, instanceCount, extents, mesh.submeshes[submesh].indexCount });
				pData->args.insert(pData->args.end(), { mesh.submeshes[submesh].indexCount, 0u, 0u, 0u });
				instanceCount += group.count;
			}
		}

		// 'skinnings' has the animated groups in the same order.
		JobSystem::Get()->ParallelFor((uint32)skinnedGroups.size(), 8, [&](uint32 begin, uint32 end)
			{
				RS_PROFILE_SCOPE_G("Renderer", "Extract Meshes: Joint Ranges", 0);
				for (uint32 i = begin; i < end; ++i)
				{
					const Group& group = groups[skinnedGroups[i]];
					const std::vector<Skeleton::Joint>& joints = group.pMesh->pSkeleton->joints;
					for (size_t joint = 0; joint < joints.size(); ++joint)
					{
						const glm::mat4 rows = glm::transpose(group.pPose->matrices[joint] * joints[joint].inverseBind);
						pData->joints[pData->skinnings[i].firstJoint + joint] = GpuJointMatrix{ { rows[0], rows[1], rows[2] } };
					}
				}
			});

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
						instance.color = glm::vec4(SRGBToLinear(glm::vec3(entry.color)), entry.color.a);
						instance.flags = entry.castShadows ? GpuMeshInstanceFlag_CastShadows : 0;
						instance.padding[0] = instance.padding[1] = 0;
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

		pData->cull = g_MeshCulling;
		pData->raytracing = options.raytracedShadows && g_RaytracedShadows && m_pRaytracingPipeline;
		list.shadowBias = options.shadowBias;
		list.pPositions = meshes.GetPositionBuffer();
		list.pAttributes = meshes.GetAttributeBuffer();
		list.pIndices = meshes.GetIndexBuffer();
		pData->pSkin = meshes.GetSkinBuffer();
		const SceneLighting lighting = CollectLighting(level);
		list.ambientSky = lighting.ambientSky;
		list.ambientGround = lighting.ambientGround;
		list.meshCount = meshCount;
		list.instanceCount = instanceCount;
		m_LastMeshCount = list.meshCount;
		m_LastBatchCount = (uint32)list.batches.size();
		m_LastSkinnedMeshCount = (uint32)pData->skinnings.size();
		if (pData->raytracing)
		{
			PrepareBottomLevel(list, *pData);
			PrepareSkinnedBottomLevel(list, *pData);
			list.raytracingInstanceCount = pData->raytracingInstanceCount;
			m_LastRaytracingInstanceCount = pData->raytracingInstanceCount;
		}

		std::vector<std::shared_ptr<MeshDrawList>> lists{ pList };
		for (size_t i = 1; i < views.size(); ++i)
			lists.push_back(std::make_shared<MeshDrawList>(list));
		for (size_t i = 0; i < views.size(); ++i)
		{
			lists[i]->viewProjection = views[i].viewProjection;
			lists[i]->eye = GetEye(views[i].viewProjection);
			pData->lights.push_back(MakeGpuLights(SelectLights(lighting.lights, views[i].viewProjection, MaxLights)));
			lists[i]->lightCount = (uint32)pData->lights.back().size();
			m_LastLightCount = std::max(m_LastLightCount, lists[i]->lightCount);
			const bool depthTest = views[i].depthTest && m_pDepthPipeline;
			RS_ASSERT(!views[i].surface || (depthTest && m_pSurfacePipeline), "A view with the surface target needs InitSurface and a depth test.");
			if (views[i].surface)
				lists[i]->pPipeline = pData->raytracing ? m_pRaytracedSurfacePipeline : m_pSurfacePipeline;
			else if (pData->raytracing)
				lists[i]->pPipeline = depthTest ? m_pRaytracedDepthPipeline : m_pRaytracedPipeline;
			else
				lists[i]->pPipeline = depthTest ? m_pDepthPipeline : m_pPipeline;
			const std::vector<GpuLight>& lights = pData->lights.back();
			if (depthTest && pData->raytracingInstanceCount > 0 && std::ranges::any_of(lights, [](const GpuLight& light) { return light.castShadows != 0; }))
				lists[i]->pPrepassPipeline = views[i].surface ? m_pSurfacePrepassPipeline : m_pPrepassPipeline;
		}

		AddPasses(graph, lists, std::move(pData));
		return std::vector<std::shared_ptr<const MeshDrawList>>(lists.begin(), lists.end());
	}

	void MeshRenderer::PrepareBottomLevel(MeshDrawList& list, MeshUploadData& data)
	{
		RS_PROFILE_SCOPE_G("Renderer", "Extract Meshes: Ray Tracing", 0);
		RHI::Device* pDevice = RHI::GetDevice();
		data.raytracingBatches.resize(list.batches.size());
		uint32 builds = 0;
		uint32 instanceCount = 0;
		for (size_t i = 0; i < list.batches.size(); ++i)
		{
			const MeshDrawList::Batch& batch = list.batches[i];
			GpuRaytracingBatch& gpuBatch = data.raytracingBatches[i];
			gpuBatch = GpuRaytracingBatch{ { 0, 0 }, NoRaytracingInstance, 0 };
			if (batch.skinnedOffset != MeshDrawList::Batch::NotSkinned)
				continue; // See PrepareSkinnedBottomLevel.
			const MeshGpuInfo& mesh = *batch.pMesh;
			if (!mesh.uploaded.load(std::memory_order_acquire))
				continue; // Built once its geometry is in the buffers.

			auto it = m_BottomLevel.find(BottomLevelKey{ &mesh, batch.submesh });
			if (it == m_BottomLevel.end())
			{
				if (builds >= MaxBottomLevelBuildsPerFrame)
					continue; // Built in a later frame: until then the mesh casts no shadow.
				const Submesh& submesh = mesh.submeshes[batch.submesh];
				RHI::RaytracingTriangles triangles;
				triangles.pVertices = list.pPositions.get();
				triangles.vertexOffset = (uint64)mesh.vertexOffset * sizeof(glm::vec3);
				triangles.vertexStride = sizeof(glm::vec3);
				triangles.vertexCount = mesh.vertexCount;
				triangles.pIndices = list.pIndices.get();
				triangles.indexOffset = ((uint64)mesh.indexOffset + submesh.indexOffset) * sizeof(uint32);
				triangles.indexCount = submesh.indexCount;
				MeshUploadData::BottomLevelBuild build;
				build.inputs.type = RHI::AccelerationStructureType::BottomLevel;
				build.inputs.flags = RHI::AccelerationStructureFlags::PreferFastTrace; // Built once, traced every frame.
				build.inputs.triangles = { triangles };
				const RHI::AccelerationStructureSizes sizes = pDevice->GetAccelerationStructureSizes(build.inputs);
				// A structure that cannot be made stays null in the cache, so it is not tried again every frame.
				if (sizes.resultSize > 0)
					build.pStructure = pDevice->CreateBuffer(RHI::BufferDesc::AccelerationStructure(std::format("BLAS {} {}", mesh.name, batch.submesh), sizes.resultSize));
				if (build.pStructure)
				{
					build.scratchOffset = data.bottomLevelScratchSize;
					data.bottomLevelScratchSize += AlignStructure(sizes.scratchSize);
					data.bottomLevelBuilds.push_back(build);
					++builds;
				}
				it = m_BottomLevel.emplace(BottomLevelKey{ &mesh, batch.submesh }, BottomLevel{ batch.pMesh, build.pStructure, 0 }).first;
			}
			BottomLevel& bottomLevel = it->second;
			bottomLevel.lastUsed = m_ExtractCount;
			if (!bottomLevel.pStructure)
				continue;

			const uint64 address = bottomLevel.pStructure->GetGPUAddress();
			gpuBatch.structure[0] = (uint32)address;
			gpuBatch.structure[1] = (uint32)(address >> 32);
			gpuBatch.firstRaytracingInstance = instanceCount;
			instanceCount += batch.instanceCount;
			if (std::find(data.usedBottomLevel.begin(), data.usedBottomLevel.end(), bottomLevel.pStructure) == data.usedBottomLevel.end())
				data.usedBottomLevel.push_back(bottomLevel.pStructure);
		}
		data.raytracingInstanceCount = instanceCount;

		// Free the structures of meshes that were not drawn for a while. The RHI keeps them until the GPU is done.
		std::erase_if(m_BottomLevel, [&](const auto& entry) { return m_ExtractCount - entry.second.lastUsed > BottomLevelUnusedLifetime; });
	}

	void MeshRenderer::PrepareSkinnedBottomLevel(MeshDrawList& list, MeshUploadData& data)
	{
		RHI::Device* pDevice = RHI::GetDevice();
		const auto createStructure = [&](const MeshGpuInfo& mesh, const char* pWhat, uint64 size)
			{
				return pDevice->CreateBuffer(RHI::BufferDesc::AccelerationStructure(std::format("BLAS {} ({})", mesh.name, pWhat), size));
			};
		for (MeshUploadData::Skinning& skinning : data.skinnings)
		{
			const MeshGpuInfo& mesh = *skinning.pMesh;
			if (!skinning.castShadows || !mesh.uploaded.load(std::memory_order_acquire))
				continue;

			// The mesh in its bind pose, built once.
			auto it = m_BottomLevel.find(BottomLevelKey{ &mesh, AllSubmeshes });
			if (it == m_BottomLevel.end())
			{
				MeshUploadData::BottomLevelBuild build;
				build.inputs = MakeSkinnedStructureInputs(mesh, list.pPositions.get(), mesh.vertexOffset, list.pIndices.get());
				const RHI::AccelerationStructureSizes sizes = pDevice->GetAccelerationStructureSizes(build.inputs);
				if (sizes.resultSize > 0)
					build.pStructure = createStructure(mesh, "Bind Pose", sizes.resultSize);
				if (build.pStructure)
				{
					build.scratchOffset = data.bottomLevelScratchSize;
					data.bottomLevelScratchSize += AlignStructure(sizes.scratchSize);
					data.bottomLevelBuilds.push_back(build);
				}
				it = m_BottomLevel.emplace(BottomLevelKey{ &mesh, AllSubmeshes }, BottomLevel{ skinning.pMesh, build.pStructure, 0, sizes.updateScratchSize }).first;
			}
			BottomLevel& bindPose = it->second;
			bindPose.lastUsed = m_ExtractCount;
			if (!bindPose.pStructure)
				continue;

			SkinnedBottomLevel& bottomLevel = m_SkinnedBottomLevel[skinning.entity];
			if (bottomLevel.pMesh != skinning.pMesh)
				bottomLevel = SkinnedBottomLevel{ skinning.pMesh, createStructure(mesh, "Skinned", bindPose.pStructure->GetSize()) };
			bottomLevel.lastUsed = m_ExtractCount;
			if (!bottomLevel.pStructure)
				continue;
			list.skinnedStructures.push_back(bottomLevel.pStructure);
			data.usedBottomLevel.push_back(bottomLevel.pStructure);

			// Most poses are new. Not when the game is paused, or in the editor.
			const glm::vec4* pRows = data.joints[skinning.firstJoint].rows;
			const size_t rowCount = mesh.pSkeleton->joints.size() * 3;
			if (!std::equal(bottomLevel.joints.begin(), bottomLevel.joints.end(), pRows, pRows + rowCount))
			{
				bottomLevel.joints.assign(pRows, pRows + rowCount);
				skinning.pStructure = bottomLevel.pStructure;
				skinning.pBindPose = bindPose.pStructure;
				++m_LastStructureUpdateCount;
				data.skinnedScratchSize = std::max(data.skinnedScratchSize, bindPose.updateScratchSize);
			}

			// The structure has all submeshes, so only the first batch of the entity puts it in the TLAS.
			const uint64 address = bottomLevel.pStructure->GetGPUAddress();
			data.raytracingBatches[skinning.firstBatch] = GpuRaytracingBatch{ { (uint32)address, (uint32)(address >> 32) }, data.raytracingInstanceCount++, 0 };
		}
		std::erase_if(m_SkinnedBottomLevel, [&](const auto& entry) { return m_ExtractCount - entry.second.lastUsed > SkinnedUnusedLifetime; });
	}

	void MeshRenderer::AddPasses(RenderGraph& graph, const std::vector<std::shared_ptr<MeshDrawList>>& lists, std::shared_ptr<const MeshUploadData> pData)
	{
		const MeshDrawList& list = *lists.front(); // For what the views share.
		const uint64 instanceCapacity = RoundUpCount(list.instanceCount);
		const uint64 batchCapacity = RoundUpCount(list.batches.size());

		// The instances, batches and draw arguments (instance counts of 0, a buffer per view) for this frame.
		struct UploadPassData { RGBuffer instances, batches, raytracingBatches, joints; std::vector<RGBuffer> args, lights; };
		const UploadPassData& upload = graph.AddPass<UploadPassData>("Mesh Instances", RGQueue::Copy,
			[&](RGBuilder& builder, UploadPassData& data)
			{
				RHI::BufferDesc argsDesc = RHI::BufferDesc::RawBuffer("Mesh Draw Arguments", batchCapacity * ArgsStride, true);
				argsDesc.usage |= RHI::BufferUsage::IndirectArgs;
				data.instances = builder.Write(builder.Create(RHI::BufferDesc::StructuredBuffer("Mesh Instances", instanceCapacity, sizeof(GpuMeshInstance))),
					RHI::ResourceState::CopyDest);
				data.batches = builder.Write(builder.Create(RHI::BufferDesc::StructuredBuffer("Mesh Batches", batchCapacity, sizeof(GpuMeshBatch))),
					RHI::ResourceState::CopyDest);
				for (size_t i = 0; i < lists.size(); ++i)
				{
					data.args.push_back(builder.Write(builder.Create(argsDesc), RHI::ResourceState::CopyDest));
					data.lights.push_back(builder.Write(builder.Create(RHI::BufferDesc::StructuredBuffer("Mesh Lights", MaxLights, sizeof(GpuLight))),
						RHI::ResourceState::CopyDest));
				}
				if (pData->raytracingInstanceCount > 0)
					data.raytracingBatches = builder.Write(builder.Create(RHI::BufferDesc::StructuredBuffer("Mesh Ray Tracing Batches", batchCapacity, sizeof(GpuRaytracingBatch))),
						RHI::ResourceState::CopyDest);
				if (!pData->joints.empty())
					data.joints = builder.Write(builder.Create(RHI::BufferDesc::StructuredBuffer("Mesh Joints", RoundUpCount(pData->joints.size()), sizeof(GpuJointMatrix))),
						RHI::ResourceState::CopyDest);
			},
			[pData](const UploadPassData& data, RGContext& ctx)
			{
				ctx->UpdateBuffer(ctx.Get(data.instances), 0, pData->instances.data(), pData->instances.size() * sizeof(GpuMeshInstance));
				ctx->UpdateBuffer(ctx.Get(data.batches), 0, pData->batches.data(), pData->batches.size() * sizeof(GpuMeshBatch));
				for (RGBuffer args : data.args)
					ctx->UpdateBuffer(ctx.Get(args), 0, pData->args.data(), pData->args.size() * sizeof(uint32));
				for (size_t i = 0; i < data.lights.size(); ++i)
				{
					if (!pData->lights[i].empty())
						ctx->UpdateBuffer(ctx.Get(data.lights[i]), 0, pData->lights[i].data(), pData->lights[i].size() * sizeof(GpuLight));
				}
				if (data.raytracingBatches.IsValid())
					ctx->UpdateBuffer(ctx.Get(data.raytracingBatches), 0, pData->raytracingBatches.data(), pData->raytracingBatches.size() * sizeof(GpuRaytracingBatch));
				if (data.joints.IsValid())
					ctx->UpdateBuffer(ctx.Get(data.joints), 0, pData->joints.data(), pData->joints.size() * sizeof(GpuJointMatrix));
			});

		// The vertices of the animated meshes in their pose, one after the other.
		if (!pData->skinnings.empty())
		{
			struct SkinningPassData { RGBuffer positions, attributes; };
			const SkinningPassData& skinning = graph.AddPass<SkinningPassData>("Mesh Skinning", RGQueue::AsyncCompute,
				[&](RGBuilder& builder, SkinningPassData& data)
				{
					builder.Read(list.pPositions, RHI::ResourceState::NonPixelShaderResource);
					builder.Read(list.pAttributes, RHI::ResourceState::NonPixelShaderResource);
					builder.Read(pData->pSkin, RHI::ResourceState::NonPixelShaderResource);
					builder.Read(upload.joints, RHI::ResourceState::NonPixelShaderResource);
					const uint64 capacity = RoundUpCount(pData->skinnedVertexCount);
					data.positions = builder.Write(builder.Create(RHI::BufferDesc::StructuredBuffer("Mesh Skinned Positions", capacity, sizeof(glm::vec3), true)));
					data.attributes = builder.Write(builder.Create(RHI::BufferDesc::StructuredBuffer("Mesh Skinned Attributes", capacity, sizeof(MeshAttribute), true)));
				},
				[pPipeline = m_pSkinningPipeline, pData, pPositions = list.pPositions, pAttributes = list.pAttributes, joints = upload.joints](
					const SkinningPassData& data, RGContext& ctx)
				{
					MeshSkinningBindings bindings;
					bindings.positions = pPositions;
					bindings.attributes = pAttributes;
					bindings.skin = pData->pSkin;
					bindings.joints = ctx.GetRef(joints);
					bindings.skinnedPositions = ctx.GetRef(data.positions);
					bindings.skinnedAttributes = ctx.GetRef(data.attributes);
					ctx->SetPipeline(*pPipeline);
					for (const MeshUploadData::Skinning& skinning : pData->skinnings)
					{
						if (!skinning.pMesh->uploaded.load(std::memory_order_acquire))
							continue; // Draw skips it too.
						bindings.vertexOffset = skinning.pMesh->vertexOffset;
						bindings.vertexCount = skinning.pMesh->vertexCount;
						bindings.firstJoint = skinning.firstJoint;
						bindings.skinnedOffset = skinning.skinnedOffset;
						ctx->SetBindings(bindings);
						ctx->Dispatch1D(skinning.pMesh->vertexCount, 64);
					}
				});
			for (const std::shared_ptr<MeshDrawList>& pView : lists)
			{
				pView->skinnedPositions = skinning.positions;
				pView->skinnedAttributes = skinning.attributes;
			}
		}

		// Each visible instance is appended to its batch and counted in the batch's draw arguments.
		struct CullPassData { RGBuffer instances, batches, visible, args; };
		for (size_t i = 0; i < lists.size(); ++i)
		{
			MeshDrawList& view = *lists[i];
			const CullPassData& cull = graph.AddPass<CullPassData>("Mesh Culling", RGQueue::AsyncCompute,
				[&](RGBuilder& builder, CullPassData& data)
				{
					data.instances = builder.Read(upload.instances, RHI::ResourceState::NonPixelShaderResource);
					data.batches = builder.Read(upload.batches, RHI::ResourceState::NonPixelShaderResource);
					data.visible = builder.Write(builder.Create(RHI::BufferDesc::StructuredBuffer("Mesh Visible Instances", instanceCapacity, sizeof(uint32), true)));
					data.args = builder.Write(upload.args[i]);
				},
				[pPipeline = m_pCullPipeline, planes = GetFrustumPlanes(view.viewProjection), enabled = pData->cull, count = list.instanceCount](
					const CullPassData& data, RGContext& ctx)
				{
					MeshCullBindings bindings;
					bindings.instances = ctx.GetRef(data.instances);
					bindings.batches = ctx.GetRef(data.batches);
					bindings.visible = ctx.GetRef(data.visible);
					bindings.args = ctx.GetRef(data.args);
					bindings.instanceCount = count;
					bindings.cullEnabled = enabled ? 1u : 0u;
					bindings.plane0 = planes[0];
					bindings.plane1 = planes[1];
					bindings.plane2 = planes[2];
					bindings.plane3 = planes[3];
					bindings.plane4 = planes[4];
					bindings.plane5 = planes[5];
					ctx->SetPipeline(*pPipeline);
					ctx->SetBindings(bindings);
					ctx->Dispatch1D(count, 64);
				});

			view.instances = cull.instances;
			view.visible = cull.visible;
			view.args = cull.args;
			view.lights = upload.lights[i];
		}

		if (!pData->raytracing)
			return;

		// The bottom level structures of meshes that have none yet, from the shared geometry buffers.
		if (!pData->bottomLevelBuilds.empty())
		{
			struct BottomLevelPassData { RGBuffer scratch; };
			graph.AddPass<BottomLevelPassData>("Mesh BLAS Builds", RGQueue::AsyncCompute,
				[&](RGBuilder& builder, BottomLevelPassData& data)
				{
					builder.Read(list.pPositions, RHI::ResourceState::NonPixelShaderResource);
					builder.Read(list.pIndices, RHI::ResourceState::NonPixelShaderResource);
					data.scratch = builder.Write(builder.Create(RHI::BufferDesc::RawBuffer("Mesh BLAS Scratch", RoundUpCount(pData->bottomLevelScratchSize), true)));
					for (const MeshUploadData::BottomLevelBuild& build : pData->bottomLevelBuilds)
						builder.BuildAccelerationStructure(build.pStructure);
					builder.SideEffect(); // The structures are kept for later frames.
				},
				[pData](const BottomLevelPassData& data, RGContext& ctx)
				{
					RHI::Buffer& scratch = ctx.Get(data.scratch);
					for (const MeshUploadData::BottomLevelBuild& build : pData->bottomLevelBuilds)
						ctx->BuildAccelerationStructure(build.inputs, *build.pStructure, scratch, build.scratchOffset);
				});
		}
		if (pData->skinnedScratchSize > 0)
		{
			struct SkinnedPassData { RGBuffer positions, scratch; };
			graph.AddPass<SkinnedPassData>("Mesh Skinned BLAS", RGQueue::AsyncCompute,
				[&](RGBuilder& builder, SkinnedPassData& data)
				{
					data.positions = builder.Read(list.skinnedPositions, RHI::ResourceState::NonPixelShaderResource);
					builder.Read(list.pIndices, RHI::ResourceState::NonPixelShaderResource);
					data.scratch = builder.Write(builder.Create(RHI::BufferDesc::RawBuffer("Mesh Skinned BLAS Scratch", RoundUpCount(pData->skinnedScratchSize), true)));
					for (const MeshUploadData::Skinning& skinning : pData->skinnings)
					{
						if (!skinning.pStructure)
							continue;
						builder.ReadAccelerationStructure(skinning.pBindPose);
						builder.BuildAccelerationStructure(skinning.pStructure);
					}
				},
				[pData, pIndices = list.pIndices](const SkinnedPassData& data, RGContext& ctx)
				{
					for (const MeshUploadData::Skinning& skinning : pData->skinnings)
					{
						if (skinning.pStructure)
							ctx->UpdateAccelerationStructure(MakeSkinnedStructureInputs(*skinning.pMesh, &ctx.Get(data.positions), skinning.skinnedOffset, pIndices.get()),
								*skinning.pBindPose, *skinning.pStructure, ctx.Get(data.scratch));
					}
				});
		}
		if (pData->raytracingInstanceCount == 0)
			return; // No mesh has a structure yet: the shader traces against an empty scene.

		// Every mesh instance with a BLAS becomes a TLAS instance (culled or not: off screen meshes cast shadows too).
		const uint64 raytracingCapacity = RoundUpCount(pData->raytracingInstanceCount);
		struct InstancePassData { RGBuffer raytracingInstances; };
		const InstancePassData& instances = graph.AddPass<InstancePassData>("Mesh Ray Tracing Instances", RGQueue::AsyncCompute,
			[&](RGBuilder& builder, InstancePassData& data)
			{
				builder.Read(upload.instances, RHI::ResourceState::NonPixelShaderResource);
				builder.Read(upload.batches, RHI::ResourceState::NonPixelShaderResource);
				builder.Read(upload.raytracingBatches, RHI::ResourceState::NonPixelShaderResource);
				data.raytracingInstances = builder.Write(builder.Create(RHI::BufferDesc::StructuredBuffer("Mesh Ray Tracing Instances",
					raytracingCapacity, sizeof(RHI::RaytracingInstance), true)));
			},
			[pPipeline = m_pRaytracingPipeline, upload, count = list.instanceCount](const InstancePassData& data, RGContext& ctx)
			{
				MeshRaytracingBindings bindings;
				bindings.instances = ctx.GetRef(upload.instances);
				bindings.batches = ctx.GetRef(upload.batches);
				bindings.raytracingBatches = ctx.GetRef(upload.raytracingBatches);
				bindings.raytracingInstances = ctx.GetRef(data.raytracingInstances);
				bindings.instanceCount = count;
				ctx->SetPipeline(*pPipeline);
				ctx->SetBindings(bindings);
				ctx->Dispatch1D(count, 64);
			});

		// The TLAS, rebuilt every frame: fast to build matters more than fast to trace for a structure used once.
		RHI::AccelerationStructureInputs sizeInputs;
		sizeInputs.type = RHI::AccelerationStructureType::TopLevel;
		sizeInputs.flags = RHI::AccelerationStructureFlags::PreferFastBuild;
		sizeInputs.instanceCount = (uint32)raytracingCapacity; // Sized for the capacity, so the pooled buffer is reused.
		const RHI::AccelerationStructureSizes sizes = RHI::GetDevice()->GetAccelerationStructureSizes(sizeInputs);
		struct TopLevelPassData { RGBuffer instances, scene, scratch; };
		const TopLevelPassData& topLevel = graph.AddPass<TopLevelPassData>("Mesh TLAS", RGQueue::AsyncCompute,
			[&](RGBuilder& builder, TopLevelPassData& data)
			{
				data.instances = builder.Read(instances.raytracingInstances, RHI::ResourceState::NonPixelShaderResource);
				for (const RHI::Ref<RHI::Buffer>& pStructure : pData->usedBottomLevel)
					builder.ReadAccelerationStructure(pStructure);
				data.scene = builder.BuildAccelerationStructure(builder.Create(RHI::BufferDesc::AccelerationStructure("Mesh TLAS", sizes.resultSize)));
				data.scratch = builder.Write(builder.Create(RHI::BufferDesc::RawBuffer("Mesh TLAS Scratch", sizes.scratchSize, true)));
			},
			[count = pData->raytracingInstanceCount](const TopLevelPassData& data, RGContext& ctx)
			{
				RHI::AccelerationStructureInputs inputs;
				inputs.type = RHI::AccelerationStructureType::TopLevel;
				inputs.flags = RHI::AccelerationStructureFlags::PreferFastBuild;
				inputs.pInstances = &ctx.Get(data.instances);
				inputs.instanceCount = count;
				ctx->BuildAccelerationStructure(inputs, ctx.Get(data.scene), ctx.Get(data.scratch));
			});
		for (const std::shared_ptr<MeshDrawList>& pView : lists)
			pView->scene = topLevel.scene;
	}

	void MeshRenderer::Draw(RGContext& context, const MeshDrawList& list)
	{
		if (list.IsEmpty())
			return;

		RHI::CommandContext& ctx = context.GetCommandContext();
		RS_RHI_SCOPED_EVENT(ctx, "Meshes");
		if (list.pPrepassPipeline && list.scene.IsValid())
			DrawBatches(context, list, *list.pPrepassPipeline);
		DrawBatches(context, list, *list.pPipeline);
	}

	void MeshRenderer::DrawBatches(RGContext& context, const MeshDrawList& list, RHI::GraphicsPipeline& pipeline)
	{
		RHI::CommandContext& ctx = context.GetCommandContext();
		ctx.SetPipeline(pipeline);
		ctx.SetPrimitiveTopology(RHI::PrimitiveTopology::TriangleList);
		MeshBindings bindings;
		bindings.indices = list.pIndices;
		bindings.instances = context.GetRef(list.instances);
		bindings.visible = context.GetRef(list.visible);
		bindings.viewProjection = list.viewProjection;
		bindings.eye = list.eye;
		bindings.lights = context.GetRef(list.lights);
		bindings.lightCount = list.lightCount;
		bindings.ambientSky = list.ambientSky;
		bindings.ambientGround = list.ambientGround;
		bindings.shadowBias = list.shadowBias;
		if (list.scene.IsValid())
			bindings.scene = context.GetRef(list.scene); // Unset: an empty scene, nothing is in shadow.
		RHI::Buffer& args = context.Get(list.args);
		for (uint32 i = 0; i < (uint32)list.batches.size(); ++i)
		{
			const MeshDrawList::Batch& batch = list.batches[i];
			const MeshGpuInfo& mesh = *batch.pMesh;
			if (!mesh.uploaded.load(std::memory_order_acquire))
				continue; // Its upload pass has not run yet: drawn from the next frame.
			const MeshMaterial& material = *batch.pMaterial;
			bindings.baseColorTexture = material.pBaseColor;
			bindings.metallicRoughnessTexture = material.pMetallicRoughness;
			bindings.normalTexture = material.pNormal;
			bindings.emissiveTexture = material.pEmissive;
			bindings.baseColor = material.baseColor;
			bindings.emissive = material.emissive;
			bindings.tiling = material.tiling;
			bindings.metallic = material.metallic;
			bindings.roughness = material.roughness;
			bindings.normalStrength = material.normalStrength;
			const bool isSkinned = batch.skinnedOffset != MeshDrawList::Batch::NotSkinned;
			bindings.positions = isSkinned ? context.GetRef(list.skinnedPositions) : list.pPositions;
			bindings.attributes = isSkinned ? context.GetRef(list.skinnedAttributes) : list.pAttributes;
			bindings.vertexOffset = isSkinned ? batch.skinnedOffset : mesh.vertexOffset;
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
		builder.Read(list.lights);
		builder.Read(list.args, RHI::ResourceState::IndirectArgument);
		if (list.skinnedPositions.IsValid())
		{
			builder.Read(list.skinnedPositions);
			builder.Read(list.skinnedAttributes);
		}
		if (list.scene.IsValid())
		{
			builder.ReadAccelerationStructure(list.scene);
			// The rays go through them. Declared, so a later pass that builds them again waits for these draws.
			for (const RHI::Ref<RHI::Buffer>& pStructure : list.skinnedStructures)
				builder.ReadAccelerationStructure(pStructure);
		}
		std::vector<const RHI::Texture*> seen;
		for (const MeshDrawList::Batch& batch : list.batches)
		{
			const MeshMaterial& material = *batch.pMaterial;
			for (const RHI::Ref<RHI::Texture>* ppTexture : { &material.pBaseColor, &material.pMetallicRoughness, &material.pNormal, &material.pEmissive })
			{
				if (std::find(seen.begin(), seen.end(), ppTexture->get()) != seen.end())
					continue;
				seen.push_back(ppTexture->get());
				builder.Read(*ppTexture);
			}
		}
	}
}
