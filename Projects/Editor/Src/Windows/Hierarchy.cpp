#include "PreCompiled.h"
#include "Hierarchy.h"

#include "../Editor.h"
#include "AssetWidgets.h"
#include "EditorWidgets.h"
#include "FieldWidgets.h"
#include "GUI/IconsFontAwesome6.h"
#include "Scene/Prefab.h"
#include "Scene/SceneManager.h"
#include "Utils/Misc/StringUtils.h"

using namespace RS;

namespace
{
	const char* s_EntityPayload = RSE::Widgets::EntityPayload;
	const char* s_LayerPayload = "RSE_LAYER";	// LayerId

}

void RSE::Hierarchy::Render()
{
	if (!ImGui::Begin(m_Name.c_str(), &m_Enabled))
	{
		ImGui::End();
		return;
	}

	Editor* pEditor = Editor::Get();
	Level* pLevel = pEditor->GetLevel();
	if (!pLevel)
	{
		ImGui::TextDisabled("No level is open.");
		ImGui::End();
		return;
	}

	EditorSelection& selection = pEditor->GetSelection();
	if (selection.version != m_SeenSelectionVersion)
	{
		m_SeenSelectionVersion = selection.version;
		m_RevealSelection = selection.kind == EditorSelection::Kind::Entity;
	}

	// While a prefab is open: back to the level.
	if (SceneManager::Get()->IsEditingPrefab())
	{
		ImGui::BeginDisabled(!pEditor->CanLeavePrefab());
		if (ImGui::Button(ICON_FA_ARROW_LEFT " Back to Level"))
			pEditor->LeavePrefab();
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(FieldWidgets::PrefabColor(), ICON_FA_CUBES " Prefab");
		ImGui::SetItemTooltip("A prefab is open. Saving it (Ctrl+S) changes its instances in every level.");
	}

	// Toolbar
	if (ImGui::Button(ICON_FA_CIRCLE_PLUS " Sprite"))
		pEditor->Defer([pEditor]() { pEditor->AddEntity("Sprite", true); });
	ImGui::SetItemTooltip("Add a sprite to the selected layer.");
	ImGui::SameLine();
	if (ImGui::Button(ICON_FA_CIRCLE_PLUS " Entity"))
		pEditor->Defer([pEditor]() { pEditor->AddEntity("Entity", false); });
	ImGui::SetItemTooltip("Add an empty entity (a transform only) to the selected layer.");
	ImGui::SameLine();
	if (ImGui::Button(ICON_FA_LAYER_GROUP " Layer"))
		pEditor->Defer([pEditor]() { pEditor->AddLayer(); });
	ImGui::SetItemTooltip("Add a layer on top of the others.");

	ImGui::SetNextItemWidth(-FLT_MIN);
	Widgets::InputString("##Filter", m_Filter, 0, ICON_FA_MAGNIFYING_GLASS " Filter by name");
	ImGui::Separator();

	if (ImGui::BeginChild("Trees"))
	{
		// The level's name, with '*' while it has unsaved changes. Click it for the level's settings.
		const bool unsaved = pEditor->HasUnsavedChanges();
		const ImVec2 namePos = ImGui::GetCursorScreenPos();
		if (ImGui::Selectable("##Level", selection.IsLevel(), ImGuiSelectableFlags_AllowItemOverlap))
			selection.SelectLevel();
		const bool nameHovered = ImGui::IsItemHovered();
		ImGui::SetCursorScreenPos(namePos);
		Widgets::TextBold(std::string(pLevel->GetSettings().Is2D() ? "2D  " : "3D  ") + pLevel->GetName() + (unsaved ? " *" : ""),
			unsaved ? Widgets::UnsavedChangesColor() : ImGui::GetStyleColorVec4(ImGuiCol_Text));
		if (nameHovered)
			ImGui::SetTooltip("%s\nClick for the level's settings.", unsaved ? "Unsaved changes (Ctrl+S to save)." : "No unsaved changes.");

		const std::vector<Layer>& layers = pLevel->GetLayers();
		m_Rows.clear();
		for (int32 i = 0; i < (int32)layers.size(); ++i)
			DrawLayer(*pLevel, layers[i], i);
		if (m_RangeEnd)
			SelectRange(*pLevel, m_RangeEnd);
		m_RangeEnd = ECS::NullEntity;

		if (layers.empty())
			ImGui::TextDisabled("The level has no layers. Right-click to add one.");

		// Empty space: clear the selection, or add things.
		if (const auto dropped = AssetWidgets::WindowDropTarget([](const AssetWidgets::Dragged& dragged) { return !dragged.isFolder && dragged.asset.kind != AssetKind::Material; }))
			pEditor->Defer([pEditor, asset = dropped->asset]() { pEditor->PlaceAsset(asset); });
		if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsAnyItemHovered() && !ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyShift)
			selection.Clear();
		if (ImGui::BeginPopupContextWindow("TreesContext", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems))
		{
			if (ImGui::MenuItem(ICON_FA_LAYER_GROUP " Add Layer"))
				pEditor->Defer([pEditor]() { pEditor->AddLayer(); });
			if (ImGui::MenuItem(ICON_FA_IMAGE " Add Sprite"))
				pEditor->Defer([pEditor]() { pEditor->AddEntity("Sprite", true); });
			if (ImGui::MenuItem(ICON_FA_CUBE " Add Entity"))
				pEditor->Defer([pEditor]() { pEditor->AddEntity("Entity", false); });
			if (ImGui::MenuItem(ICON_FA_VIDEO " Add Camera"))
				pEditor->Defer([pEditor]() { pEditor->AddCamera(); });
			pEditor->DrawAddLightMenu();
			pEditor->DrawAddUIMenu();
			pEditor->DrawAddPrefabMenu();
			ImGui::Separator();
			pEditor->DrawSelectionMenuItems();
			ImGui::EndPopup();
		}
	}
	ImGui::EndChild();

	if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
		m_PressedEntity = ECS::NullEntity;

	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
		pEditor->HandleSelectionShortcuts();

	m_RevealSelection = false;
	ImGui::End();
}

void RSE::Hierarchy::DrawLayer(Level& level, const Layer& layer, int32 layerIndex)
{
	Editor* pEditor = Editor::Get();
	EditorSelection& selection = pEditor->GetSelection();
	const LayerId layerId = layer.id;

	ImGui::PushID((int)layerId);

	ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanAvailWidth |
		ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_FramePadding | ImGuiTreeNodeFlags_AllowItemOverlap;
	if (selection.IsLayer(layerId))
		flags |= ImGuiTreeNodeFlags_Selected;
	if (layer.roots.empty())
		flags |= ImGuiTreeNodeFlags_Leaf;
	if (!m_Filter.empty() || (m_RevealSelection && selection.kind == EditorSelection::Kind::Entity && level.GetLayerOf(selection.entity) == layerId))
		ImGui::SetNextItemOpen(true);

	if (!layer.visible)
		ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
	const bool open = ImGui::TreeNodeEx("##Layer", flags, ICON_FA_LAYER_GROUP " %s", layer.name.c_str());
	if (!layer.visible)
		ImGui::PopStyleColor();

	if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
		selection.SelectLayer(layerId);

	if (ImGui::BeginDragDropSource())
	{
		ImGui::SetDragDropPayload(s_LayerPayload, &layerId, sizeof(layerId));
		ImGui::Text(ICON_FA_LAYER_GROUP " %s", layer.name.c_str());
		ImGui::EndDragDropSource();
	}
	if (ImGui::BeginDragDropTarget())
	{
		if (const ImGuiPayload* pPayload = ImGui::AcceptDragDropPayload(s_LayerPayload))
		{
			const LayerId dragged = *static_cast<const LayerId*>(pPayload->Data);
			pEditor->Defer([&level, dragged, layerIndex]() { level.MoveLayer(dragged, layerIndex); });
		}
		if (const ImGuiPayload* pPayload = ImGui::AcceptDragDropPayload(s_EntityPayload))
		{
			pEditor->MoveDragged(ECS::Entity::FromId(*static_cast<const uint64*>(pPayload->Data)), ECS::NullEntity, layerId);
		}
		ImGui::EndDragDropTarget();
	}

	if (const auto dropped = AssetWidgets::DropTarget([](const AssetWidgets::Dragged& dragged) { return !dragged.isFolder && dragged.asset.kind != AssetKind::Material && dragged.asset.kind != AssetKind::Level; }))
	{
		Editor::Placement placement;
		placement.layer = layerId;
		pEditor->Defer([pEditor, asset = dropped->asset, placement]() { pEditor->PlaceAsset(asset, placement); });
	}

	if (ImGui::BeginPopupContextItem("LayerContext"))
	{
		selection.SelectLayer(layerId);
		if (ImGui::MenuItem(ICON_FA_IMAGE " Add Sprite"))
			pEditor->Defer([pEditor, layerId]() { pEditor->GetSelection().SelectLayer(layerId); pEditor->AddEntity("Sprite", true); });
		if (ImGui::MenuItem(ICON_FA_CUBE " Add Entity"))
			pEditor->Defer([pEditor, layerId]() { pEditor->GetSelection().SelectLayer(layerId); pEditor->AddEntity("Entity", false); });
		if (ImGui::MenuItem(ICON_FA_VIDEO " Add Camera"))
			pEditor->Defer([pEditor, layerId]() { pEditor->GetSelection().SelectLayer(layerId); pEditor->AddCamera(); });
		pEditor->DrawAddLightMenu();
		pEditor->DrawAddUIMenu();
		pEditor->DrawAddPrefabMenu();
		ImGui::Separator();
		if (ImGui::MenuItem("Move Up (drawn earlier)", nullptr, false, layerIndex > 0))
			pEditor->Defer([&level, layerId, layerIndex]() { level.MoveLayer(layerId, layerIndex - 1); });
		if (ImGui::MenuItem("Move Down (drawn later)", nullptr, false, layerIndex + 1 < (int32)level.GetLayers().size()))
			pEditor->Defer([&level, layerId, layerIndex]() { level.MoveLayer(layerId, layerIndex + 1); });
		ImGui::Separator();
		if (ImGui::MenuItem(ICON_FA_TRASH " Delete Layer", "Del"))
			pEditor->Defer([&level, layerId]() { level.DestroyLayer(layerId); });
		ImGui::EndPopup();
	}

	// Visibility and lock toggles at the right edge of the row.
	const float buttonWidth = ImGui::GetFrameHeight();
	ImGui::SameLine(ImGui::GetContentRegionMax().x - buttonWidth * 2.f - ImGui::GetStyle().ItemSpacing.x);
	ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
	if (ImGui::Button(layer.visible ? ICON_FA_EYE : ICON_FA_EYE_SLASH, ImVec2(buttonWidth, 0)))
		pEditor->Defer([&level, layerId]() { if (Layer* pLayer = level.GetLayer(layerId)) pLayer->visible = !pLayer->visible; });
	ImGui::SetItemTooltip(layer.visible ? "Hide the layer" : "Show the layer");
	ImGui::SameLine();
	if (ImGui::Button(layer.locked ? ICON_FA_LOCK : ICON_FA_LOCK_OPEN, ImVec2(buttonWidth, 0)))
		pEditor->Defer([&level, layerId]() { if (Layer* pLayer = level.GetLayer(layerId)) pLayer->locked = !pLayer->locked; });
	ImGui::SetItemTooltip(layer.locked ? "Unlock: allow picking in the canvas" : "Lock: stop picking in the canvas");
	ImGui::PopStyleColor();

	if (open)
	{
		for (ECS::Entity root : layer.roots)
			DrawEntity(level, root);
		ImGui::TreePop();
	}

	ImGui::PopID();
}

void RSE::Hierarchy::DrawEntity(Level& level, ECS::Entity entity)
{
	if (!m_Filter.empty() && !MatchesFilter(level, entity))
		return;

	Editor* pEditor = Editor::Get();
	EditorSelection& selection = pEditor->GetSelection();
	const std::vector<ECS::Entity>& children = level.GetChildren(entity);
	const bool isSelected = selection.IsEntity(entity);
	m_Rows.push_back(entity);

	ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanAvailWidth;
	if (isSelected)
		flags |= ImGuiTreeNodeFlags_Selected;
	if (children.empty())
		flags |= ImGuiTreeNodeFlags_Leaf;
	if (!m_Filter.empty() || (m_RevealSelection && selection.kind == EditorSelection::Kind::Entity && entity != selection.entity &&
		level.IsAncestorOf(entity, selection.entity)))
		ImGui::SetNextItemOpen(true);

	const std::string& name = level.GetEntityName(entity);
	const ECS::Registry& components = level.GetRegistry();
	const char* pIcon = components.Has<CameraComponent>(entity) ? ICON_FA_VIDEO : components.Has<SpriteComponent>(entity) ? ICON_FA_IMAGE
		: components.Has<LightComponent>(entity) ? ICON_FA_LIGHTBULB
		: components.Has<UIButtonComponent>(entity) ? ICON_FA_HAND_POINTER
		: components.Has<UIProgressBarComponent>(entity) ? ICON_FA_BARS_PROGRESS
		: components.Has<UIImageComponent>(entity) ? ICON_FA_SQUARE
		: components.Has<TextComponent>(entity) ? ICON_FA_FONT
		: components.Has<UIElementComponent>(entity) ? ICON_FA_OBJECT_GROUP
		: components.Has<SoundComponent>(entity) && !components.Has<MeshComponent>(entity) ? ICON_FA_VOLUME_HIGH : ICON_FA_CUBE;
	const PrefabInstanceComponent* pInstance = components.TryGet<PrefabInstanceComponent>(entity);
	const bool isMissing = pInstance && Prefabs::Get(pInstance->prefab)->isMissing;
	const bool isPrefab = pInstance || Prefabs::IsPartOfPrefab(level, entity);
	if (pInstance)
		pIcon = ICON_FA_CUBES;
	if (isPrefab)
		ImGui::PushStyleColor(ImGuiCol_Text, isMissing ? ImVec4(1.f, 0.45f, 0.4f, 1.f) : FieldWidgets::PrefabColor());
	// By the stable id, so it stays open when undo or Stop restores the level.
	const bool open = ImGui::TreeNodeEx((void*)(uintptr_t)level.GetId(entity), flags, "%s %s", pIcon, name.empty() ? "(unnamed)" : name.c_str());
	if (isPrefab)
		ImGui::PopStyleColor();

	if (entity == selection.entity && m_RevealSelection && !ImGui::IsItemVisible())
		ImGui::SetScrollHereY();

	if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
		m_PressedEntity = entity;
	if (m_PressedEntity == entity && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && ImGui::IsItemHovered() && !ImGui::GetDragDropPayload())
	{
		if (ImGui::GetIO().KeyShift)
			m_RangeEnd = entity;
		else
		{
			m_RangeStart = level.GetId(entity);
			if (ImGui::GetIO().KeyCtrl)
				selection.ToggleEntity(entity);
			else
				selection.SelectEntity(entity);
		}
	}
	if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
		Editor::Get()->FocusSelection();

	if (ImGui::BeginDragDropSource())
	{
		const uint64 handle = entity.ToId();
		ImGui::SetDragDropPayload(s_EntityPayload, &handle, sizeof(handle));
		if (const size_t count = pEditor->GetDragged(entity).size(); count > 1)
			ImGui::Text(ICON_FA_CUBES " %d entities", (int)count);
		else
			ImGui::Text("%s %s", pIcon, name.c_str());
		ImGui::EndDragDropSource();
	}
	if (ImGui::BeginDragDropTarget())
	{
		if (const ImGuiPayload* pPayload = ImGui::AcceptDragDropPayload(s_EntityPayload))
		{
			pEditor->MoveDragged(ECS::Entity::FromId(*static_cast<const uint64*>(pPayload->Data)), entity, InvalidLayerId);
		}
		ImGui::EndDragDropTarget();
	}

	if (const auto dropped = AssetWidgets::DropTarget([&](const AssetWidgets::Dragged& dragged)
		{
			return !dragged.isFolder && dragged.asset.kind != AssetKind::Level && (dragged.asset.kind != AssetKind::Material || components.Has<MeshComponent>(entity));
		}))
	{
		Editor::Placement placement;
		placement.parent = entity;
		pEditor->Defer([pEditor, asset = dropped->asset, placement]() { pEditor->PlaceAsset(asset, placement); });
	}

	if (ImGui::BeginPopupContextItem("EntityContext"))
	{
		if (!selection.IsEntity(entity))
			selection.SelectEntity(entity);
		DrawEntityContextMenu(level, entity);
		ImGui::EndPopup();
	}

	if (open)
	{
		for (ECS::Entity child : children)
			DrawEntity(level, child);
		ImGui::TreePop();
	}
}

void RSE::Hierarchy::DrawEntityContextMenu(Level& level, ECS::Entity entity)
{
	Editor* pEditor = Editor::Get();
	if (pEditor->GetSelection().HasSeveral())
	{
		ImGui::TextDisabled("%d entities", (int)pEditor->GetSelection().entities.size());
		ImGui::Separator();
		if (ImGui::MenuItem("Unparent"))
			pEditor->MoveDragged(entity, ECS::NullEntity, InvalidLayerId);
		ImGui::Separator();
		pEditor->DrawSelectionMenuItems();
		return;
	}
	if (ImGui::MenuItem(ICON_FA_IMAGE " Add Child Sprite"))
		pEditor->Defer([pEditor, entity]() { pEditor->AddEntity("Sprite", true, entity); });
	if (ImGui::MenuItem(ICON_FA_CUBE " Add Child Entity"))
		pEditor->Defer([pEditor, entity]() { pEditor->AddEntity("Entity", false, entity); });
	if (ImGui::MenuItem(ICON_FA_VIDEO " Add Child Camera"))
		pEditor->Defer([pEditor, entity]() { pEditor->AddCamera(entity); });
	pEditor->DrawAddLightMenu(entity);
	pEditor->DrawAddUIMenu(entity);
	pEditor->DrawAddPrefabMenu(entity);
	ImGui::Separator();

	const bool canChangePrefabs = !SceneManager::Get()->IsPlaying();
	const bool canMove = !Prefabs::IsPartOfPrefab(level, entity);
	if (const PrefabInstanceComponent* pInstance = level.GetRegistry().TryGet<PrefabInstanceComponent>(entity))
	{
		const std::string path = Prefabs::ResolvePath(pInstance->prefab);
		if (ImGui::MenuItem(ICON_FA_CUBES " Open Prefab", nullptr, false, canChangePrefabs && !Prefabs::Get(path)->isMissing))
			pEditor->OpenPrefab(path);
	}
	if (ImGui::MenuItem(ICON_FA_CUBES " Create Prefab...", nullptr, false, canChangePrefabs && canMove))
		pEditor->Defer([pEditor, entity]() { pEditor->CreatePrefab(entity); });
	ImGui::Separator();

	const int32 siblingIndex = level.GetSiblingIndex(entity);
	const ECS::Entity parent = level.GetParent(entity);
	const size_t siblingCount = parent.IsNull() ? level.GetLayer(level.GetLayerOf(entity))->roots.size() : level.GetChildren(parent).size();
	if (ImGui::MenuItem("Move Up", nullptr, false, canMove && siblingIndex > 0))
		pEditor->Defer([&level, entity, siblingIndex]() { level.SetSiblingIndex(entity, siblingIndex - 1); });
	if (ImGui::MenuItem("Move Down", nullptr, false, canMove && siblingIndex + 1 < (int32)siblingCount))
		pEditor->Defer([&level, entity, siblingIndex]() { level.SetSiblingIndex(entity, siblingIndex + 1); });
	if (ImGui::MenuItem("Unparent", nullptr, false, canMove && !parent.IsNull()))
		pEditor->Defer([&level, entity]() { level.SetParent(entity, ECS::NullEntity); });
	ImGui::Separator();

	pEditor->DrawSelectionMenuItems();
}

void RSE::Hierarchy::SelectRange(Level& level, ECS::Entity to)
{
	EditorSelection& selection = Editor::Get()->GetSelection();
	auto first = std::find(m_Rows.begin(), m_Rows.end(), level.Resolve(EntityRef{ m_RangeStart }));
	if (first == m_Rows.end())
		first = std::find(m_Rows.begin(), m_Rows.end(), selection.entity);
	const auto last = std::find(m_Rows.begin(), m_Rows.end(), to);
	if (first == m_Rows.end() || last == m_Rows.end())
	{
		selection.SelectEntity(to);
		return;
	}
	std::vector<ECS::Entity> entities = ImGui::GetIO().KeyCtrl ? selection.entities : std::vector<ECS::Entity>();
	entities.insert(entities.end(), std::min(first, last), std::max(first, last) + 1);
	entities.push_back(to); // The main one.
	selection.SelectEntities(entities);
}

bool RSE::Hierarchy::MatchesFilter(const Level& level, ECS::Entity entity) const
{
	if (Utils::ToLower(level.GetEntityName(entity)).find(Utils::ToLower(m_Filter)) != std::string::npos)
		return true;
	for (ECS::Entity child : level.GetChildren(entity))
	{
		if (MatchesFilter(level, child))
			return true;
	}
	return false;
}
