#include "Catch2/catch_amalgamated.hpp"

#include "RSEngine.h"
#include "ECS/Registry.h"
#include "ECS/System.h"
#include "Core/Remote/RemoteControl.h"
#include "Scene/ComponentReflection.h"
#include "Scene/Level.h"
#include "Scene/LevelSerializer.h"
#include "Scene/SceneManager.h"
#include "Scene/UnknownData.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>

using namespace RS;

namespace
{
	struct Position { float x = 0.f, y = 0.f; };
	struct Velocity { float x = 0.f, y = 0.f; };
	struct Tag {};
}

TEST_CASE("ECS entities", "[ECS]")
{
	ECS::Registry registry;
	ECS::Entity a = registry.Create();
	ECS::Entity b = registry.Create();
	CHECK(registry.IsValid(a));
	CHECK(registry.IsValid(b));
	CHECK(a != b);
	CHECK(registry.GetAliveCount() == 2);
	CHECK(ECS::Entity::FromId(a.ToId()) == a);
	CHECK(ECS::Entity::FromId(0).IsNull());
	CHECK(ECS::NullEntity.ToId() == 0);

	registry.Destroy(a);
	CHECK_FALSE(registry.IsValid(a));
	CHECK(registry.GetAliveCount() == 1);

	// The index is reused with a new generation, so the old handle stays invalid.
	ECS::Entity c = registry.Create();
	CHECK(c.index == a.index);
	CHECK(c.generation != a.generation);
	CHECK_FALSE(registry.IsValid(a));
	CHECK(registry.IsValid(c));

	registry.Clear();
	CHECK_FALSE(registry.IsValid(b));
	CHECK_FALSE(registry.IsValid(c));
	CHECK(registry.GetAliveCount() == 0);
}

TEST_CASE("ECS components", "[ECS]")
{
	ECS::Registry registry;
	ECS::Entity a = registry.Create();
	ECS::Entity b = registry.Create();
	ECS::Entity c = registry.Create();

	registry.Add<Position>(a, Position{ 1.f, 2.f });
	registry.Add<Position>(b, Position{ 3.f, 4.f });
	registry.Add<Position>(c, Position{ 5.f, 6.f });
	registry.Add<Velocity>(b, Velocity{ 10.f, 0.f });
	registry.Add<Tag>(c);

	CHECK(registry.Has<Position>(a));
	CHECK_FALSE(registry.Has<Velocity>(a));
	CHECK(registry.HasAll<Position, Velocity>(b));
	CHECK(registry.Get<Position>(b).x == 3.f);
	CHECK(registry.TryGet<Velocity>(a) == nullptr);
	CHECK(registry.Count<Position>() == 3);

	// Replacing keeps one component.
	registry.Add<Position>(a, Position{ 7.f, 8.f });
	CHECK(registry.Count<Position>() == 3);
	CHECK(registry.Get<Position>(a).x == 7.f);

	// Removing from the middle keeps the others intact (swap and pop).
	CHECK(registry.Remove<Position>(a));
	CHECK_FALSE(registry.Remove<Position>(a));
	CHECK(registry.Get<Position>(b).y == 4.f);
	CHECK(registry.Get<Position>(c).y == 6.f);

	// Destroying an entity removes all of its components, and a stale handle sees none.
	registry.Destroy(c);
	CHECK(registry.Count<Position>() == 1);
	CHECK(registry.Count<Tag>() == 0);
	ECS::Entity d = registry.Create(); // Reuses c's index.
	CHECK_FALSE(registry.Has<Position>(d));
	CHECK_FALSE(registry.Has<Position>(c));

	// Type erased access.
	CHECK(registry.Has(b, ECS::GetComponentTypeId<Velocity>()));
	CHECK(registry.GetRaw(b, ECS::GetComponentTypeId<Velocity>()) == registry.TryGet<Velocity>(b));
	registry.CopyComponents(b, d);
	CHECK(registry.Get<Velocity>(d).x == 10.f);
	CHECK(registry.Get<Position>(d).x == 3.f);
}

TEST_CASE("ECS Each and systems", "[ECS]")
{
	ECS::Registry registry;
	for (int i = 0; i < 10; ++i)
	{
		ECS::Entity e = registry.Create();
		registry.Add<Position>(e, Position{ (float)i, 0.f });
		if (i % 2 == 0)
			registry.Add<Velocity>(e, Velocity{ 1.f, 2.f });
	}

	int count = 0;
	registry.Each<Position, Velocity>([&](ECS::Entity, Position& p, Velocity& v)
		{
			p.x += v.x;
			p.y += v.y;
			++count;
		});
	CHECK(count == 5);

	int moved = 0;
	registry.Each<Position>([&](ECS::Entity, Position& p) { if (p.y == 2.f) ++moved; });
	CHECK(moved == 5);

	// Removing the current entity's components of another type while iterating.
	registry.Each<Position>([&](ECS::Entity e, Position&) { registry.Remove<Velocity>(e); });
	CHECK(registry.Count<Velocity>() == 0);

	struct MoveSystem : ECS::System
	{
		int runs = 0;
		const char* GetName() const override { return "Move"; }
		void Update(const ECS::SystemContext& ctx) override
		{
			++runs;
			ctx.registry.Each<Position>([&](ECS::Entity, Position& p) { p.x += ctx.deltaTime; });
		}
	};
	ECS::SystemScheduler scheduler;
	MoveSystem& system = scheduler.Add<MoveSystem>();
	scheduler.Update(ECS::SystemContext{ registry, 1.f, false });
	CHECK(system.runs == 0); // Game logic does not run while editing.
	scheduler.Update(ECS::SystemContext{ registry, 1.f, true });
	CHECK(system.runs == 1);
	CHECK(scheduler.Get<MoveSystem>() == &system);
}

TEST_CASE("Level layers and hierarchy", "[Scene]")
{
	Level level("Test");
	const LayerId background = level.CreateLayer("Background");
	const LayerId foreground = level.CreateLayer("Foreground");
	CHECK(level.GetLayerIndex(background) == 0);
	CHECK(level.GetLayerIndex(foreground) == 1);

	ECS::Entity root = level.CreateEntity("Root", background);
	ECS::Entity child = level.CreateEntity("Child", InvalidLayerId, root);
	ECS::Entity grandChild = level.CreateEntity("GrandChild", InvalidLayerId, child);
	REQUIRE(root);
	REQUIRE(child);
	CHECK(level.GetParent(child) == root);
	CHECK(level.GetLayerOf(grandChild) == background);
	CHECK(level.GetLayer(background)->roots.size() == 1);
	CHECK(level.IsAncestorOf(root, grandChild));
	CHECK_FALSE(level.IsAncestorOf(grandChild, root));
	CHECK(level.FindEntity("GrandChild") == grandChild);
	CHECK(level.CreateEntity("Nope", 999).IsNull());

	// No cycles.
	CHECK_FALSE(level.SetParent(root, grandChild));

	// Moving a subtree to another layer moves its descendants too.
	CHECK(level.MoveToLayer(child, foreground));
	CHECK(level.GetParent(child).IsNull());
	CHECK(level.GetLayerOf(grandChild) == foreground);
	CHECK(level.GetChildren(root).empty());

	// Draw order: layers in order, parents before children.
	std::vector<std::string> order;
	level.ForEachInDrawOrder([&](ECS::Entity e, const Layer&, uint32) { order.push_back(level.GetEntityName(e)); });
	CHECK(order == std::vector<std::string>{ "Root", "Child", "GrandChild" });

	CHECK(level.MoveLayer(foreground, 0));
	order.clear();
	level.ForEachInDrawOrder([&](ECS::Entity e, const Layer&, uint32) { order.push_back(level.GetEntityName(e)); });
	CHECK(order == std::vector<std::string>{ "Child", "GrandChild", "Root" });

	// Sibling order.
	ECS::Entity second = level.CreateEntity("Second", background);
	CHECK(level.GetSiblingIndex(second) == 1);
	CHECK(level.SetSiblingIndex(second, 0));
	CHECK(level.GetLayer(background)->roots.front() == second);

	// Destroying removes the subtree.
	const size_t before = level.GetEntityCount();
	level.DestroyEntity(child);
	CHECK(level.GetEntityCount() == before - 2);
	CHECK_FALSE(level.IsValid(grandChild));

	// Destroying a layer removes its entities.
	CHECK(level.DestroyLayer(background));
	CHECK(level.GetEntityCount() == 0);
	CHECK(level.GetLayers().size() == 1);
}

TEST_CASE("Level transforms and duplication", "[Scene]")
{
	Level level("Test");
	const LayerId layer = level.CreateLayer("Main");
	ECS::Registry& registry = level.GetRegistry();

	ECS::Entity parent = level.CreateEntity("Parent", layer);
	ECS::Entity child = level.CreateEntity("Child", layer, parent);
	registry.Get<TransformComponent>(parent).position = glm::vec3(100.f, 0.f, 0.f);
	registry.Get<TransformComponent>(parent).rotation = glm::vec3(0.f, 0.f, 90.f);
	registry.Get<TransformComponent>(child).position = glm::vec3(10.f, 0.f, 0.f);
	registry.Add<SpriteComponent>(child).color = glm::vec4(1.f, 0.f, 0.f, 1.f);

	level.Update(0.016f); // The transform system runs while editing.
	const glm::vec3 childWorld = glm::vec3(registry.Get<WorldTransformComponent>(child).matrix[3]);
	CHECK(childWorld.x == Catch::Approx(100.f).margin(1e-4));
	CHECK(childWorld.y == Catch::Approx(10.f).margin(1e-4));

	ECS::Entity copy = level.DuplicateEntity(parent);
	REQUIRE(copy);
	CHECK(copy != parent);
	CHECK(level.GetSiblingIndex(copy) == 1);
	REQUIRE(level.GetChildren(copy).size() == 1);
	ECS::Entity copiedChild = level.GetChildren(copy)[0];
	CHECK(copiedChild != child);
	CHECK(level.GetParent(copiedChild) == copy);
	CHECK(registry.Get<SpriteComponent>(copiedChild).color.r == 1.f);
	CHECK(level.GetChildren(parent).size() == 1); // The original keeps its child.
	CHECK(level.GetEntityCount() == 4);
}

TEST_CASE("Component reflection", "[Scene]")
{
	ComponentReflection::RegisterBuiltIns();
	const ComponentInfo* pSprite = ComponentReflection::Find("Sprite");
	REQUIRE(pSprite);
	CHECK(pSprite->typeId == ECS::GetComponentTypeId<SpriteComponent>());
	CHECK(ComponentReflection::Find(ECS::GetComponentTypeId<TransformComponent>())->name == "Transform");

	SpriteComponent sprite;
	ComponentReflection::ComponentFromJson(*pSprite, &sprite, nlohmann::json{ {"Size", {64, 32}}, {"Texture", "test.png"} });
	CHECK(sprite.size == glm::vec2(64.f, 32.f));
	CHECK(sprite.texture == "test.png");

	nlohmann::json json = ComponentReflection::ComponentToJson(*pSprite, &sprite);
	CHECK(json["Size"] == nlohmann::json({ 64.f, 32.f }));
	CHECK(json["Visible"] == true);

	// A bad request changes nothing.
	CHECK_THROWS(ComponentReflection::ComponentFromJson(*pSprite, &sprite, nlohmann::json{ {"Size", {1, 1}}, {"Nope", 1} }));
	CHECK_THROWS(ComponentReflection::ComponentFromJson(*pSprite, &sprite, nlohmann::json{ {"Size", {1, 1}}, {"Color", "red"} }));
	CHECK(sprite.size == glm::vec2(64.f, 32.f));
}

TEST_CASE("Level save and load", "[Scene]")
{
	ComponentReflection::RegisterBuiltIns();

	Level level("Saved");
	const LayerId background = level.CreateLayer("Background");
	const LayerId ui = level.CreateLayer("UI");
	level.GetLayer(ui)->visible = false;
	level.GetLayer(ui)->locked = true;

	ECS::Entity player = level.CreateEntity("Player", background);
	ECS::Entity sword = level.CreateEntity("Sword", InvalidLayerId, player);
	ECS::Entity shield = level.CreateEntity("Shield", InvalidLayerId, player);
	level.CreateEntity("Sky", background);
	level.CreateEntity("Button", ui);

	ECS::Registry& registry = level.GetRegistry();
	registry.Get<TransformComponent>(player).position = { 10.f, 20.f, 30.f };
	registry.Get<TransformComponent>(sword).rotation = { 0.f, 0.f, 45.f };
	registry.Add<SpriteComponent>(player).color = { 0.25f, 0.5f, 0.75f, 1.f };
	MeshComponent& mesh = registry.Add<MeshComponent>(shield);
	mesh.mesh = "@Sphere";
	mesh.castShadows = false;

	const nlohmann::json document = LevelSerializer::ToJson(level);
	CHECK(document["format"] == LevelSerializer::FormatName);
	CHECK(document["layers"][0]["entities"][0]["children"][1]["name"] == "Shield");
	CHECK_FALSE(document["layers"][0]["entities"][0]["components"].contains("Name"));

	LevelLoadResult loaded = LevelSerializer::FromJson(document);
	REQUIRE(loaded);
	CHECK(loaded.warnings.empty());
	Level& copy = *loaded.pLevel;
	CHECK(copy.GetName() == "Saved");
	REQUIRE(copy.GetLayers().size() == 2);
	CHECK(copy.GetLayers()[1].name == "UI");
	CHECK_FALSE(copy.GetLayers()[1].visible);
	CHECK(copy.GetLayers()[1].locked);
	CHECK(copy.GetEntityCount() == 5);

	// Same tree, same order.
	const ECS::Entity copyPlayer = copy.GetLayers()[0].roots[0];
	CHECK(copy.GetEntityName(copyPlayer) == "Player");
	CHECK(copy.GetEntityName(copy.GetLayers()[0].roots[1]) == "Sky");
	REQUIRE(copy.GetChildren(copyPlayer).size() == 2);
	const ECS::Entity copySword = copy.GetChildren(copyPlayer)[0];
	const ECS::Entity copyShield = copy.GetChildren(copyPlayer)[1];
	CHECK(copy.GetEntityName(copyShield) == "Shield");

	ECS::Registry& copyRegistry = copy.GetRegistry();
	CHECK(copyRegistry.Get<TransformComponent>(copyPlayer).position == glm::vec3(10.f, 20.f, 30.f));
	CHECK(copyRegistry.Get<TransformComponent>(copySword).rotation == glm::vec3(0.f, 0.f, 45.f));
	CHECK(copyRegistry.Get<SpriteComponent>(copyPlayer).color == glm::vec4(0.25f, 0.5f, 0.75f, 1.f));
	CHECK_FALSE(copyRegistry.Has<SpriteComponent>(copySword));
	CHECK(copyRegistry.Get<MeshComponent>(copyShield).mesh == "@Sphere");
	CHECK_FALSE(copyRegistry.Get<MeshComponent>(copyShield).castShadows);
	// World transforms are computed on load: the sword sits at its parent's position.
	CHECK(glm::vec3(copyRegistry.Get<WorldTransformComponent>(copySword).matrix[3]) == glm::vec3(10.f, 20.f, 30.f));

	// Saving the loaded level gives the same document.
	CHECK(LevelSerializer::ToJson(copy) == document);

	// Unknown components and fields are kept, and values that do not fit are dropped, with warnings.
	nlohmann::json changed = document;
	nlohmann::json& playerJson = changed["layers"][0]["entities"][0];
	playerJson["components"]["Jetpack"] = { {"Fuel", 3} };
	playerJson["components"]["Sprite"]["Sparkle"] = true;
	playerJson["components"]["Sprite"]["Size"] = "big";
	LevelLoadResult lenient = LevelSerializer::FromJson(changed);
	REQUIRE(lenient);
	CHECK(lenient.warnings.size() == 3);
	const ECS::Entity lenientPlayer = lenient.pLevel->GetLayers()[0].roots[0];
	CHECK(lenient.pLevel->GetRegistry().Get<SpriteComponent>(lenientPlayer).size == SpriteComponent{}.size);
	CHECK(lenient.pLevel->GetRegistry().Get<SpriteComponent>(lenientPlayer).color == glm::vec4(0.25f, 0.5f, 0.75f, 1.f));

	const nlohmann::json lenientSaved = LevelSerializer::ToJson(*lenient.pLevel)["layers"][0]["entities"][0]["components"];
	CHECK(lenientSaved["Jetpack"] == nlohmann::json{ {"Fuel", 3} });
	CHECK(lenientSaved["Sprite"]["Sparkle"] == true);
	CHECK(lenientSaved["Sprite"]["Size"].is_array()); // The default, not the value that did not fit.

	// Broken files fail.
	CHECK_FALSE(LevelSerializer::FromJson(nlohmann::json::array()));
	CHECK_FALSE(LevelSerializer::FromJson(nlohmann::json{ {"format", "Other"}, {"version", 1} }));
	CHECK_FALSE(LevelSerializer::FromJson(nlohmann::json{ {"format", LevelSerializer::FormatName}, {"version", LevelSerializer::FormatVersion + 1} }));
	nlohmann::json badLayers = document;
	badLayers["layers"][0]["entities"] = "none";
	LevelLoadResult broken = LevelSerializer::FromJson(badLayers);
	CHECK_FALSE(broken);
	CHECK_FALSE(broken.error.empty());

	// Through a file.
	const std::string path = (std::filesystem::temp_directory_path() / "RSLevelTest" / "Saved.level.json").generic_string();
	std::string error;
	REQUIRE(LevelSerializer::SaveToFile(level, path, &error));
	LevelLoadResult fromFile = LevelSerializer::LoadFromFile(path);
	REQUIRE(fromFile);
	CHECK(LevelSerializer::ToJson(*fromFile.pLevel) == document);
	CHECK_FALSE(LevelSerializer::LoadFromFile(path + ".missing"));
	std::filesystem::remove_all(std::filesystem::path(path).parent_path());

	CHECK(LevelSerializer::GetLevelNameFromPath("a/b/Main.level.json") == "Main");
	CHECK(LevelSerializer::GetLevelNameFromPath("Other.json") == "Other");
}

namespace
{
	// "Root" with "Child", and what a build without some game's module does not know on both.
	nlohmann::json MakeDocumentWithUnknownData()
	{
		Level level("Unknown");
		const LayerId layer = level.CreateLayer("Default");
		const ECS::Entity root = level.CreateEntity("Root", layer);
		level.CreateEntity("Child", InvalidLayerId, root);
		level.GetRegistry().Add<SpriteComponent>(root);

		nlohmann::json document = LevelSerializer::ToJson(level);
		nlohmann::json& rootJson = document["layers"][0]["entities"][0];
		rootJson["components"]["Jetpack"] = { {"Fuel", 3}, {"Nozzles", { {{"Angle", 0.1}}, nullptr }} };
		rootJson["components"]["Marker"] = "not an object";
		rootJson["components"]["Sprite"]["Sparkle"] = { {"Rate", 0.1} };
		rootJson["children"][0]["components"]["Jetpack"] = { {"Fuel", 7} };
		rootJson["children"][0]["components"]["Transform"]["Pivot"] = { 1, 2 };
		return document;
	}
}

TEST_CASE("Unknown level data is kept", "[Scene]")
{
	ComponentReflection::RegisterBuiltIns();
	const nlohmann::json document = MakeDocumentWithUnknownData();
	LevelLoadResult loaded = LevelSerializer::FromJson(document);
	REQUIRE(loaded);
	Level& level = *loaded.pLevel;
	ECS::Registry& registry = level.GetRegistry();
	const ECS::Entity root = level.FindEntity("Root");

	SECTION("Loading and saving gives the same document")
	{
		CHECK(loaded.warnings.size() == 5);
		CHECK(loaded.warningSummary.size() == 4); // Both Jetpacks in one line.
		CHECK(LevelSerializer::ToJson(level).dump() == document.dump());
		CHECK(UnknownData::GetComponentNames(registry, root) == std::vector<std::string>{ "Jetpack", "Marker" });
	}
	SECTION("Unknown fields are kept next to edited ones")
	{
		registry.Get<SpriteComponent>(root).texture = "test.png";
		const nlohmann::json sprite = LevelSerializer::ToJson(level)["layers"][0]["entities"][0]["components"]["Sprite"];
		CHECK(sprite["Texture"] == "test.png");
		CHECK(sprite["Sparkle"] == nlohmann::json{ {"Rate", 0.1} });
	}
	SECTION("Unknown fields go with their component")
	{
		const ComponentInfo& info = *ComponentReflection::Find("Sprite");
		CHECK(UnknownData::RemoveComponent(registry, root, info));
		CHECK_FALSE(UnknownData::RemoveComponent(registry, root, info));
		CHECK_FALSE(LevelSerializer::ToJson(level)["layers"][0]["entities"][0]["components"].contains("Sprite"));
		info.add(registry, root);
		CHECK_FALSE(LevelSerializer::ToJson(level)["layers"][0]["entities"][0]["components"]["Sprite"].contains("Sparkle"));
	}
	SECTION("Unknown components can be removed")
	{
		CHECK(UnknownData::RemoveUnknownComponent(registry, root, "Jetpack"));
		CHECK_FALSE(UnknownData::RemoveUnknownComponent(registry, root, "Jetpack"));
		CHECK(UnknownData::GetComponentNames(registry, root) == std::vector<std::string>{ "Marker" });
		CHECK_FALSE(LevelSerializer::ToJson(level)["layers"][0]["entities"][0]["components"].contains("Jetpack"));
	}
	SECTION("A duplicate has its own copy")
	{
		const ECS::Entity copy = level.DuplicateEntity(root);
		REQUIRE(copy);
		CHECK(UnknownData::RemoveUnknownComponent(registry, root, "Jetpack"));
		CHECK(UnknownData::GetComponentNames(registry, copy) == std::vector<std::string>{ "Jetpack", "Marker" });
		CHECK(UnknownData::GetComponentNames(registry, level.GetChildren(copy)[0]) == std::vector<std::string>{ "Jetpack" });
	}
}

TEST_CASE("SceneManager keeps unknown data", "[Scene]")
{
	SceneManager* pScenes = SceneManager::Get();
	pScenes->Init();
	const nlohmann::json document = MakeDocumentWithUnknownData();
	const std::filesystem::path path = std::filesystem::temp_directory_path() / "RSLevelTest3" / "Unknown.level.json";
	std::filesystem::create_directories(path.parent_path());
	std::ofstream(path) << document.dump();

	// Opening the level is not a change.
	REQUIRE(pScenes->LoadLevel(path.generic_string()));
	CHECK_FALSE(pScenes->HasUnsavedChanges());

	// Undo keeps it.
	REQUIRE(pScenes->RestoreLevel(LevelSerializer::ToJson(*pScenes->GetActiveLevel()), path.generic_string(), ""));
	CHECK_FALSE(pScenes->HasUnsavedChanges());

	REQUIRE(pScenes->SaveActiveLevel());
	std::ifstream file(path);
	CHECK(nlohmann::json::parse(file) == document);
	file.close();

#if RS_REMOTE_CONTROL_ENABLED
	const EntityId root = pScenes->GetActiveLevel()->GetId(pScenes->GetActiveLevel()->FindEntity("Root"));
	nlohmann::json response = RemoteControl::ExecuteForTest("scene.get_entity", { {"entity", root} });
	CHECK(response["result"]["unknownComponents"] == nlohmann::json{ "Jetpack", "Marker" });
	CHECK_FALSE(response["result"]["components"].contains("Jetpack"));
	response = RemoteControl::ExecuteForTest("scene.remove_component", { {"entity", root}, {"component", "Jetpack"} });
	CHECK(response["result"]["removed"] == true);
	response = RemoteControl::ExecuteForTest("scene.remove_component", { {"entity", root}, {"component", "Jetpack"} });
	CHECK(response.contains("error"));
#endif

	pScenes->Release();
	std::filesystem::remove_all(path.parent_path());
}

TEST_CASE("Level settings", "[Scene]")
{
	Level level("Flat");
	CHECK(level.GetSettings().dimension == LevelDimension::ThreeD); // The default.
	level.GetSettings().dimension = LevelDimension::TwoD;

	const nlohmann::json document = LevelSerializer::ToJson(level);
	CHECK(document["settings"]["dimension"] == "2D");
	LevelLoadResult loaded = LevelSerializer::FromJson(document);
	REQUIRE(loaded);
	CHECK(loaded.pLevel->GetSettings().Is2D());

	// Files from before the settings existed open as 3D; a bad value is a warning, not a failure.
	nlohmann::json old = document;
	old.erase("settings");
	LevelLoadResult fromOld = LevelSerializer::FromJson(old);
	REQUIRE(fromOld);
	CHECK(fromOld.warnings.empty());
	CHECK(fromOld.pLevel->GetSettings().dimension == LevelDimension::ThreeD);

	nlohmann::json bad = document;
	bad["settings"]["dimension"] = "4D";
	LevelLoadResult fromBad = LevelSerializer::FromJson(bad);
	REQUIRE(fromBad);
	CHECK(fromBad.warnings.size() == 1);

	LevelDimension dimension = LevelDimension::ThreeD;
	CHECK(LevelDimensionFromString("2d", dimension));
	CHECK(dimension == LevelDimension::TwoD);
	CHECK_FALSE(LevelDimensionFromString("flat", dimension));
	CHECK(dimension == LevelDimension::TwoD);
}

TEST_CASE("SceneManager level files", "[Scene]")
{
	SceneManager* pScenes = SceneManager::Get();
	pScenes->Init();
	pScenes->NewLevel("Untitled");
	CHECK_FALSE(pScenes->HasUnsavedChanges());
	CHECK(pScenes->GetActiveLevelPath().empty());

	Level& level = *pScenes->GetActiveLevel();
	level.CreateEntity("Thing", level.GetLayers().front().id);
	CHECK(pScenes->HasUnsavedChanges());
	CHECK_FALSE(pScenes->SaveActiveLevel()); // No file yet.

	const std::string path = (std::filesystem::temp_directory_path() / "RSLevelTest2" / "Named.level.json").generic_string();
	REQUIRE(pScenes->SaveActiveLevel(path));
	CHECK(pScenes->GetActiveLevel()->GetName() == "Named"); // "Untitled" takes the file's name.
	CHECK(pScenes->GetActiveLevelPath() == path);
	CHECK_FALSE(pScenes->HasUnsavedChanges());

	const uint64 generation = pScenes->GetLevelGeneration();
	pScenes->NewLevel("Other");
	CHECK(pScenes->GetLevelGeneration() != generation);

	REQUIRE(pScenes->LoadLevel(path));
	CHECK(pScenes->GetActiveLevel()->FindEntity("Thing"));
	CHECK(pScenes->GetActiveLevelPath() == path);
	CHECK_FALSE(pScenes->HasUnsavedChanges());

	// A failed load keeps the open level.
	CHECK_FALSE(pScenes->LoadLevel(path + ".missing.json"));
	CHECK(pScenes->GetActiveLevel()->FindEntity("Thing"));

	std::filesystem::remove_all(std::filesystem::path(path).parent_path());
	pScenes->Release();
}

#if RS_REMOTE_CONTROL_ENABLED
TEST_CASE("Scene remote commands", "[Scene][RemoteControl]")
{
	using json = nlohmann::json;
	SceneManager* pScenes = SceneManager::Get();
	pScenes->Init();
	pScenes->NewLevel("Remote");

	json response = RemoteControl::ExecuteForTest("scene.create_entity", json{ {"name", "Player"},
		{"components", { {"Transform", { {"Position", {5, 6, 0}} }}, {"Sprite", { {"Color", {0, 1, 0, 1}} }} }} });
	REQUIRE(response.contains("result"));
	const uint64 player = response["result"]["id"].get<uint64>();
	CHECK(response["result"]["components"]["Sprite"]["Color"] == json({ 0.f, 1.f, 0.f, 1.f }));

	response = RemoteControl::ExecuteForTest("scene.create_entity", json{ {"name", "Sword"}, {"parent", player} });
	REQUIRE(response.contains("result"));
	const uint64 sword = response["result"]["id"].get<uint64>();

	response = RemoteControl::ExecuteForTest("scene.get_tree");
	REQUIRE(response.contains("result"));
	CHECK(response["result"]["layers"][0]["entities"][0]["name"] == "Player");
	CHECK(response["result"]["layers"][0]["entities"][0]["children"][0]["id"] == sword);

	// Bad input is an error and changes nothing.
	response = RemoteControl::ExecuteForTest("scene.set_components", json{ {"entity", player}, {"components", { {"Sprite", { {"Size", "big"} }} }} });
	CHECK(response.contains("error"));
	response = RemoteControl::ExecuteForTest("scene.move_entity", json{ {"entity", player}, {"parent", sword} });
	CHECK(response.contains("error"));
	response = RemoteControl::ExecuteForTest("scene.remove_component", json{ {"entity", player}, {"component", "Transform"} });
	CHECK(response.contains("error"));

	response = RemoteControl::ExecuteForTest("scene.create_layer", json{ {"name", "UI"} });
	const LayerId ui = response["result"]["id"].get<LayerId>();
	response = RemoteControl::ExecuteForTest("scene.move_entity", json{ {"entity", sword}, {"layer", ui} });
	CHECK(response["result"]["layer"] == ui);
	CHECK(response["result"]["parent"].is_null());

	response = RemoteControl::ExecuteForTest("scene.update_level", json{ {"name", "Renamed"}, {"dimension", "2D"} });
	REQUIRE(response.contains("result"));
	CHECK(pScenes->GetActiveLevel()->GetName() == "Renamed");
	CHECK(pScenes->GetActiveLevel()->GetSettings().Is2D());
	response = RemoteControl::ExecuteForTest("scene.update_level", json{ {"name", "Bad"}, {"dimension", "4D"} });
	CHECK(response.contains("error"));
	CHECK(pScenes->GetActiveLevel()->GetName() == "Renamed"); // Nothing changed.
	response = RemoteControl::ExecuteForTest("scene.get_tree");
	CHECK(response["result"]["settings"]["dimension"] == "2D");

	response = RemoteControl::ExecuteForTest("scene.destroy_entity", json{ {"entity", player} });
	CHECK(response.contains("result"));
	CHECK(pScenes->GetActiveLevel()->GetEntityCount() == 1);

	pScenes->Release();
}
#endif
