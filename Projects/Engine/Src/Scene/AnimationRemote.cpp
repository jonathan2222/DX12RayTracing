#include "PreCompiled.h"
#include "Scene/AnimationRemote.h"

#include "Core/Remote/RemoteControl.h"
#include "Scene/AnimationSystem.h"
#include "Scene/Level.h"
#include "Scene/SceneManager.h"
#include "Scene/SceneRemote.h"

#include <nlohmann/json.hpp>

#include <stdexcept>

namespace RS::AnimationRemote
{
#if RS_REMOTE_CONTROL_ENABLED
	namespace
	{
		using json = nlohmann::json;

		Level& RequireLevel()
		{
			Level* pLevel = SceneManager::Get()->GetActiveLevel();
			if (!pLevel)
				throw std::runtime_error("No level is open.");
			return *pLevel;
		}

		ECS::Entity ReadAnimated(const Level& level, const json& params)
		{
			const ECS::Entity entity = SceneRemote::ReadEntity(level, params.at("entity"));
			if (!level.GetRegistry().Has<AnimatorComponent>(entity))
				throw std::runtime_error("The entity has no Animator component.");
			return entity;
		}

		json LayersToJson(const ECS::Registry& registry, ECS::Entity entity)
		{
			json layers = json::array();
			const AnimatorStateComponent* pState = registry.TryGet<AnimatorStateComponent>(entity);
			for (size_t i = 0; pState && i < pState->layers.size(); ++i)
			{
				const AnimationLayerState& layer = pState->layers[i];
				json result{ {"layer", i}, {"animation", layer.animation}, {"isRunning", layer.current.pClip && layer.current.isRunning && !layer.current.isFinished},
					{"isFinished", layer.hasEnded || layer.current.isFinished}, {"isFading", layer.fadeLength > 0.f} };
				if (i > 0)
					result["joint"] = layer.joint;
				if (layer.current.pClip)
				{
					result["time"] = layer.current.time;
					result["length"] = layer.current.pClip->length;
					result["speed"] = layer.current.speed;
					result["loop"] = layer.current.loop;
				}
				layers.push_back(std::move(result));
			}
			return layers;
		}

		json StateToJson(Level& level, ECS::Entity entity, bool withJoints)
		{
			const ECS::Registry& registry = level.GetRegistry();
			json result{ {"id", level.GetId(entity)}, {"name", level.GetEntityName(entity)}, {"layers", LayersToJson(registry, entity)},
				{"animations", AnimationSystem::GetAnimationNames(registry, entity)}, {"isPreviewing", AnimationSystem::IsPreviewing(registry, entity)} };
			if (withJoints)
			{
				const ECS::SystemContext context{ level.GetRegistry(), 0.f, level.IsPlaying(), &level };
				json joints = json::array();
				if (const std::shared_ptr<const Skeleton> pSkeleton = AnimationSystem::GetSkeleton(registry, entity))
				{
					for (const Skeleton::Joint& joint : pSkeleton->joints)
					{
						const glm::vec3 position(AnimationSystem::GetJointMatrix(context, entity, joint.name)[3]);
						joints.push_back({ {"name", joint.name}, {"parent", joint.parent != Skeleton::NoJoint ? json(pSkeleton->joints[joint.parent].name) : json()},
							{"position", { position.x, position.y, position.z }} });
					}
				}
				result["joints"] = std::move(joints);
			}
			return result;
		}

		json GetState(const json& params)
		{
			Level& level = RequireLevel();
			const bool withJoints = params.value("joints", false);
			if (params.contains("entity"))
				return StateToJson(level, ReadAnimated(level, params), withJoints);
			json entities = json::array();
			for (const ECS::Entity entity : level.GetRegistry().GetEntitiesWith<AnimatorComponent>())
				entities.push_back(StateToJson(level, entity, withJoints));
			return json{ {"entities", std::move(entities)} };
		}

		json Play(const json& params)
		{
			Level& level = RequireLevel();
			const ECS::Entity entity = ReadAnimated(level, params);
			AnimationParams play;
			play.layer = params.value("layer", play.layer);
			play.fade = params.value("fade", play.fade);
			play.loop = params.value("loop", play.loop);
			play.speed = params.value("speed", play.speed);
			play.restart = params.value("restart", play.restart);
			const std::string animation = params.contains("animation") && !params["animation"].is_null() ? params["animation"].get<std::string>() : std::string();
			if (play.layer > std::min(level.GetRegistry().Get<AnimatorComponent>(entity).layers.size(), (size_t)AnimationSystem::MaxLayers - 1))
				throw std::runtime_error("The Animator has no such layer. Its Layers field adds them.");
			if (!animation.empty())
			{
				const std::vector<std::string> names = AnimationSystem::GetAnimationNames(level.GetRegistry(), entity);
				if (std::find(names.begin(), names.end(), animation) == names.end())
					throw std::runtime_error("There is no animation '" + animation + "' for the entity. animation.state lists those there are.");
			}

			const bool isEditing = !level.IsPlaying();
			if (isEditing && !params.value("preview", true))
			{
				AnimationSystem::SetPreview(level, entity, false);
				return StateToJson(level, entity, false);
			}
			if (isEditing && !AnimationSystem::IsPreviewing(level.GetRegistry(), entity))
				AnimationSystem::SetPreview(level, entity, true);
			const ECS::SystemContext context{ level.GetRegistry(), 0.f, level.IsPlaying(), &level };
			if (animation.empty())
				AnimationSystem::Stop(context, entity, { .layer = play.layer, .fade = play.fade });
			else if (!AnimationSystem::Play(context, entity, animation, play))
				throw std::runtime_error("It could not be played. The log says why.");
			return StateToJson(level, entity, false);
		}
	}
#endif

	void RegisterCommands()
	{
#if RS_REMOTE_CONTROL_ENABLED
		RemoteControl::RegisterCommand({ "animation.state",
			"What entities with an Animator play: per layer the animation, its time and length in seconds, and whether it fades or has "
			"ended, and the names of the animations there are. Without 'entity': all of them. With 'joints' also each joint, its parent "
			"and its position in the world.",
			R"({"type":"object","properties":{"entity":{"type":"integer"},"joints":{"type":"boolean","description":"Default false."}}})" },
			[](const json& params, RemoteControl::Reply reply) { reply.Ok(GetState(params)); });
		RemoteControl::RegisterCommand({ "animation.play",
			"Plays an animation in a layer of an entity's Animator, or stops what the layer plays if 'animation' is null or left out. "
			"Layer 0 is the whole body, and each joint in the Animator's Layers adds one. While a level is edited it is a preview, which does not "
			"change the level; 'preview' false ends it. The game can play something else right after. The answer is that of animation.state.",
			R"({"type":"object","properties":{"entity":{"type":"integer"},"animation":{"type":["string","null"]},"layer":{"type":"integer","minimum":0,"description":"Default 0."},)"
			R"("fade":{"type":"number","description":"Seconds. Default 0."},"loop":{"type":"boolean","description":"Default true."},"speed":{"type":"number","description":"Default 1."},)"
			R"("restart":{"type":"boolean","description":"Also if it plays already. Default false."},"preview":{"type":"boolean"}},"required":["entity"]})" },
			[](const json& params, RemoteControl::Reply reply) { reply.Ok(Play(params)); });
#endif
	}

	void UnregisterCommands()
	{
#if RS_REMOTE_CONTROL_ENABLED
		RemoteControl::UnregisterCommand("animation.state");
		RemoteControl::UnregisterCommand("animation.play");
#endif
	}
}
