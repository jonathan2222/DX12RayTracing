#include "PreCompiled.h"
#include "Scene/AnimationSystem.h"

#include "Core/JobSystem.h"
#include "Profiler/Profiler.h"
#include "Scene/Components.h"
#include "Scene/Level.h"

#include <cmath>

namespace RS
{
	namespace
	{
		// The first of the entity's files that has the animation. Null if none has.
		std::shared_ptr<const AnimationSet> FindSet(const std::string& mesh, const AnimatorComponent& animator, const std::string& animation)
		{
			std::shared_ptr<const AnimationSet> pSet = Animations::Get(mesh);
			if (pSet && pSet->Find(animation))
				return pSet;
			for (const std::string& file : animator.animationFiles)
			{
				pSet = Animations::Get(file);
				if (pSet && pSet->Find(animation))
					return pSet;
			}
			return nullptr;
		}

		std::string GetMesh(const ECS::Registry& registry, ECS::Entity entity)
		{
			const MeshComponent* pMesh = registry.TryGet<MeshComponent>(entity);
			return pMesh ? pMesh->mesh : std::string();
		}

		void Advance(AnimationPlayback& state, float seconds)
		{
			if (!state.pClip || !state.isRunning || state.isFinished)
				return;
			if (std::exchange(state.isNew, false))
				return; // Its first pose is seen first.
			const float length = state.pClip->length;
			state.time += seconds;
			if (state.loop)
			{
				state.time = length > 0.f ? std::fmod(state.time, length) : 0.f;
				if (state.time < 0.f)
					state.time += length;
			}
			else if (seconds > 0.f ? state.time >= length : seconds < 0.f && state.time <= 0.f)
			{
				state.time = seconds > 0.f ? length : 0.f;
				state.isFinished = true;
			}
		}

		void EndFade(AnimatorStateComponent& state)
		{
			state.previous = {};
			state.previousPose.clear();
			state.fadeTime = state.fadeLength = 0.f;
		}

		// Before 'current' changes to another animation.
		void BeginFade(AnimatorStateComponent& state, const SkeletalPoseComponent* pShown, float seconds)
		{
			// Nobody wants to see the arms come down from the bind pose: without an animation before it, there is no fade.
			if (!(seconds > 0.f) || !state.current.pClip || !pShown || pShown->pSkeleton != state.pSkeleton)
			{
				EndFade(state);
				return;
			}
			if (state.fadeLength > 0.f || state.current.isNew)
			{
				state.previousPose = pShown->joints;
				state.previous = {};
			}
			else
			{
				state.previous = std::move(state.current);
			}
			state.fadeTime = 0.f;
			state.fadeLength = seconds;
		}

		void AdvanceAll(AnimatorStateComponent& state, float seconds, float speed)
		{
			// The fade starts together with the animation, in the frame after the one with its first pose.
			if (state.fadeLength > 0.f && !state.current.isNew)
				state.fadeTime += seconds;
			if (state.fadeTime >= state.fadeLength)
				EndFade(state);
			Advance(state.previous, seconds * speed * state.previous.speed);
			Advance(state.current, seconds * speed * state.current.speed);
		}

		void Sample(const Skeleton& skeleton, const AnimationPlayback& playback, std::vector<JointPose>& pose)
		{
			pose.resize(skeleton.joints.size());
			for (size_t joint = 0; joint < pose.size(); ++joint)
				pose[joint] = skeleton.joints[joint].bindPose;
			if (playback.pClip)
				playback.pClip->Sample(playback.time, playback.skeletonJoints, pose);
		}

		void MakePose(const AnimatorStateComponent& state, SkeletalPoseComponent& pose)
		{
			pose.pSkeleton = state.pSkeleton;
			Sample(*state.pSkeleton, state.current, pose.joints);
			if (state.fadeLength > 0.f)
			{
				std::vector<JointPose> sampled;
				if (state.previousPose.empty())
					Sample(*state.pSkeleton, state.previous, sampled);
				const std::vector<JointPose>& from = state.previousPose.empty() ? sampled : state.previousPose;
				const float t = glm::smoothstep(0.f, 1.f, state.fadeTime / state.fadeLength);
				for (size_t joint = 0; joint < pose.joints.size(); ++joint)
					pose.joints[joint] = Blend(from[joint], pose.joints[joint], t);
			}
			state.pSkeleton->GetModelMatrices(pose.joints, pose.matrices);
		}
	}

	void AnimationSystem::LogOnce(const std::string& message)
	{
		if (m_Logged.insert(message).second)
			RS_LOG_WARNING("{}", message);
	}

	bool AnimationSystem::Start(const ECS::Registry& registry, ECS::Entity entity, AnimatorStateComponent& state, const std::string& animation, const AnimationParams& params)
	{
		const AnimatorComponent& animator = registry.Get<AnimatorComponent>(entity);
		const std::string mesh = GetMesh(registry, entity);
		if (!state.pSkeleton)
		{
			LogOnce(std::format("AnimationSystem: the mesh '{}' has no skeleton to play '{}' with.", mesh, animation));
			return false;
		}
		const std::shared_ptr<const AnimationSet> pSet = FindSet(mesh, animator, animation);
		if (!pSet)
		{
			std::string names;
			if (const std::shared_ptr<const AnimationSet> pOwn = Animations::Get(mesh))
			{
				for (const AnimationClip& clip : pOwn->clips)
					names += (names.empty() ? "" : ", ") + clip.name;
			}
			LogOnce(std::format("AnimationSystem: there is no animation '{}' for the mesh '{}'. Its file has: {}.", animation, mesh, names.empty() ? "none" : names));
			return false;
		}
		BeginFade(state, registry.TryGet<SkeletalPoseComponent>(entity), params.fade);
		state.animation = animation;
		AnimationPlayback& current = state.current = {};
		current.pSet = pSet;
		current.pClip = pSet->Find(animation);
		current.skeletonJoints = current.pClip->FindJoints(*state.pSkeleton);
		current.speed = params.speed;
		current.loop = params.loop;
		current.time = animator.speed * params.speed < 0.f ? current.pClip->length : 0.f;
		current.isRunning = true;
		return true;
	}

	AnimatorStateComponent* AnimationSystem::Prepare(ECS::Registry& registry, ECS::Entity entity, bool isPreview)
	{
		const AnimatorComponent* pAnimator = registry.TryGet<AnimatorComponent>(entity);
		if (!pAnimator)
			return nullptr;
		AnimatorStateComponent* pState = registry.TryGet<AnimatorStateComponent>(entity);
		const bool isNew = !pState || pState->isPreview != isPreview;
		if (isNew)
		{
			pState = &registry.Add<AnimatorStateComponent>(entity);
			pState->isPreview = isPreview;
		}

		// Another mesh, or its file has changed.
		const std::shared_ptr<const AnimationSet> pMeshSet = Animations::Get(GetMesh(registry, entity));
		const std::shared_ptr<const Skeleton> pSkeleton = pMeshSet ? pMeshSet->pSkeleton : nullptr;
		const bool hasNewSkeleton = pState->pSkeleton != pSkeleton;
		pState->pSkeleton = pSkeleton;
		if (hasNewSkeleton)
			EndFade(*pState);

		// A name that was wrong can be right by now: a file was added or has changed.
		const bool isFound = pState->animation.empty() && !pState->start.empty() && pSkeleton && FindSet(GetMesh(registry, entity), *pAnimator, pState->start);
		if (isNew || isFound || pState->start != pAnimator->animation) // Or changed in Properties.
		{
			pState->start = pAnimator->animation;
			pState->current = {};
			EndFade(*pState);
			pState->animation.clear();
			if (!pState->start.empty() && Start(registry, entity, *pState, pState->start, { .loop = pAnimator->loop }))
				pState->current.isRunning = pAnimator->playOnStart && !isPreview;
		}
		else if (!pState->animation.empty() && (hasNewSkeleton || FindSet(GetMesh(registry, entity), *pAnimator, pState->animation) != pState->current.pSet))
		{
			// The same animation of the new files, from where it was.
			const std::string animation = pState->animation;
			const AnimationPlayback before = pState->current;
			if (Start(registry, entity, *pState, animation, { .loop = before.loop, .speed = before.speed }))
			{
				pState->current.time = std::min(before.time, pState->current.pClip->length);
				pState->current.isRunning = before.isRunning;
				pState->current.isFinished = before.isFinished;
				pState->current.isNew = before.isNew;
			}
			else
			{
				pState->current = {};
				EndFade(*pState);
			}
		}
		return pState;
	}

	void AnimationSystem::OnStart(const ECS::SystemContext& context)
	{
		UpdatePoses(context, false);
	}

	void AnimationSystem::Update(const ECS::SystemContext& context)
	{
		UpdatePoses(context, context.isPlaying);
	}

	void AnimationSystem::CheckAttachments(const ECS::Registry& registry)
	{
		for (const ECS::Entity entity : registry.GetEntitiesWith<JointAttachmentComponent>())
		{
			const std::string& joint = registry.Get<JointAttachmentComponent>(entity).joint;
			const HierarchyComponent* pHierarchy = registry.TryGet<HierarchyComponent>(entity);
			const SkeletalPoseComponent* pPose = pHierarchy ? registry.TryGet<SkeletalPoseComponent>(pHierarchy->parent) : nullptr;
			if (!joint.empty() && pPose && pPose->pSkeleton && pPose->pSkeleton->Find(joint) == Skeleton::NoJoint)
				LogOnce(std::format("AnimationSystem: the mesh '{}' has no joint '{}' to attach an entity to.", GetMesh(registry, pHierarchy->parent), joint));
		}
	}

	void AnimationSystem::UpdatePoses(const ECS::SystemContext& context, bool advance)
	{
		RS_PROFILE_SCOPE_G("Scene", "Animations", 0);
		ECS::Registry& registry = context.registry;
		const bool isPreview = !context.isPlaying && !(context.pLevel && context.pLevel->IsPlaying()); // Else it is paused.
		const std::vector<ECS::Entity> entities = registry.GetEntitiesWith<AnimatorComponent>();

		// What is left of Animators that were removed.
		for (const ECS::Entity entity : std::vector<ECS::Entity>(registry.GetEntitiesWith<AnimatorStateComponent>()))
		{
			if (!registry.Has<AnimatorComponent>(entity))
			{
				registry.Remove<AnimatorStateComponent>(entity);
				registry.Remove<SkeletalPoseComponent>(entity);
			}
		}

		// Files are read and components are added on this thread only.
		std::vector<ECS::Entity> skinned;
		for (const ECS::Entity entity : entities)
		{
			if (Prepare(registry, entity, isPreview)->pSkeleton)
			{
				registry.GetOrAdd<SkeletalPoseComponent>(entity);
				skinned.push_back(entity);
			}
			else
			{
				registry.Remove<SkeletalPoseComponent>(entity);
			}
		}

		JobSystem::Get()->ParallelFor((uint32)skinned.size(), 8, [&](uint32 begin, uint32 end)
			{
				RS_PROFILE_SCOPE_G("Scene", "Animations Range", 0);
				for (uint32 i = begin; i < end; ++i)
				{
					AnimatorStateComponent& state = *registry.TryGet<AnimatorStateComponent>(skinned[i]);
					SkeletalPoseComponent& pose = *registry.TryGet<SkeletalPoseComponent>(skinned[i]);
					if (advance)
						AdvanceAll(state, context.deltaTime, registry.TryGet<AnimatorComponent>(skinned[i])->speed);
					MakePose(state, pose);
				}
			});
		CheckAttachments(registry);
	}

	bool AnimationSystem::Play(const ECS::SystemContext& context, ECS::Entity entity, const std::string& animation, const AnimationParams& params)
	{
		AnimationSystem* pSystem = context.pLevel ? context.pLevel->GetSystems().Get<AnimationSystem>() : nullptr;
		AnimatorStateComponent* pState = pSystem && context.registry.IsValid(entity) ? pSystem->Prepare(context.registry, entity, false) : nullptr;
		if (!pState)
			return false;
		AnimationPlayback& current = pState->current;
		if (current.pClip && pState->animation == animation && !params.restart)
		{
			current.loop = params.loop;
			current.speed = params.speed;
			current.isRunning = true;	// It may have waited for this.
			if (params.loop)
				current.isFinished = false;
			return true;
		}
		return pSystem->Start(context.registry, entity, *pState, animation, params);
	}

	bool AnimationSystem::IsFinished(const ECS::SystemContext& context, ECS::Entity entity)
	{
		const AnimatorStateComponent* pState = context.registry.TryGet<AnimatorStateComponent>(entity);
		return pState && pState->current.isFinished;
	}

	std::string AnimationSystem::GetAnimation(const ECS::SystemContext& context, ECS::Entity entity)
	{
		const AnimatorStateComponent* pState = context.registry.TryGet<AnimatorStateComponent>(entity);
		return pState ? pState->animation : std::string();
	}

	glm::mat4 AnimationSystem::GetJointMatrix(const ECS::SystemContext& context, ECS::Entity entity, const std::string& joint)
	{
		const WorldTransformComponent* pWorld = context.registry.TryGet<WorldTransformComponent>(entity);
		const glm::mat4 world = pWorld ? pWorld->matrix : glm::mat4(1.f);
		const SkeletalPoseComponent* pPose = context.registry.TryGet<SkeletalPoseComponent>(entity);
		const glm::mat4* pJoint = pPose ? pPose->FindJoint(joint) : nullptr;
		return pJoint ? world * *pJoint : world;
	}

	const glm::mat4* SkeletalPoseComponent::FindJoint(const std::string& name) const
	{
		const uint32 index = pSkeleton ? pSkeleton->Find(name) : Skeleton::NoJoint;
		return index < matrices.size() ? &matrices[index] : nullptr;
	}
}
