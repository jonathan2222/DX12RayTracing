#include "PreCompiled.h"
#include "InputWindow.h"

#include "../Editor.h"
#include "Core/Input.h"
#include "EditorWidgets.h"
#include "GUI/IconsFontAwesome6.h"
#include "GUI/ImGuiNotify.h"
#include "Utils/Utils.h"

using namespace RS;

namespace
{
	const char* s_ListenPopup = "Press Something";
	const ImVec4 s_ErrorColor(1.f, 0.45f, 0.4f, 1.f);

	const char* GetTypeText(InputActionType type)
	{
		switch (type)
		{
		case InputActionType::Axis:		return "Axis";
		case InputActionType::Axis2D:	return "2D axis";
		default:						return "Button";
		}
	}

	// A list of the inputs that fit, with a filter. Returns whether another one was chosen.
	bool DrawSourceCombo(InputSource& source, InputActionType type, std::string& filter)
	{
		if (!ImGui::BeginCombo("##Source", source.GetDisplayName().c_str(), ImGuiComboFlags_HeightLarge))
			return false;
		if (ImGui::IsWindowAppearing())
		{
			filter.clear();
			ImGui::SetKeyboardFocusHere();
		}
		ImGui::SetNextItemWidth(-FLT_MIN);
		RSE::Widgets::InputString("##Filter", filter, 0, "Filter");
		const std::string wanted = Utils::ToLower(filter);
		bool isChanged = false;
		std::string group;
		for (const InputSource& candidate : InputSource::GetAll())
		{
			const std::string name = candidate.GetName();
			if (!InputAction::Fits(type, candidate) || (Utils::ToLower(name).find(wanted) == std::string::npos &&
				Utils::ToLower(candidate.GetDisplayName()).find(wanted) == std::string::npos))
				continue;
			const std::string candidateGroup = name.substr(0, name.find('/'));
			if (candidateGroup != group)
			{
				group = candidateGroup;
				ImGui::SeparatorText(group == "Key" ? "Keyboard" : group.c_str());
			}
			if (ImGui::Selectable((candidate.GetDisplayName() + "##" + name).c_str(), candidate == source))
			{
				source = candidate;
				isChanged = true;
			}
		}
		ImGui::EndCombo();
		return isChanged;
	}

	std::string MakeUniqueName(const std::vector<InputAction>& actions)
	{
		std::string name = "Action";
		for (int number = 2; std::any_of(actions.begin(), actions.end(), [&](const InputAction& action) { return action.name == name; }); ++number)
			name = "Action " + std::to_string(number);
		return name;
	}
}

nlohmann::json RSE::InputWindow::GetHistoryState() const
{
	// A broken file is not the project's actions: undo must not write over it.
	return InputActions::GetLoadError().empty() ? InputActions::ToJson() : nlohmann::json();
}

void RSE::InputWindow::SetHistoryState(const nlohmann::json& state)
{
	if (state == GetHistoryState() || !InputActions::GetLoadError().empty())
		return;
	if (InputActions::FromJson(state))
		InputActions::Save();
}

std::string RSE::InputWindow::DescribeHistoryChange(const nlohmann::json& before, const nlohmann::json& after) const
{
	const nlohmann::json& a = before["actions"];
	const nlohmann::json& b = after["actions"];
	if (a == b)
		return "Change stick dead zone";
	for (size_t i = 0; i < std::max(a.size(), b.size()); ++i)
	{
		if (i < a.size() && i < b.size() && a[i] == b[i])
			continue;
		if (a.size() < b.size())
			return "Add input action '" + b[i]["name"].get<std::string>() + "'";
		if (a.size() > b.size())
			return "Remove input action '" + a[i]["name"].get<std::string>() + "'";
		if (a[i]["name"] != b[i]["name"])
			return "Rename input action '" + a[i]["name"].get<std::string>() + "'";
		return "Change input action '" + b[i]["name"].get<std::string>() + "'";
	}
	return "Change input actions";
}

void RSE::InputWindow::Render()
{
	ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 38.f, ImGui::GetFontSize() * 30.f), ImGuiCond_FirstUseEver);
	if (!ImGui::Begin(m_Name.c_str(), &m_Enabled))
	{
		ImGui::End();
		return;
	}
	DrawToolbar();
	ImGui::Separator();

	if (const std::string& error = InputActions::GetLoadError(); !error.empty())
	{
		ImGui::PushStyleColor(ImGuiCol_Text, s_ErrorColor);
		ImGui::TextWrapped("%s", error.c_str());
		ImGui::PopStyleColor();
		ImGui::TextWrapped("%s", "Correct the file and reload it.");
		ImGui::End();
		return;
	}
	for (const std::string& warning : InputActions::GetLoadWarnings())
	{
		ImGui::PushStyleColor(ImGuiCol_Text, Widgets::UnsavedChangesColor());
		ImGui::TextWrapped("%s It is lost when something is changed here.", warning.c_str());
		ImGui::PopStyleColor();
	}

	if (ImGui::BeginChild("Actions"))
	{
		std::vector<InputAction> actions = InputActions::GetActions();
		if (actions.empty())
			ImGui::TextWrapped("%s", "An action is what the game asks for, such as \"Jump\" (InputActions::WasPressed). Add one, and bind it to a key and a gamepad button.");
		for (size_t i = 0; i < actions.size(); ++i)
		{
			ImGui::PushID((int)i);
			DrawAction(actions, i);
			ImGui::PopID();
		}
		m_OpenAction = None;
		if (m_RemovedAction < actions.size())
			actions.erase(actions.begin() + m_RemovedAction);
		m_RemovedAction = None;
		if (ImGui::Button(ICON_FA_CIRCLE_PLUS " Action"))
		{
			actions.push_back({ MakeUniqueName(actions) });
			m_OpenAction = actions.size() - 1;
		}
		DrawListenPopup(actions);

		if (actions != InputActions::GetActions())
		{
			InputActions::SetActions(std::move(actions));
			m_NeedsSave = true;
		}
	}
	ImGui::EndChild();

	if (m_NeedsSave && !ImGui::IsAnyItemActive())
	{
		InputActions::Save(); // On failure it is logged, so shown as a toast.
		m_NeedsSave = false;
	}
	ImGui::End();
}

void RSE::InputWindow::DrawToolbar()
{
	if (ImGui::Button(ICON_FA_ROTATE_RIGHT " Reload"))
		InputActions::Load();
	ImGui::SetItemTooltip("Read %s again, after changing it outside the editor.", InputActions::GetFilePath().c_str());

	Input* pInput = Input::Get().get();
	ImGui::SameLine();
	ImGui::AlignTextToFramePadding();
	const std::vector<std::string>& gamepads = pInput->GetGamepadNames();
	if (gamepads.empty())
		ImGui::TextDisabled(ICON_FA_GAMEPAD " No gamepad");
	else
	{
		ImGui::Text(ICON_FA_GAMEPAD " %s", gamepads.size() == 1 ? gamepads[0].c_str() : (std::to_string(gamepads.size()) + " gamepads").c_str());
		if (gamepads.size() > 1 && ImGui::BeginItemTooltip())
		{
			for (const std::string& name : gamepads)
				ImGui::TextUnformatted(name.c_str());
			ImGui::TextDisabled("They act as one.");
			ImGui::EndTooltip();
		}
	}

	if (!InputActions::GetLoadError().empty())
		return;
	ImGui::SameLine();
	ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.f);
	float deadZone = pInput->GetStickDeadZone();
	if (ImGui::SliderFloat("Stick dead zone", &deadZone, 0.f, 0.9f, "%.2f", ImGuiSliderFlags_AlwaysClamp))
	{
		pInput->SetStickDeadZone(deadZone);
		m_NeedsSave = true;
	}
	ImGui::SetItemTooltip("How far a stick is pushed before it counts.");
}

void RSE::InputWindow::DrawAction(std::vector<InputAction>& actions, size_t index)
{
	InputAction& action = actions[index];
	if (m_OpenAction == index)
	{
		ImGui::SetNextItemOpen(true);
		ImGui::SetScrollHereY(1.f);
	}

	bool keep = true;
	const bool isDown = InputActions::IsDown(action.name);
	if (isDown)
		ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.45f, 1.f, 0.5f, 1.f));
	const glm::vec2 value = InputActions::GetAxis2D(action.name);
	std::string label = action.name;
	if (action.type == InputActionType::Axis2D)
		label += std::format("   ({:.2f}, {:.2f})", value.x, value.y);
	else if (action.type == InputActionType::Axis)
		label += std::format("   ({:.2f})", value.x);
	else if (isDown)
		label += "   (down)";
	const bool isOpen = ImGui::CollapsingHeader((label + "###Action").c_str(), &keep, ImGuiTreeNodeFlags_DefaultOpen);
	if (isDown)
		ImGui::PopStyleColor();
	if (!keep)
		m_RemovedAction = index;
	if (!isOpen)
		return;

	ImGui::Indent();
	DrawName(actions, index);
	ImGui::SameLine();
	ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.f);
	if (ImGui::BeginCombo("##Type", GetTypeText(action.type)))
	{
		for (InputActionType type : { InputActionType::Button, InputActionType::Axis, InputActionType::Axis2D })
			if (ImGui::Selectable(GetTypeText(type), type == action.type))
				action.type = type;
		ImGui::EndCombo();
	}
	ImGui::SetItemTooltip("Button: pressed or not.\nAxis: -1 to 1, such as throttle.\n2D axis: a direction, such as where to walk.");
	DrawBindings(action, index);
	ImGui::Unindent();
	ImGui::Spacing();
}

void RSE::InputWindow::DrawName(std::vector<InputAction>& actions, size_t index)
{
	// The name is used once it is written: each letter on the way would be another action for the game.
	InputAction& action = actions[index];
	std::string name = m_RenamedAction == index ? m_NewName : action.name;
	ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.f);
	if (Widgets::InputString("##Name", name))
	{
		m_RenamedAction = index;
		m_NewName = name;
	}
	ImGui::SetItemTooltip("The name the game's code uses.");
	if (m_RenamedAction != index || !ImGui::IsItemDeactivated())
		return;
	m_RenamedAction = None;
	if (m_NewName == action.name || !ImGui::IsItemDeactivatedAfterEdit())
		return;
	if (m_NewName.empty() || std::any_of(actions.begin(), actions.end(), [&](const InputAction& other) { return other.name == m_NewName; }))
		ImGui::InsertNotification({ ImGuiToastType_Warning, "{}", m_NewName.empty() ? "An action needs a name." : "There is already an action with that name." });
	else
		action.name = m_NewName;
}

void RSE::InputWindow::DrawBindings(InputAction& action, size_t actionIndex)
{
	const bool is2D = action.type == InputActionType::Axis2D;
	if (!action.bindings.empty() && ImGui::BeginTable("Bindings", 4, ImGuiTableFlags_SizingFixedFit))
	{
		ImGui::TableSetupColumn("Input", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableSetupColumn("Direction", 0, ImGui::GetFontSize() * 6.f);
		ImGui::TableSetupColumn("Scale", 0, ImGui::GetFontSize() * 6.f);
		ImGui::TableSetupColumn("Remove");
		size_t removed = None;
		for (size_t i = 0; i < action.bindings.size(); ++i)
		{
			InputBinding& binding = action.bindings[i];
			ImGui::PushID((int)i);
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			const bool fits = InputAction::Fits(action.type, binding.source);
			ImGui::SetNextItemWidth(-(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x * 2.f));
			if (!fits)
				ImGui::PushStyleColor(ImGuiCol_Text, s_ErrorColor);
			DrawSourceCombo(binding.source, action.type, m_SourceFilter);
			if (!fits)
			{
				ImGui::PopStyleColor();
				ImGui::SetItemTooltip("It has two directions, so it only works for a 2D axis.");
			}
			ImGui::SameLine();
			if (ImGui::Button(ICON_FA_KEYBOARD))
				Listen(actionIndex, i);
			ImGui::SetItemTooltip("Choose by pressing it.");

			ImGui::TableNextColumn();
			if (is2D && !binding.source.Is2D())
			{
				ImGui::SetNextItemWidth(-FLT_MIN);
				if (ImGui::BeginCombo("##Direction", ToString(binding.direction)))
				{
					for (InputDirection direction : { InputDirection::Right, InputDirection::Left, InputDirection::Up, InputDirection::Down })
						if (ImGui::Selectable(ToString(direction), direction == binding.direction))
							binding.direction = direction;
					ImGui::EndCombo();
				}
			}
			ImGui::TableNextColumn();
			ImGui::SetNextItemWidth(-FLT_MIN);
			ImGui::DragFloat("##Scale", &binding.scale, 0.01f, 0.f, 0.f, "x %.2f");
			ImGui::SetItemTooltip("-1: the other way around. For the mouse: how sensitive it is.");
			ImGui::TableNextColumn();
			if (ImGui::Button(ICON_FA_XMARK))
				removed = i;
			ImGui::PopID();
		}
		ImGui::EndTable();
		if (removed != None)
			action.bindings.erase(action.bindings.begin() + removed);
	}

	if (ImGui::Button(ICON_FA_KEYBOARD " Press to Bind"))
		Listen(actionIndex, action.bindings.size());
	ImGui::SetItemTooltip("Add a binding by pressing a key or a button, or by moving a stick.");
	ImGui::SameLine();
	if (ImGui::Button(ICON_FA_CIRCLE_PLUS " Binding"))
	{
		if (is2D)
			ImGui::OpenPopup("AddBinding");
		else
			action.bindings.push_back({});
	}
	DrawAddBindingMenu(action, actionIndex);
}

void RSE::InputWindow::DrawAddBindingMenu(InputAction& action, size_t /*actionIndex*/)
{
	if (!ImGui::BeginPopup("AddBinding"))
		return;
	const auto addFour = [&](InputSource right, InputSource left, InputSource up, InputSource down)
		{
			action.bindings.push_back({ up, InputDirection::Up });
			action.bindings.push_back({ left, InputDirection::Left });
			action.bindings.push_back({ down, InputDirection::Down });
			action.bindings.push_back({ right, InputDirection::Right });
		};
	if (ImGui::MenuItem("One Input"))
		action.bindings.push_back({});
	ImGui::Separator();
	if (ImGui::MenuItem("W, A, S and D"))
		addFour(Key::D, Key::A, Key::W, Key::S);
	if (ImGui::MenuItem("Arrow Keys"))
		addFour(Key::RIGHT, Key::LEFT, Key::UP, Key::DOWN);
	if (ImGui::MenuItem("Dpad"))
		addFour(GamepadButton::DpadRight, GamepadButton::DpadLeft, GamepadButton::DpadUp, GamepadButton::DpadDown);
	if (ImGui::MenuItem("Left Stick"))
		action.bindings.push_back({ GamepadStick::Left });
	if (ImGui::MenuItem("Right Stick"))
		action.bindings.push_back({ GamepadStick::Right });
	if (ImGui::MenuItem("Mouse Movement"))
		action.bindings.push_back({ InputSource::MouseMove() });
	ImGui::EndPopup();
}

void RSE::InputWindow::Listen(size_t actionIndex, size_t bindingIndex)
{
	m_ListenAction = actionIndex;
	m_ListenBinding = bindingIndex;
	m_OpenListenPopup = true;
}

void RSE::InputWindow::DrawListenPopup(std::vector<InputAction>& actions)
{
	Input* pInput = Input::Get().get();
	if (m_OpenListenPopup)
	{
		m_OpenListenPopup = false;
		ImGui::OpenPopup(s_ListenPopup);
		pInput->StartListening();
	}
	ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	if (!ImGui::BeginPopupModal(s_ListenPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
	{
		if (m_ListenAction != None)
			pInput->StopListening();
		m_ListenAction = None;
		return;
	}
	if (m_ListenAction >= actions.size())
	{
		pInput->StopListening();
		ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
		return;
	}

	InputAction& action = actions[m_ListenAction];
	ImGui::Text("Press a key, a mouse button or a gamepad button for '%s',", action.name.c_str());
	ImGui::TextUnformatted("turn the wheel, or push a stick or a trigger.");
	ImGui::TextDisabled("Escape cancels.");
	if (const std::optional<Input::Heard> heard = pInput->GetHeard())
	{
		if (heard->source != InputSource(Key::ESCAPE))
		{
			InputBinding binding;
			if (m_ListenBinding < action.bindings.size())
				binding = action.bindings[m_ListenBinding];
			binding.source = heard->source;
			binding.scale = heard->direction;
			// A direction is asked for, so the whole stick is meant.
			if (action.type == InputActionType::Axis2D && heard->source.kind == InputSource::Kind::GamepadAxis && heard->source.code < (int32)GamepadAxis::LeftTrigger)
			{
				binding.source = heard->source.code < (int32)GamepadAxis::RightStickX ? GamepadStick::Left : GamepadStick::Right;
				binding.scale = 1.f;
			}
			if (m_ListenBinding < action.bindings.size())
				action.bindings[m_ListenBinding] = binding;
			else
				action.bindings.push_back(binding);
		}
		pInput->StopListening();
		m_ListenAction = None;
		ImGui::CloseCurrentPopup();
	}
	ImGui::EndPopup();
}
