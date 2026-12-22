#pragma once

#include "ECS/Entity.h"

#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

namespace RS::ECS
{
	using ComponentTypeId = uint32;

	namespace Detail
	{
		inline ComponentTypeId NextComponentTypeId()
		{
			static ComponentTypeId s_Next = 0;
			return s_Next++;
		}
	}

	// A small, dense id per component type. Ids are given out the first time a type is used, so they can differ
	// between runs: never save them, save the component name instead (see Scene/ComponentReflection.h).
	template<typename T>
	ComponentTypeId GetComponentTypeId()
	{
		static const ComponentTypeId s_Id = Detail::NextComponentTypeId();
		return s_Id;
	}

	// The type erased part of a pool, so the registry can remove or copy components without knowing their type.
	class IComponentPool
	{
	public:
		virtual ~IComponentPool() = default;

		virtual bool Has(Entity entity) const = 0;
		virtual bool Remove(Entity entity) = 0;
		virtual void* GetRaw(Entity entity) = 0;
		// Copies the component of 'source' to 'dest' (replacing it). Returns false if 'source' has none or the type
		// cannot be copied.
		virtual bool CopyTo(Entity source, Entity dest) = 0;
		// The same, to a pool of the same type in another registry.
		virtual bool CopyTo(Entity source, IComponentPool& destPool, Entity dest) const = 0;
		virtual std::unique_ptr<IComponentPool> MakeEmpty() const = 0;
		virtual size_t Size() const = 0;
		virtual const std::vector<Entity>& GetEntities() const = 0;
		virtual void Clear() = 0;
	};

	/*
		A sparse set: the components are packed in an array (fast to iterate), and a sparse array maps an entity index
		to its place in the packed array (fast to look up). Removing swaps the last component into the hole, so the
		order of the packed array changes and pointers to components are invalidated by Add and Remove.
	*/
	template<typename T>
	class ComponentPool final : public IComponentPool
	{
	public:
		template<typename... Args>
		T& Emplace(Entity entity, Args&&... args)
		{
			if (Has(entity))
			{
				T& component = m_Components[m_Sparse[entity.index]];
				component = T{ std::forward<Args>(args)... };
				return component;
			}

			if (entity.index >= m_Sparse.size())
				m_Sparse.resize((size_t)entity.index + 1, Invalid);
			m_Sparse[entity.index] = (uint32)m_Dense.size();
			m_Dense.push_back(entity);
			m_Components.push_back(T{ std::forward<Args>(args)... });
			return m_Components.back();
		}

		bool Remove(Entity entity) override
		{
			if (!Has(entity))
				return false;

			const uint32 hole = m_Sparse[entity.index];
			const uint32 last = (uint32)m_Dense.size() - 1;
			if (hole != last)
			{
				m_Dense[hole] = m_Dense[last];
				m_Components[hole] = std::move(m_Components[last]);
				m_Sparse[m_Dense[hole].index] = hole;
			}
			m_Dense.pop_back();
			m_Components.pop_back();
			m_Sparse[entity.index] = Invalid;
			return true;
		}

		bool Has(Entity entity) const override
		{
			return entity.index < m_Sparse.size() && m_Sparse[entity.index] != Invalid && m_Dense[m_Sparse[entity.index]] == entity;
		}

		T& Get(Entity entity) { return m_Components[m_Sparse[entity.index]]; }
		const T& Get(Entity entity) const { return m_Components[m_Sparse[entity.index]]; }

		T* TryGet(Entity entity) { return Has(entity) ? &m_Components[m_Sparse[entity.index]] : nullptr; }
		const T* TryGet(Entity entity) const { return Has(entity) ? &m_Components[m_Sparse[entity.index]] : nullptr; }

		void* GetRaw(Entity entity) override { return TryGet(entity); }

		bool CopyTo(Entity source, Entity dest) override
		{
			if constexpr (std::is_copy_constructible_v<T>)
			{
				if (!Has(source))
					return false;
				T copy = Get(source); // Copy first: Emplace may reallocate the array.
				Emplace(dest, std::move(copy));
				return true;
			}
			else
			{
				return false;
			}
		}

		bool CopyTo(Entity source, IComponentPool& destPool, Entity dest) const override
		{
			if constexpr (std::is_copy_constructible_v<T>)
			{
				if (!Has(source))
					return false;
				T copy = Get(source);
				static_cast<ComponentPool<T>&>(destPool).Emplace(dest, std::move(copy));
				return true;
			}
			else
			{
				return false;
			}
		}

		std::unique_ptr<IComponentPool> MakeEmpty() const override { return std::make_unique<ComponentPool<T>>(); }

		size_t Size() const override { return m_Dense.size(); }
		const std::vector<Entity>& GetEntities() const override { return m_Dense; }
		std::vector<T>& GetComponents() { return m_Components; }

		void Clear() override
		{
			m_Sparse.clear();
			m_Dense.clear();
			m_Components.clear();
		}

	private:
		static constexpr uint32 Invalid = 0xFFFFFFFF;

		std::vector<uint32> m_Sparse;		// Entity index -> index in m_Dense/m_Components.
		std::vector<Entity> m_Dense;
		std::vector<T>		m_Components;
	};
}
