#pragma once

/*
	The scene.* remote commands (see Core/Remote/RemoteControl.h): read and change the active level of the
	SceneManager. Entities are referred to by Level::GetId(), which undo and Stop keep, and layers by their id.
*/

#include "ECS/Entity.h"
#include "Scene/Components.h"

#include <nlohmann/json_fwd.hpp>

namespace RS
{
	class Level;

	namespace SceneRemote
	{
		void RegisterCommands();
		void UnregisterCommands();

		// Shared with other remote commands (the editor's) so they read entity and layer ids the same way.
		// Throw std::runtime_error when the id does not name a live entity or layer of 'level'.
		ECS::Entity ReadEntity(const Level& level, const nlohmann::json& value);
		LayerId ReadLayer(const Level& level, const nlohmann::json& value);
		nlohmann::json EntityToJson(Level& level, ECS::Entity entity, bool withComponents);
	}
}
