#include "PreCompiled.h"
#include "Core/InputActions.h"

#include "Core/Engine.h"
#include "Core/Input.h"
#include "Scene/LevelSerializer.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <unordered_set>

namespace RS
{
	namespace
	{
		using json = nlohmann::json;

		constexpr float s_PressedAt = 0.5f;		// How far a trigger or a stick is pressed to count as a button.

		// What happened since someone last looked.
		struct Seen
		{
			bool pressed = false;
			bool released = false;
			glm::vec2 delta = glm::vec2(0.f);	// Mouse movement and the wheel.
		};
		struct ActionState
		{
			bool isDown = false;
			glm::vec2 value = glm::vec2(0.f);
			Seen frame;
			Seen fixed;
		};

		std::vector<InputAction> s_Actions;
		std::unordered_map<std::string, ActionState> s_States;
		std::unordered_set<std::string> s_UnknownActions;	// Logged.
		std::string s_LoadError;
		std::vector<std::string> s_LoadWarnings;
		bool s_IsFixedUpdate = false;
		std::function<void()> s_Filter;
		std::vector<InputSource> s_Consumed;

		bool IsUsed(const InputSource& source)
		{
			const Input::SourceState state = Input::Get()->GetSourceState(source);
			return state.value != glm::vec2(0.f) || state.wentDown;
		}

		bool IsConsumed(const InputSource& source)
		{
			return std::find(s_Consumed.begin(), s_Consumed.end(), source) != s_Consumed.end();
		}

		glm::vec2 ToVector(InputDirection direction)
		{
			switch (direction)
			{
			case InputDirection::Left:	return glm::vec2(-1.f, 0.f);
			case InputDirection::Up:	return glm::vec2(0.f, 1.f);
			case InputDirection::Down:	return glm::vec2(0.f, -1.f);
			default:					return glm::vec2(1.f, 0.f);
			}
		}

		void UpdateState(const InputAction& action, ActionState& state)
		{
			glm::vec2 value(0.f);
			glm::vec2 delta(0.f);
			bool wentDown = false;			// One of the sources, in this frame.
			bool isOtherDown = false;		// One that was already down.
			for (const InputBinding& binding : action.bindings)
			{
				if (!InputAction::Fits(action.type, binding.source) || IsConsumed(binding.source))
					continue;
				const Input::SourceState source = Input::Get()->GetSourceState(binding.source);
				glm::vec2 sourceValue = source.value * binding.scale;
				if (action.type == InputActionType::Axis2D && !binding.source.Is2D())
					sourceValue = ToVector(binding.direction) * sourceValue.x;

				if (action.type == InputActionType::Button)
				{
					value.x = std::max(value.x, sourceValue.x);
					const bool isDown = sourceValue.x >= s_PressedAt;
					// Every step of the wheel is a press.
					const bool sourceWentDown = source.wentDown || (isDown && binding.source.IsDelta());
					wentDown |= sourceWentDown;
					isOtherDown |= isDown && !sourceWentDown;
				}
				else
				{
					(binding.source.IsDelta() ? delta : value) += sourceValue;
					wentDown |= source.wentDown;
				}
			}
			const float length = glm::length(value);
			if (length > 1.f)
				value /= length;

			const bool wasDown = state.isDown;
			state.value = value;
			state.isDown = length >= s_PressedAt;
			// A source that went down again while another one is held is not a new press.
			const bool isButton = action.type == InputActionType::Button;
			const bool pressed = (state.isDown && !wasDown) || (wentDown && (isButton ? !isOtherDown : !wasDown));
			const bool released = (wasDown || pressed) && !state.isDown;

			state.frame = { pressed, released, delta };
			state.fixed.pressed |= pressed;
			state.fixed.released |= released;
			state.fixed.delta += delta;
		}

		const ActionState* GetState(const std::string& action)
		{
			const auto it = s_States.find(action);
			if (it != s_States.end())
				return &it->second;
			if (s_UnknownActions.insert(action).second)
				RS_LOG_WARNING("There is no input action '{}'. The project's are in '{}'.", action, InputActions::GetFilePath());
			return nullptr;
		}
		const Seen& GetSeen(const ActionState& state) { return s_IsFixedUpdate ? state.fixed : state.frame; }

		std::string ReadString(const json& object, const char* key, const std::string& fallback = "")
		{
			const auto it = object.find(key);
			if (it == object.end())
				return fallback;
			if (!it->is_string())
				throw std::runtime_error(std::string("\"") + key + "\" must be a string.");
			return it->get<std::string>();
		}
		float ReadNumber(const json& object, const char* key, float fallback)
		{
			const auto it = object.find(key);
			if (it == object.end())
				return fallback;
			if (!it->is_number())
				throw std::runtime_error(std::string("\"") + key + "\" must be a number.");
			return it->get<float>();
		}
		const json& ReadArray(const json& object, const char* key)
		{
			static const json s_Empty = json::array();
			const auto it = object.find(key);
			if (it == object.end())
				return s_Empty;
			if (!it->is_array() || std::any_of(it->begin(), it->end(), [](const json& element) { return !element.is_object(); }))
				throw std::runtime_error(std::string("\"") + key + "\" must be a list of objects.");
			return *it;
		}

		constexpr InputActionType s_Types[] = { InputActionType::Button, InputActionType::Axis, InputActionType::Axis2D };
		constexpr InputDirection s_Directions[] = { InputDirection::Right, InputDirection::Left, InputDirection::Up, InputDirection::Down };

		// Whether 'text' names one of 'values'.
		template<typename T, size_t N>
		bool FromString(const std::string& text, const T(&values)[N], T& outValue)
		{
			for (const T value : values)
			{
				if (text == ToString(value))
				{
					outValue = value;
					return true;
				}
			}
			return false;
		}
	}

	const char* ToString(InputActionType type)
	{
		switch (type)
		{
		case InputActionType::Axis:		return "Axis";
		case InputActionType::Axis2D:	return "Axis2D";
		default:						return "Button";
		}
	}

	const char* ToString(InputDirection direction)
	{
		switch (direction)
		{
		case InputDirection::Left:	return "Left";
		case InputDirection::Up:	return "Up";
		case InputDirection::Down:	return "Down";
		default:					return "Right";
		}
	}

	bool InputActions::WasPressed(const std::string& action)
	{
		const ActionState* pState = GetState(action);
		return pState && GetSeen(*pState).pressed;
	}

	bool InputActions::WasReleased(const std::string& action)
	{
		const ActionState* pState = GetState(action);
		return pState && GetSeen(*pState).released;
	}

	bool InputActions::IsDown(const std::string& action)
	{
		const ActionState* pState = GetState(action);
		return pState && (pState->isDown || GetSeen(*pState).pressed);
	}

	float InputActions::GetAxis(const std::string& action)
	{
		return GetAxis2D(action).x;
	}

	glm::vec2 InputActions::GetAxis2D(const std::string& action)
	{
		const ActionState* pState = GetState(action);
		return pState ? pState->value + GetSeen(*pState).delta : glm::vec2(0.f);
	}

	std::string InputActions::GetBindingText(const std::string& action)
	{
		const InputAction* pAction = Find(action);
		if (!pAction)
		{
			GetState(action); // Logs it.
			return "";
		}
		const auto write = [&](bool forGamepad)
			{
				std::string text;
				for (const InputBinding& binding : pAction->bindings)
				{
					if (binding.source.kind == InputSource::Kind::None || binding.source.IsGamepad() != forGamepad || !InputAction::Fits(pAction->type, binding.source))
						continue;
					if (pAction->type == InputActionType::Button)
						return binding.source.GetDisplayName(); // One is enough.
					text += (text.empty() ? "" : ", ") + binding.source.GetDisplayName();
				}
				return text;
			};
		const bool usesGamepad = Input::Get()->GetLastDevice() == Input::Device::Gamepad;
		const std::string text = write(usesGamepad);
		return text.empty() ? write(!usesGamepad) : text;
	}

	const std::vector<InputAction>& InputActions::GetActions()
	{
		return s_Actions;
	}

	void InputActions::SetActions(std::vector<InputAction> actions)
	{
		s_Actions = std::move(actions);
		s_UnknownActions.clear();
		// The others keep their state: what is held stays held.
		std::unordered_map<std::string, ActionState> states;
		for (const InputAction& action : s_Actions)
			states[action.name] = s_States[action.name];
		s_States = std::move(states);
	}

	const InputAction* InputActions::Find(const std::string& name)
	{
		const auto it = std::find_if(s_Actions.begin(), s_Actions.end(), [&](const InputAction& action) { return action.name == name; });
		return it != s_Actions.end() ? &*it : nullptr;
	}

	bool InputActions::IsBound(const InputSource& source)
	{
		return std::any_of(s_Actions.begin(), s_Actions.end(), [&](const InputAction& action)
			{
				return std::any_of(action.bindings.begin(), action.bindings.end(), [&](const InputBinding& binding) { return binding.source == source; });
			});
	}

	json InputActions::ToJson()
	{
		json actions = json::array();
		for (const InputAction& action : s_Actions)
		{
			json bindings = json::array();
			for (const InputBinding& binding : action.bindings)
			{
				json node{ {"input", binding.source.GetName()} };
				if (binding.direction != InputDirection::Right)
					node["direction"] = ToString(binding.direction);
				if (binding.scale != 1.f)
					node["scale"] = binding.scale;
				bindings.push_back(std::move(node));
			}
			actions.push_back({ {"name", action.name}, {"type", ToString(action.type)}, {"bindings", std::move(bindings)} });
		}
		return json{ {"format", FormatName}, {"version", FormatVersion}, {"stickDeadZone", Input::Get()->GetStickDeadZone()}, {"actions", std::move(actions)} };
	}

	bool InputActions::FromJson(const json& document, std::string* pError, std::vector<std::string>* pWarnings)
	{
		std::vector<InputAction> actions;
		std::vector<std::string> warnings;
		float deadZone = Input::DefaultStickDeadZone;
		try
		{
			if (!document.is_object() || ReadString(document, "format") != FormatName)
				throw std::runtime_error(std::string("\"format\" is not \"") + FormatName + "\".");
			const auto version = document.find("version");
			if (version == document.end() || !version->is_number_integer())
				throw std::runtime_error("There is no \"version\".");
			if (version->get<int>() > FormatVersion)
				throw std::runtime_error("It is version " + version->dump() + "; this build reads up to version " + std::to_string(FormatVersion) + ".");
			deadZone = ReadNumber(document, "stickDeadZone", deadZone);

			std::unordered_set<std::string> names;
			for (const json& node : ReadArray(document, "actions"))
			{
				InputAction action;
				action.name = ReadString(node, "name");
				if (action.name.empty() || !names.insert(action.name).second)
				{
					warnings.push_back(action.name.empty() ? "An action has no name." : "There is more than one action '" + action.name + "'. Only the first is used.");
					continue;
				}
				const std::string type = ReadString(node, "type", ToString(InputActionType::Button));
				if (!FromString(type, s_Types, action.type))
					throw std::runtime_error("The action '" + action.name + "' has the unknown type '" + type + "'.");
				for (const json& bindingNode : ReadArray(node, "bindings"))
				{
					InputBinding binding;
					const std::string input = ReadString(bindingNode, "input");
					binding.source = InputSource::FromName(input);
					binding.scale = ReadNumber(bindingNode, "scale", 1.f);
					const std::string direction = ReadString(bindingNode, "direction", ToString(InputDirection::Right));
					if (!input.empty() && binding.source.kind == InputSource::Kind::None)
						warnings.push_back("The action '" + action.name + "' has the unknown input '" + input + "'.");
					else if (!FromString(direction, s_Directions, binding.direction))
						warnings.push_back("The action '" + action.name + "' has the unknown direction '" + direction + "'.");
					else
						action.bindings.push_back(binding);
				}
				actions.push_back(std::move(action));
			}
		}
		catch (const std::exception& e)
		{
			if (pError)
				*pError = e.what();
			return false;
		}
		Input::Get()->SetStickDeadZone(deadZone);
		SetActions(std::move(actions));
		if (pWarnings)
			*pWarnings = std::move(warnings);
		return true;
	}

	std::string InputActions::GetFilePath()
	{
		return Engine::GetDataFilePath(false) + "Input.json";
	}

	bool InputActions::Load()
	{
		Clear();
		const std::string path = GetFilePath();
		std::error_code ec;
		if (!std::filesystem::exists(path, ec))
			return true;
		const json document = LevelSerializer::ReadJsonFile(path, s_LoadError);
		if (s_LoadError.empty() && !FromJson(document, &s_LoadError, &s_LoadWarnings))
			s_LoadError = "'" + path + "' cannot be used: " + s_LoadError;
		if (!s_LoadError.empty())
			RS_LOG_ERROR("Failed to load the input actions: {}", s_LoadError);
		for (const std::string& warning : s_LoadWarnings)
			RS_LOG_WARNING("Input actions: {}", warning);
		return s_LoadError.empty();
	}

	bool InputActions::Save(std::string* pError)
	{
		std::string error;
		if (!LevelSerializer::WriteJsonFile(ToJson(), GetFilePath(), &error))
		{
			RS_LOG_ERROR("Failed to save the input actions: {}", error);
			if (pError)
				*pError = error;
			return false;
		}
		s_LoadError.clear();
		s_LoadWarnings.clear();
		return true;
	}

	void InputActions::Clear()
	{
		s_Actions.clear();
		s_States.clear();
		s_UnknownActions.clear();
		s_LoadError.clear();
		s_LoadWarnings.clear();
		s_Consumed.clear();
		s_IsFixedUpdate = false;
		Input::Get()->SetStickDeadZone(Input::DefaultStickDeadZone);
	}

	const std::string& InputActions::GetLoadError()
	{
		return s_LoadError;
	}

	const std::vector<std::string>& InputActions::GetLoadWarnings()
	{
		return s_LoadWarnings;
	}

	void InputActions::SetInputFilter(std::function<void()> filter)
	{
		s_Filter = std::move(filter);
	}

	void InputActions::Consume(const InputSource& source)
	{
		if (IsUsed(source) && !IsConsumed(source))
			s_Consumed.push_back(source);
	}

	void InputActions::Update()
	{
		std::erase_if(s_Consumed, [](const InputSource& source) { return !IsUsed(source); });
		if (s_Filter)
			s_Filter();
		for (const InputAction& action : s_Actions)
			UpdateState(action, s_States[action.name]);
	}

	void InputActions::BeginFixedUpdate()
	{
		s_IsFixedUpdate = true;
	}

	void InputActions::EndFixedUpdate()
	{
		s_IsFixedUpdate = false;
		for (auto& [name, state] : s_States)
			state.fixed = {};
	}
}
