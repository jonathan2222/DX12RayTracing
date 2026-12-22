#pragma once

#include "Assets/AssetReferences.h"
#include "Scene/Level.h"

#include <string>
#include <vector>

namespace RS
{
	// Where an asset is named.
	struct AssetUse
	{
		std::string file;		// The level, prefab or material, in its folder ("Levels/Main.level.json"), or the project's file.
		std::string where;		// In it, for the user. See AssetReferences::Visitor.
	};

	/*
		Changes the application's asset files. The engine's are never changed.

		A name can also be that of a folder in the folder of its kind: then it is about every asset in it. None of this can
		be used while a level plays. AssetLibrary finds out about the changes itself, or at once with Refresh.
	*/
	namespace AssetFiles
	{
		// The assets are searched for in every file of the project, and in the open level as it is now. For an asset the file
		// does not have to exist.
		std::vector<AssetUse> FindUses(const AssetId& asset);

		// Moves or renames an asset or a folder, and everything that names what was moved. If something fails, everything is
		// as before. Without an extension the new name gets the old one. 'pRenames' gets what was renamed, for those that
		// keep names elsewhere. The active level is made anew: entity handles change.
		bool Move(const AssetId& asset, const std::string& newName, std::string* pError = nullptr, AssetRenames* pRenames = nullptr);

		// Moves it to the recycle bin. What names it is not changed. Not a level that is open.
		bool Delete(const AssetId& asset, std::string* pError = nullptr);

		bool CreateFolder(AssetKind kind, const std::string& name, std::string* pError = nullptr);

		// A new level with one empty layer. Without an extension the name gets it. Returns the name; empty, with an error, on failure.
		std::string CreateLevel(const std::string& name, LevelDimension dimension, std::string* pError = nullptr);

		// --------------------------------------------------- Importing ---------------------------------------------------
		struct ImportItem
		{
			std::string	source;			// The path of a file.
			AssetId		asset;			// What it becomes.
			bool		exists = false;	// The project has that already.
		};
		struct ImportPlan
		{
			std::vector<ImportItem>		items;
			std::vector<std::string>	unsupported;	// Files that are no asset.
		};
		// What files and folders become. They go to the folder of their kind, and those of the kind of 'folder' in that folder.
		// What is in a folder stays in a folder with its name.
		ImportPlan PlanImport(const std::vector<std::string>& paths, const AssetId& folder = {});

		enum class ExistingFiles { Skip, Replace, KeepBoth };
		// Copies the files. Returns the assets there are now. What fails is logged, and is in 'pErrors'.
		std::vector<AssetId> Import(const ImportPlan& plan, ExistingFiles existing, std::vector<std::string>* pErrors = nullptr);

		// "Brick.png", or "Brick 2.png" if there is one already, and so on.
		std::string MakeFreeName(const AssetId& asset);
	}
}
