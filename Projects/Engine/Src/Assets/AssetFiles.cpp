#include "PreCompiled.h"
#include "Assets/AssetFiles.h"

#include "Audio/AudioSystem.h"
#include "Core/CorePlatform.h"
#include "Project/Project.h"
#include "Render/Renderer.h"
#include "Scene/LevelSerializer.h"
#include "Scene/SceneManager.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

#include <shellapi.h>

namespace RS
{
	using json = nlohmann::json;

	namespace
	{
		constexpr AssetKind DocumentKinds[] = { AssetKind::Level, AssetKind::Prefab, AssetKind::Material };

		bool Fail(std::string* pError, const std::string& message)
		{
			if (pError)
				*pError = message;
			return false;
		}

		// In UTF-8: Windows tells it in the code page of the system.
		std::string GetMessageOf(const std::error_code& error)
		{
			const std::string message = error.message();
			std::wstring wide(message.size(), L'\0'); // Never more characters than bytes.
			wide.resize(MultiByteToWideChar(CP_ACP, 0, message.data(), (int)message.size(), wide.data(), (int)wide.size()));
			return Utils::ToString(wide);
		}

		bool ReadText(const std::string& path, std::string& outText)
		{
			std::ifstream file(path, std::ios::binary);
			std::ostringstream text;
			text << file.rdbuf();
			outText = text.str();
			return file.is_open() && !file.bad();
		}

		bool WriteText(const std::string& path, const std::string& text)
		{
			std::ofstream file(path, std::ios::binary | std::ios::trunc);
			file << text;
			file.close();
			return !file.fail();
		}

		std::string ToSlashes(std::string path)
		{
			std::replace(path.begin(), path.end(), '\\', '/');
			return path;
		}

		// Without "." and "..", and with '/'. Empty, with an error, if it cannot be a path in an asset folder.
		std::string CleanName(const std::string& name, std::string* pError)
		{
			const std::filesystem::path path = std::filesystem::path(ToSlashes(name)).lexically_normal();
			std::string clean = path.generic_string();
			while (clean.ends_with('/'))
				clean.pop_back();
			bool isValid = !clean.empty() && clean != "." && clean[0] != '@' && !path.is_absolute() && !path.has_root_path() &&
				clean.find_first_of("<>:\"|?*") == std::string::npos;
			for (const std::filesystem::path& part : std::filesystem::path(clean))
			{
				const std::string text = part.string();
				isValid &= text != ".." && !text.ends_with('.') && !text.ends_with(' ') && !text.starts_with(' ');
				isValid &= std::none_of(text.begin(), text.end(), [](unsigned char c) { return c < 32; });
			}
			if (isValid)
				return clean;
			Fail(pError, "'" + name + "' cannot be the name of a file.");
			return {};
		}

		// The files of the application of this kind, by name.
		std::vector<std::string> ListNames(AssetKind kind, const std::string& subFolder = "")
		{
			std::vector<std::string> names;
			const std::filesystem::path root(Assets::GetFolder(kind));
			std::error_code error;
			for (auto it = std::filesystem::recursive_directory_iterator(root / subFolder, error); !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error))
			{
				std::error_code fileError;
				const std::string name = it->path().lexically_relative(root).generic_string();
				if (it->is_regular_file(fileError) && !Assets::GetExtension(kind, name).empty())
					names.push_back(name);
			}
			std::sort(names.begin(), names.end());
			return names;
		}

		std::string GetFileLabel(AssetKind kind, const std::string& name) { return Assets::GetInfo(kind).folder + name; }

		// Where the text of "startLevel" or "icon" is in a project file, without its quotes. It is changed as text, so comments stay.
		bool FindProjectText(const std::string& text, const std::string& name, size_t& outBegin, size_t& outEnd)
		{
			const size_t key = text.find("\"" + name + "\"");
			const size_t colon = key == std::string::npos ? key : text.find(':', key);
			const size_t open = colon == std::string::npos ? colon : text.find('"', colon);
			const size_t close = open == std::string::npos ? open : text.find('"', open + 1);
			outBegin = open + 1;
			outEnd = close;
			return close != std::string::npos;
		}

		// Files that are open cannot be moved or deleted.
		void CloseFiles()
		{
			Renderer::Get()->GetFonts().Clear();
			AudioSystem::Get()->StopPreview();
			AudioSystem::Get()->ReleaseUnusedFiles();
		}

		bool CheckCanChange(std::string* pError)
		{
			return !SceneManager::Get()->IsPlaying() || Fail(pError, "Stop the game to change assets.");
		}

		// The file or folder of the application. Fails if there is none.
		bool FindOwn(const AssetId& asset, std::string& outPath, bool& outIsFolder, std::string* pError)
		{
			outPath = Assets::GetFolder(asset.kind) + asset.name;
			std::error_code error;
			outIsFolder = std::filesystem::is_directory(outPath, error);
			if (outIsFolder || std::filesystem::is_regular_file(outPath, error))
				return true;
			const bool isEngine = std::filesystem::exists(Assets::GetFolder(asset.kind, true) + asset.name, error);
			return Fail(pError, "'" + asset.name + (isEngine ? "' belongs to the engine, so it cannot be changed here." : "' does not exist."));
		}

		// A file that a rename changes.
		struct Edit
		{
			std::string path;		// Before the move.
			std::string newPath;	// After it.
			std::string original;
			std::string text;
		};
	}

	std::vector<AssetUse> AssetFiles::FindUses(const AssetId& asset)
	{
		std::vector<AssetUse> uses;
		std::error_code ec;
		const std::string wanted = Assets::NormalizeName(asset.kind, asset.name);
		const bool isFolder = std::filesystem::is_directory(Assets::GetFolder(asset.kind) + asset.name, ec);
		const std::string prefix = Utils::ToLower(asset.name) + "/";
		const auto isWanted = [&](const AssetId& other)
			{
				if (other.kind != asset.kind)
					return false;
				const std::string name = Assets::NormalizeName(other.kind, other.name);
				return isFolder ? name.starts_with(prefix) : name == wanted;
			};
		const auto search = [&](json& document, AssetKind kind, const std::string& file)
			{
				AssetReferences::Visit(document, kind, [&](const AssetId& other, const std::string& where) -> std::optional<std::string>
					{
						if (isWanted(other))
							uses.push_back({ file, where });
						return std::nullopt;
					});
			};

		// The open level may have changes that are not in its file.
		SceneManager* pScenes = SceneManager::Get();
		std::string openPath;
		if (pScenes->GetActiveLevel() && !pScenes->IsPlaying())
		{
			openPath = pScenes->GetActiveLevelPath();
			json document = LevelSerializer::ToJson(*pScenes->GetActiveLevel());
			const std::optional<AssetKind> kind = Assets::GetKindOfFile(openPath);
			search(document, AssetKind::Level, openPath.empty() || !kind ? "The open level" : GetFileLabel(*kind, Assets::NormalizeName(*kind, openPath)));
		}
		for (AssetKind kind : DocumentKinds)
		{
			for (const std::string& name : ListNames(kind))
			{
				const std::string path = Assets::GetFolder(kind) + name;
				if (!openPath.empty() && std::filesystem::equivalent(path, openPath, ec))
				{
					// It was searched already. Now its name is known as it is written.
					for (AssetUse& use : uses)
					{
						if (Utils::ToLower(use.file) == Utils::ToLower(GetFileLabel(kind, name)))
							use.file = GetFileLabel(kind, name);
					}
					continue;
				}
				std::string error;
				json document = LevelSerializer::ReadJsonFile(path, error);
				if (error.empty())
					search(document, kind, GetFileLabel(kind, name));
			}
		}
		if (const Project* pProject = Project::GetActive())
		{
			const std::string file = std::filesystem::path(pProject->filePath).filename().string();
			if (!pProject->startLevel.empty() && isWanted({ AssetKind::Level, pProject->startLevel }))
				uses.push_back({ file, "startLevel" });
			if (!pProject->icon.empty() && isWanted({ AssetKind::Texture, pProject->icon }))
				uses.push_back({ file, "icon" });
		}
		return uses;
	}

	bool AssetFiles::Move(const AssetId& asset, const std::string& newName, std::string* pError, AssetRenames* pRenames)
	{
		std::string oldPath;
		bool isFolder = false;
		if (!CheckCanChange(pError) || !FindOwn(asset, oldPath, isFolder, pError))
			return false;
		std::string name = CleanName(newName, pError);
		if (name.empty())
			return false;
		if (!isFolder)
		{
			const std::string extension = Assets::GetExtension(asset.kind, asset.name);
			const std::string newExtension = Assets::GetExtension(asset.kind, name);
			if (newExtension.empty())
				name += extension;
			else if (Utils::ToLower(extension) != Utils::ToLower(newExtension))
				return Fail(pError, "The extension " + extension + " cannot change: it tells what is in the file.");
		}
		if (name == asset.name)
			return true;
		const std::string root = Assets::GetFolder(asset.kind);
		const std::string newPath = root + name;
		if (isFolder && Utils::ToLower(name + "/").starts_with(Utils::ToLower(asset.name + "/")) && name.size() > asset.name.size())
			return Fail(pError, "A folder cannot be moved into itself.");
		std::error_code ec;
		// Only upper and lower case can change: then it is the same file.
		if (std::filesystem::exists(newPath, ec) && !std::filesystem::equivalent(oldPath, newPath, ec))
			return Fail(pError, "There is already a '" + name + "'.");

		AssetRenames renames;
		if (isFolder)
		{
			for (const std::string& file : ListNames(asset.kind, asset.name))
				renames.Add(asset.kind, file, name + file.substr(asset.name.size()));
		}
		else
			renames.Add(asset.kind, asset.name, name);
		if (Assets::HasEngineFolder())
		{
			for (const auto& [from, to] : renames.GetAll())
			{
				if (std::filesystem::exists(Assets::GetFolder(to.kind, true) + to.name, ec))
					return Fail(pError, "The engine has a '" + to.name + "' already.");
			}
		}

		// Everything is read and prepared before something changes.
		std::vector<Edit> edits;
		for (AssetKind kind : DocumentKinds)
		{
			for (const std::string& file : ListNames(kind))
			{
				Edit edit;
				edit.path = Assets::GetFolder(kind) + file;
				edit.newPath = Assets::GetFolder(kind) + renames.Find(kind, file).value_or(file);
				if (!ReadText(edit.path, edit.original))
					return Fail(pError, "'" + GetFileLabel(kind, file) + "' could not be read, and it may use this.");
				json document = json::parse(edit.original, nullptr, false, true); // No exceptions; comments allowed.
				if (document.is_discarded())
				{
					// A broken file must not stop everything. But it must not lose what it uses.
					const std::string lower = Utils::ToLower(edit.original);
					for (const auto& [from, to] : renames.GetAll())
					{
						if (lower.find(Utils::ToLower(from.name)) != std::string::npos)
							return Fail(pError, "'" + GetFileLabel(kind, file) + "' uses this, but is not valid JSON, so it cannot be updated.");
					}
					continue;
				}
				if (!AssetReferences::Rename(document, { kind, file }, renames))
					continue;
				edit.text = document.dump(1, '\t') + '\n'; // As LevelSerializer::WriteJsonFile.
				edits.push_back(std::move(edit));
			}
		}
		std::optional<std::string> startLevel;
		std::optional<std::string> icon;
		if (const Project* pProject = Project::GetActive())
		{
			// Never both: they are of different kinds.
			startLevel = renames.Find(AssetKind::Level, pProject->startLevel);
			icon = renames.Find(AssetKind::Texture, pProject->icon);
			size_t begin = 0, end = 0;
			if (startLevel || icon)
			{
				Edit edit{ pProject->filePath, pProject->filePath };
				if (!ReadText(edit.path, edit.original) || !FindProjectText(edit.original, startLevel ? "startLevel" : "icon", begin, end))
					return Fail(pError, "The project's file uses this, but could not be read.");
				edit.text = edit.original.substr(0, begin) + (startLevel ? *startLevel : *icon) + edit.original.substr(end);
				edits.push_back(std::move(edit));
			}
		}

		CloseFiles();
		const std::filesystem::path parent = std::filesystem::path(newPath).parent_path();
		std::filesystem::create_directories(parent, ec);
		std::filesystem::rename(oldPath, newPath, ec);
		if (ec)
			return Fail(pError, "'" + asset.name + "' could not be moved: " + GetMessageOf(ec));
		for (size_t i = 0; i < edits.size(); ++i)
		{
			if (WriteText(edits[i].newPath, edits[i].text))
				continue;
			for (size_t k = 0; k <= i; ++k)
			{
				std::string now;
				if ((!ReadText(edits[k].newPath, now) || now != edits[k].original) && !WriteText(edits[k].newPath, edits[k].original))
					RS_LOG_ERROR("'{}' could not be put back as it was.", edits[k].newPath);
			}
			std::filesystem::rename(newPath, oldPath, ec);
			if (ec)
				RS_LOG_ERROR("'{}' could not be moved back: {}", newPath, GetMessageOf(ec));
			return Fail(pError, "'" + edits[i].path + "' uses this, but could not be written. Nothing was changed.");
		}

		if (startLevel)
			Project::SetActiveStartLevel(*startLevel);
		if (icon)
			Project::SetActiveIcon(*icon);
		SceneManager::Get()->RenameAssets(renames);
		// What uses them has the new names now. A name may have been used before there was a file.
		for (const auto& [from, to] : renames.GetAll())
		{
			Assets::Reload(from);
			Assets::Reload(to);
		}
		for (const Edit& edit : edits)
		{
			const std::string folder = Assets::GetFolder(AssetKind::Material);
			if (edit.newPath.starts_with(folder))
				Assets::Reload({ AssetKind::Material, edit.newPath.substr(folder.size()) });
		}
		RS_LOG_INFO("Moved '{}' to '{}', and updated {} files that use it.", GetFileLabel(asset.kind, asset.name), GetFileLabel(asset.kind, name), edits.size());
		if (pRenames)
			*pRenames = std::move(renames);
		return true;
	}

	bool AssetFiles::Delete(const AssetId& asset, std::string* pError)
	{
		std::string path;
		bool isFolder = false;
		if (asset.name.empty())
			return Fail(pError, "The folders of the asset kinds cannot be deleted.");
		if (!CheckCanChange(pError) || !FindOwn(asset, path, isFolder, pError))
			return false;
		std::error_code ec;
		const std::filesystem::path absolute = std::filesystem::absolute(path, ec).lexically_normal();
		if (const std::string& open = SceneManager::Get()->GetActiveLevelPath(); !open.empty())
		{
			const std::string relative = std::filesystem::absolute(open, ec).lexically_normal().lexically_relative(absolute).generic_string();
			if (relative == "." || (isFolder && !relative.empty() && !relative.starts_with("..")))
				return Fail(pError, "'" + Assets::GetLabel({ asset.kind, open }) + "' is open. Open another level first.");
		}
		std::vector<AssetId> deleted;
		if (isFolder)
		{
			for (const std::string& name : ListNames(asset.kind, asset.name))
				deleted.push_back({ asset.kind, name });
		}
		else
			deleted.push_back(asset);

		CloseFiles();
		std::wstring from = std::filesystem::path(absolute).make_preferred().wstring();
		from.push_back(L'\0'); // It is a list, which ends with an empty text.
		SHFILEOPSTRUCTW operation = {};
		operation.wFunc = FO_DELETE;
		operation.pFrom = from.c_str();
		// Without FOF_WANTNUKEWARNING it would be gone for good, without a word, where there is no recycle bin.
		operation.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | FOF_WANTNUKEWARNING;
		const int result = SHFileOperationW(&operation);
		if (result != 0 || operation.fAnyOperationsAborted || std::filesystem::exists(path, ec))
			return Fail(pError, "'" + asset.name + "' could not be moved to the recycle bin. Another program may be using it.");
		for (const AssetId& id : deleted)
			Assets::Reload(id);
		RS_LOG_INFO("Moved '{}' to the recycle bin.", GetFileLabel(asset.kind, asset.name));
		return true;
	}

	bool AssetFiles::CreateFolder(AssetKind kind, const std::string& name, std::string* pError)
	{
		const std::string clean = CleanName(name, pError);
		if (clean.empty())
			return false;
		std::error_code ec;
		const std::string path = Assets::GetFolder(kind) + clean;
		if (std::filesystem::exists(path, ec))
			return Fail(pError, "There is already a '" + clean + "'.");
		std::filesystem::create_directories(path, ec);
		return !ec || Fail(pError, "The folder '" + clean + "' could not be made: " + GetMessageOf(ec));
	}

	std::string AssetFiles::CreateLevel(const std::string& name, LevelDimension dimension, std::string* pError)
	{
		std::string clean = CleanName(name, pError);
		if (clean.empty())
			return {};
		if (Assets::GetExtension(AssetKind::Level, clean).empty())
			clean += LevelSerializer::FileExtension;
		if (!Assets::FindFile({ AssetKind::Level, clean }).empty())
		{
			Fail(pError, "There is already a level '" + clean + "'.");
			return {};
		}
		Level level(LevelSerializer::GetLevelNameFromPath(clean));
		level.GetSettings().dimension = dimension;
		level.CreateLayer("Default");
		return LevelSerializer::SaveToFile(level, Assets::GetFolder(AssetKind::Level) + clean, pError) ? clean : std::string();
	}

	AssetFiles::ImportPlan AssetFiles::PlanImport(const std::vector<std::string>& paths, const AssetId& folder)
	{
		ImportPlan plan;
		const auto add = [&](const std::filesystem::path& path, const std::string& name)
			{
				const std::optional<AssetKind> kind = Assets::GetKindOfFile(name);
				if (!kind)
				{
					plan.unsupported.push_back(path.generic_string());
					return;
				}
				ImportItem item{ path.generic_string(), { *kind, *kind == folder.kind && !folder.name.empty() ? folder.name + "/" + name : name } };
				std::error_code error;
				item.exists = std::filesystem::exists(Assets::GetFolder(*kind) + item.asset.name, error);
				plan.items.push_back(std::move(item));
			};
		for (const std::string& text : paths)
		{
			std::error_code error;
			const std::filesystem::path path = std::filesystem::path(ToSlashes(text)).lexically_normal();
			if (!std::filesystem::is_directory(path, error))
			{
				add(path, path.filename().generic_string());
				continue;
			}
			const std::filesystem::path parent = (path.has_filename() ? path : path.parent_path()).parent_path();
			for (auto it = std::filesystem::recursive_directory_iterator(path, error); !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error))
			{
				std::error_code fileError;
				if (it->is_regular_file(fileError))
					add(it->path(), it->path().lexically_relative(parent).generic_string());
			}
		}
		return plan;
	}

	std::vector<AssetId> AssetFiles::Import(const ImportPlan& plan, ExistingFiles existing, std::vector<std::string>* pErrors)
	{
		std::vector<AssetId> imported;
		CloseFiles();
		for (const ImportItem& item : plan.items)
		{
			AssetId asset = item.asset;
			std::error_code error;
			std::string path = Assets::GetFolder(asset.kind) + asset.name;
			const bool isSame = std::filesystem::equivalent(item.source, path, error); // It is in the project already.
			if (std::filesystem::exists(path, error) && !isSame)
			{
				if (existing == ExistingFiles::Skip)
					continue;
				if (existing == ExistingFiles::KeepBoth)
				{
					asset.name = MakeFreeName(asset);
					path = Assets::GetFolder(asset.kind) + asset.name;
				}
			}
			error.clear();
			if (!isSame)
			{
				std::filesystem::create_directories(std::filesystem::path(path).parent_path(), error);
				std::filesystem::copy_file(item.source, path, std::filesystem::copy_options::overwrite_existing, error);
			}
			if (error)
			{
				const std::string message = "'" + item.source + "' could not be imported: " + GetMessageOf(error);
				RS_LOG_ERROR("{}", message);
				if (pErrors)
					pErrors->push_back(message);
				continue;
			}
			Assets::Reload(asset);
			imported.push_back(asset);
		}
		return imported;
	}

	std::string AssetFiles::MakeFreeName(const AssetId& asset)
	{
		const std::string extension = Assets::GetExtension(asset.kind, asset.name);
		const std::string base = asset.name.substr(0, asset.name.size() - extension.size());
		std::string name = asset.name;
		std::error_code error;
		for (int number = 2; std::filesystem::exists(Assets::GetFolder(asset.kind) + name, error) || !Assets::FindFile({ asset.kind, name }).empty(); ++number)
			name = base + " " + std::to_string(number) + extension;
		return name;
	}
}
