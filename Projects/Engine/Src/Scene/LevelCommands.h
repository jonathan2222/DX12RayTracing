#pragma once

#include "ECS/Registry.h"
#include "Scene/Components.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace RS
{
	class Level;

	/*
		Changes to a level that wait until no system is iterating over it. Use it to create and destroy entities, and to add
		and remove components, from inside Registry::Each:

			LevelCommands& commands = context.pLevel->GetCommands();
			context.registry.Each<Gun, TransformComponent>([&](ECS::Entity entity, Gun& gun, TransformComponent& transform)
				{
					ECS::Entity bullet = commands.CreateEntity("Bullet", context.pLevel->GetLayerOf(entity));
					commands.Add<TransformComponent>(bullet, { .position = transform.position });
				});

		The level applies them after every phase of an update (ECS::SystemPhase), in the order they were made. Changes made
		while they are applied wait for the next time. A change to an entity that is gone by then is skipped, so it is fine
		to destroy one twice.

		Not thread safe.
	*/
	class LevelCommands
	{
	public:
		explicit LevelCommands(Level& level) : m_Level(level) {}
		LevelCommands(const LevelCommands&) = delete;
		LevelCommands& operator=(const LevelCommands&) = delete;

		// Like Level::CreateEntity. The handle and its reference (Level::GetRef) can be stored and used in other commands
		// right away, but the entity has no components and is not in the level (Level::IsValid) until the changes are
		// applied. If the parent or layer is gone by then, the entity is not created and the handle becomes invalid.
		ECS::Entity CreateEntity(const std::string& name, LayerId layer, ECS::Entity parent = ECS::NullEntity);
		// Places a prefab (Scene/Prefab.h), at its own position unless one is given. Like CreateEntity, the entity is empty
		// until the changes are applied. Components that are added to it replace the prefab's. Null, with an error in the
		// log, if the prefab cannot be loaded. It is loaded the first time it is used.
		ECS::Entity SpawnPrefab(const std::string& prefab, LayerId layer, std::optional<glm::vec3> position = std::nullopt,
			ECS::Entity parent = ECS::NullEntity);
		// Destroys the entity and all of its descendants.
		void DestroyEntity(ECS::Entity entity);

		// Adds the component, or replaces it if the entity has one by then.
		template<typename T>
		void Add(ECS::Entity entity, T component = {});
		template<typename T>
		void Remove(ECS::Entity entity);

		// Any other change, such as moving an entity to another parent.
		void Defer(std::function<void(Level&)> change) { m_Changes.push_back(std::move(change)); }

		bool IsEmpty() const { return m_Changes.empty(); }
		// Makes the changes. Called by the level; do not call it from a system.
		void Apply();

	private:
		ECS::Registry& GetRegistry();

		Level&									m_Level;
		std::vector<std::function<void(Level&)>> m_Changes;
		std::vector<ECS::Entity>				m_Created;	// Their world transforms are computed at the end of Apply.
	};

	template<typename T>
	inline void LevelCommands::Add(ECS::Entity entity, T component)
	{
		Defer([this, entity, component = std::move(component)](Level&) mutable
			{
				if (GetRegistry().IsValid(entity))
					GetRegistry().Add<T>(entity, std::move(component));
			});
	}

	template<typename T>
	inline void LevelCommands::Remove(ECS::Entity entity)
	{
		Defer([this, entity](Level&) { GetRegistry().Remove<T>(entity); });
	}
}
