#pragma once

#include "ECS/System.h"
#include "Render/AnimationClip.h"
#include "Render/Skeleton.h"

#include <set>
#include <string>
#include <vector>

namespace RS
{
	class Level;
	struct AnimatorComponent;

	struct AnimationParams
	{
		uint32	layer = 0;			// 0: the whole body. 1 is the first of AnimatorComponent::layers.
		float	fade = 0.f;			// Seconds from what the layer plays to this animation. Of the level's time, not that of 'speed'.
		bool	loop = true;		// Else layer 0 stays in the last pose, and other layers fade out again, in the time of 'fade'.
		float	speed = 1.f;		// Multiplied with that of the Animator. Below 0: from the end to the start.
		bool	restart = false;	// Also if it is the one that plays.
		float	time = 0.f;			// Seconds in the animation that it leaves out. Backwards, they are those at its end.
	};

	struct AnimationStopParams
	{
		uint32	layer = 0;
		float	fade = 0.f;			// Seconds to the layers below. Layer 0: to the bind pose.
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

	// One layer of an Animator.
	struct AnimationLayerState
	{
		std::string					animation;			// That was asked for.
		AnimationPlayback			current;
		// What 'current' fades in from. The one before it plays on meanwhile; without one it is what the layers below play. If
		// that was still fading in itself, it is the pose of that moment instead, so nothing jumps.
		AnimationPlayback			previous;
		std::vector<JointPose>		previousPose;		// Empty: use 'previous'.
		float						fadeTime = 0.f;		// Seconds since it began.
		float						fadeLength = 0.f;	// 0: it does not fade.
		float						fadeOut = 0.f;		// Seconds, when an animation in a layer above 0 ends.
		bool						hasEnded = false;	// It did.
		bool						isMissing = false;	// The files do not have 'animation' any more.
		std::vector<JointPose>		result;				// The last pose with this layer. Empty: it did nothing.

		std::string					joint;				// Of 'mask': AnimatorComponent::layers that was used.
		std::vector<uint8>			mask;				// 1 for each joint of the layer. Not of layer 0. Empty: there is no such joint.
	};

	// What an Animator plays. Only the AnimationSystem uses it.
	struct AnimatorStateComponent
	{
		std::string							start;				// AnimatorComponent::animation that was used.
		bool								isStartMissing = false;
		std::shared_ptr<const Skeleton>		pSkeleton;
		std::vector<AnimationLayerState>	layers = std::vector<AnimationLayerState>(1);	// The first is the whole body.
		bool								isPreview = true;	// Made while editing: play starts over.
		bool								isPreviewPlaying = false;	// AnimationSystem::SetPreview.
	};

	/*
		Plays the animations of entities with an Animator and a skinned Mesh (Scene/Components.h). For systems:

			AnimationSystem::Play(context, soldier, "Walk", { .fade = 0.2f });			// Again in every update is fine.
			AnimationSystem::Play(context, soldier, "Die", { .loop = false });			// Stays in its last pose.
			if (AnimationSystem::IsFinished(context, soldier)) ...
			AnimationSystem::Play(context, soldier, "Aim", { .layer = 1, .fade = 0.2f });			// The legs walk on.
			AnimationSystem::Stop(context, soldier, { .layer = 1, .fade = 0.3f });
			glm::mat4 hand = AnimationSystem::GetJointMatrix(context, soldier, "hand.R");

		Call Play in the Default phase or earlier, and it is seen in the same frame. Poses are made once per frame, for the
		picture: rules in fixed updates should not depend on where a joint is. While a level is edited, entities show the first
		pose of their animation, unless SetPreview makes them play.

		A layer of the Animator is a joint and everything below it: with "spine_01" in its Layers, layer 1 is the upper body. What
		it plays replaces the poses of those joints, relative to their parents, over the layers before it. A layer that plays
		nothing does nothing. A reload needs one call, with .loop = false: it goes away by itself at its end. Calling Play after
		that plays it again.

		An entity with a JointAttachmentComponent follows a joint of its parent: a lamp in a hand, a hat on a head.
	*/
	class AnimationSystem : public ECS::System
	{
	public:
		static constexpr uint32 MaxLayers = 4;	// With layer 0.

		const char* GetName() const override { return "Animation"; }
		// Registered before the TransformSystem: what hangs on a joint needs the pose.
		ECS::SystemPhase GetPhase() const override { return ECS::SystemPhase::Transform; }
		bool RunsWhileEditing() const override { return true; }
		// The first fixed updates come before the first Update, and what hangs on a joint is in its place there too.
		void OnStart(const ECS::SystemContext& context) override;
		void Update(const ECS::SystemContext& context) override;

		// Does nothing but change the parameters if the animation plays already, or has ended. Returns false (and logs why, once)
		// if there is no such animation or layer, and goes on with what it plays. Also false without an Animator.
		static bool Play(const ECS::SystemContext& context, ECS::Entity entity, const std::string& animation, const AnimationParams& params = {});
		static void Stop(const ECS::SystemContext& context, ECS::Entity entity, const AnimationStopParams& params = {});
		// Whether an animation that does not loop has come to its end.
		static bool IsFinished(const ECS::SystemContext& context, ECS::Entity entity, uint32 layer = 0);
		// The name of what the layer plays, or played last. Empty: nothing, or it was stopped.
		static std::string GetAnimation(const ECS::SystemContext& context, ECS::Entity entity, uint32 layer = 0);
		// The joint in the world, as of the last pose. That of the entity if there is no such joint.
		static glm::mat4 GetJointMatrix(const ECS::SystemContext& context, ECS::Entity entity, const std::string& joint);

		// For tools, while the level is edited: its animation plays, from its start, and Play and Stop work. Nothing of it is
		// saved. False: back to the first pose. Does nothing while the level plays, or without an Animator.
		static void SetPreview(Level& level, ECS::Entity entity, bool isPlaying);
		static bool IsPreviewing(const ECS::Registry& registry, ECS::Entity entity);
		// What the entity can play: the animations in the file of its mesh, then those in the Animator's files.
		static std::vector<std::string> GetAnimationNames(const ECS::Registry& registry, ECS::Entity entity);
		// Of its mesh. Null without one.
		static std::shared_ptr<const Skeleton> GetSkeleton(const ECS::Registry& registry, ECS::Entity entity);

	private:
		void UpdatePoses(const ECS::SystemContext& context, bool advance);
		// Logs the names of joints that do not exist.
		void CheckAttachments(const ECS::Registry& registry);
		// The entity's state, up to date with its components. Null without an Animator.
		AnimatorStateComponent* Prepare(ECS::Registry& registry, ECS::Entity entity, bool isPreview);
		// The layers of the Animator, with the masks of their joints.
		void PrepareLayers(const std::string& mesh, const AnimatorComponent& animator, AnimatorStateComponent& state, bool hasNewSkeleton);
		bool Start(const ECS::Registry& registry, ECS::Entity entity, AnimatorStateComponent& state, const std::string& animation, const AnimationParams& params);
		void LogOnce(const std::string& message);

		std::set<std::string> m_Logged;
	};
}
