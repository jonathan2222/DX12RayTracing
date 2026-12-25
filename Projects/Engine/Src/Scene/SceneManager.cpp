#include "PreCompiled.h"
#include "Scene/SceneManager.h"

#include "Assets/AssetReferences.h"
#include "Audio/AudioRemote.h"
#include "Audio/AudioSystem.h"
#include "Core/InputActions.h"
#include "Physics/CollisionLayers.h"
#include "Physics/PhysicsRemote.h"
#include "Project/GameModule.h"
#include "Render/Material.h"
#include "Scene/AnimationRemote.h"
#include "Scene/ComponentReflection.h"
#include "Scene/PostProcess.h"
#include "Scene/Prefab.h"
#include "Scene/SceneRemote.h"
#include "Scene/SystemRegistry.h"
#include "Scene/UIRemote.h"
#include "Scene/UISystem.h"

#include <nlohmann/json.hpp>

#include <filesystem>

RS::SceneManager* RS::SceneManager::Get()
{
	static SceneManager s_Instance;
	return &s_Instance;
}

void RS::SceneManager::Init(GameModule* pModule)
{
	if (m_Initialized)
		return;
	m_Initialized = true;

	Prefabs::ClearCache(); // They depend on the components that are known.
	ComponentReflection::RegisterBuiltIns();
	if (pModule)
	{
		pModule->RegisterComponents();
		pModule->RegisterSystems();
	}
	InputActions::Load();
	InputActions::SetInputFilter([this]() { FilterInput(); });
	CollisionLayers::Load();
	SceneRemote::RegisterCommands();
	PhysicsRemote::RegisterCommands();
	AnimationRemote::RegisterCommands();
	AudioRemote::RegisterCommands();
	UIRemote::RegisterCommands();
	Materials::RegisterCommands();
}

void RS::SceneManager::Release()
{
	if (!m_Initialized)
		return;
	EndPlay();
	SceneRemote::UnregisterCommands();
	PhysicsRemote::UnregisterCommands();
	AnimationRemote::UnregisterCommands();
	AudioRemote::UnregisterCommands();
	UIRemote::UnregisterCommands();
	Materials::UnregisterCommands();
	Materials::Clear();
	m_pActiveLevel.reset();
	Prefabs::ClearCache();
	m_RequestedLevel.reset();
	SystemRegistry::Reset();
	PostProcesses::Reset();
	InputActions::SetInputFilter(nullptr);
	InputActions::Clear();
	CollisionLayers::Clear();
	m_ActiveLevelPath.clear();
	m_SavedState.clear();
	m_SavedStatesByPath.clear();
	m_Initialized = false;
}

RS::Level& RS::SceneManager::NewLevel(const std::string& name, bool addDefaultLayer)
{
	auto pLevel = std::make_unique<Level>(name);
	if (addDefaultLayer)
		pLevel->CreateLayer("Default");
	SetActiveLevel(std::move(pLevel), "");
	return *m_pActiveLevel;
}

namespace
{
	std::string ResolveLevelPath(const std::string& path)
	{
		return RS::Prefabs::IsPrefabFile(path) ? RS::Prefabs::ResolvePath(path) : RS::LevelSerializer::ResolvePath(path);
	}
}

bool RS::SceneManager::LoadLevel(const std::string& path, std::string* pError, std::vector<std::string>* pWarnings)
{
	const std::string resolved = ResolveLevelPath(path);
	if (m_IsRunningSystems)
	{
		const std::string error = "A system cannot load a level while it runs: use RequestLevel.";
		RS_LOG_ERROR("Failed to load the level '{}': {}", resolved, error);
		if (pError)
			*pError = error;
		return false;
	}
	LevelLoadResult result = Prefabs::IsPrefabFile(resolved) ? Prefabs::LoadFile(resolved) : LevelSerializer::LoadFromFile(resolved);
	if (pWarnings)
		*pWarnings = result.warnings;
	if (!result)
	{
		RS_LOG_ERROR("Failed to load the level '{}': {}", resolved, result.error);
		if (pError)
			*pError = result.error;
		return false;
	}

	// Each of these becomes a toast in the editor, so not one per entity.
	for (const std::string& warning : result.warningSummary)
		RS_LOG_WARNING("Level '{}': {}", resolved, warning);

	SetActiveLevel(std::move(result.pLevel), resolved);
	RS_LOG_INFO("Loaded the level '{}' from '{}' ({} entities).", m_pActiveLevel->GetName(), resolved, m_pActiveLevel->GetEntityCount());
	return true;
}

bool RS::SceneManager::SaveActiveLevel(const std::string& path, std::string* pError)
{
	if (!m_pActiveLevel)
	{
		if (pError)
			*pError = "No level is open.";
		return false;
	}
	if (m_IsPlaying)
	{
		if (pError)
			*pError = "The level cannot be saved while it is playing.";
		return false;
	}

	const std::string resolved = path.empty() ? m_ActiveLevelPath : ResolveLevelPath(path);
	if (resolved.empty())
	{
		if (pError)
			*pError = "The level has no file yet: give a path.";
		return false;
	}

	if (m_pActiveLevel->GetName() == "Untitled")
		m_pActiveLevel->SetName(LevelSerializer::GetLevelNameFromPath(resolved));

	std::string error;
	const bool isPrefab = Prefabs::IsPrefabFile(resolved);
	if (!(isPrefab ? Prefabs::SaveFile(*m_pActiveLevel, resolved, &error) : LevelSerializer::SaveToFile(*m_pActiveLevel, resolved, &error)))
	{
		RS_LOG_ERROR("Failed to save the level '{}' to '{}': {}", m_pActiveLevel->GetName(), resolved, error);
		if (pError)
			*pError = error;
		return false;
	}

	m_ActiveLevelPath = resolved;
	if (isPrefab)
		Prefabs::ClearCache(); // The level has no instance of it.
	m_SavedState = LevelSerializer::ToJson(*m_pActiveLevel).dump();
	m_SavedStatesByPath[resolved] = m_SavedState;
	RS_LOG_INFO("Saved the level '{}' to '{}'.", m_pActiveLevel->GetName(), resolved);
	return true;
}

bool RS::SceneManager::HasUnsavedChanges()
{
	if (!m_pActiveLevel)
		return false;
	if (m_IsPlaying)
		return m_PlayedLevel.document != m_PlayedLevel.savedState;
	return LevelSerializer::ToJson(*m_pActiveLevel).dump() != m_SavedState;
}

void RS::SceneManager::SetActiveLevel(std::unique_ptr<Level> pLevel, const std::string& path)
{
	ReplaceLevel(std::move(pLevel));
	m_ActiveLevelPath = path;
	m_SavedState = LevelSerializer::ToJson(*m_pActiveLevel).dump();
	if (!path.empty())
		m_SavedStatesByPath[path] = m_SavedState;
}

void RS::SceneManager::ReplaceLevel(std::unique_ptr<Level> pLevel)
{
	RS_ASSERT(!m_IsRunningSystems, "A system cannot replace the level while it runs: use SceneManager::RequestLevel.");
	if (m_pActiveLevel && m_pActiveLevel->IsPlaying())
		RunSystems([this]() { m_pActiveLevel->Stop(); });
	m_pActiveLevel = std::move(pLevel);
	m_IsTimeStopped = false;
	++m_LevelGeneration;
}

bool RS::SceneManager::IsEditingPrefab() const
{
	return Prefabs::IsPrefabFile(m_ActiveLevelPath);
}

void RS::SceneManager::ReloadPrefabs()
{
	if (m_IsPlaying)
		return;
	if (!m_pActiveLevel)
	{
		Prefabs::ClearCache();
		return;
	}
	// The overrides are what differs from the prefabs as they were.
	const nlohmann::json document = LevelSerializer::ToJson(*m_pActiveLevel);
	Prefabs::ClearCache();
	RestoreLevel(document, m_ActiveLevelPath, m_SavedState);
}

bool RS::SceneManager::CreatePrefab(ECS::Entity entity, const std::string& path, std::string* pError)
{
	if (!m_pActiveLevel || m_IsPlaying)
	{
		if (pError)
			*pError = m_IsPlaying ? "Stop the game to create a prefab." : "No level is open.";
		return false;
	}
	if (IsEditingPrefab() && Prefabs::ResolvePath(path) == m_ActiveLevelPath)
	{
		if (pError)
			*pError = "That prefab is open.";
		return false;
	}
	if (Prefabs::Create(*m_pActiveLevel, entity, path, pError).IsNull())
		return false;
	RS_LOG_INFO("Created the prefab '{}'.", Prefabs::ResolvePath(path));
	++m_LevelGeneration;
	return true;
}

bool RS::SceneManager::ApplyPrefab(ECS::Entity root, const PrefabChange& change, std::string* pError)
{
	if (!m_pActiveLevel || m_IsPlaying)
	{
		if (pError)
			*pError = m_IsPlaying ? "Stop the game to change a prefab." : "No level is open.";
		return false;
	}
	if (!Prefabs::Apply(*m_pActiveLevel, root, change, pError))
		return false;
	ReloadPrefabs();
	return true;
}

void RS::SceneManager::RenameAssets(const AssetRenames& renames)
{
	if (m_IsPlaying || renames.IsEmpty())
		return;
	const auto rename = [&](nlohmann::json& document, const std::string& path)
		{
			return AssetReferences::Rename(document, { Prefabs::IsPrefabFile(path) ? AssetKind::Prefab : AssetKind::Level, path }, renames);
		};
	const auto renameState = [&](const std::string& state, const std::string& path)
		{
			nlohmann::json document = nlohmann::json::parse(state, nullptr, false);
			return !document.is_discarded() && rename(document, path) ? document.dump() : state;
		};

	std::unordered_map<std::string, std::string> savedStates;
	for (const auto& [path, state] : m_SavedStatesByPath)
		savedStates[renames.FindPath(path).value_or(path)] = renameState(state, path);
	m_SavedStatesByPath = std::move(savedStates);
	if (!m_pActiveLevel)
	{
		Prefabs::ClearCache();
		return;
	}
	// The prefabs that are loaded still have the old names, as the level has: only real overrides differ.
	nlohmann::json document = LevelSerializer::ToJson(*m_pActiveLevel);
	rename(document, m_ActiveLevelPath);
	const std::string savedState = renameState(m_SavedState, m_ActiveLevelPath);
	Prefabs::ClearCache();
	RestoreLevel(document, renames.FindPath(m_ActiveLevelPath).value_or(m_ActiveLevelPath), savedState);
}


bool RS::SceneManager::IsActiveFileChanged() const
{
	if (m_ActiveLevelPath.empty() || !m_pActiveLevel || m_IsPlaying)
		return false;
	std::error_code ec;
	if (!std::filesystem::exists(m_ActiveLevelPath, ec))
		return false;
	const LevelLoadResult result = IsEditingPrefab() ? Prefabs::LoadFile(m_ActiveLevelPath) : LevelSerializer::LoadFromFile(m_ActiveLevelPath);
	return !result || LevelSerializer::ToJson(*result.pLevel).dump() != m_SavedState;
}

bool RS::SceneManager::RestoreLevel(const nlohmann::json& document, const std::string& path, const std::string& savedState)
{
	LevelLoadResult result = LevelSerializer::FromJson(document);
	if (!result)
	{
		RS_LOG_ERROR("Failed to restore the level: {}", result.error);
		return false;
	}
	ReplaceLevel(std::move(result.pLevel));
	m_ActiveLevelPath = path;
	const auto it = path.empty() ? m_SavedStatesByPath.end() : m_SavedStatesByPath.find(path);
	m_SavedState = it != m_SavedStatesByPath.end() ? it->second : savedState;
	return true;
}

void RS::SceneManager::StartPlaying()
{
	if (m_IsPlaying || !m_pActiveLevel)
		return;
	m_PlayedLevel = { LevelSerializer::ToJson(*m_pActiveLevel).dump(), m_ActiveLevelPath, m_SavedState };
	m_IsPlaying = true;
	SetPaused(false);
	m_RequestedLevel.reset();
	m_IsQuitRequested = false;
	m_GameState.Clear();
	m_VolumesBeforePlay.clear();
	for (size_t i = 0; i < (size_t)SoundGroup::Count; ++i)
		m_VolumesBeforePlay.push_back(AudioSystem::Get()->GetGroupVolume((SoundGroup)i));
	StartActiveLevel();
}

void RS::SceneManager::StopPlaying()
{
	if (!m_IsPlaying)
		return;
	EndPlay();
	RestorePlayedLevel();
	m_PlayedLevel = {};
}

void RS::SceneManager::EndPlay()
{
	if (!m_IsPlaying)
		return;
	RS_ASSERT(!m_IsRunningSystems, "A system cannot stop playing while it runs.");
	if (m_pActiveLevel)
		RunSystems([this]() { m_pActiveLevel->Stop(); });
	m_IsPlaying = false;
	m_IsTimeStopped = false;
	SetPaused(false);
	AudioSystem::Get()->StopGameSounds();
	for (size_t i = 0; i < m_VolumesBeforePlay.size(); ++i)
		AudioSystem::Get()->SetGroupVolume((SoundGroup)i, m_VolumesBeforePlay[i]);
	AudioSystem::Get()->ReleaseUnusedFiles(); // They may be changed before the next play.
	m_RequestedLevel.reset();
	m_Preloader.Cancel();
	m_IsQuitRequested = false;
	m_GameState.Clear();
}

void RS::SceneManager::SetPaused(bool paused)
{
	m_IsPaused = paused && m_IsPlaying;
	if (!m_IsPaused)
		m_SystemError.clear();
	AudioSystem::Get()->SetGamePaused(m_IsPaused);
}

void RS::SceneManager::RestorePlayedLevel()
{
	RestoreLevel(nlohmann::json::parse(m_PlayedLevel.document, nullptr, false), m_PlayedLevel.path, m_PlayedLevel.savedState);
}

void RS::SceneManager::RunSystems(const std::function<void()>& fn)
{
	m_IsRunningSystems = true;
	try
	{
		fn();
	}
	catch (const std::exception& e)
	{
		m_IsRunningSystems = false;
		if (!m_IsPlaying)
			throw;
		RS_LOG_ERROR("A system of the level '{}' failed, so the game is paused: {}", m_pActiveLevel->GetName(), e.what());
		m_IsPaused = true;
		m_SystemError = e.what();
		AudioSystem::Get()->SetGamePaused(true);
	}
	m_IsRunningSystems = false;
}

void RS::SceneManager::FilterInput()
{
	if (m_pActiveLevel && m_pActiveLevel->IsPlaying() && !m_IsPaused)
		UISystem::ProcessInput(*m_pActiveLevel);
}

void RS::SceneManager::StartActiveLevel()
{
	if (!m_IsPlaying || !m_pActiveLevel || m_pActiveLevel->IsPlaying())
		return;
	RunSystems([this]() { m_pActiveLevel->Start(); });
}

void RS::SceneManager::FixedUpdate(float fixedDeltaTime)
{
	if (!m_IsPlaying || m_IsPaused || !m_pActiveLevel)
		return;
	StartActiveLevel(); // A level opened since the last update.
	if (!m_IsPaused && !m_IsTimeStopped)
		RunSystems([&]() { m_pActiveLevel->FixedUpdate(fixedDeltaTime); });
}

bool RS::SceneManager::Step(float fixedDeltaTime)
{
	if (!m_IsPaused)
		return false;
	SetPaused(false);
	FixedUpdate(fixedDeltaTime);
	if (!m_IsPaused) // A system that fails pauses the game.
		Update(fixedDeltaTime);
	const bool succeeded = !m_IsPaused;
	m_IsPaused = true;
	AudioSystem::Get()->SetGamePaused(true);
	return succeeded;
}

void RS::SceneManager::Update(float deltaTime, float fixedFraction)
{
	if (m_pActiveLevel && !m_IsPaused)
		StartActiveLevel();
	if (!m_IsTimeStopped)
		m_FixedFraction = fixedFraction;
	if (m_pActiveLevel)
		RunSystems([&]()
			{
				if (m_IsPaused)
					m_pActiveLevel->UpdatePaused();
				else if (m_IsTimeStopped)
					m_pActiveLevel->UpdateStopped(deltaTime, m_FixedFraction);
				else
					m_pActiveLevel->Update(deltaTime, fixedFraction);
			});
	if (m_pActiveLevel && !m_IsPaused)
		UISystem::EndFrame(*m_pActiveLevel);

	m_Preloader.Update();
	if (m_RequestedLevel && !m_IsPaused)
	{
		const std::string path = std::move(*m_RequestedLevel);
		m_RequestedLevel.reset();
		LoadRequestedLevel(path);
		StartActiveLevel(); // Now, so what it spawns at the start is there the first time it is drawn.
	}
}

void RS::SceneManager::PreloadLevel(const std::string& path, const std::vector<std::string>& files)
{
	m_Preloader.Start(ResolveLevelPath(path), files);
}

void RS::SceneManager::LoadRequestedLevel(const std::string& path)
{
	if (m_Preloader.IsBusy())
	{
		if (!path.empty() && ResolveLevelPath(path) == m_Preloader.GetPath())
			m_Preloader.Finish();
		else
			m_Preloader.Cancel();
	}
	if (m_IsPlaying && IsPlayedLevel(path))
		RestorePlayedLevel();
	else if (path.empty())
		RS_LOG_ERROR("Failed to load the requested level: it has no file.");
	else
		LoadLevel(path);
}

bool RS::SceneManager::IsPlayedLevel(const std::string& path) const
{
	if (path.empty() || m_PlayedLevel.path.empty())
		return path.empty() && m_PlayedLevel.path.empty();
	const std::string resolved = ResolveLevelPath(path);
	std::error_code ec; // Set when a file does not exist: then they are not equivalent.
	return resolved == m_PlayedLevel.path || std::filesystem::equivalent(resolved, m_PlayedLevel.path, ec);
}
