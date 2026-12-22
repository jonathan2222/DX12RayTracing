#pragma once

#include "EditorWindow.h"
#include "ECS/Entity.h"
#include "Scene/Level.h"
#include "Scene/Prefab.h"

namespace RSE
{
	/*
		Shows and edits what is selected. For an entity: its name, layer and every component that is described in
		Scene/ComponentReflection.h (FieldWidgets draws them), with "Add Component" for the rest. What an entity of a prefab
		instance overrides is in another color, with a menu to apply or revert it. For a layer: its name, visibility and
		lock. For the level: its name and settings (2D or 3D).
	*/
	class Properties : public EditorWindow
	{
	public:
		static constexpr const char* Name = "Properties";

		Properties(const std::string& name, bool enabled) : EditorWindow(name, enabled) {}

	protected:
		virtual void Render() override;

	private:
		// Common anchors, that keep the element where it is.
		void DrawAnchorsButton(RS::Level& level, RS::ECS::Entity entity);
		void DrawEntity(RS::Level& level, RS::ECS::Entity entity);
		// The prefab that the entity comes from, and what can be done with the instance.
		void DrawPrefab(RS::Level& level, RS::ECS::Entity entity, const RS::PrefabOverrides& overrides);
		void DrawLayer(RS::Level& level, RS::LayerId layerId);
		void DrawLevel(RS::Level& level);

	};
}
