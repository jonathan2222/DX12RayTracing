#include "PreCompiled.h"
#include "Physics/PhysicsWorld.h"

#include "Physics/ColliderGeometry.h"
#include "Physics/JoltCommon.h"
#include "Physics/JoltJobSystem.h"
#include "Profiler/Profiler.h"
#include "Scene/Level.h"
#include "Scene/Systems.h"
#include "Scene/TransformMath.h"

#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include <glm/gtc/matrix_transform.hpp>

#include <map>
#include <mutex>
#include <unordered_set>

namespace RS
{
	using namespace JoltCommon;

	namespace
	{
		constexpr uint32 s_MaxBodies = 32768;
		constexpr uint32 s_MaxBodyPairs = 65536;
		constexpr uint32 s_MaxContacts = 32768;
		constexpr uint32 s_TempMemory = 16 * 1024 * 1024;	// More is taken from the heap.
		constexpr size_t s_ManyBodies = 64;					// Made at once: the search tree is then rebuilt.

		enum class BodyKind : uint8
		{
			Static,
			Kinematic,
			Dynamic,
			Trigger,
		};

		// Jolt's object layer: the collision layer and the kind of body.
		JPH::ObjectLayer MakeObjectLayer(uint32 layer, BodyKind kind) { return (JPH::ObjectLayer)(layer | ((uint32)kind << 8)); }
		uint32 GetLayer(JPH::ObjectLayer layer) { return layer & 0xFF; }
		BodyKind GetKind(JPH::ObjectLayer layer) { return (BodyKind)(layer >> 8); }
		bool DoesMove(BodyKind kind) { return kind == BodyKind::Kinematic || kind == BodyKind::Dynamic; }

		// Two bodies that do not move by themselves have nothing to tell each other.
		bool CanCollide(BodyKind a, BodyKind b) { return DoesMove(a) || DoesMove(b); }

		class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface
		{
		public:
			static JPH::BroadPhaseLayer Get(BodyKind kind)
			{
				return JPH::BroadPhaseLayer(kind == BodyKind::Static ? 0 : kind == BodyKind::Trigger ? 2 : 1);
			}
			virtual JPH::uint GetNumBroadPhaseLayers() const override { return 3; }
			virtual JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override { return Get(GetKind(layer)); }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
			virtual const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer) const override { return "Layer"; }
#endif
		};

		class BroadPhaseFilter final : public JPH::ObjectVsBroadPhaseLayerFilter
		{
		public:
			virtual bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer other) const override
			{
				return DoesMove(GetKind(layer)) || other == BroadPhaseLayers::Get(BodyKind::Dynamic);
			}
		};

		class PairFilter final : public JPH::ObjectLayerPairFilter
		{
		public:
			virtual bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override
			{
				return CanCollide(GetKind(a), GetKind(b)) && (masks[GetLayer(a)] & (1u << GetLayer(b)));
			}
			uint32 masks[CollisionLayers::MaxCount] = {};
		};

		// A collider of a body.
		struct Part
		{
			ECS::Entity			entity;
			ColliderComponent	collider;
			std::string			mesh;		// ColliderMeshes::GetName.
			TransformParts		local;		// Relative to the body.
		};

		struct Body
		{
			uint64				order = 0;			// Of creation. Never used twice.
			ECS::Entity			entity;
			ECS::Entity			attachedTo;			// Of a trigger: the rigid body that it moves with.
			BodyKind			kind = BodyKind::Static;
			RigidBodyComponent	rigidBody;			// As physics last read or wrote it.
			std::vector<Part>	parts;
			JPH::BodyID			id;
			glm::mat4			world = glm::mat4(1.f);	// The entity's, as physics last read or wrote it.
			Pose				previousPose;		// Before the last step.
			Pose				pose;				// After it.
			bool				isNested = false;	// Another body's entity is an ancestor.

			// While syncing:
			size_t				foundParts = 0;
			bool				isDirty = false;	// Has to be made again.

			bool IsTrigger() const { return kind == BodyKind::Trigger; }
		};

		// What the listener saw. Bodies are known by their slot.
		struct Contact
		{
			uint32				slotA, slotB;
			uint64				orderA, orderB;		// A is the older one.
			uint32				partA, partB;
			glm::vec3			point;
			glm::vec3			normal;
			float				speed;
		};

		struct Touch
		{
			CollisionEvent		event;
			uint32				slotA, slotB;
			uint64				step;				// The last one in which there was contact.
		};

		// Equal but for rounding: reading a transform back from Euler angles does not give the same bits.
		bool IsSame(const glm::mat4& a, const glm::mat4& b)
		{
			for (int column = 0; column < 4; ++column)
			{
				for (int row = 0; row < 3; ++row)
				{
					if (std::abs(a[column][row] - b[column][row]) > 1e-5f * std::max(1.f, std::abs(a[column][row])))
						return false;
				}
			}
			return true;
		}

		bool IsSame(const TransformParts& a, const TransformParts& b)
		{
			const auto isNear = [](float x, float y) { return std::abs(x - y) <= 1e-4f * std::max(1.f, std::abs(x)); };
			for (int i = 0; i < 3; ++i)
			{
				if (!isNear(a.pose.position[i], b.pose.position[i]) || !isNear(a.scale[i], b.scale[i]))
					return false;
			}
			return std::abs(glm::dot(a.pose.rotation, b.pose.rotation)) > 1.f - 1e-6f;
		}

		uint32 GetPartIndex(const JPH::Shape* pShape, const JPH::SubShapeID& id)
		{
			if (pShape->GetSubType() != JPH::EShapeSubType::StaticCompound)
				return 0;
			const JPH::CompoundShape* pCompound = static_cast<const JPH::CompoundShape*>(pShape);
			JPH::SubShapeID remainder;
			return pCompound->GetCompoundUserData(pCompound->GetSubShapeIndexFromID(id, remainder));
		}

		// The step's settings, without the velocities, which can change without making the body again.
		bool HasSameSettings(RigidBodyComponent a, const RigidBodyComponent& b)
		{
			a.linearVelocity = b.linearVelocity;
			a.angularVelocity = b.angularVelocity;
			a.interpolate = b.interpolate;
			return a == b;
		}
	}

	struct PhysicsWorld::Impl final : public JPH::ContactListener
	{
		explicit Impl(Level& owner) : level(owner), tempAllocator(s_TempMemory)
		{
			ReadLayers();
			system.Init(s_MaxBodies, 0, s_MaxBodyPairs, s_MaxContacts, broadPhaseLayers, broadPhaseFilter, pairFilter);
			system.SetContactListener(this);
			gravity = level.GetSettings().gravity;
			system.SetGravity(ToJolt(gravity));
		}

		virtual ~Impl() override
		{
			for (std::unique_ptr<Body>& pBody : bodies)
			{
				if (pBody)
					DestroyJoltBody(*pBody);
			}
		}

		// -------------------------------------------------- Bodies --------------------------------------------------
		Body* Find(ECS::Entity entity) const
		{
			const auto it = bodySlots.find(entity);
			return it != bodySlots.end() ? bodies[it->second].get() : nullptr;
		}

		// A solid body or a trigger, by the entity it belongs to.
		Body* FindAny(ECS::Entity entity) const
		{
			if (Body* pBody = Find(entity))
				return pBody;
			const auto it = triggerSlots.find(entity);
			return it != triggerSlots.end() ? bodies[it->second].get() : nullptr;
		}

		Body* FindDynamic(ECS::Entity entity) const
		{
			Body* pBody = Find(entity);
			return pBody && pBody->kind == BodyKind::Dynamic && !pBody->id.IsInvalid() ? pBody : nullptr;
		}

		const Body* GetIfCurrent(uint32 slot, uint64 order) const
		{
			return bodies[slot] && bodies[slot]->order == order ? bodies[slot].get() : nullptr;
		}

		void ReadLayers()
		{
			const std::vector<CollisionLayer>& layers = CollisionLayers::GetLayers();
			for (size_t i = 0; i < layers.size(); ++i)
				pairFilter.masks[i] = layers[i].mask;
			layersVersion = CollisionLayers::GetVersion();
		}

		uint32 FindLayer(const std::string& name)
		{
			const int32 index = CollisionLayers::FindIndex(name);
			if (index < 0)
				CollisionLayers::GetMask(name); // Logs it.
			return (uint32)std::max(index, 0);
		}

		void DestroyJoltBody(Body& body)
		{
			if (body.id.IsInvalid())
				return;
			system.GetBodyInterfaceNoLock().RemoveBody(body.id);
			system.GetBodyInterfaceNoLock().DestroyBody(body.id);
			body.id = JPH::BodyID();
		}

		// What rests on a body that goes away or moves has to notice.
		void WakeAround(const Body& body)
		{
			if (body.id.IsInvalid() || body.IsTrigger() || step == 0) // Before the first step everything is awake.
				return;
			JPH::AABox bounds = system.GetBodyInterfaceNoLock().GetTransformedShape(body.id).GetWorldSpaceBounds();
			bounds.ExpandBy(JPH::Vec3::sReplicate(0.05f));
			system.GetBodyInterfaceNoLock().ActivateBodiesInAABox(bounds, JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter());
		}

		void Destroy(uint32 slot)
		{
			Body& body = *bodies[slot];
			WakeAround(body);
			DestroyJoltBody(body);
			(body.IsTrigger() ? triggerSlots : bodySlots).erase(body.entity);
			bodies[slot].reset();
			freeSlots.push_back(slot);
		}

		const glm::mat4& GetWorld(ECS::Entity entity)
		{
			ECS::Registry& registry = level.GetRegistry();
			if (const WorldTransformComponent* pWorld = registry.TryGet<WorldTransformComponent>(entity))
				return pWorld->matrix;
			return registry.Add<WorldTransformComponent>(entity).matrix;
		}

		Part MakePart(const Body& body, ECS::Entity entity, const ColliderComponent& collider)
		{
			Part part{ entity, collider };
			if (collider.shape == ColliderShape::ConvexHull || collider.shape == ColliderShape::Mesh)
				part.mesh = ColliderMeshes::GetName(level.GetRegistry(), entity, collider);
			// Not from the two world transforms: far from the origin, their difference is not exact enough.
			glm::mat4 local(1.f);
			for (ECS::Entity e = entity; e != body.entity && !e.IsNull(); e = level.GetParent(e))
			{
				if (const TransformComponent* pTransform = level.GetRegistry().TryGet<TransformComponent>(e))
					local = pTransform->GetLocalMatrix() * local;
			}
			const glm::vec3 scale = DecomposeTransform(GetWorld(body.entity)).scale;
			part.local = DecomposeTransform(glm::scale(glm::mat4(1.f), scale) * local);
			return part;
		}

		JPH::RefConst<JPH::Shape> MakeBodyShape(const Body& body)
		{
			const bool canMove = body.kind != BodyKind::Static;
			const auto getPlace = [](const Part& part)
				{
					Pose place = part.local.pose;
					place.position += place.rotation * (part.collider.offset * part.local.scale);
					return place;
				};
			const auto isIdentity = [](const Pose& pose)
				{
					return glm::length(pose.position) < 1e-6f && std::abs(pose.rotation.w) > 1.f - 1e-7f;
				};
			if (body.parts.size() == 1)
			{
				const Part& part = body.parts[0];
				const JPH::RefConst<JPH::Shape> pShape = MakeShape(part.collider, part.mesh, part.local.scale, canMove, shapes);
				const Pose place = getPlace(part);
				if (isIdentity(place))
					return pShape;
				return new JPH::RotatedTranslatedShape(ToJolt(place.position), ToJolt(place.rotation), pShape);
			}
			JPH::StaticCompoundShapeSettings settings;
			for (size_t i = 0; i < body.parts.size(); ++i)
			{
				const Part& part = body.parts[i];
				const Pose place = getPlace(part);
				settings.AddShape(ToJolt(place.position), ToJolt(place.rotation),
					MakeShape(part.collider, part.mesh, part.local.scale, canMove, shapes).GetPtr(), (JPH::uint32)i);
			}
			const JPH::Shape::ShapeResult result = settings.Create(tempAllocator);
			if (result.IsValid())
				return result.Get();
			RS_LOG_ERROR("The colliders of '{}' cannot be one body: {}", level.GetEntityName(body.entity), result.GetError().c_str());
			return new JPH::SphereShape(0.5f);
		}

		void CreateJoltBody(Body& body, uint32 slot)
		{
			const RigidBodyComponent& rigidBody = body.rigidBody;
			const TransformParts world = DecomposeTransform(GetWorld(body.entity));
			body.world = GetWorld(body.entity);
			body.pose = body.previousPose = world.pose;

			// The layer of the collider on the body's own entity, else of the first.
			const auto own = std::find_if(body.parts.begin(), body.parts.end(), [&](const Part& part) { return part.entity == body.entity; });
			const uint32 layer = FindLayer((own != body.parts.end() ? *own : body.parts[0]).collider.layer);

			JPH::EAllowedDOFs axes = JPH::EAllowedDOFs::All;
			const auto lock = [&](bool isLocked, JPH::EAllowedDOFs axis) { if (isLocked) axes &= ~axis; };
			JPH::EMotionType motion = JPH::EMotionType::Static;
			if (body.kind == BodyKind::Dynamic)
			{
				lock(rigidBody.lockPositionX, JPH::EAllowedDOFs::TranslationX);
				lock(rigidBody.lockPositionY, JPH::EAllowedDOFs::TranslationY);
				lock(rigidBody.lockPositionZ, JPH::EAllowedDOFs::TranslationZ);
				lock(rigidBody.lockRotationX, JPH::EAllowedDOFs::RotationX);
				lock(rigidBody.lockRotationY, JPH::EAllowedDOFs::RotationY);
				lock(rigidBody.lockRotationZ, JPH::EAllowedDOFs::RotationZ);
				motion = JPH::EMotionType::Dynamic;
			}
			else if (body.kind != BodyKind::Static)
				motion = JPH::EMotionType::Kinematic;
			if (axes == JPH::EAllowedDOFs::None) // Nothing can move it.
			{
				axes = JPH::EAllowedDOFs::All;
				motion = JPH::EMotionType::Kinematic;
			}

			JPH::BodyCreationSettings settings(MakeBodyShape(body), ToJolt(world.pose.position), ToJolt(world.pose.rotation), motion, MakeObjectLayer(layer, body.kind));
			settings.mUserData = slot;
			settings.mAllowedDOFs = axes;
			settings.mFriction = body.parts[0].collider.friction; // Also set per contact, for the other parts.
			settings.mRestitution = body.parts[0].collider.bounciness;
			if (motion != JPH::EMotionType::Static)
			{
				settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
				settings.mMassPropertiesOverride.mMass = std::max(rigidBody.mass, 1e-3f);
			}
			if (body.kind == BodyKind::Dynamic)
			{
				settings.mGravityFactor = rigidBody.gravityScale;
				settings.mLinearDamping = std::max(rigidBody.linearDamping, 0.f);
				settings.mAngularDamping = std::max(rigidBody.angularDamping, 0.f);
				settings.mMotionQuality = rigidBody.continuous ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete;
				settings.mLinearVelocity = ToJolt(rigidBody.linearVelocity);
				settings.mAngularVelocity = ToJolt(rigidBody.angularVelocity);
			}
			if (body.IsTrigger())
			{
				settings.mIsSensor = true;
				settings.mCollideKinematicVsNonDynamic = true;
				settings.mAllowSleeping = false; // So it sees bodies that are asleep.
			}
			body.id = system.GetBodyInterfaceNoLock().CreateAndAddBody(settings, motion == JPH::EMotionType::Static ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
			if (body.id.IsInvalid() && !hasLoggedLimit)
			{
				hasLoggedLimit = true;
				RS_LOG_ERROR("There are more than {} physics bodies. The rest does not collide.", s_MaxBodies);
			}
		}

		// Changes the velocity of a dynamic body with fn(bodies, id), and tells the component. False if it is not one.
		template<typename Fn>
		bool ChangeVelocity(ECS::Entity entity, Fn&& fn)
		{
			Body* pBody = FindDynamic(entity);
			RigidBodyComponent* pRigidBody = level.GetRegistry().TryGet<RigidBodyComponent>(entity);
			if (!pBody || !pRigidBody)
				return false;
			JPH::BodyInterface& joltBodies = system.GetBodyInterfaceNoLock();
			joltBodies.ActivateBody(pBody->id);
			ApplyVelocity(*pBody, *pRigidBody); // What the game has set comes first.
			fn(joltBodies, pBody->id);
			ReadVelocity(*pBody, *pRigidBody);
			return true;
		}

		// To physics, if the game has changed it.
		void ApplyVelocity(Body& body, const RigidBodyComponent& rigidBody)
		{
			if (rigidBody.linearVelocity == body.rigidBody.linearVelocity && rigidBody.angularVelocity == body.rigidBody.angularVelocity)
				return;
			system.GetBodyInterfaceNoLock().ActivateBody(body.id);
			system.GetBodyInterfaceNoLock().SetLinearAndAngularVelocity(body.id, ToJolt(rigidBody.linearVelocity), ToJolt(rigidBody.angularVelocity));
			body.rigidBody.linearVelocity = rigidBody.linearVelocity;
			body.rigidBody.angularVelocity = rigidBody.angularVelocity;
		}

		void ReadVelocity(Body& body, RigidBodyComponent& rigidBody)
		{
			JPH::Vec3 linearVelocity, angularVelocity;
			system.GetBodyInterfaceNoLock().GetLinearAndAngularVelocity(body.id, linearVelocity, angularVelocity);
			rigidBody.linearVelocity = body.rigidBody.linearVelocity = FromJolt(linearVelocity);
			rigidBody.angularVelocity = body.rigidBody.angularVelocity = FromJolt(angularVelocity);
		}

		// Finds what was added, changed and removed, and makes, changes and removes the bodies for it.
		void SyncBodies()
		{
			ECS::Registry& registry = level.GetRegistry();
			if (layersVersion != CollisionLayers::GetVersion())
			{
				ReadLayers();
				for (std::unique_ptr<Body>& pBody : bodies)
				{
					if (pBody)
						pBody->isDirty = true;
				}
			}
			for (std::unique_ptr<Body>& pBody : bodies)
			{
				if (pBody)
					pBody->foundParts = 0;
			}

			struct NewPart { ECS::Entity entity; ECS::Entity owner; bool isTrigger; };
			std::vector<NewPart> newParts;		// Of bodies that do not exist yet.
			registry.Each<ColliderComponent>([&](ECS::Entity entity, ColliderComponent& collider)
				{
					const ECS::Entity rigidBody = collider.isTrigger ? ECS::NullEntity : FindRigidBody(registry, entity);
					const ECS::Entity owner = rigidBody.IsNull() ? entity : rigidBody;
					const std::unordered_map<ECS::Entity, uint32>& slots = collider.isTrigger ? triggerSlots : bodySlots;
					const auto it = slots.find(owner);
					if (it == slots.end())
					{
						newParts.push_back({ entity, owner, collider.isTrigger });
						return;
					}
					Body& body = *bodies[it->second];
					++body.foundParts;
					if (body.isDirty)
						return;
					const auto part = std::find_if(body.parts.begin(), body.parts.end(), [&](const Part& p) { return p.entity == entity; });
					if (part == body.parts.end() || !(part->collider == collider))
					{
						body.isDirty = true;
						return;
					}
					// The shape follows scale, and a child's place in the body.
					if (entity == body.entity && GetWorld(entity) == body.world && part->mesh.empty())
						return;
					const Part now = MakePart(body, entity, collider);
					body.isDirty = !IsSame(now.local, part->local) || now.mesh != part->mesh;
				});

			// Bodies with a part that is gone, or a rigid body that was added, removed or changed.
			for (uint32 slot = 0; slot < (uint32)bodies.size(); ++slot)
			{
				if (!bodies[slot])
					continue;
				Body& body = *bodies[slot];
				if (body.foundParts == 0)
				{
					Destroy(slot);
					continue;
				}
				body.isDirty |= body.foundParts != body.parts.size();
				if (body.IsTrigger())
				{
					body.attachedTo = FindRigidBody(registry, body.entity);
					continue;
				}
				const RigidBodyComponent* pRigidBody = registry.TryGet<RigidBodyComponent>(body.entity);
				const BodyKind kind = !pRigidBody ? BodyKind::Static : pRigidBody->motion == RigidBodyMotion::Dynamic ? BodyKind::Dynamic : BodyKind::Kinematic;
				if (kind != body.kind || (pRigidBody && !HasSameSettings(*pRigidBody, body.rigidBody)))
					body.isDirty = true;
				body.isNested = pRigidBody && IsInsideRigidBody(body.entity);
			}

			std::vector<uint32> dirtySlots;
			for (uint32 slot = 0; slot < (uint32)bodies.size(); ++slot)
			{
				if (bodies[slot] && bodies[slot]->isDirty)
					dirtySlots.push_back(slot);
			}
			if (newParts.empty() && dirtySlots.empty())
				return;

			// In the level's order, so the same level always gives the same bodies.
			std::unordered_map<ECS::Entity, uint32> places;
			level.ForEachInDrawOrder([&](ECS::Entity entity, const Layer&, uint32) { places.emplace(entity, (uint32)places.size()); });
			const auto isBefore = [&](ECS::Entity a, ECS::Entity b)
				{
					const auto placeA = places.find(a), placeB = places.find(b);
					return (placeA != places.end() ? placeA->second : ~0u) < (placeB != places.end() ? placeB->second : ~0u);
				};
			std::sort(newParts.begin(), newParts.end(), [&](const NewPart& a, const NewPart& b)
				{ return a.owner != b.owner ? isBefore(a.owner, b.owner) : a.isTrigger < b.isTrigger; });

			std::sort(dirtySlots.begin(), dirtySlots.end(), [&](uint32 a, uint32 b) { return bodies[a]->order < bodies[b]->order; });
			for (const NewPart& newPart : newParts)
			{
				std::unordered_map<ECS::Entity, uint32>& slots = newPart.isTrigger ? triggerSlots : bodySlots;
				if (slots.contains(newPart.owner))
					continue;
				uint32 slot = (uint32)bodies.size();
				if (freeSlots.empty())
					bodies.emplace_back();
				else
				{
					slot = freeSlots.back();
					freeSlots.pop_back();
				}
				bodies[slot] = std::make_unique<Body>();
				bodies[slot]->order = nextOrder++;
				bodies[slot]->entity = newPart.owner;
				bodies[slot]->kind = newPart.isTrigger ? BodyKind::Trigger : BodyKind::Static;
				bodies[slot]->isDirty = true;
				slots.emplace(newPart.owner, slot);
				dirtySlots.push_back(slot);
				// It was made during this update, so no TransformSystem has seen it yet.
				ECS::Entity root = newPart.owner;
				while (!level.GetParent(root).IsNull())
					root = level.GetParent(root);
				if (updatedRoots.insert(root).second)
					TransformSystem::UpdateSubtree(registry, root);
			}
			updatedRoots.clear();

			for (uint32 slot : dirtySlots)
			{
				bodies[slot]->parts.clear();
				bodies[slot]->attachedTo = ECS::NullEntity;
			}
			registry.Each<ColliderComponent>([&](ECS::Entity entity, ColliderComponent& collider)
				{
					const ECS::Entity rigidBody = FindRigidBody(registry, entity);
					const ECS::Entity owner = collider.isTrigger || rigidBody.IsNull() ? entity : rigidBody;
					Body* pBody = collider.isTrigger ? FindAny(owner) : Find(owner);
					if (collider.isTrigger)
						pBody = bodies[triggerSlots.at(owner)].get();
					if (!pBody->isDirty)
						return;
					pBody->parts.push_back(MakePart(*pBody, entity, collider));
					if (collider.isTrigger)
						pBody->attachedTo = rigidBody;
				});

			for (uint32 slot : dirtySlots)
			{
				Body& body = *bodies[slot];
				body.isDirty = false;
				std::sort(body.parts.begin(), body.parts.end(), [&](const Part& a, const Part& b) { return isBefore(a.entity, b.entity); });
				if (!body.IsTrigger())
				{
					const RigidBodyComponent* pRigidBody = registry.TryGet<RigidBodyComponent>(body.entity);
					body.kind = !pRigidBody ? BodyKind::Static : pRigidBody->motion == RigidBodyMotion::Dynamic ? BodyKind::Dynamic : BodyKind::Kinematic;
					body.rigidBody = pRigidBody ? *pRigidBody : RigidBodyComponent();
					body.isNested = pRigidBody && IsInsideRigidBody(body.entity);
				}
				WakeAround(body);
				DestroyJoltBody(body);
				CreateJoltBody(body, slot);
				WakeAround(body);
			}
			if (dirtySlots.size() >= s_ManyBodies)
				system.OptimizeBroadPhase();
		}

		bool IsInsideRigidBody(ECS::Entity entity) const
		{
			return !FindRigidBody(level.GetRegistry(), level.GetParent(entity)).IsNull();
		}

		// Moves the bodies whose entities were moved, and gives them the velocities that were set.
		void SyncMotion(float deltaTime)
		{
			JPH::BodyInterface& joltBodies = system.GetBodyInterfaceNoLock();
			if (gravity != level.GetSettings().gravity)
			{
				gravity = level.GetSettings().gravity;
				system.SetGravity(ToJolt(gravity));
				for (std::unique_ptr<Body>& pBody : bodies)
				{
					if (pBody && pBody->kind == BodyKind::Dynamic && !pBody->id.IsInvalid())
						joltBodies.ActivateBody(pBody->id);
				}
			}

			for (std::unique_ptr<Body>& pBody : bodies)
			{
				if (!pBody || pBody->id.IsInvalid())
					continue;
				Body& body = *pBody;
				const glm::mat4& world = GetWorld(body.entity);
				const bool isMoved = !IsSame(world, body.world);
				const Pose pose = isMoved ? DecomposeTransform(world).pose : body.pose;
				if (isMoved)
					body.world = world;
				switch (body.kind)
				{
				case BodyKind::Static:
					if (!isMoved)
						break;
					WakeAround(body);
					joltBodies.SetPositionAndRotation(body.id, ToJolt(pose.position), ToJolt(pose.rotation), JPH::EActivation::DontActivate);
					body.pose = body.previousPose = pose;
					WakeAround(body);
					break;
				case BodyKind::Trigger:
					if (isMoved)
						joltBodies.SetPositionAndRotation(body.id, ToJolt(pose.position), ToJolt(pose.rotation), JPH::EActivation::Activate);
					body.pose = body.previousPose = pose;
					break;
				case BodyKind::Kinematic:
					// Also when it did not move, which stops it.
					if ((isMoved || joltBodies.IsActive(body.id)) && deltaTime > 0.f)
						joltBodies.MoveKinematic(body.id, ToJolt(pose.position), ToJolt(pose.rotation), deltaTime);
					body.previousPose = body.pose;
					body.pose = pose;
					break;
				case BodyKind::Dynamic:
				{
					body.previousPose = body.pose;
					if (isMoved)
					{
						WakeAround(body);
						joltBodies.SetPositionAndRotation(body.id, ToJolt(pose.position), ToJolt(pose.rotation), JPH::EActivation::Activate);
						body.pose = body.previousPose = pose; // It was put there, so it is not drawn on the way.
					}
					const RigidBodyComponent& rigidBody = level.GetRegistry().Get<RigidBodyComponent>(body.entity);
					body.rigidBody.interpolate = rigidBody.interpolate;
					ApplyVelocity(body, rigidBody);
					break;
				}
				}
				if (body.kind == BodyKind::Kinematic)
					body.rigidBody.interpolate = level.GetRegistry().Get<RigidBodyComponent>(body.entity).interpolate;
			}
		}

		// Writes where the dynamic bodies are to their entities.
		void WriteBack()
		{
			ECS::Registry& registry = level.GetRegistry();
			struct Moved { Body* pBody; uint32 depth; };
			std::vector<Moved> moved;
			for (std::unique_ptr<Body>& pBody : bodies)
			{
				if (!pBody || pBody->kind != BodyKind::Dynamic || pBody->id.IsInvalid())
					continue;
				uint32 depth = 0;
				if (pBody->isNested) // The body it is inside may have moved, and this one with it.
				{
					for (ECS::Entity parent = level.GetParent(pBody->entity); !parent.IsNull(); parent = level.GetParent(parent))
						++depth;
				}
				else if (!system.GetBodyInterfaceNoLock().IsActive(pBody->id) && pBody->rigidBody.linearVelocity == glm::vec3(0.f) && pBody->rigidBody.angularVelocity == glm::vec3(0.f))
					continue;
				moved.push_back({ pBody.get(), depth });
			}
			// Parents first: a child is relative to where its parent is now.
			std::stable_sort(moved.begin(), moved.end(), [](const Moved& a, const Moved& b) { return a.depth < b.depth; });

			for (const Moved& entry : moved)
			{
				Body& body = *entry.pBody;
				JPH::RVec3 position;
				JPH::Quat rotation;
				system.GetBodyInterfaceNoLock().GetPositionAndRotation(body.id, position, rotation);
				body.pose = { FromJolt(position), FromJolt(rotation) };
				ReadVelocity(body, registry.Get<RigidBodyComponent>(body.entity));

				TransformComponent* pTransform = registry.TryGet<TransformComponent>(body.entity);
				if (!pTransform)
					continue;
				Pose local = body.pose;
				if (const ECS::Entity parent = level.GetParent(body.entity); !parent.IsNull())
				{
					const glm::mat4 parentWorld = TransformSystem::GetParentMatrix(registry, body.entity);
					local.position = glm::vec3(glm::inverse(parentWorld) * glm::vec4(body.pose.position, 1.f));
					const TransformParts parts = DecomposeTransform(parentWorld);
					local.rotation = glm::conjugate(parts.pose.rotation) * body.pose.rotation;
				}
				if (!std::isfinite(local.position.x + local.position.y + local.position.z))
					continue; // The parent has a scale of 0.
				pTransform->position = local.position;
				pTransform->rotation = GetEulerAngles(glm::mat3_cast(local.rotation), pTransform->rotation);
				TransformSystem::UpdateSubtree(registry, body.entity);
				body.world = GetWorld(body.entity);
			}
		}

		// -------------------------------------------------- Contacts --------------------------------------------------
		void Combine(const Body& a, const Body& b, uint32 partA, uint32 partB, JPH::ContactSettings& settings) const
		{
			const ColliderComponent& first = a.parts[partA].collider;
			const ColliderComponent& second = b.parts[partB].collider;
			settings.mCombinedFriction = std::sqrt(std::max(first.friction, 0.f) * std::max(second.friction, 0.f));
			settings.mCombinedRestitution = std::clamp(std::max(first.bounciness, second.bounciness), 0.f, 1.f);
		}

		// Called from several threads. Nothing changes 'bodies' meanwhile.
		void OnContact(const JPH::Body& joltA, const JPH::Body& joltB, const JPH::ContactManifold& manifold, JPH::ContactSettings& settings)
		{
			const uint32 slotA = (uint32)joltA.GetUserData(), slotB = (uint32)joltB.GetUserData();
			const Body& a = *bodies[slotA];
			const Body& b = *bodies[slotB];
			if ((a.IsTrigger() && a.attachedTo == b.entity) || (b.IsTrigger() && b.attachedTo == a.entity))
				return;
			const uint32 partA = GetPartIndex(joltA.GetShape(), manifold.mSubShapeID1);
			const uint32 partB = GetPartIndex(joltB.GetShape(), manifold.mSubShapeID2);
			Combine(a, b, partA, partB, settings);

			const JPH::RVec3 point = manifold.GetWorldSpaceContactPointOn1(0);
			const glm::vec3 normal = FromJolt(manifold.mWorldSpaceNormal);
			const float speed = std::max(glm::dot(FromJolt(joltA.GetPointVelocity(point) - joltB.GetPointVelocity(point)), normal), 0.f);
			std::lock_guard lock(contactMutex);
			if (a.order < b.order)
				contacts.push_back({ slotA, slotB, a.order, b.order, partA, partB, FromJolt(point), normal, speed });
			else
				contacts.push_back({ slotB, slotA, b.order, a.order, partB, partA, FromJolt(point), -normal, speed });
		}
		virtual void OnContactAdded(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& manifold, JPH::ContactSettings& settings) override
		{
			OnContact(a, b, manifold, settings);
		}
		virtual void OnContactPersisted(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& manifold, JPH::ContactSettings& settings) override
		{
			OnContact(a, b, manifold, settings);
		}

		bool IsAwake(const Body* pBody) const
		{
			return pBody && !pBody->id.IsInvalid() && system.GetBodyInterfaceNoLock().IsActive(pBody->id);
		}

		void CollectEvents(std::vector<CollisionEvent>& events)
		{
			// The threads add the contacts in any order, but those of one pair in the same order every time.
			std::stable_sort(contacts.begin(), contacts.end(), [](const Contact& a, const Contact& b)
				{ return std::tie(a.orderA, a.orderB) < std::tie(b.orderA, b.orderB); });
			for (const Contact& contact : contacts)
			{
				const auto [it, isNew] = touches.try_emplace({ contact.orderA, contact.orderB });
				Touch& touch = it->second;
				touch.step = step;
				if (!isNew)
					continue;
				const Body& a = *bodies[contact.slotA];
				const Body& b = *bodies[contact.slotB];
				touch.slotA = contact.slotA;
				touch.slotB = contact.slotB;
				touch.event = { CollisionEvent::Type::Enter, a.IsTrigger() || b.IsTrigger(), a.entity, b.entity,
					a.parts[contact.partA].entity, b.parts[contact.partB].entity, contact.point, contact.normal, contact.speed };
				events.push_back(touch.event);
			}
			contacts.clear();

			for (auto it = touches.begin(); it != touches.end();)
			{
				const Touch& touch = it->second;
				const Body* pA = GetIfCurrent(touch.slotA, it->first.first);
				const Body* pB = GetIfCurrent(touch.slotB, it->first.second);
				// Jolt has no contacts between bodies that are asleep. They still touch: nothing moved.
				if (touch.step == step || (pA && pB && !IsAwake(pA) && !IsAwake(pB)))
				{
					++it;
					continue;
				}
				CollisionEvent event = touch.event;
				event.type = CollisionEvent::Type::Exit;
				event.point = event.normal = glm::vec3(0.f);
				event.speed = 0.f;
				events.push_back(event);
				it = touches.erase(it);
			}
		}

		void Simulate(float deltaTime)
		{
			const JPH::EPhysicsUpdateError error = system.Update(deltaTime, 1, &tempAllocator, &jobs);
			if (error != JPH::EPhysicsUpdateError::None && !hasLoggedLimit)
			{
				hasLoggedLimit = true;
				RS_LOG_ERROR("Too many physics bodies touch at once, so some pass through each other (error {}).", (uint32)error);
			}
		}

		// ------------------------------------------------- Interpolation -------------------------------------------------
		void SetRenderMatrices(ECS::Entity entity, const glm::mat4& change, bool isRoot)
		{
			ECS::Registry& registry = level.GetRegistry();
			if (!isRoot && registry.Has<RigidBodyComponent>(entity))
				return; // Moves by itself.
			registry.GetOrAdd<RenderTransformComponent>(entity).matrix = change * GetWorld(entity);
			for (ECS::Entity child : level.GetChildren(entity))
				SetRenderMatrices(child, change, false);
		}

		Level& level;
		BroadPhaseLayers broadPhaseLayers;
		BroadPhaseFilter broadPhaseFilter;
		PairFilter pairFilter;
		uint32 layersVersion = 0;
		glm::vec3 gravity = glm::vec3(0.f);
		JPH::TempAllocatorImplWithMallocFallback tempAllocator;
		JoltJobSystem jobs;
		ShapeCache shapes;
		JPH::PhysicsSystem system;

		std::vector<std::unique_ptr<Body>> bodies;		// By slot. Null: free.
		std::vector<uint32> freeSlots;
		std::unordered_map<ECS::Entity, uint32> bodySlots;
		std::unordered_map<ECS::Entity, uint32> triggerSlots;
		std::unordered_set<ECS::Entity> updatedRoots;
		uint64 nextOrder = 0;
		bool hasLoggedLimit = false;

		std::mutex contactMutex;
		std::vector<Contact> contacts;
		std::map<std::pair<uint64, uint64>, Touch> touches;	// By the bodies' order.
		uint64 step = 0;
	};

	namespace
	{
		class QueryLayerFilter final : public JPH::ObjectLayerFilter
		{
		public:
			explicit QueryLayerFilter(const PhysicsFilter& filter) : m_Filter(filter) {}
			virtual bool ShouldCollide(JPH::ObjectLayer layer) const override
			{
				return (m_Filter.layers & (1u << GetLayer(layer))) && (m_Filter.triggers || GetKind(layer) != BodyKind::Trigger);
			}
		private:
			const PhysicsFilter& m_Filter;
		};

		class QueryBodyFilter final : public JPH::BodyFilter
		{
		public:
			QueryBodyFilter(const std::vector<std::unique_ptr<Body>>& bodies, const PhysicsFilter& filter)
				: m_Bodies(bodies), m_Ignore(filter.ignore), m_StaticOnly(filter.staticOnly) {}
			virtual bool ShouldCollideLocked(const JPH::Body& body) const override
			{
				const Body& other = *m_Bodies[(size_t)body.GetUserData()];
				return (m_Ignore.IsNull() || other.entity != m_Ignore) && (!m_StaticOnly || other.kind == BodyKind::Static);
			}
		private:
			const std::vector<std::unique_ptr<Body>>& m_Bodies;
			ECS::Entity m_Ignore;
			bool m_StaticOnly;
		};
	}

	PhysicsWorld::PhysicsWorld(Level& level) : m_Level(level)
	{
	}

	PhysicsWorld::~PhysicsWorld() = default;

	void PhysicsWorld::Sync(float deltaTime)
	{
		if (!m_pImpl)
		{
			if (m_Level.GetRegistry().Count<ColliderComponent>() == 0)
				return;
			Init();
			m_pImpl = std::make_unique<Impl>(m_Level);
		}
		RS_PROFILE_SCOPE_G("Physics", "Sync", 0);
		m_pImpl->SyncBodies();
		m_pImpl->SyncMotion(deltaTime);
	}

	void PhysicsWorld::Step(float deltaTime)
	{
		m_Events.clear();
		if (deltaTime <= 0.f)
			return;
		Sync(deltaTime);
		if (!m_pImpl)
			return;
		++m_pImpl->step;
		{
			RS_PROFILE_SCOPE_G("Physics", "Simulate", 0);
			m_pImpl->Simulate(deltaTime);
		}
		RS_PROFILE_SCOPE_G("Physics", "Write Back", 0);
		m_pImpl->WriteBack();
		m_pImpl->CollectEvents(m_Events);
	}

	void PhysicsWorld::ClearInterpolation(Level& level)
	{
		const std::vector<ECS::Entity> entities = level.GetRegistry().GetEntitiesWith<RenderTransformComponent>();
		for (ECS::Entity entity : entities)
			level.GetRegistry().Remove<RenderTransformComponent>(entity);
	}

	void PhysicsWorld::Interpolate(float fraction)
	{
		ClearInterpolation(m_Level);
		if (!m_pImpl || fraction >= 1.f)
			return;
		RS_PROFILE_SCOPE_G("Physics", "Interpolate", 0);
		for (const std::unique_ptr<Body>& pBody : m_pImpl->bodies)
		{
			if (!pBody || !DoesMove(pBody->kind) || !pBody->rigidBody.interpolate || !m_Level.IsValid(pBody->entity))
				continue;
			// The entity can be elsewhere by now: the game has moved a kinematic body on.
			const Pose real = pBody->world == m_pImpl->GetWorld(pBody->entity) ? pBody->pose : DecomposeTransform(m_pImpl->GetWorld(pBody->entity)).pose;
			const Pose drawn = Pose::Interpolate(pBody->previousPose, pBody->pose, fraction);
			if (glm::distance(real.position, drawn.position) < 1e-6f && std::abs(glm::dot(real.rotation, drawn.rotation)) > 1.f - 1e-7f)
				continue;
			m_pImpl->SetRenderMatrices(pBody->entity, (drawn * real.GetInverse()).GetMatrix(), true);
		}
	}

	bool PhysicsWorld::AreTouching(ECS::Entity a, ECS::Entity b) const
	{
		const std::vector<ECS::Entity> touching = GetTouching(a);
		return std::find(touching.begin(), touching.end(), b) != touching.end();
	}

	std::vector<ECS::Entity> PhysicsWorld::GetTouching(ECS::Entity body) const
	{
		std::vector<ECS::Entity> touching;
		if (!m_pImpl)
			return touching;
		for (const auto& [key, touch] : m_pImpl->touches)
		{
			if (touch.event.Has(body))
				touching.push_back(touch.event.GetOther(body));
		}
		return touching;
	}

	std::vector<RaycastHit> PhysicsWorld::RaycastAll(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, const PhysicsFilter& filter) const
	{
		std::vector<RaycastHit> hits;
		const float length = glm::length(direction);
		if (!m_pImpl || length <= 0.f || maxDistance <= 0.f)
			return hits;
		const JPH::RRayCast ray(ToJolt(origin), ToJolt(direction / length * maxDistance));
		JPH::RayCastSettings settings;
		settings.mTreatConvexAsSolid = false;
		JPH::ClosestHitPerBodyCollisionCollector<JPH::CastRayCollector> collector;
		m_pImpl->system.GetNarrowPhaseQueryNoLock().CastRay(ray, settings, collector, {}, QueryLayerFilter(filter), QueryBodyFilter(m_pImpl->bodies, filter));
		collector.Sort();
		for (const JPH::RayCastResult& result : collector.mHits)
		{
			const JPH::BodyLockRead lock(m_pImpl->system.GetBodyLockInterfaceNoLock(), result.mBodyID);
			if (!lock.Succeeded())
				continue;
			const JPH::Body& joltBody = lock.GetBody();
			const Body& body = *m_pImpl->bodies[(size_t)joltBody.GetUserData()];
			const JPH::RVec3 point = ray.GetPointOnRay(result.mFraction);
			hits.push_back({ body.entity, body.parts[GetPartIndex(joltBody.GetShape(), result.mSubShapeID2)].entity, FromJolt(point),
				FromJolt(joltBody.GetWorldSpaceSurfaceNormal(result.mSubShapeID2, point)), result.mFraction * maxDistance });
		}
		return hits;
	}

	std::optional<RaycastHit> PhysicsWorld::Raycast(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, const PhysicsFilter& filter) const
	{
		const std::vector<RaycastHit> hits = RaycastAll(origin, direction, maxDistance, filter);
		return hits.empty() ? std::nullopt : std::optional(hits[0]);
	}

	namespace
	{
		std::vector<ECS::Entity> Overlap(const JPH::PhysicsSystem& system, const std::vector<std::unique_ptr<Body>>& bodies, const JPH::Shape& shape,
			const Pose& pose, const PhysicsFilter& filter)
		{
			JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
			system.GetNarrowPhaseQueryNoLock().CollideShape(&shape, JPH::Vec3::sReplicate(1.f), JPH::RMat44::sRotationTranslation(ToJolt(pose.rotation), ToJolt(pose.position)),
				JPH::CollideShapeSettings(), ToJolt(pose.position), collector, {}, QueryLayerFilter(filter), QueryBodyFilter(bodies, filter));
			std::map<uint64, ECS::Entity> found; // In order, each once.
			for (const JPH::CollideShapeResult& result : collector.mHits)
			{
				const Body& body = *bodies[(size_t)system.GetBodyInterfaceNoLock().GetUserData(result.mBodyID2)];
				found.emplace(body.order, body.entity);
			}
			std::vector<ECS::Entity> entities;
			for (const auto& [order, entity] : found)
			{
				if (std::find(entities.begin(), entities.end(), entity) == entities.end()) // A body and a trigger can be on one entity.
					entities.push_back(entity);
			}
			return entities;
		}
	}

	std::vector<ECS::Entity> PhysicsWorld::OverlapSphere(const glm::vec3& center, float radius, const PhysicsFilter& filter) const
	{
		if (!m_pImpl || radius <= 0.f)
			return {};
		JPH::SphereShape shape(radius);
		shape.SetEmbedded();
		return Overlap(m_pImpl->system, m_pImpl->bodies, shape, { center }, filter);
	}

	std::vector<ECS::Entity> PhysicsWorld::OverlapBox(const glm::vec3& center, const glm::vec3& size, const glm::quat& rotation, const PhysicsFilter& filter) const
	{
		if (!m_pImpl)
			return {};
		JPH::BoxShape shape(ToJolt(glm::max(glm::abs(size) * 0.5f, glm::vec3(1e-4f))), 0.f);
		shape.SetEmbedded();
		return Overlap(m_pImpl->system, m_pImpl->bodies, shape, { center, rotation }, filter);
	}

	CharacterMove PhysicsWorld::MoveCharacter(const CharacterShape& shape, const glm::vec3& position, const glm::vec3& velocity, float deltaTime,
		const PhysicsFilter& filter) const
	{
		CharacterMove move{ position + velocity * deltaTime, velocity };
		if (!m_pImpl || deltaTime <= 0.f)
			return move;

		const float radius = std::max(shape.radius, 0.01f);
		const float halfHeight = std::max(shape.height * 0.5f, radius + 0.001f);
		JPH::CharacterVirtualSettings settings;
		settings.mShape = new JPH::RotatedTranslatedShape(JPH::Vec3(0.f, halfHeight, 0.f), JPH::Quat::sIdentity(), new JPH::CapsuleShape(halfHeight - radius, radius));
		settings.mMaxSlopeAngle = glm::radians(std::clamp(shape.maxSlope, 0.f, 89.f));
		settings.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -radius); // Only what its lower end touches carries it.
		settings.mMaxStrength = 0.f; // It pushes nothing.

		const QueryLayerFilter layers(filter);
		const QueryBodyFilter bodies(m_pImpl->bodies, filter);
		JPH::PhysicsSystem& system = m_pImpl->system;
		JPH::TempAllocator& allocator = m_pImpl->tempAllocator;
		const JPH::Ref<JPH::CharacterVirtual> pCharacter = new JPH::CharacterVirtual(&settings, ToJolt(position), JPH::Quat::sIdentity(), 0, &system);
		// It keeps nothing between two moves, so it has to see first what it touches.
		pCharacter->SetLinearVelocity(ToJolt(velocity));
		pCharacter->RefreshContacts({}, layers, bodies, {}, allocator);

		JPH::CharacterVirtual::ExtendedUpdateSettings update;
		update.mStickToFloorStepDown = velocity.y > 0.f ? JPH::Vec3::sZero() : JPH::Vec3(0.f, -shape.stepHeight, 0.f); // Else it could not jump.
		update.mWalkStairsStepUp = JPH::Vec3(0.f, shape.stepHeight, 0.f);
		pCharacter->ExtendedUpdate(deltaTime, ToJolt(m_pImpl->gravity), update, {}, layers, bodies, {}, allocator);

		move.position = FromJolt(pCharacter->GetPosition());
		move.velocity = FromJolt(pCharacter->GetLinearVelocity());
		move.isGrounded = pCharacter->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
		if (pCharacter->GetGroundState() != JPH::CharacterBase::EGroundState::InAir)
		{
			move.groundNormal = FromJolt(pCharacter->GetGroundNormal());
			const JPH::BodyID ground = pCharacter->GetGroundBodyID();
			if (!ground.IsInvalid())
				move.ground = m_pImpl->bodies[(size_t)system.GetBodyInterfaceNoLock().GetUserData(ground)]->entity;
		}
		return move;
	}

	bool PhysicsWorld::AddForce(ECS::Entity body, const glm::vec3& force)
	{
		return m_pImpl && m_pImpl->ChangeVelocity(body, [&](JPH::BodyInterface& bodies, JPH::BodyID id) { bodies.AddForce(id, ToJolt(force)); });
	}

	bool PhysicsWorld::AddTorque(ECS::Entity body, const glm::vec3& torque)
	{
		return m_pImpl && m_pImpl->ChangeVelocity(body, [&](JPH::BodyInterface& bodies, JPH::BodyID id) { bodies.AddTorque(id, ToJolt(torque)); });
	}

	bool PhysicsWorld::AddImpulse(ECS::Entity body, const glm::vec3& impulse)
	{
		return m_pImpl && m_pImpl->ChangeVelocity(body, [&](JPH::BodyInterface& bodies, JPH::BodyID id) { bodies.AddImpulse(id, ToJolt(impulse)); });
	}

	bool PhysicsWorld::AddImpulseAt(ECS::Entity body, const glm::vec3& impulse, const glm::vec3& point)
	{
		return m_pImpl && m_pImpl->ChangeVelocity(body, [&](JPH::BodyInterface& bodies, JPH::BodyID id) { bodies.AddImpulse(id, ToJolt(impulse), ToJolt(point)); });
	}

	bool PhysicsWorld::AddAngularImpulse(ECS::Entity body, const glm::vec3& impulse)
	{
		return m_pImpl && m_pImpl->ChangeVelocity(body, [&](JPH::BodyInterface& bodies, JPH::BodyID id) { bodies.AddAngularImpulse(id, ToJolt(impulse)); });
	}

	bool PhysicsWorld::IsAsleep(ECS::Entity body) const
	{
		const Body* pBody = m_pImpl ? m_pImpl->FindDynamic(body) : nullptr;
		return pBody && !m_pImpl->IsAwake(pBody);
	}

	PhysicsWorld::Stats PhysicsWorld::GetStats() const
	{
		Stats stats;
		if (!m_pImpl)
			return stats;
		for (const std::unique_ptr<Body>& pBody : m_pImpl->bodies)
		{
			if (!pBody || pBody->id.IsInvalid())
				continue;
			++stats.bodies;
			stats.triggers += pBody->IsTrigger();
			stats.dynamicBodies += pBody->kind == BodyKind::Dynamic;
			stats.awakeBodies += pBody->kind == BodyKind::Dynamic && m_pImpl->IsAwake(pBody.get());
		}
		stats.touchingPairs = (uint32)m_pImpl->touches.size();
		return stats;
	}
}
