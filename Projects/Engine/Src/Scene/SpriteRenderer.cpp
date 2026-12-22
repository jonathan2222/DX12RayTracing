#include "PreCompiled.h"
#include "Scene/SpriteRenderer.h"

#include "Graphics/RenderCore.h"
#include "Profiler/Profiler.h"
#include "Render/Renderer.h"
#include "Scene/Systems.h"
#include "Scene/UI.h"

#include <glm/gtc/matrix_transform.hpp>

namespace RS
{
	namespace
	{
		using SpriteVertex = SpriteDrawList::Vertex;

		// What Sprite.rshader reads.
		struct SpriteBindings : public RHI::ShaderBindings
		{
			RSE_SCALAR_BINDING(glm::mat4, viewProjection);
			RSE_SCALAR_BINDING(float, distanceRange);	// Text: how many texels the atlas's 0 to 1 are. 0: not text.
			RSE_TEXTURE_BINDING(spriteTexture);
		};
	}

	void SpriteDrawList::AddQuad(const RHI::Ref<RHI::Texture>& pTexture, const glm::mat4& toWorld, const glm::vec2& min, const glm::vec2& max,
		const glm::vec4& color, const glm::vec2& uvMin, const glm::vec2& uvMax)
	{
		if (batches.empty() || batches.back().pTexture != pTexture)
			batches.push_back({ pTexture, (uint32)vertices.size(), 0 });
		static const glm::vec2 s_Corners[6] = { {0.f, 1.f}, {1.f, 1.f}, {1.f, 0.f}, {0.f, 1.f}, {1.f, 0.f}, {0.f, 0.f} };
		for (const glm::vec2& corner : s_Corners)
			vertices.push_back({ glm::vec3(toWorld * glm::vec4(glm::mix(min, max, corner), 0.f, 1.f)), color, glm::mix(uvMin, uvMax, corner) });
		batches.back().vertexCount += 6;
	}

	void SpriteDrawList::AddRectangle(const RHI::Ref<RHI::Texture>& pTexture, const glm::mat4& toWorld, const glm::vec2& min, const glm::vec2& max,
		const glm::vec4& color, const glm::vec2& uvMin, const glm::vec2& uvMax)
	{
		if (!pTexture)
			return;
		AddQuad(pTexture, toWorld, min, max, color, uvMin, uvMax);
		++spriteCount;
	}

	void SpriteDrawList::AddText(const TextLayout& text, const glm::mat4& toWorld, const glm::vec4& color)
	{
		for (const TextLayout::Glyph& glyph : text.glyphs)
			AddQuad(nullptr, toWorld, glyph.min, glyph.max, color, glyph.uvMin, glyph.uvMax);
		if (!text.glyphs.empty())
			++spriteCount;
	}

	void SpriteDrawList::Finish()
	{
		const bool hasText = std::any_of(batches.begin(), batches.end(), [](const Batch& batch) { return !batch.pTexture; });
		pFontAtlas = hasText ? Renderer::Get()->GetFonts().GetAtlas() : nullptr;
	}

	WorldText MakeWorldText(const TextComponent& text)
	{
		WorldText result;
		result.layout = Renderer::Get()->GetFonts().Layout(text.text, UI::MakeTextStyle(text, text.wrap ? text.wrapWidth : 0.f));
		result.topLeft = result.layout.size * glm::vec2(-UI::GetFraction(text.align), UI::GetFraction(text.verticalAlign));
		return result;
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
		return true;
	}

	void SpriteRenderer::Release()
	{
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

		// The visible sprites and texts, in draw order.
		struct Item { const SpriteComponent* pSprite; const TextComponent* pText; glm::mat4 world; float depth; };
		std::vector<Item> items;
		level.ForEachInDrawOrder([&](ECS::Entity entity, const Layer& layer, uint32)
			{
				if (!layer.visible)
					return;
				const SpriteComponent* pSprite = registry.TryGet<SpriteComponent>(entity);
				if (pSprite && (!pSprite->visible || pSprite->color.a <= 0.f))
					pSprite = nullptr;
				const TextComponent* pText = registry.TryGet<TextComponent>(entity);
				if (pText && (!pText->visible || pText->color.a <= 0.f || pText->text.empty() || registry.Has<UIElementComponent>(entity)))
					pText = nullptr;
				if (!pSprite && !pText)
					return;
				const glm::mat4 world = GetRenderMatrix(registry, entity);
				const float depth = glm::dot(glm::vec3(world[3]) - options.cameraPosition, options.cameraForward);
				items.push_back({ pSprite, pText, world, depth });
			});

		const bool backToFront = options.order == SpriteRenderOptions::Order::BackToFront;
		if (backToFront) // Stable, so sprites at the same depth keep their draw order.
			std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.depth > b.depth; });

		const bool depthTest = backToFront && options.depthTest && m_pDepthPipeline;
		list.pPipeline = depthTest ? m_pDepthPipeline : m_pPipeline;
		list.viewProjection = viewProjection;
		list.vertices.reserve(items.size() * 6);
		TextureCache& textures = Renderer::Get()->GetTextures();

		// Build the vertices, and the runs of sprites that share a texture. Texture rows and text go down, Y goes up.
		for (const Item& item : items)
		{
			if (const SpriteComponent* pSprite = item.pSprite)
			{
				const glm::vec2 topLeft = pSprite->size * glm::vec2(-0.5f, 0.5f);
				list.AddRectangle(pSprite->texture.empty() ? textures.GetWhite() : textures.Get(pSprite->texture), item.world, topLeft, -topLeft, pSprite->color);
			}
			if (item.pText)
			{
				const WorldText text = MakeWorldText(*item.pText);
				const glm::mat4 toWorld = item.world * glm::translate(glm::mat4(1.f), glm::vec3(text.topLeft, 0.f)) * glm::scale(glm::mat4(1.f), glm::vec3(1.f, -1.f, 1.f));
				list.AddText(text.layout, toWorld, item.pText->color);
			}
		}
		list.Finish();

		m_LastSpriteCount = list.spriteCount;
		m_LastDrawCount = (uint32)list.batches.size();
		return list;
	}

	SpriteDrawList SpriteRenderer::MakeList(const glm::mat4& viewProjection) const
	{
		SpriteDrawList list;
		list.pPipeline = m_pPipeline;
		list.viewProjection = viewProjection;
		return list;
	}

	SpriteDrawList SpriteRenderer::ExtractUI(const Level& level, const UILayout& layout, const glm::mat4& viewProjection) const
	{
		SpriteDrawList list = MakeList(viewProjection);
		if (!m_pPipeline)
			return list;

		RS_PROFILE_SCOPE_G("Scene", "Extract UI", 0);
		const ECS::Registry& registry = level.GetRegistry();
		TextureCache& textures = Renderer::Get()->GetTextures();
		const auto getTexture = [&](const std::string& name) -> const RHI::Ref<RHI::Texture>& { return name.empty() ? textures.GetWhite() : textures.Get(name); };
		const glm::mat4 identity(1.f);
		for (const UILayout::Item& item : layout.items)
		{
			if (!item.isVisible)
				continue;
			const UIRect& rect = item.rect;
			const glm::vec2 size = rect.GetSize();
			const UIButtonComponent* pButton = registry.TryGet<UIButtonComponent>(item.entity);
			if (const UIImageComponent* pImage = registry.TryGet<UIImageComponent>(item.entity); pImage && size.x > 0.f && size.y > 0.f)
			{
				const glm::vec4 color = pButton ? UI::GetButtonColor(*pButton, registry.TryGet<UIButtonStateComponent>(item.entity), pImage->color) : pImage->color;
				if (color.a > 0.f)
					list.AddRectangle(getTexture(pImage->texture), identity, rect.min, rect.max, color);
			}
			if (const UIProgressBarComponent* pBar = registry.TryGet<UIProgressBarComponent>(item.entity); pBar && pBar->color.a > 0.f)
			{
				const UIRect filled = UI::GetFilledPart(*pBar, rect);
				if (filled.GetSize().x > 0.f && filled.GetSize().y > 0.f)
					list.AddRectangle(getTexture(pBar->texture), identity, filled.min, filled.max, pBar->color, (filled.min - rect.min) / size, (filled.max - rect.min) / size);
			}
			if (const TextComponent* pText = registry.TryGet<TextComponent>(item.entity); pText && pText->visible && pText->color.a > 0.f && !pText->text.empty())
			{
				const TextLayout text = Renderer::Get()->GetFonts().Layout(pText->text, UI::MakeTextStyle(*pText, pText->wrap ? size.x : 0.f));
				const glm::vec2 position = rect.min + (size - text.size) * glm::vec2(UI::GetFraction(pText->align), UI::GetFraction(pText->verticalAlign));
				list.AddText(text, glm::translate(identity, glm::vec3(position, 0.f)), pText->color);
			}
		}
		list.Finish();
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
			RHI::Texture* pTexture = batch.pTexture ? batch.pTexture.get() : list.pFontAtlas.get();
			if (!pTexture)
				continue;
			bindings.spriteTexture = pTexture;
			bindings.distanceRange = batch.pTexture ? 0.f : (float)FontCache::Spread * 2.f;
			context.SetBindings(bindings);
			context.Draw(batch.vertexCount, batch.firstVertex);
		}
	}

	void SpriteRenderer::DeclareReads(RGBuilder& builder, const SpriteDrawList& list)
	{
		if (list.IsEmpty())
			return;
		for (const SpriteDrawList::Batch& batch : list.batches)
		{
			if (batch.pTexture)
				builder.Read(batch.pTexture);
		}
		if (list.pFontAtlas)
			builder.Read(list.pFontAtlas);
	}
}
