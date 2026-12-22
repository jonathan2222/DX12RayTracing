#pragma once

#include "EditorCamera.h"
#include "ECS/Entity.h"
#include "Render/ImGuiRenderer.h"
#include "Scene/UI.h"

#include <optional>

namespace RSE
{
	/*
		Selecting, moving and resizing the game's UI, for the UI view of the Canvas. That is its 2D view of a plane where a world
		unit is a unit of the UI's layout, and the picture's top left corner is at the origin.

		Click: select the element on top. The label of a button or a progress bar only if that is already selected. Elements that
		show nothing, such as groups, are selected in the Hierarchy. Drag to move the selected elements, also if others are on top
		of them, or else the one under the mouse. What fills its parent is not moved. Drag a handle to resize the only one that is
		selected. The anchors stay. Ctrl or Shift selects more, and a box that starts on nothing or with these keys what it
		touches, except what fills its parent.
	*/
	class UIEditing
	{
	public:
		// The Canvas as it is on the screen.
		struct View
		{
			ImVec2				min;
			const EditorCamera&	camera;

			ImVec2 ToScreen(const glm::vec2& point) const;
			glm::vec2 ToUI(const ImVec2& screen) const;
		};

		// The layout that the Canvas shows. A hidden element is shown while it, or what is below it, is selected.
		static RS::UILayout MakeLayout(const RS::Level& level);

		// 'snapStep' 0: no snapping.
		void HandleInput(const View& view, RS::Level& level, bool hovered, bool active, float snapStep);
		void Draw(const View& view, RS::Level& level, ImDrawList* pDrawList) const;
		// The element on top. Null if there is none.
		static RS::ECS::Entity Pick(const RS::Level& level, const RS::UILayout& layout, const glm::vec2& point);
		void Reset() { m_Dragged.clear(); m_IsClick = false; m_IsBox = false; }

	private:
		// Which sides follow the mouse: -1 left or top, 1 right or bottom, 0 none. Both 0: all of it moves.
		static std::optional<glm::ivec2> FindHandle(const View& view, const RS::UIRect& rect, const ImVec2& mouse);

		struct DraggedElement
		{
			RS::ECS::Entity	entity;
			RS::UIRect		start;
		};
		std::vector<DraggedElement> m_Dragged;
		bool			m_IsBox = false;	// Selecting with a box, once the mouse is dragged.
		glm::vec2		m_BoxEnd = glm::vec2(0.f);
		std::vector<RS::ECS::Entity> m_BoxBase;	// Selected before, and still.
		RS::ECS::Entity	m_Clicked;			// Selected when the mouse is let go, if it did not drag.
		bool			m_IsClick = false;
		glm::ivec2		m_Handle = glm::ivec2(0);

		glm::vec2		m_StartMouse = glm::vec2(0.f);
	};
}
