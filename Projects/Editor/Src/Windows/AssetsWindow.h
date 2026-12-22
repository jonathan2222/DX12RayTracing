#pragma once

#include "EditorWindow.h"
#include "Assets/AssetFiles.h"

#include <optional>
#include <string>
#include <vector>

namespace RSE
{
	/*
		The project's assets, and those of the engine: folders on the left, and what is in the chosen one on the right.

		- Drag an asset into the Canvas, onto an entity or a layer in the Hierarchy, or onto a field that takes its kind.
		- Double click: opens a level, a prefab or a material, plays a sound.
		- Drag files onto a folder to move them. F2 renames and Delete deletes what is selected. What uses an asset is changed
		  with it, or shown before it is deleted.
		- Drop files or folders from Explorer on the editor to import them. Drag an entity in to make it a prefab.

		With a filter, everything below the folder is searched. The engine's assets cannot be changed.
	*/
	class AssetsWindow : public EditorWindow
	{
	public:
		static constexpr const char* Name = "Assets";

		AssetsWindow(const std::string& name, bool enabled) : EditorWindow(name, enabled) {}

		virtual void Init() override;
		virtual void Release() override;

		// Goes to the folder of the asset and selects it.
		void Show(const RS::AssetId& asset);
		// Files dropped on the editor's window. They go to the folder under 'position', or else to the open one.
		void DropFiles(const std::vector<std::string>& paths, const glm::vec2& position);

		virtual void RenameAssets(const RS::AssetRenames& renames) override;

	protected:
		virtual void Render() override;

	private:
		// A folder of the project or the engine. Without a kind it is the one with the folders of all kinds.
		struct Location
		{
			std::optional<RS::AssetKind>	kind;
			std::string						folder;		// In that of the kind.
			bool							isEngine = false;

			bool operator==(const Location&) const = default;
			bool Contains(const RS::AssetId& asset, bool isAssetEngine, bool recursive) const;
			RS::AssetId ToId(const std::string& name = "") const;	// Of something in it.
		};
		struct Item
		{
			RS::AssetId	id;
			bool		isFolder = false;
			bool		isEngine = false;

			bool operator==(const Item&) const = default;
		};
		// Where a folder was drawn, for files from Explorer: ImGui does not know about those.
		struct FolderRect
		{
			Location	location;
			ImVec2		min, max;
		};

		void DrawToolbar();
		void DrawTree();
		void DrawTreeFolder(const Location& location, const std::string& label);
		void DrawItems();
		void DrawItem(const Item& item, const ImVec2& size);
		void DrawItemMenu(const Item& item);
		void DrawAddItems();
		void DrawPopups();
		void DrawImportPopup();
		void HandleKeys();
		void UpdateItems();
		// Moves what is dropped on the last item into the folder.
		void DropOnFolder(const Location& location);
		void AddFolderRect(const Location& location);

		void GoTo(const Location& location);
		void Open(const Item& item);
		void AskName(const std::string& title, const std::string& name, std::function<bool(const std::string& name, std::string& outError)> action);
		void StartRename(const Item& item);
		void StartDelete(const Item& item);
		void StartImport(const std::vector<std::string>& paths, const Location& location);
		void FinishImport(RS::AssetFiles::ExistingFiles existing);

	private:
		Location				m_Location;
		std::optional<Item>		m_Selected;
		std::string				m_Filter;
		std::optional<RS::AssetKind> m_KindFilter;
		float					m_TileSize = 6.f;		// In letters high.
		bool					m_TakeFocus = false;
		bool					m_ScrollToSelected = false;
		bool					m_OpenTree = true;		// To show the location.

		// What is shown, made when something changes.
		std::vector<Item>		m_Items;
		struct ItemsKey
		{
			uint64		version = ~0ull;
			Location	location;
			std::string	filter;
			std::optional<RS::AssetKind> kind;

			bool operator==(const ItemsKey&) const = default;
		} m_ItemsKey;

		std::vector<FolderRect>	m_FolderRects;

		// Popups. Each opens at the end of Render, outside of what asked for it.
		const char*				m_pOpenPopup = nullptr;
		std::string				m_NameTitle;
		std::string				m_NewName;
		std::string				m_NameError;
		std::function<bool(const std::string&, std::string&)> m_NameAction;
		Item					m_PopupItem;
		std::vector<RS::AssetUse> m_Uses;
		bool					m_IsDeleting = false;	// Else the uses are only shown.
		RS::AssetFiles::ImportPlan m_Import;
	};
}
