#include "PreCompiled.h"
#include "AssetsWindow.h"

#include "../Editor.h"
#include "AssetWidgets.h"
#include "EditorWidgets.h"
#include "Audio/AudioSystem.h"
#include "Core/CorePlatform.h"
#include "GUI/IconsFontAwesome6.h"
#include "GUI/ImGuiNotify.h"
#include "Render/Material.h"
#include "Scene/Prefab.h"
#include "Scene/SceneManager.h"

#include <imgui_internal.h>

#include <filesystem>

#include <shellapi.h>

using namespace RS;

namespace
{
	const char* s_NamePopup = "###AssetName";
	const char* s_UsesPopup = "Uses###AssetUses";
	const char* s_ImportPopup = "Import###AssetImport";

	std::string GetParentFolder(const std::string& path)
	{
		const size_t slash = path.find_last_of('/');
		return slash == std::string::npos ? "" : path.substr(0, slash);
	}

	std::string GetFileName(const std::string& path) { return path.substr(path.find_last_of('/') + 1); }

	std::string Join(const std::string& folder, const std::string& name) { return folder.empty() ? name : folder + "/" + name; }

	// "Textures" of a kind.
	std::string GetKindLabel(AssetKind kind)
	{
		std::string folder = Assets::GetInfo(kind).folder;
		folder.pop_back();
		return folder;
	}

	void ShowInExplorer(const std::string& path, bool isFolder)
	{
		std::error_code error;
		std::filesystem::path absolute = std::filesystem::absolute(path, error).lexically_normal();
		if (absolute.filename().empty())
			absolute = absolute.parent_path();
		absolute.make_preferred();
		if (isFolder)
			ShellExecuteW(nullptr, L"open", absolute.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
		else
			ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"/select,\"" + absolute.wstring() + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
	}

	std::string FormatSize(uint64 bytes)
	{
		if (bytes < 1024)
			return std::to_string(bytes) + " bytes";
		return bytes < 1024 * 1024 ? std::format("{:.1f} kB", (double)bytes / 1024.0) : std::format("{:.1f} MB", (double)bytes / (1024.0 * 1024.0));
	}

	bool CanChange() { return !SceneManager::Get()->IsPlaying(); }

	void ShowError(const std::string& error)
	{
		ImGui::InsertNotification({ ImGuiToastType_Warning, "{}", error });
	}
}

bool RSE::AssetsWindow::Location::Contains(const AssetId& asset, bool isAssetEngine, bool recursive) const
{
	if (isAssetEngine != isEngine || (kind && asset.kind != *kind))
		return false;
	if (!kind)
		return recursive;
	return recursive ? folder.empty() || asset.name.starts_with(folder + "/") : GetParentFolder(asset.name) == folder;
}

AssetId RSE::AssetsWindow::Location::ToId(const std::string& name) const
{
	return { kind.value_or(AssetKind::Texture), name.empty() ? folder : Join(folder, name) };
}

void RSE::AssetsWindow::Init()
{
	VMap& data = Editor::Get()->GetWindowData(m_Name);
	m_TileSize = data.Fetch("TileSize", m_TileSize);
	const std::string kindName = data.Fetch("Kind", "");
	const std::string folder = data.Fetch("Folder", "");
	const bool isEngine = data.Fetch("Engine", false);
	if (const std::optional<AssetKind> kind = Assets::FindKind(kindName))
		m_Location = { kind, folder, isEngine && Assets::HasEngineFolder() };
}

void RSE::AssetsWindow::Release()
{
	VMap& data = Editor::Get()->GetWindowData(m_Name);
	data["TileSize"] = m_TileSize;
	data["Kind"] = std::string(m_Location.kind ? Assets::GetInfo(*m_Location.kind).name : "");
	data["Folder"] = m_Location.folder;
	data["Engine"] = m_Location.isEngine;
}

void RSE::AssetsWindow::Show(const AssetId& asset)
{
	const std::string path = Assets::FindFile(asset);
	if (path.empty())
		return;
	const bool isEngine = !path.starts_with(Assets::GetFolder(asset.kind, false));
	m_Enabled = true;
	m_TakeFocus = true;
	m_Filter.clear();
	m_KindFilter.reset();
	GoTo({ asset.kind, GetParentFolder(asset.name), isEngine });
	m_Selected = Item{ asset, false, isEngine };
	m_ScrollToSelected = true;
}

void RSE::AssetsWindow::RenameAssets(const AssetRenames& renames)
{
	if (m_Selected && !m_Selected->isFolder && !m_Selected->isEngine)
		m_Selected->id.name = renames.Find(m_Selected->id.kind, m_Selected->id.name).value_or(m_Selected->id.name);
}

void RSE::AssetsWindow::GoTo(const Location& location)
{
	m_Location = location;
	m_Selected.reset();
	m_OpenTree = true;
}

void RSE::AssetsWindow::Render()
{
	ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 60.f, ImGui::GetFontSize() * 22.f), ImGuiCond_FirstUseEver);
	if (std::exchange(m_TakeFocus, false))
		ImGui::SetNextWindowFocus();
	m_FolderRects.clear();
	const bool isVisible = ImGui::Begin(m_Name.c_str(), &m_Enabled, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
	if (isVisible)
	{
		// The folder may be gone.
		const std::vector<AssetFolder>& folders = Editor::Get()->GetAssetLibrary().GetList().folders;
		while (!m_Location.folder.empty() && std::find(folders.begin(), folders.end(), AssetFolder{ m_Location.ToId(), m_Location.isEngine }) == folders.end())
			m_Location.folder = GetParentFolder(m_Location.folder);

		DrawToolbar();
		ImGui::Separator();
		if (ImGui::BeginTable("Layout", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV, ImGui::GetContentRegionAvail()))
		{
			ImGui::TableSetupColumn("Folders", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 13.f);
			ImGui::TableSetupColumn("Items", ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			if (ImGui::BeginChild("Tree"))
				DrawTree();
			ImGui::EndChild();
			ImGui::TableSetColumnIndex(1);
			if (ImGui::BeginChild("Items"))
				DrawItems();
			ImGui::EndChild();
			ImGui::EndTable();
		}
		if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
			HandleKeys();
	}
	if (m_pOpenPopup)
		ImGui::OpenPopup(std::exchange(m_pOpenPopup, nullptr));
	DrawPopups();
	ImGui::End();
}

void RSE::AssetsWindow::DrawToolbar()
{
	const bool canAdd = !m_Location.isEngine && CanChange();
	ImGui::BeginDisabled(!canAdd);
	if (ImGui::Button(ICON_FA_PLUS " New"))
		ImGui::OpenPopup("New");
	if (ImGui::BeginPopup("New"))
	{
		DrawAddItems();
		ImGui::EndPopup();
	}
	ImGui::SameLine();
	if (ImGui::Button(ICON_FA_FILE_IMPORT " Import..."))
	{
		// After the windows are drawn: the dialog blocks the frame.
		Editor::Get()->Defer([this]()
			{
				std::string pattern;
				for (const AssetKindInfo& info : Assets::GetKinds())
				{
					for (const std::string& extension : info.extensions)
						pattern += (pattern.empty() ? "*" : ";*") + extension;
				}
				const std::string path = CorePlatform::OpenFileDialog("Import", "Assets", pattern);
				if (!path.empty())
					StartImport({ path }, m_Location);
			});
	}
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Copy a file into the project. You can also drop files and folders from Explorer on the editor.");

	// Where it is. Each part goes there.
	ImGui::SameLine();
	const auto crumb = [this](const std::string& label, const Location& location)
		{
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
			if (ImGui::Button((label + "##" + location.folder + (location.kind ? "k" : "")).c_str()) && !(location == m_Location))
				GoTo(location);
			ImGui::PopStyleColor();
			DropOnFolder(location);
			AddFolderRect(location);
		};
	const Location current = m_Location;
	crumb(current.isEngine ? "Engine" : "Project", { std::nullopt, "", current.isEngine });
	const auto next = []() { ImGui::SameLine(0.f, 0.f); ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("/"); ImGui::SameLine(0.f, 0.f); };
	if (current.kind)
	{
		next();
		crumb(GetKindLabel(*current.kind), { current.kind, "", current.isEngine });
		for (size_t end = 0; end < current.folder.size();)
		{
			end = std::min(current.folder.find('/', end + 1), current.folder.size());
			const std::string folder = current.folder.substr(0, end);
			next();
			crumb(GetFileName(folder), { current.kind, folder, current.isEngine });
		}
	}

	const float font = ImGui::GetFontSize();
	const float spacing = ImGui::GetStyle().ItemSpacing.x;
	const float width = font * (14.f + 8.f + 6.f) + spacing * 2.f;
	ImGui::SameLine();
	ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetContentRegionMax().x - width));
	ImGui::SetNextItemWidth(font * 14.f);
	Widgets::InputString("##Filter", m_Filter, 0, ICON_FA_MAGNIFYING_GLASS " Filter by name");
	ImGui::SameLine();
	ImGui::SetNextItemWidth(font * 8.f);
	if (ImGui::BeginCombo("##Kind", m_KindFilter ? GetKindLabel(*m_KindFilter).c_str() : "All kinds"))
	{
		if (ImGui::Selectable("All kinds", !m_KindFilter))
			m_KindFilter.reset();
		for (const AssetKindInfo& info : Assets::GetKinds())
		{
			if (ImGui::Selectable(GetKindLabel(info.kind).c_str(), m_KindFilter == info.kind))
			{
				m_KindFilter = info.kind;
				if (m_Location.kind && m_Location.kind != info.kind)
					GoTo({ std::nullopt, "", m_Location.isEngine });
			}
		}
		ImGui::EndCombo();
	}
	ImGui::SameLine();
	ImGui::SetNextItemWidth(font * 6.f);
	ImGui::SliderFloat("##Size", &m_TileSize, 4.f, 12.f, "");
	ImGui::SetItemTooltip("Size of the pictures");
}

void RSE::AssetsWindow::DrawTree()
{
	DrawTreeFolder({ std::nullopt, "", false }, "Project");
	if (Assets::HasEngineFolder())
		DrawTreeFolder({ std::nullopt, "", true }, "Engine");
	m_OpenTree = false;
}

void RSE::AssetsWindow::DrawTreeFolder(const Location& location, const std::string& label)
{
	std::vector<Location> children;
	if (!location.kind)
	{
		for (const AssetKindInfo& info : Assets::GetKinds())
			children.push_back({ info.kind, "", location.isEngine });
	}
	else
	{
		for (const AssetFolder& folder : Editor::Get()->GetAssetLibrary().GetList().folders)
		{
			if (location.Contains(folder.id, folder.isEngine, false))
				children.push_back({ folder.id.kind, folder.id.name, folder.isEngine });
		}
	}

	ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanAvailWidth;
	if (children.empty())
		flags |= ImGuiTreeNodeFlags_Leaf;
	if (location == m_Location)
		flags |= ImGuiTreeNodeFlags_Selected;
	if (!location.kind && !location.isEngine)
		flags |= ImGuiTreeNodeFlags_DefaultOpen;
	// Open those around the location when it changes.
	const bool isAround = location.isEngine == m_Location.isEngine && !(location == m_Location) &&
		(location.kind ? location.kind == m_Location.kind && (location.folder.empty() || m_Location.folder.starts_with(location.folder + "/")) : m_Location.kind.has_value());
	if (m_OpenTree && isAround)
		ImGui::SetNextItemOpen(true);

	const std::string id = label + "###" + (location.isEngine ? "E" : "P") + (location.kind ? std::to_string((int)*location.kind) : "") + "/" + location.folder;
	const bool isOpen = ImGui::TreeNodeEx((ICON_FA_FOLDER " " + id).c_str(), flags);
	if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
		GoTo(location);
	if (!location.folder.empty())
		AssetWidgets::DragSource({ location.ToId(), true, location.isEngine });
	DropOnFolder(location);
	AddFolderRect(location);
	if (!location.folder.empty() && ImGui::BeginPopupContextItem())
	{
		DrawItemMenu({ location.ToId(), true, location.isEngine });
		ImGui::EndPopup();
	}
	if (!isOpen)
		return;
	for (const Location& child : children)
		DrawTreeFolder(child, child.folder.empty() ? GetKindLabel(*child.kind) : GetFileName(child.folder));
	ImGui::TreePop();
}

void RSE::AssetsWindow::AddFolderRect(const Location& location)
{
	if (!location.isEngine)
		m_FolderRects.push_back({ location, ImGui::GetItemRectMin(), ImGui::GetItemRectMax() });
}

void RSE::AssetsWindow::DropOnFolder(const Location& location)
{
	if (location.isEngine || !location.kind || !CanChange())
		return;
	const std::optional<AssetWidgets::Dragged> dropped = AssetWidgets::DropTarget([&](const AssetWidgets::Dragged& dragged)
		{
			return !dragged.isEngine && dragged.asset.kind == *location.kind && GetParentFolder(dragged.asset.name) != location.folder &&
				!(dragged.isFolder && (location.folder + "/").starts_with(dragged.asset.name + "/"));
		});
	if (!dropped)
		return;
	Editor* pEditor = Editor::Get();
	pEditor->Defer([pEditor, asset = dropped->asset, name = Join(location.folder, GetFileName(dropped->asset.name))]()
		{
			std::string error;
			if (!pEditor->MoveAsset(asset, name, &error))
				ShowError(error);
		});
}

void RSE::AssetsWindow::UpdateItems()
{
	const AssetLibrary& library = Editor::Get()->GetAssetLibrary();
	const ItemsKey key{ library.GetVersion(), m_Location, m_Filter, m_KindFilter };
	if (key == m_ItemsKey)
		return;
	m_ItemsKey = key;
	m_Items.clear();
	const bool isSearch = !m_Filter.empty() || (m_KindFilter && !m_Location.kind);
	const std::string filter = Utils::ToLower(m_Filter);
	const auto matches = [&](const AssetId& id)
		{
			return (!m_KindFilter || id.kind == *m_KindFilter) && (filter.empty() || Utils::ToLower(GetFileName(id.name)).find(filter) != std::string::npos);
		};
	if (!isSearch && !m_Location.kind)
	{
		for (const AssetKindInfo& info : Assets::GetKinds())
			m_Items.push_back({ { info.kind, "" }, true, m_Location.isEngine });
		return;
	}
	for (const AssetFolder& folder : library.GetList().folders)
	{
		if (!isSearch && m_Location.Contains(folder.id, folder.isEngine, false))
			m_Items.push_back({ folder.id, true, folder.isEngine });
	}
	for (const AssetFile& file : library.GetList().files)
	{
		if (m_Location.Contains(file.id, file.isEngine, isSearch) && matches(file.id))
			m_Items.push_back({ file.id, false, file.isEngine });
	}
}

void RSE::AssetsWindow::DrawItems()
{
	UpdateItems();
	const ImGuiStyle& style = ImGui::GetStyle();
	const float tile = m_TileSize * ImGui::GetFontSize();
	const ImVec2 size(tile, tile + ImGui::GetTextLineHeightWithSpacing());
	const int columns = std::max((int)((ImGui::GetContentRegionAvail().x + style.ItemSpacing.x) / (size.x + style.ItemSpacing.x)), 1);
	const int rows = ((int)m_Items.size() + columns - 1) / columns;

	if (m_ScrollToSelected && m_Selected)
	{
		const auto it = std::find(m_Items.begin(), m_Items.end(), *m_Selected);
		if (it != m_Items.end())
		{
			ImGui::SetScrollY((float)((it - m_Items.begin()) / columns) * (size.y + style.ItemSpacing.y));
			m_ScrollToSelected = false;
		}
	}

	ImGuiListClipper clipper;	// Only what is seen gets a thumbnail.
	clipper.Begin(rows, size.y + style.ItemSpacing.y);
	while (clipper.Step())
	{
		for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row)
		{
			for (int column = 0; column < columns; ++column)
			{
				const size_t index = (size_t)row * columns + column;
				if (index >= m_Items.size())
					break;
				if (column > 0)
					ImGui::SameLine();
				DrawItem(m_Items[index], size);
			}
		}
	}
	if (m_Items.empty())
		ImGui::TextDisabled(m_Filter.empty() && !m_KindFilter ? "This folder is empty. Drop files from Explorer here to import them." : "Nothing found.");

	// The empty space: a menu, and a target for entities.
	if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsAnyItemHovered())
		m_Selected.reset();
	if (!m_Location.isEngine && ImGui::BeginPopupContextWindow("ItemsContext", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems))
	{
		DrawAddItems();
		if (m_Location.kind)
		{
			ImGui::Separator();
			if (ImGui::MenuItem(ICON_FA_FOLDER_OPEN " Show in Explorer"))
				ShowInExplorer(Assets::GetFolder(*m_Location.kind) + m_Location.folder, true);
		}
		ImGui::EndPopup();
	}
	const ImGuiPayload* pPayload = ImGui::GetDragDropPayload();
	const ImRect area(ImGui::GetWindowPos(), ImVec2(ImGui::GetWindowPos().x + ImGui::GetWindowSize().x, ImGui::GetWindowPos().y + ImGui::GetWindowSize().y));
	if (pPayload && pPayload->IsDataType(Widgets::EntityPayload) && !m_Location.isEngine && CanChange() &&
		ImGui::BeginDragDropTargetCustom(area, ImGui::GetID("EntityTarget")))
	{
		if (ImGui::AcceptDragDropPayload(Widgets::EntityPayload))
		{
			Editor* pEditor = Editor::Get();
			const ECS::Entity entity = ECS::Entity::FromId(*static_cast<const uint64*>(pPayload->Data));
			const std::string folder = m_Location.kind == AssetKind::Prefab ? m_Location.folder : "";
			pEditor->Defer([this, pEditor, entity, folder]()
				{
					const Level* pLevel = pEditor->GetLevel();
					if (!pLevel || !pLevel->IsValid(entity))
						return;
					std::string name = pLevel->GetEntityName(entity);
					for (char& c : name)
						c = std::string("<>:\"/\\|?*").find(c) != std::string::npos ? '_' : c;
					const AssetId prefab{ AssetKind::Prefab, AssetFiles::MakeFreeName({ AssetKind::Prefab, Join(folder, (name.empty() ? "Prefab" : name) + Prefabs::FileExtension) }) };
					if (pEditor->CreatePrefab(entity, Prefabs::GetFolder() + prefab.name))
						Show(prefab);
				});
		}
		ImGui::EndDragDropTarget();
	}
}

void RSE::AssetsWindow::DrawItem(const Item& item, const ImVec2& size)
{
	const Location location{ item.id.kind, item.id.name, item.isEngine };	// If it is a folder.
	const std::string label = item.id.name.empty() ? GetKindLabel(item.id.kind) : item.isFolder ? GetFileName(item.id.name) : Assets::GetLabel(item.id);
	ImGui::PushID((int)item.id.kind);
	ImGui::PushID(item.id.name.c_str());
	ImGui::PushID(item.isFolder);
	const ImVec2 min = ImGui::GetCursorScreenPos();
	const ImVec2 max(min.x + size.x, min.y + size.y);
	if (ImGui::Selectable("##Item", m_Selected == item, ImGuiSelectableFlags_AllowDoubleClick, size))
	{
		m_Selected = item;
		if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
			Open(item);
	}
	const bool isHovered = ImGui::IsItemHovered();
	const bool showTooltip = ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip) && !ImGui::GetDragDropPayload();
	if (!item.id.name.empty())
		AssetWidgets::DragSource({ item.id, item.isFolder, item.isEngine });
	if (item.isFolder)
	{
		DropOnFolder(location);
		AddFolderRect(location);
	}
	if (!item.id.name.empty() && ImGui::BeginPopupContextItem("ItemContext"))
	{
		m_Selected = item;
		DrawItemMenu(item);
		ImGui::EndPopup();
	}

	ImDrawList* pDrawList = ImGui::GetWindowDrawList();
	const float padding = ImGui::GetFontSize() * 0.25f;
	const ImVec2 pictureMin(min.x + padding, min.y + padding);
	const ImVec2 pictureMax(max.x - padding, min.y + size.x - padding);
	if (item.isFolder)
	{
		const float fontSize = (pictureMax.y - pictureMin.y) * 0.6f;
		const ImVec2 textSize = ImGui::GetFont()->CalcTextSizeA(fontSize, FLT_MAX, 0.f, ICON_FA_FOLDER);
		pDrawList->AddText(ImGui::GetFont(), fontSize, ImVec2((min.x + max.x - textSize.x) * 0.5f, (pictureMin.y + pictureMax.y - textSize.y) * 0.5f),
			ImGui::GetColorU32(ImVec4(0.72f, 0.62f, 0.42f, 1.f)), ICON_FA_FOLDER);
	}
	else
	{
		AssetWidgets::DrawThumbnail(pDrawList, item.id, pictureMin, pictureMax);
		if (item.id.kind == AssetKind::Sound && AudioSystem::Get()->GetPreview() == item.id.name)
			pDrawList->AddText(pictureMin, ImGui::GetColorU32(ImGuiCol_Text), ICON_FA_PLAY);
	}
	// The name, in the middle if it fits.
	const float textWidth = ImGui::CalcTextSize(label.c_str()).x;
	const float room = size.x - padding * 2.f;
	const ImVec2 textMin(min.x + padding + std::max((room - textWidth) * 0.5f, 0.f), min.y + size.x);
	ImGui::RenderTextEllipsis(pDrawList, textMin, ImVec2(max.x - padding, max.y), max.x - padding, max.x - padding, label.c_str(), nullptr, nullptr);

	if (isHovered && showTooltip && ImGui::BeginTooltip())
	{
		if (item.isFolder)
			ImGui::Text("%s", item.id.name.empty() ? Assets::GetInfo(item.id.kind).folder : item.id.name.c_str());
		else
		{
			ImGui::Text("%s", item.id.name.c_str());
			for (const AssetFile& file : Editor::Get()->GetAssetLibrary().GetList().files)
			{
				if (file.id == item.id)
					ImGui::TextDisabled("%s, %s%s", Assets::GetInfo(file.id.kind).name, FormatSize(file.size).c_str(), file.isEngine ? ", of the engine" : "");
			}
		}
		ImGui::EndTooltip();
	}
	ImGui::PopID();
	ImGui::PopID();
	ImGui::PopID();
}

void RSE::AssetsWindow::DrawItemMenu(const Item& item)
{
	Editor* pEditor = Editor::Get();
	const bool canChange = !item.isEngine && CanChange();
	if (item.isFolder || item.id.kind == AssetKind::Level || item.id.kind == AssetKind::Prefab || item.id.kind == AssetKind::Material)
	{
		if (ImGui::MenuItem(ICON_FA_FOLDER_OPEN " Open"))
			Open(item);
	}
	else if (item.id.kind == AssetKind::Sound && ImGui::MenuItem(ICON_FA_PLAY " Play"))
		Open(item);
	if (!item.isFolder && item.id.kind != AssetKind::Level && item.id.kind != AssetKind::Material && ImGui::MenuItem(ICON_FA_PLUS " Add to Level"))
		pEditor->Defer([pEditor, asset = item.id]() { pEditor->PlaceAsset(asset); });
	ImGui::Separator();
	if (ImGui::MenuItem(ICON_FA_PEN " Rename...", "F2", false, canChange))
		StartRename(item);
	if (ImGui::MenuItem(ICON_FA_TRASH " Delete...", "Del", false, canChange))
		StartDelete(item);
	ImGui::Separator();
	if (ImGui::MenuItem(ICON_FA_MAGNIFYING_GLASS " Find Uses..."))
	{
		m_PopupItem = item;
		m_IsDeleting = false;
		m_Uses = AssetFiles::FindUses(item.id);
		m_pOpenPopup = s_UsesPopup;
	}
	if (ImGui::MenuItem(ICON_FA_COPY " Copy Name"))
		ImGui::SetClipboardText(item.id.name.c_str());
	if (ImGui::MenuItem(ICON_FA_FOLDER_OPEN " Show in Explorer"))
		ShowInExplorer(Assets::GetFolder(item.id.kind, item.isEngine) + item.id.name, item.isFolder);
}

void RSE::AssetsWindow::DrawAddItems()
{
	const bool canChange = CanChange();
	Editor* pEditor = Editor::Get();
	// Those of a kind go to the open folder if it is of that kind.
	const auto folderOf = [this](AssetKind kind) { return m_Location.kind == kind ? m_Location.folder : std::string(); };
	if (ImGui::MenuItem(ICON_FA_FOLDER_PLUS " Folder...", nullptr, false, canChange && m_Location.kind))
	{
		AskName("New Folder", "", [this, location = m_Location](const std::string& name, std::string& error)
			{
				if (!AssetFiles::CreateFolder(*location.kind, Join(location.folder, name), &error))
					return false;
				Editor::Get()->GetAssetLibrary().Refresh();
				return true;
			});
	}
	for (const LevelDimension dimension : { LevelDimension::TwoD, LevelDimension::ThreeD })
	{
		if (!ImGui::MenuItem(dimension == LevelDimension::TwoD ? ICON_FA_MAP " 2D Level..." : ICON_FA_MAP " 3D Level...", nullptr, false, canChange))
			continue;
		AskName("New Level", "", [this, dimension, folder = folderOf(AssetKind::Level)](const std::string& name, std::string& error)
			{
				const std::string created = AssetFiles::CreateLevel(Join(folder, name), dimension, &error);
				Editor::Get()->GetAssetLibrary().Refresh();
				if (!created.empty())
					Show({ AssetKind::Level, created });
				return !created.empty();
			});
	}
	if (ImGui::MenuItem(ICON_FA_PALETTE " Material...", nullptr, false, canChange))
	{
		AskName("New Material", "", [this, pEditor, folder = folderOf(AssetKind::Material)](const std::string& name, std::string& error)
			{
				const std::string created = Materials::Create(Join(folder, name), {}, &error);
				pEditor->GetAssetLibrary().Refresh();
				if (!created.empty())
				{
					Show({ AssetKind::Material, created });
					pEditor->ShowMaterial(created);
				}
				return !created.empty();
			});
	}
	ImGui::TextDisabled("Drag an entity here to make a prefab.");
}

void RSE::AssetsWindow::HandleKeys()
{
	if (!m_Selected || ImGui::GetIO().WantTextInput || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
		return;
	if (ImGui::IsKeyPressed(ImGuiKey_Enter, false))
		Open(*m_Selected);
	if (!m_Selected || m_Selected->isEngine || m_Selected->id.name.empty() || !CanChange())
		return;
	if (ImGui::IsKeyPressed(ImGuiKey_F2, false))
		StartRename(*m_Selected);
	else if (ImGui::IsKeyPressed(ImGuiKey_Delete, false))
		StartDelete(*m_Selected);
}

void RSE::AssetsWindow::Open(const Item& item)
{
	Editor* pEditor = Editor::Get();
	if (item.isFolder)
	{
		m_Filter.clear();
		GoTo({ item.id.kind, item.id.name, item.isEngine });
		return;
	}
	switch (item.id.kind)
	{
	case AssetKind::Level:
		pEditor->OpenLevel(Assets::FindFile(item.id));
		break;
	case AssetKind::Prefab:
		pEditor->OpenPrefab(Assets::FindFile(item.id));
		break;
	case AssetKind::Material:
		pEditor->ShowMaterial(item.id.name);
		break;
	case AssetKind::Sound:
		if (AudioSystem::Get()->GetPreview() == item.id.name)
			AudioSystem::Get()->StopPreview();
		else
			AudioSystem::Get()->PlayPreview(item.id.name);
		break;
	default:
		break;
	}
}

void RSE::AssetsWindow::AskName(const std::string& title, const std::string& name, std::function<bool(const std::string&, std::string&)> action)
{
	m_NameTitle = title;
	m_NewName = name;
	m_NameError.clear();
	m_NameAction = std::move(action);
	m_pOpenPopup = s_NamePopup;
}

void RSE::AssetsWindow::StartRename(const Item& item)
{
	const std::string folder = GetParentFolder(item.id.name);
	AskName("Rename", item.isFolder ? GetFileName(item.id.name) : Assets::GetLabel(item.id), [this, item, folder](const std::string& name, std::string& error)
		{
			const std::string extension = item.isFolder ? "" : Assets::GetExtension(item.id.kind, item.id.name);
			const std::string newName = Join(folder, Utils::ToLower(name).ends_with(Utils::ToLower(extension)) ? name : name + extension);
			return Editor::Get()->MoveAsset(item.id, newName, &error);
		});
}

void RSE::AssetsWindow::StartDelete(const Item& item)
{
	m_PopupItem = item;
	m_IsDeleting = true;
	m_Uses = AssetFiles::FindUses(item.id);
	m_pOpenPopup = s_UsesPopup;
}

void RSE::AssetsWindow::DrawPopups()
{
	const float font = ImGui::GetFontSize();
	const ImVec4 errorColor(1.f, 0.45f, 0.4f, 1.f);
	if (ImGui::BeginPopupModal((m_NameTitle + s_NamePopup).c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		if (ImGui::IsWindowAppearing())
			ImGui::SetKeyboardFocusHere();
		ImGui::SetNextItemWidth(font * 20.f);
		bool confirmed = Widgets::InputString("##Name", m_NewName, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll, "Name");
		if (!m_NameError.empty())
		{
			ImGui::PushTextWrapPos(font * 20.f);
			ImGui::TextColored(errorColor, "%s", m_NameError.c_str());
			ImGui::PopTextWrapPos();
		}
		ImGui::BeginDisabled(m_NewName.empty());
		confirmed |= ImGui::Button("OK", ImVec2(font * 6.f, 0.f));
		ImGui::EndDisabled();
		ImGui::SameLine();
		const bool cancelled = ImGui::Button("Cancel", ImVec2(font * 6.f, 0.f)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
		if (cancelled)
			ImGui::CloseCurrentPopup();
		else if (confirmed && !m_NewName.empty())
		{
			ImGui::CloseCurrentPopup();
			// It may replace the level. If it fails, the popup comes back with the reason.
			Editor::Get()->Defer([this]()
				{
					std::string error;
					if (!m_NameAction(m_NewName, error))
					{
						m_NameError = error;
						m_pOpenPopup = s_NamePopup;
					}
				});
		}
		ImGui::EndPopup();
	}

	ImGui::SetNextWindowSizeConstraints(ImVec2(font * 24.f, 0.f), ImVec2(font * 50.f, font * 40.f));
	if (ImGui::BeginPopupModal(s_UsesPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		const std::string name = Assets::GetInfo(m_PopupItem.id.kind).folder + m_PopupItem.id.name;
		if (m_IsDeleting)
			ImGui::Text("Move '%s' to the recycle bin?", name.c_str());
		else
			ImGui::Text("Uses of '%s'", name.c_str());
		ImGui::Spacing();
		if (m_Uses.empty())
			ImGui::TextDisabled("No level, prefab or material uses it. Code may.");
		else
		{
			if (m_IsDeleting)
				ImGui::TextColored(Widgets::UnsavedChangesColor(), m_Uses.size() == 1 ? "It is used, and will be missing there:" : "It is used %d times, and will be missing there:", (int)m_Uses.size());
			const float height = std::min((float)m_Uses.size(), 12.f) * ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().WindowPadding.y * 2.f;
			if (ImGui::BeginChild("Uses", ImVec2(font * 40.f, height), true))
			{
				for (const AssetUse& use : m_Uses)
					ImGui::Text("%s  -  %s", use.file.c_str(), use.where.c_str());
			}
			ImGui::EndChild();
		}
		ImGui::Spacing();
		if (m_IsDeleting)
		{
			if (ImGui::Button("Delete", ImVec2(font * 7.f, 0.f)))
			{
				ImGui::CloseCurrentPopup();
				Editor* pEditor = Editor::Get();
				pEditor->Defer([this, pEditor]()
					{
						std::string error;
						if (pEditor->DeleteAsset(m_PopupItem.id, &error))
							m_Selected.reset();
						else
							ShowError(error);
					});
			}
			ImGui::SameLine();
		}
		if (ImGui::Button(m_IsDeleting ? "Cancel" : "Close", ImVec2(font * 7.f, 0.f)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false))
			ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
	}
	DrawImportPopup();
}

void RSE::AssetsWindow::DropFiles(const std::vector<std::string>& paths, const glm::vec2& position)
{
	Location location = m_Location;
	for (const FolderRect& rect : m_FolderRects)
	{
		if (position.x >= rect.min.x && position.y >= rect.min.y && position.x < rect.max.x && position.y < rect.max.y)
			location = rect.location;
	}
	m_Enabled = true;
	m_TakeFocus = true;
	StartImport(paths, location);
}

void RSE::AssetsWindow::StartImport(const std::vector<std::string>& paths, const Location& location)
{
	if (!CanChange())
	{
		ShowError("Stop the game to import assets.");
		return;
	}
	m_Import = AssetFiles::PlanImport(paths, location.kind && !location.isEngine ? location.ToId() : AssetId());
	if (!m_Import.unsupported.empty())
	{
		const std::string first = GetFileName(m_Import.unsupported.front());
		ShowError(m_Import.unsupported.size() == 1 ? "'" + first + "' is no kind of asset that the engine knows."
			: "'" + first + "' and " + std::to_string(m_Import.unsupported.size() - 1) + " others are no kind of asset that the engine knows.");
	}
	if (m_Import.items.empty())
		return;
	if (std::any_of(m_Import.items.begin(), m_Import.items.end(), [](const AssetFiles::ImportItem& item) { return item.exists; }))
		m_pOpenPopup = s_ImportPopup;
	else
		FinishImport(AssetFiles::ExistingFiles::Skip);
}

void RSE::AssetsWindow::FinishImport(AssetFiles::ExistingFiles existing)
{
	Editor::Get()->Defer([this, existing]()
		{
			const std::vector<AssetId> imported = Editor::Get()->ImportAssets(m_Import, existing); // What fails is logged, so shown.
			m_Import = {};
			if (imported.empty())
				return;
			ImGui::InsertNotification({ ImGuiToastType_Success, "Imported {}.", imported.size() == 1 ? "'" + imported.front().name + "'" : std::to_string(imported.size()) + " files" });
			Show(imported.front());
		});
}

void RSE::AssetsWindow::DrawImportPopup()
{
	if (!ImGui::BeginPopupModal(s_ImportPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		return;
	const float font = ImGui::GetFontSize();
	size_t count = 0;
	std::string first;
	for (const AssetFiles::ImportItem& item : m_Import.items)
	{
		if (item.exists && count++ == 0)
			first = item.asset.name;
	}
	if (count == 1)
		ImGui::Text("The project already has '%s'.", first.c_str());
	else
		ImGui::Text("The project already has %d of these files, such as '%s'.", (int)count, first.c_str());
	ImGui::Spacing();
	std::optional<AssetFiles::ExistingFiles> choice;
	if (ImGui::Button("Replace", ImVec2(font * 7.f, 0.f)))
		choice = AssetFiles::ExistingFiles::Replace;
	ImGui::SetItemTooltip("What uses it shows the new file.");
	ImGui::SameLine();
	if (ImGui::Button("Keep Both", ImVec2(font * 7.f, 0.f)))
		choice = AssetFiles::ExistingFiles::KeepBoth;
	ImGui::SetItemTooltip("The new one gets a number after its name.");
	if (m_Import.items.size() > count)
	{
		ImGui::SameLine();
		if (ImGui::Button("Skip", ImVec2(font * 7.f, 0.f)))
			choice = AssetFiles::ExistingFiles::Skip;
		ImGui::SetItemTooltip("Import only the others.");
	}
	ImGui::SameLine();
	const bool cancelled = ImGui::Button("Cancel", ImVec2(font * 7.f, 0.f)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
	if (choice)
		FinishImport(*choice);
	if (choice || cancelled)
		ImGui::CloseCurrentPopup();
	ImGui::EndPopup();
}
