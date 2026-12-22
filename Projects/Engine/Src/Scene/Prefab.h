#pragma once

/*
	Prefabs: entity trees in files of their own (".prefab.json", in the Prefabs asset folder), placed in levels any number
	of times.

	In an open level, an instance is ordinary entities whose root has a PrefabInstanceComponent. Nothing records what was
	changed on it: when the level is saved, only its differences from the prefab are written (Collapse), and loading puts
	them on top of the prefab as it is then (Expand). LevelSerializer calls both, so undo and Play/Stop work the same way.

	An instance in a level file. Only "id" and "prefab" are always there:

		{
			"id": 42, "prefab": "Square.prefab.json",
			"name": "Boss",
			"components": { "Enemy": { "Attack": 30 } },				// Fields that differ.
			"addedComponents": { ... }, "removedComponents": [ ... ],
			"children": [ ... ],										// Entities added to it.
			"entities": { "<id in the prefab>": { the same } },			// For the entities below the root.
			"removed": [ ids in the prefab ]
		}

	The position and rotation of the root are always written: they are where the instance is, not an override.

	A prefab file holds one entity, "root", in the form of a level file. So it can contain instances of other prefabs, or be
	one (a variant). A level sees the outermost prefab only; what is in it is part of it.

	An entity of an instance has a calculated id (DeriveId), so it is the same every time the level is loaded.
*/

#include "Scene/Level.h"
#include "Scene/LevelSerializer.h"

#include <nlohmann/json.hpp>

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace RS
{
	// On the root of an instance. Not reflected: only the code here and the editor look at it. Removing it unpacks the
	// instance: its entities stay as they are, without the prefab.
	struct PrefabInstanceComponent
	{
		std::string		prefab;		// Prefabs::GetReference.
		// Overrides of what the prefab does not have (any more), as in the file. Not used, but saved again.
		nlohmann::json	unused = nlohmann::json::object();
	};

	// A prefab as loaded. Its ids are those that instances refer to.
	struct Prefab
	{
		std::string						path;			// Resolved.
		size_t							fileHash = 0;	// Of the text of its file. 0: there was none.
		bool							isMissing = false;	// Not loaded: an empty entity stands in for it.
		std::unique_ptr<Level>			pLevel;			// Its entities, with those of the prefabs in it.
		ECS::Entity						root;
		EntityId						rootId = InvalidEntityId;
		nlohmann::json					document;		// The root as in a level file, without links to other prefabs.
		std::unordered_map<EntityId, const nlohmann::json*> entities;	// In 'document'.
		std::set<std::string>			dependencies;	// The paths of every prefab in it.
	};

	// Selects overrides of an instance to apply or revert.
	struct PrefabChange
	{
		EntityId	entity = InvalidEntityId;	// In the level. Invalid: everything on the instance.
		std::string	component;					// Empty: the entity's name.
		std::string	field;						// Empty: the whole component, also if it was added or removed.
	};

	// How an entity differs from its prefab.
	struct PrefabOverrides
	{
		ECS::Entity		root;				// Of its instance. Null if it is not in one.
		bool			isAdded = false;	// It is below an instance, but not in the prefab.
		nlohmann::json	patch = nlohmann::json::object();	// "name", "components", "addedComponents", "removedComponents".

		bool HasField(const std::string& component, const std::string& field) const;
		bool IsAddedComponent(const std::string& component) const;
	};

	class Prefabs
	{
	public:
		static constexpr const char* FormatName = "RSPrefab";
		static constexpr int FormatVersion = 1;
		static constexpr const char* FileExtension = ".prefab.json";

		// -------------------------------------------------- Files --------------------------------------------------
		static std::string GetFolder();		// Prefabs/ in the application's asset folder.
		// Like LevelSerializer::ResolvePath, for the Prefabs folder.
		static std::string ResolvePath(const std::string& path);
		// How levels and components name a prefab: its path in the Prefabs folder, or the whole path if it is not there.
		static std::string GetReference(const std::string& path);
		static bool IsPrefabFile(const std::string& path);
		static std::vector<std::string> ListFiles();	// References to all in the Prefabs folder, sorted.

		// The prefab as a level with one entity, to edit it.
		static LevelLoadResult LoadFile(const std::string& path);
		// Fails if the level does not have exactly one root entity, or contains this prefab.
		static bool SaveFile(Level& level, const std::string& path, std::string* pError = nullptr);

		// The prefab, loaded the first time. Never null: see Prefab::isMissing, which is logged once.
		static std::shared_ptr<const Prefab> Get(const std::string& path);
		// Prefabs are loaded again the next time. Levels that are open must be loaded again too: SceneManager::ReloadPrefabs.
		static void ClearCache();
		// Whether the prefab was loaded, and its file is not the same any more.
		static bool IsOutdated(const std::string& path);

		// ------------------------------------------------ Instances ------------------------------------------------
		// Places the prefab last in 'layer', or last below 'parent', at the prefab's own position unless one is given.
		// Null, with an error in the log, if it cannot be loaded. Systems use LevelCommands::SpawnPrefab.
		static ECS::Entity Instantiate(Level& level, const std::string& path, LayerId layer, ECS::Entity parent = ECS::NullEntity,
			std::optional<glm::vec3> position = std::nullopt);
		// Makes an entity without children an instance.
		static void Fill(Level& level, ECS::Entity root, const Prefab& prefab);

		// The root of the instance that the entity is in, also if it was added to it. Null if there is none.
		static ECS::Entity GetInstanceRoot(const Level& level, ECS::Entity entity);
		// An entity of the prefab, below the root. It can be deleted, but not moved to another place.
		static bool IsPartOfPrefab(const Level& level, ECS::Entity entity);
		static PrefabOverrides GetOverrides(Level& level, ECS::Entity entity);
		// Whether "revert all" would change anything.
		static bool HasOverrides(Level& level, ECS::Entity root);
		// Whether this field of an instance's root is its place, which is never an override.
		static bool IsPlacement(const std::string& component, const std::string& field);

		// SceneManager has these for the active level. Those that write a prefab need every instance to be loaded again.
		// Saves the entity as a prefab, and makes it an instance of it. Returns the instance. Entities keep their ids,
		// except those of instances inside it. References in the level follow.
		static ECS::Entity Create(Level& level, ECS::Entity entity, const std::string& path, std::string* pError = nullptr);
		// Writes overrides of the instance to the prefab's file. References to entities outside the instance cannot be
		// applied; they stay overrides. If only those were selected, it fails.
		static bool Apply(Level& level, ECS::Entity root, const PrefabChange& change, std::string* pError = nullptr);
		// Removes overrides. Makes the instance anew and returns it: handles change, ids do not.
		static ECS::Entity Revert(Level& level, ECS::Entity root, const PrefabChange& change);

		// --------------------------------------------------- JSON ---------------------------------------------------
		// The id that an entity of a prefab has in an instance. The other way around with the same call.
		static EntityId DeriveId(EntityId id, EntityId instanceRoot);
		// An instance as in a file to a whole entity as in a level file. Its root gets the id 'rootId'. "children" that were
		// added are as they were, also if they are instances. 'pUnused' gets PrefabInstanceComponent::unused. Throws
		// std::runtime_error if the structure is broken.
		static nlohmann::json Expand(const nlohmann::json& node, EntityId rootId, nlohmann::json* pUnused = nullptr);
		// The other way around.
		static nlohmann::json Collapse(const nlohmann::json& entity, const PrefabInstanceComponent& instance);
		// Expands every instance in a level document, for comparing two. Their roots keep "prefab".
		static void ExpandAll(nlohmann::json& levelDocument);
	};
}
