#include "Catch2/catch_amalgamated.hpp"

#include "TestEnvironment.h"
#include "Components.h"
#include "Core/Engine.h"
#include "Core/Input.h"
#include "Core/InputActions.h"
#include "Game1Module.h"
#include "Scene/Camera.h"
#include "Scene/Level.h"
#include "Scene/Prefab.h"
#include "Scene/SceneManager.h"
#include "Scene/UISystem.h"

// The rules of Game1 (Projects/Games/Game1/Module), without a window or sound.
using namespace RS;
using namespace Game1;

namespace
{
	constexpr float Step = 1.f / 60.f;

	struct GameScope
	{
		SceneManager* pScenes = SceneManager::Get();
		ECS::Entity player;
		LayerId layer = InvalidLayerId;
		std::string previousData = Engine::GetDataFilePath(false);

		GameScope()
		{
			Engine::SetDataFilePath(std::string(RS_TEST_ENGINE_ASSETS_PATH) + "../Projects/Games/Game1/Assets/"); // Its prefabs.
			Input::ResetState();
			Input::Get()->SetView(glm::vec2(0.f), glm::vec2(1920.f, 1080.f));
			MoveMouse(glm::vec2(0.f));
			pScenes->Init(&GetModule());

			Level& level = pScenes->NewLevel("Game");
			level.GetSettings().dimension = LevelDimension::TwoD;
			layer = level.GetLayers()[0].id;
			ECS::Registry& registry = level.GetRegistry();
			const ECS::Entity entity = level.CreateEntity("Player", layer);
			registry.Add<SpriteComponent>(entity).size = glm::vec2(162.f);
			registry.Add<PlayerComponent>(entity);
			registry.Add<HealthComponent>(entity);
			registry.Add<CameraComponent>(level.CreateEntity("Camera", layer)) = MakeDefaultCamera(LevelDimension::TwoD);
		}
		~GameScope()
		{
			pScenes->Release();
			Input::ResetState();
			Engine::SetDataFilePath(previousData);
		}

		Level& GetLevel() { return *pScenes->GetActiveLevel(); }
		ECS::Registry& GetRegistry() { return GetLevel().GetRegistry(); }

		// Before Play, which keeps the entities.
		ECS::Entity AddEnemy(const glm::vec2& position, float attack = 10.f, float health = 100.f)
		{
			const ECS::Entity entity = GetLevel().CreateEntity("Enemy", layer);
			GetRegistry().Get<TransformComponent>(entity).position = glm::vec3(position, 0.f);
			GetRegistry().Add<SpriteComponent>(entity).color = glm::vec4(1.f, 0.f, 0.f, 1.f);
			GetRegistry().Add<EnemyComponent>(entity).attack = attack;
			GetRegistry().Add<HealthComponent>(entity).health = health;
			return entity;
		}
		// To a point in the level. The camera is in the middle, and the picture is as large as what it sees.
		static void MoveMouse(const glm::vec2& position) { Input::SimulateCursorPos(position.x + 960.f, 540.f - position.y); }

		void Play()
		{
			GetLevel().Update(0.f); // World transforms, as after loading.
			pScenes->StartPlaying();
			player = GetLevel().FindEntity("Player");
			Run(Step);
		}
		void Run(float seconds)
		{
			for (float time = 0.f; time < seconds - Step * 0.5f; time += Step)
			{
				Input::Get()->PreUpdate();
				InputActions::Update();
				InputActions::BeginFixedUpdate();
				pScenes->FixedUpdate(Step);
				InputActions::EndFixedUpdate();
				pScenes->Update(Step);
				Input::Get()->PostUpdate(Step);
			}
		}
		template<typename T>
		size_t Count()
		{
			return GetRegistry().GetEntitiesWith<T>().size();
		}
		void PressKey(Key key)
		{
			Input::SimulateKeyEvent(key, 1);
			Run(Step);
			Input::SimulateKeyEvent(key, 0);
			Run(Step);
		}
		const std::string& GetText(const std::string& entity) { return GetRegistry().Get<TextComponent>(GetLevel().FindEntity(entity)).text; }
		std::string GetFocus()
		{
			const ECS::Entity focus = UISystem::GetFocus(GetLevel());
			return focus ? GetLevel().GetEntityName(focus) : "";
		}
		float GetHealth() { return GetRegistry().Get<HealthComponent>(player).health; }
		Score GetScore() { return pScenes->GetGameState().Get<Score>(); }
	};
}

TEST_CASE("Game1: the player follows the mouse", "[Game1]")
{
	GameScope scope;
	scope.MoveMouse(glm::vec2(300.f, -200.f));
	scope.Play();
	const auto getPosition = [&]() { return scope.GetRegistry().Get<TransformComponent>(scope.player).position; };
	CHECK(glm::length(getPosition() - glm::vec3(300.f, -200.f, 0.f)) < 0.1f);

	// Not while it attacks. It is not drawn then either.
	scope.Run(1.5f);
	CHECK(scope.GetRegistry().Get<PlayerComponent>(scope.player).isAttacking);
	CHECK_FALSE(scope.GetRegistry().Get<SpriteComponent>(scope.player).visible);
	scope.MoveMouse(glm::vec2(0.f));
	scope.Run(0.1f);
	CHECK(getPosition().x > 299.f);
	scope.Run(0.4f);
	CHECK(glm::length(getPosition()) < 0.1f);
	CHECK(scope.GetRegistry().Get<SpriteComponent>(scope.player).visible);
}

TEST_CASE("Game1: attacks", "[Game1]")
{
	GameScope scope;
	const ECS::Entity touched = scope.AddEnemy(glm::vec2(100.f, 0.f));
	const ECS::Entity distant = scope.AddEnemy(glm::vec2(500.f, 0.f), 40.f);
	scope.Play();
	ECS::Registry& registry = scope.GetRegistry();
	const glm::vec4 red(1.f, 0.f, 0.f, 1.f);
	CHECK(registry.Get<SpriteComponent>(touched).color != red);
	CHECK(registry.Get<SpriteComponent>(distant).color == red);
	CHECK(scope.GetHealth() == 100.f);

	// One hit per attack.
	scope.Run(1.7f);
	CHECK(registry.Get<HealthComponent>(touched).health == 50.f);
	CHECK(registry.Get<HealthComponent>(distant).health == 100.f);
	CHECK(scope.GetHealth() == 90.f);
	CHECK(scope.GetScore().kills == 0);

	// The color comes back.
	scope.MoveMouse(glm::vec2(-600.f, 0.f));
	scope.Run(0.5f);
	CHECK(registry.Get<SpriteComponent>(touched).color == red);
	scope.MoveMouse(glm::vec2(0.f));

	// The second hit kills it. Its bits fly off, slow down, and are picked up.
	scope.Run(1.5f);
	CHECK_FALSE(scope.GetLevel().IsValid(touched));
	CHECK(scope.GetScore().kills == 1);
	CHECK(scope.GetHealth() == 80.f);
	CHECK(scope.Count<BitComponent>() == 5);
	CHECK(scope.GetScore().bits == 0);
	scope.MoveMouse(glm::vec2(-600.f, 0.f));
	scope.Run(5.f);
	CHECK(scope.Count<BitComponent>() == 5);
	registry.Each<BitComponent, TransformComponent, VelocityComponent>([](ECS::Entity, BitComponent&, TransformComponent& transform, VelocityComponent& velocity)
		{
			CHECK(velocity.velocity == glm::vec2(0.f));
			transform.position = glm::vec3(-600.f, 0.f, 0.f);
		});
	scope.Run(0.1f);
	CHECK(scope.Count<BitComponent>() == 0);
	CHECK(scope.GetScore().bits == 5);
	CHECK(scope.GetScore().kills == 1);
}

TEST_CASE("Game1: the spawner", "[Game1]")
{
	GameScope scope;
	EnemySpawnerComponent& spawner = scope.GetRegistry().Add<EnemySpawnerComponent>(scope.GetLevel().CreateEntity("Spawner", scope.layer));
	spawner.speed = 300.f;
	spawner.enemies = { "Square.prefab.json" };
	scope.GetRegistry().Remove<PlayerComponent>(scope.GetLevel().FindEntity("Player")); // Nobody kills them.
	scope.Play();

	scope.Run(3.1f);
	CHECK(scope.Count<EnemyComponent>() == 3);
	scope.GetRegistry().Each<EnemyComponent, TransformComponent, VelocityComponent>([](ECS::Entity, EnemyComponent&, TransformComponent& transform, VelocityComponent& velocity)
		{
			CHECK(glm::length(transform.position) < 1200.f);
			CHECK(glm::dot(glm::vec2(transform.position), velocity.velocity) < 0.f); // Inwards.
			CHECK(std::abs(glm::length(velocity.velocity) - 300.f) < 0.1f);
		});

	// They cross the circle in at most 8 seconds and are then removed.
	scope.Run(20.f);
	CHECK(scope.Count<EnemyComponent>() <= 9);
	CHECK(scope.Count<EnemyComponent>() >= 6);
}

TEST_CASE("Game1: keys and a gamepad", "[Game1]")
{
	GameScope scope;
	scope.AddEnemy(glm::vec2(500.f, 0.f), 1000.f);
	scope.Play();
	const auto getPosition = [&]() { return glm::vec2(scope.GetRegistry().Get<TransformComponent>(scope.player).position); };
	const float speed = scope.GetRegistry().Get<PlayerComponent>(scope.player).moveSpeed;
	const auto isNear = [](const glm::vec2& a, const glm::vec2& b) { return glm::length(a - b) < 1.f; };

	// It stays when the key is let go: the mouse has not moved.
	Input::SimulateKeyEvent(Key::A, 1);
	scope.Run(0.1f);
	Input::SimulateKeyEvent(Key::A, 0);
	scope.Run(0.1f);
	CHECK(isNear(getPosition(), glm::vec2(speed * -0.1f, 0.f)));

	GamepadState gamepad;
	gamepad.axes[(size_t)GamepadAxis::LeftStickX] = 1.f;
	Input::SimulateGamepad(gamepad);
	scope.Run(0.1f);
	CHECK(isNear(getPosition(), glm::vec2(0.f)));
	// Not out of the picture.
	gamepad.axes[(size_t)GamepadAxis::LeftStickY] = 1.f;
	Input::SimulateGamepad(gamepad);
	scope.Run(1.2f);
	CHECK(isNear(getPosition(), glm::vec2(960.f, 540.f)));
	// The mouse takes over again when it moves.
	Input::SimulateGamepad(GamepadState());
	scope.Run(0.8f);
	scope.MoveMouse(glm::vec2(500.f, 0.f));
	scope.Run(Step);
	CHECK(isNear(getPosition(), glm::vec2(500.f, 0.f)));
}

TEST_CASE("Game1: its level and prefabs", "[Game1]")
{
	GameScope scope;
	const std::vector<std::string> prefabs = Prefabs::ListFiles();
	CHECK(prefabs == std::vector<std::string>{ "Circle.prefab.json", "Square.prefab.json" });
	for (const std::string& name : prefabs)
	{
		LevelLoadResult prefab = Prefabs::LoadFile(name);
		REQUIRE(prefab);
		CHECK(prefab.warnings.empty());
		CHECK(prefab.pLevel->GetRegistry().Count<EnemyComponent>() == 1);
		CHECK(prefab.pLevel->GetRegistry().Count<HealthComponent>() == 1);
	}

	std::vector<std::string> warnings;
	REQUIRE(scope.pScenes->LoadLevel("Main", nullptr, &warnings));
	CHECK(warnings.empty());
	const ECS::Entity entity = scope.GetLevel().FindEntity("Enemy Spawner");
	REQUIRE(entity);
	const std::vector<std::string> enemies = scope.GetRegistry().Get<EnemySpawnerComponent>(entity).enemies;
	CHECK(enemies.size() == 5);
	for (const std::string& enemy : enemies)
		CHECK_FALSE(Prefabs::Get(enemy)->isMissing);
}

TEST_CASE("Game1: game over and starting again", "[Game1]")
{
	GameScope scope;
	scope.AddEnemy(glm::vec2(0.f), 60.f, 1000.f);
	scope.AddEnemy(glm::vec2(10.f), 60.f, 50.f);
	scope.Play();
	scope.Run(1.7f);
	CHECK(scope.GetHealth() == -20.f);
	CHECK(scope.GetScore().kills == 1);
	CHECK_FALSE(scope.GetRegistry().Get<SpriteComponent>(scope.player).visible);
	scope.Run(5.f);
	CHECK(scope.GetHealth() == -20.f); // No more attacks.
}

TEST_CASE("Game1: its menu, HUD and game over screen", "[Game1][UI]")
{
	GameScope scope;
	SceneManager& scenes = *scope.pScenes;
	std::vector<std::string> warnings;
	REQUIRE(scenes.LoadLevel("Menu", nullptr, &warnings));
	CHECK(warnings.empty());
	scenes.StartPlaying();
	scenes.GetGameState().Get<Score>() = { .kills = 7, .bits = 9 };
	scope.Run(Step);
	CHECK(scope.GetFocus() == "Play");
	scope.PressKey(Key::DOWN);
	CHECK(scope.GetFocus() == "Quit");
	CHECK_FALSE(scenes.TakeQuitRequest());
	scope.PressKey(Key::ENTER);
	CHECK(scenes.TakeQuitRequest());
	CHECK_FALSE(scenes.TakeQuitRequest());
	scope.PressKey(Key::UP);

	// With a new score.
	scope.PressKey(Key::SPACE);
	REQUIRE(scope.GetLevel().FindEntity("Player"));
	CHECK(scope.GetScore().kills == 0);
	CHECK(scope.GetText("Kills") == "Kills: 0");
	CHECK(scope.GetText("Health") == "100");
	CHECK(scope.GetFocus() == "");
	const auto isOver = [&]() { return scope.GetRegistry().Get<UIElementComponent>(scope.GetLevel().FindEntity("Game Over")).visible; };
	const auto getBar = [&]() { return scope.GetRegistry().Get<UIProgressBarComponent>(scope.GetLevel().FindEntity("Health Bar")).value; };
	CHECK_FALSE(isOver());
	CHECK(getBar() == 1.f);

	const auto die = [&]()
		{
			scope.player = scope.GetLevel().FindEntity("Player");
			scenes.GetGameState().Get<Score>().kills = 3;
			scope.GetRegistry().Get<HealthComponent>(scope.player).health = 25.f;
			scope.Run(Step);
			CHECK(getBar() == 0.25f);
			CHECK(scope.GetText("Health") == "25");
			scope.GetRegistry().Get<HealthComponent>(scope.player).health = -5.f;
			scope.Run(2.f * Step);
			CHECK(isOver());
			CHECK(scope.GetText("Result") == "3 kills, 0 bits");
			CHECK(scope.GetText("Health") == "0");
			CHECK(scope.GetFocus() == "Play Again");
		};
	die();
	const uint64 generation = scenes.GetLevelGeneration();
	GamepadState gamepad;
	gamepad.buttons[(size_t)GamepadButton::A] = true;
	Input::SimulateGamepad(gamepad);
	scope.Run(2.f * Step);
	Input::SimulateGamepad(GamepadState());
	scope.Run(Step);
	CHECK(scenes.GetLevelGeneration() == generation + 1);
	CHECK_FALSE(isOver());
	CHECK(scope.GetScore().kills == 0);
	CHECK(getBar() == 1.f);

	// With the mouse: the button is a little below the middle of the picture.
	die();
	const glm::vec2 menuButton(0.f, -160.f);
	scope.MoveMouse(menuButton);
	Input::SimulateMouseButtonEvent(MB::LEFT, 1);
	scope.Run(Step);
	CHECK(scope.GetLevel().GetName() == "Main");
	CHECK(scope.GetFocus() == "Main Menu");
	Input::SimulateMouseButtonEvent(MB::LEFT, 0);
	scope.Run(2.f * Step);
	CHECK(scope.GetLevel().GetName() == "Menu");
}
