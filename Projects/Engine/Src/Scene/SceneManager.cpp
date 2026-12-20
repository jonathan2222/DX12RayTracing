#include "PreCompiled.h"
#include "Scene/SceneManager.h"

#include "Scene/ComponentReflection.h"
#include "Scene/SceneRemote.h"

RS::SceneManager* RS::SceneManager::Get()
{
	static SceneManager s_Instance;
	return &s_Instance;
}

void RS::SceneManager::Init()
{
	if (m_Initialized)
		return;
	m_Initialized = true;

	ComponentReflection::RegisterBuiltIns();
	SceneRemote::RegisterCommands();
}

void RS::SceneManager::Release()
{
	if (!m_Initialized)
		return;
	SceneRemote::UnregisterCommands();
	m_pActiveLevel.reset();
	m_Initialized = false;
}

RS::Level& RS::SceneManager::NewLevel(const std::string& name, bool addDefaultLayer)
{
	m_pActiveLevel = std::make_unique<Level>(name);
	if (addDefaultLayer)
		m_pActiveLevel->CreateLayer("Default");
	return *m_pActiveLevel;
}

void RS::SceneManager::Update(float deltaTime, bool isPlaying)
{
	if (m_pActiveLevel)
		m_pActiveLevel->Update(deltaTime, isPlaying);
}
