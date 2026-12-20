#include "PreCompiled.h"
#include "Scene/SpriteRenderer.h"

#include "Core/CorePlatform.h"
#include "Graphics/RenderCore.h"
#include "Profiler/Profiler.h"

#include <filesystem>

namespace RS
{
	namespace
	{
		struct SpriteVertex
		{
			glm::vec3 position;
			glm::vec4 color;
			glm::vec2 uv;
		};

		struct Param
		{
			static const uint32 ViewData = 0;	// Push constants b0
			static const uint32 Texture = 1;	// SRV table t0
		};
	}

	bool SpriteRenderer::Init(Format targetFormat, Format depthFormat)
	{
		RHI::Device* pDevice = RHI::GetDevice();
		RS_ASSERT(pDevice, "SpriteRenderer: the RHI device must be created first.");

		RHI::BindingLayoutDesc layoutDesc;
		layoutDesc.name = "Sprite Binding Layout";
		layoutDesc.parameters.resize(2);
		layoutDesc.parameters[Param::ViewData] = RHI::BindingParameter::PushConstants(0, 16, 0, RHI::ShaderVisibility::Vertex);
		layoutDesc.parameters[Param::Texture] = RHI::BindingParameter::Table({ RHI::DescriptorRange::SRV(0, 1, 0) }, RHI::ShaderVisibility::Pixel);
		layoutDesc.staticSamplers.push_back({ RenderCore::SamplerLinearClamp, 0 });
		m_pBindingLayout = pDevice->CreateBindingLayout(layoutDesc);
		if (!m_pBindingLayout)
		{
			RS_LOG_ERROR("SpriteRenderer: failed to create the binding layout. Sprites will not render.");
			return false;
		}

		RHI::ShaderDesc shaderDesc;
		shaderDesc.path = "Sprite.hlsl";
		shaderDesc.isInternalPath = true;
		shaderDesc.typeFlags = ShaderTypeFlag::Pixel | ShaderTypeFlag::Vertex;
		RHI::Ref<RHI::Shader> pShader = pDevice->CreateShader(shaderDesc);
		if (!pShader)
		{
			RS_LOG_ERROR("SpriteRenderer: failed to compile '{}'. Sprites will not render.", shaderDesc.path);
			return false;
		}

		RHI::GraphicsPipelineDesc pipelineDesc;
		pipelineDesc.name = "Sprite Pipeline";
		pipelineDesc.shader = pShader;
		pipelineDesc.bindingLayout = m_pBindingLayout;
		pipelineDesc.blendState = RenderCore::BlendTraditional;
		pipelineDesc.depthStencilState = RenderCore::DepthStateDisabled;
		pipelineDesc.rasterizerState = RenderCore::RasterizerTwoSided;
		pipelineDesc.inputLayout = {
			{ "POSITION", 0, Format::RGB32_FLOAT, 0, offsetof(SpriteVertex, position), RHI::InputClassification::PerVertex, 0 },
			{ "COLOR", 0, Format::RGBA32_FLOAT, 0, offsetof(SpriteVertex, color), RHI::InputClassification::PerVertex, 0 },
			{ "UV", 0, Format::RG32_FLOAT, 0, offsetof(SpriteVertex, uv), RHI::InputClassification::PerVertex, 0 },
		};
		pipelineDesc.renderTargetFormats = { targetFormat };
		m_pPipeline = pDevice->CreateGraphicsPipeline(pipelineDesc);
		if (!m_pPipeline)
		{
			RS_LOG_ERROR("SpriteRenderer: failed to create the pipeline. Sprites will not render.");
			return false;
		}

		if (depthFormat != Format::UNKNOWN)
		{
			pipelineDesc.name = "Sprite Pipeline (Depth)";
			pipelineDesc.depthStencilState = RenderCore::DepthStateReadWrite;
			pipelineDesc.depthStencilFormat = depthFormat;
			m_pDepthPipeline = pDevice->CreateGraphicsPipeline(pipelineDesc);
			if (!m_pDepthPipeline)
				RS_LOG_ERROR("SpriteRenderer: failed to create the depth tested pipeline. 3D views draw without a depth test.");
		}

		const uint32 white = 0xFFFFFFFF;
		m_pWhiteTexture = pDevice->CreateTexture2D("Sprite White", 1, 1, Format::RGBA8_UNORM, &white);
		return true;
	}

	void SpriteRenderer::Release()
	{
		m_Textures.clear();
		m_pWhiteTexture.reset();
		m_pPipeline.reset();
		m_pDepthPipeline.reset();
		m_pBindingLayout.reset();
	}

	void SpriteRenderer::Render(RHI::CommandContext& context, const Level& level, const glm::mat4& viewProjection,
		const SpriteRenderOptions& options)
	{
		m_LastSpriteCount = 0;
		m_LastDrawCount = 0;
		if (!m_pPipeline)
			return;

		RS_PROFILE_SCOPE_G("Scene", "Sprites", 0);
		const ECS::Registry& registry = level.GetRegistry();

		// The visible sprites, in draw order.
		struct Item { const SpriteComponent* pSprite; glm::mat4 world; float depth; };
		std::vector<Item> items;
		level.ForEachInDrawOrder([&](ECS::Entity entity, const Layer& layer, uint32)
			{
				if (!layer.visible)
					return;
				const SpriteComponent* pSprite = registry.TryGet<SpriteComponent>(entity);
				if (!pSprite || !pSprite->visible || pSprite->color.a <= 0.f)
					return;
				const WorldTransformComponent* pWorld = registry.TryGet<WorldTransformComponent>(entity);
				const glm::mat4 world = pWorld ? pWorld->matrix : glm::mat4(1.f);
				const float depth = glm::dot(glm::vec3(world[3]) - options.cameraPosition, options.cameraForward);
				items.push_back({ pSprite, world, depth });
			});

		const bool backToFront = options.order == SpriteRenderOptions::Order::BackToFront;
		if (backToFront) // Stable, so sprites at the same depth keep their draw order.
			std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.depth > b.depth; });

		// Build the vertices, and the runs of sprites that share a texture.
		struct Batch { RHI::Texture* pTexture; uint32 firstVertex; uint32 vertexCount; };
		std::vector<SpriteVertex> vertices;
		std::vector<Batch> batches;
		vertices.reserve(items.size() * 6);

		static const glm::vec2 corners[6] = { {-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, 0.5f} };
		for (const Item& item : items)
		{
			const SpriteComponent* pSprite = item.pSprite;
			RHI::Texture* pTexture = pSprite->texture.empty() ? m_pWhiteTexture.get() : GetTexture(pSprite->texture);
			if (batches.empty() || batches.back().pTexture != pTexture)
				batches.push_back({ pTexture, (uint32)vertices.size(), 0 });

			for (const glm::vec2& corner : corners)
			{
				SpriteVertex vertex;
				vertex.position = glm::vec3(item.world * glm::vec4(corner * pSprite->size, 0.f, 1.f));
				vertex.color = pSprite->color;
				vertex.uv = glm::vec2(corner.x + 0.5f, 0.5f - corner.y); // Texture rows go down, Y goes up.
				vertices.push_back(vertex);
			}
			batches.back().vertexCount += 6;
			++m_LastSpriteCount;
		}

		if (vertices.empty())
			return;

		RS_RHI_SCOPED_EVENT(context, "Sprites");
		const bool depthTest = backToFront && options.depthTest && m_pDepthPipeline;
		context.SetPipeline(depthTest ? *m_pDepthPipeline : *m_pPipeline);
		const glm::mat4 viewProjectionT = glm::transpose(viewProjection); // Shaders use row-major packing.
		context.SetPushConstants(Param::ViewData, viewProjectionT);
		context.SetDynamicVertexBuffer(0, vertices.size(), sizeof(SpriteVertex), vertices.data());
		for (const Batch& batch : batches)
		{
			context.SetShaderResource(Param::Texture, 0, *batch.pTexture);
			context.Draw(batch.vertexCount, batch.firstVertex);
			++m_LastDrawCount;
		}
	}

	RHI::Texture* SpriteRenderer::GetTexture(const std::string& path)
	{
		auto it = m_Textures.find(path);
		if (it != m_Textures.end())
			return it->second.get();

		RHI::Device* pDevice = RHI::GetDevice();
		RHI::Ref<RHI::Texture> pTexture;
		// The application's assets first, then the engine's.
		const bool inProject = std::filesystem::exists(Engine::GetDataFilePath(false) + RS_TEXTURE_PATH + path);
		const bool inEngine = !inProject && std::filesystem::exists(Engine::GetDataFilePath(true) + RS_TEXTURE_PATH + path);
		std::unique_ptr<CorePlatform::Image> pImage;
		if (inProject || inEngine)
			pImage = CorePlatform::LoadImageData(path, Format::RGBA8_UNORM, CorePlatform::ImageFlag::NONE, inEngine);
		if (pImage && pImage->pData)
			pTexture = pDevice->CreateTexture2D(path, pImage->width, pImage->height, pImage->format, pImage->pData);
		if (!pTexture)
		{
			RS_LOG_WARNING("SpriteRenderer: could not load the texture '{}'. It is drawn magenta.", path);
			const uint32 magenta = 0xFFFF00FF;
			pTexture = pDevice->CreateTexture2D(path + " (missing)", 1, 1, Format::RGBA8_UNORM, &magenta);
		}
		RHI::Texture* pResult = pTexture.get();
		m_Textures[path] = std::move(pTexture);
		return pResult;
	}
}
