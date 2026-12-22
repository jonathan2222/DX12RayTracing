#include "PreCompiled.h"
#include "Scene/SceneRemote.h"

#include "Core/Remote/RemoteControl.h"
#include "Scene/ComponentReflection.h"
#include "Scene/LevelSerializer.h"
#include "Scene/SceneManager.h"
#include "Scene/UnknownData.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <stdexcept>

namespace RS::SceneRemote
{
	namespace
	{
		using json = nlohmann::json;

		const char* s_CommandNames[] = {
			"scene.get_tree", "scene.component_types", "scene.new_level", "scene.update_level",
			"scene.save_level", "scene.load_level", "scene.list_levels",
			"scene.create_layer", "scene.update_layer", "scene.destroy_layer",
			"scene.create_entity", "scene.get_entity", "scene.find_entity", "scene.set_components",
			"scene.remove_component", "scene.move_entity", "scene.duplicate_entity", "scene.destroy_entity",
		};

		Level& RequireLevel()
		{
			Level* pLevel = SceneManager::Get()->GetActiveLevel();
			if (!pLevel)
				throw std::runtime_error("No level is open.");
			return *pLevel;
		}

		json SettingsToJson(const LevelSettings& settings)
		{
			return json{ {"dimension", LevelDimensionToString(settings.dimension)} };
		}

		LevelDimension ReadDimension(const json& value)
		{
			LevelDimension dimension = LevelDimension::ThreeD;
			if (!value.is_string() || !LevelDimensionFromString(value.get<std::string>(), dimension))
				throw std::runtime_error("'dimension' must be \"2D\" or \"3D\".");
			return dimension;
		}

		json LayerToJson(const Layer& layer)
		{
			return json{ {"id", layer.id}, {"name", layer.name}, {"visible", layer.visible}, {"locked", layer.locked}, {"rootCount", layer.roots.size()} };
		}

		json TreeNode(const Level& level, ECS::Entity entity)
		{
			json children = json::array();
			for (ECS::Entity child : level.GetChildren(entity))
				children.push_back(TreeNode(level, child));
			json node{ {"id", level.GetId(entity)}, {"name", level.GetEntityName(entity)} };
			if (!children.empty())
				node["children"] = std::move(children);
			return node;
		}

		// Throws if a reference in 'value', which fits the field, is not to an entity of the level.
		void CheckReferences(const Level& level, const FieldInfo& field, const json& value)
		{
			if (field.type == FieldType::List)
			{
				for (const json& element : value)
					CheckReferences(level, field.pList->element, element);
			}
			else if (field.type == FieldType::EntityRef && !value.is_null() && value != InvalidEntityId)
				ReadEntity(level, value);
		}

		// Throws if 'components' ({"Sprite": {"Color": [...]}, ...}) cannot be set. A null entity is one still to be made.
		void CheckComponents(Level& level, ECS::Entity entity, const json& components)
		{
			if (!components.is_object())
				throw std::runtime_error("'components' must be an object: {\"<Component>\": {\"<Field>\": value}}.");
			for (auto it = components.begin(); it != components.end(); ++it)
			{
				const ComponentInfo* pInfo = ComponentReflection::Find(it.key());
				if (!pInfo)
					throw std::runtime_error("Unknown component '" + it.key() + "'. scene_component_types lists them.");
				if (entity && !level.GetRegistry().Has(entity, pInfo->typeId) && !pInfo->userAddable)
					throw std::runtime_error("Component '" + it.key() + "' cannot be added.");
				ComponentReflection::ValidateComponentJson(*pInfo, it.value());
				for (auto field = it.value().begin(); field != it.value().end(); ++field)
					CheckReferences(level, *pInfo->FindField(field.key()), field.value());
			}
		}

		// Checks every component before changing anything, then adds the missing ones and sets the fields.
		void ApplyComponents(Level& level, ECS::Entity entity, const json& components)
		{
			CheckComponents(level, entity, components);
			for (auto it = components.begin(); it != components.end(); ++it)
			{
				const ComponentInfo* pInfo = ComponentReflection::Find(it.key());
				void* pComponent = pInfo->add(level.GetRegistry(), entity);
				ComponentReflection::ComponentFromJson(*pInfo, pComponent, it.value());
			}
		}

		json FieldTypeToJson(const FieldInfo& field)
		{
			json result{ {"type", ComponentReflection::GetTypeName(field.type)} };
			if (field.type == FieldType::Enum)
			{
				json values = json::array();
				for (const EnumValue& value : field.enumValues)
					values.push_back(value.name);
				result["values"] = std::move(values);
			}
			else if (field.type == FieldType::Asset)
				result["asset"] = ComponentReflection::GetAssetKindName(field.assetKind);
			else if (field.type == FieldType::List)
				result["element"] = FieldTypeToJson(field.pList->element);
			else if (field.HasRange())
			{
				if (std::isfinite(field.min)) result["min"] = field.min;
				if (std::isfinite(field.max)) result["max"] = field.max;
			}
			if (!field.tooltip.empty())
				result["description"] = field.tooltip;
			if (!field.group.empty())
				result["group"] = field.group;
			return result;
		}

		void Register(const char* name, const char* description, const char* schema, std::function<json(const json&)> handler)
		{
			RemoteControl::RegisterCommand({ name, description, schema },
				[handler](const json& params, RemoteControl::Reply reply) { reply.Ok(handler(params)); });
		}
	}

	ECS::Entity ReadEntity(const Level& level, const json& value)
	{
		if (!value.is_number_unsigned() && !value.is_number_integer())
			throw std::runtime_error("An entity id must be a number.");
		const ECS::Entity entity = level.Resolve(EntityRef{ value.get<EntityId>() });
		if (entity.IsNull())
			throw std::runtime_error("No entity with id " + value.dump() + " in the level.");
		return entity;
	}

	LayerId ReadLayer(const Level& level, const json& value)
	{
		if (!value.is_number_integer())
			throw std::runtime_error("A layer id must be a number.");
		const LayerId layer = value.get<LayerId>();
		if (!level.GetLayer(layer))
			throw std::runtime_error("No layer with id " + value.dump() + " in the level.");
		return layer;
	}

	json EntityToJson(Level& level, ECS::Entity entity, bool withComponents)
	{
		json children = json::array();
		for (ECS::Entity child : level.GetChildren(entity))
			children.push_back(level.GetId(child));

		const ECS::Entity parent = level.GetParent(entity);
		json result{
			{"id", level.GetId(entity)},
			{"name", level.GetEntityName(entity)},
			{"layer", level.GetLayerOf(entity)},
			{"parent", parent.IsNull() ? json(nullptr) : json(level.GetId(parent))},
			{"siblingIndex", level.GetSiblingIndex(entity)},
			{"children", std::move(children)},
		};

		if (withComponents)
		{
			json components = json::object();
			for (const ComponentInfo& info : ComponentReflection::GetAll())
			{
				if (void* pComponent = level.GetRegistry().GetRaw(entity, info.typeId))
					components[info.name] = ComponentReflection::ComponentToJson(info, pComponent);
			}
			result["components"] = std::move(components);

			const std::vector<std::string> unknown = UnknownData::GetComponentNames(level.GetRegistry(), entity);
			if (!unknown.empty())
				result["unknownComponents"] = unknown;
		}
		return result;
	}

	void RegisterCommands()
	{
#if RS_REMOTE_CONTROL_ENABLED
		Register("scene.get_tree",
			"The open level as trees: its layers in draw order (the last is on top), each with its entities nested by "
			"parent. Entity ids are used by the other scene commands. They are saved with the level, and undo and Stop keep them.",
			R"({"type":"object","properties":{}})",
			[](const json&) -> json
			{
				Level& level = RequireLevel();
				json layers = json::array();
				for (const Layer& layer : level.GetLayers())
				{
					json layerJson = LayerToJson(layer);
					json entities = json::array();
					for (ECS::Entity root : layer.roots)
						entities.push_back(TreeNode(level, root));
					layerJson["entities"] = std::move(entities);
					layers.push_back(std::move(layerJson));
				}
				SceneManager* pScene = SceneManager::Get();
				return json{ {"level", level.GetName()}, {"settings", SettingsToJson(level.GetSettings())},
					{"path", pScene->GetActiveLevelPath()}, {"unsavedChanges", pScene->HasUnsavedChanges()},
					{"entityCount", level.GetEntityCount()}, {"layers", std::move(layers)} };
			});

		Register("scene.component_types",
			"The component types an entity can have, with their fields and field types. Vectors are arrays of numbers, an "
			"'enum' is one of its 'values', an 'entity' is an entity id or null, an 'asset' is a file name, and a 'list' is an "
			"array of 'element's. 'addable' false: added by the engine, cannot be added or removed.",
			R"({"type":"object","properties":{}})",
			[](const json&) -> json
			{
				json types = json::array();
				for (const ComponentInfo& info : ComponentReflection::GetAll())
				{
					json fields = json::array();
					for (const FieldInfo& field : info.fields)
					{
						json fieldJson = FieldTypeToJson(field);
						fieldJson["name"] = field.name;
						fields.push_back(std::move(fieldJson));
					}
					types.push_back({ {"name", info.name}, {"addable", info.userAddable}, {"fields", std::move(fields)} });
				}
				return json{ {"components", std::move(types)} };
			});

		Register("scene.new_level",
			"Replaces the open level with an empty one that has a single layer, \"Default\". Unsaved changes are lost. "
			"'dimension' (\"2D\" or \"3D\", default 3D) is the kind of game: the editor shows a 2D level in its 2D view.",
			R"({"type":"object","properties":{"name":{"type":"string"},"dimension":{"type":"string","enum":["2D","3D"]}}})",
			[](const json& params) -> json
			{
				const LevelDimension dimension = params.contains("dimension") ? ReadDimension(params["dimension"]) : LevelDimension::ThreeD;
				Level& level = SceneManager::Get()->NewLevel(params.value("name", std::string("Untitled")));
				level.GetSettings().dimension = dimension;
				return json{ {"level", level.GetName()}, {"settings", SettingsToJson(level.GetSettings())}, {"layer", level.GetLayers().front().id} };
			});

		Register("scene.update_level",
			"Changes the open level's name or settings. 'dimension' (\"2D\" or \"3D\") is the kind of game; the editor "
			"switches its canvas to the matching view.",
			R"({"type":"object","properties":{"name":{"type":"string"},"dimension":{"type":"string","enum":["2D","3D"]}}})",
			[](const json& params) -> json
			{
				Level& level = RequireLevel();
				// Check everything before changing anything.
				const bool hasDimension = params.contains("dimension");
				const LevelDimension dimension = hasDimension ? ReadDimension(params["dimension"]) : level.GetSettings().dimension;
				if (params.contains("name") && (!params["name"].is_string() || params["name"].get<std::string>().empty()))
					throw std::runtime_error("'name' must be a non-empty string.");

				if (params.contains("name"))
					level.SetName(params["name"].get<std::string>());
				level.GetSettings().dimension = dimension;
				return json{ {"level", level.GetName()}, {"settings", SettingsToJson(level.GetSettings())} };
			});

		Register("scene.save_level",
			"Saves the open level to a JSON level file. 'path' is relative to the Levels asset folder (\".level.json\" is "
			"added when there is no extension) or absolute; omit it to save to the level's current file. Fails while the "
			"level is playing.",
			R"({"type":"object","properties":{"path":{"type":"string"}}})",
			[](const json& params) -> json
			{
				RequireLevel();
				std::string error;
				if (!SceneManager::Get()->SaveActiveLevel(params.value("path", std::string()), &error))
					throw std::runtime_error(error);
				return json{ {"level", RequireLevel().GetName()}, {"path", SceneManager::Get()->GetActiveLevelPath()} };
			});

		Register("scene.load_level",
			"Replaces the open level with one loaded from a level file (path as for scene_save_level). Unsaved changes "
			"are lost. Unknown components and fields are kept when saving, and listed in 'warnings'.",
			R"({"type":"object","properties":{"path":{"type":"string"}},"required":["path"]})",
			[](const json& params) -> json
			{
				std::string error;
				std::vector<std::string> warnings;
				if (!SceneManager::Get()->LoadLevel(params.at("path").get<std::string>(), &error, &warnings))
					throw std::runtime_error(error);
				Level& level = RequireLevel();
				return json{ {"level", level.GetName()}, {"path", SceneManager::Get()->GetActiveLevelPath()},
					{"entityCount", level.GetEntityCount()}, {"warnings", warnings} };
			});

		Register("scene.list_levels",
			"The level files in the Levels asset folder (and its subfolders), as paths scene_load_level takes.",
			R"({"type":"object","properties":{}})",
			[](const json&) -> json
			{
				const std::string folder = LevelSerializer::GetLevelsFolder();
				json levels = json::array();
				std::error_code ec;
				if (std::filesystem::is_directory(folder, ec))
				{
					for (const auto& entry : std::filesystem::recursive_directory_iterator(folder, ec))
					{
						const std::string name = entry.path().filename().string();
						if (entry.is_regular_file() && name.ends_with(LevelSerializer::FileExtension))
							levels.push_back(std::filesystem::relative(entry.path(), folder).generic_string());
					}
				}
				return json{ {"folder", folder}, {"levels", std::move(levels)} };
			});

		Register("scene.create_layer",
			"Adds a layer. 'index' is its place in the draw order (omit to add it on top).",
			R"({"type":"object","properties":{"name":{"type":"string"},"index":{"type":"integer"}},"required":["name"]})",
			[](const json& params) -> json
			{
				Level& level = RequireLevel();
				const LayerId id = level.CreateLayer(params.at("name").get<std::string>(), params.value("index", -1));
				return LayerToJson(*level.GetLayer(id));
			});

		Register("scene.update_layer",
			"Changes a layer: name, visible, locked (locked layers cannot be picked in the canvas) or index (draw order).",
			R"({"type":"object","properties":{"layer":{"type":"integer"},"name":{"type":"string"},"visible":{"type":"boolean"},)"
			R"("locked":{"type":"boolean"},"index":{"type":"integer"}},"required":["layer"]})",
			[](const json& params) -> json
			{
				Level& level = RequireLevel();
				const LayerId id = ReadLayer(level, params.at("layer"));
				Layer& layer = *level.GetLayer(id);
				if (params.contains("name")) layer.name = params["name"].get<std::string>();
				if (params.contains("visible")) layer.visible = params["visible"].get<bool>();
				if (params.contains("locked")) layer.locked = params["locked"].get<bool>();
				if (params.contains("index")) level.MoveLayer(id, params["index"].get<int32>());
				json result = LayerToJson(*level.GetLayer(id));
				result["index"] = level.GetLayerIndex(id);
				return result;
			});

		Register("scene.destroy_layer",
			"Removes a layer and every entity in it.",
			R"({"type":"object","properties":{"layer":{"type":"integer"}},"required":["layer"]})",
			[](const json& params) -> json
			{
				Level& level = RequireLevel();
				level.DestroyLayer(ReadLayer(level, params.at("layer")));
				return json{ {"destroyed", true} };
			});

		Register("scene.create_entity",
			"Creates an entity. With 'parent' it becomes the parent's last child; otherwise a root of 'layer' (default: the "
			"first layer). Every entity has Name and Transform; 'components' adds or sets more, for example "
			R"({"Transform":{"Position":[100,0,0]},"Sprite":{"Size":[64,64],"Color":[1,0,0,1]}}.)",
			R"({"type":"object","properties":{"name":{"type":"string"},"layer":{"type":"integer"},"parent":{"type":"integer"},)"
			R"("components":{"type":"object"}}})",
			[](const json& params) -> json
			{
				Level& level = RequireLevel();
				ECS::Entity parent;
				LayerId layer = InvalidLayerId;
				if (params.contains("parent") && !params["parent"].is_null())
					parent = ReadEntity(level, params["parent"]);
				else if (params.contains("layer"))
					layer = ReadLayer(level, params["layer"]);
				else if (!level.GetLayers().empty())
					layer = level.GetLayers().front().id;
				else
					throw std::runtime_error("The level has no layer. Create one with scene_create_layer.");

				// Check the components before creating anything.
				if (params.contains("components"))
					CheckComponents(level, ECS::NullEntity, params["components"]);

				ECS::Entity entity = level.CreateEntity(params.value("name", std::string("Entity")), layer, parent);
				if (params.contains("components"))
					ApplyComponents(level, entity, params["components"]);
				return EntityToJson(level, entity, true);
			});

		Register("scene.get_entity",
			"One entity: name, layer, parent, children and all of its components with their field values. "
			"'unknownComponents' names those this application does not know (kept when saving).",
			R"({"type":"object","properties":{"entity":{"type":"integer"}},"required":["entity"]})",
			[](const json& params) -> json
			{
				Level& level = RequireLevel();
				return EntityToJson(level, ReadEntity(level, params.at("entity")), true);
			});

		Register("scene.find_entity",
			"The first entity with this exact name, in draw order. Null if there is none.",
			R"({"type":"object","properties":{"name":{"type":"string"}},"required":["name"]})",
			[](const json& params) -> json
			{
				Level& level = RequireLevel();
				const ECS::Entity entity = level.FindEntity(params.at("name").get<std::string>());
				return json{ {"entity", entity.IsNull() ? json(nullptr) : EntityToJson(level, entity, true)} };
			});

		Register("scene.set_components",
			"Sets component fields of an entity, adding components it does not have. Only the fields given change; a list is "
			"replaced as a whole. "
			R"(Example: {"entity":5,"components":{"Name":{"Name":"Player"},"Sprite":{"Color":[0,1,0,1]}}}.)",
			R"({"type":"object","properties":{"entity":{"type":"integer"},"components":{"type":"object"}},"required":["entity","components"]})",
			[](const json& params) -> json
			{
				Level& level = RequireLevel();
				const ECS::Entity entity = ReadEntity(level, params.at("entity"));
				ApplyComponents(level, entity, params.at("components"));
				return EntityToJson(level, entity, true);
			});

		Register("scene.remove_component",
			"Removes a component from an entity, also one of its 'unknownComponents'. Name and Transform cannot be removed.",
			R"({"type":"object","properties":{"entity":{"type":"integer"},"component":{"type":"string"}},"required":["entity","component"]})",
			[](const json& params) -> json
			{
				Level& level = RequireLevel();
				const ECS::Entity entity = ReadEntity(level, params.at("entity"));
				const std::string name = params.at("component").get<std::string>();
				const ComponentInfo* pInfo = ComponentReflection::Find(name);
				if (!pInfo)
				{
					if (!UnknownData::RemoveUnknownComponent(level.GetRegistry(), entity, name))
						throw std::runtime_error("Unknown component '" + name + "'.");
					return json{ {"removed", true} };
				}
				if (!pInfo->userAddable)
					throw std::runtime_error("Component '" + name + "' cannot be removed.");
				return json{ {"removed", UnknownData::RemoveComponent(level.GetRegistry(), entity, *pInfo)} };
			});

		Register("scene.move_entity",
			"Moves an entity in the trees. 'parent': becomes that entity's child. 'layer' (without parent): becomes a root "
			"of that layer. 'index': place among its new siblings (omit for last). Only 'index': reorders among the current "
			"siblings. The local transform is kept.",
			R"({"type":"object","properties":{"entity":{"type":"integer"},"parent":{"type":"integer"},"layer":{"type":"integer"},)"
			R"("index":{"type":"integer"}},"required":["entity"]})",
			[](const json& params) -> json
			{
				Level& level = RequireLevel();
				const ECS::Entity entity = ReadEntity(level, params.at("entity"));
				const int32 index = params.value("index", -1);
				bool moved;
				if (params.contains("parent") && !params["parent"].is_null())
				{
					const ECS::Entity parent = ReadEntity(level, params["parent"]);
					if (level.IsAncestorOf(entity, parent))
						throw std::runtime_error("An entity cannot become a child of itself or of its descendants.");
					moved = level.SetParent(entity, parent, index);
				}
				else if (params.contains("layer"))
					moved = level.MoveToLayer(entity, ReadLayer(level, params["layer"]), index);
				else if (params.contains("index"))
					moved = level.SetSiblingIndex(entity, index);
				else
					throw std::runtime_error("Give 'parent', 'layer' or 'index'.");
				if (!moved)
					throw std::runtime_error("The entity could not be moved.");
				return EntityToJson(level, entity, false);
			});

		Register("scene.duplicate_entity",
			"Copies an entity with its components and descendants. The copy is placed right after the original.",
			R"({"type":"object","properties":{"entity":{"type":"integer"}},"required":["entity"]})",
			[](const json& params) -> json
			{
				Level& level = RequireLevel();
				const ECS::Entity copy = level.DuplicateEntity(ReadEntity(level, params.at("entity")));
				return EntityToJson(level, copy, false);
			});

		Register("scene.destroy_entity",
			"Destroys an entity and all of its descendants.",
			R"({"type":"object","properties":{"entity":{"type":"integer"}},"required":["entity"]})",
			[](const json& params) -> json
			{
				Level& level = RequireLevel();
				level.DestroyEntity(ReadEntity(level, params.at("entity")));
				return json{ {"destroyed", true} };
			});
#endif
	}

	void UnregisterCommands()
	{
#if RS_REMOTE_CONTROL_ENABLED
		for (const char* pName : s_CommandNames)
			RemoteControl::UnregisterCommand(pName);
#endif
	}
}
