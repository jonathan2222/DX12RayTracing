#include "Catch2/catch_amalgamated.hpp"

#include "TestEnvironment.h"
#include "Core/Engine.h"
#include "Core/FixedTimestep.h"
#include "Core/JobSystem.h"
#include "Core/Remote/RemoteControl.h"
#include "Physics/ColliderGeometry.h"
#include "Physics/CollisionLayers.h"
#include "Physics/NavigationGrid.h"
#include "Physics/PhysicsSystem.h"
#include "Scene/Camera.h"
#include "Scene/ComponentReflection.h"
#include "Scene/Level.h"
#include "Scene/LevelSerializer.h"
#include "Scene/SceneManager.h"
#include "Scene/Systems.h"
#include "Scene/TransformMath.h"

#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>

#include <process.h>

#include <bit>
#include <filesystem>
#include <fstream>

/*
	Tests for physics (Src/Physics): bodies made from components, who moves what, events, queries, collision layers,
	drawing between two fixed updates, and that a level plays the same every time.
*/

using namespace RS;
using Catch::Approx;
using nlohmann::json;

namespace
{
	constexpr float s_Step = 1.f / 60.f;

	bool IsNear(const glm::vec3& a, const glm::vec3& b, float margin = 0.02f)
	{
		INFO("(" << a.x << ", " << a.y << ", " << a.z << ") and (" << b.x << ", " << b.y << ", " << b.z << ")");
		CHECK(glm::distance(a, b) <= margin);
		return glm::distance(a, b) <= margin;
	}

	// A level that plays, with helpers to fill it.
	struct PhysicsFixture
	{
		Level level{ "Physics" };
		LayerId layer = level.CreateLayer("Layer");
		ECS::Registry& registry = level.GetRegistry();
		std::vector<CollisionEvent> events;		// Of every step since Run began.

		PhysicsFixture()
		{
			CollisionLayers::Clear();
			ComponentReflection::RegisterBuiltIns();
		}
		~PhysicsFixture() { CollisionLayers::Clear(); }

		ECS::Entity Add(const char* name, const glm::vec3& position, ColliderShape shape = ColliderShape::Box, ECS::Entity parent = ECS::NullEntity)
		{
			const ECS::Entity entity = level.CreateEntity(name, layer, parent);
			registry.Get<TransformComponent>(entity).position = position;
			ColliderComponent& collider = registry.Add<ColliderComponent>(entity);
			collider.shape = shape;
			collider.height = 1.f;
			return entity;
		}
		ECS::Entity AddDynamic(const char* name, const glm::vec3& position, ColliderShape shape = ColliderShape::Box, ECS::Entity parent = ECS::NullEntity)
		{
			const ECS::Entity entity = Add(name, position, shape, parent);
			registry.Add<RigidBodyComponent>(entity);
			return entity;
		}
		ECS::Entity AddTrigger(const char* name, const glm::vec3& position, const glm::vec3& size, ECS::Entity parent = ECS::NullEntity)
		{
			const ECS::Entity entity = Add(name, position, ColliderShape::Box, parent);
			registry.Get<ColliderComponent>(entity).size = size;
			registry.Get<ColliderComponent>(entity).isTrigger = true;
			return entity;
		}
		// Its top is at 0.
		ECS::Entity AddGround()
		{
			const ECS::Entity ground = Add("Ground", { 0.f, -0.5f, 0.f });
			registry.Get<TransformComponent>(ground).scale = { 50.f, 1.f, 50.f };
			return ground;
		}

		PhysicsWorld& World() { return PhysicsSystem::GetWorld(level); }
		void Run(int steps)
		{
			level.Start();
			events.clear();
			for (int i = 0; i < steps; ++i)
			{
				level.FixedUpdate(s_Step);
				events.insert(events.end(), World().GetEvents().begin(), World().GetEvents().end());
			}
		}
		size_t CountEvents(CollisionEvent::Type type, ECS::Entity a, ECS::Entity b) const
		{
			return (size_t)std::count_if(events.begin(), events.end(), [&](const CollisionEvent& event) { return event.type == type && event.Has(a) && event.Has(b); });
		}

		glm::vec3 Position(ECS::Entity entity) { return registry.Get<TransformComponent>(entity).position; }
		glm::vec3 WorldPosition(ECS::Entity entity) { return glm::vec3(registry.Get<WorldTransformComponent>(entity).matrix[3]); }
		RigidBodyComponent& RigidBody(ECS::Entity entity) { return registry.Get<RigidBodyComponent>(entity); }
	};
}

TEST_CASE("Physics: transform helpers", "[physics]")
{
	SECTION("Decompose and compose")
	{
		const glm::vec3 scale = GENERATE(glm::vec3(1.f), glm::vec3(2.f, 0.5f, 3.f), glm::vec3(-1.f, 2.f, 1.f), glm::vec3(1.f, 0.f, 1.f));
		TransformComponent transform;
		transform.position = { 1.f, 2.f, 3.f };
		transform.rotation = { 30.f, 40.f, -50.f };
		transform.scale = scale;
		const glm::mat4 matrix = transform.GetLocalMatrix();
		const TransformParts parts = DecomposeTransform(matrix);
		const glm::mat4 again = parts.pose.GetMatrix() * glm::scale(glm::mat4(1.f), parts.scale);
		for (int column = 0; column < 4; ++column)
			CHECK(glm::distance(matrix[column], again[column]) < 1e-5f);
	}
	SECTION("Euler angles")
	{
		const float y = GENERATE(0.f, 45.f, 89.f, 89.9f, 90.f, -90.f, 91.f, 170.f);
		TransformComponent transform;
		transform.rotation = { 20.f, y, 35.f };
		const glm::mat3 rotation(transform.GetLocalMatrix());
		TransformComponent again;
		again.rotation = GetEulerAngles(rotation, { 0.f, 0.f, 0.f });
		const glm::mat3 result(again.GetLocalMatrix());
		for (int column = 0; column < 3; ++column)
			CHECK(glm::distance(rotation[column], result[column]) < 2e-3f);
	}
	SECTION("Poses")
	{
		const Pose a{ { 1.f, 2.f, 3.f }, glm::angleAxis(1.f, glm::vec3(0.f, 1.f, 0.f)) };
		const Pose b{ { -4.f, 0.f, 2.f }, glm::angleAxis(0.5f, glm::vec3(1.f, 0.f, 0.f)) };
		CHECK(IsNear((a * a.GetInverse()).position, glm::vec3(0.f), 1e-5f));
		CHECK(IsNear(Pose::Interpolate(a, b, 0.f).position, a.position, 1e-5f));
		CHECK(IsNear(Pose::Interpolate(a, b, 0.5f).position, { -1.5f, 1.f, 2.5f }, 1e-5f));
	}
}

TEST_CASE_METHOD(PhysicsFixture, "Physics: bodies fall and rest on each other", "[physics]")
{
	const ECS::Entity ground = AddGround();
	SECTION("Free fall")
	{
		const ECS::Entity ball = AddDynamic("Ball", { 0.f, 100.f, 0.f }, ColliderShape::Sphere);
		RigidBody(ball).linearDamping = 0.f;
		Run(60);
		CHECK(Position(ball).y == Approx(100.f - 0.5f * 9.81f).margin(0.1f));
		CHECK(RigidBody(ball).linearVelocity.y == Approx(-9.81f).margin(0.01f));
	}
	SECTION("Every shape comes to rest on the ground")
	{
		const ColliderShape shape = GENERATE(ColliderShape::Box, ColliderShape::Sphere, ColliderShape::Capsule, ColliderShape::Cylinder,
			ColliderShape::ConvexHull, ColliderShape::Mesh);
		const ECS::Entity body = AddDynamic("Body", { 0.f, 1.f, 0.f }, shape);
		registry.Get<ColliderComponent>(body).mesh = "@Cube"; // Of the last two. A moving mesh gets its hull.
		Run(120);
		CHECK(IsNear(Position(body), { 0.f, 0.5f, 0.f }, 0.03f));
		CHECK(World().AreTouching(body, ground));
		CHECK(World().IsAsleep(body));
	}
	SECTION("A stack")
	{
		std::vector<ECS::Entity> boxes;
		for (int i = 0; i < 5; ++i)
			boxes.push_back(AddDynamic("Box", { 0.f, 0.5f + 1.05f * i, 0.f }));
		Run(240);
		for (int i = 0; i < 5; ++i)
			CHECK(IsNear(Position(boxes[i]), { 0.f, 0.5f + i, 0.f }, 0.1f));
		CHECK(World().GetStats().awakeBodies == 0);
		CHECK(World().GetStats().dynamicBodies == 5);

		// Taking the lowest one away wakes the others.
		level.DestroyEntity(boxes[0]);
		Run(240);
		CHECK(Position(boxes[1]).y == Approx(0.5f).margin(0.1f));
	}
	SECTION("A static mesh")
	{
		level.DestroyEntity(ground);
		const ECS::Entity floor = Add("Floor", { 0.f, 2.f, 0.f }, ColliderShape::Mesh);
		registry.Get<TransformComponent>(floor).scale = glm::vec3(20.f);
		registry.Add<MeshComponent>(floor).mesh = "@Plane"; // The collider uses the entity's.
		const ECS::Entity ball = AddDynamic("Ball", { 1.f, 4.f, 1.f }, ColliderShape::Sphere);
		Run(120);
		CHECK(Position(ball).y == Approx(2.5f).margin(0.03f));
	}
	SECTION("Gravity is a setting of the level")
	{
		level.GetSettings().gravity = { 5.f, 0.f, 0.f };
		const ECS::Entity ball = AddDynamic("Ball", { 0.f, 5.f, 0.f });
		const ECS::Entity floating = AddDynamic("Floating", { 0.f, 5.f, 5.f });
		RigidBody(floating).gravityScale = 0.f;
		Run(60);
		CHECK(Position(ball).x > 2.f);
		CHECK(Position(ball).y == Approx(5.f));
		CHECK(IsNear(Position(floating), { 0.f, 5.f, 5.f }));
		// It changes for bodies that are asleep too.
		Run(120);
		CHECK(World().IsAsleep(floating));
		RigidBody(floating).gravityScale = 1.f;
		Run(30);
		CHECK(Position(floating).x > 0.1f);
	}
	SECTION("Bounciness and friction")
	{
		const ECS::Entity rubber = AddDynamic("Rubber", { 0.f, 3.f, 0.f }, ColliderShape::Sphere);
		registry.Get<ColliderComponent>(rubber).bounciness = 0.9f;
		const ECS::Entity ice = AddDynamic("Ice", { 0.f, 0.5f, 10.f });
		registry.Get<ColliderComponent>(ice).friction = 0.f;
		const ECS::Entity wood = AddDynamic("Wood", { 0.f, 0.5f, -10.f });
		RigidBody(ice).linearVelocity = RigidBody(wood).linearVelocity = { 3.f, 0.f, 0.f };
		float highest = 0.f;
		Run(45); // On the ground after 0.71 s.
		for (int i = 0; i < 60; ++i)
		{
			Run(1);
			highest = std::max(highest, Position(rubber).y);
		}
		CHECK(highest > 2.f);
		CHECK(Position(ice).x > 4.f);
		CHECK(Position(wood).x < 2.f);
	}
	SECTION("A fast body")
	{
		const bool isContinuous = GENERATE(false, true);
		const ECS::Entity wall = Add("Wall", { 17.f, 5.f, 0.f }); // It moves 6.7 per step: from 13.3 to 20.
		registry.Get<ColliderComponent>(wall).size = { 0.05f, 10.f, 10.f };
		const ECS::Entity bullet = AddDynamic("Bullet", { 0.f, 5.f, 0.f }, ColliderShape::Sphere);
		registry.Get<ColliderComponent>(bullet).radius = 0.05f;
		RigidBody(bullet).linearVelocity = { 400.f, 0.f, 0.f };
		RigidBody(bullet).continuous = isContinuous;
		Run(20);
		CHECK((Position(bullet).x < 17.f) == isContinuous);
		CHECK(CountEvents(CollisionEvent::Type::Enter, bullet, wall) == (isContinuous ? 1u : 0u));
	}
	SECTION("Locked axes")
	{
		const ECS::Entity body = AddDynamic("Body", { 0.f, 0.6f, 0.f });
		RigidBody(body).lockPositionY = RigidBody(body).lockRotationX = RigidBody(body).lockRotationY = RigidBody(body).lockRotationZ = true;
		RigidBody(body).linearVelocity = { 1.f, -5.f, 0.f };
		const ECS::Entity fixed = AddDynamic("Fixed", { 0.f, 5.f, 0.f });
		RigidBodyComponent& locks = RigidBody(fixed);
		locks.lockPositionX = locks.lockPositionY = locks.lockPositionZ = locks.lockRotationX = locks.lockRotationY = locks.lockRotationZ = true;
		Run(60);
		CHECK(Position(body).y == Approx(0.6f).margin(1e-3f));
		CHECK(Position(body).x > 0.9f);
		CHECK(IsNear(registry.Get<TransformComponent>(body).rotation, glm::vec3(0.f)));
		CHECK(IsNear(Position(fixed), { 0.f, 5.f, 0.f }));
	}
}

TEST_CASE_METHOD(PhysicsFixture, "Physics: scale and parents", "[physics]")
{
	AddGround();
	SECTION("Scale")
	{
		const ECS::Entity box = AddDynamic("Box", { 0.f, 3.f, 0.f });
		registry.Get<TransformComponent>(box).scale = { 1.f, 3.f, 1.f };
		const ECS::Entity mirrored = AddDynamic("Mirrored", { 5.f, 3.f, 0.f });
		registry.Get<TransformComponent>(mirrored).scale = { -1.f, 2.f, 1.f };
		const ECS::Entity ball = AddDynamic("Ball", { 10.f, 3.f, 0.f }, ColliderShape::Sphere);
		registry.Get<TransformComponent>(ball).scale = { 1.f, 1.f, 4.f }; // Round: the largest one.
		Run(180);
		CHECK(Position(box).y == Approx(1.5f).margin(0.03f));
		CHECK(Position(mirrored).y == Approx(1.f).margin(0.03f));
		CHECK(Position(ball).y == Approx(2.f).margin(0.03f));
		CHECK(registry.Get<TransformComponent>(box).scale == glm::vec3(1.f, 3.f, 1.f));
		CHECK(registry.Get<TransformComponent>(mirrored).scale == glm::vec3(-1.f, 2.f, 1.f));

		registry.Get<TransformComponent>(box).scale.y = 1.f;
		Run(120);
		CHECK(Position(box).y == Approx(0.5f).margin(0.03f));
	}
	SECTION("An offset")
	{
		const ECS::Entity body = AddDynamic("Body", { 0.f, 5.f, 0.f });
		registry.Get<ColliderComponent>(body).offset = { 0.f, 1.f, 0.f };
		registry.Get<TransformComponent>(body).scale = glm::vec3(2.f);
		Run(180);
		CHECK(Position(body).y == Approx(-1.f).margin(0.03f)); // The box is from 1 to 3 above the entity.
	}
	SECTION("A body in a moved, turned and scaled parent")
	{
		const ECS::Entity parent = level.CreateEntity("Parent", layer);
		TransformComponent& transform = registry.Get<TransformComponent>(parent);
		transform = { { 3.f, 10.f, 1.f }, { 0.f, 90.f, 0.f }, glm::vec3(2.f) };
		const ECS::Entity body = AddDynamic("Body", { 1.f, -2.f, 0.f }, ColliderShape::Box, parent);
		Run(180);
		CHECK(IsNear(WorldPosition(body), { 3.f, 1.f, -1.f }, 0.03f));
		CHECK(IsNear(Position(body), { 1.f, -4.5f, 0.f }, 0.03f));

		// Moving the parent takes it along.
		registry.Get<TransformComponent>(parent).position = { 0.f, 15.f, 0.f };
		TransformSystem::UpdateSubtree(registry, parent);
		Run(1);
		CHECK(IsNear(WorldPosition(body), { 0.f, 6.f, -2.f }, 0.03f));
		Run(180);
		CHECK(WorldPosition(body).y == Approx(1.f).margin(0.03f));
	}
	SECTION("Colliders of children are one body with it")
	{
		// A table: without its legs it would lie on the ground.
		const ECS::Entity table = AddDynamic("Table", { 0.f, 3.f, 0.f });
		registry.Get<ColliderComponent>(table).size = { 3.f, 0.2f, 3.f };
		std::vector<ECS::Entity> legs;
		for (const glm::vec2& corner : { glm::vec2(-1.f, -1.f), glm::vec2(1.f, -1.f), glm::vec2(-1.f, 1.f), glm::vec2(1.f, 1.f) })
		{
			legs.push_back(Add("Leg", { corner.x, -0.6f, corner.y }, ColliderShape::Box, table));
			registry.Get<ColliderComponent>(legs.back()).size = { 0.2f, 1.f, 0.2f };
		}
		Run(180);
		CHECK(World().GetStats().bodies == 2);
		CHECK(Position(table).y == Approx(1.1f).margin(0.03f));
		CHECK(IsNear(Position(legs[0]), { -1.f, -0.6f, -1.f }, 1e-6f));
		REQUIRE(events.size() >= 1);
		CHECK(events[0].Has(table));
		CHECK(std::find(legs.begin(), legs.end(), events[0].a == table ? events[0].colliderA : events[0].colliderB) != legs.end());

		// Without its legs it falls.
		for (ECS::Entity leg : legs)
			level.DestroyEntity(leg);
		Run(120);
		CHECK(Position(table).y == Approx(0.1f).margin(0.03f));

		// A child with a rigid body is one itself, and does not hang on to its parent.
		const ECS::Entity cup = AddDynamic("Cup", { 0.f, 2.f, 0.f }, ColliderShape::Sphere, table);
		RigidBody(table).linearVelocity = { 0.f, 4.f, 0.f };
		RigidBody(cup).gravityScale = 0.f;
		Run(30);
		CHECK(WorldPosition(cup).y == Approx(2.1f).margin(0.05f));
		CHECK(Position(table).y > 0.6f);
	}
	SECTION("Far from the origin")
	{
		const ECS::Entity table = AddDynamic("Table", { 4000.f, 100.f, 4000.f });
		Add("Leg", { 0.3f, -1.f, 0.7f }, ColliderShape::Box, table);
		RigidBody(table).gravityScale = 0.f;
		RigidBody(table).angularVelocity = { 1.f, 2.f, 0.5f };
		RigidBody(table).angularDamping = 0.f;
		Run(120); // Were it made again on the way, it would lose nothing, but its contacts would.
		CHECK(glm::length(RigidBody(table).angularVelocity) > 1.f);
		CHECK(World().GetStats().bodies == 2);
	}
}

TEST_CASE_METHOD(PhysicsFixture, "Physics: who moves a body", "[physics]")
{
	AddGround();
	SECTION("The game moves a dynamic body")
	{
		const ECS::Entity ball = AddDynamic("Ball", { 0.f, 5.f, 0.f }, ColliderShape::Sphere);
		Run(10);
		const float speed = RigidBody(ball).linearVelocity.y;
		registry.Get<TransformComponent>(ball).position = { 10.f, 20.f, 0.f };
		level.Update(s_Step);
		Run(1);
		CHECK(IsNear(Position(ball), { 10.f, 20.f, 0.f }, 0.1f));
		CHECK(RigidBody(ball).linearVelocity.y == Approx(speed - 9.81f * s_Step).margin(0.01f));

		RigidBody(ball).linearVelocity = { 0.f, 10.f, 0.f };
		Run(10);
		CHECK(Position(ball).y > 21.f);
	}
	SECTION("A body at rest wakes up")
	{
		const ECS::Entity box = AddDynamic("Box", { 0.f, 0.5f, 0.f });
		Run(120);
		REQUIRE(World().IsAsleep(box));
		const glm::vec3 before = Position(box);
		SECTION("Velocity") { RigidBody(box).linearVelocity = { 0.f, 5.f, 0.f }; }
		SECTION("Impulse") { CHECK(World().AddImpulse(box, { 0.f, 5.f, 0.f })); CHECK(RigidBody(box).linearVelocity.y == Approx(5.f)); }
		SECTION("Force") { CHECK(World().AddForce(box, { 0.f, 600.f, 0.f })); }
		SECTION("Spin") { CHECK(World().AddAngularImpulse(box, { 0.f, 5.f, 0.f })); }
		SECTION("Moved") { registry.Get<TransformComponent>(box).position.y = 1.f; level.Update(s_Step); }
		Run(5);
		CHECK_FALSE(World().IsAsleep(box));
		CHECK((Position(box).y > before.y || glm::length(RigidBody(box).angularVelocity) > 0.5f));
	}
	SECTION("An impulse adds to a velocity that was just set")
	{
		const ECS::Entity box = AddDynamic("Box", { 0.f, 5.f, 0.f });
		RigidBody(box).gravityScale = RigidBody(box).linearDamping = 0.f;
		RigidBody(box).mass = 2.f;
		Run(1);
		RigidBody(box).linearVelocity = { 1.f, 0.f, 0.f };
		CHECK(World().AddImpulse(box, { 0.f, 4.f, 0.f }));
		Run(1);
		CHECK(IsNear(RigidBody(box).linearVelocity, { 1.f, 2.f, 0.f }));
		CHECK_FALSE(World().AddImpulse(level.FindEntity("Ground"), { 0.f, 1.f, 0.f }));
		CHECK_FALSE(World().AddImpulse(ECS::NullEntity, { 0.f, 1.f, 0.f }));
	}
	SECTION("A kinematic platform carries what is on it")
	{
		const ECS::Entity platform = AddDynamic("Platform", { 0.f, 2.f, 0.f });
		registry.Get<ColliderComponent>(platform).size = { 4.f, 0.5f, 4.f };
		RigidBody(platform).motion = RigidBodyMotion::Kinematic;
		const ECS::Entity box = AddDynamic("Box", { 0.f, 2.75f, 0.f });
		Run(60);
		for (int i = 0; i < 60; ++i)
		{
			registry.Get<TransformComponent>(platform).position += glm::vec3(0.02f, 0.01f, 0.f);
			Run(1);
		}
		CHECK(IsNear(Position(platform), { 1.2f, 2.6f, 0.f }, 1e-4f));
		CHECK(IsNear(Position(box), { 1.2f, 3.35f, 0.f }, 0.15f));
		Run(90);
		CHECK(IsNear(Position(platform), { 1.2f, 2.6f, 0.f }, 1e-4f)); // It stopped.
	}
	SECTION("A static body that is moved")
	{
		const ECS::Entity shelf = Add("Shelf", { 0.f, 5.f, 0.f });
		const ECS::Entity box = AddDynamic("Box", { 0.f, 6.f, 0.f });
		Run(120);
		REQUIRE(World().IsAsleep(box));
		registry.Get<TransformComponent>(shelf).position.x = 10.f;
		level.Update(s_Step);
		Run(180);
		CHECK(Position(box).y == Approx(0.5f).margin(0.03f));
	}
	SECTION("Components change while playing")
	{
		const ECS::Entity box = Add("Box", { 0.f, 3.f, 0.f });
		Run(10);
		CHECK(IsNear(Position(box), { 0.f, 3.f, 0.f }, 1e-6f));
		registry.Add<RigidBodyComponent>(box);
		Run(10);
		CHECK(Position(box).y < 3.f);
		const float height = Position(box).y;
		registry.Remove<RigidBodyComponent>(box);
		Run(10);
		CHECK(Position(box).y == height);
		registry.Add<RigidBodyComponent>(box);
		registry.Remove<ColliderComponent>(box);
		Run(10);
		CHECK(Position(box).y == height); // Without a shape it is no body.
		CHECK(World().GetStats().bodies == 1);

		// Spawned by a system: it falls from where it was put.
		const ECS::Entity parent = level.CreateEntity("Parent", layer);
		registry.Get<TransformComponent>(parent).position.y = 7.f;
		const ECS::Entity spawned = AddDynamic("Spawned", { 5.f, 3.f, 0.f }, ColliderShape::Sphere, parent);
		Run(1);
		CHECK(IsNear(WorldPosition(spawned), { 5.f, 10.f, 0.f }));
	}
	SECTION("Without a collider there is nothing to do")
	{
		Level empty("Empty");
		empty.Start();
		empty.FixedUpdate(s_Step);
		CHECK(PhysicsSystem::GetWorld(empty).GetStats().bodies == 0);
		CHECK_FALSE(PhysicsSystem::GetWorld(empty).Raycast({ 0.f, 0.f, 0.f }, { 1.f, 0.f, 0.f }, 10.f));
		CHECK(PhysicsSystem::GetWorld(empty).OverlapSphere({ 0.f, 0.f, 0.f }, 10.f).empty());
	}
}

TEST_CASE_METHOD(PhysicsFixture, "Physics: events", "[physics]")
{
	using Type = CollisionEvent::Type;
	const ECS::Entity ground = AddGround();
	SECTION("Landing and leaving")
	{
		const ECS::Entity box = AddDynamic("Box", { 0.f, 2.f, 0.f });
		Run(180);
		REQUIRE(events.size() == 1); // Also when it falls asleep.
		CHECK(events[0].IsEnter());
		CHECK_FALSE(events[0].isTrigger);
		CHECK(events[0].a == ground); // Made first.
		CHECK(events[0].GetOther(ground) == box);
		CHECK(IsNear(events[0].normal, { 0.f, 1.f, 0.f }, 0.1f));
		CHECK(events[0].speed == Approx(std::sqrt(2.f * 9.81f * 1.5f)).margin(0.5f));
		CHECK(std::abs(events[0].point.y) < 0.2f);
		CHECK(World().IsAsleep(box));
		CHECK(World().GetTouching(box) == std::vector<ECS::Entity>{ ground });

		World().AddImpulse(box, { 0.f, 5.f, 0.f });
		Run(10);
		CHECK(CountEvents(Type::Exit, box, ground) == 1);
		CHECK(CountEvents(Type::Enter, box, ground) == 0);
		CHECK_FALSE(World().AreTouching(box, ground));
		Run(120);
		CHECK(CountEvents(Type::Enter, box, ground) >= 1);

		level.DestroyEntity(box);
		Run(1);
		REQUIRE(events.size() == 1);
		CHECK(events[0].type == Type::Exit);
		CHECK(events[0].Has(box));
		CHECK_FALSE(level.IsValid(events[0].GetOther(ground)));
	}
	SECTION("A trigger")
	{
		const ECS::Entity trigger = AddTrigger("Trigger", { 0.f, 5.f, 0.f }, { 2.f, 1.f, 2.f });
		const ECS::Entity ball = AddDynamic("Ball", { 0.f, 8.f, 0.f }, ColliderShape::Sphere);
		Run(120);
		REQUIRE(CountEvents(Type::Enter, trigger, ball) == 1);
		CHECK(CountEvents(Type::Exit, trigger, ball) == 1);
		CHECK(events[0].isTrigger);
		CHECK(Position(ball).y == Approx(0.5f).margin(0.03f)); // It did not stop there.
		CHECK(CountEvents(Type::Enter, trigger, ground) == 0);
	}
	SECTION("What sleeps in a trigger is still in it")
	{
		const ECS::Entity trigger = AddTrigger("Trigger", { 0.f, 0.f, 0.f }, { 3.f, 3.f, 3.f });
		const ECS::Entity box = AddDynamic("Box", { 0.f, 0.5f, 0.f });
		Run(180);
		REQUIRE(World().IsAsleep(box));
		CHECK(CountEvents(Type::Enter, trigger, box) == 1);
		CHECK(CountEvents(Type::Exit, trigger, box) == 0);
		CHECK(World().AreTouching(trigger, box));

		// The trigger moves away, and back.
		registry.Get<TransformComponent>(trigger).position.x = 20.f;
		level.Update(s_Step);
		Run(2);
		CHECK(CountEvents(Type::Exit, trigger, box) == 1);
		registry.Get<TransformComponent>(trigger).position.x = 0.f;
		level.Update(s_Step);
		Run(2);
		CHECK(CountEvents(Type::Enter, trigger, box) == 1);
	}
	SECTION("A trigger on a body")
	{
		const ECS::Entity player = AddDynamic("Player", { 0.f, 2.f, 0.f });
		RigidBody(player).motion = RigidBodyMotion::Kinematic;
		const ECS::Entity reach = AddTrigger("Reach", { 0.f, 0.f, 0.f }, { 4.f, 2.f, 4.f }, player);
		const ECS::Entity coin = AddDynamic("Coin", { 6.f, 2.f, 0.f }, ColliderShape::Sphere);
		RigidBody(coin).motion = RigidBodyMotion::Kinematic; // Triggers see these too.
		Run(5);
		CHECK(events.empty()); // Not the player it belongs to.
		for (int i = 0; i < 40; ++i)
		{
			registry.Get<TransformComponent>(player).position.x += 0.1f;
			Run(1);
			if (!events.empty())
				break;
		}
		REQUIRE(events.size() == 1);
		CHECK(events[0].Has(reach));
		CHECK(events[0].Has(coin));
		CHECK(Position(player).x == Approx(3.6f).margin(0.15f)); // What is moved here is seen in the next step.
	}
	SECTION("A solid collider and a trigger on one entity's children")
	{
		const ECS::Entity crate = AddDynamic("Crate", { 0.f, 0.5f, 0.f });
		AddTrigger("Lid", { 0.f, 1.f, 0.f }, { 1.f, 1.f, 1.f }, crate);
		const ECS::Entity ball = AddDynamic("Ball", { 0.f, 4.f, 0.f }, ColliderShape::Sphere);
		Run(120);
		CHECK(World().GetStats().triggers == 1);
		CHECK(CountEvents(Type::Enter, level.FindEntity("Lid"), ball) == 1);
		CHECK(CountEvents(Type::Enter, crate, ball) >= 1);
	}
}

TEST_CASE_METHOD(PhysicsFixture, "Physics: queries", "[physics]")
{
	CollisionLayers::SetLayers({ { "Default" }, { "Glass" } });
	const ECS::Entity ground = AddGround();
	const ECS::Entity box = AddDynamic("Box", { 0.f, 0.5f, 0.f });
	const ECS::Entity window = Add("Window", { -3.f, 0.5f, 0.f });
	registry.Get<ColliderComponent>(window).layer = "Glass";
	registry.Get<ColliderComponent>(window).size = { 0.1f, 2.f, 2.f };
	const ECS::Entity trigger = AddTrigger("Trigger", { -2.f, 0.5f, 0.f }, glm::vec3(0.5f));
	const ECS::Entity handle = Add("Handle", { 0.f, 0.75f, 0.f }, ColliderShape::Box, box);
	registry.Get<ColliderComponent>(handle).size = glm::vec3(0.5f);
	level.Start();

	const glm::vec3 origin(-10.f, 0.5f, 0.f);
	const glm::vec3 direction(2.f, 0.f, 0.f); // Its length does not matter.
	SECTION("Rays, also before the first update")
	{
		if (GENERATE(false, true))
			Run(3);
		const std::optional<RaycastHit> hit = World().Raycast(origin, direction, 100.f);
		REQUIRE(hit);
		CHECK(hit->entity == window);
		CHECK(hit->distance == Approx(6.95f).margin(0.01f));
		CHECK(IsNear(hit->point, { -3.05f, 0.5f, 0.f }));
		CHECK(IsNear(hit->normal, { -1.f, 0.f, 0.f }));
		CHECK_FALSE(World().Raycast(origin, direction, 6.f));
		CHECK_FALSE(World().Raycast(origin, -direction, 100.f));

		std::vector<RaycastHit> hits = World().RaycastAll(origin, direction, 100.f);
		REQUIRE(hits.size() == 2);
		CHECK(hits[1].entity == box);
		hits = World().RaycastAll(origin, direction, 100.f, { .triggers = true });
		REQUIRE(hits.size() == 3);
		CHECK(hits[1].entity == trigger);

		CHECK(World().Raycast(origin, direction, 100.f, { .layers = CollisionLayers::GetMask("Default") })->entity == box);
		CHECK(World().Raycast(origin, direction, 100.f, { .layers = CollisionLayers::GetMask({ "Glass" }) })->entity == window);
		CHECK_FALSE(World().Raycast(origin, direction, 100.f, { .layers = CollisionLayers::GetMask({ "Default" }), .ignore = box }));
		CHECK_FALSE(World().Raycast(origin, direction, 100.f, { .layers = CollisionLayers::GetMask("No Such Layer") }));

		// From above it hits the handle, which is a part of the box. From inside the box, not the box.
		const std::optional<RaycastHit> down = World().Raycast({ 0.f, 5.f, 0.f }, { 0.f, -1.f, 0.f }, 100.f);
		REQUIRE(down);
		CHECK(down->entity == box);
		CHECK(down->collider == handle);
		CHECK(World().Raycast({ 0.3f, 0.5f, 0.3f }, { 0.f, -1.f, 0.f }, 100.f)->entity == ground);
	}
	SECTION("Overlaps")
	{
		Run(3);
		CHECK(World().OverlapSphere({ 0.f, 3.f, 0.f }, 0.5f).empty());
		CHECK(World().OverlapSphere({ 0.f, 0.5f, 0.f }, 0.2f) == std::vector<ECS::Entity>{ box }); // Inside it.
		CHECK(World().OverlapSphere({ 0.f, 0.5f, 0.f }, 10.f) == std::vector<ECS::Entity>{ ground, box, window }); // In the level's order.
		CHECK(World().OverlapSphere({ 0.f, 0.5f, 0.f }, 10.f, { .triggers = true }).size() == 4);
		CHECK(World().OverlapBox({ -2.f, 1.f, 0.f }, { 1.5f, 1.f, 1.f }).empty());
		CHECK(World().OverlapBox({ -2.f, 1.f, 0.f }, { 2.2f, 1.f, 1.f }) == std::vector<ECS::Entity>{ window });
		CHECK(World().OverlapBox({ -2.f, 1.f, 0.f }, { 0.1f, 1.f, 4.f }, glm::angleAxis(glm::radians(90.f), glm::vec3(0.f, 1.f, 0.f))) == std::vector<ECS::Entity>{ box, window });
	}
}

TEST_CASE_METHOD(PhysicsFixture, "Physics: characters walk", "[physics]")
{
	const ECS::Entity ground = AddGround();
	const auto addBox = [&](const char* name, const glm::vec3& position, const glm::vec3& size, const glm::vec3& rotation = glm::vec3(0.f))
		{
			const ECS::Entity box = Add(name, position);
			registry.Get<TransformComponent>(box).scale = size;
			registry.Get<TransformComponent>(box).rotation = rotation;
			return box;
		};
	addBox("Wall", { 5.f, 1.f, 0.f }, { 1.f, 2.f, 20.f });
	const ECS::Entity step = addBox("Step", { -3.f, 0.1f, 0.f }, { 2.f, 0.2f, 4.f });
	addBox("High Step", { 0.f, 0.4f, 4.f }, { 4.f, 0.8f, 2.f });
	addBox("Slope", { 0.f, 0.f, -8.f }, { 4.f, 0.2f, 8.f }, { 20.f, 0.f, 0.f });
	Run(1);

	// Walks with gravity, as a game does.
	const auto walk = [&](CharacterMove move, const glm::vec3& speed, int steps, const PhysicsFilter& filter = {})
		{
			for (int i = 0; i < steps; ++i)
			{
				const float fall = move.isGrounded ? 0.f : move.velocity.y - 9.81f * s_Step;
				move = World().MoveCharacter({}, move.position, { speed.x, fall, speed.z }, s_Step, filter);
			}
			return move;
		};

	// Falls, and stands.
	const CharacterMove standing = walk({ { 0.f, 1.f, 0.f } }, {}, 60);
	CHECK(standing.isGrounded);
	CHECK(standing.ground == ground);
	CHECK(IsNear(standing.position, { 0.f, 0.f, 0.f }, 0.04f));

	// In front of a wall it stops, and goes along it.
	const CharacterMove atWall = walk(standing, { 3.f, 0.f, 1.f }, 180);
	CHECK(atWall.position.x == Approx(4.2f).margin(0.05f));
	CHECK(atWall.position.z == Approx(3.f).margin(0.1f));

	// Up a low step and down again, but not up a high one.
	const CharacterMove onStep = walk(standing, { -3.f, 0.f, 0.f }, 60);
	CHECK(onStep.position.y == Approx(0.2f).margin(0.04f));
	CHECK(onStep.ground == step);
	const CharacterMove offStep = walk(onStep, { -3.f, 0.f, 0.f }, 60);
	CHECK(offStep.isGrounded);
	CHECK(offStep.position.y == Approx(0.f).margin(0.04f));
	CHECK(walk(standing, { 0.f, 0.f, 3.f }, 120).position.z < 2.8f);

	// Up a slope, and down it without leaving the ground.
	CharacterMove onSlope = walk(standing, { 0.f, 0.f, -3.f }, 180);
	CHECK(onSlope.position.y > 0.4f);
	for (int i = 0; i < 60; ++i)
	{
		onSlope = walk(onSlope, { 0.f, 0.f, 3.f }, 1);
		CHECK(onSlope.isGrounded);
	}

	// A jump leaves it. What the filter ignores is not there.
	const CharacterMove jump = World().MoveCharacter({}, standing.position, { 0.f, 4.f, 0.f }, s_Step);
	CHECK_FALSE(jump.isGrounded);
	CHECK(jump.position.y > 0.05f);
	CHECK_FALSE(walk(standing, {}, 30, { .ignore = ground }).isGrounded);
}

TEST_CASE_METHOD(PhysicsFixture, "Physics: finding a way", "[physics][navigation]")
{
	AddGround();
	const auto addBox = [&](const char* name, const glm::vec3& position, const glm::vec3& size)
		{
			const ECS::Entity box = Add(name, position);
			registry.Get<TransformComponent>(box).scale = size;
			return box;
		};
	// A wall with a gap at Z = 6, a low step in it, and a room without a door.
	addBox("Wall 1", { 0.f, 1.f, -3.f }, { 0.5f, 2.f, 16.f });
	addBox("Wall 2", { 0.f, 1.f, 9.f }, { 0.5f, 2.f, 4.f });
	addBox("Step", { 0.f, 0.1f, 6.f }, { 1.f, 0.2f, 1.8f });
	addBox("Room 1", { 7.f, 1.f, -6.f }, { 4.f, 2.f, 0.5f });
	addBox("Room 2", { 7.f, 1.f, -10.f }, { 4.f, 2.f, 0.5f });
	addBox("Room 3", { 5.f, 1.f, -8.f }, { 0.5f, 2.f, 4.f });
	addBox("Room 4", { 9.f, 1.f, -8.f }, { 0.5f, 2.f, 4.f });
	addBox("Crate", { -6.f, 0.5f, 0.f }, { 1.f, 1.f, 1.f });
	const ECS::Entity moving = AddDynamic("Moving", { -3.f, 0.5f, 4.f });
	Run(1);
	CHECK(World().Raycast({ -3.f, 5.f, 4.f }, { 0.f, -1.f, 0.f }, 10.f)->entity == moving);
	CHECK(World().Raycast({ -3.f, 5.f, 4.f }, { 0.f, -1.f, 0.f }, 10.f, { .staticOnly = true })->entity != moving);

	NavigationGrid grid;
	CHECK(grid.FindPath({}, { 1.f, 0.f, 0.f }).empty());
	grid.Build(World(), { .size = { 22.f, 10.f, 22.f } });
	CHECK(grid.IsWalkable({ -3.f, 0.f, 4.f })); // What moves is not in it.
	CHECK_FALSE(grid.CanWalkStraight({ -1.f, 0.f, 0.f }, { 0.f, 0.f, 0.f })); // The top of the wall is a place of its own.
	CHECK_FALSE(grid.IsWalkable({ -6.f, 1.f, 0.f }));
	CHECK_FALSE(grid.IsWalkable({ 50.f, 0.f, 0.f }));

	// Nothing is in the way.
	const glm::vec3 start(-3.f, 0.f, -4.f);
	CHECK(grid.CanWalkStraight(start, { -3.f, 0.f, 5.f }));
	CHECK(grid.FindPath(start, { -3.f, 0.f, 5.f }).size() == 1);

	// Through the gap: who follows the way gets there.
	const glm::vec3 goal(3.f, 0.f, -3.f);
	CHECK_FALSE(grid.CanWalkStraight(start, goal));
	const std::vector<glm::vec3> path = grid.FindPath(start, goal);
	REQUIRE(path.size() >= 3);
	CHECK(path.size() < 10);
	CHECK(IsNear(path.back(), goal, 0.1f));
	CharacterMove move{ start };
	size_t next = 0;
	for (int i = 0; i < 1200 && next < path.size(); ++i)
	{
		glm::vec3 to = path[next] - move.position;
		to.y = 0.f;
		if (glm::length(to) < 0.2f)
		{
			++next;
			continue;
		}
		move = World().MoveCharacter({}, move.position, glm::normalize(to) * 3.f - glm::vec3(0.f, 1.f, 0.f), s_Step, { .ignore = moving });
	}
	CHECK(next == path.size());

	// No way into the room, but one to its wall.
	const glm::vec3 room(7.f, 0.f, -8.f);
	CHECK(grid.IsWalkable(room));
	CHECK(grid.FindPath(start, room, 1.f).empty());
	const std::optional<glm::vec3> outside = grid.FindNearest(room, 4.f, &start);
	REQUIRE(outside);
	CHECK_FALSE(grid.FindPath(start, *outside).empty());
	CHECK_FALSE(grid.FindNearest({ -6.f, 0.f, 0.f }, 0.1f)); // The crate is too small.
	REQUIRE(grid.FindNearest({ -6.f, 0.f, 0.f }, 2.f));
	CHECK(grid.IsWalkable(*grid.FindNearest({ -6.f, 0.f, 0.f }, 2.f)));
}

TEST_CASE_METHOD(PhysicsFixture, "Physics: collision layers", "[physics]")
{
	SECTION("What collides")
	{
		std::vector<CollisionLayer> layers{ { "Default" }, { "Ghost" }, { "Player" } };
		CollisionLayers::SetCollides(layers, 1, 0, false);
		CollisionLayers::SetLayers(layers);
		AddGround();
		const ECS::Entity ghost = AddDynamic("Ghost", { 0.f, 1.f, 0.f });
		registry.Get<ColliderComponent>(ghost).layer = "Ghost";
		const ECS::Entity player = AddDynamic("Player", { 5.f, 1.f, 0.f });
		registry.Get<ColliderComponent>(player).layer = "Player";
		const ECS::Entity unknown = AddDynamic("Unknown", { 10.f, 1.f, 0.f });
		registry.Get<ColliderComponent>(unknown).layer = "Gone"; // As Default.
		Run(60);
		CHECK(Position(ghost).y < -1.f);
		CHECK(Position(player).y == Approx(0.5f).margin(0.03f));
		CHECK(Position(unknown).y == Approx(0.5f).margin(0.03f));

		// They change while playing.
		CollisionLayers::SetCollides(layers, 2, 0, false);
		CollisionLayers::SetLayers(layers);
		Run(60);
		CHECK(Position(player).y < -1.f);
		CHECK(Position(unknown).y == Approx(0.5f).margin(0.03f));
	}
	SECTION("Set, remove and look up")
	{
		CHECK(CollisionLayers::GetLayers().size() == 1);
		CollisionLayers::SetLayers({ { "A" }, { "B", ~1u } }); // "Default" comes before them, so B ignores Default.
		REQUIRE(CollisionLayers::GetLayers().size() == 3);
		CHECK(CollisionLayers::FindIndex("B") == 2);
		CHECK(CollisionLayers::FindIndex("C") == -1);
		CHECK((CollisionLayers::GetLayers()[0].mask & 4u) == 0); // Both ways.
		CHECK(CollisionLayers::GetMask({ "Default", "B" }) == 5u);

		std::vector<CollisionLayer> layers = CollisionLayers::GetLayers();
		CollisionLayers::RemoveLayer(layers, 1);
		REQUIRE(layers.size() == 2);
		CHECK((layers[0].mask & 3u) == 1u);
		CHECK((layers[1].mask & 3u) == 2u);
		CHECK(layers[0].mask >> 2 == ~0u >> 2);
	}
	SECTION("The file")
	{
		std::vector<CollisionLayer> layers{ { "Default" }, { "Player" }, { "Debris" } };
		CollisionLayers::SetCollides(layers, 1, 2, false);
		CollisionLayers::SetCollides(layers, 2, 2, false);
		CollisionLayers::SetLayers(layers);
		const json document = CollisionLayers::ToJson();
		CHECK(document["layers"][1] == json{ {"name", "Player"}, {"ignores", { "Debris" }} });
		CollisionLayers::Clear();
		std::vector<std::string> warnings;
		REQUIRE(CollisionLayers::FromJson(document, nullptr, &warnings));
		CHECK(warnings.empty());
		CHECK(CollisionLayers::GetLayers() == layers);

		CHECK(CollisionLayers::FromJson({ {"format", "RSPhysics"}, {"version", 1}, {"layers", { { {"name", "A"}, {"ignores", { "Nothing" }} }, { {"name", "A"} } }} }, nullptr, &warnings));
		CHECK(warnings.size() == 2);
		CHECK(CollisionLayers::GetLayers().size() == 2);

		// On disk. A broken file is not taken for an empty one.
		const std::filesystem::path folder = std::filesystem::temp_directory_path() / ("RSPhysicsFileTest" + std::to_string(_getpid()));
		std::filesystem::create_directories(folder);
		const std::string previousData = Engine::GetDataFilePath(false);
		Engine::SetDataFilePath(folder.generic_string() + "/");
		CollisionLayers::SetLayers(layers);
		CHECK(CollisionLayers::Save());
		CollisionLayers::Clear();
		CHECK(CollisionLayers::Load());
		CHECK(CollisionLayers::GetLayers() == layers);
		std::ofstream(folder / "Physics.json") << "{ \"format\": ";
		CHECK_FALSE(CollisionLayers::Load());
		CHECK_FALSE(CollisionLayers::GetLoadError().empty());
		Engine::SetDataFilePath(previousData);
		std::filesystem::remove_all(folder);

		CollisionLayers::SetLayers({ { "Default" }, { "A" } });
		std::string error;
		for (const json& broken : { json{ {"format", "Other"} }, json{ {"format", "RSPhysics"} }, json{ {"format", "RSPhysics"}, {"version", 99} },
			json{ {"format", "RSPhysics"}, {"version", 1}, {"layers", 5} }, json{ {"format", "RSPhysics"}, {"version", 1}, {"layers", { 5 }} } })
		{
			error.clear();
			CHECK_FALSE(CollisionLayers::FromJson(broken, &error));
			CHECK_FALSE(error.empty());
		}
		CHECK(CollisionLayers::GetLayers().size() == 2); // As before.
	}
}

namespace
{
	// Everything at once: a stack, a pile of all shapes, a compound, a trigger and a platform.
	void MakeBusyLevel(PhysicsFixture& f)
	{
		f.AddGround();
		for (int i = 0; i < 6; ++i)
			f.AddDynamic("Stack", { -5.f, 0.5f + 1.01f * i, 0.f });
		const ColliderShape shapes[] = { ColliderShape::Box, ColliderShape::Sphere, ColliderShape::Capsule, ColliderShape::Cylinder, ColliderShape::ConvexHull };
		for (int i = 0; i < 60; ++i)
		{
			const ECS::Entity body = f.AddDynamic("Pile", { std::sin(i * 1.7f) * 1.5f, 2.f + i * 0.6f, std::cos(i * 2.3f) * 1.5f }, shapes[i % 5]);
			f.registry.Get<TransformComponent>(body).rotation = { i * 17.f, i * 31.f, i * 7.f };
			f.registry.Get<ColliderComponent>(body).mesh = "@Cube";
			if (i % 7 == 0)
				f.Add("Part", { 0.7f, 0.f, 0.f }, ColliderShape::Sphere, body);
		}
		f.AddTrigger("Trigger", { 0.f, 1.f, 0.f }, { 4.f, 2.f, 4.f });
		const ECS::Entity platform = f.AddDynamic("Platform", { 3.f, 1.f, 0.f });
		f.RigidBody(platform).motion = RigidBodyMotion::Kinematic;
	}

	struct Outcome
	{
		std::vector<uint32> transforms;	// The bits.
		std::vector<std::string> events;
		bool operator==(const Outcome&) const = default;
	};

	Outcome Play(Level& level, int steps)
	{
		Outcome outcome;
		const ECS::Entity platform = level.FindEntity("Platform");
		level.Start();
		for (int i = 0; i < steps; ++i)
		{
			level.GetRegistry().Get<TransformComponent>(platform).position.x = 3.f + std::sin(i * 0.05f) * 2.f;
			level.FixedUpdate(s_Step);
			for (const CollisionEvent& event : PhysicsSystem::GetWorld(level).GetEvents())
				outcome.events.push_back(std::format("{} {} {} {} {}", i, (int)event.type, level.GetId(event.a), level.GetId(event.b), std::bit_cast<uint32>(event.speed)));
		}
		level.ForEachInDrawOrder([&](ECS::Entity entity, const Layer&, uint32)
			{
				const TransformComponent& transform = level.GetRegistry().Get<TransformComponent>(entity);
				for (int k = 0; k < 3; ++k)
				{
					outcome.transforms.push_back(std::bit_cast<uint32>(transform.position[k]));
					outcome.transforms.push_back(std::bit_cast<uint32>(transform.rotation[k]));
				}
			});
		level.Stop();
		return outcome;
	}
}

TEST_CASE_METHOD(PhysicsFixture, "Physics: a level plays the same every time", "[physics]")
{
	MakeBusyLevel(*this);
	const json document = LevelSerializer::ToJson(level);
	const auto load = [&]()
		{
			LevelLoadResult result = LevelSerializer::FromJson(document);
			REQUIRE(result.pLevel);
			return std::move(result.pLevel);
		};
	const int steps = 120;
	const Outcome first = Play(*load(), steps);
	CHECK(first.events.size() > 60);
	CHECK(Play(*load(), steps) == first);

	// The order the entities happen to have in memory does not matter, as after editing.
	{
		std::unique_ptr<Level> pLevel = load();
		ECS::Registry& other = pLevel->GetRegistry();
		const std::vector<ECS::Entity> entities = other.GetEntitiesWith<ColliderComponent>();
		for (size_t i = 0; i < entities.size(); i += 3)
		{
			const ColliderComponent collider = other.Get<ColliderComponent>(entities[i]);
			other.Remove<ColliderComponent>(entities[i]);
			other.Add<ColliderComponent>(entities[i]) = collider;
		}
		CHECK(Play(*pLevel, steps) == first);
	}

	// Nor does the number of threads.
	for (const uint32 workers : { 1u, 7u })
	{
		JobSystem::Get()->Init(workers);
		const Outcome threaded = Play(*load(), steps);
		JobSystem::Get()->Release();
		CHECK(threaded == first);
	}
}

TEST_CASE("Physics: the engine's test level", "[physics]")
{
	// Assets/Levels/Physics.level.json: a ball rolls down a ramp into a stack, and a pile falls through a trigger.
	SceneManager* pScenes = SceneManager::Get();
	pScenes->Init();
	std::string error;
	std::vector<std::string> warnings;
	REQUIRE(pScenes->LoadLevel(std::string(RS_TEST_ENGINE_ASSETS_PATH) + "Levels/Physics.level.json", &error, &warnings));
	CHECK(warnings.empty());
	const json before = LevelSerializer::ToJson(*pScenes->GetActiveLevel());

	json played[2];
	std::vector<std::string> events[2];
	for (int run = 0; run < 2; ++run)
	{
		pScenes->StartPlaying();
		Level& level = *pScenes->GetActiveLevel();
		const ECS::Entity trigger = level.FindEntity("Trigger");
		size_t inTrigger = 0;
		for (int i = 0; i < 480; ++i)
		{
			pScenes->FixedUpdate(s_Step);
			for (const CollisionEvent& event : PhysicsSystem::GetWorld(level).GetEvents())
			{
				events[run].push_back(std::format("{} {} {} {}", i, (int)event.type, level.GetId(event.a), level.GetId(event.b)));
				inTrigger += event.IsEnter() && event.Has(trigger);
			}
		}
		CHECK(inTrigger >= 9); // All that falls.
		CHECK(level.GetRegistry().Get<TransformComponent>(level.FindEntity("Stacked Box 6")).position.y < 5.f); // The ball hit the stack.
		played[run] = LevelSerializer::ToJson(level);
		pScenes->StopPlaying();
		CHECK(LevelSerializer::ToJson(*pScenes->GetActiveLevel()) == before);
	}
	CHECK(played[0] != before);
	CHECK(played[0] == played[1]);
	CHECK(events[0] == events[1]);
	pScenes->Release();
}

TEST_CASE("Physics: Stop restores the level", "[physics]")
{
	SceneManager* pScenes = SceneManager::Get();
	pScenes->Init();
	{
		PhysicsFixture source;
		MakeBusyLevel(source);
		std::string error;
		const std::filesystem::path path = std::filesystem::temp_directory_path() / ("RSPhysicsTest" + std::to_string(_getpid()) + ".level.json");
		REQUIRE(LevelSerializer::SaveToFile(source.level, path.string(), &error));
		REQUIRE(pScenes->LoadLevel(path.string()));
		std::filesystem::remove(path);
	}
	const json before = LevelSerializer::ToJson(*pScenes->GetActiveLevel());
	json played[2];
	for (json& result : played)
	{
		pScenes->StartPlaying();
		for (int i = 0; i < 60; ++i)
		{
			pScenes->FixedUpdate(s_Step);
			pScenes->Update(s_Step, 0.5f);
		}
		result = LevelSerializer::ToJson(*pScenes->GetActiveLevel());
		CHECK(pScenes->GetActiveLevel()->GetRegistry().Count<RenderTransformComponent>() > 0);
		pScenes->SetPaused(true);
		pScenes->Update(s_Step, 0.5f);
		CHECK(pScenes->GetActiveLevel()->GetRegistry().Count<RenderTransformComponent>() == 0);
		pScenes->StopPlaying();
		CHECK(LevelSerializer::ToJson(*pScenes->GetActiveLevel()) == before);
		CHECK(pScenes->GetActiveLevel()->GetRegistry().Count<RenderTransformComponent>() == 0);
	}
	CHECK(played[0] != before);
	CHECK(played[0] == played[1]);
	pScenes->Release();
}

TEST_CASE_METHOD(PhysicsFixture, "Physics: drawn between two fixed updates", "[physics]")
{
	SECTION("The fraction")
	{
		FixedTimestep timestep;
		CHECK(timestep.GetFraction(0.1f) == 0.f);
		timestep.AddTime(0.25f);
		CHECK(timestep.TakeSteps(0.1f, 3) == 2);
		CHECK(timestep.GetFraction(0.1f) == Approx(0.5f).margin(1e-4f));
		CHECK(timestep.GetFraction(0.f) == 1.f);
	}

	const ECS::Entity body = AddDynamic("Body", { 0.f, 0.f, 0.f });
	RigidBodyComponent& rigidBody = RigidBody(body);
	rigidBody.gravityScale = rigidBody.linearDamping = rigidBody.angularDamping = 0.f;
	rigidBody.linearVelocity = { 6.f, 0.f, 0.f };
	const ECS::Entity child = level.CreateEntity("Camera", layer, body);
	registry.Get<TransformComponent>(child).position = { 0.f, 1.f, 0.f };
	registry.Add<CameraComponent>(child);
	const auto drawnX = [&](ECS::Entity entity) { return GetRenderMatrix(registry, entity)[3].x; };

	SECTION("A body and what is on it")
	{
		Run(2);
		CHECK(Position(body).x == Approx(0.2f));
		level.Update(0.f, 0.f);
		CHECK(drawnX(body) == Approx(0.1f));
		level.Update(0.f, 0.5f);
		CHECK(drawnX(body) == Approx(0.15f));
		CHECK(drawnX(child) == Approx(0.15f));
		CHECK(WorldPosition(body).x == Approx(0.2f)); // The game sees where it is.
		CHECK(MakeCameraView(level, child, 1.f)->position.x == Approx(0.15f));
		level.Update(0.f, 1.f);
		CHECK(drawnX(body) == Approx(0.2f));
		CHECK_FALSE(registry.Has<RenderTransformComponent>(body));
		Run(1); // Drawing changed nothing.
		CHECK(Position(body).x == Approx(0.3f));
	}
	SECTION("Rotation")
	{
		rigidBody.linearVelocity = glm::vec3(0.f);
		rigidBody.angularVelocity = { 0.f, 0.f, 6.f };
		Run(1);
		level.Update(0.f, 0.5f);
		CHECK(drawnX(child) == Approx(-std::sin(0.05f)).margin(1e-3f));
	}
	SECTION("Not when it is moved by hand, or does not want to be")
	{
		Run(2);
		registry.Get<TransformComponent>(body).position.x = 50.f;
		level.Update(0.f, 1.f);
		Run(1);
		level.Update(0.f, 0.1f);
		CHECK(drawnX(body) >= 50.f);

		rigidBody.interpolate = false;
		Run(1);
		level.Update(0.f, 0.5f);
		CHECK_FALSE(registry.Has<RenderTransformComponent>(body));
	}
	SECTION("A kinematic body")
	{
		rigidBody.motion = RigidBodyMotion::Kinematic;
		for (int i = 1; i <= 5; ++i) // By the game, after physics.
		{
			Run(1);
			registry.Get<TransformComponent>(body).position.x = i * 0.1f;
			TransformSystem::UpdateSubtree(registry, body);
		}
		level.Update(0.f, 0.5f);
		CHECK(drawnX(body) == Approx(0.35f)); // Physics is at 0.4 and was at 0.3.
	}
}

TEST_CASE_METHOD(PhysicsFixture, "Physics: outlines and default colliders", "[physics]")
{
	const ECS::Entity entity = level.CreateEntity("Entity", layer);
	registry.Get<TransformComponent>(entity) = { { 5.f, 0.f, 0.f }, { 0.f, 0.f, 90.f }, { 2.f, 4.f, 2.f } };
	TransformSystem::UpdateSubtree(registry, entity);
	const auto getSize = [&](const glm::vec3& expectedCenter)
		{
			std::vector<glm::vec3> lines;
			AppendColliderLines(registry, entity, registry.Get<WorldTransformComponent>(entity).matrix, true, lines);
			REQUIRE(lines.size() >= 24);
			CHECK(lines.size() % 2 == 0);
			glm::vec3 min = lines[0], max = lines[0];
			for (const glm::vec3& point : lines)
			{
				min = glm::min(min, point);
				max = glm::max(max, point);
			}
			CHECK(IsNear((min + max) * 0.5f, expectedCenter));
			return max - min;
		};
	SECTION("From the mesh")
	{
		registry.Add<MeshComponent>(entity).mesh = "@Plane";
		const ColliderComponent plane = MakeDefaultCollider(registry, entity);
		CHECK(plane.shape == ColliderShape::Box);
		CHECK(plane.size.x == 1.f);
		CHECK(plane.offset.y + plane.size.y * 0.5f == Approx(0.f).margin(1e-6f)); // Its top is the plane.
		registry.Get<MeshComponent>(entity).mesh = "@Sphere";
		CHECK(MakeDefaultCollider(registry, entity).shape == ColliderShape::Sphere);
	}
	SECTION("From a sprite")
	{
		registry.Add<SpriteComponent>(entity).size = { 30.f, 20.f };
		CHECK(MakeDefaultCollider(registry, entity).size == glm::vec3(30.f, 20.f, 20.f));
	}
	SECTION("Outlines have the size of the shape")
	{
		ColliderComponent& collider = registry.Add<ColliderComponent>(entity);
		collider.offset = { 0.f, 1.f, 0.f };
		const glm::vec3 center(1.f, 0.f, 0.f);
		CHECK(IsNear(getSize(center), { 4.f, 2.f, 2.f }));
		collider.shape = ColliderShape::Sphere;
		CHECK(IsNear(getSize(center), glm::vec3(4.f)));
		collider.shape = ColliderShape::Capsule;
		CHECK(IsNear(getSize(center), { 8.f, 2.f, 2.f }));
		collider.shape = ColliderShape::Cylinder;
		CHECK(IsNear(getSize(center), { 8.f, 2.f, 2.f }));
		collider.mesh = "@Cube";
		for (ColliderShape shape : { ColliderShape::ConvexHull, ColliderShape::Mesh })
		{
			collider.shape = shape;
			CHECK(IsNear(getSize(center), { 4.f, 2.f, 2.f }));
		}
	}
}

#if RS_REMOTE_CONTROL_ENABLED
TEST_CASE("Physics: remote commands and the level's gravity", "[physics][RemoteControl]")
{
	SceneManager* pScenes = SceneManager::Get();
	pScenes->Init();
	const auto run = [&](const char* pCommand, const json& params) { return RemoteControl::ExecuteForTest(pCommand, params, 100, []() {}); };
	Level& level = pScenes->NewLevel("Test");
	CHECK(run("physics.state", json::object()).contains("error")); // It does not play.
	CHECK(run("scene.update_level", { {"gravity", { 0, 0 }} }).contains("error"));
	const json settings = run("scene.update_level", { {"gravity", { 0, -5, 0 }} })["result"]["settings"];
	CHECK(settings["gravity"] == json{ 0.f, -5.f, 0.f });
	CHECK(LevelSerializer::FromJson(LevelSerializer::ToJson(level)).pLevel->GetSettings().gravity == glm::vec3(0.f, -5.f, 0.f));

	const json created = run("scene.create_entity", { {"name", "Ground"}, {"components", { {"Collider", { {"Size", { 10, 1, 10 }} }} }} })["result"];
	const uint64 ground = created["id"].get<uint64>();
	CHECK(run("scene.create_entity", { {"name", "Box"}, {"components", { {"Collider", json::object()}, {"Rigid Body", { {"Mass", 2} }},
		{"Transform", { {"Position", { 0, 1, 0 }} }} }} }).contains("result"));
	pScenes->StartPlaying();
	for (int i = 0; i < 120; ++i)
		pScenes->FixedUpdate(s_Step);
	json state = run("physics.state", { {"entity", ground} })["result"];
	CHECK(state["bodies"] == 2);
	CHECK(state["awakeBodies"] == 0);
	REQUIRE(state["entity"]["touching"].size() == 1);
	CHECK(state["entity"]["touching"][0]["name"] == "Box");
	const json hits = run("physics.raycast", { {"origin", { 0, 5, 0 }}, {"direction", { 0, -1, 0 }} })["result"]["hits"];
	REQUIRE(hits.size() == 2);
	CHECK(hits[0]["entity"]["name"] == "Box");
	CHECK(run("physics.raycast", { {"origin", { 0, 5 }}, {"direction", { 0, -1, 0 }} }).contains("error"));
	pScenes->StopPlaying();
	pScenes->Release();
}
#endif
