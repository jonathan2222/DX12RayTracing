#include "PreCompiled.h"
#include "BoneOverlay.h"

#include "Scene/AnimationSystem.h"
#include "Scene/Level.h"

using namespace RS;

void RSE::DrawBones(const WorldOverlay& overlay, const Level& level, ECS::Entity entity)
{
	const SkeletalPoseComponent* pPose = level.GetRegistry().TryGet<SkeletalPoseComponent>(entity);
	const WorldTransformComponent* pWorld = level.GetRegistry().TryGet<WorldTransformComponent>(entity);
	if (!pPose || !pPose->pSkeleton || !pWorld || pPose->matrices.size() != pPose->pSkeleton->joints.size())
		return;
	std::vector<glm::vec3> positions;
	positions.reserve(pPose->matrices.size());
	for (const glm::mat4& matrix : pPose->matrices)
		positions.push_back(glm::vec3(pWorld->matrix * matrix[3]));
	for (size_t i = 0; i < positions.size(); ++i)
	{
		const uint32 parent = pPose->pSkeleton->joints[i].parent;
		if (parent == Skeleton::NoJoint)
			continue;
		// Two lines, so that it is seen on bright and on dark meshes.
		overlay.DrawLine(positions[parent], positions[i], IM_COL32(0, 0, 0, 140), 3.f);
		overlay.DrawLine(positions[parent], positions[i], IM_COL32(120, 240, 255, 255), 1.5f);
	}
}
