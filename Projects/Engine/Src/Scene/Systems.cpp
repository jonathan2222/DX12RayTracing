#include "PreCompiled.h"
#include "Scene/Systems.h"

#include "Scene/Components.h"

namespace RS
{
	namespace
	{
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
					UpdateRecursive(registry, child, world);
					pHierarchy = registry.TryGet<HierarchyComponent>(entity);
				}
			}
		}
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

		for (ECS::Entity root : roots)
			UpdateRecursive(registry, root, glm::mat4(1.f));
	}

	void TransformSystem::UpdateSubtree(ECS::Registry& registry, ECS::Entity entity)
	{
		if (!registry.IsValid(entity))
			return;

		glm::mat4 parentWorld(1.f);
		if (const HierarchyComponent* pHierarchy = registry.TryGet<HierarchyComponent>(entity))
		{
			if (const WorldTransformComponent* pParentWorld = registry.TryGet<WorldTransformComponent>(pHierarchy->parent))
				parentWorld = pParentWorld->matrix;
		}
		UpdateRecursive(registry, entity, parentWorld);
	}
}
