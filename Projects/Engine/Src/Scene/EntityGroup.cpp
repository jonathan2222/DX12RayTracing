#include "PreCompiled.h"
#include "Scene/EntityGroup.h"

#include "Scene/ComponentReflection.h"
#include "Scene/LevelSerializer.h"
#include "Scene/Prefab.h"
#include "Scene/Systems.h"

#include <nlohmann/json.hpp>

#include <functional>
#include <set>
#include <stdexcept>
#include <unordered_set>

namespace RS::EntityGroup
{
	namespace
	{
		using json = nlohmann::json;

		const char* s_Format = "RSEntities";
		const int s_Version = 1;

		void VisitSubtree(const Level& level, ECS::Entity entity, const std::function<void(ECS::Entity)>& fn)
		{
			fn(entity);
			for (const ECS::Entity child : level.GetChildren(entity))
				VisitSubtree(level, child, fn);
		}

		// Calls fn for every entity in an "entity" that has an id of its own. Those of a prefab instance get theirs from its root.
		void VisitNodes(json& node, const std::function<void(json&)>& fn)
		{
			if (!node.is_object())
				throw std::runtime_error("an entity is not an object.");
			fn(node);
			const auto visitChildren = [&fn](json& owner)
				{
					if (const auto children = owner.find("children"); children != owner.end() && children->is_array())
					{
						for (json& child : *children)
							VisitNodes(child, fn);
					}
				};
			visitChildren(node);
			if (const auto parts = node.find("entities"); node.contains("prefab") && parts != node.end() && parts->is_object())
			{
				for (json& part : *parts)
					visitChildren(part); // Added to an entity of the prefab.
			}
		}

		EntityId GetNodeId(const json& node)
		{
			const auto it = node.find("id");
			return it != node.end() && it->is_number_unsigned() ? it->get<EntityId>() : InvalidEntityId;
		}

		glm::mat4 GetWorld(const Level& level, ECS::Entity entity)
		{
			const WorldTransformComponent* pWorld = level.GetRegistry().TryGet<WorldTransformComponent>(entity);
			return pWorld ? pWorld->matrix : glm::mat4(1.f);
		}

		bool IsSamePlace(const glm::mat4& a, const glm::mat4& b)
		{
			for (int column = 0; column < 4; ++column)
			{
				const float size = std::max(glm::length(glm::vec3(a[column])), 1.f);
				if (glm::length(glm::vec3(a[column] - b[column])) > size * 1e-4f)
					return false;
			}
			return true;
		}

		glm::mat4 ReadWorld(const json& item)
		{
			const json& values = item.at("world");
			if (!values.is_array() || values.size() != 16)
				throw std::runtime_error("\"world\" must be 16 numbers.");
			glm::mat4 world;
			for (int i = 0; i < 16; ++i)
				world[i / 4][i % 4] = values[i].get<float>();
			return world;
		}

		// 'oldIds': the new ids -> what they were in the document. The level has nothing with those before.
		std::vector<ECS::Entity> PasteDocument(Level& level, json& document, const PasteTarget& target, std::unordered_map<EntityId, EntityId>& oldIds)
		{
			if (!document.is_object() || document.value("format", std::string()) != s_Format || !document.contains("entities") || !document["entities"].is_array())
				throw std::runtime_error("there are no entities in it.");
			if (document.value("version", 0) > s_Version)
				throw std::runtime_error("it is from a newer version.");
			if (target.parent.IsNull() ? !level.GetLayer(target.layer) : !level.IsValid(target.parent))
				throw std::runtime_error("there is no place for them.");

			// New ids for what the level has already, and for what would pass for an entity of the prefab it is put in.
			const ECS::Entity instance = Prefabs::GetInstanceRoot(level, target.parent);
			const std::shared_ptr<const Prefab> pPrefab = instance.IsNull() ? nullptr : Prefabs::Get(level.GetRegistry().Get<PrefabInstanceComponent>(instance).prefab);
			std::unordered_map<EntityId, EntityId> ids;		// Old -> new, of all that are pasted.

			for (json& item : document["entities"])
			{
				VisitNodes(item.at("entity"), [&](json& node)
					{
						const EntityId oldId = GetNodeId(node);
						EntityId id = oldId;
						const auto isTaken = [&](EntityId candidate)
							{
								return candidate == InvalidEntityId || candidate > MaxEntityId || oldIds.contains(candidate) || !level.Resolve(EntityRef{ candidate }).IsNull() ||
									(pPrefab && pPrefab->entities.contains(Prefabs::DeriveId(candidate, level.GetId(instance))));
							};
						while (isTaken(id))
							id = level.GenerateId();
						node["id"] = id;
						ids.try_emplace(oldId, id);
						oldIds[id] = oldId;
					});
			}
			ids.erase(InvalidEntityId);

			std::vector<glm::mat4> worlds;
			std::vector<ECS::Entity> created;
			for (const json& item : document["entities"])
			{
				worlds.push_back(ReadWorld(item));
				created.push_back(LevelSerializer::EntityFromJson(level, item["entity"], target.layer, target.parent));
			}

			// What belongs to an instance got its id from the new id of the root.
			for (const ECS::Entity root : created)
			{
				VisitSubtree(level, root, [&](ECS::Entity entity)
					{
						if (!Prefabs::IsPartOfPrefab(level, entity))
							return;
						const EntityId instanceId = level.GetId(Prefabs::GetInstanceRoot(level, entity));
						if (const auto it = oldIds.find(instanceId); it != oldIds.end() && it->second != instanceId)
							ids[Prefabs::DeriveId(Prefabs::DeriveId(level.GetId(entity), instanceId), it->second)] = level.GetId(entity);
					});
			}
			for (const ECS::Entity root : created)
			{
				VisitSubtree(level, root, [&](ECS::Entity entity)
					{
						ComponentReflection::VisitReferences(level.GetRegistry(), entity, [&](EntityRef& ref)
							{
								if (const auto it = ids.find(ref.id); it != ids.end())
									ref.id = it->second;
								else if (level.Resolve(ref).IsNull())
									ref = EntityRef{};
							});
					});
			}

			// Where they were, or around the new middle.
			ECS::Registry& registry = level.GetRegistry();
			glm::vec3 offset(0.f);
			if (target.position)
			{
				glm::vec3 min(FLT_MAX), max(-FLT_MAX);
				for (size_t i = 0; i < created.size(); ++i)
				{
					if (registry.Has<UIElementComponent>(created[i]))
						continue;
					min = glm::min(min, glm::vec3(worlds[i][3]));
					max = glm::max(max, glm::vec3(worlds[i][3]));
				}
				offset = *target.position - (min + max) * 0.5f;
			}
			for (size_t i = 0; i < created.size(); ++i)
			{
				if (registry.Has<UIElementComponent>(created[i]))
					continue;
				worlds[i][3] += glm::vec4(offset, 0.f);
				if (!IsSamePlace(worlds[i], GetWorld(level, created[i])))
					TransformSystem::SetWorldMatrix(registry, created[i], worlds[i]);
			}
			return created;
		}
	}

	std::vector<ECS::Entity> GetTopmost(const Level& level, const std::vector<ECS::Entity>& entities)
	{
		std::unordered_set<ECS::Entity> group;
		for (const ECS::Entity entity : entities)
		{
			if (level.IsValid(entity))
				group.insert(entity);
		}
		std::vector<ECS::Entity> result;
		if (group.size() == 1)
			return { *group.begin() };
		if (group.empty())
			return result;
		level.ForEachInDrawOrder([&](ECS::Entity entity, const Layer&, uint32)
			{
				if (!group.contains(entity))
					return;
				for (ECS::Entity parent = level.GetParent(entity); !parent.IsNull(); parent = level.GetParent(parent))
				{
					if (group.contains(parent))
						return;
				}
				result.push_back(entity);
			});
		return result;
	}

	std::vector<ECS::Entity> Move(Level& level, const std::vector<ECS::Entity>& entities, ECS::Entity parent, LayerId layer)
	{
		std::vector<ECS::Entity> moved;
		for (const ECS::Entity entity : GetTopmost(level, entities))
		{
			if (Prefabs::IsPartOfPrefab(level, entity))
				continue;
			const bool isUnparent = parent.IsNull() && layer == InvalidLayerId;
			if (isUnparent && level.GetParent(entity).IsNull())
				continue;
			if (parent.IsNull() && !isUnparent ? level.MoveToLayer(entity, layer) : level.SetParent(entity, parent))
				moved.push_back(entity);
		}
		return moved;
	}

	void Destroy(Level& level, const std::vector<ECS::Entity>& entities)
	{
		for (const ECS::Entity entity : GetTopmost(level, entities))
			level.DestroyEntity(entity);
	}

	std::string Copy(Level& level, const std::vector<ECS::Entity>& entities)
	{
		json items = json::array();
		for (const ECS::Entity entity : GetTopmost(level, entities))
		{
			const glm::mat4 world = GetWorld(level, entity);
			json values = json::array();
			for (int i = 0; i < 16; ++i)
				values.push_back(world[i / 4][i % 4]);
			items.push_back({ {"world", std::move(values)}, {"entity", LevelSerializer::EntityToJson(level, entity)} });
		}
		if (items.empty())
			return "";
		return json{ {"format", s_Format}, {"version", s_Version}, {"entities", std::move(items)} }.dump(1, '\t');
	}

	bool CanPaste(const std::string& text)
	{
		return !text.empty() && text[0] == '{' && text.find(std::string("\"") + s_Format + "\"") != std::string::npos;
	}

	std::vector<ECS::Entity> Paste(Level& level, const std::string& text, const PasteTarget& target, std::string* pError)
	{
		std::unordered_map<EntityId, EntityId> newIds;
		try
		{
			json document = json::parse(text);
			return PasteDocument(level, document, target, newIds);
		}
		catch (const std::exception& e)
		{
			if (pError)
				*pError = std::string("The entities could not be pasted: ") + e.what();
		}
		for (const auto& [id, oldId] : newIds)
			level.DestroyEntity(level.Resolve(EntityRef{ id }));
		return {};
	}
}
