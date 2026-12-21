#pragma once

#include "EditorWindow.h"
#include "ECS/Entity.h"
#include "Scene/Level.h"

namespace RS { struct FieldInfo; }

namespace RSE
{
	/*
		Shows and edits what is selected. For an entity: its name, layer and every component that is described in
		Scene/ComponentReflection.cpp, with "Add Component" for the rest. For a layer: its name, visibility and lock. For the
		level: its name and settings (2D or 3D).
	*/
	class Properties : public EditorWindow
	{
	public:
		static constexpr const char* Name = "Properties";

		Properties(const std::string& name, bool enabled) : EditorWindow(name, enabled) {}

	protected:
		virtual void Render() override;

	private:
		void DrawEntity(RS::Level& level, RS::ECS::Entity entity);
		void DrawLayer(RS::Level& level, RS::LayerId layerId);
		void DrawLevel(RS::Level& level);
		static bool DrawField(const RS::FieldInfo& field, void* pComponent);
	};
}
