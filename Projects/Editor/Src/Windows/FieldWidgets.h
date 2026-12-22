#pragma once

#include "Render/ImGuiRenderer.h"

namespace RS
{
	class Level;
	struct ComponentInfo;
	struct FieldInfo;
}

// The widgets that edit a component's fields, from their description (Scene/ComponentReflection.h).
namespace RSE::FieldWidgets
{
	// A two column table: labels on the left, widgets filling the right. The label column fits the widest label any table
	// shows, so the widgets of every table line up.
	bool BeginTable(const char* id);
	// Starts a row, and leaves the widget to come filling the right column.
	void Label(const char* label, const char* tooltip = nullptr);

	// Rows for the fields of a component, in a table of BeginTable. 'level' is what entity references refer to. Returns
	// whether a value changed.
	bool DrawFields(RS::Level& level, const RS::ComponentInfo& info, void* pComponent);
}
