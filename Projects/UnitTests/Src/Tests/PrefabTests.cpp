#include "Catch2/catch_amalgamated.hpp"

#include "RSEngine.h"
#include "Core/Remote/RemoteControl.h"
#include "Scene/ComponentReflection.h"
#include "Scene/LevelSerializer.h"
#include "Scene/Prefab.h"
#include "Scene/SceneManager.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <process.h>

using namespace RS;
using json = nlohmann::json;

namespace
{
	struct UnitTestComponent
	{
		float attack = 10.f;
		int32 lives = 3;
		EntityRef target;
		std::vector<EntityRef> friends;
	};
	struct TagTestComponent
	{
		float weight = 1.f;
	};

	// A level "Main" with one layer, and an empty asset folder.
	struct PrefabScope
	{
		SceneManager* pScenes = SceneManager::Get();
		std::filesystem::path folder = std::filesystem::temp_directory_path() / ("RSPrefabTest" + std::to_string(_getpid())); // Shards of the tests run at the same time.
		std::string previousData = Engine::GetDataFilePath(false);
		LayerId layer = InvalidLayerId;

		PrefabScope()
		{
			std::filesystem::remove_all(folder);
			std::filesystem::create_directories(folder);
			Engine::SetDataFilePath(folder.generic_string() + "/");
			pScenes->Init();
			ComponentReflection::Register<UnitTestComponent>("UnitTest")
				.Field("Attack", &UnitTestComponent::attack)
				.Field("Lives", &UnitTestComponent::lives)
				.Field("Target", &UnitTestComponent::target)
				.Field("Friends", &UnitTestComponent::friends);
			ComponentReflection::Register<TagTestComponent>("TagTest").Field("Weight", &TagTestComponent::weight);
			layer = pScenes->NewLevel("Main").GetLayers()[0].id;
		}
		~PrefabScope()
		{
			pScenes->Release();
			Engine::SetDataFilePath(previousData);
			std::filesystem::remove_all(folder);
		}

		Level& GetLevel() { return *pScenes->GetActiveLevel(); }
		ECS::Registry& GetRegistry() { return GetLevel().GetRegistry(); }
		ECS::Entity Find(const std::string& name) { return GetLevel().FindEntity(name); }
		ECS::Entity FromId(EntityId id) { return GetLevel().Resolve(EntityRef{ id }); }
		template<typename T>
		T& Get(ECS::Entity entity) { return GetRegistry().Get<T>(entity); }
		UnitTestComponent& GetUnit(ECS::Entity entity) { return Get<UnitTestComponent>(entity); }

		// "Tank" with the child "Turret", which has the child "Barrel". Tank refers to Turret, and Barrel to Tank.
		ECS::Entity AddTank(const std::string& name = "Tank")
		{
			Level& level = GetLevel();
			const ECS::Entity tank = level.CreateEntity(name, layer);
			const ECS::Entity turret = level.CreateEntity("Turret", InvalidLayerId, tank);
			const ECS::Entity barrel = level.CreateEntity("Barrel", InvalidLayerId, turret);
			Get<TransformComponent>(tank).position = glm::vec3(5.f, 6.f, 7.f);
			Get<TransformComponent>(turret).position = glm::vec3(0.f, 1.f, 0.f);
			GetRegistry().Add<UnitTestComponent>(tank).target = level.GetRef(turret);
			GetRegistry().Add<UnitTestComponent>(barrel).friends = { level.GetRef(tank), EntityRef{} };
			GetRegistry().Add<TagTestComponent>(turret);
			return tank;
		}
		// Returns the id of the instance that AddTank's entities become.
		EntityId MakePrefab(const std::string& path = "Tank", const std::string& entity = "Tank")
		{
			const EntityId id = GetLevel().GetId(AddTank(entity));
			std::string error;
			const bool created = pScenes->CreatePrefab(FromId(id), path, &error);
			INFO(error);
			REQUIRE(created);
			layer = GetLevel().GetLayers()[0].id;
			return id;
		}
		EntityId Place(const std::string& path, const glm::vec3& position = glm::vec3(0.f))
		{
			const ECS::Entity entity = Prefabs::Instantiate(GetLevel(), path, layer, ECS::NullEntity, position);
			REQUIRE(entity);
			return GetLevel().GetId(entity);
		}
		ECS::Entity Turret(EntityId tank) { return GetLevel().GetChildren(FromId(tank)).at(0); }
		ECS::Entity Barrel(EntityId tank) { return GetLevel().GetChildren(Turret(tank)).at(0); }

		json ToJson() { return LevelSerializer::ToJson(GetLevel()); }
		// The document has everything: loading it gives the same whole level.
		void CheckRoundTrip()
		{
			const json document = ToJson();
			json before = document;
			Prefabs::ExpandAll(before);
			LevelLoadResult loaded = LevelSerializer::FromJson(document);
			REQUIRE(loaded);
			CHECK(loaded.warnings.empty());
			const json again = LevelSerializer::ToJson(*loaded.pLevel);
			CHECK(again == document);
			CHECK(loaded.pLevel->GetEntityCount() == GetLevel().GetEntityCount());
			REQUIRE(pScenes->RestoreLevel(document, pScenes->GetActiveLevelPath(), ""));
			json after = ToJson();
			Prefabs::ExpandAll(after);
			CHECK(after == before);
			layer = GetLevel().GetLayers()[0].id;
		}
		json GetNode(EntityId id) { return LevelSerializer::EntityToJson(GetLevel(), FromId(id)); }
		// Changes the prefab's file as the editor does: opens it, edits and saves.
		void EditPrefab(const std::string& path, const std::function<void(Level&)>& edit)
		{
			LevelLoadResult file = Prefabs::LoadFile(path);
			REQUIRE(file);
			edit(*file.pLevel);
			std::string error;
			const bool saved = Prefabs::SaveFile(*file.pLevel, path, &error);
			INFO(error);
			REQUIRE(saved);
			pScenes->ReloadPrefabs();
			layer = GetLevel().GetLayers()[0].id;
		}
	};
}

TEST_CASE("Prefabs: create and place", "[Scene][Prefab]")
{
	PrefabScope scope;
	const ECS::Entity outside = scope.GetLevel().CreateEntity("Outside", scope.layer);
	const EntityId outsideId = scope.GetLevel().GetId(outside);
	const ECS::Entity tank = scope.AddTank();
	const EntityId id = scope.GetLevel().GetId(tank);
	const EntityId turretId = scope.GetLevel().GetId(scope.Turret(id));
	scope.GetUnit(tank).friends = { EntityRef{ outsideId } };
	scope.GetRegistry().Add<UnitTestComponent>(outside).target = EntityRef{ turretId };
	json before = scope.ToJson();
	REQUIRE(scope.pScenes->CreatePrefab(tank, "Units/Tank"));
	CHECK(std::filesystem::exists(scope.folder / "Prefabs/Units/Tank.prefab.json"));
	CHECK(Prefabs::ListFiles() == std::vector<std::string>{ "Units/Tank.prefab.json" });

	// Nothing changed in the level, and ids are kept.
	json after = scope.ToJson();
	const json node = scope.GetNode(id);
	CHECK(node["prefab"] == "Units/Tank.prefab.json");
	CHECK_FALSE(node.contains("entities"));
	CHECK_FALSE(node.contains("name"));
	// The reference that the prefab cannot have stays here.
	CHECK(node["components"]["UnitTest"] == json{ {"Friends", { outsideId }} });
	CHECK(node["components"]["Transform"] == json{ {"Position", { 5.f, 6.f, 7.f }}, {"Rotation", { 0.f, 0.f, 0.f }} });
	Prefabs::ExpandAll(after);
	CHECK(after["layers"][0]["entities"][1].erase("prefab") == 1);
	CHECK(after == before);
	scope.CheckRoundTrip();

	// Another one has its own ids and references.
	const EntityId second = scope.Place("Units/Tank", glm::vec3(1.f, 2.f, 3.f));
	CHECK(scope.Get<TransformComponent>(scope.FromId(second)).position == glm::vec3(1.f, 2.f, 3.f));
	CHECK(scope.GetLevel().GetEntityName(scope.FromId(second)) == "Tank");
	CHECK(scope.GetLevel().GetId(scope.Turret(second)) != turretId);
	CHECK(scope.GetLevel().Resolve(scope.GetUnit(scope.FromId(second)).target) == scope.Turret(second));
	CHECK(scope.GetUnit(scope.FromId(second)).friends.empty() == false);
	CHECK(scope.GetLevel().Resolve(scope.GetUnit(scope.FromId(second)).friends[0]).IsNull());
	CHECK(scope.GetLevel().Resolve(scope.GetUnit(scope.Barrel(second)).friends[0]) == scope.FromId(second));
	CHECK(scope.Get<WorldTransformComponent>(scope.Turret(second)).matrix[3].y == 3.f);
	CHECK_FALSE(Prefabs::HasOverrides(scope.GetLevel(), scope.FromId(second)));
	CHECK(scope.GetNode(second).size() == 3); // "id", "prefab" and where it is.
	scope.CheckRoundTrip();

	// Not allowed.
	std::string error;
	CHECK_FALSE(scope.pScenes->CreatePrefab(scope.Turret(second), "Turret", &error));
	CHECK_FALSE(scope.pScenes->CreatePrefab(scope.Find("Outside"), "Units/Tank", &error)); // In use.
	CHECK(Prefabs::Instantiate(scope.GetLevel(), "Nothing", scope.layer).IsNull());
}

TEST_CASE("Prefabs: overrides", "[Scene][Prefab]")
{
	PrefabScope scope;
	scope.MakePrefab();
	const EntityId id = scope.Place("Tank");
	const EntityId other = scope.Place("Tank");
	Level& level = scope.GetLevel();
	const ECS::Entity tank = scope.FromId(id), turret = scope.Turret(id), barrel = scope.Barrel(id);

	scope.GetUnit(tank).attack = 99.f;
	scope.GetUnit(barrel).friends.push_back(level.GetRef(scope.FromId(other)));
	level.SetEntityName(turret, "Big Turret");
	scope.GetRegistry().Remove<TagTestComponent>(turret);
	scope.GetRegistry().Add<UnitTestComponent>(turret).lives = 7;
	const ECS::Entity added = level.CreateEntity("Flag", InvalidLayerId, turret);
	scope.GetRegistry().Add<UnitTestComponent>(added).target = level.GetRef(barrel);

	const PrefabOverrides root = Prefabs::GetOverrides(level, tank);
	CHECK(root.root == tank);
	CHECK(root.HasField("UnitTest", "Attack"));
	CHECK_FALSE(root.HasField("UnitTest", "Lives"));
	CHECK_FALSE(root.HasField("Transform", "Position")); // Its place.
	const PrefabOverrides below = Prefabs::GetOverrides(level, turret);
	CHECK(below.patch["name"] == "Big Turret");
	CHECK(below.patch["removedComponents"] == json{ "TagTest" });
	CHECK(below.IsAddedComponent("UnitTest"));
	CHECK(Prefabs::GetOverrides(level, added).isAdded);
	CHECK(Prefabs::IsPartOfPrefab(level, barrel));
	CHECK_FALSE(Prefabs::IsPartOfPrefab(level, added));
	CHECK_FALSE(Prefabs::IsPartOfPrefab(level, tank));
	CHECK(Prefabs::HasOverrides(level, tank));
	CHECK_FALSE(Prefabs::HasOverrides(level, scope.FromId(other)));
	scope.CheckRoundTrip();

	SECTION("They stay when the prefab changes, and the rest follows")
	{
		scope.EditPrefab("Tank", [&](Level& prefab)
			{
				const ECS::Entity prefabTank = prefab.FindEntity("Tank"), prefabTurret = prefab.FindEntity("Turret");
				prefab.GetRegistry().Get<UnitTestComponent>(prefabTank).attack = 1.f;
				prefab.GetRegistry().Get<UnitTestComponent>(prefabTank).lives = 2;
				prefab.GetRegistry().Get<TransformComponent>(prefabTank).position = glm::vec3(100.f);
				prefab.GetRegistry().Get<TransformComponent>(prefabTurret).position = glm::vec3(9.f);
				prefab.SetEntityName(prefabTurret, "Tower");
				prefab.CreateEntity("Wheel", InvalidLayerId, prefabTank);
			});
		CHECK(scope.GetUnit(scope.FromId(id)).attack == 99.f);
		CHECK(scope.GetUnit(scope.FromId(id)).lives == 2);
		CHECK(scope.GetUnit(scope.FromId(other)).attack == 1.f);
		CHECK(scope.Get<TransformComponent>(scope.FromId(id)).position == glm::vec3(0.f));
		CHECK(scope.Get<TransformComponent>(scope.Turret(id)).position == glm::vec3(9.f));
		CHECK(scope.GetLevel().GetEntityName(scope.Turret(id)) == "Big Turret");
		CHECK(scope.GetLevel().GetEntityName(scope.Turret(other)) == "Tower");
		CHECK(scope.GetLevel().GetChildren(scope.FromId(id)).size() == 2);
		CHECK(scope.GetLevel().Resolve(scope.GetUnit(scope.Find("Flag")).target) == scope.Barrel(id));
		scope.CheckRoundTrip();
	}
	SECTION("Revert one")
	{
		const auto revert = [&](EntityId entity, const char* pComponent, const char* pField)
			{ Prefabs::Revert(scope.GetLevel(), scope.FromId(id), { entity, pComponent, pField }); };
		const EntityId turretId = scope.GetLevel().GetId(scope.Turret(id));
		revert(id, "UnitTest", "Attack");
		CHECK(scope.GetUnit(scope.FromId(id)).attack == 10.f);
		CHECK(scope.GetLevel().GetEntityName(scope.Turret(id)) == "Big Turret");
		revert(turretId, "", "");
		CHECK(scope.GetLevel().GetEntityName(scope.Turret(id)) == "Turret");
		revert(turretId, "TagTest", "");
		CHECK(scope.GetRegistry().Has<TagTestComponent>(scope.Turret(id)));
		CHECK(scope.GetRegistry().Has<UnitTestComponent>(scope.Turret(id)));
		revert(turretId, "UnitTest", "");
		CHECK_FALSE(scope.GetRegistry().Has<UnitTestComponent>(scope.Turret(id)));
		CHECK(scope.Find("Flag"));
		scope.CheckRoundTrip();
	}
	SECTION("Revert all")
	{
		Prefabs::Revert(scope.GetLevel(), scope.FromId(id), {});
		CHECK_FALSE(Prefabs::HasOverrides(scope.GetLevel(), scope.FromId(id)));
		CHECK(scope.Find("Flag").IsNull());
		CHECK(scope.GetUnit(scope.FromId(id)).attack == 10.f);
		CHECK(scope.GetLevel().GetSiblingIndex(scope.FromId(id)) == 1);
	}
	SECTION("Apply one")
	{
		REQUIRE(scope.pScenes->ApplyPrefab(scope.FromId(id), { id, "UnitTest", "Attack" }));
		CHECK(scope.GetUnit(scope.FromId(other)).attack == 99.f);
		CHECK_FALSE(Prefabs::GetOverrides(scope.GetLevel(), scope.FromId(id)).HasField("UnitTest", "Attack"));
		CHECK(scope.GetLevel().GetEntityName(scope.Turret(other)) == "Turret");
		// A reference to another instance stays an override.
		std::string error;
		CHECK_FALSE(scope.pScenes->ApplyPrefab(scope.FromId(id), { scope.GetLevel().GetId(scope.Barrel(id)), "UnitTest", "Friends" }, &error));
		CHECK_FALSE(error.empty());
		scope.CheckRoundTrip();
	}
	SECTION("Apply all, and undo")
	{
		const json undo = scope.ToJson();
		const EntityId flag = scope.GetLevel().GetId(scope.Find("Flag"));
		REQUIRE(scope.pScenes->ApplyPrefab(scope.FromId(id), {}));
		// Only the reference to another instance is left.
		const json node = scope.GetNode(id);
		CHECK(node["entities"].size() == 1);
		CHECK_FALSE(node.contains("children"));
		CHECK(scope.GetLevel().GetEntityName(scope.FromId(flag)) == "Flag");
		CHECK(scope.GetLevel().GetEntityName(scope.Turret(other)) == "Big Turret");
		CHECK_FALSE(scope.GetRegistry().Has<TagTestComponent>(scope.Turret(other)));
		CHECK(scope.GetUnit(scope.Turret(other)).lives == 7);
		CHECK(scope.GetLevel().GetChildren(scope.Turret(other)).size() == 2);
		const ECS::Entity otherFlag = scope.GetLevel().GetChildren(scope.Turret(other))[1];
		CHECK(scope.GetLevel().Resolve(scope.GetUnit(otherFlag).target) == scope.Barrel(other));
		scope.CheckRoundTrip();

		// The old level with the new prefab: what was applied is there once.
		REQUIRE(scope.pScenes->RestoreLevel(undo, "", ""));
		CHECK(scope.GetLevel().GetChildren(scope.Turret(id)).size() == 2);
		CHECK(scope.GetLevel().GetEntityName(scope.FromId(flag)) == "Flag");
	}
	SECTION("Unpack")
	{
		const size_t count = scope.GetLevel().GetEntityCount();
		scope.GetRegistry().Remove<PrefabInstanceComponent>(scope.FromId(id));
		CHECK_FALSE(scope.GetNode(id).contains("prefab"));
		CHECK(scope.GetLevel().GetEntityCount() == count);
		scope.CheckRoundTrip();
	}
}

TEST_CASE("Prefabs: removed and moved entities", "[Scene][Prefab]")
{
	PrefabScope scope;
	const EntityId id = scope.MakePrefab();
	const EntityId other = scope.Place("Tank");
	const EntityId barrelId = scope.GetLevel().GetId(scope.Barrel(id));

	SECTION("Removed")
	{
		scope.GetLevel().DestroyEntity(scope.Turret(id));
		scope.CheckRoundTrip();
		CHECK(scope.GetNode(id)["removed"].size() == 1);
		CHECK(scope.GetLevel().GetChildren(scope.FromId(id)).empty());
		REQUIRE(scope.pScenes->ApplyPrefab(scope.FromId(id), {}));
		CHECK(scope.GetLevel().GetChildren(scope.FromId(other)).empty());
		CHECK_FALSE(Prefabs::HasOverrides(scope.GetLevel(), scope.FromId(id)));
	}
	SECTION("Moved by code: the prefab's own is gone, and this one stays with its id")
	{
		scope.GetLevel().MoveToLayer(scope.FromId(barrelId), scope.layer);
		scope.CheckRoundTrip();
		CHECK(scope.GetLevel().GetParent(scope.FromId(barrelId)).IsNull());
		CHECK(scope.GetLevel().GetChildren(scope.Turret(id)).empty());
	}
	SECTION("Gone from the prefab: its overrides wait")
	{
		scope.GetUnit(scope.FromId(barrelId)).attack = 55.f;
		const json prefab = json(LevelSerializer::EntityToJson(*Prefabs::LoadFile("Tank").pLevel, Prefabs::LoadFile("Tank").pLevel->FindEntity("Tank")));
		std::string error;
		const json file = LevelSerializer::ReadJsonFile(Prefabs::ResolvePath("Tank"), error);
		scope.EditPrefab("Tank", [](Level& level) { level.DestroyEntity(level.FindEntity("Barrel")); });
		CHECK(scope.FromId(barrelId).IsNull());
		scope.CheckRoundTrip();
		REQUIRE(LevelSerializer::WriteJsonFile(file, Prefabs::ResolvePath("Tank")));
		scope.pScenes->ReloadPrefabs();
		REQUIRE(scope.FromId(barrelId));
		CHECK(scope.GetUnit(scope.FromId(barrelId)).attack == 55.f);

		// Also when the component is gone. Applying does not bring it back.
		scope.EditPrefab("Tank", [](Level& level) { level.GetRegistry().Remove<UnitTestComponent>(level.FindEntity("Barrel")); });
		CHECK_FALSE(scope.GetRegistry().Has<UnitTestComponent>(scope.FromId(barrelId)));
		CHECK(Prefabs::HasOverrides(scope.GetLevel(), scope.FromId(id)));
		CHECK_FALSE(scope.pScenes->ApplyPrefab(scope.FromId(id), {}));
		Prefabs::Revert(scope.GetLevel(), scope.FromId(id), {});
		CHECK_FALSE(Prefabs::HasOverrides(scope.GetLevel(), scope.FromId(id)));
	}
}

TEST_CASE("Prefabs: missing files and cycles", "[Scene][Prefab]")
{
	PrefabScope scope;
	const EntityId id = scope.MakePrefab();
	scope.GetUnit(scope.FromId(id)).attack = 3.f;
	scope.GetUnit(scope.Barrel(id)).lives = 4;
	scope.GetRegistry().Add<TagTestComponent>(scope.FromId(id)).weight = 2.f;
	scope.GetLevel().CreateEntity("Flag", InvalidLayerId, scope.Turret(id));
	scope.GetRegistry().Remove<UnitTestComponent>(scope.FromId(id));
	json document = scope.ToJson();
	const std::filesystem::path file = scope.folder / "Prefabs/Tank.prefab.json";

	SECTION("A missing file loses nothing")
	{
		std::filesystem::rename(file, file.string() + ".away");
		Prefabs::ClearCache();
		REQUIRE(scope.pScenes->RestoreLevel(document, "", ""));
		REQUIRE(scope.FromId(id));
		CHECK(scope.GetLevel().GetChildren(scope.FromId(id)).empty());
		CHECK(scope.Get<TransformComponent>(scope.FromId(id)).position == glm::vec3(5.f, 6.f, 7.f));
		CHECK(scope.ToJson() == document);
		scope.Get<TransformComponent>(scope.FromId(id)).position.x = 50.f;
		scope.pScenes->ReloadPrefabs();
		std::filesystem::rename(file.string() + ".away", file);
		scope.pScenes->ReloadPrefabs();
		CHECK(scope.Get<TransformComponent>(scope.FromId(id)).position.x == 50.f);
		CHECK(scope.GetUnit(scope.Barrel(id)).lives == 4);
		CHECK(scope.Find("Flag"));
		CHECK_FALSE(scope.GetRegistry().Has<UnitTestComponent>(scope.FromId(id)));
		scope.Get<TransformComponent>(scope.FromId(id)).position.x = 5.f;
		CHECK(scope.ToJson() == document);
	}
	SECTION("A prefab cannot contain itself")
	{
		scope.MakePrefab("Base", "Base");
		scope.EditPrefab("Base", [](Level& level) { REQUIRE(Prefabs::Instantiate(level, "Tank", InvalidLayerId, level.FindEntity("Base"))); });
		CHECK(Prefabs::Get("Base")->dependencies == std::set<std::string>{ Prefabs::ResolvePath("Tank") });
		for (const char* pInner : { "Tank", "Base" })
		{
			REQUIRE(scope.pScenes->LoadLevel("Tank.prefab.json"));
			REQUIRE(scope.pScenes->IsEditingPrefab());
			Prefabs::Instantiate(scope.GetLevel(), pInner, InvalidLayerId, scope.Find("Tank"));
			std::string error;
			CHECK_FALSE(scope.pScenes->SaveActiveLevel("", &error));
			CHECK(error.find("itself") != std::string::npos);
		}
		// Also one made by hand.
		std::string error;
		json tank = LevelSerializer::ReadJsonFile(file.generic_string(), error);
		tank["root"]["children"].push_back({ {"id", 77}, {"prefab", "Base.prefab.json"} });
		REQUIRE(LevelSerializer::WriteJsonFile(tank, file.generic_string()));
		Prefabs::ClearCache();
		CHECK_FALSE(Prefabs::Get("Tank")->isMissing);
		CHECK(Prefabs::Get("Tank")->pLevel->GetEntityCount() > 3);
	}
	SECTION("Files that are not prefabs")
	{
		for (const json& bad : { json(5), json{ {"format", "RSLevel"} }, json{ {"format", "RSPrefab"}, {"version", 99}, {"root", json::object()} },
			json{ {"format", "RSPrefab"}, {"version", 1} }, json{ {"format", "RSPrefab"}, {"version", 1}, {"root", {{"components", 5}}} } })
		{
			REQUIRE(LevelSerializer::WriteJsonFile(bad, (scope.folder / "Prefabs/Bad.prefab.json").generic_string()));
			Prefabs::ClearCache();
			CHECK(Prefabs::Get("Bad")->isMissing);
		}
		// Broken instances are errors, as other broken structure is.
		for (const json& patch : { json{ {"prefab", 5} }, json{ {"entities", 5} }, json{ {"entities", { {"1", 5} }} }, json{ {"removed", 5} }, json{ {"components", 5} }, json{ {"children", 5} } })
		{
			json changed = document;
			changed["layers"][0]["entities"][0].update(patch);
			INFO(patch.dump());
			CHECK_FALSE(LevelSerializer::FromJson(changed));
		}
	}
}

TEST_CASE("Prefabs: in prefabs, and variants", "[Scene][Prefab]")
{
	PrefabScope scope;
	const EntityId tank = scope.MakePrefab();
	// "Squad": a prefab with two tanks, one of them changed, and a reference into it.
	Level& level = scope.GetLevel();
	const ECS::Entity squad = level.CreateEntity("Squad", scope.layer);
	const EntityId squadId = level.GetId(squad);
	level.SetParent(scope.FromId(tank), squad);
	const ECS::Entity second = Prefabs::Instantiate(level, "Tank", scope.layer, squad, glm::vec3(3.f, 0.f, 0.f));
	const EntityId secondId = level.GetId(second);
	scope.GetUnit(second).attack = 20.f;
	scope.GetUnit(scope.Barrel(secondId)).lives = 1;
	scope.GetRegistry().Add<UnitTestComponent>(squad).target = level.GetRef(scope.Barrel(secondId));
	const ECS::Entity watcher = level.CreateEntity("Watcher", scope.layer);
	scope.GetRegistry().Add<UnitTestComponent>(watcher).target = level.GetRef(scope.Barrel(secondId));
	REQUIRE(scope.pScenes->CreatePrefab(squad, "Squad"));

	const auto getSecond = [&](EntityId of) { return scope.GetLevel().GetChildren(scope.FromId(of)).at(1); };
	const auto getBarrel = [&](ECS::Entity of) { return scope.GetLevel().GetChildren(scope.GetLevel().GetChildren(of).at(0)).at(0); };
	// References from outside follow the ids that changed.
	CHECK(scope.GetLevel().Resolve(scope.GetUnit(scope.Find("Watcher")).target) == getBarrel(getSecond(squadId)));
	CHECK(scope.GetLevel().Resolve(scope.GetUnit(scope.FromId(squadId)).target) == getBarrel(getSecond(squadId)));
	CHECK_FALSE(Prefabs::HasOverrides(scope.GetLevel(), scope.FromId(squadId)));
	CHECK_FALSE(scope.GetRegistry().Has<PrefabInstanceComponent>(getSecond(squadId))); // Part of the outer one.
	scope.CheckRoundTrip();

	const EntityId copy = scope.Place("Squad");
	CHECK(scope.GetUnit(getSecond(copy)).attack == 20.f);
	CHECK(scope.GetUnit(getBarrel(getSecond(copy))).lives == 1);
	CHECK(scope.GetLevel().Resolve(scope.GetUnit(scope.FromId(copy)).target) == getBarrel(getSecond(copy)));

	SECTION("The inner prefab changes")
	{
		scope.EditPrefab("Tank", [](Level& prefab)
			{
				UnitTestComponent& unit = prefab.GetRegistry().Get<UnitTestComponent>(prefab.FindEntity("Tank"));
				unit.attack = 5.f;
				unit.lives = 5;
			});
		CHECK(scope.GetUnit(getSecond(copy)).attack == 20.f); // Overridden in Squad.
		CHECK(scope.GetUnit(getSecond(copy)).lives == 5);
		CHECK(scope.GetUnit(scope.GetLevel().GetChildren(scope.FromId(copy))[0]).attack == 5.f);
		CHECK_FALSE(Prefabs::HasOverrides(scope.GetLevel(), scope.FromId(copy)));
		scope.CheckRoundTrip();
	}
	SECTION("Applying to the outer prefab keeps the inner one linked")
	{
		scope.GetUnit(getBarrel(getSecond(copy))).attack = 77.f;
		REQUIRE(scope.pScenes->ApplyPrefab(scope.FromId(copy), {}));
		CHECK(scope.GetUnit(getBarrel(getSecond(squadId))).attack == 77.f);
		CHECK_FALSE(Prefabs::HasOverrides(scope.GetLevel(), scope.FromId(copy)));
		std::string error;
		const json file = LevelSerializer::ReadJsonFile(Prefabs::ResolvePath("Squad"), error);
		CHECK(file["root"]["children"][0]["prefab"] == "Tank.prefab.json");
		CHECK(file["root"]["children"][1]["prefab"] == "Tank.prefab.json");
		CHECK(file["root"]["children"][1]["entities"].size() == 1);
	}
	SECTION("Applying an instance that was added")
	{
		const ECS::Entity added = Prefabs::Instantiate(scope.GetLevel(), "Tank", scope.layer, scope.FromId(copy));
		scope.GetUnit(scope.Find("Watcher")).target = scope.GetLevel().GetRef(getBarrel(added));
		scope.CheckRoundTrip();
		CHECK(scope.GetRegistry().Has<PrefabInstanceComponent>(scope.GetLevel().GetChildren(scope.FromId(copy)).at(2)));
		REQUIRE(scope.pScenes->ApplyPrefab(scope.FromId(copy), {}));
		CHECK(scope.GetLevel().GetChildren(scope.FromId(squadId)).size() == 3);
		CHECK(scope.GetLevel().GetChildren(scope.FromId(copy)).size() == 3);
		CHECK(scope.GetLevel().Resolve(scope.GetUnit(scope.Find("Watcher")).target) == getBarrel(scope.GetLevel().GetChildren(scope.FromId(copy)).at(2)));
		CHECK_FALSE(Prefabs::HasOverrides(scope.GetLevel(), scope.FromId(copy)));
		scope.CheckRoundTrip();
	}
	SECTION("A variant")
	{
		const EntityId elite = scope.Place("Tank");
		scope.GetUnit(scope.FromId(elite)).attack = 500.f;
		scope.GetUnit(scope.Find("Watcher")).target = scope.GetLevel().GetRef(scope.Barrel(elite));
		REQUIRE(scope.pScenes->CreatePrefab(scope.FromId(elite), "Elite"));
		CHECK(scope.GetNode(elite)["prefab"] == "Elite.prefab.json");
		CHECK_FALSE(Prefabs::HasOverrides(scope.GetLevel(), scope.FromId(elite)));
		CHECK(scope.GetLevel().Resolve(scope.GetUnit(scope.Find("Watcher")).target) == scope.Barrel(elite));
		scope.EditPrefab("Tank", [](Level& prefab)
			{
				prefab.GetRegistry().Get<UnitTestComponent>(prefab.FindEntity("Tank")).attack = 6.f;
				prefab.GetRegistry().Get<UnitTestComponent>(prefab.FindEntity("Tank")).lives = 6;
			});
		CHECK(scope.GetUnit(scope.FromId(elite)).attack == 500.f);
		CHECK(scope.GetUnit(scope.FromId(elite)).lives == 6);
		scope.CheckRoundTrip();
	}
}

TEST_CASE("Prefabs: levels, editing, playing and duplicating", "[Scene][Prefab]")
{
	PrefabScope scope;
	const EntityId id = scope.MakePrefab();
	scope.GetUnit(scope.FromId(id)).lives = 9;

	SECTION("A saved level follows the prefab, which is edited as a level")
	{
		REQUIRE(scope.pScenes->SaveActiveLevel("Main"));
		REQUIRE(scope.pScenes->LoadLevel("Tank.prefab.json"));
		CHECK(scope.pScenes->IsEditingPrefab());
		CHECK_FALSE(scope.pScenes->HasUnsavedChanges());
		CHECK(scope.GetLevel().GetName() == "Tank");
		CHECK(scope.GetLevel().GetEntityCount() == 3);
		scope.GetUnit(scope.Find("Tank")).attack = 44.f;
		scope.GetUnit(scope.Find("Tank")).lives = 44;
		CHECK(scope.pScenes->HasUnsavedChanges());
		// One root only.
		const ECS::Entity extra = scope.GetLevel().CreateEntity("Extra", scope.GetLevel().GetLayers()[0].id);
		std::string error;
		CHECK_FALSE(scope.pScenes->SaveActiveLevel("", &error));
		CHECK_FALSE(error.empty());
		scope.GetLevel().DestroyEntity(extra);
		REQUIRE(scope.pScenes->SaveActiveLevel());
		CHECK_FALSE(scope.pScenes->HasUnsavedChanges());

		REQUIRE(scope.pScenes->LoadLevel("Main"));
		CHECK_FALSE(scope.pScenes->IsEditingPrefab());
		CHECK_FALSE(scope.pScenes->HasUnsavedChanges());
		CHECK(scope.GetUnit(scope.FromId(id)).attack == 44.f);
		CHECK(scope.GetUnit(scope.FromId(id)).lives == 9);
	}
	SECTION("Play and Stop")
	{
		const json document = scope.ToJson();
		scope.pScenes->StartPlaying();
		scope.GetUnit(scope.FromId(id)).lives = 0;
		CHECK_FALSE(scope.pScenes->ApplyPrefab(scope.FromId(id), {}));
		CHECK_FALSE(scope.pScenes->CreatePrefab(scope.FromId(id), "Other"));
		scope.pScenes->Update(0.1f);
		scope.pScenes->StopPlaying();
		CHECK(scope.ToJson() == document);
		CHECK(scope.GetUnit(scope.FromId(id)).lives == 9);
	}
	SECTION("Duplicate")
	{
		scope.GetLevel().CreateEntity("Flag", InvalidLayerId, scope.Turret(id));
		const EntityId copy = scope.GetLevel().GetId(scope.GetLevel().DuplicateEntity(scope.FromId(id)));
		CHECK(scope.GetNode(copy)["prefab"] == "Tank.prefab.json");
		CHECK(scope.GetUnit(scope.FromId(copy)).lives == 9);
		CHECK(scope.GetLevel().Resolve(scope.GetUnit(scope.FromId(copy)).target) == scope.Turret(copy));
		CHECK(scope.GetNode(copy)["entities"].size() == 1); // The flag.
		CHECK_FALSE(scope.GetNode(copy).contains("removed"));
		scope.CheckRoundTrip();

		// A part of an instance is not one.
		const ECS::Entity turret = scope.GetLevel().DuplicateEntity(scope.Turret(copy));
		CHECK(Prefabs::GetOverrides(scope.GetLevel(), turret).isAdded);
		scope.CheckRoundTrip();
	}
}

TEST_CASE("Prefabs: spawning", "[Scene][Prefab]")
{
	PrefabScope scope;
	scope.MakePrefab();
	Level& level = scope.GetLevel();
	LevelCommands& commands = level.GetCommands();
	const size_t count = level.GetEntityCount();
	ECS::Entity spawned, child;
	scope.GetRegistry().Each<TagTestComponent>([&](ECS::Entity, TagTestComponent&)
		{
			spawned = commands.SpawnPrefab("Tank", scope.layer, glm::vec3(7.f, 0.f, 0.f));
			commands.Add<TagTestComponent>(spawned, { .weight = 8.f });
			child = commands.SpawnPrefab("Tank", InvalidLayerId, std::nullopt, spawned);
		});
	CHECK_FALSE(level.IsValid(spawned));
	CHECK(level.GetEntityCount() == count + 2); // Handles only.
	commands.Apply();
	REQUIRE(level.IsValid(spawned));
	CHECK(level.GetEntityCount() == count + 6);
	CHECK(level.GetEntityName(spawned) == "Tank");
	CHECK(scope.Get<TagTestComponent>(spawned).weight == 8.f);
	const ECS::Entity turret = level.GetChildren(spawned).at(0);
	CHECK(level.Resolve(scope.GetUnit(spawned).target) == turret);
	CHECK(scope.Get<WorldTransformComponent>(turret).matrix[3] == glm::vec4(7.f, 1.f, 0.f, 1.f));
	CHECK(level.GetParent(child) == spawned);
	CHECK(commands.SpawnPrefab("Nothing", scope.layer).IsNull());
	// To a layer that is gone.
	const ECS::Entity nowhere = commands.SpawnPrefab("Tank", 12345);
	commands.Apply();
	CHECK_FALSE(level.IsValid(nowhere));
	CHECK(level.GetEntityCount() == count + 6);
}

#if RS_REMOTE_CONTROL_ENABLED
TEST_CASE("Prefabs: remote commands", "[Scene][Prefab][RemoteControl]")
{
	PrefabScope scope;
	const EntityId id = scope.GetLevel().GetId(scope.AddTank());
	const auto run = [](const char* pCommand, const json& params) { return RemoteControl::ExecuteForTest(pCommand, params); };

	json response = run("scene.create_prefab", { {"entity", id}, {"path", "Tank"} });
	REQUIRE(response.contains("result"));
	CHECK(response["result"]["prefab"] == json{ {"prefab", "Tank.prefab.json"}, {"instance", id}, {"overrides", json::object()} });
	CHECK(run("scene.list_prefabs", json::object())["result"]["prefabs"] == json{ "Tank.prefab.json" });
	response = run("scene.place_prefab", { {"prefab", "Tank"}, {"position", { 1, 2, 3 }} });
	REQUIRE(response.contains("result"));
	const EntityId other = response["result"]["id"].get<EntityId>();
	const EntityId turret = response["result"]["children"][0].get<EntityId>();
	CHECK(response["result"]["components"]["Transform"]["Position"] == json{ 1.f, 2.f, 3.f });
	CHECK(run("scene.get_tree", json::object())["result"]["layers"][0]["entities"][1]["prefab"] == "Tank.prefab.json");

	CHECK(run("scene.move_entity", { {"entity", turret}, {"index", 0} }).contains("error"));
	CHECK(run("scene.place_prefab", { {"prefab", "Nothing"} }).contains("error"));
	CHECK(run("scene.place_prefab", { {"prefab", "Tank"}, {"position", { 1, 2 }} }).contains("error"));
	CHECK(run("scene.apply_prefab", { {"entity", turret} }).contains("error"));
	CHECK(run("scene.apply_prefab", { {"entity", other} }).contains("error")); // Nothing to apply.

	run("scene.set_components", { {"entity", other}, {"components", { {"UnitTest", { {"Attack", 1}, {"Lives", 1} }} }} });
	response = run("scene.revert_prefab", { {"entity", other}, {"component", "UnitTest"}, {"field", "Lives"} });
	CHECK(response["result"]["prefab"]["overrides"] == json{ {"components", { {"UnitTest", { {"Attack", 1.f} }} }} });
	CHECK(run("scene.apply_prefab", { {"entity", other}, {"component", "UnitTest"}, {"field", "Attack"} }).contains("result"));
	CHECK(run("scene.get_entity", { {"entity", id} })["result"]["components"]["UnitTest"]["Attack"] == 1.f);
	CHECK(run("scene.reload_prefabs", json::object()).contains("result"));
	CHECK(run("scene.unpack_prefab", { {"entity", id} }).contains("result"));
	CHECK(run("scene.unpack_prefab", { {"entity", id} }).contains("error"));
	CHECK(run("scene.load_level", { {"path", "Tank.prefab.json"} })["result"]["entityCount"] == 3);
}
#endif
