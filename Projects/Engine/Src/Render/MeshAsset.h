#pragma once

#include "Maths/GLMDefines.h"
#include "Render/Skeleton.h"

#include <glm/glm.hpp>

#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace RS
{
	/*
		A mesh on the CPU, in the layout the GPU geometry buffers use (Docs/RendererPlan.md, section 4): split streams
		of positions and attributes (one entry per vertex each) and 32 bit indices into them, as triangle lists.

		Built-in meshes (no file): "@Cube" (1x1x1), "@Sphere" (diameter 1), "@Plane" (1x1 in XZ, facing +Y).
		Everything else is an FBX file in the Models asset folder (the application's, then the engine's).
	*/
	struct MeshAttribute
	{
		glm::vec3 normal = glm::vec3(0.f, 1.f, 0.f);
		glm::vec2 uv = glm::vec2(0.f);
		glm::vec4 tangent = glm::vec4(1.f, 0.f, 0.f, 1.f);	// Where U grows. The bitangent is cross(normal, tangent) * w. Set by Finalize.
	};
	static_assert(sizeof(MeshAttribute) == 36, "Mesh.rshader reads attributes with a stride of 36 bytes.");

	struct Submesh
	{
		uint32 indexOffset = 0;		// Into MeshAsset::indices.
		uint32 indexCount = 0;
		uint32 materialSlot = 0;	// Into MeshAsset::materialSlots and MeshComponent::materials.
	};

	struct Bounds
	{
		glm::vec3 min = glm::vec3(std::numeric_limits<float>::max());		// Larger than 'max': nothing is in it.
		glm::vec3 max = glm::vec3(std::numeric_limits<float>::lowest());

		bool IsEmpty() const { return min.x > max.x; }
		void Add(const glm::vec3& point) { min = glm::min(min, point); max = glm::max(max, point); }
	};

	// Around a skinned mesh in a pose: the boxes of its joints (MeshAsset::jointBounds) together always contain it.
	// 'jointMatrices' is from each joint to the mesh, as Skeleton::GetModelMatrices returns.
	Bounds GetPosedBounds(const std::vector<Bounds>& jointBounds, const std::vector<glm::mat4>& jointMatrices);

	struct MeshAsset
	{
		std::string name;
		std::vector<glm::vec3> positions;
		std::vector<MeshAttribute> attributes;	// Same count as positions.
		std::vector<uint32> indices;
		std::vector<Submesh> submeshes;			// At least one after Finalize.
		std::vector<std::string> materialSlots;	// The names of the materials in the file, if it has any.
		glm::vec3 boundsMin = glm::vec3(0.f);
		glm::vec3 boundsMax = glm::vec3(0.f);

		// Only of a skinned mesh, from an FBX file with a skeleton. The vertices are in the bind pose.
		std::shared_ptr<const Skeleton> pSkeleton;
		std::vector<SkinVertex> skin;			// Same count as positions.
		std::vector<Bounds> jointBounds;		// Per joint, in its space: the vertices it moves. In every pose the mesh is
												// inside of all of them together. Set by Finalize.
		bool IsSkinned() const { return pSkeleton != nullptr; }

		uint32 GetVertexCount() const { return (uint32)positions.size(); }
		uint32 GetIndexCount() const { return (uint32)indices.size(); }
		uint64 GetGpuSize() const;

		// Checks the streams, adds a submesh covering every index if there is none, and computes the bounds (also of joints) and the tangents.
		// Returns false (and logs why) if the mesh cannot be drawn.
		bool Finalize();

		// Where the vertices of a skinned mesh are in a pose, as the GPU draws them. Slow: for tools.
		std::vector<glm::vec3> GetPosedPositions(const std::vector<glm::mat4>& jointMatrices) const;

		// Unindexed triangles (three vertices each, as FBXLoader returns them) to indexed ones: equal vertices are
		// shared. Call Finalize after. 'skin' is empty or has one per vertex.
		static MeshAsset FromTriangles(const std::string& name, const std::vector<glm::vec3>& positions, const std::vector<MeshAttribute>& attributes,
			const std::vector<SkinVertex>& skin = {});

		// A built-in mesh ("@Cube", ...) or an FBX file. Returns null (and logs why) if it cannot be made.
		static std::shared_ptr<MeshAsset> Load(const std::string& path);
		// Where the FBX file is: true for the engine's Models folder, false for the application's, which comes first. Nothing,
		// and logged, if there is none.
		static std::optional<bool> FindFile(const std::string& path);
		static bool IsBuiltIn(const std::string& path) { return !path.empty() && path[0] == '@'; }
		static const std::vector<std::string>& GetBuiltInNames();

		static MeshAsset MakeCube();
		static MeshAsset MakeSphere(uint32 rings = 16, uint32 segments = 32);
		static MeshAsset MakePlane();

	private:
		void ComputeTangents();
	};
}
