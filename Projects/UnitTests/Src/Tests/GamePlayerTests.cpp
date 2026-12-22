#include "Catch2/catch_amalgamated.hpp"

#include "TestEnvironment.h"
#include "Project/GameModule.h"
#include "Project/GamePlayer.h"
#include "Project/Project.h"
#include "Scene/Components.h"
#include "Scene/Level.h"
#include "Scene/LevelSerializer.h"
#include "Scene/SceneManager.h"
#include "Scene/SystemRegistry.h"

#include <process.h>

#include <filesystem>
#include <fstream>
#include <stdexcept>

using namespace RS;

namespace
{
	bool s_Fail = false;

	// Moves everything one unit a fixed update.
	class MoveSystem : public ECS::System
	{
	public:
		const char* GetName() const override { return "Move"; }
		void FixedUpdate(const ECS::SystemContext& context) override
		{
			if (s_Fail)
				throw std::runtime_error("Out of fuel.");
			context.registry.Each<TransformComponent>([](ECS::Entity, TransformComponent& transform) { transform.position.x += 1.f; });
		}
	};

	class MoveModule final : public GameModule
	{
	public:
		const char* GetName() const override { return "Move"; }
		void RegisterComponents() override {}
		void RegisterSystems() override { SystemRegistry::Register<MoveSystem>(); }
	};

	struct PlayerScope
	{
		MoveModule module;
		SceneManager* pScenes = SceneManager::Get();
		std::filesystem::path folder = std::filesystem::temp_directory_path() / ("RSGamePlayerTest" + std::to_string(_getpid()));

		PlayerScope()
		{
			s_Fail = false;
			std::filesystem::create_directories(folder);
			pScenes->Init(&module);
		}
		~PlayerScope()
		{
			pScenes->Release();
			std::error_code ec;
			std::filesystem::remove_all(folder, ec);
		}
		std::string GetPath(const std::string& name) const { return (folder / (name + ".level.json")).generic_string(); }
		// A level with one entity, "Thing", at the origin. Does not open it.
		std::string WriteLevel(const std::string& name) const
		{
			Level level(name);
			level.CreateEntity("Thing", level.CreateLayer("Default"));
			REQUIRE(LevelSerializer::SaveToFile(level, GetPath(name)));
			return GetPath(name);
		}
		float GetX() const
		{
			float x = -1.f;
			pScenes->GetActiveLevel()->GetRegistry().Each<TransformComponent>([&](ECS::Entity, TransformComponent& transform) { x = transform.position.x; });
			return x;
		}
	};
}

TEST_CASE("The player plays a level", "[Project][Player]")
{
	PlayerScope scope;
	GamePlayer player;
	REQUIRE(player.Start(scope.WriteLevel("Start")));
	CHECK(player.GetError().empty());
	CHECK(scope.pScenes->IsPlaying());
	player.FixedUpdate(0.1f);
	player.FixedUpdate(0.1f);
	player.Update(0.2f);
	CHECK(scope.GetX() == 2.f);

	SECTION("Start over")
	{
		player.StartOver();
		CHECK(scope.pScenes->IsPlaying());
		CHECK(scope.GetX() == 0.f);
	}
	SECTION("A system fails")
	{
		s_Fail = true;
		player.FixedUpdate(0.1f);
		player.Update(0.1f);
		CHECK(player.GetError().find("Out of fuel.") != std::string::npos);
		CHECK(scope.pScenes->IsPaused());

		s_Fail = false;
		player.StartOver();
		CHECK(player.GetError().empty());
		player.FixedUpdate(0.1f);
		player.Update(0.1f);
		CHECK(player.GetError().empty());
		CHECK(scope.GetX() == 1.f);
	}
	SECTION("A level the game asks for does not exist")
	{
		scope.pScenes->RequestLevel(scope.GetPath("Missing"));
		player.Update(0.1f);
		CHECK(player.GetError().empty());
		player.FixedUpdate(0.1f);
		CHECK(scope.GetX() == 3.f); // The current one goes on.
	}
}

TEST_CASE("The player says why a level does not start", "[Project][Player]")
{
	PlayerScope scope;
	GamePlayer player;

	SECTION("No level")
	{
		CHECK_FALSE(player.Start(""));
		CHECK(player.GetError().find("startLevel") != std::string::npos);
	}
	SECTION("Missing, and then there")
	{
		CHECK_FALSE(player.Start(scope.GetPath("Late")));
		CHECK(player.GetError().find(scope.GetPath("Late")) != std::string::npos);
		player.FixedUpdate(0.1f);
		player.Update(0.1f);
		CHECK_FALSE(player.GetError().empty());
		player.StartOver();
		CHECK_FALSE(player.GetError().empty());

		scope.WriteLevel("Late");
		player.StartOver();
		CHECK(player.GetError().empty());
		CHECK(scope.pScenes->IsPlaying());
	}
	SECTION("Broken")
	{
		std::ofstream(scope.GetPath("Broken")) << "{ \"format\": ";
		CHECK_FALSE(player.Start(scope.GetPath("Broken")));
		CHECK_FALSE(player.GetError().empty());
	}
	SECTION("Another level is opened instead")
	{
		CHECK_FALSE(player.Start(scope.GetPath("Missing")));
		REQUIRE(scope.pScenes->LoadLevel(scope.WriteLevel("Other"))); // As scene.load_level does.
		player.Update(0.1f);
		CHECK(player.GetError().empty());
		CHECK(scope.pScenes->IsPlaying());
	}
}

TEST_CASE("A project needs its module", "[Project]")
{
	MoveModule module;
	Project project;
	project.name = "Test";
	std::string error;
	CHECK(project.CheckModule(nullptr, &error));
	CHECK(project.CheckModule(&module, &error));
	project.module = "Move";
	CHECK(project.CheckModule(&module, &error));
	CHECK(error.empty());
	CHECK_FALSE(project.CheckModule(nullptr, &error));
	CHECK(error.find("'Move'") != std::string::npos);
	project.module = "Other";
	CHECK_FALSE(project.CheckModule(&module, &error));
	CHECK(error.find("'Other'") != std::string::npos);
}
