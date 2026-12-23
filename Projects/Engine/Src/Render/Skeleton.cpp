#include "PreCompiled.h"
#include "Render/Skeleton.h"

#include <algorithm>
#include <cmath>

namespace RS
{
	glm::mat4 GetMatrix(const JointPose& pose)
	{
		glm::mat4 matrix = pose.pose.GetMatrix();
		matrix[0] *= pose.scale.x;
		matrix[1] *= pose.scale.y;
		matrix[2] *= pose.scale.z;
		return matrix;
	}

	JointPose Blend(const JointPose& a, const JointPose& b, float t)
	{
		return { Pose::Interpolate(a.pose, b.pose, t), glm::mix(a.scale, b.scale, t) };
	}

	uint32 Skeleton::Find(const std::string& name) const
	{
		for (uint32 i = 0; i < (uint32)joints.size(); ++i)
		{
			if (joints[i].name == name)
				return i;
		}
		return NoJoint;
	}

	std::vector<JointPose> Skeleton::GetBindPose() const
	{
		std::vector<JointPose> pose;
		pose.reserve(joints.size());
		for (const Joint& joint : joints)
			pose.push_back(joint.bindPose);
		return pose;
	}

	std::vector<glm::mat4> Skeleton::GetModelMatrices(const std::vector<JointPose>& pose) const
	{
		std::vector<glm::mat4> matrices;
		GetModelMatrices(pose, matrices);
		return matrices;
	}

	void Skeleton::GetModelMatrices(const std::vector<JointPose>& pose, std::vector<glm::mat4>& matrices) const
	{
		RS_ASSERT(pose.size() == joints.size(), "Skeleton: the pose has {} joints instead of {}.", pose.size(), joints.size());
		matrices.resize(joints.size());
		for (size_t i = 0; i < joints.size(); ++i)
		{
			const glm::mat4 local = GetMatrix(pose[i]);
			matrices[i] = joints[i].parent == NoJoint ? local : matrices[joints[i].parent] * local;
		}
	}

	SkinVertex SkinVertex::Make(std::vector<std::pair<uint32, float>> influences)
	{
		std::erase_if(influences, [](const auto& influence) { return !(influence.second > 0.f); });
		std::stable_sort(influences.begin(), influences.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
		if (influences.size() > MaxInfluences)
			influences.resize(MaxInfluences);
		float sum = 0.f;
		for (const auto& influence : influences)
			sum += influence.second;

		SkinVertex vertex;
		if (influences.empty())
			return vertex;
		int left = 255;
		for (size_t i = 0; i < influences.size(); ++i)
		{
			vertex.joints[i] = (uint8)influences[i].first;
			vertex.weights[i] = (uint8)std::min((int)std::lround(influences[i].second / sum * 255.f), left);
			left -= vertex.weights[i];
		}
		vertex.weights[0] = (uint8)(vertex.weights[0] + left); // What rounding left over.
		return vertex;
	}
}
