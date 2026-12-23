#include "PreCompiled.h"
#include "ProjectWindow.h"

#include "../Editor.h"
#include "Assets/AssetReferences.h"
#include "BuildWindow.h"
#include "EditorWidgets.h"
#include "FieldWidgets.h"
#include "GUI/IconsFontAwesome6.h"
#include "GUI/ImGuiNotify.h"
#include "InputWindow.h"
#include "PhysicsWindow.h"
#include "Project/PackagedGame.h"
#include "Project/Project.h"

#include <nlohmann/json.hpp>

using namespace RS;

nlohmann::json RSE::ProjectWindow::GetHistoryState() const
{
	const Project* pProject = Project::GetActive();
	return pProject ? ProjectSettings::Of(*pProject).ToJson() : nlohmann::json();
}

void RSE::ProjectWindow::SetHistoryState(const nlohmann::json& state)
{
	m_Edited.reset();
	const Project* pProject = Project::GetActive();
	if (!pProject || !state.is_object() || state == GetHistoryState())
		return;
	ProjectSettings settings = ProjectSettings::Of(*pProject);
	try
	{
		settings.Read(state);
	}
	catch (const std::exception&)
	{
		return;
	}
	Editor::Get()->SetProjectSettings(settings); // On failure it is logged, so shown as a toast.
}

std::string RSE::ProjectWindow::DescribeHistoryChange(const nlohmann::json& before, const nlohmann::json& after) const
{
	if (before.is_object() && after.is_object())
	{
		for (const auto& [name, value] : after.items())
		{
			if (!before.contains(name) || before[name] != value)
				return "Change " + name + " of the project";
		}
	}
	return "Change the project";
}

void RSE::ProjectWindow::RenameAssets(const AssetRenames& renames)
{
	if (!m_Edited)
		return;
	m_Edited->icon = renames.Find(AssetKind::Texture, m_Edited->icon).value_or(m_Edited->icon);
	m_Edited->startLevel = renames.Find(AssetKind::Level, m_Edited->startLevel).value_or(m_Edited->startLevel);
}

void RSE::ProjectWindow::RenameInHistoryState(nlohmann::json& state, const AssetRenames& renames) const
{
	if (!state.is_object())
		return;
	for (const FieldInfo& field : ProjectSettings::GetInfo().fields)
	{
		if (field.type != FieldType::Asset || !state.contains(field.name))
			continue;
		const std::string name = state[field.name].get<std::string>();
		state[field.name] = renames.Find(field.assetKind, name).value_or(name);
	}
}

void RSE::ProjectWindow::Render()
{
	const Project* pProject = Project::GetActive();
	Editor* pEditor = Editor::Get();
	if (m_Edited && pProject && !ImGui::IsAnyItemActive())
	{
		if (m_Edited->name.empty())
			ImGui::InsertNotification({ ImGuiToastType_Warning, "The project needs a name." });
		else if (*m_Edited != ProjectSettings::Of(*pProject))
			pEditor->SetProjectSettings(*m_Edited);
		m_Edited.reset();
	}

	ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 32.f, ImGui::GetFontSize() * 26.f), ImGuiCond_FirstUseEver);
	if (!ImGui::Begin(m_Name.c_str(), &m_Enabled))
	{
		ImGui::End();
		return;
	}
	Level* pLevel = pEditor->GetLevel();
	if (!pProject || !pLevel)
	{
		ImGui::TextWrapped("%s", "No project is open: this editor was started without one. File > New Game makes one.");
		ImGui::End();
		return;
	}

	ImGui::TextDisabled("%s", pProject->filePath.c_str());
	ImGui::Separator();
	ProjectSettings settings = m_Edited.value_or(ProjectSettings::Of(*pProject));
	if (FieldWidgets::BeginTable("Settings"))
	{
		if (FieldWidgets::DrawFields(*pLevel, ProjectSettings::GetInfo(), &settings))
			m_Edited = settings;
		ImGui::EndTable();
	}
	ImGui::Spacing();
	ImGui::TextDisabled("The player's settings are in %s", PackagedGame::GetUserFolder(*pProject).c_str());
	ImGui::SetItemTooltip("Of a built game. The window is as above until the player changes it, and again after it is changed here.");
	ImGui::Separator();

	if (ImGui::Button(ICON_FA_GAMEPAD " Input Actions"))
		pEditor->ShowWindow(InputWindow::Name);
	ImGui::SameLine();
	if (ImGui::Button(ICON_FA_LAYER_GROUP " Collision Layers"))
		pEditor->ShowWindow(PhysicsWindow::Name);
	ImGui::SameLine();
	if (ImGui::Button(ICON_FA_BOX_ARCHIVE " Build Game"))
		pEditor->ShowWindow(BuildWindow::Name);
	ImGui::End();
}
