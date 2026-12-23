#include "PreCompiled.h"
#include "Scene/Level.h"

#include "Scene/ComponentReflection.h"
#include "Scene/Prefab.h"
#include "Scene/SystemRegistry.h"
#include "Scene/Systems.h"

#include <algorithm>
#include <random>

namespace RS
{
	namespace
	{
		const std::vector<ECS::Entity> s_NoChildren;
		const std::string s_NoName;

		int32 ClampInsertIndex(int32 index, size_t size)
		{
			return (index < 0 || index > (int32)size) ? (int32)size : index;
		}
	}

	const char* LevelDimensionToString(LevelDimension dimension)
	{
		return dimension == LevelDimension::TwoD ? "2D" : "3D";
	}

	bool LevelDimensionFromString(const std::string& text, LevelDimension& outDimension)
	{
		if (text == "2D" || text == "2d")
			outDimension = LevelDimension::TwoD;
		else if (text == "3D" || text == "3d")
			outDimension = LevelDimension::ThreeD;
		else
			return false;
		return true;
	}

	Level::Level(const std::string& name)
		: m_Name(name)
	{
		std::random_device device;
		m_RandomState = ((uint64)device() << 32) | device();
		SystemRegistry::AddSystems(m_Systems);
	}

	void Level::Start()
	{
		if (m_IsPlaying)
			return;
		m_IsPlaying = true;
		m_Systems.Start(ECS::SystemContext{ m_Registry, 0.f, true, this });
		m_Commands.Apply();
	}

	void Level::Stop()
	{
		if (!m_IsPlaying)
			return;
		m_IsPlaying = false;	// First: a system that throws is not stopped twice.
		m_Systems.Stop(ECS::SystemContext{ m_Registry, 0.f, true, this });
		m_Commands.Apply();
	}

	void Level::FixedUpdate(float fixedDeltaTime)
	{
		if (!m_IsPlaying)
			return;
		const ECS::SystemContext context{ m_Registry, fixedDeltaTime, true, this };
		for (uint8 phase = 0; phase < (uint8)ECS::SystemPhase::Count; ++phase)
		{
			m_Systems.FixedUpdate(context, (ECS::SystemPhase)phase);
			m_Commands.Apply();
		}
	}

	void Level::Update(float deltaTime, float fixedFraction)
	{
		UpdateSystems(deltaTime, m_IsPlaying, fixedFraction, deltaTime);
	}

	void Level::UpdateStopped(float frameTime, float fixedFraction)
	{
		UpdateSystems(0.f, m_IsPlaying, fixedFraction, frameTime);
	}

	void Level::UpdatePaused()
	{
		UpdateSystems(0.f, false, 1.f, 0.f);
	}

	void Level::UpdateSystems(float deltaTime, bool isPlaying, float fixedFraction, float frameTime)
	{
		const ECS::SystemContext context{ m_Registry, deltaTime, isPlaying, this, fixedFraction, frameTime };
		for (uint8 phase = 0; phase < (uint8)ECS::SystemPhase::Count; ++phase)
		{
			m_Systems.Update(context, (ECS::SystemPhase)phase);
			m_Commands.Apply();
		}
	}

	// ------------------------------------------------------ Layers ------------------------------------------------------

	LayerId Level::CreateLayer(const std::string& name, int32 index)
	{
		Layer layer;
		layer.id = m_NextLayerId++;
		layer.name = name;
		index = ClampInsertIndex(index, m_Layers.size());
		m_Layers.insert(m_Layers.begin() + index, std::move(layer));
		return m_Layers[index].id;
	}

	bool Level::DestroyLayer(LayerId layerId)
	{
		const int32 index = GetLayerIndex(layerId);
		if (index < 0)
			return false;

		const std::vector<ECS::Entity> roots = m_Layers[index].roots;
		for (ECS::Entity root : roots)
			DestroyEntity(root);
		m_Layers.erase(m_Layers.begin() + GetLayerIndex(layerId));
		return true;
	}

	bool Level::MoveLayer(LayerId layerId, int32 newIndex)
	{
		const int32 index = GetLayerIndex(layerId);
		if (index < 0)
			return false;
		newIndex = std::clamp(newIndex, 0, (int32)m_Layers.size() - 1);
		Layer layer = std::move(m_Layers[index]);
		m_Layers.erase(m_Layers.begin() + index);
		m_Layers.insert(m_Layers.begin() + newIndex, std::move(layer));
		return true;
	}

	Layer* Level::GetLayer(LayerId layerId)
	{
		const int32 index = GetLayerIndex(layerId);
		return index >= 0 ? &m_Layers[index] : nullptr;
	}

	const Layer* Level::GetLayer(LayerId layerId) const
	{
		const int32 index = GetLayerIndex(layerId);
		return index >= 0 ? &m_Layers[index] : nullptr;
	}

	int32 Level::GetLayerIndex(LayerId layerId) const
	{
		for (int32 i = 0; i < (int32)m_Layers.size(); ++i)
		{
			if (m_Layers[i].id == layerId)
				return i;
		}
		return -1;
	}

	Layer* Level::FindLayer(const std::string& name)
	{
		for (Layer& layer : m_Layers)
		{
			if (layer.name == name)
				return &layer;
		}
		return nullptr;
	}

	// ----------------------------------------------------- Entities -----------------------------------------------------

	ECS::Entity Level::CreateEntity(const std::string& name, LayerId layerId, ECS::Entity parent, EntityId id)
	{
		const ECS::Entity entity = CreateHandle(id);
		if (InitEntity(entity, name, layerId, parent))
			return entity;
		DestroyHandle(entity);
		return ECS::NullEntity;
	}

	ECS::Entity Level::CreateHandle(EntityId id)
	{
		if (id == InvalidEntityId || id > MaxEntityId || m_EntitiesById.contains(id))
			id = MakeId();
		const ECS::Entity entity = m_Registry.Create();
		m_EntitiesById[id] = entity;
		m_Ids[entity] = id;
		return entity;
	}

	void Level::DestroyHandle(ECS::Entity entity)
	{
		if (const auto it = m_Ids.find(entity); it != m_Ids.end())
		{
			m_EntitiesById.erase(it->second);
			m_Ids.erase(it);
		}
		m_Registry.Destroy(entity);
	}

	EntityId Level::MakeId()
	{
		EntityId id;
		do
		{
			// SplitMix64.
			uint64 z = (m_RandomState += 0x9E3779B97F4A7C15ull);
			z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
			z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
			id = (z ^ (z >> 31)) & MaxEntityId;
		} while (id == InvalidEntityId || m_EntitiesById.contains(id));
		return id;
	}

	EntityId Level::GetId(ECS::Entity entity) const
	{
		const auto it = m_Ids.find(entity);
		return it != m_Ids.end() ? it->second : InvalidEntityId;
	}

	ECS::Entity Level::Resolve(EntityRef ref) const
	{
		if (ref.IsNull())
			return ECS::NullEntity;
		const auto it = m_EntitiesById.find(ref.id);
		return it != m_EntitiesById.end() && IsValid(it->second) ? it->second : ECS::NullEntity;
	}

	bool Level::InitEntity(ECS::Entity entity, const std::string& name, LayerId layerId, ECS::Entity parent)
	{
		if (!parent.IsNull())
		{
			if (!IsValid(parent))
				return false;
			layerId = GetLayerOf(parent);
		}
		Layer* pLayer = GetLayer(layerId);
		if (!pLayer)
			return false;

		m_Registry.Add<NameComponent>(entity, NameComponent{ name });
		m_Registry.Add<TransformComponent>(entity);
		m_Registry.Add<WorldTransformComponent>(entity);
		HierarchyComponent& hierarchy = m_Registry.Add<HierarchyComponent>(entity);
		hierarchy.layer = layerId;
		hierarchy.parent = parent;

		if (parent.IsNull())
			pLayer->roots.push_back(entity);
		else
			m_Registry.Get<HierarchyComponent>(parent).children.push_back(entity);

		TransformSystem::UpdateSubtree(m_Registry, entity);
		return true;
	}

	void Level::DestroyEntity(ECS::Entity entity)
	{
		if (!IsValid(entity))
			return;

		Detach(entity);
		std::vector<ECS::Entity> subtree;
		CollectSubtree(entity, subtree);
		for (ECS::Entity e : subtree)
			DestroyHandle(e);
	}

	ECS::Entity Level::DuplicateEntity(ECS::Entity entity)
	{
		return DuplicateEntities({ entity }).front();
	}

	std::vector<ECS::Entity> Level::DuplicateEntities(const std::vector<ECS::Entity>& entities)
	{
		std::vector<ECS::Entity> result;
		std::unordered_map<EntityId, EntityId> copies;
		for (const ECS::Entity entity : entities)
		{
			result.push_back(ECS::NullEntity);
			if (!IsValid(entity))
				continue;
			const int32 siblingIndex = GetSiblingIndex(entity);
			result.back() = DuplicateRecursive(entity, GetParent(entity), GetLayerOf(entity), copies);
			if (result.back())
				SetSiblingIndex(result.back(), siblingIndex + 1);
		}
		for (const auto& [sourceId, copyId] : copies)
			ComponentReflection::RemapReferences(m_Registry, m_EntitiesById.at(copyId), copies);
		return result;
	}

	ECS::Entity Level::DuplicateRecursive(ECS::Entity source, ECS::Entity newParent, LayerId layerId, std::unordered_map<EntityId, EntityId>& outCopies,
		EntityId instance, EntityId instanceCopy)
	{
		const bool isInstance = m_Registry.Has<PrefabInstanceComponent>(source);
		// The ids in an instance follow from its root's.
		const EntityId id = instance != InvalidEntityId && !isInstance ? Prefabs::DeriveId(Prefabs::DeriveId(GetId(source), instance), instanceCopy) : InvalidEntityId;
		ECS::Entity copy = CreateEntity(GetEntityName(source), layerId, newParent, id);
		if (!copy)
			return ECS::NullEntity;
		outCopies[GetId(source)] = GetId(copy);
		if (isInstance)
		{
			instance = GetId(source);
			instanceCopy = GetId(copy);
		}

		const ECS::ComponentTypeId exclude[] = { ECS::GetComponentTypeId<HierarchyComponent>() };
		m_Registry.CopyComponents(source, copy, exclude);

		const std::vector<ECS::Entity> children = GetChildren(source); // Copy: creating entities may reallocate.
		for (ECS::Entity child : children)
			DuplicateRecursive(child, copy, layerId, outCopies, instance, instanceCopy);

		TransformSystem::UpdateSubtree(m_Registry, copy);
		return copy;
	}

	bool Level::IsValid(ECS::Entity entity) const
	{
		return m_Registry.IsValid(entity) && m_Registry.Has<HierarchyComponent>(entity);
	}

	bool Level::SetParent(ECS::Entity entity, ECS::Entity parent, int32 index)
	{
		if (!IsValid(entity))
			return false;
		if (parent.IsNull())
			return MoveToLayer(entity, GetLayerOf(entity), index);
		if (!IsValid(parent) || IsAncestorOf(entity, parent))
			return false;

		Detach(entity);
		HierarchyComponent& parentHierarchy = m_Registry.Get<HierarchyComponent>(parent);
		index = ClampInsertIndex(index, parentHierarchy.children.size());
		parentHierarchy.children.insert(parentHierarchy.children.begin() + index, entity);
		const LayerId layer = parentHierarchy.layer;
		m_Registry.Get<HierarchyComponent>(entity).parent = parent;
		SetLayerRecursive(entity, layer);
		TransformSystem::UpdateSubtree(m_Registry, entity);
		return true;
	}

	bool Level::MoveToLayer(ECS::Entity entity, LayerId layerId, int32 index)
	{
		Layer* pLayer = GetLayer(layerId);
		if (!IsValid(entity) || !pLayer)
			return false;

		Detach(entity);
		index = ClampInsertIndex(index, pLayer->roots.size());
		pLayer->roots.insert(pLayer->roots.begin() + index, entity);
		m_Registry.Get<HierarchyComponent>(entity).parent = ECS::NullEntity;
		SetLayerRecursive(entity, layerId);
		TransformSystem::UpdateSubtree(m_Registry, entity);
		return true;
	}

	bool Level::SetSiblingIndex(ECS::Entity entity, int32 index)
	{
		std::vector<ECS::Entity>* pSiblings = GetSiblingList(entity);
		if (!pSiblings)
			return false;
		auto it = std::find(pSiblings->begin(), pSiblings->end(), entity);
		if (it == pSiblings->end())
			return false;
		pSiblings->erase(it);
		index = ClampInsertIndex(index, pSiblings->size());
		pSiblings->insert(pSiblings->begin() + index, entity);
		return true;
	}

	int32 Level::GetSiblingIndex(ECS::Entity entity) const
	{
		std::vector<ECS::Entity>* pSiblings = const_cast<Level*>(this)->GetSiblingList(entity);
		if (!pSiblings)
			return -1;
		auto it = std::find(pSiblings->begin(), pSiblings->end(), entity);
		return it == pSiblings->end() ? -1 : (int32)(it - pSiblings->begin());
	}

	ECS::Entity Level::GetParent(ECS::Entity entity) const
	{
		const HierarchyComponent* pHierarchy = m_Registry.TryGet<HierarchyComponent>(entity);
		return pHierarchy ? pHierarchy->parent : ECS::NullEntity;
	}

	const std::vector<ECS::Entity>& Level::GetChildren(ECS::Entity entity) const
	{
		const HierarchyComponent* pHierarchy = m_Registry.TryGet<HierarchyComponent>(entity);
		return pHierarchy ? pHierarchy->children : s_NoChildren;
	}

	LayerId Level::GetLayerOf(ECS::Entity entity) const
	{
		const HierarchyComponent* pHierarchy = m_Registry.TryGet<HierarchyComponent>(entity);
		return pHierarchy ? pHierarchy->layer : InvalidLayerId;
	}

	bool Level::IsAncestorOf(ECS::Entity ancestor, ECS::Entity entity) const
	{
		for (ECS::Entity e = entity; !e.IsNull(); e = GetParent(e))
		{
			if (e == ancestor)
				return true;
		}
		return false;
	}

	const std::string& Level::GetEntityName(ECS::Entity entity) const
	{
		const NameComponent* pName = m_Registry.TryGet<NameComponent>(entity);
		return pName ? pName->name : s_NoName;
	}

	void Level::SetEntityName(ECS::Entity entity, const std::string& name)
	{
		if (IsValid(entity))
			m_Registry.GetOrAdd<NameComponent>(entity).name = name;
	}

	ECS::Entity Level::FindEntity(const std::string& name) const
	{
		ECS::Entity found;
		ForEachInDrawOrder([&](ECS::Entity entity, const Layer&, uint32)
			{
				if (found.IsNull() && GetEntityName(entity) == name)
					found = entity;
			});
		return found;
	}

	void Level::ForEachInDrawOrder(const std::function<void(ECS::Entity, const Layer&, uint32 depth)>& fn) const
	{
		for (const Layer& layer : m_Layers)
		{
			for (ECS::Entity root : layer.roots)
				VisitDrawOrder(root, layer, 0, fn);
		}
	}

	void Level::VisitDrawOrder(ECS::Entity entity, const Layer& layer, uint32 depth, const std::function<void(ECS::Entity, const Layer&, uint32)>& fn) const
	{
		fn(entity, layer, depth);
		for (ECS::Entity child : GetChildren(entity))
			VisitDrawOrder(child, layer, depth + 1, fn);
	}

	// ----------------------------------------------------- Private -----------------------------------------------------

	std::vector<ECS::Entity>* Level::GetSiblingList(ECS::Entity entity)
	{
		HierarchyComponent* pHierarchy = m_Registry.TryGet<HierarchyComponent>(entity);
		if (!pHierarchy)
			return nullptr;
		if (!pHierarchy->parent.IsNull())
		{
			HierarchyComponent* pParent = m_Registry.TryGet<HierarchyComponent>(pHierarchy->parent);
			return pParent ? &pParent->children : nullptr;
		}
		Layer* pLayer = GetLayer(pHierarchy->layer);
		return pLayer ? &pLayer->roots : nullptr;
	}

	void Level::Detach(ECS::Entity entity)
	{
		if (std::vector<ECS::Entity>* pSiblings = GetSiblingList(entity))
			pSiblings->erase(std::remove(pSiblings->begin(), pSiblings->end(), entity), pSiblings->end());
	}

	void Level::SetLayerRecursive(ECS::Entity entity, LayerId layerId)
	{
		HierarchyComponent& hierarchy = m_Registry.Get<HierarchyComponent>(entity);
		hierarchy.layer = layerId;
		for (ECS::Entity child : hierarchy.children)
			SetLayerRecursive(child, layerId);
	}

	void Level::CollectSubtree(ECS::Entity entity, std::vector<ECS::Entity>& out) const
	{
		out.push_back(entity);
		for (ECS::Entity child : GetChildren(entity))
			CollectSubtree(child, out);
	}
}
