#include "PreCompiled.h"
#include "Core/InputRemote.h"

#include "Core/Input.h"
#include "Core/InputActions.h"
#include "Core/Remote/RemoteControl.h"

#include <nlohmann/json.hpp>

#include <stdexcept>

namespace RS::InputRemote
{
#if RS_REMOTE_CONTROL_ENABLED
	namespace
	{
		using json = nlohmann::json;

		GamepadState s_Gamepad;				// Simulated.
		std::vector<InputSource> s_Held;	// Simulated keys and mouse buttons.

		void Simulate(const InputSource& source, const glm::vec2& value)
		{
			const bool isDown = value.x >= 0.5f;
			switch (source.kind)
			{
			case InputSource::Kind::Key:
			case InputSource::Kind::MouseButton:
			{
				const bool wasDown = std::erase(s_Held, source) > 0;
				if (isDown)
					s_Held.push_back(source);
				if (isDown == wasDown)
					return;
				if (source.kind == InputSource::Kind::Key)
					Input::SimulateKeyEvent((Key)source.code, isDown ? 1 : 0);
				else
					Input::SimulateMouseButtonEvent((MB)source.code, isDown ? 1 : 0);
				return;
			}
			case InputSource::Kind::MouseWheel:
				Input::SimulateScroll(0.f, value.x);
				return;
			case InputSource::Kind::GamepadButton:
				s_Gamepad.buttons[source.code] = isDown;
				break;
			case InputSource::Kind::GamepadAxis:
				s_Gamepad.axes[source.code] = value.x;
				break;
			case InputSource::Kind::GamepadStick:
				s_Gamepad.axes[source.code * 2] = value.x;
				s_Gamepad.axes[source.code * 2 + 1] = value.y;
				break;
			default:
				throw std::runtime_error("'" + source.GetName() + "' cannot be simulated.");
			}
			Input::SimulateGamepad(s_Gamepad);
		}

		json ValueToJson(const InputAction& action)
		{
			const glm::vec2 value = InputActions::GetAxis2D(action.name);
			return action.type == InputActionType::Axis2D ? json{ value.x, value.y } : json(value.x);
		}
	}
#endif

	void RegisterCommands()
	{
#if RS_REMOTE_CONTROL_ENABLED
		RemoteControl::RegisterCommand({ "input.list_actions",
			"The project's input actions (what the game asks for, such as \"Jump\") with their bindings and what they are right "
			"now, the connected gamepads, and the device that was used last. They are in 'file', which the editor's Input "
			"Actions window edits.",
			R"({"type":"object","properties":{}})" },
			[](const json&, RemoteControl::Reply reply)
			{
				json actions = InputActions::ToJson()["actions"];
				for (size_t i = 0; i < actions.size(); ++i)
				{
					const InputAction& action = InputActions::GetActions()[i];
					actions[i]["value"] = ValueToJson(action);
					actions[i]["isDown"] = InputActions::IsDown(action.name);
				}
				reply.Ok({ {"file", InputActions::GetFilePath()}, {"error", InputActions::GetLoadError()}, {"actions", std::move(actions)},
					{"gamepads", Input::Get()->GetGamepadNames()}, {"stickDeadZone", Input::Get()->GetStickDeadZone()},
					{"lastDevice", Input::Get()->GetLastDevice() == Input::Device::Gamepad ? "gamepad" : "keyboard and mouse"} });
			});

		RemoteControl::RegisterCommand({ "input.simulate",
			"Uses a key, a mouse button, the wheel or a gamepad as a player would, also without a gamepad. In the editor the game "
			"must have the input (editor_play gives it). 'input' is a name as in bindings: \"Key/Space\", \"Mouse/Left\", \"Mouse/Wheel\", "
			"\"Gamepad/A\", \"Gamepad/LeftTrigger\", \"Gamepad/LeftStick\". 'value' is 0 to 1 for buttons and triggers (default 1), "
			"-1 to 1 for a stick's axis, steps for the wheel, and [x, y] for a stick (right and up are positive). With 'frames' it "
			"is let go after that many frames, and the command answers then. Without, it stays until it is set to 0 or input_stop_simulation.",
			R"({"type":"object","properties":{"input":{"type":"string"},"value":{"anyOf":[{"type":"number"},{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":2}]},"frames":{"type":"integer","minimum":1}},"required":["input"]})" },
			[](const json& params, RemoteControl::Reply reply)
			{
				const std::string name = params.at("input").get<std::string>();
				const InputSource source = InputSource::FromName(name);
				if (source.kind == InputSource::Kind::None)
					throw std::runtime_error("There is no input '" + name + "'.");
				glm::vec2 value(1.f, 0.f);
				if (const auto it = params.find("value"); it != params.end())
				{
					if (it->is_array() != (source.kind == InputSource::Kind::GamepadStick))
						throw std::runtime_error("'value' must be [x, y] for a stick, and a number for everything else.");
					value = it->is_array() ? glm::vec2(it->at(0).get<float>(), it->at(1).get<float>()) : glm::vec2(it->get<float>(), 0.f);
				}
				const int64 frames = params.value("frames", (int64)0);
				Simulate(source, value);
				if (frames <= 0)
				{
					reply.Ok();
					return;
				}
				RemoteControl::AddFrameTask([source, reply, end = Input::Get()->GetFrameCount() + (uint64)frames]() mutable
					{
						if (Input::Get()->GetFrameCount() < end)
							return false;
						if (source.kind != InputSource::Kind::MouseWheel)
							Simulate(source, glm::vec2(0.f));
						reply.Ok();
						return true;
					});
			});

		RemoteControl::RegisterCommand({ "input.stop_simulation",
			"Lets go of everything input_simulate holds and disconnects the simulated gamepad.",
			R"({"type":"object","properties":{}})" },
			[](const json&, RemoteControl::Reply reply)
			{
				while (!s_Held.empty())
					Simulate(s_Held.back(), glm::vec2(0.f));
				s_Gamepad = {};
				Input::SimulateGamepad(std::nullopt);
				reply.Ok();
			});
#endif
	}
}
