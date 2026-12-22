#include "PreCompiled.h"
#include "ECS/Registry.h"

#include <algorithm>

namespace RS::ECS
{
	Entity Registry::Create()
	{
		uint32 index;
		if (!m_FreeIndices.empty())
		{
			index = m_FreeIndices.back();
			m_FreeIndices.pop_back();
		}
		else
		{
			index = (uint32)m_Generations.size();
			m_Generations.push_back(0);
			m_Alive.push_back(0);
		}
		m_Alive[index] = 1;
		++m_AliveCount;
		return Entity{ index, m_Generations[index] };
	}

	void Registry::Destroy(Entity entity)
	{
		if (!IsValid(entity))
			return;

		for (std::unique_ptr<IComponentPool>& pPool : m_Pools)
		{
			if (pPool)
				pPool->Remove(entity);
		}

		m_Alive[entity.index] = 0;
		++m_Generations[entity.index];
		m_FreeIndices.push_back(entity.index);
		--m_AliveCount;
	}

	bool Registry::IsValid(Entity entity) const
	{
		return entity.index < m_Generations.size() && m_Alive[entity.index] && m_Generations[entity.index] == entity.generation;
	}

	void Registry::Clear()
	{
		for (std::unique_ptr<IComponentPool>& pPool : m_Pools)
		{
			if (pPool)
				pPool->Clear();
		}

		// Keep the generations so old handles stay invalid.
		m_FreeIndices.clear();
		for (uint32 index = (uint32)m_Generations.size(); index-- > 0;)
		{
			if (m_Alive[index])
				++m_Generations[index];
			m_Alive[index] = 0;
			m_FreeIndices.push_back(index);
		}
		m_AliveCount = 0;
	}

	bool Registry::Has(Entity entity, ComponentTypeId type) const
	{
		IComponentPool* pPool = FindPool(type);
		return pPool && pPool->Has(entity);
	}

	bool Registry::Remove(Entity entity, ComponentTypeId type)
	{
		IComponentPool* pPool = FindPool(type);
		return pPool && pPool->Remove(entity);
	}

	void* Registry::GetRaw(Entity entity, ComponentTypeId type)
	{
		IComponentPool* pPool = FindPool(type);
		return pPool ? pPool->GetRaw(entity) : nullptr;
	}

	void Registry::CopyComponents(Entity source, Entity dest, std::span<const ComponentTypeId> exclude)
	{
		if (!IsValid(source) || !IsValid(dest))
			return;

		for (ComponentTypeId type = 0; type < (ComponentTypeId)m_Pools.size(); ++type)
		{
			if (!m_Pools[type] || std::find(exclude.begin(), exclude.end(), type) != exclude.end())
				continue;
			m_Pools[type]->CopyTo(source, dest);
		}
	}

	void Registry::CopyComponentsTo(Registry& destRegistry, Entity source, Entity dest, std::span<const ComponentTypeId> exclude) const
	{
		if (!IsValid(source) || !destRegistry.IsValid(dest))
			return;

		for (ComponentTypeId type = 0; type < (ComponentTypeId)m_Pools.size(); ++type)
		{
			if (!m_Pools[type] || !m_Pools[type]->Has(source) || std::find(exclude.begin(), exclude.end(), type) != exclude.end())
				continue;
			if (type >= destRegistry.m_Pools.size())
				destRegistry.m_Pools.resize((size_t)type + 1);
			if (!destRegistry.m_Pools[type])
				destRegistry.m_Pools[type] = m_Pools[type]->MakeEmpty();
			m_Pools[type]->CopyTo(source, *destRegistry.m_Pools[type], dest);
		}
	}

	IComponentPool* Registry::FindPool(ComponentTypeId type) const
	{
		return type < m_Pools.size() ? m_Pools[type].get() : nullptr;
	}
}
