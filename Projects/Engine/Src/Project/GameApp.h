#pragma once

#include <string>

namespace RS
{
	class GameModule;

	struct GameAppDesc
	{
		GameModule*	pModule = nullptr;	// The game's components and systems.
		std::string	project;			// The project file (Project.h). -project replaces it.
		std::string	engineRoot;			// The folder with the engine's Assets folder: RS_ENGINE_ROOT.
										// Both are empty in Production: see PackagedGame.h.
	};

	/*
		A whole game: opens the project, plays its start level (or the one of -level) and draws it through its active camera,
		as the Game view of the editor does. Call it from main() and return its result:

			int main(int argc, char* argv[])
			{
				return RS::RunGame(argc, argv, { .pModule = &MyGame::GetModule(), .project = RS_DEFAULT_PROJECT, .engineRoot = RS_ENGINE_ROOT });
			}

		If the level cannot be loaded, or a system fails, a screen says why. The result is 0 only if the game was running when
		it was closed. A packaged game (PackagedGame.h) uses what is next to it, and not 'desc'.
	*/
	int RunGame(int argc, char* argv[], const GameAppDesc& desc);
}
