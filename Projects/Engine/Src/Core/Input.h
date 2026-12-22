#pragma once

#include "Core/InputSource.h"
#include "Core/Key.h"
#include "Utils/Maths.h"

#include <optional>

struct GLFWwindow;
namespace RS
{
	class Input
	{
	public:
		enum class ActiveState
		{
			RISING_EDGE,
			FALLING_EDGE
		};

		// This uses the same bits as GLFW uses.
		typedef uint32 ModFlags;
		enum ModFlag : ModFlags
		{
			NONE = 0,
			SHIFT = 1,
			CONTROL = 2,
			ALT = 4,
			SUPER = 8,
			CAPS_LOCK = 16,
			NUM_LOCK = 32,
			IGNORED = UINT32_MAX
		};

		inline static constexpr const char* s_ModFlagStrings[7] = { "None", "Shift", "Ctrl", "Alt", "Super", "CapsLock", "NumLock" };

		static std::string ModFlagsToString(ModFlags mods);

	public:
		Input() = default;
		~Input() = default;

		static std::shared_ptr<Input> Get();

		void Init();
		void PreUpdate();
		void PostUpdate(float dt);
		// How often PostUpdate was called.
		uint64 GetFrameCount() const { return s_FrameCount; }

		/*
		* Returns true if the key was pressed (held down) otherwise false.
		*/
		bool IsKeyPressed(const Key& key, ModFlags mods = ModFlag::IGNORED) const;

		/*
		* Returns true if the key was first held down or first released depending on the activeState.
		* However, it does not take into account the time it was held down!
		* Arguments:
		* - key:			The key in question.
		* - activeState:	The state of which the function should return when first pressed (RISING_EDGE) or first released (FALLING_EDGE).
		* Return:
		* - If the key was clicked or not.
		*/
		bool IsKeyClicked(const Key& key, ActiveState activeState = ActiveState::FALLING_EDGE, ModFlags mods = ModFlag::IGNORED) const;

		/*
		* Determains if the key that was pressed, should be counted as being held down or clicked.
		* Arguments:
		* - key:			The key in question.
		* - onClicked:		Callback function for when it is clicked (Will execute once).
		* - onHeld:			Callback function for when it is held down (Will execute once).
		* - timePresiod:	The time that describes if the key was clicked or pressed. If the key was held down shorter than this value, it will be counted as a clicked otherwise held down.
		* Return:
		* - If the key was being pressed or not.
		*/
		bool WasKeyClickedOrHeld(const Key& key, std::function<void(void)> onClicked, std::function<void(void)> onHeld, float timePeriod = 0.35f, ModFlags mods = ModFlag::IGNORED);

		/*
		* Returns the internal state of the key.
		* States are either RELEASED, FIRST_RELEASED, FIRST_PRESSED or PRESSED.
		*/
		KeyState GetKeyState(const Key& key) const;

		/*
		* Returns the time since it first was pressed.
		* If the key is released, the time will be 0.0f!
		*/
		float GetKeyTime(const Key& key) const;

		/*
		* Returns the mods active on this key.
		*/
		ModFlags GetKeyMods(const Key& key) const;

		glm::vec2 GetCursorDelta();
		glm::vec2 GetScrollDelta();
		glm::vec2 GetMousePos() const;

		/*
		* Returns true if the mouse button was pressed (held down) otherwise false.
		*/
		bool IsMBPressed(const MB& button, ModFlags mods = ModFlag::IGNORED) const;

		/*
		* Returns true if the mouse button was first held down or first released depending on the activeState.
		* However, it does not take into account the time it was held down!
		* Arguments:
		* - button:			The mouse button in question.
		* - activeState:	The state of which the function should return when first pressed (RISING_EDGE) or first released (FALLING_EDGE).
		* Return:
		* - If the mouse button was clicked or not.
		*/
		bool IsMBClicked(const MB& button, ActiveState activeState = ActiveState::FALLING_EDGE, ModFlags mods = ModFlag::IGNORED) const;

		/*
		* Determains if the mouse button that was pressed, should be counted as being held down or clicked.
		* Arguments:
		* - button:			The mouse button in question.
		* - onClicked:		Callback function for when it is clicked (Will execute once).
		* - onHeld:			Callback function for when it is held down (Will execute once).
		* - timePresiod:	The time that describes if the mouse button was clicked or pressed. If the mouse button was held down shorter than this value, it will be counted as a clicked otherwise held down.
		* Return:
		* - If the mouse button was being pressed or not.
		*/
		bool WasMBClickedOrHeld(const MB& button, std::function<void(void)> onClicked, std::function<void(void)> onHeld, float timePeriod = 0.35f, ModFlags mods = ModFlag::IGNORED);

		/*
		* Returns the internal state of the mouse button.
		* States are either RELEASED, FIRST_RELEASED, FIRST_PRESSED or PRESSED.
		*/
		KeyState GetMBState(const MB& button) const;

		/*
		* Returns the time since it first was pressed.
		* If the mouse button is released, the time will be 0.0f!
		*/
		float GetMBTime(const MB& button) const;

		/*
		* Returns the mods active on this mouse button.
		*/
		ModFlags GetMBMods(const MB& button) const;

		void AlwaysListenToKey(const Key& key);
		bool ShouldAlwaysListenToKey(const Key& key);

		/*
		* Exclusive capture: while it is active the game sees no input. This is used by tools that cover the whole window,
		* like the profiler overlay. ImGui still gets every event, so the tool itself keeps working.
		* - Keys, mouse buttons and the wheel are not updated, except keys passed to AllowDuringCapture.
		*   The AlwaysListenToKey list is not let through.
		* - GetMousePos returns the position from when the capture began and GetCursorDelta returns zero.
		* - Keys and buttons held when the capture begins are released (FIRST_RELEASED, then RELEASED). When the capture
		*   ends, every key starts as released. A key that is still held becomes pressed on its next press.
		* - A locked mouse is unlocked during the capture and locked again when it ends.
		* There is only one owner at a time. Begin from another owner is rejected with a warning.
		*/
		bool BeginExclusiveCapture(const char* pOwner);
		void EndExclusiveCapture(const char* pOwner);
		bool IsExclusivelyCaptured() const;
		const std::string& GetExclusiveCaptureOwner() const { return s_CaptureOwner; }
		void AllowDuringCapture(const Key& key);

		/*
		* Who gets the keys, mouse buttons and the wheel. ImGui always sees them too, unless the mouse is locked.
		* - Automatic:	The game, unless ImGui wants them (its windows are hovered or focused).
		* - Game:		The game. Mouse presses and the wheel only inside the view (SetView), or while the mouse is locked.
		* - UI:			Not the game. Its mouse stands still, and the keys and buttons it saw go down are released.
		* Keys passed to AlwaysListenToKey reach the game anyway. An exclusive capture comes before all of this.
		*/
		enum class Route { Automatic, Game, UI };
		void SetRoute(Route route);
		Route GetRoute() const { return s_Route; }

		// Where the game's picture is, in window pixels. A size of 0 (the default): the whole window.
		void SetView(const glm::vec2& min, const glm::vec2& size);
		// The size of the game's picture in pixels. At least 1.
		glm::vec2 GetViewSize() const;
		// The mouse in the game's picture: (0, 0) is its top left corner and (1, 1) its bottom right one. Outside of the
		// picture it is less than 0 or more than 1.
		glm::vec2 GetMousePosInView() const;

		// ------------------------------------------------ Gamepads ------------------------------------------------
		// All connected gamepads act as one. The game sees it as it sees the keyboard: not during an exclusive capture, with
		// Route::UI, or while the window has no focus. It is read once per frame (PreUpdate).
		bool IsGamepadConnected() const { return !s_GamepadNames.empty(); }
		const std::vector<std::string>& GetGamepadNames() const { return s_GamepadNames; }
		// Sticks closer to the middle than this (0 to 1) are at rest. From there on they start at 0.
		static constexpr float DefaultStickDeadZone = 0.2f;
		void SetStickDeadZone(float deadZone) { s_StickDeadZone = std::clamp(deadZone, 0.f, 0.9f); }
		float GetStickDeadZone() const { return s_StickDeadZone; }
		static glm::vec2 ApplyStickDeadZone(const glm::vec2& stick, float deadZone);

		// ------------------------------------------------- Any input -------------------------------------------------
		struct SourceState
		{
			// Buttons: 0 or 1. Triggers: 0 to 1. Axes: -1 to 1. Sticks and the mouse use both; right and up are positive. Mouse
			// movement is in pixels, and the wheel in steps, of this frame.
			glm::vec2	value = glm::vec2(0.f);
			bool		wentDown = false;	// This frame. Also when it was let go in the same frame. Only for buttons.
		};
		SourceState GetSourceState(const InputSource& source) const;

		// What the player used last. Only what the game saw.
		enum class Device { KeyboardAndMouse, Gamepad };
		Device GetLastDevice() const { return s_LastDevice; }
		// Whether to follow the mouse: not while a gamepad is used, when it lies somewhere.
		bool IsPointerInUse() const { return s_LastDevice != Device::Gamepad; }

		// To choose a key: while listening, the next key, button, step of the wheel, or push of a stick or trigger is kept for
		// GetHeard, and nobody else sees it. A stick is heard as one of its axes, and 'direction' is -1 when it went left or
		// down (the wheel: down). It goes on until StopListening.
		struct Heard
		{
			InputSource source;
			float direction = 1.f;
		};
		void StartListening();
		void StopListening();
		bool IsListening() const { return s_IsListening; }
		const std::optional<Heard>& GetHeard() const { return s_Heard; }

		void CenterMouse() const;
		void LockMouse() const;
		void UnlockMouse() const;
		bool IsMouseLocked() const { return s_MouseLocked; }

		/*
		* Feed input events directly, as if they came from the window. Used by the unit tests, which have no window.
		* 'action' uses the GLFW values (0 = release, 1 = press, 2 = repeat). 'mods' uses ModFlag.
		*/
		static void SimulateKeyEvent(Key key, int action, int mods = 0);
		static void SimulateMouseButtonEvent(MB button, int action, int mods = 0);
		static void SimulateCursorPos(float x, float y);
		static void SimulateScroll(float x, float y);
		// A gamepad that stays like this until the next call. Nothing: it is disconnected.
		static void SimulateGamepad(const std::optional<GamepadState>& state) { s_SimulatedGamepad = state; }
		// Clears all key, button and mouse state. Used by the unit tests between tests.
		static void ResetState();

		static std::string KeyStateToStr(KeyState state);

	private:
		struct KeyInfo
		{
			KeyState	State = KeyState::RELEASED;
			float		TimeHeld = 0.f;
			ModFlags	Mods = ModFlag::NONE;
			bool		WentDown = false;	// This frame. Also when it was let go in the same frame, which State does not show.
		};

	private:
		static void PressKey(KeyInfo& keyInfo);
		static void ReleaseHeldKey(KeyInfo& keyInfo);	// When something takes the input from the game.
		bool		InternalIsKeyPressed(const KeyInfo& keyInfo, ModFlags mods) const;
		bool		InternalIsKeyClicked(const KeyInfo& keyInfo, ActiveState activeState, ModFlags mods) const;
		bool		InternalWasKeyClickedOrHeld(const KeyInfo& keyInfo, std::function<void(void)> onClicked, std::function<void(void)> onHeld, float timePeriod, ModFlags mods);
		KeyInfo& GetKeyInfo(const Key& key) const;
		KeyInfo& GetKeyInfo(const MB& button) const;

		void UpdateKeyInfo(KeyInfo& keyInfo, float dt);
		void UpdateGamepads();
		// While listening: keeps the input, or swallows its release. Returns whether the event was taken.
		static bool Listen(const InputSource& source, int action);
		static void Hear(const InputSource& source, float direction);
		// Whether the route keeps an event from the game. 'atCursor': it belongs to where the cursor is (buttons, the wheel).
		static bool IsBlockedByUI(bool atCursor);

		static void KeyCallback(GLFWwindow* wnd, int key, int scancode, int action, int mods);
		static void CursorPositionCallback(GLFWwindow* window, double xpos, double ypos);
		static void MouseButtonCallback(GLFWwindow* window, int button, int action, int mods);
		static void MouseScrollCallback(GLFWwindow* window, double xOffset, double yOffset);

	private:
		inline static std::unordered_map<Key, KeyInfo> s_KeyMap = std::unordered_map<Key, KeyInfo>();
		inline static std::unordered_map<MB, KeyInfo> s_MBMap = std::unordered_map<MB, KeyInfo>();
		inline static glm::vec2 s_MousePos = glm::vec2(0.f);
		inline static glm::vec2 s_MousePosPre = glm::vec2(0.f);
		inline static glm::vec2 s_MouseDelta = glm::vec2(0.f);
		inline static glm::vec2 s_ScrollDelta = glm::vec2(0.f);
		inline static glm::vec2 s_RealMousePos = glm::vec2(0.f);	// Tracked even during an exclusive capture.
		inline static bool s_MouseLocked = false;
		inline static uint64 s_FrameCount = 0;

		// Gamepads
		inline static std::array<KeyInfo, (size_t)GamepadButton::COUNT> s_GamepadButtons;
		inline static std::array<float, (size_t)GamepadAxis::COUNT> s_GamepadAxes{};	// As the game sees them.
		inline static std::array<bool, (size_t)GamepadButton::COUNT> s_GamepadIgnored{};	// Held since the game could not see it.
		inline static GamepadState s_GamepadPre;	// The last frame's, before who may see it is taken into account.
		inline static std::vector<std::string> s_GamepadNames;
		inline static std::optional<GamepadState> s_SimulatedGamepad;
		inline static float s_StickDeadZone = DefaultStickDeadZone;

		inline static Device s_LastDevice = Device::KeyboardAndMouse;
		inline static bool s_IsListening = false;
		inline static std::optional<Heard> s_Heard;
		inline static std::vector<InputSource> s_SwallowRelease;	// Their press was heard.

		inline static Route s_Route = Route::Automatic;
		inline static glm::vec2 s_ViewMin = glm::vec2(0.f);
		inline static glm::vec2 s_ViewSize = glm::vec2(0.f);

		// Exclusive capture
		inline static std::string s_CaptureOwner;					// Empty: no capture.
		inline static bool s_RelockMouseAfterCapture = false;
		inline static std::vector<Key> s_KeysAllowedDuringCapture = std::vector<Key>();

		// Keys which will bypass the UI system.
		// TODO: Change this to a unordered set? Or at least something that uses a hash.
		inline static std::vector<Key> s_AllwaysListenedKeys = std::vector<Key>();
	};
}