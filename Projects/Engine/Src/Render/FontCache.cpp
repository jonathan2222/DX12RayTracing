#include "PreCompiled.h"
#include "Render/FontCache.h"

#include "Core/Engine.h"
#include "Profiler/Profiler.h"

#include <ft2build.h>
#include FT_FREETYPE_H

#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>

namespace RS
{
	namespace
	{
		constexpr char32_t ReplacementCharacter = 0xFFFD;

		// Characters of scripts without spaces: a line can be broken next to each of them.
		bool IsIdeograph(char32_t c)
		{
			return (c >= 0x2E80 && c < 0xA4D0) || (c >= 0xF900 && c < 0xFB00) || (c >= 0xFF00 && c < 0xFFEF) || (c >= 0x20000 && c < 0x32000);
		}

		bool IsSpace(char32_t c) { return c == U' ' || c == U'\t'; }
	}

	std::u32string DecodeUtf8(const std::string& text)
	{
		std::u32string result;
		result.reserve(text.size());
		for (size_t i = 0; i < text.size();)
		{
			const uint8 first = (uint8)text[i++];
			if (first < 0x80)
			{
				result.push_back(first);
				continue;
			}
			const int following = first >= 0xF0 && first < 0xF5 ? 3 : first >= 0xE0 && first < 0xF0 ? 2 : first >= 0xC2 && first < 0xE0 ? 1 : 0;
			char32_t character = first & (0x3F >> following);
			int count = 0;
			while (count < following && i < text.size() && ((uint8)text[i] & 0xC0) == 0x80)
			{
				character = (character << 6) | ((uint8)text[i++] & 0x3F);
				++count;
			}
			static constexpr char32_t s_Smallest[4] = { 0, 0x80, 0x800, 0x10000 };
			const bool isValid = following > 0 && count == following && character >= s_Smallest[following] && character <= 0x10FFFF &&
				!(character >= 0xD800 && character < 0xE000);
			result.push_back(isValid ? character : ReplacementCharacter);
		}
		return result;
	}

	struct FontCache::Library
	{
		FT_Library pLibrary = nullptr;
		~Library()
		{
			if (pLibrary)
				FT_Done_FreeType(pLibrary);
		}
	};

	struct FontCache::Font
	{
		std::string name;
		std::vector<char> data;		// The file. FreeType reads it as long as there is a face.
		FT_Face pFace = nullptr;	// Null: it could not be loaded, and the default one is used.
		float ascent = 0.f;			// In pixels of GlyphSize.
		float lineHeight = 0.f;
		std::unordered_map<char32_t, Glyph> glyphs;

		~Font()
		{
			if (pFace)
				FT_Done_Face(pFace);
		}
	};

	FontCache::FontCache() = default;
	FontCache::~FontCache() { Clear(); }

	void FontCache::Clear()
	{
		m_Fonts.clear(); // Before the library.
		m_pLibrary.reset();
		m_Atlas.clear();
		m_AtlasHeight = 0;
		m_Next = glm::uvec2(0);
		m_RowHeight = 0;
		m_GlyphCount = 0;
		m_IsFull = false;
		m_IsChanged = false;
		m_pTexture.reset();
	}

	FontCache::Font* FontCache::GetFont(const std::string& name)
	{
		const std::string file = name.empty() ? DefaultFont : name;
		auto it = m_Fonts.find(file);
		if (it == m_Fonts.end())
		{
			if (!m_pLibrary)
			{
				m_pLibrary = std::make_unique<Library>();
				if (const FT_Error error = FT_Init_FreeType(&m_pLibrary->pLibrary); error != FT_Err_Ok)
					RS_LOG_ERROR("FontCache: FreeType could not be initialized (error {}). There is no text.", (int)error);
			}
			it = m_Fonts.emplace(file, std::make_unique<Font>()).first;
			Font& font = *it->second;
			font.name = file;
			std::error_code ec;
			std::string path = Engine::GetDataFilePath(false) + RS_FONT_PATH + file;
			if (!std::filesystem::exists(path, ec))
				path = Engine::GetDataFilePath(true) + RS_FONT_PATH + file;
			// Not FT_New_Face: it cannot open paths with letters outside of the PC's own code page.
			std::ifstream stream(std::filesystem::path(path), std::ios::binary);
			font.data.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
			const FT_Error error = !m_pLibrary->pLibrary ? FT_Err_Invalid_Library_Handle : font.data.empty() ? FT_Err_Cannot_Open_Resource
				: FT_New_Memory_Face(m_pLibrary->pLibrary, reinterpret_cast<const FT_Byte*>(font.data.data()), (FT_Long)font.data.size(), 0, &font.pFace);
			if (error == FT_Err_Ok && FT_Set_Pixel_Sizes(font.pFace, 0, GlyphSize) == FT_Err_Ok)
			{
				font.ascent = (float)font.pFace->size->metrics.ascender / 64.f;
				font.lineHeight = (float)font.pFace->size->metrics.height / 64.f;
			}
			else
			{
				if (font.pFace)
					FT_Done_Face(font.pFace);
				font.pFace = nullptr;
				RS_LOG_WARNING("The font '{}' could not be loaded (FreeType error {}).", path, (int)error);
			}
		}
		if (it->second->pFace)
			return it->second.get();
		return file == DefaultFont ? nullptr : GetFont(DefaultFont);
	}

	const FontCache::Glyph& FontCache::GetGlyph(Font& font, char32_t character)
	{
		if (const auto it = font.glyphs.find(character); it != font.glyphs.end())
			return it->second;

		// What the font does not have comes from the default one, and else it is the box that stands for a missing letter.
		const FT_UInt index = FT_Get_Char_Index(font.pFace, character);
		if (index == 0 && font.name != DefaultFont)
		{
			if (Font* pDefault = GetFont(DefaultFont); pDefault && FT_Get_Char_Index(pDefault->pFace, character) != 0)
				return font.glyphs[character] = GetGlyph(*pDefault, character);
		}

		Glyph glyph;
		glyph.index = index;
		glyph.pFont = &font;
		const FT_GlyphSlot slot = font.pFace->glyph;
		if (FT_Load_Glyph(font.pFace, index, FT_LOAD_RENDER | FT_LOAD_NO_HINTING) == FT_Err_Ok)
		{
			glyph.advance = (float)slot->linearHoriAdvance / 65536.f;
			// The distances are made from the picture of the letter, so parts of it that overlap do no harm.
			if (slot->bitmap.width > 0 && slot->bitmap.rows > 0 && FT_Render_Glyph(slot, FT_RENDER_MODE_SDF) == FT_Err_Ok &&
				AddToAtlas(slot->bitmap.buffer, slot->bitmap.pitch, slot->bitmap.width, slot->bitmap.rows, glyph.uv))
			{
				glyph.offset = glm::vec2((float)slot->bitmap_left, (float)-slot->bitmap_top);
				glyph.size = glm::vec2((float)slot->bitmap.width, (float)slot->bitmap.rows);
				++m_GlyphCount;
			}
		}
		return font.glyphs[character] = glyph;
	}

	bool FontCache::AddToAtlas(const uint8* pPixels, int pitch, uint32 width, uint32 height, glm::vec2& outPosition)
	{
		// An empty texel between two letters, so that they do not touch when they are filtered.
		if (m_Next.x + width + 1 > AtlasWidth)
		{
			m_Next = glm::uvec2(0, m_Next.y + m_RowHeight);
			m_RowHeight = 0;
		}
		uint32 neededHeight = std::max(m_AtlasHeight, 512u);
		while (neededHeight < m_Next.y + height + 1)
			neededHeight *= 2;
		if (width + 1 > AtlasWidth || neededHeight > MaxAtlasHeight)
		{
			if (!m_IsFull)
				RS_LOG_ERROR("FontCache: there are too many different letters ({}). New ones are not drawn.", m_GlyphCount);
			m_IsFull = true;
			return false;
		}
		if (neededHeight != m_AtlasHeight)
		{
			m_AtlasHeight = neededHeight;
			m_Atlas.resize((size_t)AtlasWidth * m_AtlasHeight, 0);
		}
		for (uint32 row = 0; row < height; ++row)
			std::memcpy(&m_Atlas[(size_t)(m_Next.y + row) * AtlasWidth + m_Next.x], pPixels + (ptrdiff_t)row * pitch, width);
		outPosition = glm::vec2(m_Next);
		m_Next.x += width + 1;
		m_RowHeight = std::max(m_RowHeight, height + 1);
		m_IsChanged = true;
		return true;
	}

	float FontCache::GetKerning(const Glyph& left, const Glyph& right) const
	{
		const Font* pFont = static_cast<const Font*>(left.pFont);
		if (!pFont || left.pFont != right.pFont || !FT_HAS_KERNING(pFont->pFace))
			return 0.f;
		FT_Vector kerning{};
		if (FT_Get_Kerning(pFont->pFace, left.index, right.index, FT_KERNING_UNFITTED, &kerning) != FT_Err_Ok)
			return 0.f;
		return (float)kerning.x / 64.f;
	}

	TextLayout FontCache::Layout(const std::string& text, const TextStyle& style)
	{
		TextLayout layout;
		if (text.empty() || style.size <= 0.f)
			return layout;
		Font* pFont = GetFont(style.font);
		if (!pFont)
			return layout;
		RS_PROFILE_SCOPE_G("Scene", "Layout Text", 0);

		const float scale = style.size / (float)GlyphSize;
		const float wrapWidth = style.wrapWidth > 0.f ? style.wrapWidth / scale : std::numeric_limits<float>::max(); // In pixels of the atlas.

		struct Placed { Glyph glyph; char32_t character; float x; };
		struct Line { size_t begin, end; float width; };
		std::vector<Placed> placed;
		std::vector<Line> lines;

		size_t lineBegin = 0;
		float pen = 0.f;
		std::optional<size_t> breakAt;		// The first letter that can start the next line.
		const auto endLine = [&](size_t end)
			{
				float width = 0.f; // Spaces at the end do not count.
				for (size_t i = lineBegin; i < end; ++i)
				{
					if (!IsSpace(placed[i].character))
						width = placed[i].x + placed[i].glyph.advance;
				}
				lines.push_back({ lineBegin, end, width });
				lineBegin = end;
				breakAt.reset();
			};
		for (const char32_t character : DecodeUtf8(text))
		{
			if (character == U'\r')
				continue;
			if (character == U'\n')
			{
				endLine(placed.size());
				pen = 0.f;
				continue;
			}
			Glyph glyph = GetGlyph(*pFont, character == U'\t' ? U' ' : character);
			if (character == U'\t')
				glyph.advance *= 4.f;
			if (placed.size() > lineBegin)
				pen += GetKerning(placed.back().glyph, glyph);
			if (placed.size() > lineBegin && IsIdeograph(character))
				breakAt = placed.size();

			placed.push_back({ glyph, character, pen });
			pen += glyph.advance;
			if (pen > wrapWidth && !IsSpace(character) && placed.size() - lineBegin > 1)
			{
				// At the last place where that is possible. A word that is wider than the line is broken anywhere.
				const size_t next = breakAt.value_or(placed.size() - 1);
				endLine(next);
				const float start = placed[next].x;
				for (size_t i = next; i < placed.size(); ++i)
					placed[i].x -= start;
				pen -= start;
			}
			if (IsSpace(character) || character == U'-' || IsIdeograph(character))
				breakAt = placed.size();
			if (breakAt == lineBegin)
				breakAt.reset();
		}
		endLine(placed.size());

		float width = 0.f;
		for (const Line& line : lines)
			width = std::max(width, line.width);
		if (style.wrapWidth > 0.f)
			width = wrapWidth;
		const float lineHeight = pFont->lineHeight * style.lineSpacing;
		for (size_t i = 0; i < lines.size(); ++i)
		{
			const Line& line = lines[i];
			const float offset = (width - line.width) * style.align;
			const float baseline = pFont->ascent + lineHeight * (float)i;
			for (size_t j = line.begin; j < line.end; ++j)
			{
				const Glyph& glyph = placed[j].glyph;
				if (glyph.size.x <= 0.f)
					continue;
				const glm::vec2 min = (glm::vec2(placed[j].x + offset, baseline) + glyph.offset) * scale;
				layout.glyphs.push_back({ min, min + glyph.size * scale, glyph.uv, glyph.uv + glyph.size });
			}
		}
		layout.lineCount = (uint32)lines.size();
		layout.size = glm::vec2(width, pFont->lineHeight + lineHeight * (float)(lines.size() - 1)) * scale;
		return layout;
	}

	const RHI::Ref<RHI::Texture>& FontCache::GetAtlas()
	{
		if (m_IsChanged)
		{
			RS_PROFILE_SCOPE_G("Scene", "Upload Font Atlas", 0);
			m_IsChanged = false;
			RHI::TextureData data;
			data.pData = m_Atlas.data();
			data.rowPitch = AtlasWidth;
			m_pTexture = RHI::GetDevice()->CreateTexture(RHI::TextureDesc::Texture2D("Font Atlas", AtlasWidth, m_AtlasHeight, Format::R8_UNORM), &data, 1);
			if (!m_pTexture)
				RS_LOG_ERROR("FontCache: failed to create the atlas ({}x{}).", AtlasWidth, m_AtlasHeight);
		}
		return m_pTexture;
	}
}
