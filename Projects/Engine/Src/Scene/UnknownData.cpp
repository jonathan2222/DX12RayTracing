#include "PreCompiled.h"
#include "Scene/UnknownData.h"

#include "Scene/ComponentReflection.h"

namespace RS::UnknownData
{
	namespace
	{
		void RemoveIfEmpty(ECS::Registry& registry, ECS::Entity entity)
		{
			const UnknownDataComponent* pUnknown = registry.TryGet<UnknownDataComponent>(entity);
			if (pUnknown && pUnknown->components.empty() && pUnknown->fields.empty())
				registry.Remove<UnknownDataComponent>(entity);
		}
	}

	std::vector<std::string> GetComponentNames(const ECS::Registry& registry, ECS::Entity entity)
	{
		std::vector<std::string> names;
		if (const UnknownDataComponent* pUnknown = registry.TryGet<UnknownDataComponent>(entity))
		{
			for (auto it = pUnknown->components.begin(); it != pUnknown->components.end(); ++it)
				names.push_back(it.key());
		}
		return names;
	}

	bool RemoveComponent(ECS::Registry& registry, ECS::Entity entity, const ComponentInfo& info)
	{
		if (UnknownDataComponent* pUnknown = registry.TryGet<UnknownDataComponent>(entity))
		{
			pUnknown->fields.erase(info.name);
			RemoveIfEmpty(registry, entity);
		}
		return registry.Remove(entity, info.typeId);
	}

	bool RemoveUnknownComponent(ECS::Registry& registry, ECS::Entity entity, const std::string& name)
	{
		UnknownDataComponent* pUnknown = registry.TryGet<UnknownDataComponent>(entity);
		if (!pUnknown || pUnknown->components.erase(name) == 0)
			return false;
		RemoveIfEmpty(registry, entity);
		return true;
	}
}
