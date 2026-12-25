#include "PreCompiled.h"
#include "MaterialsWindow.h"

#include "../Editor.h"
#include "AssetWidgets.h"
#include "Assets/AssetReferences.h"
#include "EditorWidgets.h"
#include "FieldWidgets.h"
#include "GUI/IconsFontAwesome6.h"
#include "GUI/ImGuiNotify.h"
#include "Scene/ComponentReflection.h"
#include "Scene/Level.h"

#include <nlohmann/json.hpp>

using namespace RS;

namespace
{
	std::string GetLabel(const std::string& name)
	{
		return name.ends_with(Materials::FileExtension) ? name.substr(0, name.size() - std::string(Materials::FileExtension).size()) : name;
	}
}

void RSE::MaterialsWindow::Show(const std::string& material)
{
	m_Enabled = true;
	m_TakeFocus = true;
	m_Selected = material;
	Refresh();
}

nlohmann::json RSE::MaterialsWindow::GetHistoryState() const
{
	nlohmann::json state = nlohmann::json::object();
	for (const auto& [name, original] : m_Originals)
		state[name] = Materials::ToJson(*Materials::Get(name));
	return state;
}

void RSE::MaterialsWindow::SetHistoryState(const nlohmann::json& state)
{
	for (const auto& [name, original] : m_Originals)
	{
		Material material = original; // From before its first change: the state does not have it.
		if (state.is_object() && state.contains(name) && !Materials::FromJson(state[name], material))
			continue;
		if (material == *Materials::Get(name) || !Materials::GetLoadError(name).empty())
			continue;
		Materials::Set(name, material);
		Materials::Save(name);
	}
}

std::string RSE::MaterialsWindow::DescribeHistoryChange(const nlohmann::json& before, const nlohmann::json& after) const
{
	for (const auto& [name, original] : m_Originals)
	{
		const nlohmann::json& a = before.is_object() && before.contains(name) ? before[name] : Materials::ToJson(original);
		const nlohmann::json& b = after.is_object() && after.contains(name) ? after[name] : Materials::ToJson(original);
		if (a == b)
			continue;
		for (const auto& [field, value] : b["material"].items())
		{
			if (a["material"].value(field, nlohmann::json()) != value)
				return "Change " + field + " of the material '" + GetLabel(name) + "'";
		}
	}
	return "Change a material";
}

void RSE::MaterialsWindow::SaveEdit()
{
	if (!m_Unsaved.empty())
		Materials::Save(m_Unsaved); // On failure it is logged, so shown as a toast.
	m_Unsaved.clear();
}

void RSE::MaterialsWindow::RenameAssets(const AssetRenames& renames)
{
	const auto rename = [&](const std::string& name) { return renames.Find(AssetKind::Material, name).value_or(name); };
	m_Selected = rename(m_Selected);
	std::map<std::string, Material> originals;
	for (auto& [name, original] : m_Originals)
	{
		nlohmann::json document = Materials::ToJson(original);
		if (AssetReferences::Rename(document, { AssetKind::Material, name }, renames))
			Materials::FromJson(document, original);
		originals.emplace(rename(name), original);
	}
	m_Originals = std::move(originals);
	Refresh();
}

void RSE::MaterialsWindow::RenameInHistoryState(nlohmann::json& state, const AssetRenames& renames) const
{
	if (!state.is_object())
		return;
	nlohmann::json renamed = nlohmann::json::object();
	for (auto& [name, material] : state.items())
	{
		AssetReferences::Rename(material, { AssetKind::Material, name }, renames);
		renamed[renames.Find(AssetKind::Material, name).value_or(name)] = std::move(material);
	}
	state = std::move(renamed);
}

void RSE::MaterialsWindow::Render()
{
	if (!ImGui::IsAnyItemActive())
		SaveEdit();
	if (const uint64 version = Editor::Get()->GetAssetLibrary().GetVersion(); version != m_SeenAssets)
	{
		m_SeenAssets = version;
		Refresh();
	}

	ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 42.f, ImGui::GetFontSize() * 26.f), ImGuiCond_FirstUseEver);
	if (std::exchange(m_TakeFocus, false))
		ImGui::SetNextWindowFocus();
	if (!ImGui::Begin(m_Name.c_str(), &m_Enabled))
	{
		ImGui::End();
		return;
	}
	if (ImGui::Button(ICON_FA_CIRCLE_PLUS " Material"))
	{
		m_NewName.clear();
		m_CopySelected = false;
		ImGui::OpenPopup("New");
	}
	ImGui::SetItemTooltip("Make a new material.");
	ImGui::SameLine();
	if (ImGui::Button(ICON_FA_ROTATE_RIGHT " Reload"))
	{
		Materials::Clear();
		Refresh();
	}
	ImGui::SetItemTooltip("Read the materials again, after changing their files outside the editor.");
	DrawNewPopup();
	ImGui::Separator();

	ImGui::BeginChild("List", ImVec2(ImGui::GetFontSize() * 13.f, 0.f));
	DrawList();
	ImGui::EndChild();
	ImGui::SameLine();
	ImGui::BeginChild("Material");
	DrawMaterial();
	ImGui::EndChild();
	ImGui::End();
}

void RSE::MaterialsWindow::DrawNewPopup()
{
	if (!ImGui::BeginPopup("New"))
		return;
	if (ImGui::IsWindowAppearing())
		ImGui::SetKeyboardFocusHere();
	ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.f);
	bool create = Widgets::InputString("##Name", m_NewName, ImGuiInputTextFlags_EnterReturnsTrue, "Name");
	ImGui::SetItemTooltip("The name of its file in the Materials folder. It can be in a folder: Walls/Brick.");
	ImGui::BeginDisabled(m_Selected.empty());
	ImGui::Checkbox("Copy the selected one", &m_CopySelected);
	ImGui::EndDisabled();
	create |= ImGui::Button("Create");
	if (create)
	{
		std::string error;
		const Material material = m_CopySelected && !m_Selected.empty() ? *Materials::Get(m_Selected) : Material{};
		const std::string name = Materials::Create(m_NewName, material, &error);
		if (name.empty())
			ImGui::InsertNotification({ ImGuiToastType_Warning, "{}", error });
		else
		{
			m_Selected = name;
			Refresh();
			ImGui::CloseCurrentPopup();
		}
	}
	ImGui::EndPopup();
}

void RSE::MaterialsWindow::DrawList()
{
	for (const std::string& name : m_Names)
	{
		const glm::vec3 color = Materials::Get(name)->baseColor;
		ImGui::PushID(name.c_str());
		ImGui::ColorButton("##Color", ImVec4(color.r, color.g, color.b, 1.f), ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop,
			ImVec2(ImGui::GetTextLineHeight(), ImGui::GetTextLineHeight()));
		ImGui::SameLine();
		if (ImGui::Selectable(GetLabel(name).c_str(), name == m_Selected))
			m_Selected = name;
		AssetWidgets::DragSource({ { AssetKind::Material, name } });
		ImGui::PopID();
	}
	if (m_Names.empty())
		ImGui::TextWrapped("There are no materials yet.");
}

void RSE::MaterialsWindow::DrawMaterial()
{
	if (m_Selected.empty())
	{
		ImGui::TextDisabled("Choose a material.");
		return;
	}
	if (const std::string error = Materials::GetLoadError(m_Selected); !error.empty())
	{
		ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 0.45f, 0.4f, 1.f));
		ImGui::TextWrapped("%s", error.c_str());
		ImGui::PopStyleColor();
		ImGui::TextWrapped("Correct the file and reload it.");
		return;
	}

	ImGui::TextUnformatted(GetLabel(m_Selected).c_str());
	ImGui::SetItemTooltip("%s", Materials::FindFile(m_Selected).c_str());
	Editor* pEditor = Editor::Get();
	Level* pLevel = pEditor->GetLevel();
	const EditorSelection& selection = pEditor->GetSelection();
	std::vector<MeshComponent*> meshes;
	for (const ECS::Entity entity : selection.entities)
	{
		if (MeshComponent* pMesh = pLevel && pLevel->IsValid(entity) ? pLevel->GetRegistry().TryGet<MeshComponent>(entity) : nullptr)
			meshes.push_back(pMesh);
	}
	if (!meshes.empty())
	{
		ImGui::SameLine();
		const bool isUsed = std::all_of(meshes.begin(), meshes.end(), [this](const MeshComponent* pMesh) { return pMesh->materials.size() == 1 && pMesh->materials[0] == m_Selected; });
		ImGui::BeginDisabled(isUsed);
		if (ImGui::Button(meshes.size() == 1 ? "Use for Selected Mesh###Use" : "Use for Selected Meshes###Use"))
		{
			for (MeshComponent* pMesh : meshes)
				pMesh->materials = { m_Selected };
		}
		ImGui::EndDisabled();
		ImGui::SetItemTooltip("Give the selected entities this material, for their whole mesh.");
	}

	Material material = *Materials::Get(m_Selected);
	bool changed = false;
	if (FieldWidgets::BeginTable("Fields"))
	{
		static Level s_NoLevel("");	// Only fields that refer to entities need one.
		changed = FieldWidgets::DrawFields(pLevel ? *pLevel : s_NoLevel, Materials::GetInfo(), &material);
		ImGui::EndTable();
	}
	if (changed)
	{
		m_Originals.try_emplace(m_Selected, *Materials::Get(m_Selected));
		if (!m_Unsaved.empty() && m_Unsaved != m_Selected)
			Materials::Save(m_Unsaved);
		Materials::Set(m_Selected, material);
		m_Unsaved = m_Selected;
	}
}
