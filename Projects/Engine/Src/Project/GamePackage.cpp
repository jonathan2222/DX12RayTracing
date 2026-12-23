#include "PreCompiled.h"
#include "Project/GamePackage.h"

#include "Assets/AssetReferences.h"
#include "Core/Engine.h"
#include "GUI/IconsFontAwesome6.h"
#include "Project/PackagedGame.h"
#include "Project/Project.h"
#include "Render/FontCache.h"
#include "Scene/LevelSerializer.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>

namespace RS
{
	namespace
	{
		using Iterator = std::filesystem::recursive_directory_iterator;

		std::string ReadSourceCode(const std::string& folder)
		{
			std::string text;
			std::error_code ec;
			for (Iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
			{
				const std::string extension = Utils::ToLower(it->path().extension().string());
				if (extension != ".h" && extension != ".hpp" && extension != ".cpp" && extension != ".c" && extension != ".inl")
					continue;
				std::ifstream file(it->path(), std::ios::binary);
				text.append(std::istreambuf_iterator<char>(file), {});
				text += '\n';
			}
			return Utils::ToLower(text);
		}
	}

	uint64 GamePackage::GetSize() const
	{
		uint64 size = 0;
		for (const File& file : files)
			size += file.size;
		return size;
	}

	bool GamePackage::Contains(const std::string& destination) const
	{
		return std::any_of(files.begin(), files.end(), [&](const File& file) { return file.destination == destination; });
	}

	bool GamePackage::IsSourceFile(const std::string& path)
	{
		const std::string lower = Utils::ToLower(path);
		if (lower.starts_with("shaders/")) // They are in the shader pack.
			return true;
		const std::string name = lower.substr(lower.find_last_of('/') + 1);
		if (name.starts_with(".") || name == "thumbs.db" || name == "desktop.ini")
			return true;
		static const char* s_Extensions[] = { ".blend", ".blend1", ".psd", ".kra", ".xcf", ".max", ".ma", ".mb", ".spp", ".aup3", ".tmp", ".bak" };
		return std::any_of(std::begin(s_Extensions), std::end(s_Extensions), [&](const char* extension) { return name.ends_with(extension); });
	}

	GamePackage GamePackage::Make(const Project& project, const std::string& codeFolder)
	{
		GamePackage package;
		const auto add = [&](const std::string& source, const std::string& destination)
			{
				if (package.Contains(destination))
					return;
				std::error_code ec;
				const uint64 size = std::filesystem::file_size(source, ec);
				package.files.push_back({ source, destination, ec ? 0 : size });
			};

		std::error_code ec;
		for (Iterator it(project.assetFolder, ec), end; !ec && it != end; it.increment(ec))
		{
			std::error_code fileError;
			const std::string name = it->path().lexically_relative(project.assetFolder).generic_string();
			if (it->is_regular_file(fileError) && !IsSourceFile(name))
				add(it->path().generic_string(), std::string(PackagedGame::DataFolder) + "Assets/" + name);
		}

		// What the engine always needs, also if the project has a file with the name of the icon font.
		const std::string engineAssets = std::string(PackagedGame::EngineFolder) + "Assets/";
		for (const char* pFont : { FontCache::DefaultFont, FONT_ICON_FILE_NAME_FAS })
			add(Engine::GetDataFilePath(true) + RS_FONT_PATH + pFont, engineAssets + RS_FONT_PATH + pFont);

		std::map<AssetId, AssetFile> known; // Normalized names.
		std::vector<AssetId> documents;		// To look in.
		for (const AssetFile& file : AssetList::Scan().files)
		{
			known.emplace(AssetId{ file.id.kind, Assets::NormalizeName(file.id.kind, file.id.name) }, file);
			const bool isDocument = file.id.kind == AssetKind::Level || file.id.kind == AssetKind::Prefab || file.id.kind == AssetKind::Material;
			if (isDocument && !file.isEngine)
				documents.push_back(file.id);
		}
		const auto useEngineFile = [&](const AssetFile& file)
			{
				const std::string destination = engineAssets + Assets::GetInfo(file.id.kind).folder + file.id.name;
				if (package.Contains(destination))
					return;
				add(Assets::GetFolder(file.id.kind, true) + file.id.name, destination);
				if (file.id.kind == AssetKind::Material)
					documents.push_back(file.id); // It has textures.
			};

		// Names in the code. A file too many does no harm.
		const std::string code = ReadSourceCode(codeFolder);
		for (const auto& [id, file] : known)
		{
			if (file.isEngine && file.id.kind != AssetKind::Level && file.id.kind != AssetKind::Prefab &&
				code.find(id.name.substr(id.name.find_last_of('/') + 1)) != std::string::npos)
				useEngineFile(file);
		}

		std::set<AssetId> missing;
		const auto use = [&](const AssetId& asset, const std::string& user)
			{
				if (asset.name.empty() || asset.name[0] == '@')
					return;
				const AssetId id{ asset.kind, Assets::NormalizeName(asset.kind, asset.name) };
				if (const auto it = known.find(id); it != known.end())
				{
					if (it->second.isEngine)
						useEngineFile(it->second);
				}
				else if (missing.insert(id).second)
					package.warnings.push_back(user + " uses the " + Utils::ToLower(Assets::GetInfo(asset.kind).name) + " '" + asset.name + "', which does not exist.");
			};
		for (size_t i = 0; i < documents.size(); ++i)
		{
			const AssetId document = documents[i];
			const std::string label = Assets::GetInfo(document.kind).folder + document.name;
			std::string error;
			nlohmann::json json = LevelSerializer::ReadJsonFile(Assets::FindFile(document), error);
			if (!error.empty())
			{
				package.warnings.push_back("'" + label + "' could not be read: " + error);
				continue;
			}
			AssetReferences::Visit(json, document.kind, [&](const AssetId& asset, const std::string& where) -> std::optional<std::string>
				{
					use(asset, "'" + label + "' (" + where + ")");
					return std::nullopt;
				});
		}
		use({ AssetKind::Texture, project.icon }, "The project's icon");
		use({ AssetKind::Level, project.startLevel }, "The project");
		return package;
	}

	bool GamePackage::Copy(const std::string& folder, const std::function<bool()>& isCancelled, std::string* pError) const
	{
		for (const File& file : files)
		{
			if (isCancelled && isCancelled())
			{
				if (pError)
					*pError = "Cancelled.";
				return false;
			}
			const std::filesystem::path target = std::filesystem::path(folder) / file.destination;
			std::error_code ec;
			std::filesystem::create_directories(target.parent_path(), ec);
			std::filesystem::copy_file(file.source, target, std::filesystem::copy_options::overwrite_existing, ec);
			if (!ec) // A file from version control or a zip can be read only, and then the next build could not replace it.
				std::filesystem::permissions(target, std::filesystem::perms::owner_write, std::filesystem::perm_options::add, ec);
			if (ec)
			{
				if (pError)
					*pError = "Could not copy '" + file.source + "' (error " + std::to_string(ec.value()) + ").";
				return false;
			}
		}
		return true;
	}
}
