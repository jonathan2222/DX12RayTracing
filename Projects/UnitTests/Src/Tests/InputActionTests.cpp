#include "TestEnvironment.h"
#include "Catch2/catch_amalgamated.hpp"

#include "Core/Engine.h"
#include "Core/Input.h"
#include "Core/InputActions.h"
#include "Core/InputRemote.h"
#include "Core/Remote/RemoteControl.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <process.h>
#include <set>

using namespace RS;
using json = nlohmann::json;

namespace
{
	constexpr int Release = 0;
	constexpr int Press = 1;

	struct ActionFixture
	{
		Input* pInput = Input::Get().get();
		GamepadState gamepad;

		ActionFixture() { Reset(); }
		~ActionFixture() { Reset(); }
		void Reset()
		{
			if (pInput->IsExclusivelyCaptured())
				pInput->EndExclusiveCapture(pInput->GetExclusiveCaptureOwner().c_str());
			Input::ResetState();
			InputActions::Clear();
		}

		// The parts of a frame of the engine loop. Nothing is let go of before End.
		void Begin()
		{
			pInput->PreUpdate();
			InputActions::Update();
		}
		void End() { pInput->PostUpdate(1.f / 60.f); }
		void Frame() { Begin(); End(); }
		template<typename Fn>
		static auto Fixed(Fn fn)
		{
			InputActions::BeginFixedUpdate();
			const auto result = fn();
			InputActions::EndFixedUpdate();
			return result;
		}
		static bool FixedPressed(const char* action) { return Fixed([&]() { return InputActions::WasPressed(action); }); }

		void SetButton(GamepadButton button, bool isDown)
		{
			gamepad.buttons[(size_t)button] = isDown;
			Input::SimulateGamepad(gamepad);
		}
		void SetAxis(GamepadAxis axis, float value)
		{
			gamepad.axes[(size_t)axis] = value;
			Input::SimulateGamepad(gamepad);
		}
		static bool IsNear(const glm::vec2& a, const glm::vec2& b) { return glm::length(a - b) < 0.001f; }
	};

	InputAction MakeJump() { return { "Jump", InputActionType::Button, { { Key::SPACE }, { GamepadButton::A }, { GamepadAxis::RightTrigger } } }; }
	InputAction MakeMove()
	{
		return { "Move", InputActionType::Axis2D, { { Key::D }, { Key::A, InputDirection::Left }, { Key::W, InputDirection::Up },
			{ Key::S, InputDirection::Down }, { GamepadStick::Left } } };
	}
}

TEST_CASE("Input source names", "[input]")
{
	std::set<std::string> names;
	for (const InputSource& source : InputSource::GetAll())
	{
		INFO(source.GetName());
		CHECK(names.insert(source.GetName()).second);
		CHECK(InputSource::FromName(source.GetName()) == source);
		CHECK_FALSE(source.GetDisplayName().empty());
	}
	CHECK(names.size() > 130);
	for (const char* pName : { "Key/Space", "Key/A", "Key/7", "Key/Keypad7", "Key/Minus", "Key/LeftShift", "Mouse/Left", "Mouse/Button5", "Mouse/Move",
		"Mouse/Wheel", "Gamepad/A", "Gamepad/DpadUp", "Gamepad/LeftStick", "Gamepad/LeftStickY", "Gamepad/RightTrigger" })
		CHECK(names.contains(pName));
	CHECK(InputSource::FromName("Key/Nothing").kind == InputSource::Kind::None);
	CHECK(InputSource(GamepadAxis::LeftStickX).GetDisplayName() == "Left Stick X");
	CHECK(InputSource(MB::LEFT).GetDisplayName() == "Left Mouse Button");
	CHECK(InputSource(Key::KP_7).GetDisplayName() == "Keypad 7");
}

TEST_CASE_METHOD(ActionFixture, "Gamepad", "[input]")
{
	CHECK_FALSE(pInput->IsGamepadConnected());
	SetButton(GamepadButton::A, true);
	SetAxis(GamepadAxis::LeftStickX, 0.1f);
	SetAxis(GamepadAxis::LeftTrigger, 0.03f);
	Begin();
	CHECK(pInput->IsGamepadConnected());
	CHECK(pInput->GetLastDevice() == Input::Device::Gamepad);
	CHECK(pInput->GetSourceState(GamepadButton::A).wentDown);
	CHECK(pInput->GetSourceState(GamepadStick::Left).value == glm::vec2(0.f)); // In the dead zone.
	CHECK(pInput->GetSourceState(GamepadAxis::LeftTrigger).value.x == 0.f);
	End();
	Begin();
	CHECK_FALSE(pInput->GetSourceState(GamepadButton::A).wentDown);
	CHECK(pInput->GetSourceState(GamepadButton::A).value.x == 1.f);
	End();

	SECTION("The dead zone")
	{
		CHECK(Input::ApplyStickDeadZone(glm::vec2(0.2f, 0.f), 0.2f) == glm::vec2(0.f));
		CHECK(Input::ApplyStickDeadZone(glm::vec2(0.f), 0.f) == glm::vec2(0.f));
		CHECK(Input::ApplyStickDeadZone(glm::vec2(0.21f, 0.f), 0.2f).x < 0.02f); // No jump.
		CHECK(IsNear(Input::ApplyStickDeadZone(glm::vec2(0.f, -1.f), 0.2f), glm::vec2(0.f, -1.f)));
		CHECK(std::abs(glm::length(Input::ApplyStickDeadZone(glm::vec2(1.f, 1.f), 0.2f)) - 1.f) < 0.001f);
		const glm::vec2 pushed = Input::ApplyStickDeadZone(glm::vec2(0.6f, 0.1f), 0.2f);
		CHECK(std::abs(pushed.y / pushed.x - 0.1f / 0.6f) < 0.001f); // The same direction.
	}
	SECTION("Who has the input")
	{
		SetAxis(GamepadAxis::LeftStickX, 1.f);
		const bool byCapture = GENERATE(false, true);
		if (byCapture)
			pInput->BeginExclusiveCapture("Test");
		else
			pInput->SetRoute(Input::Route::UI);
		Frame();
		Frame();
		CHECK(pInput->GetSourceState(GamepadButton::A).value.x == 0.f);
		CHECK(pInput->GetSourceState(GamepadStick::Left).value.x == 0.f);
		if (byCapture)
			pInput->EndExclusiveCapture("Test");
		else
			pInput->SetRoute(Input::Route::Game);
		Frame();
		CHECK(pInput->GetSourceState(GamepadStick::Left).value.x == 1.f);
		CHECK(pInput->GetSourceState(GamepadButton::A).value.x == 0.f); // Still held: from the next press on.
		SetButton(GamepadButton::A, false);
		Frame();
		SetButton(GamepadButton::A, true);
		Frame();
		CHECK(pInput->GetSourceState(GamepadButton::A).value.x == 1.f);
	}
	SECTION("Disconnecting lets go of everything")
	{
		SetAxis(GamepadAxis::LeftStickX, 1.f);
		Frame();
		Input::SimulateGamepad(std::nullopt);
		Frame();
		CHECK_FALSE(pInput->IsGamepadConnected());
		CHECK(pInput->GetSourceState(GamepadButton::A).value.x == 0.f);
		CHECK(pInput->GetSourceState(GamepadStick::Left).value.x == 0.f);
	}
	SECTION("The device used last")
	{
		Input::SimulateKeyEvent(Key::W, Press);
		CHECK(pInput->GetLastDevice() == Input::Device::KeyboardAndMouse);
		SetAxis(GamepadAxis::RightStickY, -1.f);
		Frame();
		CHECK(pInput->GetLastDevice() == Input::Device::Gamepad);
		SetAxis(GamepadAxis::RightStickY, 0.f);
		Input::SimulateCursorPos(1.f, 0.f);
		Frame();
		CHECK(pInput->GetLastDevice() == Input::Device::Gamepad);
		Input::SimulateCursorPos(30.f, 0.f);
		Frame();
		CHECK(pInput->GetLastDevice() == Input::Device::KeyboardAndMouse);
	}
}

TEST_CASE_METHOD(ActionFixture, "Input actions: buttons", "[input]")
{
	InputActions::SetActions({ MakeJump() });
	CHECK(InputActions::IsBound(Key::SPACE));
	CHECK_FALSE(InputActions::IsBound(Key::ESCAPE));
	Frame();
	CHECK_FALSE(InputActions::IsDown("Jump"));

	Input::SimulateKeyEvent(Key::SPACE, Press);
	Frame();
	CHECK(InputActions::WasPressed("Jump"));
	CHECK(InputActions::IsDown("Jump"));
	Frame();
	CHECK_FALSE(InputActions::WasPressed("Jump"));
	CHECK(InputActions::IsDown("Jump"));

	// Another input of the same action does not press or release it.
	SetButton(GamepadButton::A, true);
	Frame();
	CHECK_FALSE(InputActions::WasPressed("Jump"));
	Input::SimulateKeyEvent(Key::SPACE, Release);
	Frame();
	CHECK_FALSE(InputActions::WasReleased("Jump"));
	CHECK(InputActions::IsDown("Jump"));
	SetButton(GamepadButton::A, false);
	Frame();
	CHECK(InputActions::WasReleased("Jump"));
	CHECK_FALSE(InputActions::IsDown("Jump"));

	SECTION("A tap within a frame")
	{
		Input::SimulateKeyEvent(Key::SPACE, Press);
		Input::SimulateKeyEvent(Key::SPACE, Release);
		Frame();
		CHECK(InputActions::WasPressed("Jump"));
		CHECK(InputActions::IsDown("Jump"));
		CHECK(InputActions::WasReleased("Jump"));
		Frame();
		CHECK_FALSE(InputActions::WasPressed("Jump"));
		CHECK_FALSE(InputActions::IsDown("Jump"));
	}
	SECTION("Let go and pressed again within a frame")
	{
		Input::SimulateKeyEvent(Key::SPACE, Press);
		Frame();
		Input::SimulateKeyEvent(Key::SPACE, Release);
		Input::SimulateKeyEvent(Key::SPACE, Press);
		Frame();
		CHECK(InputActions::WasPressed("Jump"));
	}
	SECTION("A trigger")
	{
		SetAxis(GamepadAxis::RightTrigger, 0.4f);
		Frame();
		CHECK_FALSE(InputActions::IsDown("Jump"));
		CHECK(InputActions::GetAxis("Jump") == 0.4f);
		SetAxis(GamepadAxis::RightTrigger, 0.6f);
		Frame();
		CHECK(InputActions::WasPressed("Jump"));
	}
	SECTION("The wheel, one press per step")
	{
		InputActions::SetActions({ { "Next", InputActionType::Button, { { InputSource::MouseWheel(), InputDirection::Right, -1.f } } } });
		for (int i = 0; i < 2; ++i)
		{
			Input::SimulateScroll(0.f, -1.f);
			Frame();
			CHECK(InputActions::WasPressed("Next"));
		}
		Input::SimulateScroll(0.f, 1.f);
		Frame();
		CHECK_FALSE(InputActions::WasPressed("Next"));
	}
	SECTION("Unknown actions")
	{
		CHECK_FALSE(InputActions::WasPressed("Fly"));
		CHECK_FALSE(InputActions::IsDown("Fly"));
		CHECK(InputActions::GetAxis2D("Fly") == glm::vec2(0.f));
		CHECK(InputActions::GetBindingText("Fly").empty());
	}
}

TEST_CASE_METHOD(ActionFixture, "Input actions: presses in fixed updates", "[input]")
{
	InputActions::SetActions({ MakeJump(), { "Look", InputActionType::Axis2D, { { InputSource::MouseMove(), InputDirection::Right, 0.5f } } } });

	// Frames without a fixed update: the press waits, also when it is over.
	Input::SimulateKeyEvent(Key::SPACE, Press);
	Frame();
	Input::SimulateKeyEvent(Key::SPACE, Release);
	Frame();
	Frame();
	CHECK_FALSE(InputActions::WasPressed("Jump"));
	InputActions::BeginFixedUpdate();
	CHECK(InputActions::WasPressed("Jump"));
	CHECK(InputActions::WasPressed("Jump")); // For every system.
	CHECK(InputActions::WasReleased("Jump"));
	CHECK(InputActions::IsDown("Jump"));
	InputActions::EndFixedUpdate();
	CHECK_FALSE(FixedPressed("Jump"));

	// Several in a frame: only the first.
	Input::SimulateKeyEvent(Key::SPACE, Press);
	Begin();
	CHECK(FixedPressed("Jump"));
	CHECK_FALSE(FixedPressed("Jump"));
	CHECK(Fixed([]() { return InputActions::IsDown("Jump"); }));
	CHECK(InputActions::WasPressed("Jump")); // Update sees it too.
	End();

	// Every press, whatever the frame rate.
	Input::SimulateKeyEvent(Key::SPACE, Release);
	Frame();
	FixedPressed("Jump");
	int presses = 0;
	for (int frame = 0; frame < 100; ++frame)
	{
		Input::SimulateKeyEvent(Key::SPACE, frame % 5 == 0 ? Press : Release);
		Frame();
		for (int i = 0; i < (frame % 3 == 0 ? 2 : 0); ++i)
			presses += FixedPressed("Jump") ? 1 : 0;
	}
	CHECK(presses == 20);

	// Mouse movement adds up.
	const auto look = [&]() { return Fixed([]() { return InputActions::GetAxis2D("Look"); }); };
	look();
	Input::SimulateCursorPos(10.f, 0.f);
	Frame();
	Input::SimulateCursorPos(10.f, 20.f);
	Frame();
	CHECK(IsNear(InputActions::GetAxis2D("Look"), glm::vec2(0.f, -10.f)));
	CHECK(IsNear(look(), glm::vec2(5.f, -10.f)));
	CHECK(IsNear(look(), glm::vec2(0.f)));
}

TEST_CASE_METHOD(ActionFixture, "Input actions: axes", "[input]")
{
	InputActions::SetActions({ MakeMove(), { "Throttle", InputActionType::Axis, { { Key::UP }, { Key::DOWN, InputDirection::Right, -1.f },
		{ GamepadAxis::RightTrigger }, { GamepadAxis::LeftTrigger, InputDirection::Right, -1.f }, { GamepadStick::Left } } } });
	Input::SimulateKeyEvent(Key::W, Press);
	Frame();
	CHECK(IsNear(InputActions::GetAxis2D("Move"), glm::vec2(0.f, 1.f)));
	CHECK(InputActions::WasPressed("Move"));
	Input::SimulateKeyEvent(Key::A, Press);
	Frame();
	CHECK(IsNear(InputActions::GetAxis2D("Move"), glm::normalize(glm::vec2(-1.f, 1.f)))); // Not faster.
	Input::SimulateKeyEvent(Key::D, Press);
	Input::SimulateKeyEvent(Key::W, Release);
	Frame();
	CHECK(IsNear(InputActions::GetAxis2D("Move"), glm::vec2(0.f)));
	CHECK(InputActions::WasReleased("Move"));
	Input::SimulateKeyEvent(Key::A, Release);
	Input::SimulateKeyEvent(Key::D, Release);

	SetAxis(GamepadAxis::LeftStickY, -1.f);
	Frame();
	CHECK(IsNear(InputActions::GetAxis2D("Move"), glm::vec2(0.f, -1.f)));
	CHECK(InputActions::GetAxis("Throttle") == 0.f); // A stick does not fit.
	SetAxis(GamepadAxis::LeftTrigger, 0.75f);
	Frame();
	CHECK(InputActions::GetAxis("Throttle") == -0.75f);
	Input::SimulateKeyEvent(Key::DOWN, Press);
	Frame();
	CHECK(InputActions::GetAxis("Throttle") == -1.f);
}

TEST_CASE_METHOD(ActionFixture, "Input actions: what to press", "[input]")
{
	InputActions::SetActions({ MakeJump(), MakeMove(), { "Click", InputActionType::Button, { { InputSource() }, { MB::RIGHT } } }, { "Nothing" } });
	CHECK(InputActions::GetBindingText("Jump") == "Space");
	CHECK(InputActions::GetBindingText("Move") == "D, A, W, S");
	CHECK(InputActions::GetBindingText("Nothing").empty());
	SetButton(GamepadButton::B, true);
	Frame();
	CHECK(InputActions::GetBindingText("Jump") == "A");
	CHECK(InputActions::GetBindingText("Move") == "Left Stick");
	CHECK(InputActions::GetBindingText("Click") == "Right Mouse Button"); // The only one.
}

TEST_CASE_METHOD(ActionFixture, "Input actions: the file", "[input]")
{
	const std::filesystem::path folder = std::filesystem::temp_directory_path() / ("RSInputTest" + std::to_string(_getpid()));
	std::filesystem::create_directories(folder);
	const std::string previousData = Engine::GetDataFilePath(false);
	Engine::SetDataFilePath(folder.generic_string() + "/");

	CHECK(InputActions::Load()); // None.
	CHECK(InputActions::GetActions().empty());

	const std::vector<InputAction> actions = { MakeJump(), MakeMove(), { "Look", InputActionType::Axis2D, { { InputSource::MouseMove(), InputDirection::Right, -0.25f }, { InputSource() } } } };
	InputActions::SetActions(actions);
	pInput->SetStickDeadZone(0.3f);
	const json document = InputActions::ToJson();
	REQUIRE(InputActions::Save());
	InputActions::Clear();
	CHECK(pInput->GetStickDeadZone() == Input::DefaultStickDeadZone);
	REQUIRE(InputActions::Load());
	CHECK(InputActions::GetActions() == actions);
	CHECK(InputActions::GetLoadWarnings().empty());
	CHECK(pInput->GetStickDeadZone() == 0.3f);
	CHECK(InputActions::ToJson() == document);

	// A file that cannot be used is not taken for an empty one.
	std::ofstream(folder / "Input.json") << "{ \"format\": ";
	CHECK_FALSE(InputActions::Load());
	CHECK_FALSE(InputActions::GetLoadError().empty());
	CHECK(InputActions::GetActions().empty());

	Engine::SetDataFilePath(previousData);
	std::filesystem::remove_all(folder);
}

TEST_CASE_METHOD(ActionFixture, "Input actions: bad documents", "[input]")
{
	InputActions::SetActions({ MakeJump() });
	const auto make = [](json actions) { return json{ {"format", "RSInput"}, {"version", 1}, {"actions", std::move(actions)} }; };
	for (const json& bad : { json(5), json::object(), json{ {"format", "RSInput"} }, json{ {"format", "RSInput"}, {"version", 2} }, make(5), make({ 5 }),
		make({ { {"name", 5} } }), make({ { {"name", "A"}, {"type", "Lever"} } }), make({ { {"name", "A"}, {"bindings", 5} } }),
		make({ { {"name", "A"}, {"bindings", { { {"input", "Key/A"}, {"scale", "x"} } }} } }) })
	{
		INFO(bad.dump());
		std::string error;
		CHECK_FALSE(InputActions::FromJson(bad, &error));
		CHECK_FALSE(error.empty());
		CHECK(InputActions::GetActions().size() == 1);
	}
	std::vector<std::string> warnings;
	REQUIRE(InputActions::FromJson(make({ { {"name", "A"}, {"bindings", { { {"input", "Key/Any"} }, { {"input", "Key/B"} }, { {"input", "Key/C"}, {"direction", "In"} } }} },
		{ {"name", "A"} }, { {"type", "Axis"} } }), nullptr, &warnings));
	CHECK(warnings.size() == 4);
	REQUIRE(InputActions::GetActions().size() == 1);
	CHECK(InputActions::GetActions()[0].bindings == std::vector<InputBinding>{ { Key::B } });
}

TEST_CASE_METHOD(ActionFixture, "Input: listening for the next input", "[input]")
{
	SetButton(GamepadButton::X, true);
	Frame();
	pInput->StartListening();
	Frame();
	CHECK_FALSE(pInput->GetHeard()); // Already held.

	SECTION("A key, which nobody else sees")
	{
		Input::SimulateKeyEvent(Key::F5, Press);
		Input::SimulateKeyEvent(Key::G, Press);
		REQUIRE(pInput->GetHeard());
		CHECK(pInput->GetHeard()->source == InputSource(Key::F5));
		CHECK_FALSE(pInput->IsKeyPressed(Key::F5));
		pInput->StopListening();
		Input::SimulateKeyEvent(Key::F5, Release);
		CHECK_FALSE(pInput->IsKeyClicked(Key::F5));
		Input::SimulateKeyEvent(Key::F5, Press);
		CHECK(pInput->IsKeyPressed(Key::F5));
	}
	SECTION("Mouse")
	{
		Input::SimulateMouseButtonEvent(MB::BUTTON_4, Press);
		CHECK(pInput->GetHeard()->source == InputSource(MB::BUTTON_4));
		pInput->StartListening();
		Input::SimulateScroll(0.f, -1.f);
		CHECK(pInput->GetHeard()->source == InputSource::MouseWheel());
		CHECK(pInput->GetHeard()->direction == -1.f);
		CHECK(pInput->GetScrollDelta().y == 0.f);
	}
	SECTION("Gamepad")
	{
		SetAxis(GamepadAxis::RightStickX, -0.4f);
		Frame();
		CHECK_FALSE(pInput->GetHeard());
		SetAxis(GamepadAxis::RightStickX, -0.9f);
		Frame();
		REQUIRE(pInput->GetHeard());
		CHECK(pInput->GetHeard()->source == InputSource(GamepadAxis::RightStickX));
		CHECK(pInput->GetHeard()->direction == -1.f);
		CHECK(pInput->GetSourceState(GamepadStick::Right).value.x == 0.f);
		pInput->StartListening();
		SetButton(GamepadButton::Start, true);
		Frame();
		CHECK(pInput->GetHeard()->source == InputSource(GamepadButton::Start));
		pInput->StopListening();
		Frame();
		CHECK(pInput->GetSourceState(GamepadButton::Start).value.x == 0.f);
	}
}

#if RS_REMOTE_CONTROL_ENABLED
TEST_CASE_METHOD(ActionFixture, "Input: remote commands", "[input][RemoteControl]")
{
	InputRemote::RegisterCommands();
	InputActions::SetActions({ MakeJump(), MakeMove() });
	int framesDown = 0;
	const auto run = [&](const char* pCommand, const json& params)
		{
			return RemoteControl::ExecuteForTest(pCommand, params, 100, [&]()
				{
					Frame();
					framesDown += InputActions::IsDown("Jump") ? 1 : 0;
				});
		};
	CHECK(run("input.simulate", { {"input", "Gamepad/LeftStick"}, {"value", { 0, 1 }} }).contains("result"));
	CHECK(run("input.simulate", { {"input", "Key/Space"} }).contains("result"));
	Frame();
	json result = run("input.list_actions", json::object())["result"];
	CHECK(result["actions"][0]["isDown"] == true);
	CHECK(result["actions"][0]["bindings"][1] == json{ {"input", "Gamepad/A"} });
	CHECK(result["actions"][1]["value"] == json{ 0.f, 1.f });
	CHECK(result["gamepads"].size() == 1);
	CHECK(run("input.stop_simulation", json::object()).contains("result"));
	Frame();
	CHECK_FALSE(InputActions::IsDown("Jump"));
	CHECK_FALSE(pInput->IsGamepadConnected());

	framesDown = 0;
	CHECK(run("input.simulate", { {"input", "Gamepad/A"}, {"frames", 3} }).contains("result"));
	Frame();
	CHECK(framesDown == 3);
	CHECK_FALSE(InputActions::IsDown("Jump"));

	CHECK(run("input.simulate", { {"input", "Gamepad/Turbo"} }).contains("error"));
	CHECK(run("input.simulate", { {"input", "Gamepad/LeftStick"}, {"value", 1} }).contains("error"));
	CHECK(run("input.simulate", { {"input", "Key/A"}, {"value", { 1, 0 }} }).contains("error"));
	CHECK(run("input.simulate", { {"input", "Mouse/Move"} }).contains("error"));
	run("input.stop_simulation", json::object());
}
#endif
