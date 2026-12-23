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

		void Advance(AnimatorStateComponent& state, float seconds)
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
		state.pSet = pSet;
		state.pClip = pSet->Find(animation);
		state.skeletonJoints = state.pClip->FindJoints(*state.pSkeleton);
		state.animation = animation;
		state.speed = params.speed;
		state.loop = params.loop;
		state.time = animator.speed * params.speed < 0.f ? state.pClip->length : 0.f;
		state.isRunning = true;
		state.isFinished = false;
		state.isNew = true;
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

		// A name that was wrong can be right by now: a file was added or has changed.
		const bool isFound = pState->animation.empty() && !pState->start.empty() && pSkeleton && FindSet(GetMesh(registry, entity), *pAnimator, pState->start);
		if (isNew || isFound || pState->start != pAnimator->animation) // Or changed in Properties.
		{
			pState->start = pAnimator->animation;
			pState->pSet = nullptr;
			pState->pClip = nullptr;
			pState->animation.clear();
			if (!pState->start.empty() && Start(registry, entity, *pState, pState->start, { .loop = pAnimator->loop }))
				pState->isRunning = pAnimator->playOnStart && !isPreview;
		}
		else if (!pState->animation.empty() && (hasNewSkeleton || FindSet(GetMesh(registry, entity), *pAnimator, pState->animation) != pState->pSet))
		{
			// The same animation of the new files, from where it was.
			const AnimatorStateComponent before = *pState;
			if (Start(registry, entity, *pState, before.animation, { .loop = before.loop, .speed = before.speed }))
			{
				pState->time = std::min(before.time, pState->pClip->length);
				pState->isRunning = before.isRunning;
				pState->isFinished = before.isFinished;
				pState->isNew = before.isNew;
			}
			else
			{
				pState->pSet = nullptr;
				pState->pClip = nullptr;
			}
		}
		return pState;
	}

	void AnimationSystem::Update(const ECS::SystemContext& context)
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
					if (context.isPlaying)
						Advance(state, context.deltaTime * registry.TryGet<AnimatorComponent>(skinned[i])->speed * state.speed);
					pose.pSkeleton = state.pSkeleton;
					pose.joints.resize(state.pSkeleton->joints.size());
					for (size_t joint = 0; joint < pose.joints.size(); ++joint)
						pose.joints[joint] = state.pSkeleton->joints[joint].bindPose;
					if (state.pClip)
						state.pClip->Sample(state.time, state.skeletonJoints, pose.joints);
					state.pSkeleton->GetModelMatrices(pose.joints, pose.matrices);
				}
			});
	}

	bool AnimationSystem::Play(const ECS::SystemContext& context, ECS::Entity entity, const std::string& animation, const AnimationParams& params)
	{
		AnimationSystem* pSystem = context.pLevel ? context.pLevel->GetSystems().Get<AnimationSystem>() : nullptr;
		AnimatorStateComponent* pState = pSystem && context.registry.IsValid(entity) ? pSystem->Prepare(context.registry, entity, false) : nullptr;
		if (!pState)
			return false;
		if (pState->pClip && pState->animation == animation && !params.restart)
		{
			pState->loop = params.loop;
			pState->speed = params.speed;
			pState->isRunning = true;	// It may have waited for this.
			if (params.loop)
				pState->isFinished = false;
			return true;
		}
		return pSystem->Start(context.registry, entity, *pState, animation, params);
	}

	bool AnimationSystem::IsFinished(const ECS::SystemContext& context, ECS::Entity entity)
	{
		const AnimatorStateComponent* pState = context.registry.TryGet<AnimatorStateComponent>(entity);
		return pState && pState->isFinished;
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
		const uint32 index = pPose && pPose->pSkeleton ? pPose->pSkeleton->Find(joint) : Skeleton::NoJoint;
		return index < (pPose ? pPose->matrices.size() : 0) ? world * pPose->matrices[index] : world;
	}
}
