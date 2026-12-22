#include "PreCompiled.h"
#include "Scene/SceneManager.h"

#include "Project/GameModule.h"
#include "Scene/ComponentReflection.h"
#include "Scene/SceneRemote.h"

#include <nlohmann/json.hpp>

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

	ComponentReflection::RegisterBuiltIns();
	if (pModule)
		pModule->RegisterComponents();
	SceneRemote::RegisterCommands();
}

void RS::SceneManager::Release()
{
	if (!m_Initialized)
		return;
	SceneRemote::UnregisterCommands();
	m_pActiveLevel.reset();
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

bool RS::SceneManager::LoadLevel(const std::string& path, std::string* pError, std::vector<std::string>* pWarnings)
{
	const std::string resolved = LevelSerializer::ResolvePath(path);
	LevelLoadResult result = LevelSerializer::LoadFromFile(resolved);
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

	const std::string resolved = path.empty() ? m_ActiveLevelPath : LevelSerializer::ResolvePath(path);
	if (resolved.empty())
	{
		if (pError)
			*pError = "The level has no file yet: give a path.";
		return false;
	}

	if (m_pActiveLevel->GetName() == "Untitled")
		m_pActiveLevel->SetName(LevelSerializer::GetLevelNameFromPath(resolved));

	std::string error;
	if (!LevelSerializer::SaveToFile(*m_pActiveLevel, resolved, &error))
	{
		RS_LOG_ERROR("Failed to save the level '{}' to '{}': {}", m_pActiveLevel->GetName(), resolved, error);
		if (pError)
			*pError = error;
		return false;
	}

	m_ActiveLevelPath = resolved;
	m_SavedState = LevelSerializer::ToJson(*m_pActiveLevel).dump();
	m_SavedStatesByPath[resolved] = m_SavedState;
	RS_LOG_INFO("Saved the level '{}' to '{}'.", m_pActiveLevel->GetName(), resolved);
	return true;
}

bool RS::SceneManager::HasUnsavedChanges()
{
	if (!m_pActiveLevel)
		return false;
	return LevelSerializer::ToJson(*m_pActiveLevel).dump() != m_SavedState;
}

void RS::SceneManager::SetActiveLevel(std::unique_ptr<Level> pLevel, const std::string& path)
{
	m_pActiveLevel = std::move(pLevel);
	m_ActiveLevelPath = path;
	m_SavedState = LevelSerializer::ToJson(*m_pActiveLevel).dump();
	if (!path.empty())
		m_SavedStatesByPath[path] = m_SavedState;
	++m_LevelGeneration;
}

bool RS::SceneManager::RestoreLevel(const nlohmann::json& document, const std::string& path, const std::string& savedState)
{
	LevelLoadResult result = LevelSerializer::FromJson(document);
	if (!result)
	{
		RS_LOG_ERROR("Failed to restore the level: {}", result.error);
		return false;
	}
	m_pActiveLevel = std::move(result.pLevel);
	m_ActiveLevelPath = path;
	const auto it = path.empty() ? m_SavedStatesByPath.end() : m_SavedStatesByPath.find(path);
	m_SavedState = it != m_SavedStatesByPath.end() ? it->second : savedState;
	++m_LevelGeneration;
	return true;
}

void RS::SceneManager::Update(float deltaTime, bool isPlaying)
{
	if (m_pActiveLevel)
		m_pActiveLevel->Update(deltaTime, isPlaying);
}
