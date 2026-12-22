#pragma once

#include "Maths/GLMDefines.h"

#include <glm/glm.hpp>

#include <memory>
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

		uint32 GetVertexCount() const { return (uint32)positions.size(); }
		uint32 GetIndexCount() const { return (uint32)indices.size(); }
		uint64 GetGpuSize() const;

		// Checks the streams, adds a submesh covering every index if there is none, and computes the bounds and the tangents.
		// Returns false (and logs why) if the mesh cannot be drawn.
		bool Finalize();

		// Unindexed triangles (three vertices each, as FBXLoader returns them) to indexed ones: equal vertices are
		// shared. Call Finalize after.
		static MeshAsset FromTriangles(const std::string& name, const std::vector<glm::vec3>& positions, const std::vector<MeshAttribute>& attributes);

		// A built-in mesh ("@Cube", ...) or an FBX file. Returns null (and logs why) if it cannot be made.
		static std::shared_ptr<MeshAsset> Load(const std::string& path);
		static bool IsBuiltIn(const std::string& path) { return !path.empty() && path[0] == '@'; }
		static const std::vector<std::string>& GetBuiltInNames();

		static MeshAsset MakeCube();
		static MeshAsset MakeSphere(uint32 rings = 16, uint32 segments = 32);
		static MeshAsset MakePlane();

	private:
		void ComputeTangents();
	};
}
