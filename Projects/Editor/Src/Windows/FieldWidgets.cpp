#include "PreCompiled.h"
#include "FieldWidgets.h"

#include "../Editor.h"
#include "AssetWidgets.h"
#include "Audio/AudioSystem.h"
#include "EditorWidgets.h"
#include "GUI/IconsFontAwesome6.h"
#include "Physics/CollisionLayers.h"
#include "Render/Material.h"
#include "Render/MeshAsset.h"
#include "Scene/ComponentReflection.h"
#include "Scene/LevelSerializer.h"
#include "Scene/Lighting.h"
#include "Scene/Prefab.h"
#include "Utils/Misc/StringUtils.h"


using namespace RS;

namespace
{
	const char* s_ListElementPayload = "RSE_LIST_ELEMENT";	// ListElement

	struct ListElement
	{
		ImGuiID list;	// Elements move within their own list only.
		size_t index;
	};

	// What an empty field shows, and what it takes.
	struct AssetHelp
	{
		const char* hint;
		const char* tooltip;
	};

	AssetHelp GetAssetHelp(AssetKind kind)
	{
		switch (kind)
		{
		case AssetKind::Font:
			return { "The default font", "A file in the Fonts asset folder, for example arial.ttf. Empty: the default font. Letters that the font does not have come from the default font." };
		case AssetKind::Material:
			return { "Texture and color only", "A file in the Materials asset folder, for example Stone.material.json. Empty: the texture and the color of the component alone." };
		case AssetKind::Prefab:
			return { "File in the Prefabs folder", "A file in the Prefabs asset folder, for example Square.prefab.json." };
		case AssetKind::Mesh:
			return { "@Cube or a file in the Models folder", "A built-in mesh (@Cube, @Sphere, @Plane) or an FBX file in the Models asset folder, for example Suzanne.fbx." };
		case AssetKind::Level:
			return { "File in the Levels folder", "A file in the Levels asset folder, for example Main.level.json." };
		case AssetKind::Sound:
			return { "File in the Audio folder", "A file in the Audio asset folder, for example Music/Theme.mp3." };
		default:
			return { "File in the Textures folder", "A file in the Textures asset folder, for example test.png, or a texture the application made (@Name). Empty: no texture." };
		}
	}

	// A list with pictures of what a field of this kind can name: what is built in, then the project's files, then the engine's.
	bool PickAsset(AssetKind kind, std::string& value)
	{
		const float width = ImGui::GetFontSize() * 22.f;
		ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.f), ImVec2(width, ImGui::GetFontSize() * 28.f));
		if (!ImGui::BeginCombo("##pick", nullptr, ImGuiComboFlags_NoPreview | ImGuiComboFlags_PopupAlignLeft))
		{
			ImGui::SetItemTooltip("Choose one");
			return false;
		}
		static std::string s_Filter;	// Of the one list that is open.
		static std::vector<std::string> s_Names;
		bool changed = ImGui::IsWindowAppearing();
		if (changed)
		{
			s_Filter.clear();
			ImGui::SetKeyboardFocusHere();
		}
		ImGui::SetNextItemWidth(-FLT_MIN);
		changed |= RSE::Widgets::InputString("##Filter", s_Filter, 0, ICON_FA_MAGNIFYING_GLASS " Filter by name");
		if (changed)
		{
			s_Names.clear();
			const std::string filter = Utils::ToLower(s_Filter);
			const auto add = [&](const std::string& name)
				{
					if (Utils::ToLower(name).find(filter) != std::string::npos)
						s_Names.push_back(name);
				};
			if (kind == AssetKind::Mesh)
			{
				for (const std::string& name : MeshAsset::GetBuiltInNames())
					add(name);
			}
			for (const AssetFile& file : RSE::Editor::Get()->GetAssetLibrary().GetList().files)
			{
				if (file.id.kind == kind)
					add(file.id.name);
			}
		}

		bool picked = false;
		const float height = ImGui::GetFontSize() * 2.2f;
		if (ImGui::BeginChild("Names", ImVec2(0.f, std::min((float)std::max(s_Names.size(), (size_t)1) * (height + ImGui::GetStyle().ItemSpacing.y), ImGui::GetFontSize() * 22.f))))
		{
			ImGuiListClipper clipper;
			clipper.Begin((int)s_Names.size(), height + ImGui::GetStyle().ItemSpacing.y);
			while (clipper.Step())
			{
				for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
				{
					const std::string& name = s_Names[i];
					const ImVec2 position = ImGui::GetCursorScreenPos();
					if (ImGui::Selectable(("##" + name).c_str(), name == value, 0, ImVec2(0.f, height)))
					{
						picked = name != value;
						value = name;
						ImGui::CloseCurrentPopup();
					}
					RSE::AssetWidgets::DrawThumbnail(ImGui::GetWindowDrawList(), { kind, name }, position, ImVec2(position.x + height, position.y + height));
					ImGui::GetWindowDrawList()->AddText(ImVec2(position.x + height + ImGui::GetStyle().ItemSpacing.x, position.y + (height - ImGui::GetFontSize()) * 0.5f),
						ImGui::GetColorU32(ImGuiCol_Text), name.c_str());
				}
			}
			if (s_Names.empty())
				ImGui::TextDisabled(s_Filter.empty() ? "No files." : "Nothing found.");
		}
		ImGui::EndChild();
		if (!value.empty() && value[0] != '@')
		{
			ImGui::Separator();
			if (ImGui::MenuItem("Show in the Assets Window"))
				RSE::Editor::Get()->ShowAsset({ kind, value });
		}
		ImGui::EndCombo();
		return picked;
	}

	float GetLabelColumnWidth()
	{
		float width = 0.f;
		for (const char* label : { "Name", "Layer", "Parent", "Id", "Visible", "Locked", "Draw order", "Roots", "Kind", "File", "Entities", "Layers" })
			width = std::max(width, ImGui::CalcTextSize(label).x);
		for (const ComponentInfo& info : ComponentReflection::GetAll())
			for (const FieldInfo& field : info.fields)
				width = std::max(width, ImGui::CalcTextSize(field.name.c_str()).x);
		for (const ComponentInfo* pInfo : { &Materials::GetInfo(), &GetLightingSettingsInfo() })
			for (const FieldInfo& field : pInfo->fields)
				width = std::max(width, ImGui::CalcTextSize(field.name.c_str()).x);
		return width + ImGui::GetStyle().ItemSpacing.x;
	}

	// The width that leaves room for a square button after the item.
	float WidthBeforeButton()
	{
		return std::max(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.x, 20.f);
	}

	bool DrawFloats(const FieldInfo& field, void* pValue, int count)
	{
		const char* pFormat = field.hint == FieldHint::Angle ? "%.1f deg" : field.dragSpeed < 0.01f ? "%.3f" : "%.2f";
		if (!field.HasRange())
			return ImGui::DragScalarN("##v", ImGuiDataType_Float, pValue, count, field.dragSpeed, nullptr, nullptr, pFormat);
		const float min = (float)std::max(field.min, -(double)FLT_MAX);
		const float max = (float)std::min(field.max, (double)FLT_MAX);
		return ImGui::DragScalarN("##v", ImGuiDataType_Float, pValue, count, field.dragSpeed, &min, &max, pFormat, ImGuiSliderFlags_AlwaysClamp);
	}

	bool DrawInt(const FieldInfo& field, void* pValue)
	{
		if (!field.HasRange())
			return ImGui::DragInt("##v", static_cast<int32*>(pValue), field.dragSpeed);
		const int32 min = (int32)std::max(field.min, (double)INT32_MIN);
		const int32 max = (int32)std::min(field.max, (double)INT32_MAX);
		return ImGui::DragInt("##v", static_cast<int32*>(pValue), field.dragSpeed, min, max, "%d", ImGuiSliderFlags_AlwaysClamp);
	}

	bool DrawEnum(const FieldInfo& field, void* pValue)
	{
		const int64 value = field.getEnum(pValue);
		const EnumValue* pCurrent = field.FindEnumValue(value);
		bool changed = false;
		if (ImGui::BeginCombo("##v", pCurrent ? pCurrent->name.c_str() : std::to_string(value).c_str()))
		{
			for (const EnumValue& enumValue : field.enumValues)
			{
				const bool isCurrent = &enumValue == pCurrent;
				if (ImGui::Selectable(enumValue.name.c_str(), isCurrent) && !isCurrent)
					changed = field.setEnum(pValue, enumValue.value);
				if (isCurrent)
					ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}
		return changed;
	}

	// A list of the project's collision layers.
	bool DrawCollisionLayer(std::string& value)
	{
		const bool isKnown = CollisionLayers::FindIndex(value) >= 0;
		bool changed = false;
		if (!isKnown)
			ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 0.45f, 0.4f, 1.f));
		const bool isOpen = ImGui::BeginCombo("##v", value.c_str());
		if (!isKnown)
			ImGui::PopStyleColor();
		if (isOpen)
		{
			for (const CollisionLayer& layer : CollisionLayers::GetLayers())
			{
				if (ImGui::Selectable(layer.name.c_str(), layer.name == value) && layer.name != value)
				{
					value = layer.name;
					changed = true;
				}
			}
			ImGui::EndCombo();
		}
		if (!isKnown)
			ImGui::SetItemTooltip("The project has no such layer, so \"%s\" is used. The layers are in the Physics window.", CollisionLayers::DefaultName);
		return changed;
	}

	// A list of the level's entities, a target for one dragged from the Hierarchy, and a button that selects it.
	bool DrawEntityRef(Level& level, EntityRef& ref)
	{
		const ECS::Entity target = level.Resolve(ref);
		const std::string& targetName = level.GetEntityName(target);
		const char* pPreview = ref.IsNull() ? "(none)" : target.IsNull() ? "(missing)" : targetName.empty() ? "(unnamed)" : targetName.c_str();
		EntityRef picked = ref;

		ImGui::SetNextItemWidth(WidthBeforeButton());
		if (ImGui::BeginCombo("##v", pPreview, ImGuiComboFlags_HeightLarge))
		{
			static std::string s_Filter;	// Of the one list that is open.
			if (ImGui::IsWindowAppearing())
			{
				s_Filter.clear();
				ImGui::SetKeyboardFocusHere();
			}
			ImGui::SetNextItemWidth(-FLT_MIN);
			RSE::Widgets::InputString("##Filter", s_Filter, 0, ICON_FA_MAGNIFYING_GLASS " Filter by name");
			if (ImGui::Selectable("(none)", ref.IsNull()))
				picked = EntityRef{};
			const std::string filter = Utils::ToLower(s_Filter);
			level.ForEachInDrawOrder([&](ECS::Entity entity, const Layer&, uint32 depth)
				{
					const std::string& name = level.GetEntityName(entity);
					if (!filter.empty() && Utils::ToLower(name).find(filter) == std::string::npos)
						return;
					ImGui::PushID((int)entity.index);
					const std::string label = std::string(filter.empty() ? (depth + 1) * 2 : 2, ' ') + (name.empty() ? "(unnamed)" : name);
					if (ImGui::Selectable(label.c_str(), entity == target))
						picked = level.GetRef(entity);
					ImGui::PopID();
				});
			ImGui::EndCombo();
		}
		else
		{
			if (ImGui::BeginDragDropTarget())
			{
				if (const ImGuiPayload* pPayload = ImGui::AcceptDragDropPayload(RSE::Widgets::EntityPayload))
				{
					const ECS::Entity dropped = ECS::Entity::FromId(*static_cast<const uint64*>(pPayload->Data));
					if (level.IsValid(dropped))
						picked = level.GetRef(dropped);
				}
				ImGui::EndDragDropTarget();
			}
			if (!ref.IsNull() && target.IsNull())
				ImGui::SetItemTooltip("The entity %llu is not in the level. It may have been deleted.", (unsigned long long)ref.id);
			else
				ImGui::SetItemTooltip("Pick an entity, or drag one here from the Hierarchy.");
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(target.IsNull());
		if (ImGui::Button(ICON_FA_ARROW_RIGHT, ImVec2(ImGui::GetFrameHeight(), 0)))
			RSE::Editor::Get()->GetSelection().SelectEntity(target);
		ImGui::EndDisabled();
		ImGui::SetItemTooltip("Select it");

		if (picked == ref)
			return false;
		ref = picked;
		return true;
	}

	bool DrawAsset(const FieldInfo& field, std::string& value)
	{
		const AssetHelp help = GetAssetHelp(field.assetKind);

		// The value changes only when the edit is done, so a half typed name is not loaded.
		static ImGuiID s_EditingId = 0;
		static std::string s_Editing;
		static std::string s_Scratch;
		const ImGuiID id = ImGui::GetID("##v");
		std::string& text = s_EditingId == id ? s_Editing : (s_Scratch = value);
		const bool canEdit = field.assetKind == AssetKind::Material;	// A second button.
		const bool canPlay = field.assetKind == AssetKind::Sound;
		const float buttonSpace = canEdit || canPlay ? ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x : 0.f;
		ImGui::SetNextItemWidth(std::max(WidthBeforeButton() - buttonSpace, 20.f));
		RSE::Widgets::InputString("##v", text, 0, help.hint);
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
		if (const std::optional<std::string> dropped = RSE::AssetWidgets::DropTarget(field.assetKind); dropped && *dropped != value)
		{
			value = *dropped;
			changed = true;
		}
		ImGui::SetItemTooltip("%s\nDrag one here from the Assets window.", help.tooltip);

		ImGui::SameLine();
		changed |= PickAsset(field.assetKind, value);
		if (canEdit)
		{
			ImGui::SameLine();
			if (ImGui::Button(ICON_FA_PEN, ImVec2(ImGui::GetFrameHeight(), 0)))
				RSE::Editor::Get()->ShowMaterial(value);
			ImGui::SetItemTooltip(value.empty() ? "Open the Materials window" : "Edit the material");
		}
		if (canPlay)
		{
			AudioSystem* pAudio = AudioSystem::Get();
			const bool isPlaying = !value.empty() && pAudio->GetPreview() == value;
			ImGui::SameLine();
			ImGui::BeginDisabled(value.empty());
			if (ImGui::Button(isPlaying ? ICON_FA_STOP "###Play" : ICON_FA_PLAY "###Play", ImVec2(ImGui::GetFrameHeight(), 0)))
				isPlaying ? pAudio->StopPreview() : pAudio->PlayPreview(value);
			ImGui::EndDisabled();
			ImGui::SetItemTooltip(isPlaying ? "Stop" : "Listen to the file, turned down and without the settings below");
		}
		return changed;
	}

	// The widget of a field that is not a list.
	bool DrawValue(Level& level, const FieldInfo& field, void* pValue)
	{
		switch (field.type)
		{
		case FieldType::Bool:	return ImGui::Checkbox("##v", static_cast<bool*>(pValue));
		case FieldType::Int:	return DrawInt(field, pValue);
		case FieldType::Float:	return DrawFloats(field, pValue, 1);
		case FieldType::Vec2:	return DrawFloats(field, pValue, 2);
		case FieldType::Vec3:
			if (field.hint == FieldHint::Color)
				return ImGui::ColorEdit3("##v", static_cast<float*>(pValue), ImGuiColorEditFlags_Float);
			return DrawFloats(field, pValue, 3);
		case FieldType::Vec4:
			if (field.hint == FieldHint::Color)
				return ImGui::ColorEdit4("##v", static_cast<float*>(pValue), ImGuiColorEditFlags_Float | ImGuiColorEditFlags_AlphaBar);
			return DrawFloats(field, pValue, 4);
		case FieldType::String:
			if (field.hint == FieldHint::CollisionLayer)
				return DrawCollisionLayer(*static_cast<std::string*>(pValue));
			if (field.hint == FieldHint::Multiline)
				return RSE::Widgets::InputStringMultiline("##v", *static_cast<std::string*>(pValue));
			return RSE::Widgets::InputString("##v", *static_cast<std::string*>(pValue));
		case FieldType::Enum:	return DrawEnum(field, pValue);
		case FieldType::EntityRef: return DrawEntityRef(level, *static_cast<EntityRef*>(pValue));
		case FieldType::Asset:	return DrawAsset(field, *static_cast<std::string*>(pValue));
		case FieldType::List:	break;
		}
		return false;
	}

	// The count and an add button in the field's own row, then a row per element: drag its number to move it.
	bool DrawList(Level& level, const FieldInfo& field, void* pValue)
	{
		const ListInfo& list = *field.pList;
		const size_t count = list.size(pValue);
		const ImGuiID listId = ImGui::GetID("List");
		const float buttonSize = ImGui::GetFrameHeight();
		bool changed = false;

		const float buttonX = ImGui::GetCursorPosX() + WidthBeforeButton() + ImGui::GetStyle().ItemSpacing.x;
		ImGui::AlignTextToFramePadding();
		if (count == 0)
			ImGui::TextDisabled("Empty");
		else
			ImGui::Text(count == 1 ? "%d element" : "%d elements", (int)count);
		std::optional<std::string> dropped = list.element.type == FieldType::Asset ? RSE::AssetWidgets::DropTarget(list.element.assetKind) : std::nullopt;
		ImGui::SameLine();
		ImGui::SetCursorPosX(buttonX);
		const bool add = ImGui::Button(ICON_FA_PLUS, ImVec2(buttonSize, 0));
		if (list.element.type == FieldType::Asset && !dropped)
			dropped = RSE::AssetWidgets::DropTarget(list.element.assetKind);
		ImGui::SetItemTooltip(list.element.type == FieldType::Asset ? "Add an element, or drag one here from the Assets window" : "Add an element");

		// Changes to the list wait until every element is drawn.
		size_t removed = count, movedFrom = count, movedTo = count;
		for (size_t i = 0; i < count; ++i)
		{
			ImGui::PushID((int)i);
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::AlignTextToFramePadding();
			ImGui::Selectable(("   " + std::to_string(i)).c_str());
			if (ImGui::BeginDragDropSource())
			{
				const ListElement payload{ listId, i };
				ImGui::SetDragDropPayload(s_ListElementPayload, &payload, sizeof(payload));
				ImGui::Text("%s %d", field.name.c_str(), (int)i);
				ImGui::EndDragDropSource();
			}
			if (ImGui::BeginDragDropTarget())
			{
				const ImGuiPayload* pPayload = ImGui::GetDragDropPayload();
				if (pPayload && pPayload->IsDataType(s_ListElementPayload) && static_cast<const ListElement*>(pPayload->Data)->list == listId &&
					ImGui::AcceptDragDropPayload(s_ListElementPayload))
				{
					movedFrom = static_cast<const ListElement*>(pPayload->Data)->index;
					movedTo = i;
				}
				ImGui::EndDragDropTarget();
			}
			ImGui::SetItemTooltip("Drag to move");

			ImGui::TableSetColumnIndex(1);
			const float valueWidth = WidthBeforeButton();
			// A child, so that widgets of two parts end before the remove button as well.
			ImGui::BeginChild("Value", ImVec2(valueWidth, buttonSize), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground);
			ImGui::SetNextItemWidth(-FLT_MIN);
			changed |= DrawValue(level, list.element, list.at(pValue, i));
			ImGui::EndChild();
			ImGui::SameLine();
			if (ImGui::Button(ICON_FA_XMARK, ImVec2(buttonSize, 0)))
				removed = i;
			ImGui::SetItemTooltip("Remove");
			ImGui::PopID();
		}

		if (add)
			list.resize(pValue, count + 1);
		else if (dropped)
		{
			list.resize(pValue, count + 1);
			*static_cast<std::string*>(list.at(pValue, count)) = *dropped;
		}
		else if (removed < count)
			list.Remove(pValue, removed);
		else if (movedFrom < count && movedFrom != movedTo)
			list.Move(pValue, movedFrom, movedTo);
		else
			return changed;
		return true;
	}
}

namespace RSE::FieldWidgets
{
	bool BeginTable(const char* id)
	{
		if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp))
			return false;
		ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, GetLabelColumnWidth());
		ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
		return true;
	}

	void Label(const char* label, const char* tooltip)
	{
		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(label);
		if (tooltip && tooltip[0] != '\0')
			ImGui::SetItemTooltip("%s", tooltip);
		ImGui::TableSetColumnIndex(1);
		ImGui::SetNextItemWidth(-FLT_MIN);
	}

	ImVec4 OverrideColor() { return ImVec4(1.f, 0.8f, 0.35f, 1.f); }
	ImVec4 PrefabColor() { return ImVec4(0.5f, 0.78f, 1.f, 1.f); }

	void DrawOverrideMenu(const OverrideMenu& menu, const std::string& component, const std::string& field)
	{
		if (!ImGui::BeginPopupContextItem(("Override" + component + "." + field).c_str()))
			return;
		if (ImGui::MenuItem("Apply to Prefab"))
			menu.onChange(component, field, true);
		if (ImGui::MenuItem("Revert to Prefab"))
			menu.onChange(component, field, false);
		ImGui::EndPopup();
	}

	bool DrawFields(Level& level, const ComponentInfo& info, void* pComponent, const OverrideMenu& overrides)
	{
		bool changed = false;
		std::string group;
		bool isOpen = true;
		for (const FieldInfo& field : info.fields)
		{
			if (field.group != group)
			{
				group = field.group;
				isOpen = true;
				if (!group.empty())
				{
					ImGui::TableNextRow();
					ImGui::TableSetColumnIndex(0);
					isOpen = ImGui::TreeNodeEx(group.c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanFullWidth | ImGuiTreeNodeFlags_NoTreePushOnOpen);
				}
			}
			if (!isOpen)
				continue;

			const bool isOverridden = overrides.pOverrides && overrides.pOverrides->HasField(info.name, field.name);
			if (isOverridden)
			{
				ImGui::PushStyleColor(ImGuiCol_Text, OverrideColor());
				Label(field.name.c_str(), (field.tooltip + (field.tooltip.empty() ? "" : "\n") + "Differs from the prefab. Right-click to apply or revert.").c_str());
				ImGui::PopStyleColor();
				ImGui::TableSetColumnIndex(0);

				ImGui::InvisibleButton(("Override" + field.name).c_str(), ImVec2(ImGui::CalcTextSize(field.name.c_str()).x, ImGui::GetFrameHeight()));
				DrawOverrideMenu(overrides, info.name, field.name);
				ImGui::TableSetColumnIndex(1);
				ImGui::SetNextItemWidth(-FLT_MIN);
			}
			else
				Label(field.name.c_str(), field.tooltip.c_str());
			ImGui::PushID(field.name.c_str());
			void* pValue = field.Get(pComponent);
			changed |= field.type == FieldType::List ? DrawList(level, field, pValue) : DrawValue(level, field, pValue);
			ImGui::PopID();
		}
		return changed;
	}
}
