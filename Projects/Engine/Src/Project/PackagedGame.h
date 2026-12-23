#pragma once

#include <string>

namespace RS
{
	struct Project;

	/*
		A game in a folder of its own, as Build Game makes it:

			<Name>.exe
			Data/Game.rsproject			Its presence makes the executable a packaged game.
			Data/Assets/				The project's assets.
			Data/Engine/Assets/			What the game uses of the engine's.
			Data/Shaders.bin			See ShaderPack.h.

		It writes nothing there, only to the player's folder.
	*/
	namespace PackagedGame
	{
		inline constexpr const char* DataFolder = "Data/";
		inline constexpr const char* ProjectFile = "Data/Game.rsproject";
		inline constexpr const char* EngineFolder = "Data/Engine/";
		inline constexpr const char* ShaderFile = "Data/Shaders.bin";
		// Next to a Production player that is not packaged, written by the build (premake5-helper.lua): the folder of the engine
		// and the project file, a line each. So the executable itself has no path of the PC that it was built on.
		inline constexpr const char* DevelopmentFile = "Development.txt";

		// The name without what a file name cannot have. Never empty.
		std::string MakeFileName(const std::string& name);

		// Where the game keeps its settings, its log and what else it saves: %LOCALAPPDATA%/<Company>/<Name>/. Ends with '/'.
		// In a running game it is Engine::GetTempFilePath().
		std::string GetUserFolder(const Project& project);
	}
}
