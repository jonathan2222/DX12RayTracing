#pragma once

#include <string>

namespace RS
{
	/*
		A new game is a copy of Tools/GameTemplate, where "GAME_NAME" in the text and the names of the files is the game's
		name. The name is also that of its module, namespace and C++ projects.
	*/
	namespace GameTemplate
	{
		inline constexpr const char* Folder = "Tools/GameTemplate/";		// These are in the folder of the engine.
		inline constexpr const char* GamesFolder = "Projects/Games/";
		inline constexpr const char* NameText = "GAME_NAME";

		// Whether a game can have this name.
		bool CheckName(const std::string& engineRoot, const std::string& name, std::string* pError = nullptr);

		// Makes Projects/Games/<name>. If it fails nothing is left of it.
		bool Create(const std::string& engineRoot, const std::string& name, std::string* pError = nullptr);
	}
}
