#pragma once

#include "Scene/GameState.h"
#include "Scene/Level.h"
#include "Scene/LevelPreloader.h"
#include "Scene/LevelSerializer.h"

#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <string>

namespace RS
{
	class AssetRenames;
	class GameModule;
	struct PrefabChange;

	/*
		Owns the level that is open. The editor edits it and a game plays it.

		Init registers the built-in components (ComponentReflection), the components and systems of the game's module if
		there is one, and the scene.* remote commands, which act on the active level. It also loads the project's input
		actions (Core/InputActions.h).

		Levels are saved to and loaded from JSON files (Scene/LevelSerializer.h). The manager remembers the file of the
		active level and what was last saved, so callers can save again without asking for a path and warn before
		unsaved changes are lost.

		While playing, a level that replaces the active one is started before its first update, and the old one is
		stopped. Systems must not replace the level themselves: that would destroy them while they run. They call
		RequestLevel.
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
		// to the level's current file. A level named "Untitled" takes the file's name. Fails while playing: the file would
		// get the running game.
		bool SaveActiveLevel(const std::string& path = "", std::string* pError = nullptr);

		// The file the active level was loaded from or last saved to. Empty for a new level never saved.
		const std::string& GetActiveLevelPath() const { return m_ActiveLevelPath; }
		// True when the active level differs from what was last loaded or saved (or from the new, empty level).
		// Serializes the level to compare, so call it when needed rather than every frame. While playing it answers for the
		// level that StopPlaying returns to.
		bool HasUnsavedChanges();
		// The active level as last loaded or saved (LevelSerializer::ToJson, dumped). HasUnsavedChanges compares to it.
		const std::string& GetSavedState() const { return m_SavedState; }

		// ------------------------------------------------- Prefabs -------------------------------------------------
		// LoadLevel and SaveActiveLevel also take a prefab file (Scene/Prefab.h), to edit the prefab as a level with one root.
		bool IsEditingPrefab() const;
		// Reads every prefab again and updates the instances in the active level. They keep their overrides. Entity handles
		// change, as with RestoreLevel. Does nothing while playing.
		void ReloadPrefabs();
		// Prefabs::Create and Prefabs::Apply for the active level, which is up to date afterwards. Entity handles change.
		// They fail while playing.
		bool CreatePrefab(ECS::Entity entity, const std::string& path, std::string* pError = nullptr);
		bool ApplyPrefab(ECS::Entity root, const PrefabChange& change, std::string* pError = nullptr);

		// ------------------------------------------------- Files ---------------------------------------------------
		// After asset files were renamed (AssetFiles::Move, which calls it): the active level, with its unsaved changes, and
		// what counts as saved name them by their new names. Entity handles change. Does nothing while playing.
		void RenameAssets(const AssetRenames& renames);
		// Whether the file of the active level has something else than what was loaded or saved last.
		bool IsActiveFileChanged() const;

		// Undo: replaces the active level with 'document' (LevelSerializer::ToJson), as the file 'path' (empty: never
		// saved). The saved state is the last one this session loaded or saved for 'path', else 'savedState'. It is not
		// a level being opened: nothing is logged, but GetLevelGeneration() changes, since entity handles do. False,
		// changing nothing, if the document cannot be loaded.
		bool RestoreLevel(const nlohmann::json& document, const std::string& path, const std::string& savedState);
		// Changes every time the active level is replaced (new or loaded). Entity handles from an older level are
		// meaningless in the new one: compare this to drop them.
		uint64 GetLevelGeneration() const { return m_LevelGeneration; }

		// ------------------------------------------------- Playing -------------------------------------------------
		// Starts the systems of the active level, with a new game state. Does nothing without a level.
		void StartPlaying();
		// Stops the systems and brings back the level, its file and its unsaved changes as they were when play started,
		// whatever level is active now. Entity handles change, as with RestoreLevel.
		void StopPlaying();
		bool IsPlaying() const { return m_IsPlaying; }	// Also while paused.
		// While paused only the systems that run while editing are updated. A system that throws an exception while playing
		// also pauses the game.
		void SetPaused(bool paused);
		bool IsPaused() const { return m_IsPaused; }
		// What the system said that failed and paused the game. Empty if the game was not paused by one.
		const std::string& GetSystemError() const { return m_SystemError; }
		// For the game's own pause menu, unlike SetPaused. While its time is stopped there are no fixed updates, and systems
		// get a delta time of 0 in Update. The UI, the input actions and sounds go on. Another level starts it again.
		void SetTimeStopped(bool stopped) { m_IsTimeStopped = stopped && m_IsPlaying; }
		bool IsTimeStopped() const { return m_IsTimeStopped; }
		// Runs one fixed update and one update of a paused game. False if a system failed or the game is not paused.
		bool Step(float fixedDeltaTime);

		// Loads the level (path as for LoadLevel) at the end of the next Update. The last request wins. If it cannot be
		// loaded, that is logged and the active level goes on. Request GetActiveLevelPath() to start a level over: the one
		// that play started with then starts as it was, with its unsaved changes, even if it has no file (an empty path).
		void RequestLevel(const std::string& path) { m_RequestedLevel = path; }
		// Reads what the level needs in the background, so that requesting it later does not stop the game: its meshes, textures
		// and sounds, and those of the prefabs it names. 'files' are more of them, that only the game's code names. It takes some
		// seconds. A request before it is done waits for the rest.
		void PreloadLevel(const std::string& path, const std::vector<std::string>& files = {});
		bool IsPreloading() const { return m_Preloader.IsBusy(); }
		// What the game remembers outside its entities, across levels.
		GameState& GetGameState() { return m_GameState; }
		// The game wants to end: the player closes, and the editor stops playing. After this frame.
		void RequestQuit() { m_IsQuitRequested = m_IsPlaying; }
		// For the application, once per frame. True once per request.
		bool TakeQuitRequest() { return std::exchange(m_IsQuitRequested, false); }

		// Once per fixed tick (EngineLoop::GetFixedDeltaTime). Does nothing unless playing.
		void FixedUpdate(float fixedDeltaTime);
		// Once per frame, after the fixed ticks. May replace the active level (RequestLevel). 'fixedFraction' is
		// EngineLoop::GetFixedTickFraction: what physics moves is drawn that far between the last two fixed ticks.
		void Update(float deltaTime, float fixedFraction = 1.f);

	private:
		SceneManager() = default;

		void SetActiveLevel(std::unique_ptr<Level> pLevel, const std::string& path);
		// Every change of the active level goes through this.
		void ReplaceLevel(std::unique_ptr<Level> pLevel);
		void StartActiveLevel();
		void LoadRequestedLevel(const std::string& path);
		bool IsPlayedLevel(const std::string& path) const;
		void RestorePlayedLevel();
		// Stops playing without restoring the level.
		void EndPlay();
		// Calls 'fn', which runs systems of the active level. While playing, an exception is logged and pauses the game.
		void RunSystems(const std::function<void()>& fn);
		// The UI sees the input before the input actions do.
		void FilterInput();

		std::unique_ptr<Level> m_pActiveLevel;
		std::string m_ActiveLevelPath;
		std::string m_SavedState;	// The active level as last loaded or saved (dumped JSON).
		std::unordered_map<std::string, std::string> m_SavedStatesByPath;	// The same, for every file this session.
		uint64 m_LevelGeneration = 0;
		GameState m_GameState;
		std::optional<std::string> m_RequestedLevel;
		LevelPreloader m_Preloader;
		bool m_IsQuitRequested = false;
		// The level when play started.
		struct PlayedLevel
		{
			std::string document;	// LevelSerializer::ToJson, dumped.
			std::string path;
			std::string savedState;
		} m_PlayedLevel;
		bool m_IsPlaying = false;
		bool m_IsPaused = false;
		bool m_IsTimeStopped = false;
		float m_FixedFraction = 1.f;	// Of the last update before time was stopped.
		std::vector<float> m_VolumesBeforePlay;	// Of the sound groups.
		std::string m_SystemError;
		bool m_IsRunningSystems = false;	// The active level cannot be replaced now.
		bool m_Initialized = false;
	};
}
