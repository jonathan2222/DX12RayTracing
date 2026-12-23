#pragma once

#include "ECS/System.h"
#include "Render/AnimationClip.h"
#include "Render/Skeleton.h"

#include <set>
#include <string>
#include <vector>

namespace RS
{
	struct AnimatorComponent;

	struct AnimationParams
	{
		bool	loop = true;
		float	speed = 1.f;		// Multiplied with that of the Animator. Below 0: from the end to the start.
		bool	restart = false;	// Also if it is the one that plays.
		float	fade = 0.f;			// Seconds from what it plays to this animation. Of the level's time, not that of 'speed'.
	};

	// Where the joints of an entity with an Animator are in this frame. Not of a mesh without a skeleton. Written by the
	// AnimationSystem; do not edit it.
	struct SkeletalPoseComponent
	{
		std::shared_ptr<const Skeleton>	pSkeleton;
		std::vector<JointPose>			joints;		// Relative to their parents.
		std::vector<glm::mat4>			matrices;	// From each joint to the entity.

		// Null if there is no such joint.
		const glm::mat4* FindJoint(const std::string& name) const;
	};

	// An animation and how far it is.
	struct AnimationPlayback
	{
		std::shared_ptr<const AnimationSet>	pSet;				// Keeps 'pClip' alive.
		const AnimationClip*				pClip = nullptr;	// Null: the bind pose.
		std::vector<uint32>					skeletonJoints;		// AnimationClip::FindJoints.
		float								time = 0.f;			// Seconds, in the clip.
		float								speed = 1.f;
		bool								loop = true;
		bool								isRunning = false;
		bool								isFinished = false;
		bool								isNew = true;		// Its first pose was not shown yet.
	};

	// What an Animator plays. Only the AnimationSystem uses it.
	struct AnimatorStateComponent
	{
		std::string							start;				// AnimatorComponent::animation that was used.
		std::string							animation;			// That was asked for.
		std::shared_ptr<const Skeleton>		pSkeleton;
		AnimationPlayback					current;
		// What 'current' fades in from. The one before it plays on meanwhile. If that was still fading in itself, it is the pose
		// of that moment instead, so nothing jumps.
		AnimationPlayback					previous;
		std::vector<JointPose>				previousPose;		// Empty: use 'previous'.
		float								fadeTime = 0.f;		// Seconds since it began.
		float								fadeLength = 0.f;	// 0: it does not fade.
		bool								isPreview = true;	// Made while editing: play starts over.
	};

	/*
		Plays the animations of entities with an Animator and a skinned Mesh (Scene/Components.h). For systems:

			AnimationSystem::Play(context, soldier, "Walk", { .fade = 0.2f });			// Again in every update is fine.
			AnimationSystem::Play(context, soldier, "Die", { .loop = false });			// Stays in its last pose.
			if (AnimationSystem::IsFinished(context, soldier)) ...
			glm::mat4 hand = AnimationSystem::GetJointMatrix(context, soldier, "hand.R");

		Call Play in the Default phase or earlier, and it is seen in the same frame. Poses are made once per frame, for the
		picture: rules in fixed updates should not depend on where a joint is. While a level is edited, entities show the first
		pose of their animation.

		An entity with a JointAttachmentComponent follows a joint of its parent: a lamp in a hand, a hat on a head.
	*/
	class AnimationSystem : public ECS::System
	{
	public:
		const char* GetName() const override { return "Animation"; }
		// Registered before the TransformSystem: what hangs on a joint needs the pose.
		ECS::SystemPhase GetPhase() const override { return ECS::SystemPhase::Transform; }
		bool RunsWhileEditing() const override { return true; }
		// The first fixed updates come before the first Update, and what hangs on a joint is in its place there too.
		void OnStart(const ECS::SystemContext& context) override;
		void Update(const ECS::SystemContext& context) override;

		// Does nothing but change the parameters if the animation plays already, or has ended. Returns false (and logs why, once)
		// if there is no such animation, and goes on with what it plays. Also false without an Animator.
		static bool Play(const ECS::SystemContext& context, ECS::Entity entity, const std::string& animation, const AnimationParams& params = {});
		// Whether an animation that does not loop has come to its end.
		static bool IsFinished(const ECS::SystemContext& context, ECS::Entity entity);
		// The name of what it plays, or played last. Empty: nothing.
		static std::string GetAnimation(const ECS::SystemContext& context, ECS::Entity entity);
		// The joint in the world, as of the last pose. That of the entity if there is no such joint.
		static glm::mat4 GetJointMatrix(const ECS::SystemContext& context, ECS::Entity entity, const std::string& joint);

	private:
		void UpdatePoses(const ECS::SystemContext& context, bool advance);
		// Logs the names of joints that do not exist.
		void CheckAttachments(const ECS::Registry& registry);
		// The entity's state, up to date with its components. Null without an Animator.
		AnimatorStateComponent* Prepare(ECS::Registry& registry, ECS::Entity entity, bool isPreview);
		bool Start(const ECS::Registry& registry, ECS::Entity entity, AnimatorStateComponent& state, const std::string& animation, const AnimationParams& params);
		void LogOnce(const std::string& message);

		std::set<std::string> m_Logged;
	};
}
