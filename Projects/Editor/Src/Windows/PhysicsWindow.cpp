#include "PreCompiled.h"
#include "PhysicsWindow.h"

#include "../Editor.h"
#include "EditorWidgets.h"
#include "GUI/IconsFontAwesome6.h"
#include "GUI/ImGuiNotify.h"
#include "Physics/PhysicsSystem.h"
#include "Scene/Level.h"

#include <nlohmann/json.hpp>

using namespace RS;

namespace
{
	bool HasLayer(const std::vector<CollisionLayer>& layers, const std::string& name)
	{
		return std::any_of(layers.begin(), layers.end(), [&](const CollisionLayer& layer) { return layer.name == name; });
	}
}

nlohmann::json RSE::PhysicsWindow::GetHistoryState() const
{
	// A broken file is not the project's layers: undo must not write over it.
	return CollisionLayers::GetLoadError().empty() ? CollisionLayers::ToJson() : nlohmann::json();
}

void RSE::PhysicsWindow::SetHistoryState(const nlohmann::json& state)
{
	if (state == GetHistoryState() || !CollisionLayers::GetLoadError().empty())
		return;
	if (CollisionLayers::FromJson(state))
		CollisionLayers::Save();
}

std::string RSE::PhysicsWindow::DescribeHistoryChange(const nlohmann::json& before, const nlohmann::json& after) const
{
	const nlohmann::json& a = before["layers"];
	const nlohmann::json& b = after["layers"];
	for (size_t i = 0; i < std::max(a.size(), b.size()); ++i)
	{
		if (i < a.size() && i < b.size() && a[i]["name"] == b[i]["name"])
			continue;
		if (a.size() < b.size())
			return "Add collision layer '" + b[i]["name"].get<std::string>() + "'";
		if (a.size() > b.size())
			return "Remove collision layer '" + a[i]["name"].get<std::string>() + "'";
		return "Rename collision layer '" + a[i]["name"].get<std::string>() + "'";
	}
	return "Change what collides";
}

void RSE::PhysicsWindow::Render()
{
	ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 34.f, ImGui::GetFontSize() * 24.f), ImGuiCond_FirstUseEver);
	if (!ImGui::Begin(m_Name.c_str(), &m_Enabled))
	{
		ImGui::End();
		return;
	}
	if (ImGui::Button(ICON_FA_ROTATE_RIGHT " Reload"))
		CollisionLayers::Load();
	ImGui::SetItemTooltip("Read %s again, after changing it outside the editor.", CollisionLayers::GetFilePath().c_str());
	DrawStats();
	ImGui::Separator();

	if (const std::string& error = CollisionLayers::GetLoadError(); !error.empty())
	{
		ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 0.45f, 0.4f, 1.f));
		ImGui::TextWrapped("%s", error.c_str());
		ImGui::PopStyleColor();
		ImGui::TextWrapped("%s", "Correct the file and reload it.");
		ImGui::End();
		return;
	}
	for (const std::string& warning : CollisionLayers::GetLoadWarnings())
	{
		ImGui::PushStyleColor(ImGuiCol_Text, Widgets::UnsavedChangesColor());
		ImGui::TextWrapped("%s It is lost when something is changed here.", warning.c_str());
		ImGui::PopStyleColor();
	}

	std::vector<CollisionLayer> layers = CollisionLayers::GetLayers();
	DrawLayers(layers);
	if (layers != CollisionLayers::GetLayers())
	{
		CollisionLayers::SetLayers(std::move(layers));
		CollisionLayers::Save(); // On failure it is logged, so shown as a toast.
	}
	ImGui::End();
}

void RSE::PhysicsWindow::DrawStats() const
{
	Level* pLevel = Editor::Get()->GetLevel();
	if (!pLevel || !pLevel->IsPlaying())
	{
		ImGui::SameLine();
		ImGui::TextDisabled("Collision layers. A collider is in one of them.");
		return;
	}
	const PhysicsWorld::Stats stats = PhysicsSystem::GetWorld(*pLevel).GetStats();
	ImGui::TextDisabled("%u bodies, %u of %u dynamic ones awake, %u triggers, %u pairs touch", stats.bodies, stats.awakeBodies, stats.dynamicBodies,
		stats.triggers, stats.touchingPairs);
}

void RSE::PhysicsWindow::DrawLayers(std::vector<CollisionLayer>& layers)
{
	// A checkbox for each pair: a triangle, since both ways are the same.
	const size_t count = layers.size();
	size_t removed = None;
	const ImGuiTableFlags flags = ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg;
	const ImVec2 size(0.f, ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing());
	if (ImGui::BeginTable("Layers", (int)count + 2, flags, size))
	{
		ImGui::TableSetupColumn("##Name", ImGuiTableColumnFlags_NoHide | ImGuiTableColumnFlags_NoReorder, ImGui::GetFontSize() * 11.f);
		for (size_t column = count; column-- > 0;)
			ImGui::TableSetupColumn((layers[column].name + "###" + std::to_string(column)).c_str(), ImGuiTableColumnFlags_WidthFixed);
		ImGui::TableSetupColumn("##Remove", ImGuiTableColumnFlags_NoHide);
		ImGui::TableSetupScrollFreeze(1, 1);
		ImGui::TableHeadersRow();
		for (size_t row = 0; row < count; ++row)
		{
			ImGui::PushID((int)row);
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			DrawName(layers, row);
			for (size_t column = count; column-- > 0;)
			{
				ImGui::TableNextColumn();
				if (column < row)
					continue;
				bool collides = (layers[row].mask & (1u << column)) != 0;
				ImGui::PushID((int)column);
				if (ImGui::Checkbox("##Collides", &collides))
					CollisionLayers::SetCollides(layers, row, column, collides);
				ImGui::SetItemTooltip("%s and %s %s", layers[row].name.c_str(), layers[column].name.c_str(), collides ? "collide" : "pass through each other");
				ImGui::PopID();
			}
			ImGui::TableSetColumnIndex((int)count + 1);
			if (row > 0)
			{
				if (ImGui::Button(ICON_FA_XMARK))
					removed = row;
				ImGui::SetItemTooltip("Remove. Its colliders then act as if they were in \"%s\".", CollisionLayers::DefaultName);
			}
			ImGui::PopID();
		}
		ImGui::EndTable();
	}
	if (removed != None)
	{
		CollisionLayers::RemoveLayer(layers, removed);
		m_RenamedLayer = None;
	}

	ImGui::BeginDisabled(count >= CollisionLayers::MaxCount);
	if (ImGui::Button(ICON_FA_CIRCLE_PLUS " Layer"))
	{
		std::string name = "Layer";
		for (int number = 2; HasLayer(layers, name); ++number)
			name = "Layer " + std::to_string(number);
		layers.push_back({ name });
	}
	ImGui::EndDisabled();
}

void RSE::PhysicsWindow::DrawName(std::vector<CollisionLayer>& layers, size_t index)
{
	ImGui::SetNextItemWidth(ImGui::GetFontSize() * 11.f);
	if (index == 0)
	{
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(layers[0].name.c_str());
		ImGui::SetItemTooltip("Of every new collider, and of those with a layer that does not exist.");
		return;
	}
	// Used once it is written: each letter on the way would be another layer.
	std::string name = m_RenamedLayer == index ? m_NewName : layers[index].name;
	if (Widgets::InputString("##Name", name))
	{
		m_RenamedLayer = index;
		m_NewName = name;
	}
	ImGui::SetItemTooltip("Colliders have the name of their layer: after renaming it, choose it again for them.");
	if (m_RenamedLayer != index || !ImGui::IsItemDeactivated())
		return;
	m_RenamedLayer = None;
	if (m_NewName == layers[index].name || !ImGui::IsItemDeactivatedAfterEdit())
		return;
	if (m_NewName.empty() || HasLayer(layers, m_NewName))
		ImGui::InsertNotification({ ImGuiToastType_Warning, "{}", m_NewName.empty() ? "A layer needs a name." : "There is already a layer with that name." });
	else
		layers[index].name = m_NewName;
}
