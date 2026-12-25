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

		void EndFade(AnimationLayerState& layer)
		{
			layer.previous = {};
			layer.previousPose.clear();
			layer.fadeTime = layer.fadeLength = 0.f;
		}

		// Before 'current' changes to another animation, or to none.
		void BeginFade(AnimationLayerState& layer, bool isBase, float seconds)
		{
			const bool isUnseen = layer.current.pClip && layer.current.isNew;
			const bool isFading = layer.fadeLength > 0.f;
			// Nobody wants to see the arms come down from the bind pose: without an animation before it, layer 0 does not fade.
			if (!(seconds > 0.f) || (isBase && !isFading && !layer.current.pClip))
			{
				EndFade(layer);
				return;
			}
			if (isFading && isUnseen && layer.fadeTime == 0.f)
			{
				// Two in one frame: it still fades from what was there before the first.
			}
			else if (isFading || isUnseen)
			{
				if (isBase && layer.result.empty())
				{
					EndFade(layer);
					return;
				}
				layer.previousPose = layer.result;
				layer.previous = {};
			}
			else
			{
				layer.previous = std::move(layer.current);
				layer.previousPose.clear();
			}
			layer.fadeTime = 0.f;
			layer.fadeLength = seconds;
		}

		void AdvanceLayer(AnimationLayerState& layer, bool isBase, float seconds, float speed)
		{
			// The fade starts together with the animation, in the frame after the one with its first pose.
			if (layer.fadeLength > 0.f && !(layer.current.pClip && layer.current.isNew))
				layer.fadeTime += seconds;
			if (layer.fadeTime >= layer.fadeLength)
				EndFade(layer);
			Advance(layer.previous, seconds * speed * layer.previous.speed);
			Advance(layer.current, seconds * speed * layer.current.speed);
			if (!isBase && layer.current.isFinished)
			{
				BeginFade(layer, false, layer.fadeOut);
				layer.current = {};
				layer.hasEnded = true;
			}
		}

		// The pose of 'playback' in 'pose'. Joints that it does not move stay as in 'below'.
		void Sample(const AnimationPlayback& playback, const std::vector<JointPose>& below, std::vector<JointPose>& pose)
		{
			pose = below;
			if (playback.pClip)
				playback.pClip->Sample(playback.time, playback.skeletonJoints, pose);
		}

		// Puts the layer over what is in 'pose'.
		void ApplyLayer(AnimationLayerState& layer, bool isBase, std::vector<JointPose>& pose)
		{
			const bool isFading = layer.fadeLength > 0.f;
			if ((!layer.current.pClip && !isFading) || (!isBase && layer.mask.size() != pose.size()))
			{
				layer.result.clear();
				return;
			}
			static thread_local std::vector<JointPose> s_From, s_To;
			Sample(layer.current, pose, s_To);
			if (isFading && layer.previousPose.empty())
				Sample(layer.previous, pose, s_From);
			const std::vector<JointPose>& from = layer.previousPose.empty() ? s_From : layer.previousPose;
			const float t = isFading ? glm::smoothstep(0.f, 1.f, layer.fadeTime / layer.fadeLength) : 1.f;
			for (size_t joint = 0; joint < pose.size(); ++joint)
			{
				if (isBase || layer.mask[joint])
					pose[joint] = isFading ? Blend(from[joint], s_To[joint], t) : s_To[joint];
			}
			layer.result = pose;
		}

		void MakePose(AnimatorStateComponent& state, SkeletalPoseComponent& pose)
		{
			const Skeleton& skeleton = *state.pSkeleton;
			pose.pSkeleton = state.pSkeleton;
			pose.joints.resize(skeleton.joints.size());
			for (size_t joint = 0; joint < pose.joints.size(); ++joint)
				pose.joints[joint] = skeleton.joints[joint].bindPose;
			for (size_t i = 0; i < state.layers.size(); ++i)
				ApplyLayer(state.layers[i], i == 0, pose.joints);
			skeleton.GetModelMatrices(pose.joints, pose.matrices);
		}
	}

	namespace
	{
		// Not while the game is paused.
		bool IsEditing(const ECS::SystemContext& context)
		{
			return !context.isPlaying && !(context.pLevel && context.pLevel->IsPlaying());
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
		AnimationLayerState& layer = state.layers[params.layer];
		BeginFade(layer, params.layer == 0, params.fade);
		layer.animation = animation;
		layer.fadeOut = params.fade;
		layer.hasEnded = false;
		layer.isMissing = false;
		AnimationPlayback& current = layer.current = {};
		current.pSet = pSet;
		current.pClip = pSet->Find(animation);
		current.skeletonJoints = current.pClip->FindJoints(*state.pSkeleton);
		current.speed = params.speed;
		current.loop = params.loop;
		const float skipped = glm::clamp(params.time, 0.f, current.pClip->length);
		current.time = animator.speed * params.speed < 0.f ? current.pClip->length - skipped : skipped;
		current.isRunning = true;
		return true;
	}

	void AnimationSystem::PrepareLayers(const std::string& mesh, const AnimatorComponent& animator, AnimatorStateComponent& state, bool hasNewSkeleton)
	{
		if (animator.layers.size() + 1 > MaxLayers)
			LogOnce(std::format("AnimationSystem: an Animator has {} layers, and only the first {} are used.", animator.layers.size(), MaxLayers - 1));
		state.layers.resize(std::min(animator.layers.size() + 1, (size_t)MaxLayers));
		for (size_t i = 1; i < state.layers.size(); ++i)
		{
			AnimationLayerState& layer = state.layers[i];
			const std::string& joint = animator.layers[i - 1];
			if (layer.joint == joint && !hasNewSkeleton)
				continue;
			layer.joint = joint;
			layer.mask.clear();
			const uint32 root = state.pSkeleton && !joint.empty() ? state.pSkeleton->Find(joint) : Skeleton::NoJoint;
			if (root != Skeleton::NoJoint)
			{
				layer.mask.resize(state.pSkeleton->joints.size(), 0);
				layer.mask[root] = 1;
				for (size_t j = root + 1; j < layer.mask.size(); ++j) // Parents come first.
				{
					const uint32 parent = state.pSkeleton->joints[j].parent;
					layer.mask[j] = parent != Skeleton::NoJoint && layer.mask[parent];
				}
			}
			else if (state.pSkeleton && !joint.empty())
			{
				LogOnce(std::format("AnimationSystem: the mesh '{}' has no joint '{}' for a layer. The layer does nothing.", mesh, joint));
			}
		}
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
		const std::string mesh = GetMesh(registry, entity);
		const std::shared_ptr<const AnimationSet> pMeshSet = Animations::Get(mesh);
		const std::shared_ptr<const Skeleton> pSkeleton = pMeshSet ? pMeshSet->pSkeleton : nullptr;
		const bool hasNewSkeleton = pState->pSkeleton != pSkeleton;
		pState->pSkeleton = pSkeleton;
		if (hasNewSkeleton)
		{
			for (AnimationLayerState& layer : pState->layers)
			{
				EndFade(layer);
				layer.result.clear();
			}
		}
		PrepareLayers(mesh, *pAnimator, *pState, hasNewSkeleton);

		// A name that was wrong can be right by now: a file was added or has changed.
		const bool isFound = pState->isStartMissing && pSkeleton && FindSet(mesh, *pAnimator, pState->start);
		const bool isStart = isNew || isFound || pState->start != pAnimator->animation; // Or changed in Properties.
		if (isStart)
		{
			AnimationLayerState& layer = pState->layers[0];
			pState->start = pAnimator->animation;
			layer = {};
			pState->isStartMissing = !pState->start.empty() && !Start(registry, entity, *pState, pState->start, { .loop = pAnimator->loop });
			layer.current.isRunning = layer.current.pClip && (isPreview ? pState->isPreviewPlaying : pAnimator->playOnStart);
		}
		for (uint32 i = isStart ? 1 : 0; i < (uint32)pState->layers.size(); ++i)
		{
			AnimationLayerState& layer = pState->layers[i];
			if (!layer.current.pClip && !layer.isMissing)
				continue;
			if (!hasNewSkeleton && FindSet(mesh, *pAnimator, layer.animation) == layer.current.pSet)
				continue;
			// The same animation of the new files, from where it was.
			const std::string animation = layer.animation;
			const AnimationPlayback before = layer.current;
			const float fadeOut = layer.fadeOut;
			if (Start(registry, entity, *pState, animation, { .layer = i, .loop = before.loop, .speed = before.speed }))
			{
				layer.current.time = std::min(before.time, layer.current.pClip->length);
				layer.current.isRunning = before.isRunning;
				layer.current.isFinished = before.isFinished;
				layer.current.isNew = before.isNew;
				layer.fadeOut = fadeOut;
			}
			else
			{
				EndFade(layer);
				layer.current.pSet = nullptr;	// Keeps how it was played, for when it is there again.
				layer.current.pClip = nullptr;
				layer.isMissing = true;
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
		const bool isPreview = IsEditing(context);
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
					if (advance || state.isPreviewPlaying)
					{
						const float speed = registry.TryGet<AnimatorComponent>(skinned[i])->speed;
						for (size_t layer = 0; layer < state.layers.size(); ++layer)
							AdvanceLayer(state.layers[layer], layer == 0, context.deltaTime, speed);
					}
					MakePose(state, pose);
				}
			});
		CheckAttachments(registry);
	}

	bool AnimationSystem::Play(const ECS::SystemContext& context, ECS::Entity entity, const std::string& animation, const AnimationParams& params)
	{
		AnimationSystem* pSystem = context.pLevel ? context.pLevel->GetSystems().Get<AnimationSystem>() : nullptr;
		AnimatorStateComponent* pState = pSystem && context.registry.IsValid(entity) ? pSystem->Prepare(context.registry, entity, IsEditing(context)) : nullptr;
		if (!pState)
			return false;
		if (params.layer >= pState->layers.size())
		{
			pSystem->LogOnce(std::format("AnimationSystem: cannot play '{}' in layer {}: the Animator of '{}' has no such layer.", animation, params.layer, GetMesh(context.registry, entity)));
			return false;
		}
		AnimationLayerState& layer = pState->layers[params.layer];
		AnimationPlayback& current = layer.current;
		if (current.pClip && layer.animation == animation && !params.restart)
		{
			current.loop = params.loop;
			current.speed = params.speed;
			layer.fadeOut = params.fade;
			current.isRunning = true;	// It may have waited for this.
			if (params.loop)
				current.isFinished = false;
			return true;
		}
		return pSystem->Start(context.registry, entity, *pState, animation, params);
	}

	void AnimationSystem::Stop(const ECS::SystemContext& context, ECS::Entity entity, const AnimationStopParams& params)
	{
		AnimatorStateComponent* pState = context.registry.IsValid(entity) ? context.registry.TryGet<AnimatorStateComponent>(entity) : nullptr;
		if (!pState || params.layer >= pState->layers.size())
			return;
		AnimationLayerState& layer = pState->layers[params.layer];
		if (layer.current.pClip)	// Else it fades out already.
			BeginFade(layer, params.layer == 0, params.fade);
		else if (!(params.fade > 0.f))
			EndFade(layer);
		layer.current = {};
		layer.animation.clear();
		layer.hasEnded = layer.isMissing = false;
		if (params.layer == 0)
			pState->isStartMissing = false;
	}

	namespace
	{
		const AnimationLayerState* FindLayer(const ECS::SystemContext& context, ECS::Entity entity, uint32 layer)
		{
			const AnimatorStateComponent* pState = context.registry.TryGet<AnimatorStateComponent>(entity);
			return pState && layer < pState->layers.size() ? &pState->layers[layer] : nullptr;
		}
	}

	bool AnimationSystem::IsFinished(const ECS::SystemContext& context, ECS::Entity entity, uint32 layer)
	{
		const AnimationLayerState* pLayer = FindLayer(context, entity, layer);
		return pLayer && (pLayer->hasEnded || pLayer->current.isFinished);
	}

	std::string AnimationSystem::GetAnimation(const ECS::SystemContext& context, ECS::Entity entity, uint32 layer)
	{
		const AnimationLayerState* pLayer = FindLayer(context, entity, layer);
		return pLayer ? pLayer->animation : std::string();
	}

	void AnimationSystem::SetPreview(Level& level, ECS::Entity entity, bool isPlaying)
	{
		ECS::Registry& registry = level.GetRegistry();
		AnimationSystem* pSystem = level.GetSystems().Get<AnimationSystem>();
		if (!pSystem || level.IsPlaying() || !registry.IsValid(entity) || !registry.Has<AnimatorComponent>(entity))
			return;
		registry.Remove<AnimatorStateComponent>(entity);
		AnimatorStateComponent& state = *pSystem->Prepare(registry, entity, true);
		state.isPreviewPlaying = isPlaying;
		state.layers[0].current.isRunning = isPlaying && state.layers[0].current.pClip;
	}

	bool AnimationSystem::IsPreviewing(const ECS::Registry& registry, ECS::Entity entity)
	{
		const AnimatorStateComponent* pState = registry.TryGet<AnimatorStateComponent>(entity);
		return pState && pState->isPreviewPlaying;
	}

	std::vector<std::string> AnimationSystem::GetAnimationNames(const ECS::Registry& registry, ECS::Entity entity)
	{
		std::vector<std::string> names;
		const auto add = [&](const std::string& file)
			{
				const std::shared_ptr<const AnimationSet> pSet = Animations::Get(file);
				for (size_t i = 0; pSet && i < pSet->clips.size(); ++i)
				{
					if (std::find(names.begin(), names.end(), pSet->clips[i].name) == names.end())	// The first one plays.
						names.push_back(pSet->clips[i].name);
				}
			};
		add(GetMesh(registry, entity));
		if (const AnimatorComponent* pAnimator = registry.TryGet<AnimatorComponent>(entity))
		{
			for (const std::string& file : pAnimator->animationFiles)
				add(file);
		}
		return names;
	}

	std::shared_ptr<const Skeleton> AnimationSystem::GetSkeleton(const ECS::Registry& registry, ECS::Entity entity)
	{
		const std::shared_ptr<const AnimationSet> pSet = Animations::Get(GetMesh(registry, entity));
		return pSet ? pSet->pSkeleton : nullptr;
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
