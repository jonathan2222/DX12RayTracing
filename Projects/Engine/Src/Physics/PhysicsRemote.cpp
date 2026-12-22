#include "PreCompiled.h"
#include "Physics/PhysicsRemote.h"

#include "Core/Remote/RemoteControl.h"
#include "Physics/PhysicsSystem.h"
#include "Scene/Level.h"
#include "Scene/SceneManager.h"
#include "Scene/SceneRemote.h"

#include <nlohmann/json.hpp>

#include <stdexcept>

namespace RS::PhysicsRemote
{
#if RS_REMOTE_CONTROL_ENABLED
	namespace
	{
		using json = nlohmann::json;

		Level& RequirePlayingLevel()
		{
			Level* pLevel = SceneManager::Get()->GetActiveLevel();
			if (!pLevel || !pLevel->IsPlaying())
				throw std::runtime_error("There is only physics while a level plays.");
			return *pLevel;
		}

		glm::vec3 ReadVec3(const json& params, const char* name)
		{
			const auto it = params.find(name);
			if (it == params.end() || !it->is_array() || it->size() != 3 || !std::all_of(it->begin(), it->end(), [](const json& v) { return v.is_number(); }))
				throw std::runtime_error(std::string("'") + name + "' must be three numbers.");
			return { (*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>() };
		}

		json ToJson(const glm::vec3& v) { return json{ v.x, v.y, v.z }; }
		json ToJson(const Level& level, ECS::Entity entity) { return json{ {"id", level.GetId(entity)}, {"name", level.GetEntityName(entity)} }; }

		json GetState(const json& params)
		{
			Level& level = RequirePlayingLevel();
			const PhysicsWorld& physics = PhysicsSystem::GetWorld(level);
			const PhysicsWorld::Stats stats = physics.GetStats();
			json result{ {"bodies", stats.bodies}, {"dynamicBodies", stats.dynamicBodies}, {"awakeBodies", stats.awakeBodies},
				{"triggers", stats.triggers}, {"touchingPairs", stats.touchingPairs} };
			if (params.contains("entity"))
			{
				const ECS::Entity entity = SceneRemote::ReadEntity(level, params["entity"]);
				json touching = json::array();
				for (ECS::Entity other : physics.GetTouching(entity))
				{
					if (level.IsValid(other))
						touching.push_back(ToJson(level, other));
				}
				result["entity"] = json{ {"id", level.GetId(entity)}, {"name", level.GetEntityName(entity)}, {"asleep", physics.IsAsleep(entity)}, {"touching", std::move(touching)} };
			}
			return result;
		}

		json Raycast(const json& params)
		{
			Level& level = RequirePlayingLevel();
			PhysicsFilter filter;
			filter.triggers = params.value("triggers", false);
			const float maxDistance = params.value("maxDistance", 1000.f);
			json hits = json::array();
			for (const RaycastHit& hit : PhysicsSystem::GetWorld(level).RaycastAll(ReadVec3(params, "origin"), ReadVec3(params, "direction"), maxDistance, filter))
			{
				if (!level.IsValid(hit.entity)) // Destroyed since the last step.
					continue;
				hits.push_back({ {"entity", ToJson(level, hit.entity)}, {"collider", ToJson(level, hit.collider)}, {"point", ToJson(hit.point)},
					{"normal", ToJson(hit.normal)}, {"distance", hit.distance} });
			}
			return json{ {"hits", std::move(hits)} };
		}
	}
#endif

	void RegisterCommands()
	{
#if RS_REMOTE_CONTROL_ENABLED
		RemoteControl::RegisterCommand({ "physics.state",
			"How many physics bodies the level that plays has, how many are awake, and how many pairs touch. With 'entity' also what "
			"that body touches and whether it is asleep (at rest).",
			R"({"type":"object","properties":{"entity":{"type":"integer","description":"The entity of a body or a trigger."}}})" },
			[](const json& params, RemoteControl::Reply reply) { reply.Ok(GetState(params)); });
		RemoteControl::RegisterCommand({ "physics.raycast",
			"What a ray hits in the level that plays, nearest first, one hit per body.",
			R"({"type":"object","properties":{"origin":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3},)"
			R"("direction":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3},"maxDistance":{"type":"number","description":"Default 1000."},)"
			R"("triggers":{"type":"boolean","description":"Also hit triggers. Default false."}},"required":["origin","direction"]})" },
			[](const json& params, RemoteControl::Reply reply) { reply.Ok(Raycast(params)); });
#endif
	}

	void UnregisterCommands()
	{
#if RS_REMOTE_CONTROL_ENABLED
		RemoteControl::UnregisterCommand("physics.state");
		RemoteControl::UnregisterCommand("physics.raycast");
#endif
	}
}
