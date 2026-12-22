#include "PreCompiled.h"
#include "Scene/Prefab.h"

#include "Core/Engine.h"
#include "Scene/ComponentReflection.h"
#include "Scene/Systems.h"
#include "Scene/UnknownData.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <stdexcept>

namespace RS
{
	namespace
	{
		using json = nlohmann::json;
		// Gives the new value of a reference. Null: the reference is not changed. InvalidEntityId: it is cleared.
		using MapId = std::function<std::optional<EntityId>(EntityId)>;

		std::unordered_map<std::string, std::shared_ptr<const Prefab>>& GetCache()
		{
			static std::unordered_map<std::string, std::shared_ptr<const Prefab>> s_Cache;
			return s_Cache;
		}

		// The prefabs being loaded, outermost first: one that is needed again contains itself.
		std::vector<std::string>& GetLoading()
		{
			static std::vector<std::string> s_Loading;
			return s_Loading;
		}

		size_t HashFile(const std::string& path)
		{
			std::ifstream file(path, std::ios::binary);
			if (!file)
				return 0;
			std::ostringstream text;
			text << file.rdbuf();
			return std::hash<std::string>()(text.str()) | 1;
		}

		// object[key], which must be of the type. An empty one if it is not there.
		const json& Member(const json& object, const char* pKey, json::value_t type)
		{
			static const json s_Object = json::object();
			static const json s_Array = json::array();
			const auto it = object.find(pKey);
			if (it == object.end())
				return type == json::value_t::array ? s_Array : s_Object;
			if (it->type() != type)
				throw std::runtime_error(std::string("\"") + pKey + "\" of a prefab instance must be an " + (type == json::value_t::array ? "array." : "object."));
			return *it;
		}
		const json& Object(const json& object, const char* pKey) { return Member(object, pKey, json::value_t::object); }
		const json& Array(const json& object, const char* pKey) { return Member(object, pKey, json::value_t::array); }

		EntityId ToId(const json& value)
		{
			return value.is_number_unsigned() || (value.is_number_integer() && value.get<int64>() > 0) ? value.get<EntityId>() : InvalidEntityId;
		}
		EntityId GetNodeId(const json& node)
		{
			const auto it = node.find("id");
			return it != node.end() ? ToId(*it) : InvalidEntityId;
		}

		// Calls 'fn' for every reference in the value of a field.
		void ForEachReference(const FieldInfo& field, json& value, const std::function<void(json&)>& fn)
		{
			if (field.type == FieldType::EntityRef)
				fn(value);
			else if (field.type == FieldType::List && field.pList->element.type == FieldType::EntityRef && value.is_array())
			{
				for (json& element : value)
					fn(element);
			}
		}

		void MapReferences(const std::string& component, json& fields, const MapId& map)
		{
			const ComponentInfo* pInfo = ComponentReflection::Find(component);
			if (!pInfo || !fields.is_object())
				return;
			for (const FieldInfo& field : pInfo->fields)
			{
				const auto it = fields.find(field.name);
				if (it == fields.end())
					continue;
				ForEachReference(field, *it, [&map](json& reference)
					{
						const EntityId id = ToId(reference);
						if (id == InvalidEntityId)
							return;
						if (const std::optional<EntityId> mapped = map(id))
							reference = *mapped == InvalidEntityId ? json(nullptr) : json(*mapped);
					});
			}
		}

		// The ids and references of an entity as in a level file, and of what is below it.
		void MapNode(json& node, const MapId& map)
		{
			if (node.contains("id"))
			{
				if (const std::optional<EntityId> mapped = map(GetNodeId(node)))
					node["id"] = *mapped;
			}
			for (const char* pKey : { "components", "addedComponents" })
			{
				if (const auto it = node.find(pKey); it != node.end())
				{
					for (auto& [name, fields] : it->items())
						MapReferences(name, fields, map);
				}
			}
			if (const auto it = node.find("children"); it != node.end())
			{
				for (json& child : *it)
					MapNode(child, map);
			}
			if (const auto it = node.find("entities"); it != node.end())
			{
				for (auto& [id, patch] : it->items())
					MapNode(patch, map);
			}
		}

		// Adds what 'target' does not have.
		void Merge(json& target, const json& source)
		{
			for (const auto& [key, value] : source.items())
			{
				const auto it = target.find(key);
				if (it == target.end())
					target[key] = value;
				else if (it->is_object() && value.is_object())
					Merge(*it, value);
				else if (it->is_array() && value.is_array())
				{
					for (const json& element : value)
					{
						if (std::find(it->begin(), it->end(), element) == it->end())
							it->push_back(element);
					}
				}
			}
		}

		// From the ids of a prefab to those of an instance.
		MapId ToInstance(const Prefab& prefab, EntityId rootId)
		{
			return [&prefab, rootId](EntityId id) -> std::optional<EntityId>
				{
					if (id == prefab.rootId)
						return rootId;
					return prefab.entities.contains(id) ? std::optional(Prefabs::DeriveId(id, rootId)) : std::nullopt;
				};
		}
		EntityId ToPrefab(const Prefab& prefab, EntityId rootId, EntityId id)
		{
			return id == rootId ? prefab.rootId : Prefabs::DeriveId(id, rootId);
		}

		// The components of an entity of the prefab, as they are in an instance.
		json GetComponents(const Prefab& prefab, const json& source, EntityId rootId)
		{
			json components = source["components"];
			const MapId map = ToInstance(prefab, rootId);
			for (auto& [name, fields] : components.items())
				MapReferences(name, fields, map);
			return components;
		}

		// What makes 'source', an entity of the prefab, into one with this name and these components.
		json MakePatch(const Prefab& prefab, const json& source, EntityId rootId, const json& name, const json& components)
		{
			json patch = json::object();
			if (name != source["name"])
				patch["name"] = name;
			const json original = GetComponents(prefab, source, rootId);
			for (const auto& [component, fields] : components.items())
			{
				const auto it = original.find(component);
				if (it == original.end())
				{
					patch["addedComponents"][component] = fields;
					continue;
				}
				if (*it == fields)
					continue;
				if (!fields.is_object() || !it->is_object())
				{
					patch["addedComponents"][component] = fields; // An unknown one: as a whole.
					continue;
				}
				for (const auto& [field, value] : fields.items())
				{
					if (const auto old = it->find(field); old == it->end() || *old != value)
						patch["components"][component][field] = value;
				}
			}
			for (const auto& [component, fields] : original.items())
			{
				if (!components.contains(component))
					patch["removedComponents"].push_back(component);
			}
			return patch;
		}

		void RemovePlacement(json& patch)
		{
			const auto components = patch.find("components");
			if (components == patch.end() || !components->contains("Transform"))
				return;
			json& transform = (*components)["Transform"];
			transform.erase("Position");
			transform.erase("Rotation");
			if (transform.empty())
				components->erase("Transform");
			if (components->empty())
				patch.erase("components");
		}

		// Walks the prefab next to the instance.
		class Collapser
		{
		public:
			Collapser(const Prefab& prefab, EntityId rootId) : m_Prefab(prefab), m_RootId(rootId) {}

			json m_Entities = json::object();
			json m_Removed = json::array();

			json Visit(const json& source, const json& entity)
			{
				json patch = MakePatch(m_Prefab, source, m_RootId, entity["name"], entity["components"]);

				const json& children = Array(entity, "children");
				std::vector<bool> isOwn(children.size(), false);
				for (const json& sourceChild : Array(source, "children"))
				{
					const EntityId id = Prefabs::DeriveId(GetNodeId(sourceChild), m_RootId);
					size_t i = 0;
					while (i < children.size() && (GetNodeId(children[i]) != id || children[i].contains("prefab")))
						++i;
					if (i == children.size())
					{
						m_Removed.push_back(sourceChild["id"]);
						continue;
					}
					isOwn[i] = true;
					json childPatch = Visit(sourceChild, children[i]);
					if (!childPatch.empty())
						m_Entities[std::to_string(GetNodeId(sourceChild))] = std::move(childPatch);
				}
				for (size_t i = 0; i < children.size(); ++i)
				{
					if (!isOwn[i])
						patch["children"].push_back(children[i]);
				}
				return patch;
			}

		private:
			const Prefab& m_Prefab;
			EntityId m_RootId;
		};

		class Expander
		{
		public:
			Expander(const Prefab& prefab, EntityId rootId, const json& node)
				: m_Prefab(prefab), m_RootId(rootId), m_Node(node), m_Entities(Object(node, "entities"))
			{
				for (const json& id : Array(node, "removed"))
				{
					if (prefab.entities.contains(ToId(id)))
						m_Removed.insert(ToId(id));
					else if (prefab.isMissing)
						m_Unused["removed"].push_back(id);
				}
				FindUsed(prefab.document);
				for (const auto& [id, patch] : m_Entities.items())
				{
					if (!patch.is_object())
						throw std::runtime_error("The entity " + id + " of a prefab instance must be an object.");
					if (!m_UsedKeys.contains(id))
						m_Unused["entities"][id] = patch;
				}
			}

			json Run()
			{
				json result = Visit(m_Prefab.document, m_Node, m_Unused);
				result["id"] = m_RootId;
				return result;
			}

			json m_Unused = json::object();

		private:
			// The entities of the prefab that the instance has.
			void FindUsed(const json& source)
			{
				m_Used.insert(GetNodeId(source));
				if (&source != &m_Prefab.document)
					m_UsedKeys.insert(std::to_string(GetNodeId(source)));
				for (const json& child : Array(source, "children"))
				{
					if (!m_Removed.contains(GetNodeId(child)))
						FindUsed(child);
				}
			}

			json Visit(const json& source, const json& patch, json& unused)
			{
				json components = GetComponents(m_Prefab, source, m_RootId);
				for (const json& name : Array(patch, "removedComponents"))
				{
					if (!name.is_string())
						throw std::runtime_error("\"removedComponents\" of a prefab instance must be names.");
					if (components.erase(name.get<std::string>()) == 0 && m_Prefab.isMissing)
						unused["removedComponents"].push_back(name);
				}
				for (const auto& [name, fields] : Object(patch, "components").items())
				{
					const auto it = components.find(name);
					if (it != components.end() && it->is_object() && fields.is_object())
						it->update(fields);
					else
						unused["components"][name] = fields;
				}
				for (const auto& [name, fields] : Object(patch, "addedComponents").items())
				{
					// The prefab may have got it since.
					const auto it = components.find(name);
					if (it != components.end() && it->is_object() && fields.is_object())
						it->update(fields);
					else
						components[name] = fields;
				}

				json children = json::array();
				for (const json& child : Array(source, "children"))
				{
					if (m_Removed.contains(GetNodeId(child)))
						continue;
					static const json s_NoPatch = json::object();
					const std::string key = std::to_string(GetNodeId(child));
					const auto it = m_Entities.find(key);
					json childUnused = json::object();
					children.push_back(Visit(child, it != m_Entities.end() ? *it : s_NoPatch, childUnused));
					if (!childUnused.empty())
						m_Unused["entities"][key] = std::move(childUnused);
				}
				for (const json& child : Array(patch, "children"))
				{
					// Not twice: an entity that was added here may have been applied to the prefab since.
					if (!child.is_object() || !m_Used.contains(Prefabs::DeriveId(GetNodeId(child), m_RootId)))
						children.push_back(child);
				}

				json result{ {"id", Prefabs::DeriveId(GetNodeId(source), m_RootId)}, {"components", std::move(components)} };
				result["name"] = patch.contains("name") ? patch["name"] : source["name"];
				if (!children.empty())
					result["children"] = std::move(children);
				return result;
			}

			const Prefab& m_Prefab;
			EntityId m_RootId;
			const json& m_Node;
			const json& m_Entities;
			std::set<EntityId> m_Removed;
			std::set<EntityId> m_Used;
			std::set<std::string> m_UsedKeys;
		};

		// The prefabs that a document (or a part of one) names.
		void CollectPrefabs(const json& node, std::set<std::string>& out)
		{
			if (node.is_object())
			{
				if (const auto it = node.find("prefab"); it != node.end() && it->is_string())
				{
					const std::string path = Prefabs::ResolvePath(it->get<std::string>());
					out.insert(path);
					const std::set<std::string>& inner = Prefabs::Get(path)->dependencies;
					out.insert(inner.begin(), inner.end());
				}
				for (const char* pKey : { "children", "entities", "layers" })
				{
					if (const auto it = node.find(pKey); it != node.end())
						CollectPrefabs(*it, out);
				}
			}
			if (node.is_object() || node.is_array())
			{
				for (const auto& [key, value] : node.items())
				{
					if (node.is_array() || (!key.empty() && std::isdigit((unsigned char)key[0]))) // "entities": id -> patch.
						CollectPrefabs(value, out);
				}
			}
		}

		// 'root' as in a level file.
		bool WriteFile(json root, LevelDimension dimension, const std::string& path, std::string* pError)
		{
			std::set<std::string> dependencies;
			CollectPrefabs(root, dependencies);
			if (dependencies.contains(path))
			{
				if (pError)
					*pError = "The prefab '" + Prefabs::GetReference(path) + "' cannot contain itself.";
				return false;
			}
			return LevelSerializer::WriteJsonFile(json{ {"format", Prefabs::FormatName}, {"version", Prefabs::FormatVersion},
				{"dimension", LevelDimensionToString(dimension)}, {"root", std::move(root)} }, path, pError);
		}


		bool Fail(std::string* pError, const std::string& message)
		{
			if (pError)
				*pError = message;
			return false;
		}

		// The ids that the entities of the instance 'liveRoot', or what will be one, get in the prefab where it is
		// 'fileRoot'. Below an instance in it (innerLive, or invalid), ids follow from the id of that one.
		void MapIds(const Level& level, ECS::Entity entity, EntityId liveRoot, EntityId fileRoot, EntityId innerLive, EntityId innerFile,
			std::unordered_map<EntityId, EntityId>& out)
		{
			const EntityId id = level.GetId(entity);
			EntityId fileId = id == liveRoot ? fileRoot : Prefabs::DeriveId(id, liveRoot);
			if (id != liveRoot && innerLive != InvalidEntityId)
				fileId = Prefabs::DeriveId(Prefabs::DeriveId(id, innerLive), innerFile);
			out[id] = fileId;
			if (level.GetRegistry().Has<PrefabInstanceComponent>(entity))
			{
				innerLive = id;
				innerFile = fileId;
			}
			for (ECS::Entity child : level.GetChildren(entity))
				MapIds(level, child, liveRoot, fileRoot, innerLive, innerFile, out);
		}

		// Makes every reference in the level follow entities that get other ids.
		void RemapLevel(Level& level, const std::unordered_map<EntityId, EntityId>& ids)
		{
			if (ids.empty())
				return;
			std::vector<ECS::Entity> entities;
			level.ForEachInDrawOrder([&](ECS::Entity entity, const Layer&, uint32) { entities.push_back(entity); });
			for (ECS::Entity entity : entities)
				ComponentReflection::RemapReferences(level.GetRegistry(), entity, ids);
		}

		// Puts 'node' in the place of 'entity'.
		ECS::Entity Replace(Level& level, ECS::Entity entity, const json& node)
		{
			const int32 index = level.GetSiblingIndex(entity);
			const ECS::Entity parent = level.GetParent(entity);
			const LayerId layer = level.GetLayerOf(entity);
			level.DestroyEntity(entity);
			const ECS::Entity result = LevelSerializer::EntityFromJson(level, node, layer, parent);
			level.SetSiblingIndex(result, index);
			return result;
		}

		// Moves the parts of an entity's patch that the change selects from 'rest' to the result.
		json TakeParts(json& rest, const PrefabChange& change)
		{
			json taken = json::object();
			const auto cleanUp = [](json& object, const char* pKey) { if (object.contains(pKey) && object[pKey].empty()) object.erase(pKey); };
			if (change.component.empty())
			{
				if (rest.contains("name"))
				{
					taken["name"] = rest["name"];
					rest.erase("name");
				}
				return taken;
			}
			if (const auto it = rest.find("components"); it != rest.end() && it->contains(change.component))
			{
				json& fields = (*it)[change.component];
				if (change.field.empty())
				{
					taken["components"][change.component] = fields;
					it->erase(change.component);
				}
				else if (fields.contains(change.field))
				{
					taken["components"][change.component][change.field] = fields[change.field];
					fields.erase(change.field);
					cleanUp(*it, change.component.c_str());
				}
				cleanUp(rest, "components");
			}
			if (!change.field.empty())
				return taken;
			if (const auto it = rest.find("addedComponents"); it != rest.end() && it->contains(change.component))
			{
				taken["addedComponents"][change.component] = (*it)[change.component];
				it->erase(change.component);
				cleanUp(rest, "addedComponents");
			}
			if (const auto it = rest.find("removedComponents"); it != rest.end())
			{
				if (const auto name = std::find(it->begin(), it->end(), json(change.component)); name != it->end())
				{
					taken["removedComponents"].push_back(*name);
					it->erase(name);
					cleanUp(rest, "removedComponents");
				}
			}
			return taken;
		}

		json TakePlacement(const json& node)
		{
			json placement = json::object();
			const json& transform = Object(Object(node, "components"), "Transform");
			for (const char* pField : { "Position", "Rotation" })
			{
				if (transform.contains(pField))
					placement["Transform"][pField] = transform[pField];
			}
			return placement;
		}

		// Splits an instance as in a file: 'rest' keeps what the change does not select.
		json TakeChange(const Prefab& prefab, json& rest, const PrefabChange& change)
		{
			const EntityId rootId = GetNodeId(rest);
			if (change.entity == InvalidEntityId)
			{
				json taken = std::move(rest);
				rest = json{ {"id", taken["id"]}, {"prefab", taken["prefab"]}, {"components", TakePlacement(taken)} };
				RemovePlacement(taken);
				return taken;
			}
			if (change.entity == rootId)
			{
				json placement = TakePlacement(rest);
				RemovePlacement(rest);
				json taken = TakeParts(rest, change);
				Merge(rest["components"], placement);
				return taken;
			}
			const std::string key = std::to_string(ToPrefab(prefab, rootId, change.entity));
			if (!rest.contains("entities") || !rest["entities"].contains(key))
				return json::object();
			json taken = json::object();
			json parts = TakeParts(rest["entities"][key], change);
			if (!parts.empty())
				taken["entities"][key] = std::move(parts);
			return taken;
		}
	}

	bool PrefabOverrides::HasField(const std::string& component, const std::string& field) const
	{
		const auto components = patch.find("components");
		return components != patch.end() && components->contains(component) && (*components)[component].contains(field);
	}

	bool PrefabOverrides::IsAddedComponent(const std::string& component) const
	{
		const auto components = patch.find("addedComponents");
		return components != patch.end() && components->contains(component);
	}

	// ------------------------------------------------------- Files -------------------------------------------------------

	std::string Prefabs::GetFolder()
	{
		return Engine::GetDataFilePath(false) + "Prefabs/";
	}

	std::string Prefabs::ResolvePath(const std::string& path)
	{
		// One form for each file, so that paths can be compared.
		const std::string resolved = LevelSerializer::ResolvePath(path, GetFolder(), FileExtension);
		std::error_code ec;
		const std::filesystem::path absolute = std::filesystem::absolute(resolved, ec).lexically_normal();
		const std::filesystem::path folder = std::filesystem::absolute(GetFolder(), ec).lexically_normal();
		const std::string relative = absolute.lexically_relative(folder).generic_string();
		return relative.empty() || relative.starts_with("..") ? absolute.generic_string() : GetFolder() + relative;
	}

	std::string Prefabs::GetReference(const std::string& path)
	{
		const std::string resolved = ResolvePath(path);
		return resolved.starts_with(GetFolder()) ? resolved.substr(GetFolder().size()) : resolved;
	}

	bool Prefabs::IsPrefabFile(const std::string& path)
	{
		return path.ends_with(FileExtension);
	}

	std::vector<std::string> Prefabs::ListFiles()
	{
		std::vector<std::string> names;
		const std::filesystem::path folder = GetFolder();
		std::error_code error;
		for (auto it = std::filesystem::recursive_directory_iterator(folder, error); !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error))
		{
			std::error_code fileError;
			if (it->is_regular_file(fileError) && IsPrefabFile(it->path().filename().string()))
				names.push_back(it->path().lexically_relative(folder).generic_string());
		}
		std::sort(names.begin(), names.end());
		return names;
	}

	LevelLoadResult Prefabs::LoadFile(const std::string& path)
	{
		LevelLoadResult result;
		const std::string resolved = ResolvePath(path);
		const json document = LevelSerializer::ReadJsonFile(resolved, result.error);
		if (!result.error.empty())
			return result;
		if (!document.is_object() || !document.contains("format") || document["format"] != FormatName)
		{
			result.error = std::string("The file is not a prefab: \"format\" is not \"") + FormatName + "\".";
			return result;
		}
		if (!document.contains("version") || !document["version"].is_number_integer() || document["version"].get<int>() > FormatVersion)
		{
			result.error = "The prefab has no \"version\" that this build reads (up to " + std::to_string(FormatVersion) + ").";
			return result;
		}
		if (!document.contains("root") || !document["root"].is_object())
		{
			result.error = "The prefab has no \"root\" entity.";
			return result;
		}
		json level{ {"format", LevelSerializer::FormatName}, {"version", LevelSerializer::FormatVersion}, {"name", LevelSerializer::GetLevelNameFromPath(resolved)},
			{"layers", json::array({ json{ {"name", "Prefab"}, {"entities", json::array({ document["root"] })} } })} };
		if (document.contains("dimension"))
			level["settings"]["dimension"] = document["dimension"];
		return LevelSerializer::FromJson(level);
	}

	bool Prefabs::SaveFile(Level& level, const std::string& path, std::string* pError)
	{
		std::vector<ECS::Entity> roots;
		for (const Layer& layer : level.GetLayers())
			roots.insert(roots.end(), layer.roots.begin(), layer.roots.end());
		if (roots.size() != 1)
			return Fail(pError, "A prefab needs one root entity, and this has " + std::to_string(roots.size()) + ". Make the others children of it.");
		return WriteFile(LevelSerializer::EntityToJson(level, roots[0]), level.GetSettings().dimension, ResolvePath(path), pError);
	}

	std::shared_ptr<const Prefab> Prefabs::Get(const std::string& path)
	{
		const std::string resolved = ResolvePath(path);
		std::unordered_map<std::string, std::shared_ptr<const Prefab>>& cache = GetCache();
		if (const auto it = cache.find(resolved); it != cache.end())
			return it->second;

		auto pPrefab = std::make_shared<Prefab>();
		pPrefab->path = resolved;
		pPrefab->fileHash = HashFile(resolved);
		std::vector<std::string>& loading = GetLoading();
		const bool isCycle = std::find(loading.begin(), loading.end(), resolved) != loading.end();
		LevelLoadResult result;
		if (isCycle)
			result.error = "It contains itself.";
		else
		{
			loading.push_back(resolved);
			result = LoadFile(resolved);
			loading.pop_back();
		}
		for (const std::string& warning : result.warningSummary)
			RS_LOG_WARNING("Prefab '{}': {}", resolved, warning);
		if (!result)
		{
			RS_LOG_ERROR("Failed to load the prefab '{}': {}", resolved, result.error);
			pPrefab->isMissing = true;
			pPrefab->pLevel = std::make_unique<Level>("Missing");
			pPrefab->pLevel->CreateEntity(LevelSerializer::GetLevelNameFromPath(resolved), pPrefab->pLevel->CreateLayer("Prefab"));
		}
		else
			pPrefab->pLevel = std::move(result.pLevel);

		Level& level = *pPrefab->pLevel;
		pPrefab->root = level.GetLayers()[0].roots[0];
		pPrefab->rootId = level.GetId(pPrefab->root);
		for (ECS::Entity entity : level.GetRegistry().GetEntitiesWith<PrefabInstanceComponent>())
		{
			const std::string inner = ResolvePath(level.GetRegistry().Get<PrefabInstanceComponent>(entity).prefab);
			pPrefab->dependencies.insert(inner);
			const auto it = cache.find(inner);
			if (it != cache.end())
				pPrefab->dependencies.insert(it->second->dependencies.begin(), it->second->dependencies.end());
		}
		pPrefab->document = LevelSerializer::EntityToJson(level, pPrefab->root, false);
		const std::function<void(const json&)> index = [&](const json& node)
			{
				pPrefab->entities[GetNodeId(node)] = &node;
				for (const json& child : Array(node, "children"))
					index(child);
			};
		index(pPrefab->document);
		// The one being loaded further out is the one to keep.
		if (!isCycle)
			cache[resolved] = pPrefab;
		return pPrefab;
	}

	void Prefabs::ClearCache()
	{
		GetCache().clear();
	}

	bool Prefabs::IsOutdated(const std::string& path)
	{
		const auto it = GetCache().find(ResolvePath(path));
		return it != GetCache().end() && it->second->fileHash != HashFile(it->first);
	}

	// ----------------------------------------------------- Instances -----------------------------------------------------

	ECS::Entity Prefabs::Instantiate(Level& level, const std::string& path, LayerId layer, ECS::Entity parent, std::optional<glm::vec3> position)
	{
		const std::shared_ptr<const Prefab> pPrefab = Get(path);
		if (pPrefab->isMissing)
		{
			RS_LOG_ERROR("The prefab '{}' cannot be placed: it could not be loaded.", path);
			return ECS::NullEntity;
		}
		const ECS::Entity root = level.CreateEntity("", layer, parent);
		if (!root)
			return root;
		Fill(level, root, *pPrefab);
		if (position)
			level.GetRegistry().Get<TransformComponent>(root).position = *position;
		TransformSystem::UpdateSubtree(level.GetRegistry(), root);
		return root;
	}

	void Prefabs::Fill(Level& level, ECS::Entity root, const Prefab& prefab)
	{
		const ECS::ComponentTypeId exclude[] = { ECS::GetComponentTypeId<HierarchyComponent>(), ECS::GetComponentTypeId<PrefabInstanceComponent>() };
		const EntityId rootId = level.GetId(root);
		std::unordered_map<EntityId, EntityId> ids;
		std::vector<ECS::Entity> created;
		const std::function<void(ECS::Entity, ECS::Entity)> copy = [&](ECS::Entity source, ECS::Entity entity)
			{
				ids[prefab.pLevel->GetId(source)] = level.GetId(entity);
				created.push_back(entity);
				prefab.pLevel->GetRegistry().CopyComponentsTo(level.GetRegistry(), source, entity, exclude);
				for (ECS::Entity child : prefab.pLevel->GetChildren(source))
					copy(child, level.CreateEntity("", InvalidLayerId, entity, DeriveId(prefab.pLevel->GetId(child), rootId)));
			};
		copy(prefab.root, root);
		for (ECS::Entity entity : created)
			ComponentReflection::RemapReferences(level.GetRegistry(), entity, ids);
		level.GetRegistry().Add<PrefabInstanceComponent>(root).prefab = GetReference(prefab.path);
	}

	ECS::Entity Prefabs::GetInstanceRoot(const Level& level, ECS::Entity entity)
	{
		while (!entity.IsNull() && !level.GetRegistry().Has<PrefabInstanceComponent>(entity))
			entity = level.GetParent(entity);
		return entity;
	}

	bool Prefabs::IsPartOfPrefab(const Level& level, ECS::Entity entity)
	{
		const ECS::Entity root = GetInstanceRoot(level, entity);
		if (root.IsNull() || root == entity)
			return false;
		return Get(level.GetRegistry().Get<PrefabInstanceComponent>(root).prefab)->entities.contains(DeriveId(level.GetId(entity), level.GetId(root)));
	}

	PrefabOverrides Prefabs::GetOverrides(Level& level, ECS::Entity entity)
	{
		PrefabOverrides result;
		result.root = GetInstanceRoot(level, entity);
		if (result.root.IsNull())
			return result;
		const std::shared_ptr<const Prefab> pPrefab = Get(level.GetRegistry().Get<PrefabInstanceComponent>(result.root).prefab);
		const EntityId rootId = level.GetId(result.root);
		const auto it = pPrefab->entities.find(ToPrefab(*pPrefab, rootId, level.GetId(entity)));
		if (it == pPrefab->entities.end())
		{
			result.isAdded = true;
			return result;
		}
		result.patch = MakePatch(*pPrefab, *it->second, rootId, level.GetEntityName(entity), LevelSerializer::ComponentsToJson(level, entity));
		if (entity == result.root)
			RemovePlacement(result.patch);
		return result;
	}

	bool Prefabs::HasOverrides(Level& level, ECS::Entity root)
	{
		json node = LevelSerializer::EntityToJson(level, root);
		RemovePlacement(node);
		return node.size() > 2; // "id" and "prefab".
	}

	bool Prefabs::IsPlacement(const std::string& component, const std::string& field)
	{
		return component == "Transform" && (field == "Position" || field == "Rotation");
	}

	ECS::Entity Prefabs::Create(Level& level, ECS::Entity entity, const std::string& path, std::string* pError)
	{
		const std::string resolved = ResolvePath(path);
		if (!level.IsValid(entity) || IsPartOfPrefab(level, entity))
		{
			Fail(pError, "The entity is part of another prefab. Unpack that instance first.");
			return ECS::NullEntity;
		}
		std::set<std::string> used;
		CollectPrefabs(LevelSerializer::ToJson(level), used);
		if (used.contains(resolved))
		{
			Fail(pError, "The level has instances of '" + GetReference(resolved) + "'. Open that prefab to change it, or use another name.");
			return ECS::NullEntity;
		}

		const EntityId rootId = level.GetId(entity);
		// Any id will do for the root in the file: instances use their own.
		const EntityId fileRoot = level.GenerateId();
		std::unordered_map<EntityId, EntityId> ids;
		MapIds(level, entity, rootId, fileRoot, InvalidEntityId, InvalidEntityId, ids);

		json node = LevelSerializer::EntityToJson(level, entity);
		MapNode(node, [&ids](EntityId id) -> std::optional<EntityId>
			{
				const auto it = ids.find(id);
				return it != ids.end() ? it->second : InvalidEntityId; // The prefab knows nothing outside.
			});
		node["components"]["Transform"]["Position"] = json::array({ 0.f, 0.f, 0.f });
		if (!WriteFile(std::move(node), level.GetSettings().dimension, resolved, pError))
			return ECS::NullEntity;
		ClearCache();

		// The same entities as an instance. Those of instances in it get their ids from the new prefab now.
		std::unordered_map<EntityId, EntityId> changed;
		for (const auto& [id, fileId] : ids)
		{
			const EntityId newId = id == rootId ? rootId : DeriveId(fileId, rootId);
			if (newId != id)
				changed[id] = newId;
		}
		RemapLevel(level, changed);
		json whole = LevelSerializer::EntityToJson(level, entity, false);
		const std::function<void(json&)> setIds = [&](json& part)
			{
				if (const auto it = changed.find(GetNodeId(part)); it != changed.end())
					part["id"] = it->second;
				if (part.contains("children"))
				{
					for (json& child : part["children"])
						setIds(child);
				}
			};
		setIds(whole);
		const ECS::Entity instance = Replace(level, entity, whole);
		level.GetRegistry().Add<PrefabInstanceComponent>(instance).prefab = GetReference(resolved);
		return instance;
	}

	bool Prefabs::Apply(Level& level, ECS::Entity root, const PrefabChange& change, std::string* pError)
	{
		const PrefabInstanceComponent* pInstance = level.GetRegistry().TryGet<PrefabInstanceComponent>(root);
		if (!pInstance)
			return Fail(pError, "The entity is not the root of a prefab instance.");
		const std::shared_ptr<const Prefab> pPrefab = Get(pInstance->prefab);
		if (pPrefab->isMissing)
			return Fail(pError, "The prefab '" + pInstance->prefab + "' could not be loaded.");

		json rest = LevelSerializer::EntityToJson(level, root);
		json patch = TakeChange(*pPrefab, rest, change);
		LevelLoadResult file = LoadFile(pPrefab->path);
		if (!file)
			return Fail(pError, file.error);
		Level& target = *file.pLevel;

		const EntityId rootId = level.GetId(root);
		std::unordered_map<EntityId, EntityId> ids;
		// Entities of the prefab and those added to it. Instances that were added decide the ids of what is in them.
		const std::function<void(ECS::Entity)> mapIds = [&](ECS::Entity entity)
			{
				if (entity != root && level.GetRegistry().Has<PrefabInstanceComponent>(entity))
				{
					MapIds(level, entity, rootId, pPrefab->rootId, InvalidEntityId, InvalidEntityId, ids);
					return;
				}
				ids[level.GetId(entity)] = ToPrefab(*pPrefab, rootId, level.GetId(entity));
				for (ECS::Entity child : level.GetChildren(entity))
					mapIds(child);
			};
		mapIds(root);

		size_t applied = 0;
		bool refersOutside = false;
		const MapId toFile = [&](EntityId id) -> std::optional<EntityId>
			{
				// With everything, what was added goes along. A single field can only refer to what is there.
				const auto it = ids.find(id);
				if (it != ids.end() && (change.entity == InvalidEntityId || pPrefab->entities.contains(it->second)))
					return it->second;
				refersOutside = true;
				return InvalidEntityId;
			};
		const auto applyPatch = [&](EntityId fileId, const json& part)
			{
				const ECS::Entity entity = target.Resolve(EntityRef{ fileId });
				if (!entity)
					return; // Unused overrides.
				if (part.contains("name"))
				{
					target.SetEntityName(entity, part["name"].get<std::string>());
					++applied;
				}
				for (const char* pKey : { "components", "addedComponents" })
				{
					const bool isAdded = pKey[0] == 'a';
					for (const auto& [component, fields] : Object(part, pKey).items())
					{
						if (!isAdded && !LevelSerializer::ComponentsToJson(target, entity).contains(component))
							continue; // Unused.
						json accepted = json::object();
						if (!fields.is_object())
							accepted = fields;
						else
						{
							for (const auto& [field, value] : fields.items())
							{
								json single{ {field, value} };
								refersOutside = false;
								MapReferences(component, single, toFile);
								if (!refersOutside || isAdded) // An added component is applied without them.
									accepted[field] = single[field];
							}
							if (accepted.empty() && !fields.empty())
								continue;
						}
						LevelSerializer::ComponentsFromJson(target, entity, json{ {component, std::move(accepted)} });
						++applied;
					}
				}
				for (const json& name : Array(part, "removedComponents"))
				{
					const ComponentInfo* pInfo = ComponentReflection::Find(name.get<std::string>());
					if (pInfo ? UnknownData::RemoveComponent(target.GetRegistry(), entity, *pInfo) :
						UnknownData::RemoveUnknownComponent(target.GetRegistry(), entity, name.get<std::string>()))
						++applied;
				}
				for (json child : Array(part, "children"))
				{
					MapNode(child, toFile);
					LevelSerializer::EntityFromJson(target, child, InvalidLayerId, entity);
					++applied;
				}
			};
		// First, so an entity that is in another place now can be made there.
		for (const json& id : Array(patch, "removed"))
		{
			if (const ECS::Entity entity = target.Resolve(EntityRef{ ToId(id) }))
			{
				target.DestroyEntity(entity);
				++applied;
			}
		}
		applyPatch(pPrefab->rootId, patch);
		for (const auto& [key, part] : Object(patch, "entities").items())
			applyPatch(std::strtoull(key.c_str(), nullptr, 10), part);
		if (applied == 0)
			return Fail(pError, "There is nothing to apply. A reference to an entity outside the prefab cannot be.");
		if (!SaveFile(target, pPrefab->path, pError))
			return false;

		std::unordered_map<EntityId, EntityId> changed;
		for (const auto& [id, fileId] : ids)
		{
			const EntityId newId = id == rootId ? rootId : DeriveId(fileId, rootId);
			if (newId != id && change.entity == InvalidEntityId)
				changed[id] = newId;
		}
		RemapLevel(level, changed);
		return true;
	}

	ECS::Entity Prefabs::Revert(Level& level, ECS::Entity root, const PrefabChange& change)
	{
		const PrefabInstanceComponent* pInstance = level.GetRegistry().TryGet<PrefabInstanceComponent>(root);
		if (!pInstance)
			return root;
		json rest = LevelSerializer::EntityToJson(level, root);
		TakeChange(*Get(pInstance->prefab), rest, change);
		return Replace(level, root, rest);
	}

	// ------------------------------------------------------- JSON -------------------------------------------------------

	EntityId Prefabs::DeriveId(EntityId id, EntityId instanceRoot)
	{
		// SplitMix64's mixing of the root's id, so that ids of different instances have nothing in common.
		uint64 z = instanceRoot + 0x9E3779B97F4A7C15ull;
		z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
		z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
		return id ^ ((z ^ (z >> 31)) & MaxEntityId);
	}

	nlohmann::json Prefabs::Expand(const nlohmann::json& node, EntityId rootId, nlohmann::json* pUnused)
	{
		if (!node.contains("prefab") || !node["prefab"].is_string())
			throw std::runtime_error("\"prefab\" of an instance must be a string.");
		const std::shared_ptr<const Prefab> pPrefab = Get(node["prefab"].get<std::string>());
		Expander expander(*pPrefab, rootId, node);
		json result = expander.Run();
		if (pUnused)
			*pUnused = std::move(expander.m_Unused);
		return result;
	}

	nlohmann::json Prefabs::Collapse(const nlohmann::json& entity, const PrefabInstanceComponent& instance)
	{
		const std::shared_ptr<const Prefab> pPrefab = Get(instance.prefab);
		const EntityId rootId = GetNodeId(entity);
		Collapser collapser(*pPrefab, rootId);
		json node = collapser.Visit(pPrefab->document, entity);
		node["id"] = rootId;
		node["prefab"] = instance.prefab;
		if (const auto transform = entity["components"].find("Transform"); transform != entity["components"].end())
		{
			for (const char* pField : { "Position", "Rotation" })
				node["components"]["Transform"][pField] = (*transform)[pField];
		}
		if (!collapser.m_Entities.empty())
			node["entities"] = std::move(collapser.m_Entities);
		if (!collapser.m_Removed.empty())
			node["removed"] = std::move(collapser.m_Removed);
		Merge(node, instance.unused);
		return node;
	}

	void Prefabs::ExpandAll(nlohmann::json& levelDocument)
	{
		const std::function<void(json&)> expand = [&expand](json& node)
			{
				if (node.contains("prefab"))
				{
					json prefab = node["prefab"];
					node = Expand(node, GetNodeId(node));
					node["prefab"] = std::move(prefab);
				}
				if (const auto it = node.find("children"); it != node.end())
				{
					for (json& child : *it)
						expand(child);
				}
			};
		for (json& layer : levelDocument["layers"])
		{
			for (json& entity : layer["entities"])
				expand(entity);
		}
	}
}
