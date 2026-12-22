#include "PreCompiled.h"
#include "AssetWidgets.h"

#include "../Editor.h"
#include "GUI/IconsFontAwesome6.h"

#include <imgui_internal.h>

using namespace RS;

namespace
{
	constexpr const char* s_Payload = "RSE_ASSET";	// Without data: a payload cannot hold text of any length.
	RSE::AssetWidgets::Dragged s_Dragged;
}

const char* RSE::AssetWidgets::GetIcon(AssetKind kind)
{
	switch (kind)
	{
	case AssetKind::Level:		return ICON_FA_MAP;
	case AssetKind::Prefab:		return ICON_FA_CUBES;
	case AssetKind::Material:	return ICON_FA_PALETTE;
	case AssetKind::Mesh:		return ICON_FA_CUBE;
	case AssetKind::Sound:		return ICON_FA_MUSIC;
	case AssetKind::Font:		return ICON_FA_FONT;
	default:					return ICON_FA_IMAGE;
	}
}

void RSE::AssetWidgets::DrawThumbnail(ImDrawList* pDrawList, const AssetId& asset, const ImVec2& min, const ImVec2& max)
{
	const ImVec2 size(max.x - min.x, max.y - min.y);
	if (const RHI::Ref<RHI::Texture> pTexture = Editor::Get()->GetThumbnails().Get(asset))
	{
		// Small pictures are not made larger than twice their size.
		const float width = (float)pTexture->GetWidth(), height = (float)pTexture->GetHeight();
		const float scale = std::min({ size.x / width, size.y / height, std::max(width, height) < 32.f ? size.x : 2.f });
		const ImVec2 half(width * scale * 0.5f, height * scale * 0.5f);
		const ImVec2 center(min.x + size.x * 0.5f, min.y + size.y * 0.5f);
		pDrawList->AddImage(ImGuiRenderer::Get()->GetImTextureID(pTexture), ImVec2(center.x - half.x, center.y - half.y), ImVec2(center.x + half.x, center.y + half.y));
		return;
	}
	const char* pIcon = GetIcon(asset.kind);
	const float fontSize = std::max(size.y * 0.5f, std::min(ImGui::GetFontSize(), size.y));
	const ImVec2 textSize = ImGui::GetFont()->CalcTextSizeA(fontSize, FLT_MAX, 0.f, pIcon);
	pDrawList->AddText(ImGui::GetFont(), fontSize, ImVec2(min.x + (size.x - textSize.x) * 0.5f, min.y + (size.y - textSize.y) * 0.5f),
		ImGui::GetColorU32(ImGuiCol_TextDisabled), pIcon);
}

void RSE::AssetWidgets::DragSource(const Dragged& dragged)
{
	if (!ImGui::BeginDragDropSource())
		return;
	s_Dragged = dragged;
	ImGui::SetDragDropPayload(s_Payload, nullptr, 0);
	if (!dragged.isFolder)
	{
		const float size = ImGui::GetFontSize() * 4.f;
		const ImVec2 position = ImGui::GetCursorScreenPos();
		ImGui::Dummy(ImVec2(size, size));
		DrawThumbnail(ImGui::GetWindowDrawList(), dragged.asset, position, ImVec2(position.x + size, position.y + size));
	}
	ImGui::Text("%s %s", dragged.isFolder ? ICON_FA_FOLDER : GetIcon(dragged.asset.kind), Assets::GetLabel(dragged.asset).c_str());
	ImGui::EndDragDropSource();
}

std::optional<RSE::AssetWidgets::Dragged> RSE::AssetWidgets::GetDragged()
{
	const ImGuiPayload* pPayload = ImGui::GetDragDropPayload();
	return pPayload && pPayload->IsDataType(s_Payload) ? std::optional(s_Dragged) : std::nullopt;
}

std::optional<RSE::AssetWidgets::Dragged> RSE::AssetWidgets::DropTarget(const std::function<bool(const Dragged&)>& accepts)
{
	const std::optional<Dragged> dragged = GetDragged();
	if (!dragged || !accepts(*dragged) || !ImGui::BeginDragDropTarget())
		return std::nullopt;
	const bool isDropped = ImGui::AcceptDragDropPayload(s_Payload) != nullptr;
	ImGui::EndDragDropTarget();
	return isDropped ? dragged : std::nullopt;
}

std::optional<RSE::AssetWidgets::Dragged> RSE::AssetWidgets::WindowDropTarget(const std::function<bool(const Dragged&)>& accepts)
{
	const std::optional<Dragged> dragged = GetDragged();
	if (!dragged || !accepts(*dragged))
		return std::nullopt;
	const ImVec2 min = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
	if (!ImGui::BeginDragDropTargetCustom(ImRect(min, ImVec2(min.x + size.x, min.y + size.y)), ImGui::GetID("AssetTarget")))
		return std::nullopt;
	const bool isDropped = ImGui::AcceptDragDropPayload(s_Payload) != nullptr;
	ImGui::EndDragDropTarget();
	return isDropped ? dragged : std::nullopt;
}

std::optional<std::string> RSE::AssetWidgets::DropTarget(AssetKind kind)
{
	const std::optional<Dragged> dropped = DropTarget([kind](const Dragged& dragged) { return !dragged.isFolder && dragged.asset.kind == kind; });
	return dropped ? std::optional(dropped->asset.name) : std::nullopt;
}
