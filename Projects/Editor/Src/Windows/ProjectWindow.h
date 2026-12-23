#pragma once

#include "../ProjectSettings.h"
#include "EditorWindow.h"

#include <optional>
#include <string>

namespace RSE
{
	// Edits the project file. Changes are saved when the mouse or the key is let go, and can be undone. The input actions and
	// the collision layers have windows of their own.
	class ProjectWindow : public EditorWindow
	{
	public:
		static constexpr const char* Name = "Project Settings";

		ProjectWindow(const std::string& name, bool enabled) : EditorWindow(name, enabled) {}

		// Undo history: the settings.
		virtual nlohmann::json GetHistoryState() const override;
		virtual void SetHistoryState(const nlohmann::json& state) override;
		virtual std::string DescribeHistoryChange(const nlohmann::json& before, const nlohmann::json& after) const override;
		virtual bool IsHistoryStateOfLevel() const override { return false; }
		virtual void RenameAssets(const RS::AssetRenames& renames) override;
		virtual void RenameInHistoryState(nlohmann::json& state, const RS::AssetRenames& renames) const override;

	protected:
		virtual void Render() override;

	private:
		std::optional<ProjectSettings> m_Edited;	// What is not saved yet.
	};
}
