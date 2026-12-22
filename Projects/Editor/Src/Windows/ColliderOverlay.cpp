#include "PreCompiled.h"
#include "ColliderOverlay.h"

#include "Physics/ColliderGeometry.h"
#include "Physics/PhysicsSystem.h"
#include "Scene/Level.h"
#include "Scene/Systems.h"

using namespace RS;

namespace
{
	ImU32 GetColor(Level& level, ECS::Entity rigidBody, bool isTrigger)
	{
		if (isTrigger)
			return IM_COL32(255, 230, 90, 220);
		if (rigidBody.IsNull())
			return IM_COL32(100, 220, 120, 220);
		if (level.GetRegistry().Get<RigidBodyComponent>(rigidBody).motion == RigidBodyMotion::Kinematic)
			return IM_COL32(205, 130, 255, 220);
		if (level.IsPlaying() && PhysicsSystem::GetWorld(level).IsAsleep(rigidBody))
			return IM_COL32(130, 145, 170, 220);
		return IM_COL32(80, 175, 255, 220);
	}
}

const char* RSE::ColliderColorsText = "Green: does not move. Blue: moved by physics, gray while at rest.\nPurple: kinematic, moved by the game. Yellow: trigger.";

void RSE::WorldOverlay::DrawLine(const glm::vec3& a, const glm::vec3& b, ImU32 color, float thickness) const
{
	// Cut the line where it crosses w = minW, in front of the near plane, so no point is projected from behind the
	// camera.
	const float minW = 0.05f;
	glm::vec4 clipA = viewProjection * glm::vec4(a, 1.f);
	glm::vec4 clipB = viewProjection * glm::vec4(b, 1.f);
	if (clipA.w < minW && clipB.w < minW)
		return;
	if (clipA.w < minW)
		clipA = glm::mix(clipA, clipB, (minW - clipA.w) / (clipB.w - clipA.w));
	else if (clipB.w < minW)
		clipB = glm::mix(clipB, clipA, (minW - clipB.w) / (clipA.w - clipB.w));

	const auto toScreen = [&](const glm::vec4& clip)
		{
			const glm::vec2 ndc = glm::vec2(clip) / clip.w;
			return ImVec2(min.x + (ndc.x * 0.5f + 0.5f) * size.x, min.y + (0.5f - ndc.y * 0.5f) * size.y);
		};
	pDrawList->AddLine(toScreen(clipA), toScreen(clipB), color, thickness);
}

void RSE::DrawCollider(const WorldOverlay& overlay, Level& level, ECS::Entity entity, float thickness)
{
	const ECS::Registry& registry = level.GetRegistry();
	const ColliderComponent* pCollider = registry.TryGet<ColliderComponent>(entity);
	if (!pCollider)
		return;
	const ECS::Entity rigidBody = FindRigidBody(registry, entity);
	static std::vector<glm::vec3> s_Lines;
	s_Lines.clear();
	AppendColliderLines(registry, entity, GetRenderMatrix(registry, entity), pCollider->isTrigger || !rigidBody.IsNull(), s_Lines);
	const ImU32 color = GetColor(level, rigidBody, pCollider->isTrigger);
	for (size_t i = 0; i + 1 < s_Lines.size(); i += 2)
		overlay.DrawLine(s_Lines[i], s_Lines[i + 1], color, thickness);
}

void RSE::DrawColliders(const WorldOverlay& overlay, Level& level)
{
	const std::vector<ECS::Entity>& entities = level.GetRegistry().GetEntitiesWith<ColliderComponent>();
	for (size_t i = 0; i < entities.size(); ++i)
		DrawCollider(overlay, level, entities[i]);
}
