#pragma once

#include "ECS/Entity.h"
#include "Maths/GLMDefines.h"
#include "Physics/CollisionLayers.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <memory>
#include <optional>
#include <vector>

namespace RS
{
	class Level;

	// Two bodies began or ended to touch. An entity that was destroyed is no longer valid, but still the one it was.
	struct CollisionEvent
	{
		enum class Type : uint8 { Enter, Exit };

		Type			type = Type::Enter;
		bool			isTrigger = false;		// One of them is a trigger.
		// The bodies: for a rigid body the entity with the RigidBodyComponent, else the entity with the collider.
		ECS::Entity		a;
		ECS::Entity		b;
		// The entities with the colliders that touched first.
		ECS::Entity		colliderA;
		ECS::Entity		colliderB;
		// Of Enter:
		glm::vec3		point = glm::vec3(0.f);
		glm::vec3		normal = glm::vec3(0.f);	// From a to b.
		float			speed = 0.f;				// How fast they came together, for sounds and damage.

		bool IsEnter() const { return type == Type::Enter; }
		bool Has(ECS::Entity body) const { return a == body || b == body; }
		// The one that is not 'body'.
		ECS::Entity GetOther(ECS::Entity body) const { return a == body ? b : a; }
	};

	// What a query looks for.
	struct PhysicsFilter
	{
		uint32			layers = CollisionLayers::AllMask;	// CollisionLayers::GetMask({ "Ground", "Enemy" }).
		bool			triggers = false;					// Also triggers.
		ECS::Entity		ignore;								// A body.
		bool			staticOnly = false;					// Only bodies that never move.
	};

	struct RaycastHit
	{
		ECS::Entity		entity;			// The body, as in CollisionEvent.
		ECS::Entity		collider;
		glm::vec3		point = glm::vec3(0.f);
		glm::vec3		normal = glm::vec3(0.f);	// Of the surface.
		float			distance = 0.f;
	};

	// How a character walks (PhysicsWorld::MoveCharacter). It is an upright capsule.
	struct CharacterShape
	{
		float			radius = 0.3f;
		float			height = 1.8f;			// From end to end.
		float			stepHeight = 0.35f;		// It walks up what is lower than this, and stays on the ground down it.
		float			maxSlope = 50.f;		// Degrees. It slides down what is steeper.
	};

	struct CharacterMove
	{
		glm::vec3		position = glm::vec3(0.f);	// Of its feet.
		glm::vec3		velocity = glm::vec3(0.f);	// What is left of it after what it walked into.
		bool			isGrounded = false;			// It stands on something it can walk on.
		glm::vec3		groundNormal = glm::vec3(0.f, 1.f, 0.f);
		ECS::Entity		ground;						// The body it stands on.
	};

	/*
		The bodies of a level that plays, made from its ColliderComponents and RigidBodyComponents:

			| Components						| Body
			| Collider							| Static. It follows the entity, but is not meant to move all the time.
			| Collider and Rigid Body			| Dynamic: physics writes the entity's transform. Or kinematic: it follows the entity.
			| Collider with isTrigger			| Reports what is inside, and follows the entity.

		The colliders of an entity with a RigidBodyComponent and of its descendants are one body, up to a descendant that has a
		RigidBodyComponent itself. Triggers are always their own.

		Components can be added, changed and removed at any time: the next step sees it. A dynamic body is moved by changing the
		entity's transform, and its velocity through the RigidBodyComponent.

		Queries see the level as it was after the last step. Everything is for the main thread.

		Jolt Physics does the work, on the engine's JobSystem. The same level and the same changes give the same result.
	*/
	class PhysicsWorld
	{
	public:
		struct Stats
		{
			uint32 bodies = 0;
			uint32 dynamicBodies = 0;
			uint32 awakeBodies = 0;		// Dynamic ones that have not come to rest.
			uint32 triggers = 0;
			uint32 touchingPairs = 0;
		};

		explicit PhysicsWorld(Level& level);
		~PhysicsWorld();
		PhysicsWorld(const PhysicsWorld&) = delete;
		PhysicsWorld& operator=(const PhysicsWorld&) = delete;

		// ------------------------------------------------- For games -------------------------------------------------
		// What began and ended to touch in the last step. For use in FixedUpdate: in Update, the same ones can be seen twice
		// or not at all.
		const std::vector<CollisionEvent>& GetEvents() const { return m_Events; }
		// Whether two bodies touch. Bodies that rest on each other do, also when they are asleep.
		bool AreTouching(ECS::Entity a, ECS::Entity b) const;
		// Every body that touches this one.
		std::vector<ECS::Entity> GetTouching(ECS::Entity body) const;

		// The nearest hit. 'direction' needs no length of 1. Shapes that the ray starts in are not hit.
		std::optional<RaycastHit> Raycast(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, const PhysicsFilter& filter = {}) const;
		// The nearest hit on every body, nearest first.
		std::vector<RaycastHit> RaycastAll(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, const PhysicsFilter& filter = {}) const;
		// The bodies that touch the shape or are inside it.
		std::vector<ECS::Entity> OverlapSphere(const glm::vec3& center, float radius, const PhysicsFilter& filter = {}) const;
		std::vector<ECS::Entity> OverlapBox(const glm::vec3& center, const glm::vec3& size, const glm::quat& rotation = glm::quat(1.f, 0.f, 0.f, 0.f),
			const PhysicsFilter& filter = {}) const;

		// Moves a character from 'position', where its feet are, for 'deltaTime' seconds: along walls, over steps, and down slopes
		// without leaving the ground. Bodies do not see it. Give it a kinematic one with a capsule if they should, and ignore that
		// in 'filter'. For FixedUpdate. The game adds gravity to the velocity itself, and writes the result to its entity:
		//
		//	velocity.y = isGrounded ? 0.f : velocity.y - 9.81f * context.deltaTime;
		//	const CharacterMove move = PhysicsSystem::GetWorld(context).MoveCharacter({}, transform.position, velocity, context.deltaTime, { .ignore = entity });
		//	transform.position = move.position;
		CharacterMove MoveCharacter(const CharacterShape& shape, const glm::vec3& position, const glm::vec3& velocity, float deltaTime,
			const PhysicsFilter& filter = {}) const;

		// These wake a dynamic body. False if the entity is not one, or was made after the last step.
		// A force works during the next step: call it in every fixed update. An impulse changes the velocity once.
		bool AddForce(ECS::Entity body, const glm::vec3& force);
		bool AddTorque(ECS::Entity body, const glm::vec3& torque);
		bool AddImpulse(ECS::Entity body, const glm::vec3& impulse);
		bool AddImpulseAt(ECS::Entity body, const glm::vec3& impulse, const glm::vec3& point);
		bool AddAngularImpulse(ECS::Entity body, const glm::vec3& impulse);
		// True for a dynamic body that has come to rest.
		bool IsAsleep(ECS::Entity body) const;

		Stats GetStats() const;

		// --------------------------------------------- For the PhysicsSystem ---------------------------------------------
		// Makes the bodies match the level.
		void Sync(float deltaTime);
		// One fixed update: Sync, simulate, write the transforms, and collect the events.
		void Step(float deltaTime);
		// Has the bodies drawn between the last two steps, 'fraction' 0 to 1 (RenderTransformComponent).
		void Interpolate(float fraction);
		// Has everything drawn where it really is.
		static void ClearInterpolation(Level& level);

	private:
		struct Impl;

		Level& m_Level;
		std::vector<CollisionEvent> m_Events;
		std::unique_ptr<Impl> m_pImpl;		// Made for the first collider: a level without physics costs nothing.
	};
}
