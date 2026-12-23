#pragma once

#include "Core/InputSource.h"
#include "Maths/GLMDefines.h"

#include <glm/glm.hpp>
#include <nlohmann/json_fwd.hpp>

#include <functional>
#include <string>
#include <vector>

/*
	What the player wants to do, by name, whatever they do it with:

		const glm::vec2 move = InputActions::GetAxis2D("Move");
		if (InputActions::WasPressed("Jump"))
			...

	The actions of a game and the inputs that trigger them are in "Input.json" in its asset folder, which the editor's
	"Input Actions" window edits:

		{
			"format": "RSInput",
			"version": 1,
			"stickDeadZone": 0.2,
			"actions": [
				{ "name": "Jump", "type": "Button", "bindings": [ { "input": "Key/Space" }, { "input": "Gamepad/A" } ] },
				{ "name": "Move", "type": "Axis2D", "bindings": [
					{ "input": "Key/A", "direction": "Left" },	// Right (the default), Left, Up or Down.
					{ "input": "Gamepad/LeftStick", "scale": 0.5 } ] }
			]
		}

	Everything can be used in both updates of a system. In Update, a press is one of this frame. In FixedUpdate, it is one
	since the last fixed update, so none is missed or seen twice when there is not exactly one per frame.
*/
namespace RS
{
	enum class InputActionType
	{
		Button,		// Pressed or not. GetAxis tells how far a trigger is pressed.
		Axis,		// -1 to 1, such as throttle.
		Axis2D,		// A direction no longer than 1, such as where to walk.
	};
	const char* ToString(InputActionType type);

	// Where a binding with one direction, such as a key, moves an Axis2D.
	enum class InputDirection { Right, Left, Up, Down };
	const char* ToString(InputDirection direction);

	struct InputBinding
	{
		InputSource source;
		InputDirection direction = InputDirection::Right;	// Only for an Axis2D and a source that is not 2D.
		float scale = 1.f;									// -1: the other way around. For the mouse: the sensitivity.

		bool operator==(const InputBinding&) const = default;
	};

	struct InputAction
	{
		std::string name;
		InputActionType type = InputActionType::Button;
		std::vector<InputBinding> bindings;		// Any of them. Those that do not fit the type do nothing.

		// A 2D source, such as a stick, fits only an Axis2D.
		static bool Fits(InputActionType type, const InputSource& source) { return type == InputActionType::Axis2D || !source.Is2D(); }

		bool operator==(const InputAction&) const = default;
	};

	namespace InputActions
	{
		// ------------------------------------------------- For games -------------------------------------------------
		// An unknown name is logged once, and is never pressed.
		bool WasPressed(const std::string& action);
		bool WasReleased(const std::string& action);
		// Also true once for a press that is already over.
		bool IsDown(const std::string& action);
		float GetAxis(const std::string& action);
		// Right and up are positive. Mouse movement is in pixels, is added on top, and can be longer than 1.
		glm::vec2 GetAxis2D(const std::string& action);
		// What the player has to use, such as "Space", for the device they used last. UTF-8. Empty if the action has no
		// binding.
		std::string GetBindingText(const std::string& action);
		// Whether an action uses it.
		bool IsBound(const InputSource& source);

		// ------------------------------------------------ The actions ------------------------------------------------
		inline constexpr const char* FormatName = "RSInput";
		inline constexpr int FormatVersion = 1;

		const std::vector<InputAction>& GetActions();
		void SetActions(std::vector<InputAction> actions);
		const InputAction* Find(const std::string& name);

		nlohmann::json ToJson();
		// Replaces the actions. Bindings and actions that cannot be used are left out, with a warning. On failure nothing
		// changes, and 'pError' says why.
		bool FromJson(const nlohmann::json& document, std::string* pError = nullptr, std::vector<std::string>* pWarnings = nullptr);

		// "Input.json" in the application's asset folder.
		std::string GetFilePath();
		// Without a file there are no actions. SceneManager::Init calls it.
		bool Load();
		bool Save(std::string* pError = nullptr);
		void Clear();
		// What was wrong with the file in Load. Saving loses what the warnings are about.
		const std::string& GetLoadError();
		const std::vector<std::string>& GetLoadWarnings();

		// ----------------------------------------------- For the game's UI -----------------------------------------------
		// Called at the start of Update, so before the actions see the input of the frame. Null removes it.
		void SetInputFilter(std::function<void()> filter);
		// No action sees this input until it is let go. For the filter. Does nothing if it is not used now.
		void Consume(const InputSource& source);

		// ---------------------------------------------- For the engine loop ----------------------------------------------
		// Once per frame, after Input::PreUpdate and before anything reads the actions.
		void Update();
		// Around every fixed update.
		void BeginFixedUpdate();
		void EndFixedUpdate();
	}
}
