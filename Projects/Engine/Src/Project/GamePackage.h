#pragma once

#include <functional>
#include <string>
#include <vector>

namespace RS
{
	struct Project;

	// The files that a packaged game (PackagedGame.h) needs, besides its executable and shaders.
	struct GamePackage
	{
		struct File
		{
			std::string	source;
			std::string	destination;	// In the game's folder.
			uint64		size = 0;
		};
		std::vector<File>			files;
		std::vector<std::string>	warnings;	// For the user: assets that are used but do not exist.

		uint64 GetSize() const;
		bool Contains(const std::string& destination) const;

		/*
			All of the project's assets, except shaders and files of other programs. Of the engine's assets those that the
			project's levels, prefabs and materials name, those whose file name is in the source code in 'codeFolder', and what
			the engine always needs. 'project' must be the active one.
		*/
		static GamePackage Make(const Project& project, const std::string& codeFolder);

		// Whether a file in the asset folder is of no use to a game. 'path' is in that folder.
		static bool IsSourceFile(const std::string& path);

		// Copies them into 'folder'. Stops when 'isCancelled' says so.
		bool Copy(const std::string& folder, const std::function<bool()>& isCancelled = nullptr, std::string* pError = nullptr) const;
	};
}
