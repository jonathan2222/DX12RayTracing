#pragma once

#include "Maths/RSVector.h"

namespace RS
{
	struct Vertex
	{
		Vec3 position;
		Vec3 normal;
		Vec2 uv;
	};

	class Mesh
	{
	public:
		std::vector<Vertex> vertices;
		std::vector<uint32> indices;

		// The vertices of each material that is used, one after the other.
		struct Part
		{
			std::string material;	// Its name in the file. Can be empty.
			uint32 firstVertex = 0;
			uint32 vertexCount = 0;
		};
		std::vector<Part> parts;
	};

	class FBXLoader
	{
	public:
		static Mesh* Load(const std::string& path, bool isInternalPath = false);
	};
}