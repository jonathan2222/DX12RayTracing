#include "Catch2/catch_amalgamated.hpp"

#include "TestEnvironment.h"
#include "Core/FixedTimestep.h"
#include "Audio/SoundSystem.h"
#include "Physics/ColliderGeometry.h"
#include "Physics/PhysicsSystem.h"
#include "Project/GameModule.h"
#include "Render/AnimationClip.h"
#include "Scene/AnimationSystem.h"
#include "Scene/Level.h"
#include "Scene/LevelSerializer.h"
#include "Scene/SceneManager.h"
#include "Scene/UISystem.h"
#include "Scene/SystemRegistry.h"
#include "Scene/Systems.h"

#include <nlohmann/json.hpp>

#include <process.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <thread>

using namespace RS;

namespace
{
	std::vector<std::string> s_Calls;	// What the logging systems did, in order.

	template<int Id, ECS::SystemPhase Phase>
	class LogSystem : public ECS::System
	{
	public:
		const char* GetName() const override { return "Log"; }
		ECS::SystemPhase GetPhase() const override { return Phase; }
		void OnStart(const ECS::SystemContext& context) override { Log("start", context); }
		void OnStop(const ECS::SystemContext& context) override { Log("stop", context); }
		void FixedUpdate(const ECS::SystemContext& context) override { Log("fixed", context); }
		void Update(const ECS::SystemContext& context) override { Log("update", context); }

	private:
		static void Log(const char* what, const ECS::SystemContext& context)
		{
			CHECK(context.pLevel);
			CHECK(context.isPlaying);
			s_Calls.push_back(what + std::to_string(Id));
		}
	};
	using LateSystem = LogSystem<3, ECS::SystemPhase::Late>;
	using FirstSystem = LogSystem<1, ECS::SystemPhase::Default>;
	using SecondSystem = LogSystem<2, ECS::SystemPhase::Default>;
	using EarlySystem = LogSystem<0, ECS::SystemPhase::Early>;

	class LogModule final : public GameModule
	{
	public:
		const char* GetName() const override { return "Log"; }
		void RegisterComponents() override {}
		void RegisterSystems() override
		{
			SystemRegistry::Register<LateSystem>();
			SystemRegistry::Register<FirstSystem>();
			SystemRegistry::Register<SecondSystem>();
			SystemRegistry::Register<EarlySystem>();
			SystemRegistry::Register<FirstSystem>(); // Does nothing.
		}
	};

	// Calls a function in one phase of the fixed update or the update.
	class FunctionSystem : public ECS::System
	{
	public:
		using Function = std::function<void(const ECS::SystemContext&)>;
		FunctionSystem(ECS::SystemPhase phase, Function fixedUpdate, Function update = nullptr)
			: m_Phase(phase), m_FixedUpdate(std::move(fixedUpdate)), m_Update(std::move(update)) {}
		const char* GetName() const override { return "Function"; }
		ECS::SystemPhase GetPhase() const override { return m_Phase; }
		void FixedUpdate(const ECS::SystemContext& context) override { if (m_FixedUpdate) m_FixedUpdate(context); }
		void Update(const ECS::SystemContext& context) override { if (m_Update) m_Update(context); }

	private:
		ECS::SystemPhase m_Phase;
		Function m_FixedUpdate;
		Function m_Update;
	};

	struct Spawner { int32 value = 0; };
	struct Score { int32 points = 0; };

	float GetWorldX(Level& level, ECS::Entity entity)
	{
		return level.GetRegistry().Get<WorldTransformComponent>(entity).matrix[3].x;
	}

	// Initializes the scene manager, and releases it even when a check stops the test.
	struct SceneScope
	{
		SceneManager* pScenes = SceneManager::Get();
		// Its own for each process, so test runs next to each other do not share files.
		std::filesystem::path folder = std::filesystem::temp_directory_path() / ("RSLevelRuntimeTest" + std::to_string(_getpid()));

		explicit SceneScope(GameModule* pModule = nullptr)
		{
			s_Calls.clear();
			pScenes->Init(pModule);
		}
		~SceneScope()
		{
			pScenes->Release();
			std::error_code ec;
			std::filesystem::remove_all(folder, ec);
		}
		// Saves an empty level with this name and returns its path.
		std::string SaveLevel(const std::string& name)
		{
			const std::string path = (folder / (name + ".level.json")).generic_string();
			pScenes->NewLevel(name);
			REQUIRE(pScenes->SaveActiveLevel(path));
			return path;
		}
	};
}

TEST_CASE("Every level has the module's systems", "[Scene][Runtime]")
{
	LogModule module;
	{
		SceneScope scope(&module);
		const auto CheckSystems = [](Level& level)
		{
			const auto& systems = level.GetSystems().GetSystems();
			REQUIRE(systems.size() == 10);
			CHECK(dynamic_cast<UISystem*>(systems[0].get()));
			CHECK(dynamic_cast<EarlySystem*>(systems[1].get()));
			CHECK(dynamic_cast<PhysicsSystem*>(systems[2].get())); // The game's logic sees this step's result.
			CHECK(dynamic_cast<FirstSystem*>(systems[3].get()));
			CHECK(dynamic_cast<SecondSystem*>(systems[4].get()));
			CHECK(dynamic_cast<AnimationSystem*>(systems[5].get())); // After the logic that chooses what plays.
			CHECK(dynamic_cast<TransformSystem*>(systems[6].get()));
			CHECK(dynamic_cast<PhysicsInterpolationSystem*>(systems[7].get())); // So a camera can follow what is drawn.
			CHECK(dynamic_cast<SoundSystem*>(systems[8].get()));
			CHECK(dynamic_cast<LateSystem*>(systems[9].get()));
		};

		const std::string path = scope.SaveLevel("Systems");
		CheckSystems(*scope.pScenes->GetActiveLevel());
		REQUIRE(scope.pScenes->LoadLevel(path));
		CheckSystems(*scope.pScenes->GetActiveLevel());
		REQUIRE(scope.pScenes->RestoreLevel(LevelSerializer::ToJson(*scope.pScenes->GetActiveLevel()), path, ""));
		CheckSystems(*scope.pScenes->GetActiveLevel());

		// A loaded level runs them in order.
		scope.pScenes->StartPlaying();
		s_Calls.clear();
		scope.pScenes->FixedUpdate(0.1f);
		scope.pScenes->Update(0.1f);
		CHECK(s_Calls == std::vector<std::string>{ "fixed0", "fixed1", "fixed2", "fixed3", "update0", "update1", "update2", "update3" });
	}
	Level level("After");
	CHECK(level.GetSystems().GetSystems().size() == 6);
	CHECK(level.GetSystems().Get<TransformSystem>());
}

TEST_CASE("Systems start and stop with play", "[Scene][Runtime]")
{
	LogModule module;
	SceneScope scope(&module);
	SceneManager& scenes = *scope.pScenes;
	scenes.NewLevel("First");

	// Editing: no game logic.
	scenes.FixedUpdate(0.1f);
	scenes.Update(0.1f);
	CHECK(s_Calls.empty());
	CHECK_FALSE(scenes.IsPlaying());

	scenes.StartPlaying();
	scenes.StartPlaying();
	CHECK(scenes.IsPlaying());
	CHECK(s_Calls == std::vector<std::string>{ "start0", "start1", "start2", "start3" });

	// A level opened while playing: the old one stops at once, the new one starts before its first update.
	s_Calls.clear();
	scenes.NewLevel("Second");
	CHECK(s_Calls == std::vector<std::string>{ "stop3", "stop2", "stop1", "stop0" });
	s_Calls.clear();
	scenes.FixedUpdate(0.1f);
	scenes.FixedUpdate(0.1f);
	CHECK(s_Calls == std::vector<std::string>{ "start0", "start1", "start2", "start3",
		"fixed0", "fixed1", "fixed2", "fixed3", "fixed0", "fixed1", "fixed2", "fixed3" });

	s_Calls.clear();
	scenes.StopPlaying();
	scenes.StopPlaying();
	CHECK(s_Calls == std::vector<std::string>{ "stop3", "stop2", "stop1", "stop0" });
	s_Calls.clear();
	scenes.FixedUpdate(0.1f);
	scenes.Update(0.1f);
	CHECK(s_Calls.empty());
}

TEST_CASE("Fixed updates do not depend on the frame rate", "[Scene][Runtime]")
{
	constexpr float step = 1.f / 60.f;
	for (const int32 framesPerSecond : { 24, 60, 144, 1000 })
	{
		CAPTURE(framesPerSecond);
		Level level("Timing");
		int32 steps = 0;
		float time = 0.f;
		level.GetSystems().Add<FunctionSystem>(ECS::SystemPhase::Default, [&](const ECS::SystemContext& context)
			{
				CHECK(context.deltaTime == step);
				++steps;
			}, [&](const ECS::SystemContext& context) { time += context.deltaTime; });
		level.Start();

		FixedTimestep timestep;
		for (int32 frame = 0; frame < framesPerSecond * 10; ++frame)
		{
			timestep.AddTime(1.f / framesPerSecond);
			for (uint32 i = timestep.TakeSteps(step, 3); i > 0; --i)
				level.FixedUpdate(step);
			level.Update(1.f / framesPerSecond);
		}
		CHECK(time == Catch::Approx(10.f).epsilon(0.001f));
		CHECK(std::abs(steps - 600) <= 1); // The last step may still be waiting, because of rounding.
	}

	// After a long frame the rest is dropped, not caught up later.
	FixedTimestep timestep;
	timestep.AddTime(5.f);
	CHECK(timestep.TakeSteps(step, 3) == 3);
	CHECK(timestep.TakeSteps(step, 3) == 0);
	timestep.AddTime(step * 1.5f);
	CHECK(timestep.TakeSteps(step, 3) == 1);
	CHECK(timestep.TakeSteps(0.f, 3) == 0);
}

TEST_CASE("Systems spawn and destroy entities", "[Scene][Runtime]")
{
	Level level("Spawning");
	const LayerId layer = level.CreateLayer("Default");
	ECS::Registry& registry = level.GetRegistry();
	std::vector<ECS::Entity> spawners;
	for (int32 i = 0; i < 100; ++i)
	{
		spawners.push_back(level.CreateEntity("Spawner", layer));
		registry.Add<Spawner>(spawners.back(), Spawner{ i });
	}

	// Each spawner makes an entity with a child, all with the components being iterated. The even ones are destroyed.
	std::vector<ECS::Entity> spawned, children;
	int32 visited = 0;
	bool active = true;
	level.GetSystems().Add<FunctionSystem>(ECS::SystemPhase::Default, [&](const ECS::SystemContext& context)
		{
			if (!active)
				return;
			LevelCommands& commands = context.pLevel->GetCommands();
			context.registry.Each<Spawner, TransformComponent>([&](ECS::Entity entity, Spawner& spawner, TransformComponent&)
				{
					++visited;
					const ECS::Entity parent = commands.CreateEntity("Spawned", context.pLevel->GetLayerOf(entity));
					commands.Add<TransformComponent>(parent, { .position = glm::vec3((float)spawner.value, 0.f, 0.f) });
					commands.Add<Spawner>(parent, { 1000 + spawner.value });
					const ECS::Entity child = commands.CreateEntity("Child", InvalidLayerId, parent);
					commands.Add<TransformComponent>(child, { .position = glm::vec3(0.5f, 0.f, 0.f) });
					CHECK_FALSE(context.pLevel->IsValid(parent)); // Not in the level yet.
					spawned.push_back(parent);
					children.push_back(child);
					if (spawner.value % 2 == 0)
					{
						commands.DestroyEntity(entity);
						commands.DestroyEntity(entity); // Twice is fine.
						commands.Add<Spawner>(entity); // Skipped: it is gone.
					}
					else
						commands.Remove<Spawner>(entity);
				});
		});
	// Sees what the phase before it spawned, with world transforms.
	int32 seen = 0;
	level.GetSystems().Add<FunctionSystem>(ECS::SystemPhase::Late, [&](const ECS::SystemContext& context)
		{
			for (size_t i = 0; i < spawned.size(); ++i)
			{
				REQUIRE(context.pLevel->IsValid(children[i]));
				const int32 value = context.registry.Get<Spawner>(spawned[i]).value - 1000;
				CHECK(GetWorldX(*context.pLevel, children[i]) == (float)value + 0.5f);
				++seen;
			}
		});

	level.Start();
	level.FixedUpdate(0.1f);
	CHECK(visited == 100);
	CHECK(seen == 100);
	CHECK(level.GetEntityCount() == 50 + 200);
	CHECK(registry.Count<Spawner>() == 100);
	for (int32 i = 0; i < 100; ++i)
		CHECK(level.IsValid(spawners[i]) == (i % 2 != 0));
	CHECK(level.GetParent(children[0]) == spawned[0]);
	CHECK(level.GetLayer(layer)->roots.size() == 50 + 100);

	// Destroying a parent takes its children along.
	active = false;
	level.GetCommands().DestroyEntity(spawned[0]);
	level.GetCommands().DestroyEntity(children[0]);
	spawned.clear();
	level.Update(0.1f);
	CHECK(level.GetEntityCount() == 50 + 198);
	CHECK(level.GetCommands().IsEmpty());
}

TEST_CASE("Level commands", "[Scene][Runtime]")
{
	Level level("Commands");
	const LayerId layer = level.CreateLayer("Default");
	ECS::Registry& registry = level.GetRegistry();
	LevelCommands& commands = level.GetCommands();

	// The parent or the layer is gone by the time the entity is made.
	const ECS::Entity parent = level.CreateEntity("Parent", layer);
	commands.DestroyEntity(parent);
	const ECS::Entity orphan = commands.CreateEntity("Orphan", InvalidLayerId, parent);
	const ECS::Entity homeless = commands.CreateEntity("Homeless", layer + 1);
	commands.Add<Spawner>(orphan);
	commands.Apply();
	CHECK_FALSE(registry.IsValid(orphan));
	CHECK_FALSE(registry.IsValid(homeless));
	CHECK(level.GetEntityCount() == 0);
	CHECK(registry.Count<Spawner>() == 0);

	// Made and destroyed before it was in the level.
	const ECS::Entity brief = commands.CreateEntity("Brief", layer);
	commands.DestroyEntity(brief);
	commands.Apply();
	CHECK_FALSE(registry.IsValid(brief));
	CHECK(level.GetLayer(layer)->roots.empty());

	// A change made by a change waits for the next time.
	int32 runs = 0;
	std::function<void(Level&)> again = [&](Level& target) { ++runs; target.GetCommands().Defer(again); };
	commands.Defer(again);
	commands.Apply();
	CHECK(runs == 1);
	commands.Apply();
	CHECK(runs == 2);

	// An entity that is waiting to be made is not saved.
	commands.CreateEntity("Pending", layer);
	CHECK(LevelSerializer::ToJson(level)["layers"][0]["entities"].empty());
}

TEST_CASE("World transforms are current in every fixed update", "[Scene][Runtime]")
{
	Level level("Moving");
	const ECS::Entity parent = level.CreateEntity("Parent", level.CreateLayer("Default"));
	const ECS::Entity child = level.CreateEntity("Child", InvalidLayerId, parent);
	std::vector<float> before, after;
	level.GetSystems().Add<FunctionSystem>(ECS::SystemPhase::Default, [&](const ECS::SystemContext& context)
		{
			before.push_back(GetWorldX(*context.pLevel, child));
			context.registry.Get<TransformComponent>(parent).position.x += 1.f;
		});
	level.GetSystems().Add<FunctionSystem>(ECS::SystemPhase::Late, [&](const ECS::SystemContext& context)
		{
			after.push_back(GetWorldX(*context.pLevel, child));
		});
	level.Start();
	level.FixedUpdate(0.1f);
	level.FixedUpdate(0.1f);
	CHECK(before == std::vector<float>{ 0.f, 1.f });
	CHECK(after == std::vector<float>{ 1.f, 2.f });
}

TEST_CASE("Level requests", "[Scene][Runtime]")
{
	SceneScope scope;
	SceneManager& scenes = *scope.pScenes;
	const std::string first = scope.SaveLevel("First");
	const std::string second = scope.SaveLevel("Second");
	const std::string third = scope.SaveLevel("Third");
	REQUIRE(scenes.LoadLevel(first));

	std::string request, refusal;
	bool loadDirectly = false;
	const auto AddRequester = [&]()
	{
		scenes.GetActiveLevel()->GetSystems().Add<FunctionSystem>(ECS::SystemPhase::Default, nullptr, [&](const ECS::SystemContext& context)
			{
				if (loadDirectly)
					CHECK_FALSE(scenes.LoadLevel(second, &refusal));
				if (!request.empty())
				{
					scenes.RequestLevel(third);
					scenes.RequestLevel(request); // The last one wins.
				}
				CHECK(scenes.GetActiveLevel() == context.pLevel);
			});
	};
	AddRequester();
	scenes.StartPlaying();

	loadDirectly = true;
	scenes.Update(0.1f);
	CHECK_FALSE(refusal.empty());
	CHECK(scenes.GetActiveLevel()->GetName() == "First");
	loadDirectly = false;

	// One that cannot be loaded keeps the level going.
	request = (scope.folder / "Missing.level.json").generic_string();
	const uint64 generation = scenes.GetLevelGeneration();
	scenes.Update(0.1f);
	CHECK(scenes.GetLevelGeneration() == generation);
	CHECK(scenes.GetActiveLevel()->IsPlaying());

	request = second;
	scenes.Update(0.1f);
	CHECK(scenes.GetActiveLevel()->GetName() == "Second");
	CHECK(scenes.GetActiveLevel()->IsPlaying());

	// Once is enough.
	const uint64 loaded = scenes.GetLevelGeneration();
	scenes.Update(0.1f);
	CHECK(scenes.GetLevelGeneration() == loaded);

	// Stopping drops the request, and goes back to the level that play started with.
	scenes.RequestLevel(third);
	scenes.StopPlaying();
	scenes.Update(0.1f);
	CHECK(scenes.GetActiveLevel()->GetName() == "First");
	CHECK(scenes.GetActiveLevelPath() == first);
}

TEST_CASE("Preloading a level", "[Scene][Runtime]")
{
	SceneScope scope;
	SceneManager& scenes = *scope.pScenes;
	const char* const ColliderFile = "Barrel.fbx";
	const char* const AnimationFile = "WW1Soldier_LowPoly.fbx";
	const std::string first = scope.SaveLevel("First");
	scenes.NewLevel("Second");
	{
		Level& level = *scenes.GetActiveLevel();
		const ECS::Entity entity = level.CreateEntity("Barrel", level.GetLayers().front().id);
		level.GetRegistry().Add<ColliderComponent>(entity, ColliderComponent{ .shape = ColliderShape::Mesh, .mesh = ColliderFile });
	}
	const std::string second = (scope.folder / "Second.level.json").generic_string();
	REQUIRE(scenes.SaveActiveLevel(second));
	REQUIRE(scenes.LoadLevel(first));
	scenes.StartPlaying();
	// Another test may have used them.
	ColliderMeshes::Reload(ColliderFile);
	Animations::Reload(AnimationFile);

	// A level that is not there does not keep anybody waiting.
	scenes.PreloadLevel((scope.folder / "Missing.level.json").generic_string());
	CHECK_FALSE(scenes.IsPreloading());

	scenes.PreloadLevel(second, { AnimationFile });
	REQUIRE(scenes.IsPreloading());
	CHECK(scenes.GetActiveLevel()->GetName() == "First");

	SECTION("The files come while the first level is played")
	{
		for (int i = 0; i < 2000 && scenes.IsPreloading(); ++i)
		{
			scenes.Update(0.01f);
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		CHECK_FALSE(scenes.IsPreloading());
		CHECK(scenes.GetActiveLevel()->GetName() == "First");
		CHECK(ColliderMeshes::IsLoaded(ColliderFile));
		CHECK(Animations::IsLoaded(AnimationFile));
		CHECK_FALSE(Animations::Get(AnimationFile)->clips.empty());
		// There is nothing left to read.
		scenes.PreloadLevel(second, { AnimationFile });
		CHECK_FALSE(scenes.IsPreloading());
	}
	SECTION("Opening the level waits for the rest")
	{
		scenes.RequestLevel(second);
		scenes.Update(0.01f);
		CHECK(scenes.GetActiveLevel()->GetName() == "Second");
		CHECK_FALSE(scenes.IsPreloading());
		CHECK(ColliderMeshes::IsLoaded(ColliderFile));
		CHECK(Animations::IsLoaded(AnimationFile));
	}
	SECTION("Opening another level drops it")
	{
		scenes.RequestLevel(first);
		scenes.Update(0.01f);
		CHECK_FALSE(scenes.IsPreloading());
	}
	SECTION("Stopping drops it")
	{
		scenes.StopPlaying();
		CHECK_FALSE(scenes.IsPreloading());
	}
}

namespace
{
	std::string Dump(SceneManager& scenes) { return LevelSerializer::ToJson(*scenes.GetActiveLevel()).dump(); }

	std::string ReadFile(const std::string& path)
	{
		std::ifstream file(path, std::ios::binary);
		return std::string(std::istreambuf_iterator<char>(file), {});
	}

	// Moves, spawns and destroys in every fixed update.
	class BusySystem : public ECS::System
	{
	public:
		const char* GetName() const override { return "Busy"; }
		void FixedUpdate(const ECS::SystemContext& context) override
		{
			LevelCommands& commands = context.pLevel->GetCommands();
			context.registry.Each<TransformComponent>([&](ECS::Entity entity, TransformComponent& transform)
				{
					transform.position.x += 1.f;
					commands.CreateEntity("Spawned", context.pLevel->GetLayerOf(entity));
					if (context.pLevel->GetEntityName(entity) == "Victim")
						commands.DestroyEntity(entity);
				});
		}
	};

	class BusyModule final : public GameModule
	{
	public:
		const char* GetName() const override { return "Busy"; }
		void RegisterComponents() override {}
		void RegisterSystems() override { SystemRegistry::Register<BusySystem>(); }
	};
}

TEST_CASE("Stop brings back the level", "[Scene][Runtime][Play]")
{
	BusyModule module;
	SceneScope scope(&module);
	SceneManager& scenes = *scope.pScenes;
	const std::string other = scope.SaveLevel("Other");
	const std::string path = scope.SaveLevel("Played");
	const auto AddEntities = [&]()
	{
		Level& level = *scenes.GetActiveLevel();
		const ECS::Entity parent = level.CreateEntity("Parent", level.GetLayers().front().id);
		level.CreateEntity("Victim", InvalidLayerId, parent);
		level.GetRegistry().Add<SpriteComponent>(parent).color = glm::vec4(0.1f, 0.2f, 0.3f, 1.f);
	};
	AddEntities();
	REQUIRE(scenes.SaveActiveLevel());
	const std::string file = ReadFile(path);

	const auto PlayAndStop = [&](const std::string& request)
	{
		const std::string before = Dump(scenes);
		const std::string pathBefore = scenes.GetActiveLevelPath();
		const std::string savedBefore = scenes.GetSavedState();
		const bool unsavedBefore = scenes.HasUnsavedChanges();

		scenes.StartPlaying();
		for (int32 i = 0; i < 3; ++i)
		{
			scenes.FixedUpdate(0.1f);
			scenes.Update(0.1f);
		}
		CHECK_FALSE(scenes.GetActiveLevel()->FindEntity("Victim"));
		CHECK(scenes.GetActiveLevel()->FindEntity("Spawned"));
		CHECK(scenes.HasUnsavedChanges() == unsavedBefore);
		std::string error;
		CHECK_FALSE(scenes.SaveActiveLevel("", &error));
		CHECK_FALSE(error.empty());
		CHECK_FALSE(scenes.SaveActiveLevel(path));
		if (!request.empty())
		{
			scenes.RequestLevel(request);
			scenes.Update(0.1f);
			CHECK(scenes.GetActiveLevel()->GetName() == "Other");
		}
		scenes.StopPlaying();

		CHECK_FALSE(scenes.IsPlaying());
		CHECK_FALSE(scenes.GetActiveLevel()->IsPlaying());
		CHECK(Dump(scenes) == before);
		CHECK(scenes.GetActiveLevelPath() == pathBefore);
		CHECK(scenes.GetSavedState() == savedBefore);
		CHECK(scenes.HasUnsavedChanges() == unsavedBefore);
	};

	CHECK_FALSE(scenes.HasUnsavedChanges());
	PlayAndStop("");
	PlayAndStop(other);
	Level& level = *scenes.GetActiveLevel();
	level.SetEntityName(level.FindEntity("Parent"), "Renamed");
	CHECK(scenes.HasUnsavedChanges());
	PlayAndStop("");
	PlayAndStop(other);
	CHECK(ReadFile(path) == file);

	// Never saved.
	scenes.NewLevel("New");
	AddEntities();
	PlayAndStop("");
	PlayAndStop(other);

	// And it can be saved again.
	CHECK(scenes.SaveActiveLevel((scope.folder / "New.level.json").generic_string()));
}

TEST_CASE("Pause and step", "[Scene][Runtime][Play]")
{
	LogModule module;
	SceneScope scope(&module);
	SceneManager& scenes = *scope.pScenes;
	Level& level = scenes.NewLevel("Paused");
	level.CreateEntity("Thing", level.GetLayers().front().id);
	scenes.SetPaused(true); // Nothing to pause.
	CHECK_FALSE(scenes.IsPaused());
	CHECK_FALSE(scenes.Step(0.1f));

	scenes.StartPlaying();
	scenes.SetPaused(true);
	CHECK(scenes.IsPlaying());
	CHECK(scenes.IsPaused());
	s_Calls.clear();
	scenes.FixedUpdate(0.1f);
	const ECS::Entity thing = level.FindEntity("Thing");
	level.GetRegistry().Get<TransformComponent>(thing).position.x = 5.f;
	scenes.Update(0.1f);
	CHECK(s_Calls.empty());
	CHECK(GetWorldX(level, thing) == 5.f); // What is edited is still drawn where it is.

	CHECK(scenes.Step(0.1f));
	CHECK(s_Calls == std::vector<std::string>{ "fixed0", "fixed1", "fixed2", "fixed3", "update0", "update1", "update2", "update3" });
	CHECK(scenes.IsPaused());

	// A request is carried out by a step, not while paused.
	const uint64 generation = scenes.GetLevelGeneration();
	scenes.RequestLevel("");
	scenes.Update(0.1f);
	CHECK(scenes.GetLevelGeneration() == generation);
	CHECK(scenes.Step(0.1f));
	CHECK(scenes.GetLevelGeneration() != generation);
	CHECK(scenes.GetActiveLevel()->IsPlaying());

	scenes.SetPaused(false);
	s_Calls.clear();
	scenes.Update(0.1f);
	CHECK(s_Calls.size() == 4);
	scenes.SetPaused(true);
	scenes.StopPlaying();
	CHECK_FALSE(scenes.IsPaused());
}

TEST_CASE("A game stops its time", "[Scene][Runtime][Play]")
{
	LogModule module;
	SceneScope scope(&module);
	SceneManager& scenes = *scope.pScenes;
	Level& level = scenes.NewLevel("Stopped");
	scenes.SetTimeStopped(true); // Nothing plays.
	CHECK_FALSE(scenes.IsTimeStopped());

	std::vector<ECS::SystemContext> contexts;
	const auto store = [&](const ECS::SystemContext& context) { contexts.push_back(context); };
	level.GetSystems().Add<FunctionSystem>(ECS::SystemPhase::Default, nullptr, store);
	scenes.StartPlaying();
	scenes.FixedUpdate(0.1f);
	scenes.Update(0.2f, 0.25f);
	scenes.SetTimeStopped(true);
	s_Calls.clear();
	scenes.FixedUpdate(0.1f);
	scenes.Update(0.3f, 0.75f);
	CHECK(s_Calls == std::vector<std::string>{ "update0", "update1", "update2", "update3" }); // They are playing.
	REQUIRE(contexts.size() == 2);
	CHECK(contexts[0].deltaTime == 0.2f);
	CHECK(contexts[0].frameTime == 0.2f);
	CHECK(contexts[1].deltaTime == 0.f);
	CHECK(contexts[1].frameTime == 0.3f);
	CHECK(contexts[1].fixedFraction == 0.25f); // What physics moves stays where it is.

	scenes.SetTimeStopped(false);
	s_Calls.clear();
	scenes.FixedUpdate(0.1f);
	CHECK(s_Calls.size() == 4);

	// Another level starts it.
	scenes.SetTimeStopped(true);
	scenes.RequestLevel("");
	scenes.Update(0.1f);
	CHECK_FALSE(scenes.IsTimeStopped());
	scenes.SetTimeStopped(true);
	scenes.StopPlaying();
	CHECK_FALSE(scenes.IsTimeStopped());
}

TEST_CASE("Starting the played level over", "[Scene][Runtime][Play]")
{
	BusyModule module;
	SceneScope scope(&module);
	SceneManager& scenes = *scope.pScenes;
	const auto CheckRestart = [&](const std::string& request)
	{
		const std::string before = Dump(scenes);
		scenes.StartPlaying();
		scenes.FixedUpdate(0.1f);
		CHECK(Dump(scenes) != before);
		scenes.RequestLevel(request);
		scenes.Update(0.1f);
		CHECK(Dump(scenes) == before);
		CHECK(scenes.GetActiveLevel()->IsPlaying());
		scenes.StopPlaying();
		CHECK(Dump(scenes) == before);
	};
	const auto AddEntity = [&]()
	{
		Level& level = *scenes.GetActiveLevel();
		level.CreateEntity("Thing", level.GetLayers().front().id);
	};

	scenes.NewLevel("Never saved");
	AddEntity();
	CheckRestart(scenes.GetActiveLevelPath());

	// With unsaved changes, which the file does not have. The path may be written in another way.
	const std::string path = scope.SaveLevel("Saved");
	AddEntity();
	CHECK(scenes.HasUnsavedChanges());
	CheckRestart(path);
	CheckRestart((scope.folder / "." / "Saved.level.json").string());
	CHECK(scenes.HasUnsavedChanges());
}

TEST_CASE("A failing system pauses the game", "[Scene][Runtime][Play]")
{
	SceneScope scope;
	SceneManager& scenes = *scope.pScenes;
	Level& level = scenes.NewLevel("Failing");
	const std::string before = Dump(scenes);
	bool fail = true;
	level.GetSystems().Add<FunctionSystem>(ECS::SystemPhase::Default, [&](const ECS::SystemContext& context)
		{
			context.pLevel->CreateEntity("Made", context.pLevel->GetLayers().front().id);
			if (fail)
				throw std::runtime_error("Test failure.");
		});

	const Test::ErrorLogCounter errors;
	scenes.StartPlaying();
	scenes.FixedUpdate(0.1f);
	CHECK(scenes.IsPaused());
	scenes.FixedUpdate(0.1f);
	scenes.Update(0.1f);
	CHECK_FALSE(scenes.Step(0.1f));
#ifndef RS_CONFIG_PRODUCTION
	CHECK(errors.GetCount() == 2);
#endif
	fail = false;
	CHECK(scenes.Step(0.1f));

	scenes.StopPlaying();
	CHECK(Dump(scenes) == before);
}

TEST_CASE("Game state", "[Scene][Runtime]")
{
	SceneScope scope;
	SceneManager& scenes = *scope.pScenes;
	const std::string path = scope.SaveLevel("State");
	scenes.GetGameState().Get<Score>().points = 5;

	scenes.StartPlaying();
	CHECK(scenes.GetGameState().Get<Score>().points == 0);
	scenes.GetGameState().Get<Score>().points += 10;
	scenes.RequestLevel(path);
	scenes.Update(0.1f);
	CHECK(scenes.GetGameState().Get<Score>().points == 10); // Kept in the next level.

	scenes.StopPlaying();
	CHECK(scenes.GetGameState().Get<Score>().points == 0);
}
