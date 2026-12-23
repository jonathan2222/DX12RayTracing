#include "PreCompiled.h"
#include "Scene/LevelSerializer.h"

#include "Core/Engine.h"
#include "Scene/ComponentReflection.h"
#include "Scene/Lighting.h"
#include "Scene/Level.h"
#include "Scene/Prefab.h"
#include "Scene/Systems.h"
#include "Scene/UnknownData.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>

namespace RS
{
	namespace
	{
		using json = nlohmann::json;

		// The entity's name is stored as "name" on the entity, so the Name component is not repeated in "components".
		bool IsSavedComponent(const ComponentInfo& info)
		{
			return info.typeId != ECS::GetComponentTypeId<NameComponent>();
		}

		json WriteComponents(Level& level, ECS::Entity entity)
		{
			// What this build does not know is written back as it was read. Known components and fields win over it.
			const UnknownDataComponent* pUnknown = level.GetRegistry().TryGet<UnknownDataComponent>(entity);
			json components = pUnknown ? pUnknown->components : json::object();
			for (const ComponentInfo& info : ComponentReflection::GetAll())
			{
				void* pComponent = level.GetRegistry().GetRaw(entity, info.typeId);
				if (!pComponent)
					continue;

				json fields = IsSavedComponent(info) ? ComponentReflection::ComponentToJson(info, pComponent) : json::object();
				if (pUnknown && pUnknown->fields.contains(info.name))
				{
					for (const auto& [name, value] : pUnknown->fields[info.name].items())
					{
						if (!info.FindField(name))
							fields[name] = value;
					}
				}
				if (IsSavedComponent(info) || !fields.empty())
					components[info.name] = std::move(fields);
			}

			return components;
		}

		json WriteEntity(Level& level, ECS::Entity entity, bool linkPrefabs)
		{
			json node{ {"id", level.GetId(entity)}, {"name", level.GetEntityName(entity)}, {"components", WriteComponents(level, entity)} };

			const std::vector<ECS::Entity>& children = level.GetChildren(entity);
			if (!children.empty())
			{
				json childArray = json::array();
				for (ECS::Entity child : children)
					childArray.push_back(WriteEntity(level, child, linkPrefabs));
				node["children"] = std::move(childArray);
			}
			if (linkPrefabs)
			{
				if (const PrefabInstanceComponent* pInstance = level.GetRegistry().TryGet<PrefabInstanceComponent>(entity))
					return Prefabs::Collapse(node, *pInstance);
			}
			return node;
		}

		// Throws std::runtime_error for a broken structure. Adds warnings for what it does not know or cannot use.
		class Reader
		{
		public:
			explicit Reader(std::vector<std::string>& warnings) : m_Warnings(warnings) {}

			void ReadLayers(Level& level, const json& layers)
			{
				if (!layers.is_array())
					throw std::runtime_error("'layers' must be an array.");

				for (size_t layerIndex = 0; layerIndex < layers.size(); ++layerIndex)
				{
					const json& layerJson = layers[layerIndex];
					const std::string where = "layers[" + std::to_string(layerIndex) + "]";
					if (!layerJson.is_object())
						throw std::runtime_error(where + " must be an object.");

					const LayerId layerId = level.CreateLayer(ReadString(layerJson, "name", "Layer " + std::to_string(layerIndex + 1), where));
					Layer& layer = *level.GetLayer(layerId);
					layer.visible = ReadBool(layerJson, "visible", true, where);
					layer.locked = ReadBool(layerJson, "locked", false, where);

					if (layerJson.contains("entities"))
					{
						const json& entities = layerJson["entities"];
						if (!entities.is_array())
							throw std::runtime_error(where + ".entities must be an array.");
						for (size_t i = 0; i < entities.size(); ++i)
							ReadEntity(level, entities[i], layerId, ECS::NullEntity, where + ".entities[" + std::to_string(i) + "]");
					}
				}
			}

			// The warnings, with those about components joined per component name: a level can have the same one for
			// every entity.
			std::vector<std::string> MakeSummary() const
			{
				std::vector<std::string> summary = m_StructureWarnings;
				for (const auto& [name, issues] : m_ComponentIssues)
				{
					if (issues.unknownCount > 0)
						summary.push_back("Unknown component '" + name + "' on " + std::to_string(issues.unknownCount) +
							(issues.unknownCount == 1 ? " entity" : " entities") + "; kept when saving.");
					if (issues.otherCount == 1)
						summary.push_back(issues.firstOther);
					else if (issues.otherCount > 1)
						summary.push_back(std::to_string(issues.otherCount) + " warnings about component '" + name + "'. The first: " + issues.firstOther);
				}
				return summary;
			}

			ECS::Entity ReadEntity(Level& level, const json& node, LayerId layer, ECS::Entity parent, const std::string& where)
			{
				if (!node.is_object())
					throw std::runtime_error(where + " must be an object.");

				const EntityId id = ReadId(node, where);
				const bool isInstance = node.contains("prefab");
				const ECS::Entity entity = level.CreateEntity(ReadString(node, "name", isInstance ? "Prefab" : "Entity", where), layer, parent, id);
				if (!entity)
					throw std::runtime_error(where + ": could not create the entity.");
				if (id != InvalidEntityId && level.GetId(entity) != id)
					WarnStructure("Entity '" + level.GetEntityName(entity) + "' (" + where + ") has the same id as '" +
						level.GetEntityName(level.Resolve(EntityRef{ id })) + "'; it got a new one.");

				if (isInstance)
				{
					PrefabInstanceComponent instance;
					json whole;
					try
					{
						whole = Prefabs::Expand(node, level.GetId(entity), &instance.unused);
					}
					catch (const std::exception& e)
					{
						throw std::runtime_error(where + ": " + e.what());
					}
					instance.prefab = node["prefab"].get<std::string>();
					level.GetRegistry().Add<PrefabInstanceComponent>(entity, std::move(instance));
					level.SetEntityName(entity, ReadString(whole, "name", "Entity", where));
					ReadContent(level, whole, layer, entity, where);
				}
				else
					ReadContent(level, node, layer, entity, where);
				return entity;
			}

			void ReadComponents(Level& level, ECS::Entity entity, const json& components, const std::string& where)
			{
				if (!components.is_object())
					throw std::runtime_error(where + ".components must be an object.");
				for (auto it = components.begin(); it != components.end(); ++it)
					ReadComponent(level, entity, it.key(), it.value(), where);
			}

		private:
			struct ComponentIssues
			{
				uint32 unknownCount = 0;	// Entities that have it, when the component is unknown.
				uint32 otherCount = 0;		// Unknown fields and values that do not fit.
				std::string firstOther;
			};

			void ReadContent(Level& level, const json& node, LayerId layer, ECS::Entity entity, const std::string& where)
			{
				if (node.contains("components"))
					ReadComponents(level, entity, node["components"], where);

				if (node.contains("children"))
				{
					const json& children = node["children"];
					if (!children.is_array())
						throw std::runtime_error(where + ".children must be an array.");
					for (size_t i = 0; i < children.size(); ++i)
						ReadEntity(level, children[i], layer, entity, where + ".children[" + std::to_string(i) + "]");
				}
			}

			void ReadComponent(Level& level, ECS::Entity entity, const std::string& name, const json& fields, const std::string& where)
			{
				const std::string entityName = level.GetEntityName(entity);
				const ComponentInfo* pInfo = ComponentReflection::Find(name);
				if (!pInfo)
				{
					m_Warnings.push_back("Entity '" + entityName + "' (" + where + "): unknown component '" + name + "' kept.");
					++m_ComponentIssues[name].unknownCount;
					level.GetRegistry().GetOrAdd<UnknownDataComponent>(entity).components[name] = fields;
					return;
				}
				if (!fields.is_object())
				{
					WarnComponent(name, "Entity '" + entityName + "' (" + where + "): component '" + name + "' is not an object; skipped.");
					return;
				}

				void* pComponent = pInfo->add(level.GetRegistry(), entity);
				for (auto it = fields.begin(); it != fields.end(); ++it)
				{
					const FieldInfo* pField = pInfo->FindField(it.key());
					if (!pField)
					{
						WarnComponent(name, "Entity '" + entityName + "': component '" + name + "' has no field '" + it.key() + "'; kept.");
						level.GetRegistry().GetOrAdd<UnknownDataComponent>(entity).fields[name][it.key()] = it.value();
						continue;
					}
					try
					{
						ComponentReflection::FieldFromJson(*pField, pComponent, it.value());
					}
					catch (const std::exception& e)
					{
						WarnComponent(name, "Entity '" + entityName + "', component '" + name + "': " + e.what() + " Kept the default.");
					}
				}
			}

			// Invalid if there is none, or it is not one.
			EntityId ReadId(const json& node, const std::string& where)
			{
				auto it = node.find("id");
				if (it == node.end())
					return InvalidEntityId;
				const bool fits = it->is_number_unsigned() ? it->get<uint64>() != InvalidEntityId && it->get<uint64>() <= MaxEntityId
					: it->is_number_integer() && it->get<int64>() > 0;
				if (!fits)
				{
					WarnStructure(where + ".id is not an entity id; it got a new one.");
					return InvalidEntityId;
				}
				return it->get<EntityId>();
			}

			std::string ReadString(const json& object, const char* key, const std::string& fallback, const std::string& where)
			{
				auto it = object.find(key);
				if (it == object.end())
					return fallback;
				if (!it->is_string())
				{
					WarnStructure(where + "." + key + " is not a string; using \"" + fallback + "\".");
					return fallback;
				}
				return it->get<std::string>();
			}

			bool ReadBool(const json& object, const char* key, bool fallback, const std::string& where)
			{
				auto it = object.find(key);
				if (it == object.end())
					return fallback;
				if (!it->is_boolean())
				{
					WarnStructure(where + "." + key + " is not a boolean; using " + (fallback ? "true" : "false") + ".");
					return fallback;
				}
				return it->get<bool>();
			}

			void WarnStructure(const std::string& message)
			{
				m_Warnings.push_back(message);
				m_StructureWarnings.push_back(message);
			}

			void WarnComponent(const std::string& component, const std::string& message)
			{
				m_Warnings.push_back(message);
				ComponentIssues& issues = m_ComponentIssues[component];
				if (issues.otherCount++ == 0)
					issues.firstOther = message;
			}

			std::vector<std::string>& m_Warnings;
			std::vector<std::string> m_StructureWarnings;
			std::map<std::string, ComponentIssues> m_ComponentIssues;
		};

		bool EndsWith(const std::string& text, const std::string& suffix)
		{
			return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
		}
	}

	nlohmann::json LevelSerializer::ToJson(Level& level)
	{
		json layers = json::array();
		for (const Layer& layer : level.GetLayers())
		{
			json entities = json::array();
			for (ECS::Entity root : layer.roots)
				entities.push_back(WriteEntity(level, root, true));

			layers.push_back({
				{"name", layer.name},
				{"visible", layer.visible},
				{"locked", layer.locked},
				{"entities", std::move(entities)},
			});
		}

		return json{
			{"format", FormatName},
			{"version", FormatVersion},
			{"name", level.GetName()},
			{"settings", {
				{"dimension", LevelDimensionToString(level.GetSettings().dimension)},
				{"gravity", { level.GetSettings().gravity.x, level.GetSettings().gravity.y, level.GetSettings().gravity.z }},
				{"lighting", ComponentReflection::ComponentToJson(GetLightingSettingsInfo(), const_cast<LightingSettings*>(&level.GetSettings().lighting))},
			}},
			{"layers", std::move(layers)},
		};
	}

	LevelLoadResult LevelSerializer::FromJson(const nlohmann::json& document)
	{
		LevelLoadResult result;
		try
		{
			if (!document.is_object())
				throw std::runtime_error("The file is not a level: it is not a JSON object.");
			if (document.value("format", std::string()) != FormatName)
				throw std::runtime_error(std::string("The file is not a level: \"format\" is not \"") + FormatName + "\".");
			if (!document.contains("version") || !document["version"].is_number_integer())
				throw std::runtime_error("The level has no \"version\".");
			const int version = document["version"].get<int>();
			if (version > FormatVersion)
				throw std::runtime_error("The level is version " + std::to_string(version) + "; this build reads up to version " +
					std::to_string(FormatVersion) + ".");

			std::string name = "Untitled";
			if (document.contains("name") && document["name"].is_string())
				name = document["name"].get<std::string>();

			auto pLevel = std::make_unique<Level>(name);
			if (document.contains("settings"))
			{
				const json& settings = document["settings"];
				if (!settings.is_object())
					result.warnings.push_back("\"settings\" is not an object; using the default settings.");
				if (settings.is_object() && settings.contains("gravity"))
				{
					const json& gravity = settings["gravity"];
					if (gravity.is_array() && gravity.size() == 3 && std::all_of(gravity.begin(), gravity.end(), [](const json& value) { return value.is_number(); }))
						pLevel->GetSettings().gravity = { gravity[0].get<float>(), gravity[1].get<float>(), gravity[2].get<float>() };
					else
						result.warnings.push_back("settings.gravity must be three numbers; using the default.");
				}
				if (settings.is_object() && settings.contains("lighting"))
				{
					const json& lighting = settings["lighting"];
					if (!lighting.is_object())
						result.warnings.push_back("settings.lighting must be an object; using the default.");
					else
					{
						for (const std::string& warning : ComponentReflection::ReadKnownFields(GetLightingSettingsInfo(), &pLevel->GetSettings().lighting, lighting))
							result.warnings.push_back("settings.lighting: " + warning);
					}
				}
				if (settings.is_object() && settings.contains("dimension"))
				{
					const json& dimension = settings["dimension"];
					if (!dimension.is_string() || !LevelDimensionFromString(dimension.get<std::string>(), pLevel->GetSettings().dimension))
						result.warnings.push_back("settings.dimension must be \"2D\" or \"3D\"; using " +
							std::string(LevelDimensionToString(pLevel->GetSettings().dimension)) + ".");
				}
			}
			result.warningSummary = result.warnings;
			if (document.contains("layers"))
			{
				Reader reader(result.warnings);
				reader.ReadLayers(*pLevel, document["layers"]);
				for (std::string& line : reader.MakeSummary())
					result.warningSummary.push_back(std::move(line));
			}

			// World transforms are derived: compute them now so the level is complete before its first update.
			for (const Layer& layer : pLevel->GetLayers())
			{
				for (ECS::Entity root : layer.roots)
					TransformSystem::UpdateSubtree(pLevel->GetRegistry(), root);
			}

			result.pLevel = std::move(pLevel);
		}
		catch (const std::exception& e)
		{
			result.pLevel.reset();
			result.error = e.what();
		}
		return result;
	}

	nlohmann::json LevelSerializer::EntityToJson(Level& level, ECS::Entity entity, bool linkPrefabs)
	{
		return WriteEntity(level, entity, linkPrefabs);
	}

	nlohmann::json LevelSerializer::ComponentsToJson(Level& level, ECS::Entity entity)
	{
		return WriteComponents(level, entity);
	}

	ECS::Entity LevelSerializer::EntityFromJson(Level& level, const nlohmann::json& node, LayerId layer, ECS::Entity parent)
	{
		std::vector<std::string> warnings;
		const ECS::Entity entity = Reader(warnings).ReadEntity(level, node, layer, parent, "entity");
		TransformSystem::UpdateSubtree(level.GetRegistry(), entity);
		return entity;
	}

	void LevelSerializer::ComponentsFromJson(Level& level, ECS::Entity entity, const nlohmann::json& components)
	{
		std::vector<std::string> warnings;
		Reader(warnings).ReadComponents(level, entity, components, "entity");
	}

	bool LevelSerializer::SaveToFile(Level& level, const std::string& path, std::string* pError)
	{
		return WriteJsonFile(ToJson(level), path, pError);
	}

	bool LevelSerializer::WriteJsonFile(const nlohmann::json& document, const std::string& path, std::string* pError)
	{
		return WriteTextFile(document.dump(1, '\t') + '\n', path, pError);
	}

	bool LevelSerializer::WriteTextFile(const std::string& text, const std::string& path, std::string* pError)
	{
		auto Fail = [pError](const std::string& message)
		{
			if (pError)
				*pError = message;
			return false;
		};

		const std::filesystem::path filePath(path);
		std::error_code ec;
		if (filePath.has_parent_path())
		{
			std::filesystem::create_directories(filePath.parent_path(), ec);
			if (ec)
				return Fail("Could not create the folder '" + filePath.parent_path().string() + "': " + ec.message());
		}

		std::filesystem::path tempPath = filePath;
		tempPath += ".tmp";
		{
			std::ofstream file(tempPath, std::ios::binary | std::ios::trunc);
			if (!file)
				return Fail("Could not open '" + tempPath.string() + "' for writing.");
			file << text;
			file.close();
			if (!file)
				return Fail("Could not write '" + tempPath.string() + "'.");
		}

		std::filesystem::rename(tempPath, filePath, ec);
		if (ec)
		{
			std::filesystem::remove(tempPath, ec);
			return Fail("Could not replace '" + filePath.string() + "'.");
		}
		return true;
	}

	nlohmann::json LevelSerializer::ReadJsonFile(const std::string& path, std::string& outError)
	{
		std::ifstream file(path, std::ios::binary);
		if (!file)
		{
			outError = std::filesystem::exists(path) ? "Could not open '" + path + "'." : "'" + path + "' does not exist.";
			return nullptr;
		}

		json document = json::parse(file, nullptr, false, true); // No exceptions; comments allowed.
		if (document.is_discarded())
		{
			outError = "'" + path + "' is not valid JSON.";
			return nullptr;
		}
		return document;
	}

	LevelLoadResult LevelSerializer::LoadFromFile(const std::string& path)
	{
		LevelLoadResult result;
		const json document = ReadJsonFile(path, result.error);
		return result.error.empty() ? FromJson(document) : std::move(result);
	}

	std::string LevelSerializer::GetLevelsFolder()
	{
		return Engine::GetDataFilePath(false) + "Levels/";
	}

	std::string LevelSerializer::ResolvePath(const std::string& path)
	{
		return ResolvePath(path, GetLevelsFolder(), FileExtension);
	}

	std::string LevelSerializer::ResolvePath(const std::string& path, const std::string& folder, const std::string& extension)
	{
		std::string resolved = path;
		std::replace(resolved.begin(), resolved.end(), '\\', '/');

		const std::filesystem::path asPath(resolved);
		const std::string& dataPath = Engine::GetDataFilePath(false);
		const bool explicitlyRelative = resolved.starts_with("./") || resolved.starts_with("../");
		if (asPath.is_relative() && !explicitlyRelative && !resolved.starts_with(dataPath))
			resolved = folder + resolved;

		if (!std::filesystem::path(resolved).has_extension())
			resolved += extension;
		return resolved;
	}

	std::string LevelSerializer::GetLevelNameFromPath(const std::string& path)
	{
		std::string fileName = std::filesystem::path(path).filename().string();
		for (const std::string extension : { FileExtension, Prefabs::FileExtension })
		{
			if (EndsWith(fileName, extension))
				return fileName.substr(0, fileName.size() - extension.size());
		}
		return std::filesystem::path(fileName).stem().string();
	}
}
