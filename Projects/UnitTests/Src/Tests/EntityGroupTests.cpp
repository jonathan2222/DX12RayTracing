#include "Catch2/catch_amalgamated.hpp"

#include "RSEngine.h"
#include "Scene/ComponentReflection.h"
#include "Scene/EntityGroup.h"
#include "Scene/LevelSerializer.h"
#include "Scene/Prefab.h"
#include "Scene/SceneManager.h"
#include "Scene/Systems.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <process.h>

using namespace RS;
using json = nlohmann::json;

namespace
{
	struct GroupTestComponent
	{
		glm::vec3 color = glm::vec3(0.f);
		int32 count = 0;
		std::string text;
		EntityRef target;
		std::vector<EntityRef> friends;
	};

	struct GroupScope
	{
		SceneManager* pScenes = SceneManager::Get();
		std::filesystem::path folder = std::filesystem::temp_directory_path() / ("RSGroupTest" + std::to_string(_getpid()));
		std::string previousData = Engine::GetDataFilePath(false);
		LayerId layer = InvalidLayerId;

		GroupScope()
		{
			std::filesystem::remove_all(folder);
			std::filesystem::create_directories(folder);
			Engine::SetDataFilePath(folder.generic_string() + "/");
			pScenes->Init();
			ComponentReflection::Register<GroupTestComponent>("GroupTest")
				.Field("Color", &GroupTestComponent::color)
				.Field("Count", &GroupTestComponent::count)
				.Field("Text", &GroupTestComponent::text)
				.Field("Target", &GroupTestComponent::target)
				.Field("Friends", &GroupTestComponent::friends);
			layer = pScenes->NewLevel("Main").GetLayers()[0].id;
		}
		~GroupScope()
		{
			pScenes->Release();
			Engine::SetDataFilePath(previousData);
			std::filesystem::remove_all(folder);
		}
		Level& GetLevel() { return *pScenes->GetActiveLevel(); }
	};

	ECS::Entity AddAt(Level& level, const std::string& name, LayerId layer, ECS::Entity parent, const glm::vec3& position)
	{
		const ECS::Entity entity = level.CreateEntity(name, layer, parent);
		level.GetRegistry().Get<TransformComponent>(entity).position = position;
		TransformSystem::UpdateSubtree(level.GetRegistry(), entity);
		return entity;
	}

	void RequireAt(Level& level, ECS::Entity entity, const glm::vec3& position)
	{
		const glm::vec3 actual(level.GetRegistry().Get<WorldTransformComponent>(entity).matrix[3]);
		INFO(level.GetEntityName(entity) << " is at " << actual.x << ", " << actual.y << ", " << actual.z);
		REQUIRE(glm::length(actual - position) < 0.01f);
	}
}

TEST_CASE("Entity groups: topmost, move and destroy", "[Scene][EntityGroup]")
{
	GroupScope scope;
	Level& level = scope.GetLevel();
	const LayerId other = level.CreateLayer("Other");
	const ECS::Entity a = level.CreateEntity("A", scope.layer);
	const ECS::Entity b = level.CreateEntity("B", scope.layer, a);
	const ECS::Entity c = level.CreateEntity("C", scope.layer, b);
	const ECS::Entity d = level.CreateEntity("D", scope.layer);
	const ECS::Entity e = level.CreateEntity("E", other);

	REQUIRE(EntityGroup::GetTopmost(level, { e, c, d, a }) == std::vector{ a, d, e });
	REQUIRE(EntityGroup::GetTopmost(level, { c }) == std::vector{ c });
	REQUIRE(EntityGroup::GetTopmost(level, { ECS::NullEntity }).empty());

	SECTION("to a layer, in draw order")
	{
		REQUIRE(EntityGroup::Move(level, { d, c, a }, ECS::NullEntity, other) == std::vector{ a, d });
		REQUIRE(level.GetLayer(other)->roots == std::vector{ e, a, d });
		REQUIRE(level.GetParent(c) == b);
	}
	SECTION("unparent")
	{
		REQUIRE(EntityGroup::Move(level, { c, d, e }, ECS::NullEntity, InvalidLayerId) == std::vector{ c });
		REQUIRE(level.GetLayer(scope.layer)->roots == std::vector{ a, d, c });
	}
	SECTION("below one of them")
	{
		REQUIRE(EntityGroup::Move(level, { a, d, e }, d, InvalidLayerId) == std::vector{ a, e });
		REQUIRE(level.GetChildren(d) == std::vector{ a, e });
	}
	SECTION("destroy")
	{
		EntityGroup::Destroy(level, { b, c, d });
		REQUIRE(level.GetEntityCount() == 2);
		REQUIRE(level.IsValid(a));
		REQUIRE(level.IsValid(e));
	}
}

TEST_CASE("Entity groups: duplicate", "[Scene][EntityGroup]")
{
	GroupScope scope;
	Level& level = scope.GetLevel();
	const ECS::Entity a = level.CreateEntity("A", scope.layer);
	const ECS::Entity b = level.CreateEntity("B", scope.layer);
	const ECS::Entity c = level.CreateEntity("C", scope.layer);
	level.GetRegistry().Add<GroupTestComponent>(a).target = level.GetRef(b);
	level.GetRegistry().Add<GroupTestComponent>(b).friends = { level.GetRef(a), level.GetRef(c) };

	const std::vector<ECS::Entity> copies = level.DuplicateEntities({ a, b });
	REQUIRE(copies.size() == 2);
	REQUIRE(level.GetLayer(scope.layer)->roots == std::vector{ a, copies[0], b, copies[1], c });
	REQUIRE(level.GetRegistry().Get<GroupTestComponent>(copies[0]).target == level.GetRef(copies[1]));
	REQUIRE(level.GetRegistry().Get<GroupTestComponent>(copies[1]).friends == std::vector{ level.GetRef(copies[0]), level.GetRef(c) });
	REQUIRE(level.GetRegistry().Get<GroupTestComponent>(a).target == level.GetRef(b));
}

TEST_CASE("Entity groups: copy and paste", "[Scene][EntityGroup]")
{
	GroupScope scope;
	Level& level = scope.GetLevel();
	const ECS::Entity parent = AddAt(level, "Parent", scope.layer, ECS::NullEntity, { 100.f, 0.f, 0.f });
	level.GetRegistry().Get<TransformComponent>(parent).rotation.z = 90.f;
	level.GetRegistry().Get<TransformComponent>(parent).scale = glm::vec3(2.f);
	TransformSystem::UpdateSubtree(level.GetRegistry(), parent);
	const ECS::Entity a = AddAt(level, "A", scope.layer, parent, { 10.f, 0.f, 0.f });	// 100, 20
	const ECS::Entity b = AddAt(level, "B", scope.layer, ECS::NullEntity, { 0.f, 40.f, 0.f });
	const ECS::Entity child = level.CreateEntity("Child", scope.layer, b);
	const ECS::Entity c = level.CreateEntity("C", scope.layer);
	GroupTestComponent& component = level.GetRegistry().Add<GroupTestComponent>(a);
	component.target = level.GetRef(child);
	component.friends = { level.GetRef(c), level.GetRef(b) };
	const std::string text = EntityGroup::Copy(level, { b, child, a });
	REQUIRE(EntityGroup::CanPaste(text));
	RequireAt(level, a, { 100.f, 20.f, 0.f });

	SECTION("in the same level")
	{
		const std::vector<ECS::Entity> pasted = EntityGroup::Paste(level, text, { ECS::NullEntity, scope.layer });
		REQUIRE(pasted.size() == 2);
		REQUIRE(level.GetEntityName(pasted[0]) == "A");
		REQUIRE(level.GetParent(pasted[0]).IsNull());
		RequireAt(level, pasted[0], { 100.f, 20.f, 0.f });
		const TransformComponent& transform = level.GetRegistry().Get<TransformComponent>(pasted[0]);
		REQUIRE(transform.rotation.z == Catch::Approx(90.f).margin(0.01f));
		REQUIRE(transform.scale.x == Catch::Approx(2.f));
		RequireAt(level, pasted[1], { 0.f, 40.f, 0.f });
		const GroupTestComponent& copy = level.GetRegistry().Get<GroupTestComponent>(pasted[0]);
		REQUIRE(copy.target == level.GetRef(level.GetChildren(pasted[1])[0]));
		REQUIRE(copy.friends == std::vector{ level.GetRef(c), level.GetRef(pasted[1]) });
		REQUIRE(level.GetId(pasted[1]) != level.GetId(b));
	}
	SECTION("below its own parent, exactly as it was")
	{
		const std::vector<ECS::Entity> pasted = EntityGroup::Paste(level, EntityGroup::Copy(level, { a }), { parent });
		REQUIRE(pasted.size() == 1);
		REQUIRE(level.GetRegistry().Get<TransformComponent>(pasted[0]).position == glm::vec3(10.f, 0.f, 0.f));
		REQUIRE(level.GetRegistry().Get<TransformComponent>(pasted[0]).rotation == glm::vec3(0.f));
	}
	SECTION("around a point")
	{
		EntityGroup::PasteTarget target{ ECS::NullEntity, scope.layer };
		target.position = glm::vec3(0.f, 0.f, 5.f);
		const std::vector<ECS::Entity> pasted = EntityGroup::Paste(level, text, target);
		RequireAt(level, pasted[0], { 50.f, -10.f, 5.f });
		RequireAt(level, pasted[1], { -50.f, 10.f, 5.f });
	}
	SECTION("cut: what refers to it still does")
	{
		const EntityId id = level.GetId(b);
		EntityGroup::Destroy(level, { b });
		const std::vector<ECS::Entity> pasted = EntityGroup::Paste(level, text, { ECS::NullEntity, scope.layer });
		REQUIRE(level.GetId(pasted[1]) == id);
		REQUIRE(level.Resolve(level.GetRegistry().Get<GroupTestComponent>(a).friends[1]) == pasted[1]);
	}
	SECTION("in another level, twice")
	{
		Level target("Other");
		const LayerId layer = target.CreateLayer("Default");
		const std::vector<ECS::Entity> first = EntityGroup::Paste(target, text, { ECS::NullEntity, layer });
		const std::vector<ECS::Entity> second = EntityGroup::Paste(target, text, { ECS::NullEntity, layer });
		REQUIRE(target.GetEntityCount() == 6);
		for (const std::vector<ECS::Entity>& pasted : { first, second })
		{
			const GroupTestComponent& copy = target.GetRegistry().Get<GroupTestComponent>(pasted[0]);
			REQUIRE(copy.target == target.GetRef(target.GetChildren(pasted[1])[0]));
			REQUIRE(copy.friends == std::vector{ EntityRef{}, target.GetRef(pasted[1]) });
		}
	}
	SECTION("what is broken changes nothing")
	{
		const std::string before = LevelSerializer::ToJson(level).dump();
		json noWorld = json::parse(text);
		noWorld["entities"][1].erase("world");
		json badChildren = json::parse(text);
		badChildren["entities"][1]["entity"]["children"] = 3;
		json newer = json::parse(text);
		newer["version"] = 99;
		for (const std::string& broken : { std::string("hello"), std::string("{}"), std::string("[]"), noWorld.dump(), badChildren.dump(), newer.dump() })
		{
			std::string error;
			REQUIRE(EntityGroup::Paste(level, broken, { ECS::NullEntity, scope.layer }, &error).empty());
			REQUIRE(!error.empty());
			REQUIRE(LevelSerializer::ToJson(level).dump() == before);
		}
		REQUIRE(EntityGroup::Paste(level, text, { ECS::NullEntity, InvalidLayerId }).empty());
		REQUIRE(!EntityGroup::CanPaste("hello"));
		REQUIRE(EntityGroup::Copy(level, {}).empty());
	}
}

TEST_CASE("Entity groups: prefabs", "[Scene][EntityGroup][Prefab]")
{
	GroupScope scope;
	Level& level = scope.GetLevel();
	ECS::Entity root = level.CreateEntity("Root", scope.layer);
	const ECS::Entity partSource = level.CreateEntity("Part", scope.layer, root);
	level.GetRegistry().Add<GroupTestComponent>(root).target = level.GetRef(partSource);
	root = Prefabs::Create(level, root, Prefabs::ResolvePath("Thing"));
	REQUIRE(!root.IsNull());
	const ECS::Entity part = level.GetChildren(root)[0];
	const ECS::Entity added = level.CreateEntity("Added", scope.layer, part);
	level.GetRegistry().Add<GroupTestComponent>(added).target = level.GetRef(part);
	const ECS::Entity outside = level.CreateEntity("Outside", scope.layer);
	level.GetRegistry().Add<GroupTestComponent>(outside).friends = { level.GetRef(part), level.GetRef(added), level.GetRef(root) };

	SECTION("an instance stays one, and references to what is in it follow")
	{
		const std::vector<ECS::Entity> pasted = EntityGroup::Paste(level, EntityGroup::Copy(level, { root, outside }), { ECS::NullEntity, scope.layer });
		REQUIRE(pasted.size() == 2);
		REQUIRE(level.GetRegistry().Has<PrefabInstanceComponent>(pasted[0]));
		const ECS::Entity newPart = level.GetChildren(pasted[0])[0];
		REQUIRE(Prefabs::IsPartOfPrefab(level, newPart));
		const ECS::Entity newAdded = level.GetChildren(newPart)[0];
		REQUIRE(level.GetRegistry().Get<GroupTestComponent>(pasted[0]).target == level.GetRef(newPart));
		REQUIRE(level.GetRegistry().Get<GroupTestComponent>(newAdded).target == level.GetRef(newPart));
		REQUIRE(level.GetRegistry().Get<GroupTestComponent>(pasted[1]).friends == std::vector{ level.GetRef(newPart), level.GetRef(newAdded), level.GetRef(pasted[0]) });
	}
	SECTION("a part becomes an ordinary entity, also when it was cut")
	{
		const std::string text = EntityGroup::Copy(level, { part });
		EntityGroup::Destroy(level, { part });
		const std::vector<ECS::Entity> pasted = EntityGroup::Paste(level, text, { root });
		REQUIRE(pasted.size() == 1);
		REQUIRE(!Prefabs::IsPartOfPrefab(level, pasted[0]));
		const LevelLoadResult loaded = LevelSerializer::FromJson(LevelSerializer::ToJson(level));
		REQUIRE(loaded);
		REQUIRE(LevelSerializer::ToJson(*loaded.pLevel) == LevelSerializer::ToJson(level));
	}
	SECTION("a part does not move")
	{
		REQUIRE(EntityGroup::Move(level, { part, outside }, ECS::NullEntity, level.CreateLayer("Other")) == std::vector{ outside });
	}
}

TEST_CASE("Component reflection: fields of several components", "[Scene][EntityGroup]")
{
	GroupScope scope;
	const ComponentInfo& info = *ComponentReflection::Find("GroupTest");
	GroupTestComponent a, b;
	a.color = { 1.f, 2.f, 3.f };
	b.color = { 1.f, 5.f, 6.f };
	a.friends = { EntityRef{ 5 } };
	a.text = "x";
	const FieldInfo& color = *info.FindField("Color");
	REQUIRE(ComponentReflection::GetPartCount(color) == 3);
	REQUIRE(ComponentReflection::IsPartEqual(color, &a, &b, 0));
	REQUIRE(!ComponentReflection::IsPartEqual(color, &a, &b, 1));
	ComponentReflection::CopyPart(color, &a, &b, 1);
	REQUIRE(b.color == glm::vec3(1.f, 2.f, 6.f));
	for (const FieldInfo& field : info.fields)
	{
		ComponentReflection::CopyField(field, &a, &b);
		REQUIRE(ComponentReflection::IsFieldEqual(field, &a, &b));
	}
	REQUIRE(b.friends == a.friends);
	REQUIRE(b.text == "x");
}
