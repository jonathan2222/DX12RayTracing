#pragma once

#include "Assets/AssetLibrary.h"
#include "Render/ImGuiRenderer.h"

#include <functional>
#include <optional>
#include <string>

// Showing assets, and dragging them from the Assets window.
namespace RSE::AssetWidgets
{
	struct Dragged
	{
		RS::AssetId	asset;
		bool		isFolder = false;
		bool		isEngine = false;
	};

	const char* GetIcon(RS::AssetKind kind);
	// Its thumbnail in the middle of the rectangle, or an icon while there is none.
	void DrawThumbnail(ImDrawList* pDrawList, const RS::AssetId& asset, const ImVec2& min, const ImVec2& max);

	// Makes the last item something to drag.
	void DragSource(const Dragged& dragged);
	// What is being dragged now. Nothing if that is not from the Assets window.
	std::optional<Dragged> GetDragged();
	// Makes the last item a target for what 'accepts' takes. Returns what was dropped on it.
	std::optional<Dragged> DropTarget(const std::function<bool(const Dragged&)>& accepts);
	// The same for all of the current window, where no smaller target is.
	std::optional<Dragged> WindowDropTarget(const std::function<bool(const Dragged&)>& accepts);
	// For assets of one kind.
	std::optional<std::string> DropTarget(RS::AssetKind kind);
}
