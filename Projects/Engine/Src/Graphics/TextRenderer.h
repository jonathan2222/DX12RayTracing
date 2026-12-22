#pragma once

#include "Types.h"

#include <unordered_map>

#include "Graphics/RHI/RHI.h"
#include "Graphics/Color.h"
#include "Render/RenderGraph.h"

#include <ft2build.h>
#include FT_FREETYPE_H

namespace RS
{
	/*
		Renders signed distance field text with FreeType glyphs.
		Usage:
			TextRenderer::Get()->Init();								// After the RHI device is created.
			TextRenderer::Get()->RenderText("Hi", 50, 50, 1.f, color);	// Queue text. Position is in pixels from the bottom left corner.
			auto items = TextRenderer::Get()->TakeRenderItems();		// Game thread: the queued text, for a pass.
			TextRenderer::Get()->DeclareReads(builder, items);			// Game thread, in the pass setup: the glyph textures.
			TextRenderer::Get()->Render(context, pTarget, items);		// Render thread, in the pass: draw it into pTarget.
		Fonts are added before rendering starts; after that the glyphs are only read, so passes can draw while the game
		thread queues the next frame's text.
	*/
	class TextRenderer
	{
	public:
		struct Character
		{
			int SizeX;
			int SizeY;
			int BearingX;
			int BearingY;
			uint Advance;
		};

		struct RenderItem
		{
			std::string text;
			float x = 0.f, y = 0.f;
			float scale = 1.f;	// 1: FontSize.
			Color32 color;
		};

		static constexpr float FontSize = 48.f;	// Pixels.

	public:
		static std::shared_ptr<TextRenderer> Get();

		void Init();
		void Destory();

		bool AddFont(const std::string& fontPath);

		void RenderText(const std::string& txt, uint posX, uint posY, float scale, const glm::vec3& color);

		// How far the text goes to the right, in pixels. 0 before Init.
		float MeasureText(const std::string& text, float scale) const;

		// The text queued since the last call.
		std::vector<RenderItem> TakeRenderItems();
		// Declares the glyph textures 'items' use, for the render graph pass that draws them.
		void DeclareReads(RGBuilder& builder, const std::vector<RenderItem>& items) const;
		// Draws 'items' into pRenderTarget. Render thread, inside a pass.
		void Render(RHI::CommandContext& context, const RHI::Ref<RHI::Texture>& pRenderTarget, const std::vector<RenderItem>& items);

	private:
		bool CreatePipeline(Format targetFormat);

	private:
		std::unordered_map<char, Character> m_Characters;
		std::vector<RenderItem> m_RenderItems;

		std::unordered_map<std::string, uint> m_FontNameToTextureListIndex;
		// Per font: one texture per glyph. Glyphs without pixels (like space) have no texture.
		std::vector<std::unordered_map<char, RHI::Ref<RHI::Texture>>> m_TextureMapList;

		FT_Library m_pLibrary = nullptr;

		// Render thread only.
		RHI::Ref<RHI::Shader> m_pShader;
		RHI::Ref<RHI::BindingLayout> m_pBindingLayout;
		RHI::Ref<RHI::GraphicsPipeline> m_pPipeline;
		Format m_PipelineFormat = Format::UNKNOWN;
	};
}
