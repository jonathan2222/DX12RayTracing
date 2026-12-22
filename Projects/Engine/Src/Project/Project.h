#pragma once

/*
	A game's project file (".rsproject"), next to the game's asset folder:

		{
			"format": "RSProject",
			"version": 1,
			"name": "Game1",				// Shown in the editor. Default: the file's name.
			"module": "Game1",				// GameModule::GetName() of the game's code. Default: none needed.
			"assets": "Assets",				// Relative to this file. Default: "Assets".
			"startLevel": "Main.level.json"	// In the Levels folder of the assets. Default: none.
		}

	Unknown fields are ignored. The editor and the game's executable open the project given with "-project <file>", or their
	own default.
*/

#include <optional>
#include <string>

namespace RS
{
	class GameModule;

	struct Project
	{
		static constexpr const char* FormatName = "RSProject";
		static constexpr int FormatVersion = 1;

		std::string name;
		std::string module;
		std::string filePath;		// Absolute, with forward slashes, like the folders below.
		std::string rootFolder;		// The file's folder. Folders end with '/'.
		std::string assetFolder;
		std::string startLevel;

		// Empty, with the reason in 'pError', if the file cannot be used.
		static std::optional<Project> Load(const std::string& path, std::string* pError = nullptr);

		// Whether a program with this module (null: none) can open the project. Without its module, all of the game's
		// components would be missing.
		bool CheckModule(const GameModule* pModule, std::string* pError = nullptr) const;
		// For the start of a program: loads the project of -project, or else 'defaultPath', checks its module and applies it.
		// True without a project (an empty path). On failure it is logged and shown in a message box, except in automated
		// runs (-quitAfterFrames).
		static bool OpenAtStartup(const std::string& defaultPath, const GameModule* pModule);

		// Makes this the active project and points RS::Engine's asset and temporary folders at it. Call it at startup,
		// before the config is read.
		void Apply() const;
		// The project applied last, or nullptr.
		static const Project* GetActive();
		// After the level's file was renamed (AssetFiles::Move, which also changes the project's file).
		static void SetActiveStartLevel(const std::string& startLevel);
	};
}
