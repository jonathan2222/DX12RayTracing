#pragma once

#include "Scene/Level.h"
#include "Scene/LevelSerializer.h"

#include <memory>
#include <unordered_map>
#include <string>

namespace RS
{
	class GameModule;

	/*
		Owns the level that is open. The editor edits it and a game plays it.

		Init registers the built-in components (ComponentReflection), those of the game's module if there is one, and the
		scene.* remote commands, which act on the active level.

		Levels are saved to and loaded from JSON files (Scene/LevelSerializer.h). The manager remembers the file of the
		active level and what was last saved, so callers can save again without asking for a path and warn before
		unsaved changes are lost.
	*/
	class SceneManager
	{
	public:
		static SceneManager* Get();

		void Init(GameModule* pModule = nullptr);
		void Release();

		// Replaces the active level with an empty one. With 'addDefaultLayer', the level gets one layer, "Default".
		Level& NewLevel(const std::string& name, bool addDefaultLayer = true);
		Level* GetActiveLevel() { return m_pActiveLevel.get(); }

		// Replaces the active level with the one in the file. On failure the active level stays and 'pError' says why.
		// 'pWarnings' gets what was unknown or did not fit (LevelSerializer). 'path' goes through LevelSerializer::ResolvePath.
		bool LoadLevel(const std::string& path, std::string* pError = nullptr, std::vector<std::string>* pWarnings = nullptr);
		// Saves the active level to 'path' (LevelSerializer::ResolvePath), which becomes its file. An empty path saves
		// to the level's current file. A level named "Untitled" takes the file's name.
		bool SaveActiveLevel(const std::string& path = "", std::string* pError = nullptr);

		// The file the active level was loaded from or last saved to. Empty for a new level never saved.
		const std::string& GetActiveLevelPath() const { return m_ActiveLevelPath; }
		// True when the active level differs from what was last loaded or saved (or from the new, empty level).
		// Serializes the level to compare, so call it when needed rather than every frame.
		bool HasUnsavedChanges();
		// The active level as last loaded or saved (LevelSerializer::ToJson, dumped). HasUnsavedChanges compares to it.
		const std::string& GetSavedState() const { return m_SavedState; }

		// Undo: replaces the active level with 'document' (LevelSerializer::ToJson), as the file 'path' (empty: never
		// saved). The saved state is the last one this session loaded or saved for 'path', else 'savedState'. It is not
		// a level being opened: nothing is logged, but GetLevelGeneration() changes, since entity handles do. False,
		// changing nothing, if the document cannot be loaded.
		bool RestoreLevel(const nlohmann::json& document, const std::string& path, const std::string& savedState);
		// Changes every time the active level is replaced (new or loaded). Entity handles from an older level are
		// meaningless in the new one: compare this to drop them.
		uint64 GetLevelGeneration() const { return m_LevelGeneration; }

		// Runs the systems of the active level.
		void Update(float deltaTime, bool isPlaying);

	private:
		SceneManager() = default;

		void SetActiveLevel(std::unique_ptr<Level> pLevel, const std::string& path);

		std::unique_ptr<Level> m_pActiveLevel;
		std::string m_ActiveLevelPath;
		std::string m_SavedState;	// The active level as last loaded or saved (dumped JSON).
		std::unordered_map<std::string, std::string> m_SavedStatesByPath;	// The same, for every file this session.
		uint64 m_LevelGeneration = 0;
		bool m_Initialized = false;
	};
}
