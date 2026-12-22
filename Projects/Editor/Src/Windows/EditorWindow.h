#pragma once

// All editor windows are rendered using ImGui.
#include "Render/ImGuiRenderer.h"

#include <nlohmann/json.hpp>

#include <vector>

namespace RS
{
	class AssetRenames;
	struct SceneTarget;
}

namespace RSE
{
	class EditorWindow
	{
	public:
		explicit EditorWindow(const std::string& name, bool enabled = false)
			: m_Name(name)
			, m_Enabled(enabled)
		{}
		virtual ~EditorWindow() = default;

		virtual void Init() {};
		virtual void Release() {};
	protected:
		virtual void Update() {};
		virtual void FixedUpdate() {};
		virtual void Render() = 0; // All editor windows must implement a render function.

	public:
		std::string GetName() const { return m_Name; }
		bool& GetEnable() { return m_Enabled; }
		virtual bool GetEnableRequirements() const { return true; };

		// Adds the textures the window wants the level drawn into this frame. Called for every window (also closed ones)
		// after they were all drawn and the deferred edits were made, so the picture matches what they drew over it.
		virtual void AddSceneTargets(std::vector<RS::SceneTarget>& /*targets*/) {}

		// ------------------------------------------- Undo history (EditorHistory) -------------------------------------------
		// The state of the window that the user changes and can undo (a camera, a filter), as JSON. Compared every frame,
		// so keep it small. Null: nothing to undo.
		virtual nlohmann::json GetHistoryState() const { return nullptr; }
		// Puts back a state GetHistoryState returned. Called after the level was restored.
		virtual void SetHistoryState(const nlohmann::json& /*state*/) {}
		// Whether the state is a view of the level. When a game that went to another level stops, those go back to what they
		// were before play. Otherwise it is part of the project, and changing it while playing is a step to undo.
		virtual bool IsHistoryStateOfLevel() const { return true; }
		// A few words for the History window on what changed between two states, such as "Move camera".
		virtual std::string DescribeHistoryChange(const nlohmann::json& /*before*/, const nlohmann::json& /*after*/) const { return m_Name + " settings"; }

		// ---------------------------------------------------- Assets ----------------------------------------------------
		// Asset files were renamed: change the names that the window keeps, and those in a state of GetHistoryState.
		virtual void RenameAssets(const RS::AssetRenames& /*renames*/) {}
		virtual void RenameInHistoryState(nlohmann::json& /*state*/, const RS::AssetRenames& /*renames*/) const {}

		// These are the functions that are called by the editor.
		void SuperUpdate() { if (!CanProcess()) return; Update(); }
		void SuperRender() { if (!CanProcess()) return; Render(); }
		void SuperFixedUpdate() { if (!CanProcess()) return; FixedUpdate(); }

	private:
		bool CanProcess() const { return m_Enabled && GetEnableRequirements(); }

	protected:
		std::string m_Name;
		bool m_Enabled;
	};
}