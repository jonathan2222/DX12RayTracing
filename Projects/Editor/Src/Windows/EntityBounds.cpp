#include "PreCompiled.h"
#include "EntityBounds.h"

#include "Physics/ColliderGeometry.h"
#include "Render/MeshAsset.h"
#include "Scene/Components.h"
#include "Scene/SpriteRenderer.h"

using namespace RS;

bool RSE::GetFlatBounds(const ECS::Registry& registry, ECS::Entity entity, glm::vec2& outMin, glm::vec2& outMax)
{
	const SpriteComponent* pSprite = registry.TryGet<SpriteComponent>(entity);
	const TextComponent* pText = registry.TryGet<TextComponent>(entity);
	if (registry.Has<UIElementComponent>(entity) || (!pSprite && !pText))
		return false;
	outMin = glm::vec2(FLT_MAX);
	outMax = glm::vec2(-FLT_MAX);
	if (pSprite)
	{
		outMax = glm::abs(pSprite->size) * 0.5f;
		outMin = -outMax;
	}
	if (pText)
	{
		const WorldText text = MakeWorldText(*pText);
		outMin = glm::min(outMin, text.topLeft - glm::vec2(0.f, text.layout.size.y));
		outMax = glm::max(outMax, text.topLeft + glm::vec2(text.layout.size.x, 0.f));
	}
	return true;
}

bool RSE::GetFlatCorners(const ECS::Registry& registry, ECS::Entity entity, glm::vec3 outCorners[4])
{
	const WorldTransformComponent* pWorld = registry.TryGet<WorldTransformComponent>(entity);
	glm::vec2 min, max;
	if (!pWorld || !GetFlatBounds(registry, entity, min, max))
		return false;

	const glm::vec2 corners[4] = { min, { max.x, min.y }, max, { min.x, max.y } };
	for (int i = 0; i < 4; ++i)
		outCorners[i] = glm::vec3(pWorld->matrix * glm::vec4(corners[i], 0.f, 1.f));
	return true;
}

void RSE::AddEntityBounds(const Level& level, ECS::Entity entity, Bounds& bounds, bool withChildren)
{
	const ECS::Registry& registry = level.GetRegistry();
	if (const WorldTransformComponent* pWorld = registry.TryGet<WorldTransformComponent>(entity); pWorld && !registry.Has<UIElementComponent>(entity))
	{
		bool hasVisual = false;
		glm::vec3 corners[4];
		if (GetFlatCorners(registry, entity, corners))
		{
			for (const glm::vec3& corner : corners)
				bounds.Add(corner);
			hasVisual = true;
		}

		if (const MeshComponent* pMesh = registry.TryGet<MeshComponent>(entity))
		{
			if (const std::shared_ptr<const MeshAsset> pAsset = ColliderMeshes::Get(pMesh->mesh))
			{
				for (int i = 0; i < 8; ++i)
				{
					const glm::vec3 local((i & 1) ? pAsset->boundsMax.x : pAsset->boundsMin.x, (i & 2) ? pAsset->boundsMax.y : pAsset->boundsMin.y,
						(i & 4) ? pAsset->boundsMax.z : pAsset->boundsMin.z);
					bounds.Add(glm::vec3(pWorld->matrix * glm::vec4(local, 1.f)));
				}
				hasVisual = true;
			}
		}

		if (!hasVisual)
			bounds.Add(glm::vec3(pWorld->matrix[3]));
	}

	if (withChildren)
	{
		for (ECS::Entity child : level.GetChildren(entity))
			AddEntityBounds(level, child, bounds, true);
	}
}
