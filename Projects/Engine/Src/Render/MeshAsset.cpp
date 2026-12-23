#include "PreCompiled.h"
#include "Render/MeshAsset.h"

#include "Loaders/openfbx/FBXLoader.h"
#include "Profiler/Profiler.h"

#include <filesystem>
#include <unordered_map>

namespace RS
{
	Bounds GetPosedBounds(const std::vector<Bounds>& jointBounds, const std::vector<glm::mat4>& jointMatrices)
	{
		RS_ASSERT(jointBounds.size() == jointMatrices.size(), "GetPosedBounds: {} joints, but {} matrices.", jointBounds.size(), jointMatrices.size());
		Bounds bounds;
		for (size_t joint = 0; joint < jointBounds.size(); ++joint)
		{
			const Bounds& box = jointBounds[joint];
			if (box.IsEmpty())
				continue; // It moves no vertices.
			const glm::mat4& m = jointMatrices[joint];
			const glm::vec3 center = glm::vec3(m * glm::vec4((box.min + box.max) * 0.5f, 1.f));
			const glm::vec3 half = (box.max - box.min) * 0.5f;
			const glm::vec3 extents = glm::abs(glm::vec3(m[0])) * half.x + glm::abs(glm::vec3(m[1])) * half.y + glm::abs(glm::vec3(m[2])) * half.z;
			bounds.Add(center - extents);
			bounds.Add(center + extents);
		}
		return bounds;
	}

	std::vector<glm::vec3> MeshAsset::GetPosedPositions(const std::vector<glm::mat4>& jointMatrices) const
	{
		RS_ASSERT(IsSkinned() && jointMatrices.size() == pSkeleton->joints.size(), "GetPosedPositions: the pose is not one of '{}'.", name);
		std::vector<glm::mat4> matrices(jointMatrices.size());
		for (size_t joint = 0; joint < matrices.size(); ++joint)
			matrices[joint] = jointMatrices[joint] * pSkeleton->joints[joint].inverseBind;
		std::vector<glm::vec3> posed(positions.size());
		for (size_t i = 0; i < positions.size(); ++i)
		{
			glm::vec3 position(0.f);
			for (uint32 k = 0; k < SkinVertex::MaxInfluences; ++k)
			{
				if (skin[i].weights[k] > 0)
					position += (float)skin[i].weights[k] / 255.f * glm::vec3(matrices[skin[i].joints[k]] * glm::vec4(positions[i], 1.f));
			}
			posed[i] = position;
		}
		return posed;
	}

	uint64 MeshAsset::GetGpuSize() const
	{
		return positions.size() * sizeof(glm::vec3) + attributes.size() * sizeof(MeshAttribute) + indices.size() * sizeof(uint32) + skin.size() * sizeof(SkinVertex);
	}

	bool MeshAsset::Finalize()
	{
		if (positions.empty() || indices.empty())
		{
			RS_LOG_ERROR("Mesh '{}' has no {}.", name, positions.empty() ? "vertices" : "indices");
			return false;
		}
		if (attributes.size() != positions.size())
		{
			RS_LOG_ERROR("Mesh '{}' has {} positions but {} attributes.", name, positions.size(), attributes.size());
			return false;
		}
		if (IsSkinned() ? skin.size() != positions.size() : !skin.empty())
		{
			RS_LOG_ERROR("Mesh '{}' has {} positions but {} skin weights, {} a skeleton.", name, positions.size(), skin.size(), IsSkinned() ? "with" : "without");
			return false;
		}
		for (const SkinVertex& vertex : skin)
		{
			for (uint8 joint : vertex.joints)
			{
				if (joint >= pSkeleton->joints.size())
				{
					RS_LOG_ERROR("Mesh '{}' has weights for the joint {}, but only {} joints.", name, joint, pSkeleton->joints.size());
					return false;
				}
			}
		}
		if (indices.size() % 3 != 0)
		{
			RS_LOG_ERROR("Mesh '{}' has {} indices, which is not a list of triangles.", name, indices.size());
			return false;
		}
		const uint32 vertexCount = GetVertexCount();
		for (uint32 index : indices)
		{
			if (index >= vertexCount)
			{
				RS_LOG_ERROR("Mesh '{}' has the index {}, but only {} vertices.", name, index, vertexCount);
				return false;
			}
		}
		if (submeshes.empty())
			submeshes.push_back({ 0, GetIndexCount(), 0 });

		boundsMin = boundsMax = positions[0];
		for (const glm::vec3& position : positions)
		{
			boundsMin = glm::min(boundsMin, position);
			boundsMax = glm::max(boundsMax, position);
		}
		jointBounds.assign(IsSkinned() ? pSkeleton->joints.size() : 0, Bounds());
		for (size_t i = 0; i < skin.size(); ++i)
		{
			for (uint32 influence = 0; influence < SkinVertex::MaxInfluences; ++influence)
			{
				const uint8 joint = skin[i].joints[influence];
				if (skin[i].weights[influence] > 0)
					jointBounds[joint].Add(glm::vec3(pSkeleton->joints[joint].inverseBind * glm::vec4(positions[i], 1.f)));
			}
		}
		ComputeTangents();
		return true;
	}

	void MeshAsset::ComputeTangents()
	{
		// Each vertex gets the average of its triangles' tangents, made perpendicular to its normal.
		std::vector<glm::vec3> tangents(positions.size(), glm::vec3(0.f));
		std::vector<glm::vec3> bitangents(positions.size(), glm::vec3(0.f));
		for (size_t i = 0; i < indices.size(); i += 3)
		{
			const uint32 triangle[3] = { indices[i], indices[i + 1], indices[i + 2] };
			const glm::vec3 edge1 = positions[triangle[1]] - positions[triangle[0]];
			const glm::vec3 edge2 = positions[triangle[2]] - positions[triangle[0]];
			const glm::vec2 uv1 = attributes[triangle[1]].uv - attributes[triangle[0]].uv;
			const glm::vec2 uv2 = attributes[triangle[2]].uv - attributes[triangle[0]].uv;
			const float area = uv1.x * uv2.y - uv2.x * uv1.y;
			if (area == 0.f)
				continue; // The texture is not spread over it.
			const float sign = area < 0.f ? -1.f : 1.f;
			for (uint32 vertex : triangle) // Larger triangles count for more.
			{
				tangents[vertex] += (edge1 * uv2.y - edge2 * uv1.y) * sign;
				bitangents[vertex] += (edge2 * uv1.x - edge1 * uv2.x) * sign;
			}
		}
		for (size_t i = 0; i < attributes.size(); ++i)
		{
			const float normalLength = glm::length(attributes[i].normal);
			const glm::vec3 normal = normalLength > 0.f ? attributes[i].normal / normalLength : glm::vec3(0.f, 1.f, 0.f);
			glm::vec3 tangent = tangents[i] - normal * glm::dot(normal, tangents[i]);
			if (glm::dot(tangent, tangent) <= 1e-12f * glm::dot(tangents[i], tangents[i]) || glm::dot(tangent, tangent) == 0.f)
				tangent = glm::cross(normal, std::abs(normal.x) < 0.9f ? glm::vec3(1.f, 0.f, 0.f) : glm::vec3(0.f, 1.f, 0.f)); // Any will do.
			tangent = glm::normalize(tangent);
			attributes[i].tangent = glm::vec4(tangent, glm::dot(glm::cross(normal, tangent), bitangents[i]) < 0.f ? -1.f : 1.f);
		}
	}

	MeshAsset MeshAsset::FromTriangles(const std::string& name, const std::vector<glm::vec3>& positions, const std::vector<MeshAttribute>& attributes,
		const std::vector<SkinVertex>& skin)
	{
		RS_ASSERT(positions.size() == attributes.size(), "MeshAsset::FromTriangles: the streams have different sizes.");
		RS_ASSERT(skin.empty() || skin.size() == positions.size(), "MeshAsset::FromTriangles: the streams have different sizes.");

		// Bitwise equal vertices are the same vertex.
		struct Key
		{
			float values[8];
			SkinVertex skin;
			bool operator==(const Key& other) const { return memcmp(this, &other, sizeof(Key)) == 0; }
		};
		static_assert(sizeof(Key) == 40, "Padding would make equal keys different.");
		struct KeyHash
		{
			size_t operator()(const Key& key) const
			{
				size_t hash = 1469598103934665603ull;
				const uint8* pBytes = (const uint8*)&key;
				for (size_t i = 0; i < sizeof(Key); ++i)
					hash = (hash ^ pBytes[i]) * 1099511628211ull;
				return hash;
			}
		};

		MeshAsset mesh;
		mesh.name = name;
		mesh.indices.reserve(positions.size());
		std::unordered_map<Key, uint32, KeyHash> unique;
		unique.reserve(positions.size());
		for (size_t i = 0; i < positions.size(); ++i)
		{
			const glm::vec3& p = positions[i];
			const MeshAttribute& a = attributes[i];
			const Key key = { { p.x, p.y, p.z, a.normal.x, a.normal.y, a.normal.z, a.uv.x, a.uv.y }, skin.empty() ? SkinVertex() : skin[i] };
			auto [it, inserted] = unique.try_emplace(key, (uint32)mesh.positions.size());
			if (inserted)
			{
				mesh.positions.push_back(p);
				mesh.attributes.push_back(a);
				if (!skin.empty())
					mesh.skin.push_back(skin[i]);
			}
			mesh.indices.push_back(it->second);
		}
		return mesh;
	}

	const std::vector<std::string>& MeshAsset::GetBuiltInNames()
	{
		static const std::vector<std::string> s_Names = { "@Cube", "@Sphere", "@Plane" };
		return s_Names;
	}

	std::optional<bool> MeshAsset::FindFile(const std::string& path)
	{
		for (const bool isInternal : { false, true })
		{
			if (std::filesystem::exists(Engine::GetDataFilePath(isInternal) + RS_MODEL_PATH + path))
				return isInternal;
		}
		RS_LOG_ERROR("Mesh file '{}' was not found in the Models folder of the application or the engine.", path);
		return std::nullopt;
	}

	std::shared_ptr<MeshAsset> MeshAsset::Load(const std::string& path)
	{
		RS_PROFILE_SCOPE_G("Assets", "Load Mesh", 0);
		auto pMesh = std::make_shared<MeshAsset>();
		if (IsBuiltIn(path))
		{
			if (path == "@Cube")			*pMesh = MakeCube();
			else if (path == "@Sphere")		*pMesh = MakeSphere();
			else if (path == "@Plane")		*pMesh = MakePlane();
			else
			{
				RS_LOG_ERROR("There is no built-in mesh '{}'. The built-in meshes are @Cube, @Sphere and @Plane.", path);
				return nullptr;
			}
		}
		else
		{
			const std::optional<bool> isInternal = FindFile(path);
			if (!isInternal)
				return nullptr;
			std::unique_ptr<Mesh> pLoaded(FBXLoader::Load(path, *isInternal));
			if (!pLoaded || pLoaded->vertices.empty())
			{
				RS_LOG_ERROR("Mesh file '{}' could not be loaded.", path);
				return nullptr;
			}
			std::vector<glm::vec3> positions(pLoaded->vertices.size());
			std::vector<MeshAttribute> attributes(pLoaded->vertices.size());
			for (size_t i = 0; i < pLoaded->vertices.size(); ++i)
			{
				const Vertex& v = pLoaded->vertices[i];
				positions[i] = { v.position.x, v.position.y, v.position.z };
				attributes[i].normal = { v.normal.x, v.normal.y, v.normal.z };
				attributes[i].uv = { v.uv.x, v.uv.y };
			}
			*pMesh = FromTriangles(path, positions, attributes, pLoaded->skin);
			pMesh->pSkeleton = pLoaded->pSkeleton;
			// An index for each vertex that was loaded, in the same order: the parts are ranges of indices.
			for (const Mesh::Part& part : pLoaded->parts)
			{
				pMesh->submeshes.push_back({ part.firstVertex, part.vertexCount, (uint32)pMesh->materialSlots.size() });
				pMesh->materialSlots.push_back(part.material);
			}
		}
		pMesh->name = path;
		if (!pMesh->Finalize())
			return nullptr;
		return pMesh;
	}

	MeshAsset MeshAsset::MakeCube()
	{
		MeshAsset mesh;
		mesh.name = "@Cube";
		// Per face: the normal and two axes along it (u x v = normal, so the corners below are counter-clockwise
		// seen from outside).
		const glm::vec3 faces[6][3] = {
			{ { 1, 0, 0 }, { 0, 0, -1 }, { 0, 1, 0 } },
			{ { -1, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 } },
			{ { 0, 1, 0 }, { 1, 0, 0 }, { 0, 0, -1 } },
			{ { 0, -1, 0 }, { 1, 0, 0 }, { 0, 0, 1 } },
			{ { 0, 0, 1 }, { 1, 0, 0 }, { 0, 1, 0 } },
			{ { 0, 0, -1 }, { -1, 0, 0 }, { 0, 1, 0 } },
		};
		const glm::vec2 corners[4] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
		for (const auto& face : faces)
		{
			const uint32 base = (uint32)mesh.positions.size();
			for (const glm::vec2& corner : corners)
			{
				mesh.positions.push_back(0.5f * (face[0] + corner.x * face[1] + corner.y * face[2]));
				mesh.attributes.push_back({ face[0], glm::vec2(corner.x * 0.5f + 0.5f, 0.5f - corner.y * 0.5f) });
			}
			for (uint32 index : { 0u, 1u, 2u, 0u, 2u, 3u })
				mesh.indices.push_back(base + index);
		}
		mesh.Finalize();
		return mesh;
	}

	MeshAsset MeshAsset::MakeSphere(uint32 rings, uint32 segments)
	{
		MeshAsset mesh;
		mesh.name = "@Sphere";
		rings = std::max(rings, 2u);
		segments = std::max(segments, 3u);
		const float pi = 3.14159265358979f;
		for (uint32 ring = 0; ring <= rings; ++ring)
		{
			const float theta = pi * (float)ring / (float)rings;			// 0 at the top.
			for (uint32 segment = 0; segment <= segments; ++segment)
			{
				const float phi = 2.f * pi * (float)segment / (float)segments;
				const glm::vec3 normal(std::sin(theta) * std::cos(phi), std::cos(theta), -std::sin(theta) * std::sin(phi));
				mesh.positions.push_back(normal * 0.5f);
				mesh.attributes.push_back({ normal, glm::vec2((float)segment / (float)segments, (float)ring / (float)rings) });
			}
		}
		const uint32 stride = segments + 1;
		for (uint32 ring = 0; ring < rings; ++ring)
		{
			for (uint32 segment = 0; segment < segments; ++segment)
			{
				const uint32 a = ring * stride + segment;
				const uint32 b = a + stride;
				for (uint32 index : { a, b, a + 1, a + 1, b, b + 1 })
					mesh.indices.push_back(index);
			}
		}
		mesh.Finalize();
		return mesh;
	}

	MeshAsset MeshAsset::MakePlane()
	{
		MeshAsset mesh;
		mesh.name = "@Plane";
		mesh.positions = { { -0.5f, 0.f, 0.5f }, { 0.5f, 0.f, 0.5f }, { 0.5f, 0.f, -0.5f }, { -0.5f, 0.f, -0.5f } };
		const glm::vec3 up(0.f, 1.f, 0.f);
		mesh.attributes = { { up, { 0.f, 1.f } }, { up, { 1.f, 1.f } }, { up, { 1.f, 0.f } }, { up, { 0.f, 0.f } } };
		mesh.indices = { 0, 1, 2, 0, 2, 3 };
		mesh.Finalize();
		return mesh;
	}
}
