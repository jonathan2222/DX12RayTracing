#include "PreCompiled.h"
#include "Project/GamePlayer.h"


#include "Scene/SceneManager.h"

bool RS::GamePlayer::Start(const std::string& levelPath)
{
	m_LevelPath = levelPath;
	m_Error.clear();
	SceneManager* pScenes = SceneManager::Get();
	pScenes->StopPlaying();

	std::string error;
	if (levelPath.empty())
	{
		m_Error = "There is no level to start. Set \"startLevel\" in the project file, or use -level <file>.";
		RS_LOG_ERROR("{}", m_Error);
		return false;
	}
	if (!pScenes->LoadLevel(levelPath, &error)) // Logs it.
	{
		m_Error = "The level could not be loaded.\n\n" + error;
		return false;
	}
	pScenes->StartPlaying();
	return true;
}

void RS::GamePlayer::StartOver()
{
	SceneManager* pScenes = SceneManager::Get();
	if (!pScenes->IsPlaying())
	{
		Start(m_LevelPath);
		return;
	}
	m_Error.clear();
	pScenes->StopPlaying(); // Brings back the level that play started with.
	pScenes->StartPlaying();
}

void RS::GamePlayer::FixedUpdate(float fixedDeltaTime)
{
	SceneManager::Get()->FixedUpdate(fixedDeltaTime);
}

void RS::GamePlayer::Update(float deltaTime, float fixedFraction)
{
	SceneManager* pScenes = SceneManager::Get();
	// A remote command opened a level after the start level failed.
	if (!pScenes->IsPlaying() && pScenes->GetActiveLevel())
	{
		m_Error.clear();
		pScenes->StartPlaying();
	}
	pScenes->Update(deltaTime, fixedFraction);

	if (pScenes->IsPlaying())
		m_Error = pScenes->GetSystemError().empty() ? "" : "The game stopped because of an error.\n\n" + pScenes->GetSystemError();
}
