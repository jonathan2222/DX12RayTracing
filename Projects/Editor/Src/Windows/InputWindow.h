#pragma once

#include "EditorWindow.h"
#include "Core/InputActions.h"

#include <string>
#include <vector>

namespace RSE
{
	/*
		The project's input actions (Core/InputActions.h): add, rename and remove them, and bind them to keys, mouse and
		gamepad by pressing something or from a list. Each action shows what it is right now, so a binding can be tried
		without playing. Changes are used and saved at once ("Input.json"), and can be undone.
	*/
	class InputWindow : public EditorWindow
	{
	public:
		static constexpr const char* Name = "Input Actions";

		InputWindow(const std::string& name, bool enabled) : EditorWindow(name, enabled) {}

		// Undo history: the actions.
		virtual nlohmann::json GetHistoryState() const override;
		virtual void SetHistoryState(const nlohmann::json& state) override;
		virtual std::string DescribeHistoryChange(const nlohmann::json& before, const nlohmann::json& after) const override;
		virtual bool IsHistoryStateOfLevel() const override { return false; }

	protected:
		virtual void Render() override;

	private:
		void DrawToolbar();
		void DrawAction(std::vector<RS::InputAction>& actions, size_t index);
		void DrawName(std::vector<RS::InputAction>& actions, size_t index);
		void DrawBindings(RS::InputAction& action, size_t actionIndex);
		void DrawAddBindingMenu(RS::InputAction& action, size_t actionIndex);
		// "Press something", for the binding (or a new one, at the end) of an action.
		void Listen(size_t actionIndex, size_t bindingIndex);
		void DrawListenPopup(std::vector<RS::InputAction>& actions);

	private:
		static constexpr size_t None = ~size_t(0);

		bool		m_NeedsSave = false;		// Until the user lets go of the widget.
		size_t		m_RemovedAction = None;
		size_t		m_OpenAction = None;		// Just added.
		size_t		m_RenamedAction = None;
		std::string	m_NewName;
		size_t		m_ListenAction = None;
		size_t		m_ListenBinding = None;
		bool		m_OpenListenPopup = false;
		std::string	m_SourceFilter;
	};
}
