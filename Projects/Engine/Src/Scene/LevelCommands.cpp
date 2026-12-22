#include "PreCompiled.h"
#include "Scene/LevelCommands.h"

#include "Scene/Level.h"
#include "Scene/Systems.h"

namespace RS
{
	ECS::Entity LevelCommands::CreateEntity(const std::string& name, LayerId layer, ECS::Entity parent)
	{
		// Creating touches no component pool, so it is safe while iterating.
		const ECS::Entity entity = GetRegistry().Create();
		Defer([this, entity, name, layer, parent](Level& level)
			{
				if (level.InitEntity(entity, name, layer, parent))
					m_Created.push_back(entity);
				else
					level.GetRegistry().Destroy(entity);
			});
		return entity;
	}

	void LevelCommands::DestroyEntity(ECS::Entity entity)
	{
		Defer([entity](Level& level) { level.DestroyEntity(entity); });
	}

	void LevelCommands::Apply()
	{
		if (m_Changes.empty())
			return;

		std::vector<std::function<void(Level&)>> changes;
		changes.swap(m_Changes);
		for (std::function<void(Level&)>& change : changes)
			change(m_Level);

		// Their transforms were set after they were created. Parents come before their children.
		for (ECS::Entity entity : m_Created)
			TransformSystem::UpdateSubtree(GetRegistry(), entity);
		m_Created.clear();
	}

	ECS::Registry& LevelCommands::GetRegistry()
	{
		return m_Level.GetRegistry();
	}
}
