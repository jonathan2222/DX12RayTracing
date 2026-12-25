#include "PreCompiled.h"
#include "EditorStyle.h"

#include "Core/CorePlatform.h"
#include "Core/Display.h"
#include "Core/ImageScaling.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <map>

using namespace RS;

namespace
{
	const std::string s_Folder = "../Editor/"; // From the engine's textures. Not in there, or they would be assets for games.

	constexpr std::pair<const char*, const char*> s_Icons[] =
	{
		{ ICON_FA_GEM, "Rune" },
		{ ICON_FA_GEAR, "Settings" },
		{ ICON_FA_PLAY, "Play" },
		{ ICON_FA_PAUSE, "Pause" },
		{ ICON_FA_FORWARD_STEP, "Step" },
		{ ICON_FA_STOP, "Stop" },
		{ ICON_FA_FOLDER, "Folder" },
		{ ICON_FA_FOLDER_OPEN, "Folder" },
		{ ICON_FA_FLOPPY_DISK, "Save" },
		{ ICON_FA_TRASH, "Delete" },
		{ ICON_FA_SCREWDRIVER_WRENCH, "Tools" },
		{ ICON_FA_FILE, "File" },
		{ ICON_FA_LAYER_GROUP, "Layers" },
		{ ICON_FA_CUBE, "Cube" },
		{ ICON_FA_MAGNIFYING_GLASS, "Search" },
		{ ICON_FA_BOOKMARK, "Bookmark" },
		{ ICON_FA_CIRCLE_XMARK, "Error" },			// The toasts have these four.
		{ ICON_FA_CIRCLE_EXCLAMATION, "Warning" },
		{ ICON_FA_CIRCLE_QUESTION, "Info" },
		{ ICON_FA_CIRCLE_CHECK, "Check" },
		{ ICON_FA_CIRCLE_INFO, "Info" },
		{ ICON_FA_CHECK, "Check" },
		{ ICON_FA_XMARK, "Close" },
		{ ICON_FA_CIRCLE_PLUS, "Add" },	// Not ICON_FA_PLUS: that is the '+' of all text.
		{ ICON_FA_MINUS, "Remove" },
		{ ICON_FA_ROTATE, "Refresh" },
		{ ICON_FA_EXPAND, "Expand" },
		{ ICON_FA_POWER_OFF, "Power" },
	};

	struct Picture
	{
		uint32				width = 0;
		uint32				height = 0;
		std::vector<uint8>	pixels;
	};
	std::map<std::string, Picture> s_Pictures;	// By name.
	// In the size they are drawn, which is sharper than scaling them on the GPU.
	std::map<std::pair<std::string, uint32>, RHI::Ref<RHI::Texture>> s_Textures;

	const Picture* GetPicture(const std::string& name)
	{
		const auto [it, isNew] = s_Pictures.try_emplace(name);
		if (isNew)
		{
			const std::unique_ptr<CorePlatform::Image> pImage = CorePlatform::LoadImageData(s_Folder + name + ".png", Format::RGBA8_UNORM, CorePlatform::ImageFlag::NONE, true);
			if (pImage)
				it->second = { pImage->width, pImage->height, std::vector<uint8>(pImage->pData, pImage->pData + size_t(pImage->width) * pImage->height * 4) };
		}
		return it->second.pixels.empty() ? nullptr : &it->second;
	}

	// Null if the file is missing, which is logged once.
	RHI::Ref<RHI::Texture> GetTexture(const std::string& name, uint32 width)
	{
		const Picture* pPicture = GetPicture(name);
		if (!pPicture || width == 0)
			return nullptr;
		// The sizes of icons in a window that is being resized.
		if (s_Textures.size() > 128)
			s_Textures.clear();
		RHI::Ref<RHI::Texture>& pTexture = s_Textures[{ name, width }];
		if (!pTexture)
		{
			const uint32 height = std::max((uint32)std::lround((float)width * (float)pPicture->height / (float)pPicture->width), 1u);
			const std::vector<uint8> pixels = ScaleImage(pPicture->pixels.data(), pPicture->width, pPicture->height, width, height);
			pTexture = RHI::GetDevice()->CreateTexture2D("Editor " + name, width, height, Format::RGBA8_UNORM, pixels.data());
		}
		return pTexture;
	}
}

void RSE::EditorStyle::LoadIcons()
{
	std::vector<ImGuiRenderer::IconPicture> icons;
	for (const auto& [pIcon, pName] : s_Icons)
	{
		const Picture* pPicture = GetPicture(std::string("Icons/") + pName);
		unsigned int character = 0;
		ImTextCharFromUtf8(&character, pIcon, nullptr);
		if (!pPicture)
			continue;
		ImGuiRenderer::IconPicture& icon = icons.emplace_back(ImGuiRenderer::IconPicture{ (ImWchar)character, pPicture->width, pPicture->height, pPicture->pixels });
		// As small as text, the dark stone would be lost on the dark windows.
		for (size_t i = 0; i < icon.pixels.size(); ++i)
			if (i % 4 != 3)
				icon.pixels[i] = (uint8)std::min(std::pow((float)icon.pixels[i] / 255.f, 0.62f) * 1.15f * 255.f + 0.5f, 255.f);
	}
	ImGuiRenderer::Get()->SetIconPictures(std::move(icons));
	ImGuiRenderer::Get()->SetIconColors(glm::vec3(0.88f, 0.84f, 1.f), glm::vec3(0.68f, 0.5f, 1.f));
}

void RSE::EditorStyle::Release()
{
	s_Textures.clear();
	s_Pictures.clear();
}

void RSE::EditorStyle::Apply(float scale)
{
	ImGuiStyle style;
	ImGui::StyleColorsDark(&style);

	style.WindowRounding = 4.f;
	style.ChildRounding = 3.f;
	style.FrameRounding = 3.f;
	style.PopupRounding = 4.f;
	style.GrabRounding = 3.f;
	style.TabRounding = 3.f;
	style.ScrollbarRounding = 4.f;
	style.ScrollbarSize = 12.f;
	style.FrameBorderSize = 1.f; // The edge of a stone.
	// Sizes are rounded down: a window that is a little smaller than the screen must not lose a pixel in all of them.
	style.ScaleAllSizes(std::round(scale * 8.f) / 8.f);
	style.FrameBorderSize = style.WindowBorderSize = style.PopupBorderSize = style.ChildBorderSize = 1.f;

	const auto rgb = [](uint32 color, float alpha = 1.f)
		{ return ImVec4((float)(color >> 16 & 255) / 255.f, (float)(color >> 8 & 255) / 255.f, (float)(color & 255) / 255.f, alpha); };
	const ImVec4 light = rgb(0xA66BFF);
	ImVec4* pColors = style.Colors;
	pColors[ImGuiCol_Text] = rgb(0xDCD6EA);
	pColors[ImGuiCol_TextDisabled] = rgb(0x857D98);
	pColors[ImGuiCol_TextSelectedBg] = rgb(0x7B45D9, 0.55f);
	pColors[ImGuiCol_WindowBg] = rgb(0x131119);
	pColors[ImGuiCol_ChildBg] = rgb(0x000000, 0.f);
	pColors[ImGuiCol_PopupBg] = rgb(0x17141F, 0.98f);
	pColors[ImGuiCol_Border] = rgb(0x4A4360, 0.75f);
	pColors[ImGuiCol_BorderShadow] = rgb(0x000000, 0.f);
	pColors[ImGuiCol_FrameBg] = rgb(0x0B0A10);
	pColors[ImGuiCol_FrameBgHovered] = rgb(0x231C35);
	pColors[ImGuiCol_FrameBgActive] = rgb(0x32264F);
	pColors[ImGuiCol_TitleBg] = rgb(0x0B0A10);
	pColors[ImGuiCol_TitleBgActive] = rgb(0x1A1526);
	pColors[ImGuiCol_TitleBgCollapsed] = rgb(0x0B0A10, 0.8f);
	pColors[ImGuiCol_MenuBarBg] = rgb(0x1A1722);
	pColors[ImGuiCol_ScrollbarBg] = rgb(0x0B0A10, 0.6f);
	pColors[ImGuiCol_ScrollbarGrab] = rgb(0x3B354B);
	pColors[ImGuiCol_ScrollbarGrabHovered] = rgb(0x5A4B80);
	pColors[ImGuiCol_ScrollbarGrabActive] = rgb(0x7B4FD0);
	pColors[ImGuiCol_CheckMark] = light;
	pColors[ImGuiCol_SliderGrab] = rgb(0x7B4FD0);
	pColors[ImGuiCol_SliderGrabActive] = light;
	pColors[ImGuiCol_Button] = rgb(0x2A2636);
	pColors[ImGuiCol_ButtonHovered] = rgb(0x43346A);
	pColors[ImGuiCol_ButtonActive] = rgb(0x6A3FC0);
	pColors[ImGuiCol_Header] = rgb(0x3A2B5E);
	pColors[ImGuiCol_HeaderHovered] = rgb(0x4B3780);
	pColors[ImGuiCol_HeaderActive] = rgb(0x6A3FC0);
	pColors[ImGuiCol_Separator] = rgb(0x3A3449);
	pColors[ImGuiCol_SeparatorHovered] = rgb(0x7B4FD0);
	pColors[ImGuiCol_SeparatorActive] = light;
	pColors[ImGuiCol_ResizeGrip] = rgb(0x4B3780, 0.4f);
	pColors[ImGuiCol_ResizeGripHovered] = rgb(0x7B4FD0, 0.7f);
	pColors[ImGuiCol_ResizeGripActive] = light;
	pColors[ImGuiCol_Tab] = rgb(0x1C1926);
	pColors[ImGuiCol_TabHovered] = rgb(0x5A3FA0);
	pColors[ImGuiCol_TabActive] = rgb(0x4A3285);
	pColors[ImGuiCol_TabUnfocused] = rgb(0x15131C);
	pColors[ImGuiCol_TabUnfocusedActive] = rgb(0x2B2342);
	pColors[ImGuiCol_DockingPreview] = rgb(0x8A55EE, 0.6f);
	pColors[ImGuiCol_DockingEmptyBg] = rgb(0x09080C);
	pColors[ImGuiCol_PlotLines] = light;
	pColors[ImGuiCol_PlotLinesHovered] = rgb(0xD3B5FF);
	pColors[ImGuiCol_PlotHistogram] = rgb(0x7B4FD0);
	pColors[ImGuiCol_PlotHistogramHovered] = light;
	pColors[ImGuiCol_TableHeaderBg] = rgb(0x211D2C);
	pColors[ImGuiCol_TableBorderStrong] = rgb(0x3A3449);
	pColors[ImGuiCol_TableBorderLight] = rgb(0x272331);
	pColors[ImGuiCol_TableRowBgAlt] = rgb(0xB9A5FF, 0.03f);
	pColors[ImGuiCol_DragDropTarget] = rgb(0xD3B5FF);
	pColors[ImGuiCol_NavHighlight] = light;
	pColors[ImGuiCol_NavWindowingHighlight] = rgb(0xD3B5FF, 0.7f);
	pColors[ImGuiCol_NavWindowingDimBg] = rgb(0x050408, 0.5f);
	pColors[ImGuiCol_ModalWindowDimBg] = rgb(0x050408, 0.6f);
	ImGui::GetStyle() = style;
}

void RSE::EditorStyle::ApplyToTitleBar()
{
	Display::Get()->SetTitleBarColors(glm::vec3(11, 10, 16) / 255.f, glm::vec3(201, 189, 224) / 255.f, glm::vec3(74, 50, 133) / 255.f);
}

void RSE::EditorStyle::DrawIcon(ImDrawList* pDrawList, const char* pIcon, const ImVec2& center, float size, ImU32 color)
{
	const auto it = std::find_if(std::begin(s_Icons), std::end(s_Icons), [pIcon](const auto& icon) { return std::strcmp(icon.first, pIcon) == 0; });
	if (it != std::end(s_Icons))
	{
		const float pixels = std::round(size);
		if (const RHI::Ref<RHI::Texture> pTexture = GetTexture(std::string("Icons/") + it->second, (uint32)std::max(pixels, 1.f)))
		{
			const ImVec2 min(std::round(center.x - pixels * 0.5f), std::round(center.y - pixels * 0.5f));
			pDrawList->AddImage(ImGuiRenderer::Get()->GetImTextureID(pTexture), min, ImVec2(min.x + pixels, min.y + pixels), ImVec2(0.f, 0.f), ImVec2(1.f, 1.f),
				color | ~IM_COL32_A_MASK);
			return;
		}
	}
	const ImVec2 textSize = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.f, pIcon);
	pDrawList->AddText(ImGui::GetFont(), size, ImVec2(center.x - textSize.x * 0.5f, center.y - textSize.y * 0.5f), color, pIcon);
}

void RSE::EditorStyle::DrawLogo(float width)
{
	if (const RHI::Ref<RHI::Texture> pTexture = GetTexture("Logo", (uint32)std::max(width, 1.f)))
		ImGui::Image(ImGuiRenderer::Get()->GetImTextureID(pTexture), ImVec2((float)pTexture->GetWidth(), (float)pTexture->GetHeight()));
}

void RSE::EditorStyle::DrawGlowLine(ImDrawList* pDrawList, const ImVec2& min, const ImVec2& max)
{
	const ImU32 bright = IM_COL32(166, 107, 255, 255), dark = IM_COL32(106, 63, 192, 40);
	const float middle = (min.x + max.x) * 0.5f;
	pDrawList->AddRectFilledMultiColor(min, ImVec2(middle, max.y), dark, bright, bright, dark);
	pDrawList->AddRectFilledMultiColor(ImVec2(middle, min.y), max, bright, dark, dark, bright);
}
