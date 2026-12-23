#pragma once

#include "Project/BuildJob.h"

#include <string>

namespace RS
{
	struct Project;

	/*
		Makes a packaged game (PackagedGame.h) of the active project, and new games. Both compile, so they need Visual Studio
		(BuildTools) and the source of the engine.

		The game's code is in "<Module>Player.vcxproj", next to the project file (GameExecutable in premake5-helper.lua).
	*/
	namespace GameBuilder
	{
		// "<project>/Build/<Name>". Git ignores folders with that name.
		std::string GetDefaultOutputFolder(const Project& project);

		// Whether the project can be built at all, before anything starts.
		bool CanBuild(const Project& project, std::string* pError = nullptr);

		// Builds into 'outputFolder'. What is there is replaced at the end, if everything worked. The job's result is the
		// executable. False, with the reason, if it does not start. Call it on the game thread; the files on the disk are
		// built, not what is open.
		bool StartBuild(BuildJob& job, const Project& project, const std::string& engineRoot, const std::string& outputFolder, std::string* pError = nullptr);

		// Makes a game from the template (GameTemplate.h) and compiles its editor in the configuration of this program. The
		// job's result is that editor.
		bool StartNewGame(BuildJob& job, const std::string& engineRoot, const std::string& name, std::string* pError = nullptr);
	}
}
