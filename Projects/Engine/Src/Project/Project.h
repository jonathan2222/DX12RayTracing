#pragma once

/*
	A game's project file (".rsproject"), next to the game's asset folder:

		{
			"format": "RSProject",
			"version": 1,
			"name": "Game1",				// Shown in the editor. Default: the file's name.
			"module": "Game1",				// GameModule::GetName() of the game's code. Default: none needed.
			"assets": "Assets",				// Relative to this file. Default: "Assets".
			"startLevel": "Main.level.json",// In the Levels folder of the assets. Default: none.
			"company": "Me",				// Names the player's folder (PackagedGame::GetUserFolder). Default: none.
			"icon": "Icon.png",				// A texture. Default: none.
			"window": { "width": 1920, "height": 1080, "fullscreen": false, "borderless": false, "vsync": true,
						"maxRenderHeight": 0 }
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
		std::string company;
		std::string icon;

		// How the game opens for a new player.
		struct Window
		{
			static constexpr uint32 MinSize = 64;
			static constexpr uint32 MaxSize = 16384;

			uint32	width = 1920;
			uint32	height = 1080;
			bool	fullscreen = false;
			bool	borderless = false;		// Full screen is a window without borders.
			bool	vsync = true;
			uint32	maxRenderHeight = 0;	// The level is drawn with no more rows than this, and stretched to the window. 0: with all.

			bool operator==(const Window&) const = default;
		};
		Window window;

		// Empty, with the reason in 'pError', if the file cannot be used.
		static std::optional<Project> Load(const std::string& path, std::string* pError = nullptr);
		// Writes the name, company, icon, start level and window. What else is in the file stays, except comments.
		bool Save(std::string* pError = nullptr) const;

		// Whether a program with this module (null: none) can open the project. Without its module, all of the game's
		// components would be missing.
		bool CheckModule(const GameModule* pModule, std::string* pError = nullptr) const;
		// For the start of a program: loads the project of -project, or else 'defaultPath', checks its module and applies it.
		// True without a project (an empty path). On failure it is logged and shown in a message box
		// (CorePlatform::ShowErrorBox).
		static bool OpenAtStartup(const std::string& defaultPath, const GameModule* pModule);

		// Makes this the active project and points RS::Engine's asset and temporary folders at it. Call it at startup,
		// before the config is read.
		void Apply() const;
		// The project applied last, or nullptr.
		static const Project* GetActive();
		// After the level's file was renamed (AssetFiles::Move, which also changes the project's file).
		static void SetActiveStartLevel(const std::string& startLevel);
		static void SetActiveIcon(const std::string& icon);
		// Saves a changed copy of the active project, and makes it the active one. Its paths and module must be the same.
		static bool ChangeActive(const Project& changed, std::string* pError = nullptr);

		// Tells the user why the program ends before it has a window: in the log and a message box. Runs
		// without error dialogs (CorePlatform::DisableErrorDialogs) only get the log.
		static void ReportStartError(const std::string& error);
	};
}
