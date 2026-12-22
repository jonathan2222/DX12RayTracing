#pragma once

#include <string>

namespace RS
{
	/*
		Plays a level without the editor: loads it, starts it and updates it, and remembers what went wrong so it can be
		shown. It has no window of its own, see GameApp.h for the application around it.

		SceneManager::Init is called before Start.
	*/
	class GamePlayer
	{
	public:
		// Loads the level (path as for SceneManager::LoadLevel) and plays it. False, with GetError(), if it cannot be loaded.
		bool Start(const std::string& levelPath);
		// Plays the start level from its beginning. If it could not be loaded, that is tried again.
		void StartOver();

		// Once per fixed tick, and once per frame after them.
		void FixedUpdate(float fixedDeltaTime);
		// As SceneManager::Update.
		void Update(float deltaTime, float fixedFraction = 1.f);

		// Why the game does not run, for people to read. Empty while it does.
		const std::string& GetError() const { return m_Error; }

	private:
		std::string m_LevelPath;
		std::string m_Error;
	};
}
