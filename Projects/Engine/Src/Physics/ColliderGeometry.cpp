#include "PreCompiled.h"
#include "Physics/ColliderGeometry.h"

#include "ECS/Registry.h"
#include "Physics/JoltCommon.h"
#include "Render/MeshAsset.h"
#include "Scene/TransformMath.h"

#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>

#include <map>

namespace RS
{
	namespace
	{
		constexpr float s_Pi = 3.14159265358979f;

		// What a transform does to a shape around the collider's center.
		struct ShapeSpace
		{
			Pose pose;
			std::vector<glm::vec3>& lines;

			void Add(const glm::vec3& a, const glm::vec3& b)
			{
				lines.push_back(pose.position + pose.rotation * a);
				lines.push_back(pose.position + pose.rotation * b);
			}

			// A part of a circle: center + cos * u + sin * v.
			void AddArc(const glm::vec3& center, const glm::vec3& u, const glm::vec3& v, float from, float to)
			{
				const int segments = std::max((int)std::ceil((to - from) / s_Pi * 16.f), 1);
				const auto at = [&](int i)
					{
						const float angle = from + (to - from) * (float)i / (float)segments;
						return center + std::cos(angle) * u + std::sin(angle) * v;
					};
				for (int i = 0; i < segments; ++i)
					Add(at(i), at(i + 1));
			}
		};

		using Edges = std::vector<glm::vec3>;	// Pairs of points.

		// Those between two triangles in one plane are left out.
		Edges MakeMeshEdges(const MeshAsset& mesh)
		{
			const auto less = [](const glm::vec3& a, const glm::vec3& b) { return std::tie(a.x, a.y, a.z) < std::tie(b.x, b.y, b.z); };
			using Edge = std::pair<glm::vec3, glm::vec3>;
			const auto edgeLess = [&](const Edge& a, const Edge& b) { return less(a.first, b.first) || (!less(b.first, a.first) && less(a.second, b.second)); };
			struct Use { glm::vec3 normal; bool isFlat; };
			std::map<Edge, Use, decltype(edgeLess)> uses(edgeLess);
			for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3)
			{
				const glm::vec3 p[3] = { mesh.positions[mesh.indices[i]], mesh.positions[mesh.indices[i + 1]], mesh.positions[mesh.indices[i + 2]] };
				const glm::vec3 cross = glm::cross(p[1] - p[0], p[2] - p[0]);
				if (glm::length(cross) <= 0.f)
					continue;
				const glm::vec3 normal = glm::normalize(cross);
				for (int k = 0; k < 3; ++k)
				{
					Edge edge{ p[k], p[(k + 1) % 3] };
					if (less(edge.second, edge.first))
						std::swap(edge.first, edge.second);
					const auto [it, isNew] = uses.try_emplace(edge, Use{ normal, false });
					if (!isNew)
						it->second.isFlat = glm::dot(it->second.normal, normal) > 0.9999f;
				}
			}
			Edges edges;
			for (const auto& [edge, use] : uses)
			{
				if (!use.isFlat)
					edges.insert(edges.end(), { edge.first, edge.second });
			}
			return edges;
		}

		Edges MakeHullEdges(const std::string& mesh)
		{
			JoltCommon::Init();
			JoltCommon::ShapeCache cache;
			const JPH::RefConst<JPH::Shape> pShape = cache.GetConvexHull(mesh);
			Edges edges;
			if (!pShape)
				return edges;
			const JPH::ConvexHullShape* pHull = static_cast<const JPH::ConvexHullShape*>(pShape.GetPtr());
			const glm::vec3 center = JoltCommon::FromJolt(pHull->GetCenterOfMass());
			std::vector<JPH::uint> face;
			for (JPH::uint i = 0; i < pHull->GetNumFaces(); ++i)
			{
				face.resize(pHull->GetNumVerticesInFace(i));
				pHull->GetFaceVertices(i, (JPH::uint)face.size(), face.data());
				for (size_t k = 0; k < face.size(); ++k)
				{
					const JPH::uint a = face[k], b = face[(k + 1) % face.size()];
					if (a < b) // The face on the other side has it the other way around.
						edges.insert(edges.end(), { center + JoltCommon::FromJolt(pHull->GetPoint(a)), center + JoltCommon::FromJolt(pHull->GetPoint(b)) });
				}
			}
			return edges;
		}

		std::unordered_map<std::string, std::shared_ptr<const MeshAsset>> s_Meshes;
		std::unordered_map<std::string, Edges> s_MeshEdges;
		std::unordered_map<std::string, Edges> s_HullEdges;

		const Edges& GetEdges(const std::string& mesh, bool isHull)
		{
			std::unordered_map<std::string, Edges>& cache = isHull ? s_HullEdges : s_MeshEdges;
			const auto it = cache.find(mesh);
			if (it != cache.end())
				return it->second;
			const std::shared_ptr<const MeshAsset> pMesh = ColliderMeshes::Get(mesh);
			return cache[mesh] = !pMesh ? Edges() : isHull ? MakeHullEdges(mesh) : MakeMeshEdges(*pMesh);
		}

		void AddBox(ShapeSpace& space, const glm::vec3& center, const glm::vec3& half)
		{
			for (int axis = 0; axis < 3; ++axis)
			{
				const int u = (axis + 1) % 3, v = (axis + 2) % 3;
				for (int corner = 0; corner < 4; ++corner)
				{
					glm::vec3 a = half;
					a[u] = corner & 1 ? half[u] : -half[u];
					a[v] = corner & 2 ? half[v] : -half[v];
					glm::vec3 b = a;
					b[axis] = -b[axis];
					space.Add(center + a, center + b);
				}
			}
		}
	}

	std::string ColliderMeshes::GetName(const ECS::Registry& registry, ECS::Entity entity, const ColliderComponent& collider)
	{
		if (!collider.mesh.empty())
			return collider.mesh;
		const MeshComponent* pMesh = registry.TryGet<MeshComponent>(entity);
		return pMesh ? pMesh->mesh : std::string();
	}

	std::shared_ptr<const MeshAsset> ColliderMeshes::Get(const std::string& name)
	{
		if (name.empty())
			return nullptr;
		const auto it = s_Meshes.find(name);
		return it != s_Meshes.end() ? it->second : s_Meshes[name] = MeshAsset::Load(name);
	}

	void ColliderMeshes::Add(const std::string& name, std::shared_ptr<const MeshAsset> pMesh)
	{
		s_Meshes.try_emplace(name, std::move(pMesh));
	}

	bool ColliderMeshes::IsLoaded(const std::string& name)
	{
		return s_Meshes.contains(name);
	}

	void ColliderMeshes::Reload(const std::string& name)
	{
		s_Meshes.erase(name);
		s_MeshEdges.erase(name);
		s_HullEdges.erase(name);
	}

	ColliderComponent MakeDefaultCollider(const ECS::Registry& registry, ECS::Entity entity)
	{
		ColliderComponent collider;
		const MeshComponent* pMeshComponent = registry.TryGet<MeshComponent>(entity);
		if (pMeshComponent && !pMeshComponent->mesh.empty())
		{
			if (pMeshComponent->mesh == "@Sphere")
				collider.shape = ColliderShape::Sphere;
			else if (const std::shared_ptr<const MeshAsset> pMesh = ColliderMeshes::Get(pMeshComponent->mesh))
			{
				collider.size = pMesh->boundsMax - pMesh->boundsMin;
				collider.offset = (pMesh->boundsMin + pMesh->boundsMax) * 0.5f;
				// Something flat is thick below, so nothing falls through it.
				const float thickness = std::max({ collider.size.x, collider.size.y, collider.size.z }) * 0.05f;
				if (collider.size.y < thickness)
				{
					collider.offset.y = pMesh->boundsMax.y - thickness * 0.5f;
					collider.size.y = thickness;
				}
			}
		}
		else if (const SpriteComponent* pSprite = registry.TryGet<SpriteComponent>(entity))
			collider.size = glm::vec3(pSprite->size, std::min(pSprite->size.x, pSprite->size.y));
		return collider;
	}

	void AppendColliderLines(const ECS::Registry& registry, ECS::Entity entity, const glm::mat4& world, bool canMove, std::vector<glm::vec3>& lines)
	{
		const ColliderComponent* pCollider = registry.TryGet<ColliderComponent>(entity);
		if (!pCollider)
			return;
		const TransformParts parts = DecomposeTransform(world);
		const glm::vec3 scale = glm::abs(parts.scale);
		ShapeSpace space{ { glm::vec3(world * glm::vec4(pCollider->offset, 1.f)), parts.pose.rotation }, lines };

		// As JoltCommon::MakeShape.
		const glm::vec3 x(1.f, 0.f, 0.f), y(0.f, 1.f, 0.f), z(0.f, 0.f, 1.f);
		const auto addSphere = [&](float radius)
			{
				space.AddArc(glm::vec3(0.f), x * radius, y * radius, 0.f, 2.f * s_Pi);
				space.AddArc(glm::vec3(0.f), y * radius, z * radius, 0.f, 2.f * s_Pi);
				space.AddArc(glm::vec3(0.f), z * radius, x * radius, 0.f, 2.f * s_Pi);
			};
		switch (pCollider->shape)
		{
		case ColliderShape::Box:
			AddBox(space, glm::vec3(0.f), pCollider->size * scale * 0.5f);
			return;
		case ColliderShape::Sphere:
			addSphere(pCollider->radius * std::max({ scale.x, scale.y, scale.z }));
			return;
		case ColliderShape::Capsule:
		case ColliderShape::Cylinder:
		{
			const bool isCapsule = pCollider->shape == ColliderShape::Capsule;
			const float radius = pCollider->radius * std::max(scale.x, scale.z);
			const float half = pCollider->height * scale.y * 0.5f - (isCapsule ? radius : 0.f);
			if (isCapsule && half <= 0.f)
			{
				addSphere(radius);
				return;
			}
			for (const float side : { 1.f, -1.f })
			{
				const glm::vec3 center = y * half * side;
				space.AddArc(center, x * radius, z * radius, 0.f, 2.f * s_Pi);
				if (isCapsule)
				{
					space.AddArc(center, x * radius, y * radius * side, 0.f, s_Pi);
					space.AddArc(center, z * radius, y * radius * side, 0.f, s_Pi);
				}
			}
			for (const glm::vec3& side : { x, -x, z, -z })
				space.Add(side * radius + y * half, side * radius - y * half);
			return;
		}
		case ColliderShape::ConvexHull:
		case ColliderShape::Mesh:
			break;
		}

		const std::string name = ColliderMeshes::GetName(registry, entity, *pCollider);
		const std::shared_ptr<const MeshAsset> pMesh = ColliderMeshes::Get(name);
		if (!pMesh)
		{
			AddBox(space, glm::vec3(0.f), scale * 0.5f);
			return;
		}
		const Edges& edges = GetEdges(name, pCollider->shape == ColliderShape::ConvexHull || canMove);
		if (edges.empty())
			AddBox(space, (pMesh->boundsMin + pMesh->boundsMax) * 0.5f * parts.scale, (pMesh->boundsMax - pMesh->boundsMin) * scale * 0.5f);
		for (size_t i = 0; i + 1 < edges.size(); i += 2)
			space.Add(edges[i] * parts.scale, edges[i + 1] * parts.scale);
	}

	ECS::Entity FindRigidBody(const ECS::Registry& registry, ECS::Entity entity)
	{
		while (!entity.IsNull())
		{
			if (registry.Has<RigidBodyComponent>(entity))
				return entity;
			const HierarchyComponent* pHierarchy = registry.TryGet<HierarchyComponent>(entity);
			entity = pHierarchy ? pHierarchy->parent : ECS::NullEntity;
		}
		return ECS::NullEntity;
	}
}
