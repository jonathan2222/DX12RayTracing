#pragma once

#include "Render/Skeleton.h"

#include <memory>
#include <string>
#include <vector>

namespace RS
{
	// An animation of a skeleton: the poses of its joints at even steps in time.
	struct AnimationClip
	{
		static constexpr float PosesPerSecond = 30.f;	// About: the first and the last pose are exactly at the ends.

		std::string					name;				// "Walk", of "Armature|Walk" in the file.
		float						length = 0.f;		// Seconds. 0: a single pose.
		uint32						poseCount = 0;
		std::vector<std::string>	joints;				// Those it moves. The others keep their bind pose.
		std::vector<JointPose>		poses;				// poseCount times one per joint in 'joints'.

		const JointPose& GetPose(uint32 poseIndex, uint32 joint) const { return poses[(size_t)poseIndex * joints.size() + joint]; }
	};

	// The animations in one file.
	struct AnimationSet
	{
		std::vector<AnimationClip> clips;

		// Null if there is none with that name.
		const AnimationClip* Find(const std::string& name) const;
	};

	// The animations of FBX files in the Models folder, which can be files without a mesh. Each file is read once. Game thread only.
	namespace Animations
	{
		// Null, and logged once, if the file cannot be read. A file without animations gives an empty set.
		std::shared_ptr<const AnimationSet> Get(const std::string& file);
		// Reads the file again the next time.
		void Reload(const std::string& file);
	}
}
