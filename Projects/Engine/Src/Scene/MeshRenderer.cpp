#include "PreCompiled.h"
#include "Scene/MeshRenderer.h"

#include "Graphics/RenderCore.h"
#include "Profiler/Profiler.h"
#include "Render/Renderer.h"
#include "Scene/Components.h"

namespace RS
{
	namespace
	{
		// What Mesh.rshader reads.
		struct MeshBindings : public RHI::ShaderBindings
		{
			RSE_BUFFER_BINDING(positions);
			RSE_BUFFER_BINDING(attributes);
			RSE_BUFFER_BINDING(indices);
			RSE_TEXTURE_BINDING(albedo);
			RSE_SCALAR_BINDING(glm::mat4, viewProjection);
			RSE_SCALAR_BINDING(glm::mat4, world);
			RSE_SCALAR_BINDING(glm::vec4, color);
			RSE_SCALAR_BINDING(glm::vec3, lightDirection);
			RSE_SCALAR_BINDING(float, ambient);
			RSE_SCALAR_BINDING(uint32, vertexOffset);
			RSE_SCALAR_BINDING(uint32, indexOffset);
		};
	}

	bool MeshRenderer::Init(Format targetFormat, Format depthFormat)
	{
		RHI::Device* pDevice = RHI::GetDevice();
		RS_ASSERT(pDevice, "MeshRenderer: the RHI device must be created first.");
		if (!pDevice->GetCapabilities().supportsBindlessResources)
		{
			RS_LOG_ERROR("MeshRenderer: the GPU has no bindless support. Meshes will not render.");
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
	}

	MeshDrawList MeshRenderer::Extract(const Level& level, const glm::mat4& viewProjection, const MeshRenderOptions& options)
	{
		RS_PROFILE_SCOPE_G("Renderer", "Extract Meshes", 0);
		MeshDrawList list;
		m_LastMeshCount = 0;
		if (!m_pPipeline)
			return list;

		Renderer* pRenderer = Renderer::Get();
		MeshRegistry& meshes = pRenderer->GetMeshes();
		TextureCache& textures = pRenderer->GetTextures();
		const ECS::Registry& registry = level.GetRegistry();
		level.ForEachInDrawOrder([&](ECS::Entity entity, const Layer& layer, uint32)
			{
				if (!layer.visible)
					return;
				const MeshComponent* pMesh = registry.TryGet<MeshComponent>(entity);
				if (!pMesh || !pMesh->visible || pMesh->mesh.empty())
					return;
				std::shared_ptr<const MeshGpuInfo> pInfo = meshes.GetInfo(meshes.Load(pMesh->mesh));
				if (!pInfo)
					return; // Could not be loaded (logged once).
				const WorldTransformComponent* pWorld = registry.TryGet<WorldTransformComponent>(entity);

				MeshDrawList::Item item;
				item.pMesh = std::move(pInfo);
				item.pTexture = pMesh->texture.empty() ? textures.GetWhite() : textures.Get(pMesh->texture);
				item.world = pWorld ? pWorld->matrix : glm::mat4(1.f);
				item.color = pMesh->color;
				list.items.push_back(std::move(item));
			});

		list.pPipeline = options.depthTest && m_pDepthPipeline ? m_pDepthPipeline : m_pPipeline;
		list.pPositions = meshes.GetPositionBuffer();
		list.pAttributes = meshes.GetAttributeBuffer();
		list.pIndices = meshes.GetIndexBuffer();
		list.viewProjection = viewProjection;
		list.lightDirection = glm::normalize(options.lightDirection);
		list.ambient = options.ambient;
		m_LastMeshCount = (uint32)list.items.size();
		return list;
	}

	void MeshRenderer::Draw(RHI::CommandContext& context, const MeshDrawList& list)
	{
		if (list.IsEmpty())
			return;

		RS_RHI_SCOPED_EVENT(context, "Meshes");
		context.SetPipeline(*list.pPipeline);
		context.SetPrimitiveTopology(RHI::PrimitiveTopology::TriangleList);
		MeshBindings bindings;
		bindings.positions = list.pPositions;
		bindings.attributes = list.pAttributes;
		bindings.indices = list.pIndices;
		bindings.viewProjection = list.viewProjection;
		bindings.lightDirection = list.lightDirection;
		bindings.ambient = list.ambient;
		for (const MeshDrawList::Item& item : list.items)
		{
			const MeshGpuInfo& mesh = *item.pMesh;
			if (!mesh.uploaded.load(std::memory_order_acquire))
				continue; // Its upload pass has not run yet: drawn from the next frame.
			bindings.albedo = item.pTexture;
			bindings.world = item.world;
			bindings.color = item.color;
			bindings.vertexOffset = mesh.vertexOffset;
			for (const Submesh& submesh : mesh.submeshes)
			{
				bindings.indexOffset = mesh.indexOffset + submesh.indexOffset;
				context.SetBindings(bindings);
				context.Draw(submesh.indexCount);
			}
		}
	}

	void MeshRenderer::DeclareReads(RGBuilder& builder, const MeshDrawList& list)
	{
		if (list.IsEmpty())
			return;
		builder.Read(list.pPositions);
		builder.Read(list.pAttributes);
		builder.Read(list.pIndices);
		for (const MeshDrawList::Item& item : list.items)
			builder.Read(item.pTexture);
	}
}
