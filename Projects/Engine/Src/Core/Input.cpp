#include "PreCompiled.h"
#include "Input.h"

#include "Core/Display.h"

#include "GUI/ImGuiAdapter.h"
#include "Render/ImGuiRenderer.h"
#include "Core/LaunchArguments.h"

using namespace RS;

namespace
{
    // -logInput: log every input event and where it went. Read once, the arguments do not change at runtime.
    bool IsInputLogEnabled()
    {
        static const bool s_Enabled = LaunchArguments::Contains(LaunchParams::logInput);
        return s_Enabled;
    }

    bool IsCursorLogEnabled()
    {
        static const bool s_Enabled = IsInputLogEnabled() && LaunchArguments::Contains(LaunchParams::logInputCursor);
        return s_Enabled;
    }

    const char* ActionToStr(int action)
    {
        switch (action)
        {
        case GLFW_PRESS: return "PRESS";
        case GLFW_RELEASE: return "RELEASE";
        case GLFW_REPEAT: return "REPEAT";
        default: return "?";
        }
    }

    std::string ModsToStr(int mods)
    {
        std::string result;
        auto add = [&](int flag, const char* pName)
        {
            if ((mods & flag) == 0)
                return;
            if (!result.empty())
                result += "+";
            result += pName;
        };
        add(GLFW_MOD_SHIFT, "Shift");
        add(GLFW_MOD_CONTROL, "Ctrl");
        add(GLFW_MOD_ALT, "Alt");
        add(GLFW_MOD_SUPER, "Super");
        add(GLFW_MOD_CAPS_LOCK, "CapsLock");
        add(GLFW_MOD_NUM_LOCK, "NumLock");
        return result.empty() ? "-" : result;
    }

    const char* MouseButtonToStr(int button)
    {
        return (button >= 0 && button < 3) ? MB_Strings[button] : "OTHER";
    }
}

/*
 TODO:
    Make a layer system for inputs. And use that to pass input to the next layer or to block it.
    This should be used instead of the Input::Get()->ShouldAlwaysListenToKey(...) and !ImGuiRenderer::Get()->WantKeyInput()
*/

std::string RS::Input::ModFlagsToString(Input::ModFlags mods)
{
    std::string result;

    uint32 index = 0;
    while (Utils::ForwardBitScan(mods, index))
    {
        RS_ASSERT(index < 7, "Index out of bounds");

        Utils::ClearBit(mods, index);
        result += s_ModFlagStrings[index] + std::string(mods > 0 ? " + " : "");
    }

    return result;
}

std::shared_ptr<Input> Input::Get()
{
    static std::shared_ptr<Input> s_Input = std::make_shared<Input>();
    return s_Input;
}

void Input::Init()
{
    GLFWwindow* wnd = static_cast<GLFWwindow*>(Display::Get()->GetGLFWWindow());
    glfwSetKeyCallback(wnd, Input::KeyCallback);
    glfwSetCursorPosCallback(wnd, Input::CursorPositionCallback);
    glfwSetMouseButtonCallback(wnd, Input::MouseButtonCallback);
    glfwSetScrollCallback(wnd, Input::MouseScrollCallback);
}

void Input::PreUpdate()
{
    s_MouseDelta = IsExclusivelyCaptured() ? glm::vec2(0.f) : s_MousePos - s_MousePosPre;
    if (glm::length(s_MouseDelta) > 2.f) // Not when the table shakes.
        s_LastDevice = Device::KeyboardAndMouse;
    UpdateGamepads();
}

void Input::PostUpdate(float dt)
{
    for (auto& key : s_KeyMap)
        UpdateKeyInfo(key.second, dt);
    for (auto& mb : s_MBMap)
        UpdateKeyInfo(mb.second, dt);
    for (KeyInfo& button : s_GamepadButtons)
        UpdateKeyInfo(button, dt);

    s_MousePosPre = s_MousePos;
    s_ScrollDelta = glm::vec2(0.f);
    ++s_FrameCount;
}

bool Input::IsKeyPressed(const Key& key, ModFlags mods) const
{
    KeyInfo& keyInfo = GetKeyInfo(key);
    return InternalIsKeyPressed(keyInfo, mods);
}

bool Input::IsKeyClicked(const Key& key, ActiveState activeState, ModFlags mods) const
{
    KeyInfo& keyInfo = GetKeyInfo(key);
    return InternalIsKeyClicked(keyInfo, activeState, mods);
}

bool Input::WasKeyClickedOrHeld(const Key& key, std::function<void(void)> onClicked, std::function<void(void)> onHeld, float timePeriod, ModFlags mods)
{
    KeyInfo& keyInfo = GetKeyInfo(key);
    return InternalWasKeyClickedOrHeld(keyInfo, onClicked, onHeld, timePeriod, mods);
}

KeyState Input::GetKeyState(const Key& key) const
{
    KeyInfo& keyInfo = GetKeyInfo(key);
    return keyInfo.State;
}

float Input::GetKeyTime(const Key& key) const
{
    KeyInfo& keyInfo = GetKeyInfo(key);
    return keyInfo.TimeHeld;
}

Input::ModFlags Input::GetKeyMods(const Key& key) const
{
    KeyInfo& keyInfo = GetKeyInfo(key);
    return keyInfo.Mods;
}

glm::vec2 Input::GetCursorDelta()
{
    return s_MouseDelta;
}

glm::vec2 Input::GetScrollDelta()
{
    return s_ScrollDelta;
}

glm::vec2 Input::GetMousePos() const
{
    return s_MousePos;
}

bool Input::IsMBPressed(const MB& button, ModFlags mods) const
{
    KeyInfo& keyInfo = GetKeyInfo(button);
    return InternalIsKeyPressed(keyInfo, mods);
}

bool Input::IsMBClicked(const MB& button, ActiveState activeState, ModFlags mods) const
{
    KeyInfo& keyInfo = GetKeyInfo(button);
    return InternalIsKeyClicked(keyInfo, activeState, mods);
}

bool Input::WasMBClickedOrHeld(const MB& button, std::function<void(void)> onClicked, std::function<void(void)> onHeld, float timePeriod, ModFlags mods)
{
    KeyInfo& keyInfo = GetKeyInfo(button);
    return InternalWasKeyClickedOrHeld(keyInfo, onClicked, onHeld, timePeriod, mods);
}

KeyState Input::GetMBState(const MB& button) const
{
    KeyInfo& keyInfo = GetKeyInfo(button);
    return keyInfo.State;
}

float Input::GetMBTime(const MB& button) const
{
    KeyInfo& keyInfo = GetKeyInfo(button);
    return keyInfo.TimeHeld;
}

Input::ModFlags Input::GetMBMods(const MB& button) const
{
    KeyInfo& keyInfo = GetKeyInfo(button);
    return keyInfo.Mods;
}

void RS::Input::AlwaysListenToKey(const Key& key)
{
    s_AllwaysListenedKeys.push_back(key);
}

bool RS::Input::ShouldAlwaysListenToKey(const Key& key)
{
    auto it = std::find(s_AllwaysListenedKeys.begin(), s_AllwaysListenedKeys.end(), key);
    return it != s_AllwaysListenedKeys.end();
}

bool Input::BeginExclusiveCapture(const char* pOwner)
{
    const std::string owner = pOwner ? pOwner : "";
    if (owner.empty())
    {
        RS_LOG_WARNING("Input::BeginExclusiveCapture: the owner name must not be empty.");
        return false;
    }
    if (!s_CaptureOwner.empty())
    {
        if (s_CaptureOwner != owner)
            RS_LOG_WARNING("Input::BeginExclusiveCapture: '{}' cannot capture the input, '{}' already has it.", owner, s_CaptureOwner);
        return s_CaptureOwner == owner;
    }

    s_CaptureOwner = owner;
    if (IsInputLogEnabled())
        RS_LOG_INFO("[Input] Exclusive capture begins, owner '{}'", owner);

    // Release everything the game sees as held, so nothing gets stuck (W walking forever).

    for (auto& [key, info] : s_KeyMap)
    {
        if (std::find(s_KeysAllowedDuringCapture.begin(), s_KeysAllowedDuringCapture.end(), key) == s_KeysAllowedDuringCapture.end())
            ReleaseHeldKey(info);
    }
    for (auto& [button, info] : s_MBMap)
        ReleaseHeldKey(info);

    // Freeze the mouse for the game. s_RealMousePos keeps tracking the cursor.
    s_MousePosPre = s_MousePos;
    s_MouseDelta = glm::vec2(0.f);
    s_ScrollDelta = glm::vec2(0.f);

    s_RelockMouseAfterCapture = s_MouseLocked;
    if (s_MouseLocked)
        UnlockMouse();
    return true;
}

void Input::EndExclusiveCapture(const char* pOwner)
{
    const std::string owner = pOwner ? pOwner : "";
    if (s_CaptureOwner.empty())
        return;
    if (s_CaptureOwner != owner)
    {
        RS_LOG_WARNING("Input::EndExclusiveCapture: '{}' cannot end the capture of '{}'.", owner, s_CaptureOwner);
        return;
    }
    s_CaptureOwner.clear();
    if (IsInputLogEnabled())
        RS_LOG_INFO("[Input] Exclusive capture ends, owner '{}'", owner);

    // Every key starts as released. A key still held becomes pressed again on its next press.
    for (auto& [key, info] : s_KeyMap)
    {
        info.State = KeyState::RELEASED;
        info.TimeHeld = 0.f;
    }
    for (auto& [button, info] : s_MBMap)
    {
        info.State = KeyState::RELEASED;
        info.TimeHeld = 0.f;
    }

    // Continue from where the cursor really is, without a jump in the delta.
    s_MousePos = s_RealMousePos;
    s_MousePosPre = s_RealMousePos;
    s_MouseDelta = glm::vec2(0.f);
    s_ScrollDelta = glm::vec2(0.f);

    if (s_RelockMouseAfterCapture)
        LockMouse();
    s_RelockMouseAfterCapture = false;
}

bool Input::IsExclusivelyCaptured() const
{
    return !s_CaptureOwner.empty();
}

void Input::AllowDuringCapture(const Key& key)
{
    if (std::find(s_KeysAllowedDuringCapture.begin(), s_KeysAllowedDuringCapture.end(), key) == s_KeysAllowedDuringCapture.end())
        s_KeysAllowedDuringCapture.push_back(key);
}

void Input::SetRoute(Route route)
{
    if (route == s_Route)
        return;
    const bool fromUI = s_Route == Route::UI;
    s_Route = route;
    if (route == Route::UI)
    {
        // Release what the game sees as held, so nothing gets stuck (W walking forever).
        for (auto& [key, info] : s_KeyMap)
            ReleaseHeldKey(info);
        for (auto& [button, info] : s_MBMap)
            ReleaseHeldKey(info);
        s_MousePosPre = s_MousePos;
        s_MouseDelta = glm::vec2(0.f);
        s_ScrollDelta = glm::vec2(0.f);
    }
    else if (fromUI && s_CaptureOwner.empty())
    {
        // Continue from where the cursor really is, without a jump in the delta.
        s_MousePos = s_MousePosPre = s_RealMousePos;
        s_MouseDelta = glm::vec2(0.f);
    }
}

void Input::SetView(const glm::vec2& min, const glm::vec2& size)
{
    s_ViewMin = min;
    s_ViewSize = size;
}

glm::vec2 Input::GetViewSize() const
{
    if (s_ViewSize.x > 0.f && s_ViewSize.y > 0.f)
        return s_ViewSize;
    const glm::vec2 windowSize((float)Display::Get()->GetWidth(), (float)Display::Get()->GetHeight());
    return glm::max(windowSize, glm::vec2(1.f));
}

glm::vec2 Input::GetMousePosInView() const
{
    const bool hasView = s_ViewSize.x > 0.f && s_ViewSize.y > 0.f;
    return (s_MousePos - (hasView ? s_ViewMin : glm::vec2(0.f))) / GetViewSize();
}

bool Input::IsBlockedByUI(bool atCursor)
{
    switch (s_Route)
    {
    case Route::UI:
        return true;
    case Route::Game:
    {
        if (!atCursor || s_MouseLocked || s_ViewSize.x <= 0.f || s_ViewSize.y <= 0.f)
            return false;
        const glm::vec2 inView = s_RealMousePos - s_ViewMin;
        return inView.x < 0.f || inView.y < 0.f || inView.x >= s_ViewSize.x || inView.y >= s_ViewSize.y;
    }
    default:
        return ImGuiRenderer::Get()->WantKeyInput();
    }
}

glm::vec2 Input::ApplyStickDeadZone(const glm::vec2& stick, float deadZone)
{
    // Round, so that a diagonal push is not pulled to an axis. Few sticks reach 1 in every direction.
    constexpr float outer = 0.95f;
    const float length = glm::length(stick);
    if (length <= deadZone || length <= 0.f)
        return glm::vec2(0.f);
    return stick / length * std::min((length - deadZone) / (outer - deadZone), 1.f);
}

void Input::UpdateGamepads()
{
    constexpr float triggerDeadZone = 0.05f;
    constexpr float heardAt = 0.6f;

    GamepadState state; // Of all of them.
    std::vector<std::string> names;
    const auto add = [&](const GamepadState& gamepad)
    {
        for (size_t i = 0; i < state.buttons.size(); ++i)
            state.buttons[i] = state.buttons[i] || gamepad.buttons[i];
        for (size_t x : { (size_t)GamepadAxis::LeftStickX, (size_t)GamepadAxis::RightStickX })
        {
            const glm::vec2 stick = ApplyStickDeadZone(glm::vec2(gamepad.axes[x], gamepad.axes[x + 1]), s_StickDeadZone);
            if (glm::length(stick) > glm::length(glm::vec2(state.axes[x], state.axes[x + 1])))
            {
                state.axes[x] = stick.x;
                state.axes[x + 1] = stick.y;
            }
        }
        for (size_t i : { (size_t)GamepadAxis::LeftTrigger, (size_t)GamepadAxis::RightTrigger })
            state.axes[i] = std::max(state.axes[i], gamepad.axes[i] <= triggerDeadZone ? 0.f : std::min(gamepad.axes[i], 1.f));
    };

    if (Display::Get()->GetGLFWWindow())
    {
        // GLFW reads gamepads also while another window has the focus.
        const bool hasFocus = Display::Get()->HasFocus();
        for (int id = GLFW_JOYSTICK_1; id <= GLFW_JOYSTICK_LAST; ++id)
        {
            GLFWgamepadstate raw;
            if (!glfwGetGamepadState(id, &raw))
                continue;
            const char* pName = glfwGetGamepadName(id);
            names.push_back(pName ? pName : "Gamepad");
            if (!hasFocus)
                continue;
            GamepadState gamepad;
            for (size_t i = 0; i < gamepad.buttons.size(); ++i)
                gamepad.buttons[i] = raw.buttons[i] == GLFW_PRESS;
            for (size_t i = 0; i < gamepad.axes.size(); ++i)
                gamepad.axes[i] = raw.axes[i];
            // Down is positive, and a trigger goes from -1 to 1.
            gamepad.axes[(size_t)GamepadAxis::LeftStickY] *= -1.f;
            gamepad.axes[(size_t)GamepadAxis::RightStickY] *= -1.f;
            for (size_t i : { (size_t)GamepadAxis::LeftTrigger, (size_t)GamepadAxis::RightTrigger })
                gamepad.axes[i] = gamepad.axes[i] * 0.5f + 0.5f;
            add(gamepad);
        }
    }
    if (s_SimulatedGamepad)
    {
        names.push_back("Simulated Gamepad");
        add(*s_SimulatedGamepad);
    }

    if (names != s_GamepadNames)
    {
        for (const std::string& name : names)
        {
            if (std::count(names.begin(), names.end(), name) > std::count(s_GamepadNames.begin(), s_GamepadNames.end(), name))
                RS_LOG_INFO("Gamepad connected: {}", name);
        }
        for (const std::string& name : s_GamepadNames)
        {
            if (std::count(s_GamepadNames.begin(), s_GamepadNames.end(), name) > std::count(names.begin(), names.end(), name))
                RS_LOG_INFO("Gamepad disconnected: {}", name);
        }
        s_GamepadNames = std::move(names);
    }

    if (s_IsListening)
    {
        for (size_t i = 0; i < state.buttons.size(); ++i)
        {
            if (state.buttons[i] && !s_GamepadPre.buttons[i])
                Hear((GamepadButton)i, 1.f);
        }
        // The axis that was pushed most, if one went past the limit.
        size_t axis = 0;
        for (size_t i = 1; i < state.axes.size(); ++i)
        {
            if (std::abs(state.axes[i]) > std::abs(state.axes[axis]))
                axis = i;
        }
        if (std::abs(state.axes[axis]) >= heardAt && std::abs(s_GamepadPre.axes[axis]) < heardAt)
            Hear((GamepadAxis)axis, state.axes[axis] < 0.f ? -1.f : 1.f);
    }
    s_GamepadPre = state;

    const bool isBlocked = !s_CaptureOwner.empty() || s_Route == Route::UI || s_IsListening;
    bool isUsed = false;
    for (size_t i = 0; i < state.buttons.size(); ++i)
    {
        s_GamepadIgnored[i] = state.buttons[i] && (s_GamepadIgnored[i] || isBlocked);
        const bool isDown = state.buttons[i] && !s_GamepadIgnored[i];
        KeyInfo& info = s_GamepadButtons[i];
        const bool wasDown = InternalIsKeyPressed(info, ModFlag::IGNORED);
        if (isDown && !wasDown)
        {
            PressKey(info);
            isUsed = true;
        }
        else if (!isDown && wasDown)
            info.State = KeyState::FIRST_RELEASED;
    }
    s_GamepadAxes = isBlocked ? decltype(s_GamepadAxes){} : state.axes;
    for (float value : s_GamepadAxes)
        isUsed |= std::abs(value) > 0.3f;
    if (isUsed)
        s_LastDevice = Device::Gamepad;
}

Input::SourceState Input::GetSourceState(const InputSource& source) const
{
    const auto fromKey = [this](const KeyInfo& info)
    {
        return SourceState{ glm::vec2(InternalIsKeyPressed(info, ModFlag::IGNORED) ? 1.f : 0.f, 0.f), info.WentDown };
    };
    switch (source.kind)
    {
    case InputSource::Kind::Key:            return fromKey(GetKeyInfo((Key)source.code));
    case InputSource::Kind::MouseButton:    return fromKey(GetKeyInfo((MB)source.code));
    case InputSource::Kind::MouseMove:      return { glm::vec2(s_MouseDelta.x, -s_MouseDelta.y) };
    case InputSource::Kind::MouseWheel:     return { glm::vec2(s_ScrollDelta.y, 0.f) };
    case InputSource::Kind::GamepadButton:  return fromKey(s_GamepadButtons[source.code]);
    case InputSource::Kind::GamepadAxis:    return { glm::vec2(s_GamepadAxes[source.code], 0.f) };
    case InputSource::Kind::GamepadStick:   return { glm::vec2(s_GamepadAxes[source.code * 2], s_GamepadAxes[source.code * 2 + 1]) };
    default:                                return {};
    }
}

void Input::StartListening()
{
    s_IsListening = true;
    s_Heard.reset();
}

void Input::StopListening()
{
    s_IsListening = false;
    s_Heard.reset();
}

void Input::Hear(const InputSource& source, float direction)
{
    if (!s_Heard)
        s_Heard = Heard{ source, direction };
}

bool Input::Listen(const InputSource& source, int action)
{
    if (action == GLFW_RELEASE)
        return std::erase(s_SwallowRelease, source) > 0;
    if (!s_IsListening || action != GLFW_PRESS)
        return false;
    Hear(source, 1.f);
    if (std::find(s_SwallowRelease.begin(), s_SwallowRelease.end(), source) == s_SwallowRelease.end())
        s_SwallowRelease.push_back(source);
    return true;
}

void Input::CenterMouse() const
{
    if (IsExclusivelyCaptured())
        return; // The game does not own the cursor right now.
    GLFWwindow* wnd = static_cast<GLFWwindow*>(Display::Get()->GetGLFWWindow());
    s_MouseDelta = s_MousePos - s_MousePosPre;
    s_MousePos.x = (float)Display::Get()->GetWidth() * 0.5f;
    s_MousePos.y = (float)Display::Get()->GetHeight() * 0.5f;
    s_RealMousePos = s_MousePos;
    if (wnd)
        glfwSetCursorPos(wnd, (double)s_MousePos.x, (double)s_MousePos.y);
}

void Input::LockMouse() const
{
    if (IsExclusivelyCaptured())
    {
        // Lock it when the capture ends instead.
        s_RelockMouseAfterCapture = true;
        return;
    }

    ImGuiAdapter::DisableInput();

    GLFWwindow* wnd = static_cast<GLFWwindow*>(Display::Get()->GetGLFWWindow());
    if (wnd)
        glfwSetInputMode(wnd, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
    s_MouseLocked = true;
    s_MousePosPre = s_MousePos;
    s_MouseDelta.x = 0.0f;
    s_MouseDelta.y = 0.0f;
}

void Input::UnlockMouse() const
{
    ImGuiAdapter::EnableInput();

    GLFWwindow* wnd = static_cast<GLFWwindow*>(Display::Get()->GetGLFWWindow());
    if (wnd)
        glfwSetInputMode(wnd, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    s_MouseLocked = false;
    if (IsExclusivelyCaptured())
        s_RelockMouseAfterCapture = false; // The game asked for an unlocked mouse.
    s_MousePosPre = s_MousePos;
    s_MouseDelta.x = 0.0f;
    s_MouseDelta.y = 0.0f;
}

void Input::SimulateKeyEvent(Key key, int action, int mods)
{
    KeyCallback(nullptr, (int)key, 0, action, mods);
}

void Input::SimulateMouseButtonEvent(MB button, int action, int mods)
{
    MouseButtonCallback(nullptr, (int)button, action, mods);
}

void Input::SimulateCursorPos(float x, float y)
{
    CursorPositionCallback(nullptr, (double)x, (double)y);
}

void Input::SimulateScroll(float x, float y)
{
    MouseScrollCallback(nullptr, (double)x, (double)y);
}

void Input::ResetState()
{
    s_KeyMap.clear();
    s_MBMap.clear();
    s_MousePos = s_MousePosPre = s_MouseDelta = s_ScrollDelta = s_RealMousePos = glm::vec2(0.f);
    s_GamepadButtons = {};
    s_GamepadAxes = {};
    s_GamepadIgnored = {};
    s_GamepadPre = {};
    s_GamepadNames.clear();
    s_SimulatedGamepad.reset();
    s_LastDevice = Device::KeyboardAndMouse;
    s_IsListening = false;
    s_Heard.reset();
    s_SwallowRelease.clear();
    s_Route = Route::Automatic;
    s_ViewMin = s_ViewSize = glm::vec2(0.f);
}

std::string Input::KeyStateToStr(KeyState state)
{
    std::string str;
    switch (state)
    {
    case KeyState::RELEASED:
        str = "RELEASED";
        break;
    case KeyState::FIRST_RELEASED:
        str = "FIRST_RELEASED";
        break;
    case KeyState::PRESSED:
        str = "PRESSED";
        break;
    case KeyState::FIRST_PRESSED:
        str = "FIRST_PRESSED";
        break;
    default:
        str = "UNKNOWN_STATE";
        break;
    }
    return str;
}

bool Input::InternalIsKeyPressed(const KeyInfo& keyInfo, ModFlags mods) const
{
    bool pressed = keyInfo.State == KeyState::FIRST_PRESSED || keyInfo.State == KeyState::PRESSED;
    if (mods != ModFlag::IGNORED)
        pressed = pressed && ((keyInfo.Mods & mods) != 0 || keyInfo.Mods == mods);
    return pressed;
}

bool Input::InternalIsKeyClicked(const KeyInfo& keyInfo, ActiveState activeState, ModFlags mods) const
{
    bool pressed = activeState == ActiveState::FALLING_EDGE ? keyInfo.State == KeyState::FIRST_RELEASED : keyInfo.WentDown;
    if (mods != ModFlag::IGNORED)
        pressed = pressed && ((keyInfo.Mods & mods) != 0 || keyInfo.Mods == mods);
    return pressed;
}

bool Input::InternalWasKeyClickedOrHeld(const KeyInfo& keyInfo, std::function<void(void)> onClicked, std::function<void(void)> onHeld, float timePeriod, ModFlags mods)
{
    float timeHeld = keyInfo.TimeHeld;
    if (InternalIsKeyClicked(keyInfo, ActiveState::FALLING_EDGE, mods))
    {
        // Count as a click if the time it was held was less than timePeriod (in seconds).
        if (timeHeld <= timePeriod)
            onClicked();
        else
            onHeld();
        return true;
    }
    return false;
}

Input::KeyInfo& Input::GetKeyInfo(const Key& key) const
{
    return s_KeyMap[key];
}

Input::KeyInfo& Input::GetKeyInfo(const MB& button) const
{
    return s_MBMap[button];
}

void Input::PressKey(KeyInfo& keyInfo)
{
    keyInfo.State = KeyState::FIRST_PRESSED;
    keyInfo.WentDown = true;
}

void Input::ReleaseHeldKey(KeyInfo& keyInfo)
{
    if (keyInfo.State == KeyState::PRESSED || keyInfo.State == KeyState::FIRST_PRESSED)
        keyInfo.State = KeyState::FIRST_RELEASED;
    keyInfo.WentDown = false;
}

void Input::UpdateKeyInfo(KeyInfo& keyInfo, float dt)
{
    keyInfo.WentDown = false;
    if (keyInfo.State == KeyState::FIRST_PRESSED)
        keyInfo.State = KeyState::PRESSED;

    if (keyInfo.State == KeyState::FIRST_RELEASED)
        keyInfo.State = KeyState::RELEASED;

    if (keyInfo.State == KeyState::PRESSED)
        keyInfo.TimeHeld += dt;
    else
        keyInfo.TimeHeld = 0.f;
}

void Input::KeyCallback(GLFWwindow* wnd, int key, int scancode, int action, int mods)
{
    //ImGui::InsertNotification({ ImGuiToastType_Info, "Called Key {}", key });
    Key rsKey = (Key)key;
    RS_UNREFERENCED_VARIABLE(wnd);
    RS_UNREFERENCED_VARIABLE(scancode);
    RS_UNREFERENCED_VARIABLE(mods);
    if (Listen(rsKey, action))
        return;

    // During an exclusive capture only the allowed keys reach the game. ImGui got the event before this callback.
    if (!s_CaptureOwner.empty())
    {
        if (std::find(s_KeysAllowedDuringCapture.begin(), s_KeysAllowedDuringCapture.end(), rsKey) == s_KeysAllowedDuringCapture.end())
        {
            if (IsInputLogEnabled())
                RS_LOG_INFO("[Input] Key {} ({}) {} mods={}{} -> blocked, captured by '{}'", ToString(rsKey, false), key, ActionToStr(action), ModsToStr(mods), wnd ? "" : " (simulated)", s_CaptureOwner);
            return;
        }
        if (IsInputLogEnabled())
            RS_LOG_INFO("[Input] Key {} ({}) {} mods={}{} -> game, allowed during capture by '{}'", ToString(rsKey, false), key, ActionToStr(action), ModsToStr(mods), wnd ? "" : " (simulated)", s_CaptureOwner);
        if (action == GLFW_PRESS)
            PressKey(s_KeyMap[rsKey]);
        if (action == GLFW_RELEASE)
            s_KeyMap[rsKey].State = KeyState::FIRST_RELEASED;
        s_KeyMap[rsKey].Mods = mods;
        return;
    }

    const bool alwaysListen = Input::Get()->ShouldAlwaysListenToKey(rsKey);
    const bool blocked = IsBlockedByUI(false);
    if (IsInputLogEnabled())
    {
        const char* pRoute = !blocked ? "game" : (alwaysListen ? "game, always listened to (the UI has the input)" : "blocked, the UI has the input");
        RS_LOG_INFO("[Input] Key {} ({}) {} mods={}{} -> {}", ToString(rsKey, false), key, ActionToStr(action), ModsToStr(mods), wnd ? "" : " (simulated)", pRoute);
    }

    // The game always hears the release of a key it saw go down, or the key would stay down for it.
    const bool releasesHeldKey = action == GLFW_RELEASE && Input::Get()->InternalIsKeyPressed(s_KeyMap[rsKey], ModFlag::IGNORED);
    if (action == GLFW_RELEASE && s_Route == Route::Game && !releasesHeldKey)
        return; // Pressed while the UI had the input: letting go is not a click.
    if (alwaysListen || !blocked || releasesHeldKey)
    {
        if (action == GLFW_PRESS)
        {
            PressKey(s_KeyMap[rsKey]);
            s_LastDevice = Device::KeyboardAndMouse;
        }
        if (action == GLFW_RELEASE)
            s_KeyMap[rsKey].State = KeyState::FIRST_RELEASED;
        s_KeyMap[rsKey].Mods = mods;
        //ImGui::InsertNotification({ ImGuiToastType_Info, "Listening to key {} with new state {}", key, KeyStateToStr(s_KeyMap[rsKey].State).c_str()});
    }
}

void Input::CursorPositionCallback(GLFWwindow* window, double xpos, double ypos)
{
    RS_UNREFERENCED_VARIABLE(window);
    s_RealMousePos.x = (float)xpos;
    s_RealMousePos.y = (float)ypos;
    if (IsCursorLogEnabled())
        RS_LOG_INFO("[Input] Cursor ({:.1f}, {:.1f}){} -> {}", xpos, ypos, window ? "" : " (simulated)", s_CaptureOwner.empty() ? "game" : "frozen for the game, captured by '" + s_CaptureOwner + "'");
    if (s_CaptureOwner.empty() && s_Route != Route::UI)
        s_MousePos = s_RealMousePos;
}

void Input::MouseButtonCallback(GLFWwindow* window, int button, int action, int mods)
{
    RS_UNREFERENCED_VARIABLE(window);
    RS_UNREFERENCED_VARIABLE(mods);
    if (button <= (int)MB::BUTTON_5 && Listen((MB)button, action))
        return;
    if (IsInputLogEnabled())
    {
        const std::string route = !s_CaptureOwner.empty() ? "blocked, captured by '" + s_CaptureOwner + "'"
            : (IsBlockedByUI(true) ? std::string("blocked, the UI has the input") : std::string("game"));
        RS_LOG_INFO("[Input] Mouse {} ({}) {} mods={} at ({:.1f}, {:.1f}){} -> {}", MouseButtonToStr(button), button, ActionToStr(action), ModsToStr(mods), s_RealMousePos.x, s_RealMousePos.y, window ? "" : " (simulated)", route);
    }
    MB ymButton = (MB)button;
    const bool releasesHeldButton = action == GLFW_RELEASE && Input::Get()->InternalIsKeyPressed(s_MBMap[ymButton], ModFlag::IGNORED);
    if (action == GLFW_RELEASE && s_Route == Route::Game && !releasesHeldButton)
        return;
    if (s_CaptureOwner.empty() && (!IsBlockedByUI(true) || releasesHeldButton))
    {
        if (action == GLFW_PRESS)
        {
            PressKey(s_MBMap[ymButton]);
            s_LastDevice = Device::KeyboardAndMouse;
        }
        if (action == GLFW_RELEASE)
            s_MBMap[ymButton].State = KeyState::FIRST_RELEASED;
        s_MBMap[ymButton].Mods = mods;
    }
}

void Input::MouseScrollCallback(GLFWwindow* window, double xOffset, double yOffset)
{
    RS_UNREFERENCED_VARIABLE(window);
    if (s_IsListening)
    {
        if (yOffset != 0.0)
            Hear(InputSource::MouseWheel(), yOffset < 0.0 ? -1.f : 1.f);
        return;
    }
    if (IsInputLogEnabled())
    {
        const std::string route = !s_CaptureOwner.empty() ? "blocked, captured by '" + s_CaptureOwner + "'"
            : (IsBlockedByUI(true) ? std::string("blocked, the UI has the input") : std::string("game"));
        RS_LOG_INFO("[Input] Scroll ({:.2f}, {:.2f}){} -> {}", xOffset, yOffset, window ? "" : " (simulated)", route);
    }
    if (s_CaptureOwner.empty() && !IsBlockedByUI(true))
    {
        // There can be several in a frame.
        s_ScrollDelta.x += (float)xOffset;
        s_ScrollDelta.y += (float)yOffset;
    }
}
