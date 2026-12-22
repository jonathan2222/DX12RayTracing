#pragma once

#include "Defines.h"
#include "ECS/ComponentPool.h"

#include <memory>
#include <span>
#include <tuple>

namespace RS::ECS
{
	/*
		Owns the entities and their components.

			ECS::Registry registry;
			ECS::Entity e = registry.Create();
			registry.Add<Position>(e, Position{ 1.f, 2.f });
			registry.Add<Velocity>(e);

			registry.Each<Position, Velocity>([&](ECS::Entity entity, Position& p, Velocity& v) { p.x += v.x * dt; });

		Components are plain structs; any copyable type works. Each type gets its own pool (a sparse set). Pointers and
		references to components are invalidated when a component of the same type is added or removed.

		Not thread safe.
	*/
	class Registry
	{
	public:
		Registry() = default;
		Registry(const Registry&) = delete;
		Registry& operator=(const Registry&) = delete;

		// ------------------------------------------------- Entities -------------------------------------------------
		Entity Create();
		// Removes all the components of the entity. The handle (and every copy of it) becomes invalid.
		void Destroy(Entity entity);
		bool IsValid(Entity entity) const;
		size_t GetAliveCount() const { return m_AliveCount; }
		// Calls fn(Entity) for every live entity. Do not create or destroy entities in 'fn'.
		template<typename Fn>
		void ForEachEntity(Fn&& fn) const;
		// Destroys every entity. Handles from before are invalid afterwards.
		void Clear();

		// ------------------------------------------------ Components ------------------------------------------------
		// Adds the component, or replaces it if the entity already has one.
		template<typename T, typename... Args>
		T& Add(Entity entity, Args&&... args);
		template<typename T>
		bool Remove(Entity entity);
		template<typename T>
		bool Has(Entity entity) const;
		template<typename... Ts>
		bool HasAll(Entity entity) const { return (Has<Ts>(entity) && ...); }
		// The entity must have the component.
		template<typename T>
		T& Get(Entity entity);
		template<typename T>
		const T& Get(Entity entity) const;
		// nullptr if the entity does not have the component.
		template<typename T>
		T* TryGet(Entity entity);
		template<typename T>
		const T* TryGet(Entity entity) const;
		template<typename T>
		T& GetOrAdd(Entity entity);

		// Type erased access, by the id of GetComponentTypeId<T>().
		bool Has(Entity entity, ComponentTypeId type) const;
		bool Remove(Entity entity, ComponentTypeId type);
		void* GetRaw(Entity entity, ComponentTypeId type);
		// Copies every component of 'source' to 'dest', except the types in 'exclude'.
		void CopyComponents(Entity source, Entity dest, std::span<const ComponentTypeId> exclude = {});
		// The same, to an entity of another registry.
		void CopyComponentsTo(Registry& destRegistry, Entity source, Entity dest, std::span<const ComponentTypeId> exclude = {}) const;

		// ------------------------------------------------- Queries -------------------------------------------------
		// Calls fn(Entity, Ts&...) for every entity that has all the components. Iterates the smallest pool.
		// Do not add or remove components of the types Ts, or destroy entities, inside 'fn'.
		template<typename... Ts, typename Fn>
		void Each(Fn&& fn);
		// The entities with the component, in pool order.
		template<typename T>
		const std::vector<Entity>& GetEntitiesWith();
		template<typename T>
		const std::vector<Entity>& GetEntitiesWith() const;	// Empty when no entity ever had the component.
		template<typename T>
		size_t Count() const;

	private:
		template<typename T>
		ComponentPool<T>* FindPool() const;
		template<typename T>
		ComponentPool<T>& GetOrCreatePool();
		IComponentPool* FindPool(ComponentTypeId type) const;

	private:
		std::vector<uint32>							m_Generations;	// Per entity index.
		std::vector<uint8>							m_Alive;		// Per entity index.
		std::vector<uint32>							m_FreeIndices;
		size_t										m_AliveCount = 0;
		std::vector<std::unique_ptr<IComponentPool>> m_Pools;		// Indexed by ComponentTypeId; may hold nullptr.
	};

	// ------------------------------------------------- Implementation -------------------------------------------------

	template<typename Fn>
	inline void Registry::ForEachEntity(Fn&& fn) const
	{
		for (uint32 index = 0; index < (uint32)m_Alive.size(); ++index)
		{
			if (m_Alive[index])
				fn(Entity{ index, m_Generations[index] });
		}
	}

	template<typename T, typename... Args>
	inline T& Registry::Add(Entity entity, Args&&... args)
	{
		RS_ASSERT(IsValid(entity), "Registry::Add: invalid entity.");
		return GetOrCreatePool<T>().Emplace(entity, std::forward<Args>(args)...);
	}

	template<typename T>
	inline bool Registry::Remove(Entity entity)
	{
		ComponentPool<T>* pPool = FindPool<T>();
		return pPool && pPool->Remove(entity);
	}

	template<typename T>
	inline bool Registry::Has(Entity entity) const
	{
		ComponentPool<T>* pPool = FindPool<T>();
		return pPool && pPool->Has(entity);
	}

	template<typename T>
	inline T& Registry::Get(Entity entity)
	{
		T* pComponent = TryGet<T>(entity);
		RS_ASSERT(pComponent, "Registry::Get: the entity does not have the component.");
		return *pComponent;
	}

	template<typename T>
	inline const T& Registry::Get(Entity entity) const
	{
		const T* pComponent = TryGet<T>(entity);
		RS_ASSERT(pComponent, "Registry::Get: the entity does not have the component.");
		return *pComponent;
	}

	template<typename T>
	inline T* Registry::TryGet(Entity entity)
	{
		ComponentPool<T>* pPool = FindPool<T>();
		return pPool ? pPool->TryGet(entity) : nullptr;
	}

	template<typename T>
	inline const T* Registry::TryGet(Entity entity) const
	{
		const ComponentPool<T>* pPool = FindPool<T>();
		return pPool ? pPool->TryGet(entity) : nullptr;
	}

	template<typename T>
	inline T& Registry::GetOrAdd(Entity entity)
	{
		if (T* pComponent = TryGet<T>(entity))
			return *pComponent;
		return Add<T>(entity);
	}

	template<typename... Ts, typename Fn>
	inline void Registry::Each(Fn&& fn)
	{
		static_assert(sizeof...(Ts) > 0, "Each needs at least one component type.");
		std::tuple<ComponentPool<Ts>*...> pools{ FindPool<Ts>()... };
		bool anyMissing = false;
		std::apply([&](auto*... pPools) { anyMissing = ((pPools == nullptr) || ...); }, pools);
		if (anyMissing)
			return;

		// Drive the loop with the smallest pool and test the others.
		const std::vector<Entity>* pSmallest = nullptr;
		std::apply([&](auto*... pPools)
			{
				((pSmallest = (!pSmallest || pPools->Size() < pSmallest->size()) ? &pPools->GetEntities() : pSmallest), ...);
			}, pools);

		// Backwards, so removing the current entity's components (of other types) does not skip entities.
		for (size_t i = pSmallest->size(); i-- > 0;)
		{
			if (i >= pSmallest->size())
				continue;
			const Entity entity = (*pSmallest)[i];
			const bool hasAll = std::apply([&](auto*... pPools) { return (pPools->Has(entity) && ...); }, pools);
			if (hasAll)
				std::apply([&](auto*... pPools) { fn(entity, pPools->Get(entity)...); }, pools);
		}
	}

	template<typename T>
	inline const std::vector<Entity>& Registry::GetEntitiesWith()
	{
		return GetOrCreatePool<T>().GetEntities();
	}

	template<typename T>
	inline const std::vector<Entity>& Registry::GetEntitiesWith() const
	{
		static const std::vector<Entity> s_None;
		const ComponentPool<T>* pPool = FindPool<T>();
		return pPool ? pPool->GetEntities() : s_None;
	}

	template<typename T>
	inline size_t Registry::Count() const
	{
		const ComponentPool<T>* pPool = FindPool<T>();
		return pPool ? pPool->Size() : 0;
	}

	template<typename T>
	inline ComponentPool<T>* Registry::FindPool() const
	{
		return static_cast<ComponentPool<T>*>(FindPool(GetComponentTypeId<T>()));
	}

	template<typename T>
	inline ComponentPool<T>& Registry::GetOrCreatePool()
	{
		const ComponentTypeId type = GetComponentTypeId<T>();
		if (type >= m_Pools.size())
			m_Pools.resize((size_t)type + 1);
		if (!m_Pools[type])
			m_Pools[type] = std::make_unique<ComponentPool<T>>();
		return *static_cast<ComponentPool<T>*>(m_Pools[type].get());
	}
}
