#include "PreCompiled.h"
#include "Render/AnimationClip.h"

#include "Loaders/openfbx/FBXLoader.h"
#include "Render/MeshAsset.h"

#include <algorithm>
#include <optional>
#include <unordered_map>

namespace RS
{
	namespace
	{
		std::unordered_map<std::string, std::shared_ptr<const AnimationSet>> s_Sets;
	}

	std::vector<uint32> AnimationClip::FindJoints(const Skeleton& skeleton) const
	{
		std::vector<uint32> skeletonJoints;
		skeletonJoints.reserve(joints.size());
		for (const std::string& joint : joints)
			skeletonJoints.push_back(skeleton.Find(joint));
		return skeletonJoints;
	}

	void AnimationClip::Sample(float seconds, const std::vector<uint32>& skeletonJoints, std::vector<JointPose>& pose) const
	{
		RS_ASSERT(skeletonJoints.size() == joints.size(), "AnimationClip: '{}' was given {} joints instead of {}.", name, skeletonJoints.size(), joints.size());
		if (poseCount == 0)
			return;
		const float position = length > 0.f ? std::clamp(seconds / length, 0.f, 1.f) * (float)(poseCount - 1) : 0.f;
		const uint32 first = std::min((uint32)position, poseCount - 1);
		const uint32 second = std::min(first + 1, poseCount - 1);
		const float t = position - (float)first;
		for (uint32 i = 0; i < (uint32)joints.size(); ++i)
		{
			if (skeletonJoints[i] != Skeleton::NoJoint)
				pose[skeletonJoints[i]] = t > 0.f ? Blend(GetPose(first, i), GetPose(second, i), t) : GetPose(first, i);
		}
	}

	const AnimationClip* AnimationSet::Find(const std::string& name) const
	{
		for (const AnimationClip& clip : clips)
		{
			if (clip.name == name)
				return &clip;
		}
		return nullptr;
	}

	std::shared_ptr<const AnimationSet> Animations::Get(const std::string& file)
	{
		if (file.empty())
			return nullptr;
		if (const auto it = s_Sets.find(file); it != s_Sets.end())
			return it->second;
		return s_Sets[file] = Read(file);
	}

	std::shared_ptr<const AnimationSet> Animations::Read(const std::string& file)
	{
		if (MeshAsset::IsBuiltIn(file))
			return std::make_shared<AnimationSet>();
		if (const std::optional<bool> isInternal = MeshAsset::FindFile(file))
			return FBXLoader::LoadAnimations(file, *isInternal);
		return nullptr;
	}

	void Animations::Add(const std::string& file, std::shared_ptr<const AnimationSet> pSet)
	{
		s_Sets.try_emplace(file, std::move(pSet));
	}

	bool Animations::IsLoaded(const std::string& file)
	{
		return s_Sets.contains(file);
	}

	void Animations::Set(const std::string& name, std::shared_ptr<const AnimationSet> pSet)
	{
		RS_ASSERT(MeshAsset::IsBuiltIn(name), "Animations::Set: '{}' does not start with '@'.", name);
		if (pSet)
			s_Sets[name] = std::move(pSet);
		else
			s_Sets.erase(name);
	}

	void Animations::Reload(const std::string& file)
	{
		s_Sets.erase(file);
	}
}
