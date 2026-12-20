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
		using SpriteVertex = SpriteDrawList::Vertex;

		// What Sprite.rshader reads.
		struct SpriteBindings : public RHI::ShaderBindings
		{
			RSE_SCALAR_BINDING(glm::mat4, viewProjection);
			RSE_TEXTURE_BINDING(spriteTexture);
		};
	}

	bool SpriteRenderer::Init(Format targetFormat, Format depthFormat)
	{
		RHI::Device* pDevice = RHI::GetDevice();
		RS_ASSERT(pDevice, "SpriteRenderer: the RHI device must be created first.");

		RHI::ShaderDesc shaderDesc;
		shaderDesc.path = "Sprite.rshader";
		shaderDesc.bindings = &RHI::ShaderBindingLayout::Get<SpriteBindings>();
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
		pipelineDesc.shader = pShader; // No binding layout: .rshader pipelines use the device's bindless layout.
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
	}

	SpriteDrawList SpriteRenderer::Extract(const Level& level, const glm::mat4& viewProjection, const SpriteRenderOptions& options)
	{
		m_LastSpriteCount = 0;
		m_LastDrawCount = 0;
		SpriteDrawList list;
		if (!m_pPipeline)
			return list;

		RS_PROFILE_SCOPE_G("Scene", "Extract Sprites", 0);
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

		const bool depthTest = backToFront && options.depthTest && m_pDepthPipeline;
		list.pPipeline = depthTest ? m_pDepthPipeline : m_pPipeline;
		list.viewProjection = viewProjection;
		list.vertices.reserve(items.size() * 6);

		// Build the vertices, and the runs of sprites that share a texture.
		static const glm::vec2 corners[6] = { {-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, 0.5f} };
		for (const Item& item : items)
		{
			const SpriteComponent* pSprite = item.pSprite;
			const RHI::Ref<RHI::Texture>& pTexture = pSprite->texture.empty() ? m_pWhiteTexture : GetTexture(pSprite->texture);
			if (list.batches.empty() || list.batches.back().pTexture != pTexture)
				list.batches.push_back({ pTexture, (uint32)list.vertices.size(), 0 });

			for (const glm::vec2& corner : corners)
			{
				SpriteVertex vertex;
				vertex.position = glm::vec3(item.world * glm::vec4(corner * pSprite->size, 0.f, 1.f));
				vertex.color = pSprite->color;
				vertex.uv = glm::vec2(corner.x + 0.5f, 0.5f - corner.y); // Texture rows go down, Y goes up.
				list.vertices.push_back(vertex);
			}
			list.batches.back().vertexCount += 6;
			++list.spriteCount;
		}

		m_LastSpriteCount = list.spriteCount;
		m_LastDrawCount = (uint32)list.batches.size();
		return list;
	}

	void SpriteRenderer::Draw(RHI::CommandContext& context, const SpriteDrawList& list)
	{
		if (list.IsEmpty())
			return;

		RS_RHI_SCOPED_EVENT(context, "Sprites");
		context.SetPipeline(*list.pPipeline);
		context.SetDynamicVertexBuffer(0, list.vertices.size(), sizeof(SpriteVertex), list.vertices.data());
		SpriteBindings bindings;
		bindings.viewProjection = list.viewProjection;
		for (const SpriteDrawList::Batch& batch : list.batches)
		{
			bindings.spriteTexture = batch.pTexture.get();
			context.SetBindings(bindings);
			context.Draw(batch.vertexCount, batch.firstVertex);
		}
	}

	void SpriteRenderer::DeclareReads(RGBuilder& builder, const SpriteDrawList& list)
	{
		if (list.IsEmpty())
			return;
		for (const SpriteDrawList::Batch& batch : list.batches)
			builder.Read(batch.pTexture);
	}

	const RHI::Ref<RHI::Texture>& SpriteRenderer::GetTexture(const std::string& path)
	{
		auto it = m_Textures.find(path);
		if (it != m_Textures.end())
			return it->second;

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
		return m_Textures[path] = std::move(pTexture);
	}
}
