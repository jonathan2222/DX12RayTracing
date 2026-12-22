#pragma once

// For Src/Physics only. The defines that Jolt is compiled with are in Externals/JoltPhysics.lua.
#include <Jolt/Jolt.h> // Before the other headers of Jolt.

#include <Jolt/Physics/Collision/Shape/Shape.h>

#include "Maths/GLMDefines.h"
#include "Scene/Components.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <string>
#include <unordered_map>

namespace RS::JoltCommon
{
	// Once per process, before anything else of Jolt is used.
	void Init();

	inline JPH::Vec3 ToJolt(const glm::vec3& v) { return JPH::Vec3(v.x, v.y, v.z); }
	inline JPH::Quat ToJolt(const glm::quat& q) { return JPH::Quat(q.x, q.y, q.z, q.w); }
	inline glm::vec3 FromJolt(JPH::Vec3Arg v) { return glm::vec3(v.GetX(), v.GetY(), v.GetZ()); }
	inline glm::quat FromJolt(JPH::QuatArg q) { return glm::quat(q.GetW(), q.GetX(), q.GetY(), q.GetZ()); }

	// Shapes made from meshes, without scale, so colliders with the same mesh share one.
	class ShapeCache
	{
	public:
		// Null, and logged once, if the mesh cannot be loaded or has no such shape.
		JPH::RefConst<JPH::Shape> GetConvexHull(const std::string& mesh);
		JPH::RefConst<JPH::Shape> GetMesh(const std::string& mesh);

	private:
		std::unordered_map<std::string, JPH::RefConst<JPH::Shape>> m_Hulls;
		std::unordered_map<std::string, JPH::RefConst<JPH::Shape>> m_Meshes;
	};

	// The shape of a collider, around its center (ColliderComponent::offset is not in it). 'mesh' is ColliderMeshes::GetName.
	// A shape that cannot be made, such as the hull of a flat mesh, becomes a box. 'canMove': a mesh becomes its hull.
	JPH::RefConst<JPH::Shape> MakeShape(const ColliderComponent& collider, const std::string& mesh, const glm::vec3& scale, bool canMove, ShapeCache& cache);
}
