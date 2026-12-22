#include "Catch2/catch_amalgamated.hpp"

#include "RSEngine.h"
#include "Core/Remote/RemoteControl.h"
#include "Scene/ComponentReflection.h"
#include "Scene/Level.h"
#include "Scene/LevelSerializer.h"
#include "Scene/SceneManager.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <unordered_set>

using namespace RS;
using json = nlohmann::json;

namespace
{
	enum class DoorKind : uint8 { Wood, Iron, Secret = 200 };

	struct DoorTestComponent
	{
		DoorKind kind = DoorKind::Wood;
		EntityRef key;
		std::vector<EntityRef> guards;
		std::string sound;
		std::vector<std::string> textures;
		std::vector<DoorKind> history;
		std::vector<glm::vec3> path = { glm::vec3(1.f) };
		float speed = 1.f;
	};

	const ComponentInfo& RegisterDoor()
	{
		ComponentReflection::RegisterBuiltIns();
		ComponentReflection::Register<DoorTestComponent>("DoorTest")
			.Enum("Kind", &DoorTestComponent::kind, { {"Wood", DoorKind::Wood}, {"Iron", DoorKind::Iron} })
			.Field("Key", &DoorTestComponent::key).Tooltip("What opens it.")
			.Field("Guards", &DoorTestComponent::guards)
			.Group("Opening")
			.Asset("Sound", &DoorTestComponent::sound, AssetKind::Sound)
			.Asset("Textures", &DoorTestComponent::textures, AssetKind::Texture)
			.Enum("History", &DoorTestComponent::history, { {"Wood", DoorKind::Wood}, {"Iron", DoorKind::Iron} })
			.Field("Path", &DoorTestComponent::path).Range(-5.f, 5.f)
			.Field("Speed", &DoorTestComponent::speed).Range(0.f);
		return *ComponentReflection::Find("DoorTest");
	}

	// "Door" with the child "Guard", and "Key". The door refers to both, and the guard to the door.
	struct DoorLevel
	{
		static void Fill(Level& level)
		{
			const LayerId layer = level.CreateLayer("Default");
			const ECS::Entity door = level.CreateEntity("Door", layer);
			const ECS::Entity guard = level.CreateEntity("Guard", InvalidLayerId, door);
			const ECS::Entity key = level.CreateEntity("Key", layer);
			DoorTestComponent& component = level.GetRegistry().Add<DoorTestComponent>(door);
			component.key = level.GetRef(key);
			component.guards = { level.GetRef(guard), level.GetRef(key), EntityRef{} };
			level.GetRegistry().Add<DoorTestComponent>(guard).key = level.GetRef(door);
		}

		static bool IsIntact(Level& level)
		{
			const ECS::Entity door = level.FindEntity("Door"), guard = level.FindEntity("Guard"), key = level.FindEntity("Key");
			const DoorTestComponent* pDoor = level.GetRegistry().TryGet<DoorTestComponent>(door);
			const DoorTestComponent* pGuard = level.GetRegistry().TryGet<DoorTestComponent>(guard);
			return pDoor && pGuard && key && level.Resolve(pDoor->key) == key && pDoor->guards.size() == 3 &&
				level.Resolve(pDoor->guards[0]) == guard && level.Resolve(pDoor->guards[1]) == key && pDoor->guards[2].IsNull() &&
				level.Resolve(pGuard->key) == door;
		}
	};
}

TEST_CASE("Field types to and from JSON", "[Scene][Fields]")
{
	const ComponentInfo& info = RegisterDoor();
	DoorTestComponent door;
	json values = ComponentReflection::ComponentToJson(info, &door);
	CHECK(values == json{ {"Kind", "Wood"}, {"Key", nullptr}, {"Guards", json::array()}, {"Sound", ""}, {"Textures", json::array()},
		{"History", json::array()}, {"Path", json::array({ json::array({ 1.f, 1.f, 1.f }) })}, {"Speed", 1.f} });

	ComponentReflection::ComponentFromJson(info, &door, json{ {"Kind", "Iron"}, {"Key", 7}, {"Guards", { 1, nullptr, MaxEntityId }}, {"Sound", "a.mp3"},
		{"Textures", { "a.png", "b.png" }}, {"History", { "Iron", "Wood" }}, {"Path", json::array()}, {"Speed", -3} });
	CHECK(door.kind == DoorKind::Iron);
	CHECK(door.key.id == 7);
	CHECK(door.guards == std::vector<EntityRef>{ { 1 }, {}, { MaxEntityId } });
	CHECK(door.sound == "a.mp3");
	CHECK(door.textures == std::vector<std::string>{ "a.png", "b.png" });
	CHECK(door.history == std::vector<DoorKind>{ DoorKind::Iron, DoorKind::Wood });
	CHECK(door.path.empty());
	CHECK(door.speed == -3.f); // Ranges are for the widgets.

	// A value without a name goes both ways as a number.
	door.kind = DoorKind::Secret;
	values = ComponentReflection::ComponentToJson(info, &door);
	CHECK(values["Kind"] == 200);
	DoorTestComponent copy;
	ComponentReflection::ComponentFromJson(info, &copy, values);
	CHECK(copy.kind == DoorKind::Secret);
	CHECK(ComponentReflection::ComponentToJson(info, &copy) == values);

	// Bad values change nothing.
	for (const json& bad : { json{ {"Kind", "Stone"} }, json{ {"Kind", 256} }, json{ {"Kind", 1.5} }, json{ {"Key", "Door"} }, json{ {"Key", -1} }, json{ {"Key", MaxEntityId + 1} },
		json{ {"Guards", 5} }, json{ {"Guards", { 1, "x" }} }, json{ {"Textures", { "c.png", 1 }} }, json{ {"Path", { { 1, 2 } }} }, json{ {"Sound", 1} } })
	{
		INFO(bad.dump());
		CHECK_THROWS(ComponentReflection::ComponentFromJson(info, &copy, bad));
	}
	CHECK(ComponentReflection::ComponentToJson(info, &copy) == values);
}

TEST_CASE("Field descriptions and lists", "[Scene][Fields]")
{
	const ComponentInfo& info = RegisterDoor();
	CHECK(info.FindField("Key")->tooltip == "What opens it.");
	CHECK(info.FindField("Key")->group.empty());
	CHECK_FALSE(info.FindField("Key")->HasRange());
	CHECK(info.FindField("Sound")->group == "Opening");
	CHECK(info.FindField("Speed")->group == "Opening");
	CHECK(info.FindField("Speed")->HasRange());
	CHECK(info.FindField("Path")->pList->element.max == 5.0);

	DoorTestComponent door;
	door.textures = { "a", "b", "c", "d" };
	const FieldInfo& field = *info.FindField("Textures");
	const ListInfo& list = *field.pList;
	void* pField = field.Get(&door);
	list.Move(pField, 0, 2);
	CHECK(door.textures == std::vector<std::string>{ "b", "c", "a", "d" });
	list.Move(pField, 3, 0);
	CHECK(door.textures == std::vector<std::string>{ "d", "b", "c", "a" });
	list.Remove(pField, 1);
	CHECK(door.textures == std::vector<std::string>{ "d", "c", "a" });
	list.Remove(pField, 3);
	list.Move(pField, 0, 3);
	CHECK(door.textures == std::vector<std::string>{ "d", "c", "a" });
}

TEST_CASE("Entity ids", "[Scene][Fields]")
{
	RegisterDoor();
	Level level("Ids");
	const LayerId layer = level.CreateLayer("Default");
	std::unordered_set<EntityId> ids;
	for (int i = 0; i < 1000; ++i)
	{
		const EntityId id = level.GetId(level.CreateEntity("E", layer));
		CHECK((id != InvalidEntityId && id <= MaxEntityId));
		ids.insert(id);
	}
	CHECK(ids.size() == 1000);

	// A wanted id, unless it is taken or not one.
	const ECS::Entity first = level.CreateEntity("First", layer, ECS::NullEntity, 42);
	CHECK(level.GetId(first) == 42);
	CHECK(level.Resolve({ 42 }) == first);
	CHECK(level.GetId(level.CreateEntity("Second", layer, ECS::NullEntity, 42)) != 42);
	CHECK(level.GetId(level.CreateEntity("Large", layer, ECS::NullEntity, MaxEntityId + 1)) <= MaxEntityId);
	CHECK(level.Resolve({ 42 }) == first);

	// Destroyed, also as a child, and the handle reused.
	const ECS::Entity child = level.CreateEntity("Child", layer, first);
	const EntityRef childRef = level.GetRef(child);
	level.DestroyEntity(first);
	CHECK(level.Resolve({ 42 }).IsNull());
	CHECK(level.Resolve(childRef).IsNull());
	CHECK(level.GetId(child) == InvalidEntityId);
	level.CreateEntity("Reused", layer);
	CHECK(level.Resolve({ 42 }).IsNull());
	CHECK(level.Resolve({}).IsNull());
	CHECK(level.GetId(ECS::NullEntity) == InvalidEntityId);

	// Creating fails: no id is left behind.
	CHECK(level.CreateEntity("Bad", 999, ECS::NullEntity, 43).IsNull());
	CHECK(level.GetId(level.CreateEntity("Good", layer, ECS::NullEntity, 43)) == 43);

	// From LevelCommands: the reference can be stored before the entity is in the level.
	const ECS::Entity later = level.GetCommands().CreateEntity("Later", layer);
	const EntityRef laterRef = level.GetRef(later);
	CHECK_FALSE(laterRef.IsNull());
	CHECK(level.Resolve(laterRef).IsNull());
	level.GetCommands().Apply();
	CHECK(level.Resolve(laterRef) == later);
	const EntityRef failed = level.GetRef(level.GetCommands().CreateEntity("Failed", 999));
	level.GetCommands().Apply();
	CHECK(level.Resolve(failed).IsNull());
}

TEST_CASE("Entity references survive", "[Scene][Fields]")
{
	RegisterDoor();
	SceneManager* pScenes = SceneManager::Get();
	pScenes->Init();
	DoorLevel::Fill(pScenes->NewLevel("Doors", false));
	const auto level = [pScenes]() -> Level& { return *pScenes->GetActiveLevel(); };
	REQUIRE(DoorLevel::IsIntact(level()));
	const json document = LevelSerializer::ToJson(level());

	SECTION("Save and load")
	{
		const std::filesystem::path path = std::filesystem::temp_directory_path() / "RSFieldTest" / "Doors.level.json";
		REQUIRE(pScenes->SaveActiveLevel(path.generic_string()));
		REQUIRE(pScenes->LoadLevel(path.generic_string()));
		CHECK(DoorLevel::IsIntact(level()));
		CHECK(LevelSerializer::ToJson(level()) == document);
		std::filesystem::remove_all(path.parent_path());
	}
	SECTION("Undo of a delete")
	{
		level().DestroyEntity(level().FindEntity("Key"));
		const EntityRef key = level().GetRegistry().Get<DoorTestComponent>(level().FindEntity("Door")).key;
		CHECK_FALSE(key.IsNull());
		CHECK(level().Resolve(key).IsNull());
		CHECK_FALSE(LevelSerializer::ToJson(level()) == document);
		REQUIRE(pScenes->RestoreLevel(document, "", ""));
		CHECK(DoorLevel::IsIntact(level()));
	}
	SECTION("Play and Stop")
	{
		pScenes->StartPlaying();
		level().DestroyEntity(level().FindEntity("Key"));
		pScenes->Update(0.1f);
		pScenes->StopPlaying();
		CHECK(DoorLevel::IsIntact(level()));
		CHECK(LevelSerializer::ToJson(level()) == document);
	}
	SECTION("Duplicate")
	{
		const ECS::Entity copy = level().DuplicateEntity(level().FindEntity("Door"));
		REQUIRE(copy);
		const ECS::Entity guard = level().GetChildren(copy)[0];
		CHECK(level().GetId(copy) != level().GetId(level().FindEntity("Door")));
		// To the copies inside, to the original outside.
		const DoorTestComponent& door = level().GetRegistry().Get<DoorTestComponent>(copy);
		CHECK(level().Resolve(door.key) == level().FindEntity("Key"));
		CHECK(level().Resolve(door.guards[0]) == guard);
		CHECK(level().Resolve(door.guards[1]) == level().FindEntity("Key"));
		CHECK(level().Resolve(level().GetRegistry().Get<DoorTestComponent>(guard).key) == copy);
		CHECK(DoorLevel::IsIntact(level())); // FindEntity finds the originals.
	}
	pScenes->Release();
}

TEST_CASE("Level files with missing and duplicate ids", "[Scene][Fields]")
{
	RegisterDoor();
	Level level("Doors");
	DoorLevel::Fill(level);
	const json document = LevelSerializer::ToJson(level);
	CHECK(document["version"] == LevelSerializer::FormatVersion);
	CHECK(document["layers"][0]["entities"][0]["id"] == level.GetId(level.FindEntity("Door")));

	SECTION("Version 1")
	{
		json old = document;
		old["version"] = 1;
		json& entities = old["layers"][0]["entities"];
		entities[0].erase("id");
		entities[0]["children"][0].erase("id");
		entities[1].erase("id");
		for (json* pEntity : { &entities[0], &entities[0]["children"][0] })
			(*pEntity)["components"].erase("DoorTest");
		LevelLoadResult loaded = LevelSerializer::FromJson(old);
		REQUIRE(loaded);
		CHECK(loaded.warnings.empty());
		CHECK(loaded.pLevel->GetEntityCount() == 3);
		const json saved = LevelSerializer::ToJson(*loaded.pLevel);
		CHECK(saved["version"] == LevelSerializer::FormatVersion);
		CHECK(saved["layers"][0]["entities"][1]["id"].get<EntityId>() != InvalidEntityId);
	}
	SECTION("The first keeps an id that is there twice")
	{
		json changed = document;
		json& entities = changed["layers"][0]["entities"];
		entities.push_back(entities[1]);
		entities[2]["name"] = "Copy";
		LevelLoadResult loaded = LevelSerializer::FromJson(changed);
		REQUIRE(loaded);
		CHECK(loaded.warnings.size() == 1);
		CHECK(loaded.warningSummary.size() == 1);
		CHECK(DoorLevel::IsIntact(*loaded.pLevel));
		CHECK(loaded.pLevel->GetId(loaded.pLevel->FindEntity("Copy")) != loaded.pLevel->GetId(loaded.pLevel->FindEntity("Key")));
	}
	SECTION("What is not an id")
	{
		for (const json& id : { json("x"), json(0), json(-4), json(MaxEntityId + 1), json(1.5), json(nullptr) })
		{
			json changed = document;
			changed["layers"][0]["entities"][1]["id"] = id;
			LevelLoadResult loaded = LevelSerializer::FromJson(changed);
			REQUIRE(loaded);
			CHECK(loaded.warnings.size() == 1);
			CHECK(loaded.pLevel->GetId(loaded.pLevel->FindEntity("Key")) != InvalidEntityId);
		}
	}
}

#if RS_REMOTE_CONTROL_ENABLED
TEST_CASE("Remote commands with references", "[Scene][Fields][RemoteControl]")
{
	RegisterDoor();
	SceneManager* pScenes = SceneManager::Get();
	pScenes->Init();
	pScenes->NewLevel("Remote");
	const auto run = [](const char* pCommand, const json& params) { return RemoteControl::ExecuteForTest(pCommand, params); };

	const EntityId key = run("scene.create_entity", { {"name", "Key"} })["result"]["id"].get<EntityId>();
	json response = run("scene.create_entity", { {"name", "Door"}, {"components", { {"DoorTest", { {"Kind", "Iron"}, {"Key", key}, {"Guards", { key, nullptr }} }} }} });
	REQUIRE(response.contains("result"));
	const EntityId door = response["result"]["id"].get<EntityId>();
	CHECK(response["result"]["components"]["DoorTest"]["Key"] == key);

	// References to nothing are errors, and create and change nothing.
	const size_t count = pScenes->GetActiveLevel()->GetEntityCount();
	CHECK(run("scene.create_entity", { {"components", { {"DoorTest", { {"Key", key ^ 1} }} }} }).contains("error"));
	CHECK(pScenes->GetActiveLevel()->GetEntityCount() == count);
	CHECK(run("scene.set_components", { {"entity", door}, {"components", { {"DoorTest", { {"Kind", "Wood"}, {"Guards", { key ^ 1 }} }} }} }).contains("error"));
	CHECK(run("scene.get_entity", { {"entity", door} })["result"]["components"]["DoorTest"]["Kind"] == "Iron");
	CHECK(run("scene.set_components", { {"entity", door}, {"components", { {"DoorTest", { {"Key", nullptr} }} }} }).contains("result"));

	// Ids stay right when the level is restored.
	REQUIRE(pScenes->RestoreLevel(LevelSerializer::ToJson(*pScenes->GetActiveLevel()), "", ""));
	CHECK(run("scene.get_entity", { {"entity", door} })["result"]["name"] == "Door");

	response = run("scene.component_types", json::object());
	for (const json& type : response["result"]["components"])
	{
		if (type["name"] != "DoorTest")
			continue;
		CHECK(type["fields"][0] == json{ {"name", "Kind"}, {"type", "enum"}, {"values", { "Wood", "Iron" }} });
		CHECK(type["fields"][1] == json{ {"name", "Key"}, {"type", "entity"}, {"description", "What opens it."} });
		CHECK(type["fields"][2]["element"]["type"] == "entity");
		CHECK(type["fields"][3] == json{ {"name", "Sound"}, {"type", "asset"}, {"asset", "sound"}, {"group", "Opening"} });
		CHECK(type["fields"][7] == json{ {"name", "Speed"}, {"type", "float"}, {"min", 0.0}, {"group", "Opening"} });
	}
	pScenes->Release();
}
#endif
