#include "Catch2/catch_amalgamated.hpp"

#include "RSEngine.h"
#include "ECS/Registry.h"
#include "ECS/System.h"
#include "Core/Remote/RemoteControl.h"
#include "Scene/ComponentReflection.h"
#include "Scene/Level.h"
#include "Scene/SceneManager.h"

#include <nlohmann/json.hpp>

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

	level.Update(0.016f, false); // The transform system runs while editing.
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

	response = RemoteControl::ExecuteForTest("scene.destroy_entity", json{ {"entity", player} });
	CHECK(response.contains("result"));
	CHECK(pScenes->GetActiveLevel()->GetEntityCount() == 1);

	pScenes->Release();
}
#endif
