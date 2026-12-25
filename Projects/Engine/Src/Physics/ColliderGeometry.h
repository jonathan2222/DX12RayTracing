#pragma once

#include "Scene/Components.h"

#include <memory>

namespace RS
{
	namespace ECS { class Registry; }
	struct MeshAsset;

	// The meshes of colliders, on the CPU. Each is loaded once. Tools use them too.
	namespace ColliderMeshes
	{
		// The mesh of a convex hull or mesh collider: its own, or the one the entity shows. Empty if there is none.
		std::string GetName(const ECS::Registry& registry, ECS::Entity entity, const ColliderComponent& collider);
		// Null, and logged once, if it cannot be loaded.
		std::shared_ptr<const MeshAsset> Get(const std::string& name);
		// Reads the file again the next time.
		void Reload(const std::string& name);
		// Gives Get a mesh that was read from the file before. Does nothing if it is loaded already.
		void Add(const std::string& name, std::shared_ptr<const MeshAsset> pMesh);
		bool IsLoaded(const std::string& name);
	}

	// A collider that fits what the entity shows: its mesh or its sprite. Else a box of one unit.
	ColliderComponent MakeDefaultCollider(const ECS::Registry& registry, ECS::Entity entity);

	// The outline of an entity's collider, as pairs of points in world space, with what physics makes of the entity's scale.
	// 'world' is where the entity is (GetRenderMatrix). 'canMove': whether it is part of a moving body or a trigger.
	void AppendColliderLines(const ECS::Registry& registry, ECS::Entity entity, const glm::mat4& world, bool canMove, std::vector<glm::vec3>& lines);

	// The entity whose RigidBodyComponent the entity's collider belongs to: itself or an ancestor. Null if it is static.
	ECS::Entity FindRigidBody(const ECS::Registry& registry, ECS::Entity entity);
}
