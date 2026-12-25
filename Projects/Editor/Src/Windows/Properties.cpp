#include "PreCompiled.h"
#include "Properties.h"

#include "../Editor.h"
#include "EditorWidgets.h"
#include "FieldWidgets.h"
#include "UIEditing.h"
#include "GUI/IconsFontAwesome6.h"
#include "Physics/ColliderGeometry.h"
#include "Scene/AnimationSystem.h"
#include "Scene/Camera.h"
#include "Scene/ComponentReflection.h"
#include "Scene/EntityGroup.h"
#include "Scene/Lighting.h"
#include "Scene/SceneManager.h"
#include "Scene/Systems.h"
#include "Scene/UnknownData.h"

#include <filesystem>

using namespace RS;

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
	std::vector<ECS::Entity> entities(selection.entities.rbegin(), selection.entities.rend()); // The main one first.
	std::erase_if(entities, [pLevel](ECS::Entity entity) { return !pLevel || !pLevel->IsValid(entity); });
	if (!entities.empty())
		DrawEntities(*pLevel, entities);
	else if (pLevel && selection.kind == EditorSelection::Kind::Layer && pLevel->GetLayer(selection.layer))
		DrawLayer(*pLevel, selection.layer);
	else if (pLevel && selection.kind == EditorSelection::Kind::Level)
		DrawLevel(*pLevel);
	else
		ImGui::TextDisabled("Select an entity or a layer in the Hierarchy or the Canvas,\nor the level's name in the Hierarchy for its settings.");

	ImGui::End();
}

void RSE::Properties::DrawPrefab(Level& level, ECS::Entity entity, const PrefabOverrides& overrides)
{
	Editor* pEditor = Editor::Get();
	const ECS::Entity root = overrides.root;
	const PrefabInstanceComponent& instance = level.GetRegistry().Get<PrefabInstanceComponent>(root);
	const std::shared_ptr<const Prefab> pPrefab = Prefabs::Get(instance.prefab);
	const bool isPlaying = SceneManager::Get()->IsPlaying();

	ImGui::PushID("Prefab");
	if (pPrefab->isMissing)
	{
		ImGui::TextColored(ImVec4(1.f, 0.45f, 0.4f, 1.f), ICON_FA_CUBES " %s is missing", instance.prefab.c_str());
		ImGui::TextWrapped("%s", "The instance is saved as it was, and is complete again when the file is back.");
	}
	else
	{
		ImGui::TextColored(FieldWidgets::PrefabColor(), ICON_FA_CUBES " %s", LevelSerializer::GetLevelNameFromPath(instance.prefab).c_str());
		ImGui::SetItemTooltip("%s", pPrefab->path.c_str());
		if (overrides.isAdded)
		{
			ImGui::SameLine();
			ImGui::TextDisabled("(added to it)");
		}
	}

	if (entity != root)
	{
		if (ImGui::Button("Select Instance"))
			pEditor->GetSelection().SelectEntity(root);
		ImGui::SetItemTooltip("The root of the instance, where all of its changes can be applied or reverted.");
	}
	else
	{
		ImGui::BeginDisabled(isPlaying);
		if (!pPrefab->isMissing)
		{
			if (ImGui::Button("Open"))
				pEditor->OpenPrefab(pPrefab->path);
			ImGui::SetItemTooltip("Edit the prefab on its own.");
			ImGui::SameLine();
			if (ImGui::Button("Apply All"))
				pEditor->ChangeOverrides(root, {}, true);
			ImGui::SetItemTooltip("Write every change on this instance to the prefab, for all instances in all levels.\nThe prefab's file changes right away, and undo does not change it back.");
			ImGui::SameLine();
		}
		if (ImGui::Button("Revert All"))
			pEditor->ChangeOverrides(root, {}, false);
		ImGui::SetItemTooltip("Make this instance like the prefab. Where it is stays.");
		ImGui::SameLine();
		if (ImGui::Button("Unpack"))
			pEditor->Defer([&level, root]() { level.GetRegistry().Remove<PrefabInstanceComponent>(root); });
		ImGui::SetItemTooltip("Make this instance ordinary entities, which no longer follow the prefab.");
		ImGui::EndDisabled();
	}
	const nlohmann::json& patch = overrides.patch;
	if (const auto removed = patch.find("removedComponents"); removed != patch.end())
	{
		for (const nlohmann::json& name : *removed)
		{
			const std::string component = name.get<std::string>();
			ImGui::PushID(component.c_str());
			ImGui::TextColored(FieldWidgets::OverrideColor(), "%s was removed", component.c_str());
			ImGui::SameLine();
			ImGui::BeginDisabled(isPlaying);
			if (ImGui::SmallButton("Apply"))
				pEditor->ChangeOverrides(root, { level.GetId(entity), component, "" }, true);
			ImGui::SameLine();
			if (ImGui::SmallButton("Revert"))
				pEditor->ChangeOverrides(root, { level.GetId(entity), component, "" }, false);
			ImGui::EndDisabled();
			ImGui::PopID();
		}
	}
	ImGui::Separator();
	ImGui::PopID();
}

void RSE::Properties::DrawAnchorsButton(Level& level, const std::vector<ECS::Entity>& entities)
{
	const UIElementComponent& element = level.GetRegistry().Get<UIElementComponent>(entities.front());
	const auto getChoice = [](float min, float max) { return min == 0.f && max == 1.f ? 3 : min != max ? -1 : min == 0.f ? 0 : min == 0.5f ? 1 : min == 1.f ? 2 : -1; };
	const glm::ivec2 current(getChoice(element.anchorMin.x, element.anchorMax.x), getChoice(element.anchorMin.y, element.anchorMax.y));
	static const char* s_Columns[4] = { "Left", "Center", "Right", "Stretch" };
	static const char* s_Rows[4] = { "Top", "Middle", "Bottom", "Stretch" };

	const std::string label = current.x < 0 || current.y < 0 ? "Custom" : current == glm::ivec2(3) ? "Stretch" : std::string(s_Rows[current.y]) + ", " + s_Columns[current.x];
	FieldWidgets::Label("Anchors");
	if (ImGui::Button((label + "###Anchors").c_str(), ImVec2(-FLT_MIN, 0)))
		ImGui::OpenPopup("AnchorChoices");
	ImGui::SetItemTooltip("What the element is held by in its parent. It stays where it is now.");
	if (!ImGui::BeginPopup("AnchorChoices"))
		return;
	const float side = ImGui::GetFrameHeight() * 1.6f;
	ImDrawList* pDrawList = ImGui::GetWindowDrawList();
	for (int y = 0; y < 4; ++y)
	{
		for (int x = 0; x < 4; ++x)
		{
			ImGui::PushID(y * 4 + x);
			if (x > 0)
				ImGui::SameLine();
			const ImVec2 min = ImGui::GetCursorScreenPos();
			if (ImGui::Selectable("##Choice", current == glm::ivec2(x, y), ImGuiSelectableFlags_None, ImVec2(side, side)))
			{
				const UILayout layout = UIEditing::MakeLayout(level);
				const glm::ivec2 choice(x, y);
				for (const ECS::Entity entity : entities)
				{
					UIElementComponent& changed = level.GetRegistry().Get<UIElementComponent>(entity);
					for (int axis = 0; axis < 2; ++axis)
					{
						changed.anchorMin[axis] = choice[axis] == 3 ? 0.f : (float)choice[axis] * 0.5f;
						changed.anchorMax[axis] = choice[axis] == 3 ? 1.f : (float)choice[axis] * 0.5f;
						changed.pivot[axis] = choice[axis] == 3 ? 0.5f : (float)choice[axis] * 0.5f;
					}
					if (const UILayout::Item* pItem = layout.Find(entity))
						UI::SetRect(changed, pItem->parentRect, pItem->rect);
				}
			}
			ImGui::SetItemTooltip("%s, %s", s_Rows[y], s_Columns[x]);
			// A small picture: the parent, and the element in it.
			const float margin = side * 0.12f;
			const float inner = side - margin * 2.f;
			const auto getSpan = [&](int choice) { return choice == 3 ? glm::vec2(0.08f, 0.92f) : glm::vec2(0.08f, 0.46f) + (float)choice * 0.23f; };
			const glm::vec2 spanX = getSpan(x) * inner + margin;
			const glm::vec2 spanY = getSpan(y) * inner + margin;
			pDrawList->AddRect(ImVec2(min.x + margin, min.y + margin), ImVec2(min.x + side - margin, min.y + side - margin), ImGui::GetColorU32(ImGuiCol_TextDisabled));
			pDrawList->AddRectFilled(ImVec2(min.x + spanX.x, min.y + spanY.x), ImVec2(min.x + spanX.y, min.y + spanY.y), IM_COL32(110, 200, 255, 220));
			ImGui::PopID();
		}
	}
	ImGui::EndPopup();
}

void RSE::Properties::DrawAnimationPreview(Level& level, const std::vector<ECS::Entity>& entities)
{
	const ECS::Entity entity = entities.front();
	const ECS::Registry& registry = level.GetRegistry();
	const std::vector<FieldWidgets::NameChoice> animations = FieldWidgets::GetAnimationChoices(registry, entity);
	const bool isPreviewing = AnimationSystem::IsPreviewing(registry, entity);
	ImGui::PushID("Preview");
	FieldWidgets::Label("Preview", "Plays the animations here in the editor. It is not saved, and does not change the level.");
	ImGui::BeginDisabled(animations.empty());
	if (ImGui::Button(isPreviewing ? ICON_FA_STOP " Stop###Play" : ICON_FA_PLAY " Play###Play", ImVec2(ImGui::GetFontSize() * 5.f, 0)))
	{
		for (const ECS::Entity other : entities)
			AnimationSystem::SetPreview(level, other, !isPreviewing);
	}
	ImGui::EndDisabled();
	if (animations.empty())
		ImGui::SetItemTooltip("The mesh has no animations, and there are none in the Animation Files.");
	const AnimatorStateComponent* pState = registry.TryGet<AnimatorStateComponent>(entity);
	if (isPreviewing && pState && pState->layers[0].current.pClip)
	{
		ImGui::SameLine();
		ImGui::TextDisabled("%.2f of %.2f s", pState->layers[0].current.time, pState->layers[0].current.pClip->length);
	}

	// What each layer plays, to see them together.
	const AnimatorComponent& animator = registry.Get<AnimatorComponent>(entity);
	const uint32 layerCount = isPreviewing ? std::min((uint32)animator.layers.size() + 1, AnimationSystem::MaxLayers) : 0;
	const ECS::SystemContext context{ level.GetRegistry(), 0.f, false, &level };
	for (uint32 layer = 0; layer < layerCount; ++layer)
	{
		ImGui::PushID((int)layer);
		const std::string label = layer == 0 ? "   Whole body" : "   " + (animator.layers[layer - 1].empty() ? std::string("(no joint)") : animator.layers[layer - 1]);
		FieldWidgets::Label(label.c_str(), "What this layer plays in the preview.");
		std::string animation = AnimationSystem::GetAnimation(context, entity, layer);
		if (FieldWidgets::PickName(animation, animations, "(none)"))
		{
			const float fade = 0.2f;
			for (const ECS::Entity other : entities)
			{
				if (!AnimationSystem::IsPreviewing(registry, other) || layer > registry.Get<AnimatorComponent>(other).layers.size())
					continue;
				if (animation.empty())
					AnimationSystem::Stop(context, other, { .layer = layer, .fade = fade });
				else
					AnimationSystem::Play(context, other, animation, { .layer = layer, .fade = fade });
			}
		}
		ImGui::PopID();
	}
	ImGui::PopID();
}

void RSE::Properties::DrawEntities(Level& level, const std::vector<ECS::Entity>& entities)
{
	const ECS::Entity entity = entities.front();
	const bool isSeveral = entities.size() > 1;
	const auto isAny = [&](const auto& fn) { return std::any_of(entities.begin(), entities.end(), fn); };
	ECS::Registry& registry = level.GetRegistry();
	const PrefabOverrides overrides = isSeveral ? PrefabOverrides() : Prefabs::GetOverrides(level, entity);
	FieldWidgets::OverrideMenu overrideMenu;
	if (!overrides.root.IsNull())
	{
		overrideMenu.pOverrides = &overrides;
		overrideMenu.onChange = [&](const std::string& component, const std::string& field, bool apply)
			{ Editor::Get()->ChangeOverrides(overrides.root, { level.GetId(entity), component, field }, apply); };
	}

	ImGui::PushID((int)entity.index);
	if (!overrides.root.IsNull())
		DrawPrefab(level, entity, overrides);
	if (isSeveral)
	{
		ImGui::TextDisabled(ICON_FA_CUBES " %d entities", (int)entities.size());
		ImGui::SetItemTooltip("A change here goes to all of them. Only the components that all have are shown.");
	}
	if (FieldWidgets::BeginTable("Entity"))
	{
		const bool isNameOverridden = overrides.patch.contains("name");
		const bool isNameDifferent = isAny([&](ECS::Entity other) { return level.GetEntityName(other) != level.GetEntityName(entity); });
		if (isNameOverridden || isNameDifferent)
			ImGui::PushStyleColor(ImGuiCol_Text, isNameDifferent ? FieldWidgets::DifferentColor() : FieldWidgets::OverrideColor());
		FieldWidgets::Label("Name");
		if (isNameOverridden || isNameDifferent)
			ImGui::PopStyleColor();
		std::string name = isNameDifferent ? "" : level.GetEntityName(entity);
		if (Widgets::InputString("##Name", name, 0, isNameDifferent ? FieldWidgets::DifferentText : nullptr))
		{
			for (const ECS::Entity other : entities)
				level.SetEntityName(other, name);
		}
		if (isNameOverridden)
		{
			ImGui::SetItemTooltip("Differs from the prefab.");
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(1);
			if (ImGui::SmallButton("Apply Name"))
				overrideMenu.onChange("", "", true);
			ImGui::SameLine();
			if (ImGui::SmallButton("Revert Name"))
				overrideMenu.onChange("", "", false);
		}

		const bool canMove = !isAny([&](ECS::Entity other) { return Prefabs::IsPartOfPrefab(level, other); });
		const bool isLayerDifferent = isAny([&](ECS::Entity other) { return level.GetLayerOf(other) != level.GetLayerOf(entity); });
		FieldWidgets::Label("Layer");
		ImGui::BeginDisabled(!canMove);
		const Layer* pCurrentLayer = isLayerDifferent ? nullptr : level.GetLayer(level.GetLayerOf(entity));
		if (ImGui::BeginCombo("##Layer", pCurrentLayer ? pCurrentLayer->name.c_str() : isLayerDifferent ? FieldWidgets::DifferentText : "?"))
		{
			for (const Layer& layer : level.GetLayers())
			{
				const bool isCurrent = pCurrentLayer && layer.id == pCurrentLayer->id;
				if (ImGui::Selectable(layer.name.c_str(), isCurrent) && !isCurrent)
				{
					const LayerId target = layer.id;
					Editor::Get()->Defer([&level, entities, target]() { EntityGroup::Move(level, entities, ECS::NullEntity, target); });
				}
			}
			ImGui::EndCombo();
		}
		ImGui::EndDisabled();
		if (canMove && level.GetParent(entity))
			ImGui::SetItemTooltip("Moving a child to another layer makes it a root of that layer.");

		if (!isSeveral)
		{
			FieldWidgets::Label("Parent");
			const ECS::Entity parent = level.GetParent(entity);
			if (parent.IsNull())
				ImGui::TextDisabled("(none)");
			else if (ImGui::Selectable((level.GetEntityName(parent) + "##Parent").c_str()))
				Editor::Get()->GetSelection().SelectEntity(parent);

			FieldWidgets::Label("Id");
			ImGui::TextDisabled("%llu", (unsigned long long)level.GetId(entity));
		}
		ImGui::EndTable();
	}
	ImGui::Spacing();

	// The components, in the order they were described.
	bool changedTransform = false;
	for (const ComponentInfo& info : ComponentReflection::GetAll())
	{
		if (!info.showInProperties)
			continue;
		if (info.typeId == ECS::GetComponentTypeId<TransformComponent>() && isAny([&](ECS::Entity other) { return registry.Has<UIElementComponent>(other); }))
			continue; // UI does not use it.
		std::vector<void*> components;
		for (const ECS::Entity other : entities)
		{
			if (void* pComponent = registry.GetRaw(other, info.typeId))
				components.push_back(pComponent);
		}
		if (components.size() != entities.size())
			continue;

		ImGui::PushID(info.name.c_str());
		bool keep = true;
		const bool isAdded = overrides.IsAddedComponent(info.name);
		if (isAdded)
			ImGui::PushStyleColor(ImGuiCol_Text, FieldWidgets::OverrideColor());
		const bool open = ImGui::CollapsingHeader(info.name.c_str(), info.userAddable ? &keep : nullptr, ImGuiTreeNodeFlags_DefaultOpen);
		if (isAdded)
		{
			ImGui::PopStyleColor();
			ImGui::SetItemTooltip("Not in the prefab. Right-click to apply or revert.");
			FieldWidgets::DrawOverrideMenu(overrideMenu, info.name, "");
		}
		if (open && FieldWidgets::BeginTable("Fields"))
		{
			if (info.typeId == ECS::GetComponentTypeId<UIElementComponent>())
				DrawAnchorsButton(level, entities);
			if (FieldWidgets::DrawFields(level, info, components, overrideMenu, entity) && info.typeId == ECS::GetComponentTypeId<TransformComponent>())
				changedTransform = true;
			if (info.typeId == ECS::GetComponentTypeId<AnimatorComponent>() && !level.IsPlaying())
				DrawAnimationPreview(level, entities);
			ImGui::EndTable();
		}
		if (!keep)
		{
			const ECS::ComponentTypeId typeId = info.typeId;
			Editor::Get()->Defer([&level, entities, typeId]()
				{
					const ComponentInfo* pInfo = ComponentReflection::Find(typeId);
					for (const ECS::Entity other : entities)
					{
						if (pInfo && level.IsValid(other))
							UnknownData::RemoveComponent(level.GetRegistry(), other, *pInfo);
					}
				});
		}
		ImGui::PopID();
	}

	// Then what the level file had that this editor does not know.
	for (const std::string& name : isSeveral ? std::vector<std::string>() : UnknownData::GetComponentNames(registry, entity))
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
	{
		for (const ECS::Entity other : EntityGroup::GetTopmost(level, entities))
			TransformSystem::UpdateSubtree(registry, other);
	}

	// Add Component
	ImGui::Spacing();
	ImGui::Separator();
	ImGui::Spacing();
	const float buttonWidth = std::min(200.f, ImGui::GetContentRegionAvail().x);
	ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (ImGui::GetContentRegionAvail().x - buttonWidth) * 0.5f);
	if (ImGui::Button(ICON_FA_CIRCLE_PLUS " Add Component", ImVec2(buttonWidth, 0)))
		ImGui::OpenPopup("AddComponent");
	if (ImGui::BeginPopup("AddComponent"))
	{
		bool any = false;
		for (const ComponentInfo& info : ComponentReflection::GetAll())
		{
			if (!info.userAddable || !isAny([&](ECS::Entity other) { return !registry.Has(other, info.typeId); }))
				continue;
			any = true;
			if (!ImGui::MenuItem(info.name.c_str()))
				continue;
			for (const ECS::Entity other : entities)
			{
				if (registry.Has(other, info.typeId))
					continue;
				void* pComponent = info.add(registry, other);
				if (info.typeId == ECS::GetComponentTypeId<CameraComponent>())
					*static_cast<CameraComponent*>(pComponent) = MakeDefaultCamera(level.GetSettings().dimension);
				else if (info.typeId == ECS::GetComponentTypeId<LightComponent>())
					*static_cast<LightComponent*>(pComponent) = Editor::Get()->MakeDefaultLight(LightType::Point);
				else if (info.typeId == ECS::GetComponentTypeId<TextComponent>() && !registry.Has<UIElementComponent>(other))
					*static_cast<TextComponent*>(pComponent) = Editor::Get()->MakeDefaultText();
				else if (info.typeId == ECS::GetComponentTypeId<SoundComponent>())
					*static_cast<SoundComponent*>(pComponent) = Editor::Get()->MakeDefaultSound();
				else if (info.typeId == ECS::GetComponentTypeId<ColliderComponent>())
					*static_cast<ColliderComponent*>(pComponent) = MakeDefaultCollider(registry, other);
			}
		}
		if (!any)
			ImGui::TextDisabled(isSeveral ? "They have every component." : "The entity has every component.");
		ImGui::EndPopup();
	}
	ImGui::PopID();
}

void RSE::Properties::DrawLevel(Level& level)
{
	ImGui::PushID("Level");
	ImGui::TextDisabled(ICON_FA_MAP " Level");
	if (FieldWidgets::BeginTable("Level"))
	{
		FieldWidgets::Label("Name");
		std::string name = level.GetName();
		if (Widgets::InputString("##Name", name) && !name.empty())
			level.SetName(name);

		FieldWidgets::Label("Kind");
		LevelSettings& settings = level.GetSettings();
		int kind = settings.Is2D() ? 0 : 1;
		if (ImGui::Combo("##Kind", &kind, "2D game\0" "3D game\0"))
			settings.dimension = kind == 0 ? LevelDimension::TwoD : LevelDimension::ThreeD;
		ImGui::SetItemTooltip("How the level is shown: the Canvas opens a 2D level in its 2D view (the XY plane) and a 3D level in its\n"
			"3D view. The level itself is 3D either way.");

		FieldWidgets::Label("Gravity");
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::DragFloat3("##Gravity", &settings.gravity.x, 0.05f, 0.f, 0.f, "%.2f");
		ImGui::SetItemTooltip("For physics, in units per second squared. On Earth it is 9.81 down, if a unit is a meter.");

		FieldWidgets::DrawFields(level, GetLightingSettingsInfo(), &settings.lighting);

		FieldWidgets::Label("File");
		const std::string& path = SceneManager::Get()->GetActiveLevelPath();
		ImGui::TextUnformatted(path.empty() ? "(not saved)" : std::filesystem::path(path).filename().string().c_str());
		if (!path.empty())
			ImGui::SetItemTooltip("%s", path.c_str());

		FieldWidgets::Label("Entities");
		ImGui::Text("%d", (int)level.GetEntityCount());
		FieldWidgets::Label("Layers");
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
	if (FieldWidgets::BeginTable("Layer"))
	{
		FieldWidgets::Label("Name");
		Widgets::InputString("##Name", pLayer->name);
		FieldWidgets::Label("Visible");
		ImGui::Checkbox("##Visible", &pLayer->visible);
		FieldWidgets::Label("Locked");
		ImGui::Checkbox("##Locked", &pLayer->locked);
		ImGui::SetItemTooltip("Locked layers cannot be picked or moved in the canvas.");
		FieldWidgets::Label("Draw order");
		ImGui::Text("%d of %d", index + 1, (int)level.GetLayers().size());
		ImGui::SetItemTooltip("Layers are drawn in order: the last one is on top.");
		FieldWidgets::Label("Roots");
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
