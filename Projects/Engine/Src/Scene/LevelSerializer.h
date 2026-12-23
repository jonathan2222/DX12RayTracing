#pragma once

/*
	Saves levels to JSON files and loads them back.

	A level file (".level.json", in the Levels asset folder by default) holds the level's name, its settings
	(LevelSettings) and its layers in draw order. Each layer holds its root entities as trees: an entity has an id
	(Scene/EntityRef.h), a name, its components and its children, in order.

		{
			"format": "RSLevel",
			"version": 3,
			"name": "Main",
			"settings": { "dimension": "3D" },
			"layers": [
				{
					"name": "Default", "visible": true, "locked": false,
					"entities": [
						{
							"id": 4205337280261143,
							"name": "Player",
							"components": {
								"Transform": { "Position": [0, 0, 0], "Rotation": [0, 0, 0], "Scale": [1, 1, 1] },
								"Sprite": { "Size": [100, 100], "Color": [1, 1, 1, 1], "Texture": "", "Visible": true }
							},
							"children": [ ... ]
						}
					]
				}
			]
		}

	Components and fields use the names of ComponentReflection, so every reflected component is saved without code
	here. Components that are not reflected (the world transform, the hierarchy) are derived and not saved.

	Loading is lenient where it can be, with a warning, so a level still opens after a component changes or without the
	game module that has it. Unknown components and unknown fields are kept on the entity (Scene/UnknownData.h) and
	saved again unchanged. A value that does not fit its field is dropped, and the field gets its default. Missing
	settings keep their defaults. A file that is not a level, or whose structure is broken, fails to load and changes
	nothing.

	Version 1 had no ids. An entity without one gets a new one, and so does the second of two with the same id. Version 2
	had no prefab instances: an entity with "prefab" (Scene/Prefab.h).
*/

#include "Scene/Components.h"
#include "Scene/EntityRef.h"

#include <nlohmann/json_fwd.hpp>

#include <memory>
#include <string>
#include <vector>

namespace RS
{
	class Level;

	struct LevelLoadResult
	{
		std::unique_ptr<Level>		pLevel;		// Null when loading failed.
		std::string					error;		// Why it failed.
		std::vector<std::string>	warnings;	// What was unknown (and kept) or did not fit (and was dropped).
		std::vector<std::string>	warningSummary;	// The same with one line per component name, for the log.

		explicit operator bool() const { return pLevel != nullptr; }
	};

	class LevelSerializer
	{
	public:
		static constexpr const char* FormatName = "RSLevel";
		static constexpr int FormatVersion = 3;
		static constexpr const char* FileExtension = ".level.json";

		static nlohmann::json ToJson(Level& level);
		static LevelLoadResult FromJson(const nlohmann::json& document);

		// Parts of a level, for Scene/Prefab.h. Without 'linkPrefabs', instances are written as ordinary entities.
		static nlohmann::json EntityToJson(Level& level, ECS::Entity entity, bool linkPrefabs = true);
		static nlohmann::json ComponentsToJson(Level& level, ECS::Entity entity);
		// Creates the entity and what is below it, last in the layer or below the parent. Throws std::runtime_error if the
		// structure is broken.
		static ECS::Entity EntityFromJson(Level& level, const nlohmann::json& node, LayerId layer, ECS::Entity parent = ECS::NullEntity);
		// Adds components and sets fields. What is unknown is kept.
		static void ComponentsFromJson(Level& level, ECS::Entity entity, const nlohmann::json& components);

		// Writes the file (creating its folder) through a temporary file, so a failed save keeps the old file.
		static bool SaveToFile(Level& level, const std::string& path, std::string* pError = nullptr);
		static LevelLoadResult LoadFromFile(const std::string& path);

		// Any JSON file, written as SaveToFile does. Reading sets 'outError' if it fails.
		static bool WriteJsonFile(const nlohmann::json& document, const std::string& path, std::string* pError = nullptr);
		static bool WriteTextFile(const std::string& text, const std::string& path, std::string* pError = nullptr);
		static nlohmann::json ReadJsonFile(const std::string& path, std::string& outError);

		// The folder level files go to by default: Levels/ in the application's asset folder.
		static std::string GetLevelsFolder();
		// A path for a level file: relative paths are taken from the Levels folder, unless they already start with the
		// asset folder, and FileExtension is added when the path has no extension.
		static std::string ResolvePath(const std::string& path);
		static std::string ResolvePath(const std::string& path, const std::string& folder, const std::string& extension);
		// The file name without folder and extension: "../Levels/Main.level.json" -> "Main". Also of a prefab.
		static std::string GetLevelNameFromPath(const std::string& path);
	};
}
