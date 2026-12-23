#pragma once

#include "Scene/TransformMath.h"

#include <memory>
#include <string>
#include <vector>

namespace RS
{
	// Where a joint is relative to its parent, or to the mesh for one without.
	using JointPose = TransformParts;
	glm::mat4 GetMatrix(const JointPose& pose);
	// 't' 0 is 'a' and 1 is 'b'. It turns the short way.
	JointPose Blend(const JointPose& a, const JointPose& b, float t);

	/*
		The joints that move the vertices of a skinned mesh (MeshAsset::skin). It is in the space of the mesh: meters, with
		Y up. The bind pose is the one in which the vertices are stored:

			skinned position = sum of weight * modelMatrix[joint] * inverseBind[joint] * position
	*/
	struct Skeleton
	{
		static constexpr uint32 MaxJoints = 256;	// SkinVertex has 8 bits for one.
		static constexpr uint32 NoJoint = ~0u;

		struct Joint
		{
			std::string	name;
			uint32		parent = NoJoint;			// Always before the joint itself.
			JointPose	bindPose;
			glm::mat4	inverseBind = glm::mat4(1.f);	// From the mesh to the joint in the bind pose.
		};
		std::vector<Joint> joints;

		// NoJoint if there is none with that name.
		uint32 Find(const std::string& name) const;
		std::vector<JointPose> GetBindPose() const;
		// From each joint to the mesh. 'pose' has an entry per joint.
		std::vector<glm::mat4> GetModelMatrices(const std::vector<JointPose>& pose) const;
		// The same, reusing the memory of 'outMatrices'.
		void GetModelMatrices(const std::vector<JointPose>& pose, std::vector<glm::mat4>& outMatrices) const;
	};

	// The joints that move a vertex, the strongest first. The weights add up to 255.
	struct SkinVertex
	{
		static constexpr uint32 MaxInfluences = 4;
		uint8 joints[MaxInfluences] = {};
		uint8 weights[MaxInfluences] = { 255, 0, 0, 0 };

		// Keeps the strongest. Without any weight, it follows the first joint fully.
		static SkinVertex Make(std::vector<std::pair<uint32, float>> influences);
	};
	static_assert(sizeof(SkinVertex) == 8);
}
