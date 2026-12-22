#pragma once

#include "Core/InputSource.h"
#include "ECS/System.h"
#include "Scene/UI.h"

#include <optional>

namespace RS
{
	/*
		What the player does with the UI (Scene/UI.h). Ask in a system's Update:

			if (UISystem::WasClicked(context, "Play"))		// The Action of a button.
				...

		One button has the focus: the last one the mouse went over, or that the keys or a gamepad went to, and at first the first
		one. It is clicked with the left mouse button, Enter, Space or A on a gamepad. The arrow keys, W/A/S/D, the D-pad and
		the left stick move the focus. A button can only be used while its middle is not behind something that blocks input.

		The UI sees the input before the game: what it uses is taken from the input actions until it is let go
		(InputActions::Consume). That is the mouse button over a button or over what blocks input, and the keys above while
		there is a button to choose. Without buttons the UI takes nothing.
	*/
	class UISystem : public ECS::System
	{
	public:
		const char* GetName() const override { return "UI"; }
		ECS::SystemPhase GetPhase() const override { return ECS::SystemPhase::Early; }
		void Update(const ECS::SystemContext& context) override;

		// In this frame. A fixed update may see a click more than once, or never.
		static bool WasClicked(const ECS::SystemContext& context, const std::string& action);
		static bool WasClicked(const ECS::SystemContext& context, ECS::Entity button);
		// Null if there is no button to choose.
		static ECS::Entity GetFocus(const Level& level);
		// From the next frame on, if the button can be used.
		static void SetFocus(const ECS::SystemContext& context, ECS::Entity button);
		// Over a button or what blocks input.
		static bool IsPointerOver(Level& level);

		// ---------------------------------------------- For SceneManager ----------------------------------------------
		// Before the input actions of the frame are updated, while the level plays.
		static void ProcessInput(Level& level);
		// After the update of the frame: forgets the clicks.
		static void EndFrame(Level& level);

	private:
		void Process(Level& level);
		void MoveFocus(const UILayout& layout, const std::vector<const UILayout::Item*>& buttons, const glm::ivec2& direction);

		ECS::Entity m_Focus;
		ECS::Entity m_MousePressed;				// The left mouse button went down over it, and is still down.
		std::optional<InputSource> m_KeyPressed;	// What clicked m_KeyButton, and is still down.
		ECS::Entity m_KeyButton;
		std::optional<glm::vec2> m_Pointer;		// Where it was. A mouse that lies still does not take the focus back.
		bool m_IsPointerOver = false;
		bool m_HadButtons = false;
		glm::ivec2 m_Direction = glm::ivec2(0);	// Held. It is repeated.
		float m_Time = 0.f;
		float m_NextRepeat = 0.f;
	};
}
