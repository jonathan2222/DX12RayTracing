#include "PreCompiled.h"
#include "Core/InputSource.h"

#include "Core/Display.h"

#include <GLFW/glfw3.h>

namespace RS
{
	namespace
	{
		const char* s_MouseButtonNames[] = { "Left", "Right", "Middle", "Button4", "Button5" };
		const char* s_GamepadButtonNames[] = { "A", "B", "X", "Y", "LeftBumper", "RightBumper", "Back", "Start", "Guide",
			"LeftStickPress", "RightStickPress", "DpadUp", "DpadRight", "DpadDown", "DpadLeft" };
		const char* s_GamepadAxisNames[] = { "LeftStickX", "LeftStickY", "RightStickX", "RightStickY", "LeftTrigger", "RightTrigger" };
		const char* s_GamepadStickNames[] = { "LeftStick", "RightStick" };
		static_assert(std::size(s_GamepadButtonNames) == (size_t)GamepadButton::COUNT);
		static_assert(std::size(s_GamepadAxisNames) == (size_t)GamepadAxis::COUNT);
		static_assert(std::size(s_GamepadStickNames) == (size_t)GamepadStick::COUNT);

		// "LeftStickX" -> "Left Stick X".
		std::string AddSpaces(const std::string& name)
		{
			std::string result;
			for (size_t i = 0; i < name.size(); ++i)
			{
				const bool startsWord = std::isupper((unsigned char)name[i]) || std::isdigit((unsigned char)name[i]);
				if (i > 0 && startsWord && std::islower((unsigned char)name[i - 1]))
					result += ' ';
				result += name[i];
			}
			return result;
		}

		std::vector<InputSource> MakeAll()
		{
			std::vector<InputSource> all;
			for (int key = (int)Key::FIRST; key <= (int)Key::LAST; ++key)
			{
				if (std::string(ToString((Key)key)) != ToString((Key)-2)) // Not a key.
					all.push_back((Key)key);
			}
			for (size_t i = 0; i < std::size(s_MouseButtonNames); ++i)
				all.push_back((MB)i);
			all.push_back(InputSource::MouseMove());
			all.push_back(InputSource::MouseWheel());
			for (int i = 0; i < (int)GamepadStick::COUNT; ++i)
				all.push_back((GamepadStick)i);
			for (int i = 0; i < (int)GamepadButton::COUNT; ++i)
				all.push_back((GamepadButton)i);
			for (int i = 0; i < (int)GamepadAxis::COUNT; ++i)
				all.push_back((GamepadAxis)i);
			return all;
		}
	}

	std::string InputSource::GetName() const
	{
		switch (kind)
		{
		case Kind::Key:				return std::string("Key/") + ToString((Key)code, false);
		case Kind::MouseButton:		return std::string("Mouse/") + s_MouseButtonNames[code];
		case Kind::MouseMove:		return "Mouse/Move";
		case Kind::MouseWheel:		return "Mouse/Wheel";
		case Kind::GamepadButton:	return std::string("Gamepad/") + s_GamepadButtonNames[code];
		case Kind::GamepadAxis:		return std::string("Gamepad/") + s_GamepadAxisNames[code];
		case Kind::GamepadStick:	return std::string("Gamepad/") + s_GamepadStickNames[code];
		default:					return "";
		}
	}

	InputSource InputSource::FromName(const std::string& name)
	{
		static const std::unordered_map<std::string, InputSource> s_ByName = []()
			{
				std::unordered_map<std::string, InputSource> byName;
				for (const InputSource& source : GetAll())
					byName.emplace(source.GetName(), source);
				return byName;
			}();
		const auto it = s_ByName.find(name);
		return it != s_ByName.end() ? it->second : InputSource();
	}

	std::string InputSource::GetDisplayName() const
	{
		switch (kind)
		{
		case Kind::Key:
		{
			// Only keys that print something have a name here, and GLFW needs a window to have been made.
			const bool isKeypad = (Key)code >= Key::KP_0 && (Key)code <= Key::KP_EQUAL;
			const char* pName = !isKeypad && Display::Get()->GetGLFWWindow() ? glfwGetKeyName(code, 0) : nullptr;
			if (pName && *pName && (Key)code != Key::SPACE)
			{
				std::string text = pName;
				if (text.size() == 1)
					text[0] = (char)std::toupper((unsigned char)text[0]);
				return text;
			}
			return AddSpaces(ToString((Key)code, false));
		}
		case Kind::MouseButton:		return code < 3 ? std::string(s_MouseButtonNames[code]) + " Mouse Button" : "Mouse " + AddSpaces(s_MouseButtonNames[code]);
		case Kind::MouseMove:		return "Mouse";
		case Kind::MouseWheel:		return "Mouse Wheel";
		case Kind::GamepadButton:	return AddSpaces(s_GamepadButtonNames[code]);
		case Kind::GamepadAxis:		return AddSpaces(s_GamepadAxisNames[code]);
		case Kind::GamepadStick:	return AddSpaces(s_GamepadStickNames[code]);
		default:					return "(none)";
		}
	}

	const std::vector<InputSource>& InputSource::GetAll()
	{
		static const std::vector<InputSource> s_All = MakeAll();
		return s_All;
	}
}
