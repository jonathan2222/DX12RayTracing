#pragma once

#include "Scene/Level.h"

#include <memory>

namespace RS
{
	/*
		Owns the level that is open. The editor edits it and a game plays it.

		Init registers the built-in components (ComponentReflection) and the scene.* remote commands, which act on
		the active level.
	*/
	class SceneManager
	{
	public:
		static SceneManager* Get();

		void Init();
		void Release();

		// Replaces the active level with an empty one. With 'addDefaultLayer', the level gets one layer, "Default".
		Level& NewLevel(const std::string& name, bool addDefaultLayer = true);
		Level* GetActiveLevel() { return m_pActiveLevel.get(); }

		// Runs the systems of the active level.
		void Update(float deltaTime, bool isPlaying);

	private:
		SceneManager() = default;

		std::unique_ptr<Level> m_pActiveLevel;
		bool m_Initialized = false;
	};
}
