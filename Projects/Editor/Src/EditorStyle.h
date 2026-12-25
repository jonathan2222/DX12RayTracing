#pragma once

#include "Render/ImGuiRenderer.h"

#include <string>

namespace RSE
{
	/*
		The look of the editor: dark stone and purple light, as in Assets/ConceptArt/Runestone_IconsAndLogo.png. Its pictures
		are in Assets/Editor, made by Assets/ConceptArt/CutIcons.py.
		The icons on that picture take the place of the ones with the same meaning in the icon font. So code writes
		ICON_FA_PLAY as before, and gets the picture. The others become purple, but still follow the color of the text.
	*/
	namespace EditorStyle
	{
		// Before ImGuiRenderer::Init.
		void LoadIcons();
		void Release();

		// ImGui's colors and sizes. Again after each new ImGui context, which has the default ones.
		void Apply(float scale);
		// Of the window that Windows draws.
		void ApplyToTitleBar();

		// An icon in any size, in the middle of a square. 'color' is for one without a picture.
		void DrawIcon(ImDrawList* pDrawList, const char* pIcon, const ImVec2& center, float size, ImU32 color);
		// The name with the stone, as wide as asked for.
		void DrawLogo(float width);
		// A line of light, bright in the middle.
		void DrawGlowLine(ImDrawList* pDrawList, const ImVec2& min, const ImVec2& max);
	}
}
