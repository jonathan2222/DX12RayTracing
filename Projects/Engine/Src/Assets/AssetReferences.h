#pragma once

#include "Assets/AssetLibrary.h"

#include <nlohmann/json_fwd.hpp>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace RS
{
	// Assets that got another name.
	class AssetRenames
	{
	public:
		void Add(AssetKind kind, const std::string& from, const std::string& to);
		bool IsEmpty() const { return m_Names.empty(); }

		// The new name of an asset, however the old one is written. Nothing if it was not renamed.
		std::optional<std::string> Find(AssetKind kind, const std::string& name) const;
		// The new path of a level or prefab file.
		std::optional<std::string> FindPath(const std::string& path) const;

		// Old and new, as given to Add.
		const std::vector<std::pair<AssetId, AssetId>>& GetAll() const { return m_All; }

	private:
		std::map<AssetId, std::string> m_Names;	// Old names normalized.
		std::vector<std::pair<AssetId, AssetId>> m_All;
	};

	/*
		The assets that levels, prefabs and materials name, in their JSON form. ComponentReflection tells which fields name
		one. In components and fields that this build does not know, a text that ends like a file of some kind is taken as
		the name of one.
	*/
	namespace AssetReferences
	{
		// Returns the new name, or nothing to leave it. 'where' is for the user: "Player: Sprite.Texture".
		using Visitor = std::function<std::optional<std::string>(const AssetId& asset, const std::string& where)>;

		// Calls 'visitor' for every asset in a level, prefab or material. Returns whether something was changed. A prefab can
		// have the form of its file, or that of a level (when it is open).
		bool Visit(nlohmann::json& document, AssetKind documentKind, const Visitor& visitor);

		// Puts the new names in. 'documentId' is what the document was before, with its name or its path; an empty one has no
		// file. If it was renamed too, and the level is named after its file, the level gets the new name.
		bool Rename(nlohmann::json& document, const AssetId& documentId, const AssetRenames& renames);
	}
}
