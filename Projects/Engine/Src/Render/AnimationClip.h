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

		// For Sample: the skeleton's joint of each of 'joints'. Skeleton::NoJoint for one that it does not have.
		std::vector<uint32> FindJoints(const Skeleton& skeleton) const;
		// Writes the joints it moves to 'pose', which has an entry per joint of the skeleton. A time outside of the clip is its
		// first or last pose.
		void Sample(float seconds, const std::vector<uint32>& skeletonJoints, std::vector<JointPose>& pose) const;
	};

	// What is in one file for animation.
	struct AnimationSet
	{
		std::vector<AnimationClip>		clips;
		std::shared_ptr<const Skeleton>	pSkeleton;	// That of the file's skinned mesh, as in MeshAsset. Null without one.

		// Null if there is none with that name.
		const AnimationClip* Find(const std::string& name) const;
	};

	// The animations of FBX files in the Models folder, which can be files without a mesh. Each file is read once. Game thread only.
	namespace Animations
	{
		// Null, and logged once, if the file cannot be read. A file without animations gives an empty set.
		std::shared_ptr<const AnimationSet> Get(const std::string& file);
		// Animations made in code, for a name that starts with '@'. Null takes them away.
		void Set(const std::string& name, std::shared_ptr<const AnimationSet> pSet);
		// Reads the file again the next time.
		void Reload(const std::string& file);

		// For a file that is read before it is needed: Read works on any thread, and Add gives Get what it returned. Does
		// nothing if the file is loaded already.
		std::shared_ptr<const AnimationSet> Read(const std::string& file);
		void Add(const std::string& file, std::shared_ptr<const AnimationSet> pSet);
		bool IsLoaded(const std::string& file);
	}
}
