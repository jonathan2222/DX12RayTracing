#include "TestEnvironment.h"
#include "Catch2/catch_amalgamated.hpp"

#include "Core/Input.h"

// The input callbacks are fed directly (there is no window in the unit tests).
using namespace RS;

namespace
{
	constexpr int Release = 0;
	constexpr int Press = 1;

	// Starts every test from a clean input state, with no capture left behind.
	struct InputFixture
	{
		InputFixture()
		{
			Reset();
		}
		~InputFixture()
		{
			Reset();
		}
		static void Reset()
		{
			Input* pInput = Input::Get().get();
			if (pInput->IsExclusivelyCaptured())
				pInput->EndExclusiveCapture(pInput->GetExclusiveCaptureOwner().c_str());
			Input::ResetState();
		}
		// One frame of the engine loop.
		static void Frame()
		{
			Input::Get()->PreUpdate();
			Input::Get()->PostUpdate(1.f / 60.f);
		}
	};
}

TEST_CASE_METHOD(InputFixture, "Input key states without a capture", "[input]")
{
	Input* pInput = Input::Get().get();
	Input::SimulateKeyEvent(Key::W, Press);
	CHECK(pInput->IsKeyPressed(Key::W));
	CHECK(pInput->IsKeyClicked(Key::W, Input::ActiveState::RISING_EDGE));
	Frame();
	CHECK(pInput->IsKeyPressed(Key::W));
	CHECK_FALSE(pInput->IsKeyClicked(Key::W, Input::ActiveState::RISING_EDGE));
	Input::SimulateKeyEvent(Key::W, Release);
	CHECK(pInput->IsKeyClicked(Key::W));
	Frame();
	CHECK_FALSE(pInput->IsKeyPressed(Key::W));
}

TEST_CASE_METHOD(InputFixture, "Input exclusive capture blocks keys, buttons, wheel and mouse movement", "[input]")
{
	Input* pInput = Input::Get().get();
	Input::SimulateCursorPos(10.f, 20.f);
	Input::SimulateKeyEvent(Key::W, Press);
	Input::SimulateMouseButtonEvent(MB::LEFT, Press);
	Frame();
	REQUIRE(pInput->IsKeyPressed(Key::W));
	REQUIRE(pInput->IsMBPressed(MB::LEFT));

	REQUIRE(pInput->BeginExclusiveCapture("Test"));
	CHECK(pInput->IsExclusivelyCaptured());

	// Held keys are released once, so nothing keeps walking.
	CHECK_FALSE(pInput->IsKeyPressed(Key::W));
	CHECK(pInput->IsKeyClicked(Key::W));
	CHECK_FALSE(pInput->IsMBPressed(MB::LEFT));
	Frame();
	CHECK_FALSE(pInput->IsKeyClicked(Key::W));

	// New input does not reach the game.
	Input::SimulateKeyEvent(Key::A, Press);
	Input::SimulateKeyEvent(Key::ESCAPE, Press);
	Input::SimulateMouseButtonEvent(MB::RIGHT, Press);
	Input::SimulateScroll(0.f, 3.f);
	Input::SimulateCursorPos(50.f, 60.f);
	pInput->PreUpdate();
	CHECK_FALSE(pInput->IsKeyPressed(Key::A));
	CHECK_FALSE(pInput->IsKeyPressed(Key::ESCAPE));	// ESC inside the overlay never quits the application.
	CHECK_FALSE(pInput->IsMBPressed(MB::RIGHT));
	CHECK(pInput->GetScrollDelta() == glm::vec2(0.f));
	CHECK(pInput->GetCursorDelta() == glm::vec2(0.f));
	CHECK(pInput->GetMousePos() == glm::vec2(10.f, 20.f));
	pInput->PostUpdate(1.f / 60.f);

	pInput->EndExclusiveCapture("Test");
	CHECK_FALSE(pInput->IsExclusivelyCaptured());
	// The game continues from where the cursor really is, without a jump.
	CHECK(pInput->GetMousePos() == glm::vec2(50.f, 60.f));
	pInput->PreUpdate();
	CHECK(pInput->GetCursorDelta() == glm::vec2(0.f));
	pInput->PostUpdate(1.f / 60.f);
	// Every key starts released after the capture.
	CHECK_FALSE(pInput->IsKeyPressed(Key::A));
	CHECK_FALSE(pInput->IsKeyClicked(Key::A));

	// Input works again.
	Input::SimulateKeyEvent(Key::A, Press);
	CHECK(pInput->IsKeyPressed(Key::A));
}

TEST_CASE_METHOD(InputFixture, "Input keys allowed during a capture still work", "[input]")
{
	Input* pInput = Input::Get().get();
	pInput->AlwaysListenToKey(Key::MICRO);
	pInput->AllowDuringCapture(Key::PAUSE);
	REQUIRE(pInput->BeginExclusiveCapture("Test"));

	Input::SimulateKeyEvent(Key::PAUSE, Press, Input::ModFlag::SHIFT);
	CHECK(pInput->IsKeyPressed(Key::PAUSE));
	CHECK((pInput->GetKeyMods(Key::PAUSE) & Input::ModFlag::SHIFT) != 0);
	Input::SimulateKeyEvent(Key::PAUSE, Release);
	CHECK(pInput->IsKeyClicked(Key::PAUSE));

	// The AlwaysListenToKey list is not let through a capture.
	Input::SimulateKeyEvent(Key::MICRO, Press);
	CHECK_FALSE(pInput->IsKeyPressed(Key::MICRO));

	pInput->EndExclusiveCapture("Test");
}

TEST_CASE_METHOD(InputFixture, "Input exclusive capture has one owner", "[input]")
{
	Input* pInput = Input::Get().get();
	REQUIRE(pInput->BeginExclusiveCapture("First"));
	CHECK(pInput->BeginExclusiveCapture("First"));		// The owner may call it again.
	CHECK_FALSE(pInput->BeginExclusiveCapture("Second"));
	CHECK(pInput->GetExclusiveCaptureOwner() == "First");

	pInput->EndExclusiveCapture("Second");				// Not the owner: ignored.
	CHECK(pInput->IsExclusivelyCaptured());
	pInput->EndExclusiveCapture("First");
	CHECK_FALSE(pInput->IsExclusivelyCaptured());

	CHECK_FALSE(pInput->BeginExclusiveCapture(""));
	CHECK_FALSE(pInput->IsExclusivelyCaptured());
}


TEST_CASE_METHOD(InputFixture, "Input sees a tap that is shorter than a frame", "[input]")
{
	Input* pInput = Input::Get().get();
	Input::SimulateKeyEvent(Key::W, Press);
	Input::SimulateKeyEvent(Key::W, Release);
	CHECK(pInput->IsKeyClicked(Key::W, Input::ActiveState::RISING_EDGE));
	CHECK(pInput->IsKeyClicked(Key::W, Input::ActiveState::FALLING_EDGE));
	CHECK_FALSE(pInput->IsKeyPressed(Key::W));
	Frame();
	CHECK_FALSE(pInput->IsKeyClicked(Key::W, Input::ActiveState::RISING_EDGE));
	CHECK_FALSE(pInput->IsKeyClicked(Key::W, Input::ActiveState::FALLING_EDGE));
}

TEST_CASE_METHOD(InputFixture, "Input routes", "[input]")
{
	Input* pInput = Input::Get().get();

	SECTION("The UI has the input")
	{
		Input::SimulateCursorPos(10.f, 20.f);
		Input::SimulateKeyEvent(Key::W, Press);
		Input::SimulateMouseButtonEvent(MB::LEFT, Press);
		Frame();
		REQUIRE(pInput->IsKeyPressed(Key::W));

		pInput->SetRoute(Input::Route::UI);
		// What was held is released once.
		CHECK_FALSE(pInput->IsKeyPressed(Key::W));
		CHECK(pInput->IsKeyClicked(Key::W));
		CHECK_FALSE(pInput->IsMBPressed(MB::LEFT));
		pInput->SetRoute(Input::Route::UI); // Again: nothing changes.
		Frame();
		CHECK_FALSE(pInput->IsKeyClicked(Key::W));

		Input::SimulateKeyEvent(Key::A, Press);
		Input::SimulateMouseButtonEvent(MB::RIGHT, Press);
		Input::SimulateScroll(0.f, 3.f);
		Input::SimulateCursorPos(50.f, 60.f);
		pInput->PreUpdate();
		CHECK_FALSE(pInput->IsKeyPressed(Key::A));
		CHECK_FALSE(pInput->IsMBPressed(MB::RIGHT));
		CHECK(pInput->GetScrollDelta() == glm::vec2(0.f));
		CHECK(pInput->GetCursorDelta() == glm::vec2(0.f));
		CHECK(pInput->GetMousePos() == glm::vec2(10.f, 20.f));
		pInput->PostUpdate(1.f / 60.f);

		// Back to the game, from where the cursor is and without a jump.
		pInput->SetRoute(Input::Route::Game);
		CHECK(pInput->GetMousePos() == glm::vec2(50.f, 60.f));
		pInput->PreUpdate();
		CHECK(pInput->GetCursorDelta() == glm::vec2(0.f));
		// The release of what was pressed in the UI is not a click for the game.
		Input::SimulateKeyEvent(Key::A, Release);
		Input::SimulateMouseButtonEvent(MB::RIGHT, Release);
		CHECK_FALSE(pInput->IsKeyClicked(Key::A));
		CHECK_FALSE(pInput->IsMBClicked(MB::RIGHT));
		Input::SimulateKeyEvent(Key::A, Press);
		CHECK(pInput->IsKeyPressed(Key::A));
	}

	SECTION("The game has it, inside its picture")
	{
		pInput->SetRoute(Input::Route::Game);
		pInput->SetView(glm::vec2(100.f, 50.f), glm::vec2(200.f, 100.f));

		Input::SimulateCursorPos(150.f, 125.f);
		CHECK(pInput->GetMousePosInView() == glm::vec2(0.25f, 0.75f));
		Input::SimulateMouseButtonEvent(MB::LEFT, Press);
		Input::SimulateScroll(0.f, 1.f);
		CHECK(pInput->IsMBPressed(MB::LEFT));
		CHECK(pInput->GetScrollDelta() == glm::vec2(0.f, 1.f));
		Frame();

		// Outside: no new presses, but the release of the held button and the keys.
		Input::SimulateCursorPos(99.f, 60.f);
		Input::SimulateMouseButtonEvent(MB::RIGHT, Press);
		Input::SimulateScroll(0.f, 1.f);
		CHECK_FALSE(pInput->IsMBPressed(MB::RIGHT));
		CHECK(pInput->GetScrollDelta() == glm::vec2(0.f));
		Input::SimulateMouseButtonEvent(MB::LEFT, Release);
		CHECK_FALSE(pInput->IsMBPressed(MB::LEFT));
		Input::SimulateKeyEvent(Key::W, Press);
		CHECK(pInput->IsKeyPressed(Key::W));
	}
}
