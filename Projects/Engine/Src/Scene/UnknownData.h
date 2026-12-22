#pragma once

#include "ECS/Registry.h"

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

namespace RS
{
	struct ComponentInfo;

	// What a level file had for an entity that this build does not know: components of a game module that is not linked,
	// or fields that were removed. Kept so that saving the level (and undo) does not lose it. Not reflected: only
	// LevelSerializer, the Properties panel and the remote commands look at it.
	struct UnknownDataComponent
	{
		nlohmann::json components = nlohmann::json::object();	// Component name -> its JSON, whole.
		nlohmann::json fields = nlohmann::json::object();		// Known component name -> { unknown field name -> value }.
	};

	namespace UnknownData
	{
		// The names of the entity's unknown components, sorted.
		std::vector<std::string> GetComponentNames(const ECS::Registry& registry, ECS::Entity entity);
		// Removes a component and the unknown fields kept for it, so they do not return if it is added again. Use this
		// instead of Registry::Remove for what the user removes. False if the entity does not have the component.
		bool RemoveComponent(ECS::Registry& registry, ECS::Entity entity, const ComponentInfo& info);
		// Removes an unknown component. False if the entity does not have it.
		bool RemoveUnknownComponent(ECS::Registry& registry, ECS::Entity entity, const std::string& name);
	}
}
