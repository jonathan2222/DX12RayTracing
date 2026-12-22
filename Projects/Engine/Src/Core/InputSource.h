#pragma once

#include "Core/Key.h"
#include "Types.h"

#include <array>
#include <string>
#include <vector>

namespace RS
{
	// As on an Xbox controller. The order is GLFW's.
	enum class GamepadButton
	{
		A, B, X, Y,
		LeftBumper, RightBumper,
		Back, Start, Guide,
		LeftStickPress, RightStickPress,
		DpadUp, DpadRight, DpadDown, DpadLeft,
		COUNT
	};

	// Sticks: -1 to 1, right and up are positive. Triggers: 0 to 1.
	enum class GamepadAxis
	{
		LeftStickX, LeftStickY,
		RightStickX, RightStickY,
		LeftTrigger, RightTrigger,
		COUNT
	};

	enum class GamepadStick { Left, Right, COUNT };

	struct GamepadState
	{
		std::array<bool, (size_t)GamepadButton::COUNT> buttons{};
		std::array<float, (size_t)GamepadAxis::COUNT> axes{};
	};

	/*
		One thing on a keyboard, mouse or gamepad that a player can use, with a name for files: "Key/Space", "Mouse/Left",
		"Mouse/Move", "Mouse/Wheel", "Gamepad/A", "Gamepad/LeftStick", "Gamepad/LeftStickX". Keys are named after where they
		are on a US keyboard.
	*/
	struct InputSource
	{
		enum class Kind { None, Key, MouseButton, MouseMove, MouseWheel, GamepadButton, GamepadAxis, GamepadStick };

		Kind kind = Kind::None;
		int32 code = 0;		// The Key, MB, GamepadButton, GamepadAxis or GamepadStick.

		InputSource() = default;
		InputSource(Key key) : kind(Kind::Key), code((int32)key) {}
		InputSource(MB button) : kind(Kind::MouseButton), code((int32)button) {}
		InputSource(GamepadButton button) : kind(Kind::GamepadButton), code((int32)button) {}
		InputSource(GamepadAxis axis) : kind(Kind::GamepadAxis), code((int32)axis) {}
		InputSource(GamepadStick stick) : kind(Kind::GamepadStick), code((int32)stick) {}
		static InputSource MouseMove() { InputSource source; source.kind = Kind::MouseMove; return source; }
		static InputSource MouseWheel() { InputSource source; source.kind = Kind::MouseWheel; return source; }

		bool operator==(const InputSource&) const = default;

		bool IsGamepad() const { return kind == Kind::GamepadButton || kind == Kind::GamepadAxis || kind == Kind::GamepadStick; }
		// Has a direction of its own.
		bool Is2D() const { return kind == Kind::MouseMove || kind == Kind::GamepadStick; }
		// How far it moved in a frame, not where it is.
		bool IsDelta() const { return kind == Kind::MouseMove || kind == Kind::MouseWheel; }

		// Empty for none.
		std::string GetName() const;
		// None if there is no such input.
		static InputSource FromName(const std::string& name);
		// For the player: "Space", "Left Mouse Button", "Left Stick". Keys that print something are named after the player's
		// own keyboard layout.
		std::string GetDisplayName() const;

		// Every input there is, in the order of a list to choose from.
		static const std::vector<InputSource>& GetAll();
	};
}
