#pragma once

#include "ECS/Entity.h"
#include "Render/ImGuiRenderer.h"

#include <functional>
#include <string>
#include <vector>

namespace RS
{
	class Level;
	struct ComponentInfo;
	struct FieldInfo;
	struct PrefabOverrides;
	namespace ECS { class Registry; }
}

// The widgets that edit a component's fields, from their description (Scene/ComponentReflection.h).
namespace RSE::FieldWidgets
{
	// A two column table: labels on the left, widgets filling the right. The label column fits the widest label any table
	// shows, so the widgets of every table line up.
	bool BeginTable(const char* id);
	// Starts a row, and leaves the widget to come filling the right column.
	void Label(const char* label, const char* tooltip = nullptr);

	// What an entity of a prefab instance overrides. The menu on what is overridden calls 'onChange'.
	struct OverrideMenu
	{
		const RS::PrefabOverrides* pOverrides = nullptr;
		std::function<void(const std::string& component, const std::string& field, bool apply)> onChange;
	};
	// The color of what is overridden, and of prefabs.
	ImVec4 OverrideColor();
	ImVec4 PrefabColor();
	// A context menu on the last item, to apply or revert. An empty field: the component. Both empty: the name.
	void DrawOverrideMenu(const OverrideMenu& menu, const std::string& component, const std::string& field);

	// Rows for the fields of a component, in a table of BeginTable. 'level' is what entity references refer to. Returns
	// whether a value changed.
	bool DrawFields(RS::Level& level, const RS::ComponentInfo& info, void* pComponent, const OverrideMenu& overrides = {});
	// The same for the components of several entities. It shows the first one's values, and where the others differ. A change
	// goes to all of them; of a vector only the numbers that changed. 'entity' is that of the first component: its animations and
	// joints can be chosen.
	bool DrawFields(RS::Level& level, const RS::ComponentInfo& info, const std::vector<void*>& components, const OverrideMenu& overrides = {}, RS::ECS::Entity entity = {});

	// A list to choose a name from, with a filter if it is long. What has a depth is shown as a tree. 'emptyText' is the
	// first choice, for no name. Returns whether 'value' changed.
	struct NameChoice
	{
		std::string	name;
		uint32		depth = 0;
	};
	bool PickName(std::string& value, const std::vector<NameChoice>& choices, const char* emptyText);
	std::vector<NameChoice> GetAnimationChoices(const RS::ECS::Registry& registry, RS::ECS::Entity entity);

	// What a widget shows instead of values that differ.
	inline constexpr const char* DifferentText = "(different)";
	ImVec4 DifferentColor();
}
