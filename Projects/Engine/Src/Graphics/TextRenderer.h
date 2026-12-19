#pragma once

#include "Types.h"

#include <unordered_map>

#include "Graphics/RHI/RHI.h"
#include "Graphics/Color.h"

#include <ft2build.h>
#include FT_FREETYPE_H

namespace RS
{
	/*
		Renders signed distance field text with FreeType glyphs.
		Usage:
			TextRenderer::Get()->Init();								// After the RHI device is created.
			TextRenderer::Get()->RenderText("Hi", 50, 50, 1.f, color);	// Queue text. Position is in pixels from the bottom left corner.
			TextRenderer::Get()->Render(pContext, pTarget);				// Draw all queued text into pTarget.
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

	public:
		static std::shared_ptr<TextRenderer> Get();

		void Init();
		void Destory();

		bool AddFont(const std::string& fontPath);

		void RenderText(const std::string& txt, uint posX, uint posY, float scale, const glm::vec3& color);

		// Draws the queued text into pRenderTarget. Uses pContext if given, else its own context.
		void Render(RHI::CommandContext* pContext, const RHI::Ref<RHI::Texture>& pRenderTarget);

	private:
		bool CreatePipeline(Format targetFormat);

	private:
		struct RenderItem
		{
			std::string text;
			uint x, y;
			float scale;
			Color32 color;
		};

	private:
		std::unordered_map<char, Character> m_Characters;
		std::vector<RenderItem> m_RenderItems;

		std::unordered_map<std::string, uint> m_FontNameToTextureListIndex;
		// Per font: one texture per glyph. Glyphs without pixels (like space) have no texture.
		std::vector<std::unordered_map<char, RHI::Ref<RHI::Texture>>> m_TextureMapList;

		FT_Library m_pLibrary = nullptr;

		RHI::Ref<RHI::Shader> m_pShader;
		RHI::Ref<RHI::BindingLayout> m_pBindingLayout;
		RHI::Ref<RHI::GraphicsPipeline> m_pPipeline;
		Format m_PipelineFormat = Format::UNKNOWN;
	};
}
