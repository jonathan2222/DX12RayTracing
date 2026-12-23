#include "PreCompiled.h"
#include "Scene/Systems.h"

#include "Scene/AnimationSystem.h"
#include "Scene/Components.h"
#include "Scene/TransformMath.h"
#include "Core/JobSystem.h"
#include "Profiler/Profiler.h"

namespace RS
{
	namespace
	{
		// What 'child' is relative to: the parent, or one of its joints.
		glm::mat4 AttachToJoint(const ECS::Registry& registry, ECS::Entity child, ECS::Entity parent, const glm::mat4& parentWorld)
		{
			const JointAttachmentComponent* pAttachment = registry.TryGet<JointAttachmentComponent>(child);
			const SkeletalPoseComponent* pPose = pAttachment ? registry.TryGet<SkeletalPoseComponent>(parent) : nullptr;
			const glm::mat4* pJoint = pPose ? pPose->FindJoint(pAttachment->joint) : nullptr;
			return pJoint ? parentWorld * *pJoint : parentWorld;
		}

		void UpdateRecursive(ECS::Registry& registry, ECS::Entity entity, const glm::mat4& parentWorld)
		{
			glm::mat4 world = parentWorld;
			if (const TransformComponent* pTransform = registry.TryGet<TransformComponent>(entity))
				world = parentWorld * pTransform->GetLocalMatrix();
			registry.GetOrAdd<WorldTransformComponent>(entity).matrix = world;

			if (const HierarchyComponent* pHierarchy = registry.TryGet<HierarchyComponent>(entity))
			{
				// Fetch the component again after each child: adding a WorldTransformComponent to a child may move
				// components of that type, and this keeps the loop safe if other types are added here later.
				for (size_t i = 0; i < pHierarchy->children.size(); ++i)
				{
					ECS::Entity child = pHierarchy->children[i];
					UpdateRecursive(registry, child, AttachToJoint(registry, child, entity, world));
					pHierarchy = registry.TryGet<HierarchyComponent>(entity);
				}
			}
		}

		// UpdateRecursive for many subtrees at once: only reads components and writes WorldTransformComponents that
		// exist (adding one changes its pool, which other threads read). Returns false if one was missing.
		bool UpdateRecursiveNoAdd(ECS::Registry& registry, ECS::Entity entity, const glm::mat4& parentWorld)
		{
			glm::mat4 world = parentWorld;
			if (const TransformComponent* pTransform = registry.TryGet<TransformComponent>(entity))
				world = parentWorld * pTransform->GetLocalMatrix();
			WorldTransformComponent* pWorld = registry.TryGet<WorldTransformComponent>(entity);
			if (!pWorld)
				return false;
			pWorld->matrix = world;

			bool complete = true;
			if (const HierarchyComponent* pHierarchy = registry.TryGet<HierarchyComponent>(entity))
			{
				for (ECS::Entity child : pHierarchy->children)
					complete &= UpdateRecursiveNoAdd(registry, child, AttachToJoint(registry, child, entity, world));
			}
			return complete;
		}
	}

	glm::mat4 GetRenderMatrix(const ECS::Registry& registry, ECS::Entity entity)
	{
		if (const RenderTransformComponent* pRender = registry.TryGet<RenderTransformComponent>(entity))
			return pRender->matrix;
		const WorldTransformComponent* pWorld = registry.TryGet<WorldTransformComponent>(entity);
		return pWorld ? pWorld->matrix : glm::mat4(1.f);
	}

	void TransformSystem::Update(const ECS::SystemContext& context)
	{
		ECS::Registry& registry = context.registry;

		// Roots: entities with a transform and no parent.
		std::vector<ECS::Entity> roots;
		registry.Each<TransformComponent>([&](ECS::Entity entity, TransformComponent&)
			{
				const HierarchyComponent* pHierarchy = registry.TryGet<HierarchyComponent>(entity);
				if (!pHierarchy || pHierarchy->parent.IsNull())
					roots.push_back(entity);
			});

		// The subtrees are independent: they are updated in parallel. A subtree with an entity that has no world
		// transform yet (a new entity) is updated again afterwards, adding the components on this thread.
		RS_PROFILE_SCOPE_G("Scene", "Transforms", 0);
		std::atomic<bool> incomplete = false;
		JobSystem::Get()->ParallelFor((uint32)roots.size(), 256, [&](uint32 begin, uint32 end)
			{
				RS_PROFILE_SCOPE_G("Scene", "Transforms Range", 0);
				for (uint32 i = begin; i < end; ++i)
				{
					if (!UpdateRecursiveNoAdd(registry, roots[i], glm::mat4(1.f)))
						incomplete.store(true, std::memory_order_relaxed);
				}
			});
		if (incomplete.load())
		{
			for (ECS::Entity root : roots)
				UpdateRecursive(registry, root, glm::mat4(1.f));
		}
	}

	void TransformSystem::UpdateSubtree(ECS::Registry& registry, ECS::Entity entity)
	{
		if (!registry.IsValid(entity))
			return;

		UpdateRecursive(registry, entity, GetParentMatrix(registry, entity));
	}

	glm::mat4 TransformSystem::GetParentMatrix(const ECS::Registry& registry, ECS::Entity entity)
	{
		const HierarchyComponent* pHierarchy = registry.TryGet<HierarchyComponent>(entity);
		const WorldTransformComponent* pParentWorld = pHierarchy ? registry.TryGet<WorldTransformComponent>(pHierarchy->parent) : nullptr;
		return pParentWorld ? AttachToJoint(registry, entity, pHierarchy->parent, pParentWorld->matrix) : glm::mat4(1.f);
	}

	void TransformSystem::SetWorldMatrix(ECS::Registry& registry, ECS::Entity entity, const glm::mat4& world, bool setRotation, bool setScale)
	{
		TransformComponent* pTransform = registry.TryGet<TransformComponent>(entity);
		if (!pTransform)
			return;
		const HierarchyComponent* pHierarchy = registry.TryGet<HierarchyComponent>(entity);
		const bool hasParent = pHierarchy && !pHierarchy->parent.IsNull();
		const glm::mat4 local = hasParent ? glm::inverse(GetParentMatrix(registry, entity)) * world : world;

		pTransform->position = glm::vec3(local[3]);
		if (setRotation || setScale)
		{
			// Scale is the length of each axis; the sign is kept from before, since a matrix cannot tell which axes were
			// mirrored. Without 'setScale' it stays as it was, so it does not pick up rounding errors.
			glm::mat3 rotation(local);
			for (int i = 0; i < 3; ++i)
			{
				const float length = glm::length(rotation[i]);
				const float scale = pTransform->scale[i] < 0.f ? -length : length;
				if (std::abs(scale) > 1e-6f)
				{
					rotation[i] /= scale;
					if (setScale)
						pTransform->scale[i] = scale;
				}
			}
			if (setRotation)
				pTransform->rotation = GetEulerAngles(rotation, pTransform->rotation);
		}
		UpdateSubtree(registry, entity);
	}
}
