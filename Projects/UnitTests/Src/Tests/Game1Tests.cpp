#include "Catch2/catch_amalgamated.hpp"

#include "TestEnvironment.h"
#include "Components.h"
#include "Audio/AudioSystem.h"
#include "Core/Config.h"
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
			Config::Map = VMap(); // What the player kept.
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
			Config::Map = VMap();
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
	CHECK(registry.Get<TransformComponent>(touched).scale.x < 0.9f); // One can see that it is hurt.
	CHECK(registry.Get<TransformComponent>(distant).scale.x == 1.f);
	CHECK(registry.Get<HealthComponent>(distant).health == 100.f);
	CHECK(scope.GetHealth() == 90.f);
	CHECK(scope.GetScore().kills == 0);

	// The color comes back.
	scope.MoveMouse(glm::vec2(-600.f, 0.f));
	scope.Run(0.5f);
	CHECK(registry.Get<SpriteComponent>(touched).color == red);
	scope.MoveMouse(glm::vec2(0.f));

	// The second hit kills it, which costs nothing. Its bits fly off, slow down, and are picked up.
	scope.Run(1.5f);
	CHECK_FALSE(scope.GetLevel().IsValid(touched));
	CHECK(scope.GetScore().kills == 1);
	CHECK(scope.GetHealth() == 90.f);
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
	CHECK(scope.GetHealth() == 100.f); // 90 and 2 for each.
}

TEST_CASE("Game1: bits heal up to full health", "[Game1]")
{
	GameScope scope;
	scope.GetRegistry().Get<HealthComponent>(scope.GetLevel().FindEntity("Player")).health = 97.f;
	for (int i = 0; i < 5; ++i)
	{
		const ECS::Entity bit = scope.GetLevel().CreateEntity("Bit", scope.layer);
		scope.GetRegistry().Add<SpriteComponent>(bit);
		scope.GetRegistry().Add<BitComponent>(bit);
	}
	scope.Play();
	scope.Run(0.1f);
	CHECK(scope.GetScore().bits == 5);
	CHECK(scope.GetHealth() == 100.f);
}

TEST_CASE("Game1: the player shows when it attacks", "[Game1]")
{
	GameScope scope;
	scope.Play();
	const auto getAlpha = [&]() { return scope.GetRegistry().Get<SpriteComponent>(scope.player).color.a; };
	const float start = getAlpha();
	CHECK(start < 0.4f);
	scope.Run(0.75f);
	const float middle = getAlpha();
	CHECK(middle > start + 0.2f);
	scope.Run(0.7f);
	CHECK(getAlpha() > middle + 0.2f);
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

TEST_CASE("Game1: a spawner that starts later and gets faster", "[Game1]")
{
	GameScope scope;
	const ECS::Entity entity = scope.GetLevel().CreateEntity("Spawner", scope.layer);
	EnemySpawnerComponent& spawner = scope.GetRegistry().Add<EnemySpawnerComponent>(entity);
	spawner.speed = 10.f; // They stay.
	spawner.enemies = { "Square.prefab.json" };
	spawner.startAfter = 5.f;
	spawner.interval = 2.f;
	spawner.finalInterval = 0.5f;
	spawner.rampTime = 10.f;
	scope.GetRegistry().Remove<PlayerComponent>(scope.GetLevel().FindEntity("Player"));
	scope.Play();
	scope.Run(6.f);
	CHECK(scope.Count<EnemyComponent>() == 0);
	scope.Run(1.f);
	CHECK(scope.Count<EnemyComponent>() == 1);
	scope.Run(13.f);
	const size_t before = scope.Count<EnemyComponent>();
	scope.Run(10.f);
	const size_t count = scope.Count<EnemyComponent>() - before;
	CHECK(count >= 19);
	CHECK(count <= 20);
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
	CHECK(prefabs == std::vector<std::string>{ "Bit.prefab.json", "Circle.prefab.json", "Dart.prefab.json", "Giant.prefab.json", "Square.prefab.json" });
	for (const std::string& name : prefabs)
	{
		LevelLoadResult prefab = Prefabs::LoadFile(name);
		REQUIRE(prefab);
		CHECK(prefab.warnings.empty());
		const size_t enemies = name == "Bit.prefab.json" ? 0 : 1;
		CHECK(prefab.pLevel->GetRegistry().Count<EnemyComponent>() == enemies);
		CHECK(prefab.pLevel->GetRegistry().Count<HealthComponent>() == enemies);
		CHECK(prefab.pLevel->GetRegistry().Count<BitComponent>() == 1 - enemies);
	}

	std::vector<std::string> warnings;
	REQUIRE(scope.pScenes->LoadLevel("Main", nullptr, &warnings));
	CHECK(warnings.empty());
	CHECK(scope.Count<EnemySpawnerComponent>() == 4);
	scope.GetRegistry().Each<EnemySpawnerComponent>([](ECS::Entity, EnemySpawnerComponent& spawner)
		{
			CHECK(spawner.enemies.size() == 1);
			for (const std::string& enemy : spawner.enemies)
				CHECK_FALSE(Prefabs::Get(enemy)->isMissing);
		});

	// What refers to an entity finds it, with the component it needs.
	const Level& level = scope.GetLevel();
	const ECS::Registry& registry = scope.GetRegistry();
	const PlayerComponent& player = registry.Get<PlayerComponent>(level.FindEntity("Player"));
	for (const EntityRef sound : { player.killSound, player.pickupSound, player.gameOverSound })
	{
		REQUIRE(level.Resolve(sound));
		CHECK(registry.Has<SoundComponent>(level.Resolve(sound)));
	}
	const HudComponent& hud = registry.Get<HudComponent>(level.FindEntity("HUD"));
	const MenuComponent& pause = registry.Get<MenuComponent>(level.FindEntity("Pause Menu"));
	CHECK(pause.isPauseMenu);
	for (const EntityRef text : { hud.kills, hud.health, hud.bits, hud.result, hud.best, pause.music, pause.sounds })
	{
		REQUIRE(level.Resolve(text));
		CHECK(registry.Has<TextComponent>(level.Resolve(text)));
	}
}

namespace
{
	struct PlayedGame
	{
		float seconds = 0.f;
		uint32 kills = 0;
		bool isOver = false;
	};

	// Two players of the real level. One stays in the middle. The other goes to what it can kill for free or for little,
	// picks up bits, and is not faster than a hand.
	PlayedGame PlayGame(bool isCareful, float longest)
	{
		GameScope scope;
		REQUIRE(scope.pScenes->LoadLevel("Main"));
		scope.Play();
		glm::vec2 hand(0.f);
		PlayedGame result;
		while (result.seconds < longest && scope.GetHealth() > 0.f)
		{
			if (isCareful)
			{
				const float health = scope.GetHealth();
				const PlayerComponent& player = scope.GetRegistry().Get<PlayerComponent>(scope.player);
				const float untilAttack = player.isAttacking ? 1.5f : player.attackInterval - player.timer;
				// The best of some places, for the attack or for bits until then.
				glm::vec2 best = hand;
				float bestValue = std::numeric_limits<float>::lowest();
				for (int x = -4; x <= 4; ++x)
					for (int y = -2; y <= 2; ++y)
					{
						const glm::vec2 place(x * 200.f, y * 200.f);
						float value = glm::length(place - hand) * -0.002f;
						scope.GetRegistry().Each<EnemyComponent, HealthComponent, TransformComponent, VelocityComponent, SpriteComponent>(
							[&](ECS::Entity, EnemyComponent& enemy, HealthComponent& enemyHealth, TransformComponent& transform, VelocityComponent& velocity, SpriteComponent& sprite)
							{
								const glm::vec2 distance = glm::abs(glm::vec2(transform.position) + velocity.velocity * untilAttack - place);
								const float reach = 81.f + sprite.size.x * 0.5f;
								if (untilAttack < 0.5f && distance.x < reach && distance.y < reach)
									value += enemyHealth.health <= 50.f ? 10.f + enemy.bits : health > enemy.attack * 2.f ? 5.f - enemy.attack * 0.3f : -100.f;
							});
						scope.GetRegistry().Each<BitComponent, TransformComponent>([&](ECS::Entity, BitComponent&, TransformComponent& transform)
							{
								const glm::vec2 distance = glm::abs(glm::vec2(transform.position) - place);
								if (distance.x < 85.f && distance.y < 85.f)
									value += health < 100.f ? 1.f : 0.1f;
							});
						if (value > bestValue)
						{
							bestValue = value;
							best = place;
						}
					}
				const glm::vec2 way = best - hand;
				hand += way * std::min(1.f, 100.f / std::max(glm::length(way), 0.001f)); // 1000 units per second.
				scope.MoveMouse(hand);
			}
			scope.Run(0.1f);
			result.seconds += 0.1f;
			result.kills = scope.GetScore().kills;
		}
		result.isOver = scope.GetHealth() <= 0.f;
		return result;
	}
}

TEST_CASE("Game1: a careful player does better", "[Game1]")
{
	const PlayedGame idle = PlayGame(false, 40.f);
	const PlayedGame careful = PlayGame(true, 40.f);
	INFO(std::format("idle: {:.0f} s, {} kills. careful: {:.0f} s, {} kills", idle.seconds, idle.kills, careful.seconds, careful.kills));
	CHECK(idle.seconds > 10.f);
	CHECK(careful.seconds > 20.f);
	CHECK(careful.kills > idle.kills);
}

// Only when asked for, in Release: it takes minutes. Run it with -s after changing the numbers of the game.
TEST_CASE("Game1: the balance", "[.][Game1Balance]")
{
	std::string games;
	for (const bool isCareful : { false, true, true, true })
	{
		const PlayedGame game = PlayGame(isCareful, 600.f);
		games += std::format("{}: {:.0f} s, {} kills\n", isCareful ? "careful" : "idle", game.seconds, game.kills);
		CHECK(game.isOver); // It ends.
	}
	INFO(games);
	CHECK_FALSE(games.empty());
}

TEST_CASE("Game1: game over and starting again", "[Game1]")
{
	GameScope scope;
	scope.AddEnemy(glm::vec2(0.f), 60.f, 1000.f);
	scope.AddEnemy(glm::vec2(10.f), 60.f, 1000.f);
	scope.AddEnemy(glm::vec2(10.f), 60.f, 50.f);
	Saved::SetBestKills(1);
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
	CHECK(scope.GetText("Best") == "");

	// Turning the music off, by keys: it is below, and Quit is below that.
	AudioSystem* pAudio = AudioSystem::Get();
	const auto getLabel = [&](const std::string& button)
		{
			return scope.GetRegistry().Get<TextComponent>(scope.GetLevel().GetChildren(scope.GetLevel().FindEntity(button))[0]).text;
		};
	scope.PressKey(Key::DOWN);
	if (scope.GetFocus() == "Sounds")
		scope.PressKey(Key::LEFT);
	CHECK(scope.GetFocus() == "Music");
	CHECK(getLabel("Music") == "Music: On");
	scope.PressKey(Key::ENTER);
	CHECK(getLabel("Music") == "Music: Off");
	CHECK(getLabel("Sounds") == "Sounds: On");
	CHECK_FALSE(Saved::IsMusicOn());
	CHECK(pAudio->GetGroupVolume(SoundGroup::Music) == 0.f);
	CHECK(pAudio->GetGroupVolume(SoundGroup::Effects) == 1.f);

	scope.PressKey(Key::DOWN);
	CHECK(scope.GetFocus() == "Quit");
	CHECK_FALSE(scenes.TakeQuitRequest());
	scope.PressKey(Key::ENTER);
	CHECK(scenes.TakeQuitRequest());
	CHECK_FALSE(scenes.TakeQuitRequest());
	scope.PressKey(Key::UP);
	scope.PressKey(Key::UP);
	CHECK(scope.GetFocus() == "Play");

	// With a new score.
	scope.PressKey(Key::SPACE);
	REQUIRE(scope.GetLevel().FindEntity("Player"));
	CHECK(scope.GetScore().kills == 0);
	CHECK(scope.GetText("Kills") == "Kills: 0");
	CHECK(scope.GetText("Health") == "100");
	CHECK(scope.GetFocus() == "");
	CHECK(pAudio->GetGroupVolume(SoundGroup::Music) == 0.f); // Still.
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
			CHECK(Saved::GetBestKills() == 3);
			CHECK(scope.GetText("Health") == "0");
			CHECK(scope.GetFocus() == "Play Again");
		};
	die();
	CHECK(scope.GetText("Best") == "A new best!");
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
	CHECK(scope.GetText("Best") == "Best: 3 kills");
	const glm::vec2 menuButton(0.f, -185.f);
	scope.MoveMouse(menuButton);
	Input::SimulateMouseButtonEvent(MB::LEFT, 1);
	scope.Run(Step);
	CHECK(scope.GetLevel().GetName() == "Main");
	CHECK(scope.GetFocus() == "Main Menu");
	Input::SimulateMouseButtonEvent(MB::LEFT, 0);
	scope.Run(2.f * Step);
	CHECK(scope.GetLevel().GetName() == "Menu");
	CHECK(scope.GetText("Best") == "Best: 3 kills");

	// The volume from before the game.
	scenes.StopPlaying();
	CHECK(pAudio->GetGroupVolume(SoundGroup::Music) == 1.f);
}

TEST_CASE("Game1: pausing", "[Game1][UI]")
{
	GameScope scope;
	SceneManager& scenes = *scope.pScenes;
	REQUIRE(scenes.LoadLevel("Main"));
	scope.Play();
	scope.Run(3.f);
	REQUIRE(scope.Count<EnemyComponent>() > 0);
	const auto isShown = [&]() { return scope.GetRegistry().Get<UIElementComponent>(scope.GetLevel().FindEntity("Pause Menu")).visible; };
	const auto getEnemies = [&]()
		{
			std::vector<glm::vec3> positions;
			scope.GetRegistry().Each<EnemyComponent, TransformComponent>([&](ECS::Entity, EnemyComponent&, TransformComponent& transform) { positions.push_back(transform.position); });
			return positions;
		};
	const auto getPlayer = [&]() { return scope.GetRegistry().Get<TransformComponent>(scope.GetLevel().FindEntity("Player")).position; };
	CHECK_FALSE(isShown());

	// Nothing moves, also not the player with the mouse.
	scope.PressKey(Key::ESCAPE);
	CHECK(isShown());
	CHECK(scenes.IsTimeStopped());
	CHECK(scope.GetFocus() == "Resume");
	const std::vector<glm::vec3> enemies = getEnemies();
	const glm::vec3 player = getPlayer();
	scope.MoveMouse(glm::vec2(-700.f, 300.f));
	scope.Run(3.f);
	CHECK(getEnemies() == enemies);
	CHECK(getPlayer() == player);

	// With the button, and with the key again.
	scope.PressKey(Key::ENTER);
	CHECK_FALSE(isShown());
	CHECK_FALSE(scenes.IsTimeStopped());
	CHECK(getEnemies() != enemies);
	scope.PressKey(Key::P);
	CHECK(scenes.IsTimeStopped());
	scope.PressKey(Key::P);
	CHECK_FALSE(scenes.IsTimeStopped());
	CHECK_FALSE(isShown());

	// The menu it leads to is not paused.
	scope.PressKey(Key::P);
	scope.PressKey(Key::UP); // To the last one, or nowhere.
	for (int i = 0; i < 3 && scope.GetFocus() != "Main Menu"; ++i)
		scope.PressKey(Key::DOWN);
	REQUIRE(scope.GetFocus() == "Main Menu");
	scope.PressKey(Key::ENTER);
	CHECK(scope.GetLevel().GetName() == "Menu");
	CHECK_FALSE(scenes.IsTimeStopped());

	// Not after the game is over.
	REQUIRE(scenes.LoadLevel("Main"));
	scope.Run(Step);
	scope.GetRegistry().Get<HealthComponent>(scope.GetLevel().FindEntity("Player")).health = -5.f;
	scope.Run(2.f * Step);
	scope.PressKey(Key::P);
	CHECK_FALSE(scenes.IsTimeStopped());
}
