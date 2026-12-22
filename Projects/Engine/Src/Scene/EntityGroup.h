#pragma once

#include "Scene/Level.h"

#include <nlohmann/json_fwd.hpp>

#include <optional>
#include <string>
#include <vector>

// Changes to several entities at once, as the editor makes them on its selection. What is below an entity goes with it.
namespace RS::EntityGroup
{
	// The entities that are not below another one of them, in draw order. Without those that are not in the level.
	std::vector<ECS::Entity> GetTopmost(const Level& level, const std::vector<ECS::Entity>& entities);

	// Makes them the last children of 'parent', or the last roots of 'layer' if it is null. With neither, those that have a
	// parent become roots of the layer they are in. Leaves out what belongs to a prefab instance, and what 'parent' is or is
	// below. Returns those that moved.
	std::vector<ECS::Entity> Move(Level& level, const std::vector<ECS::Entity>& entities, ECS::Entity parent, LayerId layer);
	void Destroy(Level& level, const std::vector<ECS::Entity>& entities);

	/*
		Copy and paste, as text for the clipboard:

			{ "format": "RSEntities", "version": 1, "entities": [ { "world": [16 numbers], "entity": { as in a level file } } ] }
	*/
	std::string Copy(Level& level, const std::vector<ECS::Entity>& entities);
	// A quick look that does not check all of it.
	bool CanPaste(const std::string& text);

	struct PasteTarget
	{
		ECS::Entity					parent;
		LayerId						layer = InvalidLayerId;	// If there is no parent.
		std::optional<glm::vec3>	position;				// Moves the middle of the group there, in the world.
	};
	// Adds the entities last below the target, where they were in the world. UI keeps its settings instead.
	//
	// An entity keeps its id if the level does not have it. References between the entities refer to the new ones. Other
	// references stay if the level has what they refer to, and are cleared otherwise.
	//
	// Returns the topmost of the new ones. If the text is broken there are none, 'pError' tells why, and nothing changed.
	std::vector<ECS::Entity> Paste(Level& level, const std::string& text, const PasteTarget& target, std::string* pError = nullptr);
}
