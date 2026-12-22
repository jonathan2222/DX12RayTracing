#include "PreCompiled.h"
#include "Physics/JoltCommon.h"

#include "Physics/ColliderGeometry.h"
#include "Render/MeshAsset.h"

#include <Jolt/Core/Factory.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/RegisterTypes.h>

#include <cstdarg>
#include <mutex>

namespace RS::JoltCommon
{
	namespace
	{
		constexpr float s_MinHalfSize = 0.0005f;

		void Trace(const char* format, ...)
		{
			char text[1024];
			va_list args;
			va_start(args, format);
			vsnprintf(text, sizeof(text), format, args);
			va_end(args);
			RS_LOG_WARNING("Jolt: {}", text);
		}

#ifdef JPH_ENABLE_ASSERTS
		bool OnAssertFailed(const char* expression, const char* message, const char* file, JPH::uint line)
		{
			RS_LOG_ERROR("Jolt: {} {} ({}:{})", expression, message ? message : "", file, line);
			return IsDebuggerPresent();
		}
#endif

		// The box shape and its rounding: Jolt needs the rounding to fit in.
		JPH::RefConst<JPH::Shape> MakeBox(const glm::vec3& size)
		{
			const glm::vec3 half = glm::max(glm::abs(size) * 0.5f, glm::vec3(s_MinHalfSize));
			const float smallest = std::min({ half.x, half.y, half.z });
			return new JPH::BoxShape(ToJolt(half), std::min(JPH::cDefaultConvexRadius, smallest * 0.5f));
		}

		template<typename Settings>
		JPH::RefConst<JPH::Shape> Create(const Settings& settings, const std::string& mesh, const char* what)
		{
			const JPH::Shape::ShapeResult result = settings.Create();
			if (result.IsValid())
				return result.Get();
			RS_LOG_WARNING("The {} of the mesh '{}' cannot be made, so a box is used for its colliders: {}", what, mesh, result.GetError().c_str());
			return nullptr;
		}
	}

	void Init()
	{
		static std::once_flag s_Once;
		std::call_once(s_Once, []()
			{
				JPH::RegisterDefaultAllocator();
				JPH::Trace = Trace;
				JPH_IF_ENABLE_ASSERTS(JPH::AssertFailed = OnAssertFailed;)
				static JPH::Factory s_Factory;
				JPH::Factory::sInstance = &s_Factory;
				JPH::RegisterTypes();
			});
	}

	JPH::RefConst<JPH::Shape> ShapeCache::GetConvexHull(const std::string& name)
	{
		const auto it = m_Hulls.find(name);
		if (it != m_Hulls.end())
			return it->second;
		JPH::RefConst<JPH::Shape> pShape;
		if (const std::shared_ptr<const MeshAsset> pMesh = ColliderMeshes::Get(name))
		{
			JPH::Array<JPH::Vec3> points;
			points.reserve(pMesh->positions.size());
			for (const glm::vec3& position : pMesh->positions)
				points.push_back(ToJolt(position));
			const glm::vec3 size = pMesh->boundsMax - pMesh->boundsMin;
			JPH::ConvexHullShapeSettings settings(points, std::min(JPH::cDefaultConvexRadius, std::min({ size.x, size.y, size.z }) * 0.1f));
			// The default is in meters, and scale is applied after.
			settings.mHullTolerance = std::min(settings.mHullTolerance, std::max({ size.x, size.y, size.z }) * 1e-3f);
			pShape = Create(settings, name, "convex hull");
		}
		return m_Hulls[name] = pShape;
	}

	JPH::RefConst<JPH::Shape> ShapeCache::GetMesh(const std::string& name)
	{
		const auto it = m_Meshes.find(name);
		if (it != m_Meshes.end())
			return it->second;
		JPH::RefConst<JPH::Shape> pShape;
		if (const std::shared_ptr<const MeshAsset> pMesh = ColliderMeshes::Get(name))
		{
			JPH::VertexList vertices;
			vertices.reserve(pMesh->positions.size());
			for (const glm::vec3& position : pMesh->positions)
				vertices.push_back(JPH::Float3(position.x, position.y, position.z));
			JPH::IndexedTriangleList triangles;
			triangles.reserve(pMesh->indices.size() / 3);
			for (size_t i = 0; i + 2 < pMesh->indices.size(); i += 3)
				triangles.push_back(JPH::IndexedTriangle(pMesh->indices[i], pMesh->indices[i + 1], pMesh->indices[i + 2], 0));
			pShape = Create(JPH::MeshShapeSettings(std::move(vertices), std::move(triangles)), name, "mesh shape");
		}
		return m_Meshes[name] = pShape;
	}

	JPH::RefConst<JPH::Shape> MakeShape(const ColliderComponent& collider, const std::string& mesh, const glm::vec3& scale, bool canMove, ShapeCache& cache)
	{
		const glm::vec3 size = glm::abs(scale);
		switch (collider.shape)
		{
		case ColliderShape::Box:
			return MakeBox(collider.size * size);
		case ColliderShape::Sphere:
			return new JPH::SphereShape(std::max(collider.radius * std::max({ size.x, size.y, size.z }), s_MinHalfSize));
		case ColliderShape::Capsule:
		{
			const float radius = std::max(collider.radius * std::max(size.x, size.z), s_MinHalfSize);
			const float halfHeight = collider.height * size.y * 0.5f - radius;
			if (halfHeight <= s_MinHalfSize) // Not longer than it is wide.
				return new JPH::SphereShape(radius);
			return new JPH::CapsuleShape(halfHeight, radius);
		}
		case ColliderShape::Cylinder:
		{
			const float radius = std::max(collider.radius * std::max(size.x, size.z), s_MinHalfSize);
			const float halfHeight = std::max(collider.height * size.y * 0.5f, s_MinHalfSize);
			return new JPH::CylinderShape(halfHeight, radius, std::min(JPH::cDefaultConvexRadius, std::min(radius, halfHeight) * 0.5f));
		}
		case ColliderShape::ConvexHull:
		case ColliderShape::Mesh:
			break;
		}

		const std::shared_ptr<const MeshAsset> pMesh = ColliderMeshes::Get(mesh);
		if (!pMesh)
			return MakeBox(size);
		const JPH::RefConst<JPH::Shape> pShape = collider.shape == ColliderShape::Mesh && !canMove ? cache.GetMesh(mesh) : cache.GetConvexHull(mesh);
		if (!pShape)
		{
			const glm::vec3 center = (pMesh->boundsMin + pMesh->boundsMax) * 0.5f * scale;
			return new JPH::RotatedTranslatedShape(ToJolt(center), JPH::Quat::sIdentity(), MakeBox((pMesh->boundsMax - pMesh->boundsMin) * size));
		}
		if (scale == glm::vec3(1.f))
			return pShape;
		// A scale of 0 has no volume.
		const glm::vec3 safe = glm::mix(scale, glm::vec3(1e-4f), glm::lessThan(size, glm::vec3(1e-4f)));
		return new JPH::ScaledShape(pShape, ToJolt(safe));
	}
}
