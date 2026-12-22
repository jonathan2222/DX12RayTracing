#pragma once

#include "Graphics/RHI/RHI.h"
#include "Maths/GLMDefines.h"

#include <glm/glm.hpp>

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace RS
{
	// The characters of UTF-8 text. What is not valid UTF-8 becomes U+FFFD.
	std::u32string DecodeUtf8(const std::string& text);

	struct TextStyle
	{
		std::string	font;				// File in the Fonts folder (the application's, else the engine's). Empty: the default.
		float		size = 48.f;		// The height of the font. Lengths of the layout are in the same unit.
		float		align = 0.f;		// Where shorter lines go: 0 left, 0.5 in the middle, 1 right.
		float		wrapWidth = 0.f;	// Lines are broken to fit in it. 0: only at '\n'.
		float		lineSpacing = 1.f;	// 2: twice the distance that the font asks for.
	};

	// Where each letter goes. (0, 0) is the top left corner of the text, and Y goes down.
	struct TextLayout
	{
		struct Glyph
		{
			glm::vec2 min;				// A little larger than the letter, for its smooth edge.
			glm::vec2 max;
			glm::vec2 uvMin;			// Texels in the atlas.
			glm::vec2 uvMax;
		};
		std::vector<Glyph>	glyphs;		// Without those that show nothing, such as spaces.
		glm::vec2			size = glm::vec2(0.f);	// With 'wrapWidth', that is its width.
		uint32				lineCount = 0;
	};

	/*
		The letters of every font, made the first time they are used, in one texture: an atlas of distance fields. A texel says
		how far it is from the edge of the letter, so a letter can be drawn at any size (SpriteDrawList::AddText).

		The one to use is Renderer::GetFonts(). Game thread only. Layouts can also be made without a graphics device.
	*/
	class FontCache
	{
	public:
		inline static constexpr const char* DefaultFont = "arial.ttf";
		static constexpr uint32 GlyphSize = 64;		// Pixels per em in the atlas.
		static constexpr uint32 Spread = 8;			// How many texels from an edge the distances go.

		FontCache();
		~FontCache();
		FontCache(const FontCache&) = delete;
		FontCache& operator=(const FontCache&) = delete;

		TextLayout Layout(const std::string& text, const TextStyle& style);

		// The atlas with every letter that was laid out so far. When there are new ones it is a new texture. Glyphs keep their
		// place in it. Null if there is no letter yet.
		const RHI::Ref<RHI::Texture>& GetAtlas();
		uint32 GetGlyphCount() const { return m_GlyphCount; }

		// Forgets every font.
		void Clear();

	private:
		struct Glyph
		{
			uint32		index = 0;			// In the face.
			float		advance = 0.f;		// These are in pixels of GlyphSize.
			glm::vec2	offset = glm::vec2(0.f);	// Of the top left corner from the pen, Y down.
			glm::vec2	size = glm::vec2(0.f);
			glm::vec2	uv = glm::vec2(0.f);
			const void*	pFont = nullptr;	// The one that had it.
		};
		struct Font;

		Font* GetFont(const std::string& name);		// Null if not even the default font can be loaded.
		const Glyph& GetGlyph(Font& font, char32_t character);
		bool AddToAtlas(const uint8* pPixels, int pitch, uint32 width, uint32 height, glm::vec2& outPosition);
		float GetKerning(const Glyph& left, const Glyph& right) const;

		static constexpr uint32 AtlasWidth = 2048;
		static constexpr uint32 MaxAtlasHeight = 8192;

		struct Library;
		std::unique_ptr<Library> m_pLibrary;	// FreeType's.
		std::unordered_map<std::string, std::unique_ptr<Font>> m_Fonts;

		std::vector<uint8> m_Atlas;
		uint32 m_AtlasHeight = 0;
		glm::uvec2 m_Next = glm::uvec2(0);		// Where the next letter goes: they are put in rows.
		uint32 m_RowHeight = 0;
		uint32 m_GlyphCount = 0;
		bool m_IsFull = false;
		bool m_IsChanged = false;
		RHI::Ref<RHI::Texture> m_pTexture;
	};
}
