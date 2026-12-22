#pragma once

#include "EditorWindow.h"
#include "Render/Material.h"

#include <map>
#include <string>
#include <vector>

namespace RSE
{
	/*
		The project's materials (Render/Material.h): choose one, change it, or make a new one. A change is seen at once
		wherever the material is used, is saved when the edit is done, and can be undone. Making a material cannot be undone.
	*/
	class MaterialsWindow : public EditorWindow
	{
	public:
		static constexpr const char* Name = "Materials";

		MaterialsWindow(const std::string& name, bool enabled) : EditorWindow(name, enabled) {}

		// Opens the window with this material.
		void Show(const std::string& material);

		// Undo history: the materials changed here in this session.
		virtual nlohmann::json GetHistoryState() const override;
		virtual void SetHistoryState(const nlohmann::json& state) override;
		virtual std::string DescribeHistoryChange(const nlohmann::json& before, const nlohmann::json& after) const override;
		virtual bool IsHistoryStateOfLevel() const override { return false; }

		virtual void RenameAssets(const RS::AssetRenames& renames) override;
		virtual void RenameInHistoryState(nlohmann::json& state, const RS::AssetRenames& renames) const override;
		// Saves an edit that is not done yet.
		void SaveEdit();

	protected:
		virtual void Render() override;

	private:
		void DrawList();
		void DrawNewPopup();
		void DrawMaterial();
		void Refresh() { m_Names = RS::Materials::ListFiles(); }

	private:
		std::vector<std::string> m_Names;
		std::string	m_Selected;
		std::string	m_NewName;
		bool		m_CopySelected = false;	// The new material starts as the selected one.
		uint64		m_SeenAssets = ~0ull;	// AssetLibrary::GetVersion.
		bool		m_TakeFocus = false;
		std::string	m_Unsaved;				// Being edited: saved when the mouse or the keyboard is done.
		std::map<std::string, RS::Material> m_Originals;	// Of those changed, before the first change.
	};
}
