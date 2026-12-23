#pragma once

#include "Render/MeshAsset.h"
#include "Scene/Level.h"

#include <cfloat>

namespace RS { struct SkeletalPoseComponent; }

namespace RSE
{
	// A world space box that grows to hold points.
	struct Bounds
	{
		glm::vec3 min = glm::vec3(FLT_MAX);
		glm::vec3 max = glm::vec3(-FLT_MAX);

		bool IsValid() const { return min.x <= max.x; }
		void Add(const glm::vec3& point) { min = glm::min(min, point); max = glm::max(max, point); }
	};

	// What the entity shows in its local XY plane: its sprite and its text. False if it has neither, or is UI.
	bool GetFlatBounds(const RS::ECS::Registry& registry, RS::ECS::Entity entity, glm::vec2& outMin, glm::vec2& outMax);
	// The four corners of that in world space.
	bool GetFlatCorners(const RS::ECS::Registry& registry, RS::ECS::Entity entity, glm::vec3 outCorners[4]);
	// The pose that the entity shows 'mesh' in. Null if it is not animated.
	const RS::SkeletalPoseComponent* GetPose(const RS::ECS::Registry& registry, RS::ECS::Entity entity, const RS::MeshAsset& mesh);
	// The box around the entity's mesh as it is seen, in the entity's space. Empty without a mesh.
	RS::Bounds GetMeshBounds(const RS::ECS::Registry& registry, RS::ECS::Entity entity);
	// The eight corners of that in world space: bit 0 of the index is X, 1 is Y and 2 is Z.
	bool GetMeshCorners(const RS::ECS::Registry& registry, RS::ECS::Entity entity, glm::vec3 outCorners[8]);
	// Adds what the entity shows to 'bounds': its sprite, its text, its mesh's bounding box, or just its position if it has
	// none. With 'withChildren', its descendants too.
	void AddEntityBounds(const RS::Level& level, RS::ECS::Entity entity, Bounds& bounds, bool withChildren);
}
