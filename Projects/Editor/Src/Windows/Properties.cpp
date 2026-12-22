#include "PreCompiled.h"
#include "Properties.h"

#include "../Editor.h"
#include "EditorWidgets.h"
#include "GUI/IconsFontAwesome6.h"
#include "Scene/Camera.h"
#include "Scene/ComponentReflection.h"
#include "Scene/SceneManager.h"
#include "Scene/Systems.h"
#include "Scene/UnknownData.h"
#include "Render/MeshAsset.h"

#include <filesystem>

using namespace RS;

namespace
{
	// Width of the label column: the widest label any table of the panel shows, so no label is cut off and the
	// widgets of every table line up.
	float GetLabelColumnWidth()
	{
		float width = 0.f;
		for (const char* label : { "Name", "Layer", "Parent", "Id", "Visible", "Locked", "Draw order", "Roots", "Kind", "File", "Entities", "Layers" })
			width = std::max(width, ImGui::CalcTextSize(label).x);
		for (const ComponentInfo& info : ComponentReflection::GetAll())
			for (const FieldInfo& field : info.fields)
				width = std::max(width, ImGui::CalcTextSize(field.name.c_str()).x);
		return width + ImGui::GetStyle().ItemSpacing.x;
	}

	// A two column table: labels on the left, widgets filling the right.
	bool BeginPropertyTable(const char* id)
	{
		if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp))
			return false;
		ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, GetLabelColumnWidth());
		ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
		return true;
	}

	// The meshes a MeshComponent can name: the built-in ones, then the .fbx files of the application's and the engine's
	// Models folders. Read again each time the list is opened.
	std::vector<std::string> ListMeshes()
	{
		std::vector<std::string> names = MeshAsset::GetBuiltInNames();
		for (bool internal : { false, true })
		{
			std::error_code error;
			const std::filesystem::path folder = Engine::GetDataFilePath(internal) + RS_MODEL_PATH;
			for (const auto& entry : std::filesystem::directory_iterator(folder, error))
			{
				if (!entry.is_regular_file())
					continue;
				std::string extension = entry.path().extension().string();
				std::transform(extension.begin(), extension.end(), extension.begin(), [](char c) { return (char)std::tolower((unsigned char)c); });
				const std::string name = entry.path().filename().string();
				if (extension == ".fbx" && std::find(names.begin(), names.end(), name) == names.end())
					names.push_back(name);
			}
		}
		return names;
	}

	void PropertyLabel(const char* label)
	{
		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(label);
		ImGui::TableSetColumnIndex(1);
		ImGui::SetNextItemWidth(-FLT_MIN);
	}
}

void RSE::Properties::Render()
{
	if (!ImGui::Begin(m_Name.c_str(), &m_Enabled))
	{
		ImGui::End();
		return;
	}

	Editor* pEditor = Editor::Get();
	Level* pLevel = pEditor->GetLevel();
	const EditorSelection& selection = pEditor->GetSelection();
	if (pLevel && selection.kind == EditorSelection::Kind::Entity && pLevel->IsValid(selection.entity))
		DrawEntity(*pLevel, selection.entity);
	else if (pLevel && selection.kind == EditorSelection::Kind::Layer && pLevel->GetLayer(selection.layer))
		DrawLayer(*pLevel, selection.layer);
	else if (pLevel && selection.kind == EditorSelection::Kind::Level)
		DrawLevel(*pLevel);
	else
		ImGui::TextDisabled("Select an entity or a layer in the Hierarchy or the Canvas,\nor the level's name in the Hierarchy for its settings.");

	ImGui::End();
}

void RSE::Properties::DrawEntity(Level& level, ECS::Entity entity)
{
	ECS::Registry& registry = level.GetRegistry();

	ImGui::PushID((int)entity.index);
	if (BeginPropertyTable("Entity"))
	{
		PropertyLabel("Name");
		std::string name = level.GetEntityName(entity);
		if (Widgets::InputString("##Name", name))
			level.SetEntityName(entity, name);

		PropertyLabel("Layer");
		const Layer* pCurrentLayer = level.GetLayer(level.GetLayerOf(entity));
		if (ImGui::BeginCombo("##Layer", pCurrentLayer ? pCurrentLayer->name.c_str() : "?"))
		{
			for (const Layer& layer : level.GetLayers())
			{
				const bool isCurrent = pCurrentLayer && layer.id == pCurrentLayer->id;
				if (ImGui::Selectable(layer.name.c_str(), isCurrent) && !isCurrent)
				{
					const LayerId target = layer.id;
					Editor::Get()->Defer([&level, entity, target]() { level.MoveToLayer(entity, target); });
				}
			}
			ImGui::EndCombo();
		}
		if (level.GetParent(entity))
			ImGui::SetItemTooltip("Moving a child to another layer makes it a root of that layer.");

		PropertyLabel("Parent");
		const ECS::Entity parent = level.GetParent(entity);
		if (parent.IsNull())
			ImGui::TextDisabled("(none)");
		else if (ImGui::Selectable((level.GetEntityName(parent) + "##Parent").c_str()))
			Editor::Get()->GetSelection().SelectEntity(parent);

		PropertyLabel("Id");
		ImGui::TextDisabled("%llu", (unsigned long long)entity.ToId());
		ImGui::EndTable();
	}
	ImGui::Spacing();

	// The components, in the order they were described.
	bool changedTransform = false;
	for (const ComponentInfo& info : ComponentReflection::GetAll())
	{
		if (!info.showInProperties)
			continue;
		void* pComponent = registry.GetRaw(entity, info.typeId);
		if (!pComponent)
			continue;

		ImGui::PushID(info.name.c_str());
		bool keep = true;
		const bool open = ImGui::CollapsingHeader(info.name.c_str(), info.userAddable ? &keep : nullptr, ImGuiTreeNodeFlags_DefaultOpen);
		if (open && BeginPropertyTable("Fields"))
		{
			for (const FieldInfo& field : info.fields)
			{
				PropertyLabel(field.name.c_str());
				ImGui::PushID(field.name.c_str());
				if (DrawField(field, pComponent) && info.typeId == ECS::GetComponentTypeId<TransformComponent>())
					changedTransform = true;
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
		if (!keep)
		{
			const ECS::ComponentTypeId typeId = info.typeId;
			Editor::Get()->Defer([&level, entity, typeId]()
				{
					const ComponentInfo* pInfo = ComponentReflection::Find(typeId);
					if (pInfo && level.IsValid(entity))
						UnknownData::RemoveComponent(level.GetRegistry(), entity, *pInfo);
				});
		}
		ImGui::PopID();
	}

	// Then what the level file had that this editor does not know.
	for (const std::string& name : UnknownData::GetComponentNames(registry, entity))
	{
		ImGui::PushID(name.c_str());
		ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
		const bool open = ImGui::CollapsingHeader((name + "###Unknown").c_str(), ImGuiTreeNodeFlags_DefaultOpen);
		if (open)
			ImGui::TextWrapped("Not known to this editor. Kept when saving.");
		ImGui::PopStyleColor();
		if (open && ImGui::Button("Remove"))
			Editor::Get()->Defer([&level, entity, name]() { if (level.IsValid(entity)) UnknownData::RemoveUnknownComponent(level.GetRegistry(), entity, name); });
		ImGui::PopID();
	}

	if (changedTransform)
		TransformSystem::UpdateSubtree(registry, entity);

	// Add Component
	ImGui::Spacing();
	ImGui::Separator();
	ImGui::Spacing();
	const float buttonWidth = std::min(200.f, ImGui::GetContentRegionAvail().x);
	ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (ImGui::GetContentRegionAvail().x - buttonWidth) * 0.5f);
	if (ImGui::Button(ICON_FA_PLUS " Add Component", ImVec2(buttonWidth, 0)))
		ImGui::OpenPopup("AddComponent");
	if (ImGui::BeginPopup("AddComponent"))
	{
		bool any = false;
		for (const ComponentInfo& info : ComponentReflection::GetAll())
		{
			if (!info.userAddable || registry.Has(entity, info.typeId))
				continue;
			any = true;
			if (ImGui::MenuItem(info.name.c_str()))
			{
				void* pComponent = info.add(registry, entity);
				if (info.typeId == ECS::GetComponentTypeId<CameraComponent>())
					*static_cast<CameraComponent*>(pComponent) = MakeDefaultCamera(level.GetSettings().dimension);
			}
		}
		if (!any)
			ImGui::TextDisabled("The entity has every component.");
		ImGui::EndPopup();
	}
	ImGui::PopID();
}

void RSE::Properties::DrawLevel(Level& level)
{
	ImGui::PushID("Level");
	ImGui::TextDisabled(ICON_FA_MAP " Level");
	if (BeginPropertyTable("Level"))
	{
		PropertyLabel("Name");
		std::string name = level.GetName();
		if (Widgets::InputString("##Name", name) && !name.empty())
			level.SetName(name);

		PropertyLabel("Kind");
		LevelSettings& settings = level.GetSettings();
		int kind = settings.Is2D() ? 0 : 1;
		if (ImGui::Combo("##Kind", &kind, "2D game\0" "3D game\0"))
			settings.dimension = kind == 0 ? LevelDimension::TwoD : LevelDimension::ThreeD;
		ImGui::SetItemTooltip("How the level is shown: the Canvas opens a 2D level in its 2D view (the XY plane) and a 3D level in its\n"
			"3D view. The level itself is 3D either way.");

		PropertyLabel("File");
		const std::string& path = SceneManager::Get()->GetActiveLevelPath();
		ImGui::TextUnformatted(path.empty() ? "(not saved)" : std::filesystem::path(path).filename().string().c_str());
		if (!path.empty())
			ImGui::SetItemTooltip("%s", path.c_str());

		PropertyLabel("Entities");
		ImGui::Text("%d", (int)level.GetEntityCount());
		PropertyLabel("Layers");
		ImGui::Text("%d", (int)level.GetLayers().size());
		ImGui::EndTable();
	}
	ImGui::PopID();
}

void RSE::Properties::DrawLayer(Level& level, LayerId layerId)
{
	Layer* pLayer = level.GetLayer(layerId);
	const int32 index = level.GetLayerIndex(layerId);

	ImGui::PushID((int)layerId);
	ImGui::TextDisabled(ICON_FA_LAYER_GROUP " Layer");
	if (BeginPropertyTable("Layer"))
	{
		PropertyLabel("Name");
		Widgets::InputString("##Name", pLayer->name);
		PropertyLabel("Visible");
		ImGui::Checkbox("##Visible", &pLayer->visible);
		PropertyLabel("Locked");
		ImGui::Checkbox("##Locked", &pLayer->locked);
		ImGui::SetItemTooltip("Locked layers cannot be picked or moved in the canvas.");
		PropertyLabel("Draw order");
		ImGui::Text("%d of %d", index + 1, (int)level.GetLayers().size());
		ImGui::SetItemTooltip("Layers are drawn in order: the last one is on top.");
		PropertyLabel("Roots");
		ImGui::Text("%d", (int)pLayer->roots.size());
		ImGui::EndTable();
	}

	ImGui::Spacing();
	if (ImGui::Button("Move Up") && index > 0)
		Editor::Get()->Defer([&level, layerId, index]() { level.MoveLayer(layerId, index - 1); });
	ImGui::SameLine();
	if (ImGui::Button("Move Down") && index + 1 < (int32)level.GetLayers().size())
		Editor::Get()->Defer([&level, layerId, index]() { level.MoveLayer(layerId, index + 1); });
	ImGui::SameLine();
	if (ImGui::Button(ICON_FA_TRASH " Delete"))
		Editor::Get()->Defer([]() { Editor::Get()->DeleteSelection(); });
	ImGui::PopID();
}

bool RSE::Properties::DrawField(const FieldInfo& field, void* pComponent)
{
	void* pValue = field.Get(pComponent);
	const char* pFormat = field.hint == FieldHint::Angle ? "%.1f deg" : "%.2f";
	switch (field.type)
	{
	case FieldType::Bool:	return ImGui::Checkbox("##v", static_cast<bool*>(pValue));
	case FieldType::Int:	return ImGui::DragInt("##v", static_cast<int32*>(pValue), field.dragSpeed);
	case FieldType::Float:	return ImGui::DragFloat("##v", static_cast<float*>(pValue), field.dragSpeed, 0.f, 0.f, pFormat);
	case FieldType::Vec2:	return ImGui::DragFloat2("##v", static_cast<float*>(pValue), field.dragSpeed, 0.f, 0.f, pFormat);
	case FieldType::Vec3:
		if (field.hint == FieldHint::Color)
			return ImGui::ColorEdit3("##v", static_cast<float*>(pValue), ImGuiColorEditFlags_Float);
		return ImGui::DragFloat3("##v", static_cast<float*>(pValue), field.dragSpeed, 0.f, 0.f, pFormat);
	case FieldType::Vec4:
		if (field.hint == FieldHint::Color)
			return ImGui::ColorEdit4("##v", static_cast<float*>(pValue), ImGuiColorEditFlags_Float | ImGuiColorEditFlags_AlphaBar);
		return ImGui::DragFloat4("##v", static_cast<float*>(pValue), field.dragSpeed, 0.f, 0.f, pFormat);
	case FieldType::String:
	{
		std::string& value = *static_cast<std::string*>(pValue);
		const bool isMesh = field.hint == FieldHint::MeshPath;
		if (field.hint != FieldHint::AssetPath && !isMesh)
			return Widgets::InputString("##v", value);

		// Asset paths change only when the edit is done, so a half typed name is not loaded.
		static ImGuiID s_EditingId = 0;
		static std::string s_Editing;
		static std::string s_Scratch;
		const ImGuiID id = ImGui::GetID("##v");
		std::string& text = s_EditingId == id ? s_Editing : (s_Scratch = value);
		if (isMesh)
			ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.x, 20.f));
		Widgets::InputString("##v", text, 0, isMesh ? "@Cube or a file in the Models folder" : "File in the Textures folder");
		if (ImGui::IsItemActivated())
		{
			s_EditingId = id;
			s_Editing = value;
		}
		bool changed = false;
		if (ImGui::IsItemDeactivated() && s_EditingId == id)
		{
			if (ImGui::IsItemDeactivatedAfterEdit())
			{
				value = s_Editing;
				changed = true;
			}
			s_EditingId = 0;
		}
		if (!isMesh)
		{
			ImGui::SetItemTooltip("A file name in the Textures asset folder, for example test.png, or a texture the application "
				"made (@Name). Empty: no texture.");
			return changed;
		}
		ImGui::SetItemTooltip("A built-in mesh (@Cube, @Sphere, @Plane) or an FBX file in the Models asset folder, for example Suzanne.fbx.");
		ImGui::SameLine();
		if (ImGui::BeginCombo("##pick", nullptr, ImGuiComboFlags_NoPreview | ImGuiComboFlags_PopupAlignLeft))
		{
			for (const std::string& name : ListMeshes())
			{
				if (ImGui::Selectable(name.c_str(), name == value) && name != value)
				{
					value = name;
					changed = true;
				}
			}
			ImGui::EndCombo();
		}
		return changed;
	}
	}
	return false;
}
