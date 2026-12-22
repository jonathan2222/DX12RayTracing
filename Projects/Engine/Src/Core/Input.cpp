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
}

void Input::PostUpdate(float dt)
{
    for (auto& key : s_KeyMap)
        UpdateKeyInfo(key.second, dt);
    for (auto& mb : s_MBMap)
        UpdateKeyInfo(mb.second, dt);

    s_MousePosPre = s_MousePos;
    s_ScrollDelta = glm::vec2(0.f);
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
            PressKey(s_KeyMap[rsKey]);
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
            PressKey(s_MBMap[ymButton]);
        if (action == GLFW_RELEASE)
            s_MBMap[ymButton].State = KeyState::FIRST_RELEASED;
        s_MBMap[ymButton].Mods = mods;
    }
}

void Input::MouseScrollCallback(GLFWwindow* window, double xOffset, double yOffset)
{
    RS_UNREFERENCED_VARIABLE(window);
    if (IsInputLogEnabled())
    {
        const std::string route = !s_CaptureOwner.empty() ? "blocked, captured by '" + s_CaptureOwner + "'"
            : (IsBlockedByUI(true) ? std::string("blocked, the UI has the input") : std::string("game"));
        RS_LOG_INFO("[Input] Scroll ({:.2f}, {:.2f}){} -> {}", xOffset, yOffset, window ? "" : " (simulated)", route);
    }
    if (s_CaptureOwner.empty() && !IsBlockedByUI(true))
    {
        s_ScrollDelta.x = (float)xOffset;
        s_ScrollDelta.y = (float)yOffset;
    }
}
