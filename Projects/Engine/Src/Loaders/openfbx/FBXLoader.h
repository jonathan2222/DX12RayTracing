#pragma once

#include "Maths/RSVector.h"
#include "Render/AnimationClip.h"
#include "Render/Skeleton.h"

#include <memory>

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

		// Only of a file with a skinned mesh.
		std::vector<SkinVertex> skin;	// One per vertex.
		std::shared_ptr<const Skeleton> pSkeleton;
	};

	/*
		Reads FBX files. The vertices of a file without a skinned mesh are as they are in the file, without the transforms of
		its nodes. One with a skinned mesh is converted, with its skeleton and animations, to meters with Y up.
	*/
	class FBXLoader
	{
	public:
		static Mesh* Load(const std::string& path, bool isInternalPath = false);
		// Null, and logged, if the file cannot be read. It needs no mesh.
		static std::shared_ptr<AnimationSet> LoadAnimations(const std::string& path, bool isInternalPath = false);
	};
}
