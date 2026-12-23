#include "PreCompiled.h"
#include "Assets/AssetLibrary.h"

#include "Audio/AudioSystem.h"
#include "Core/Engine.h"
#include "Physics/ColliderGeometry.h"
#include "Profiler/Profiler.h"
#include "Render/AnimationClip.h"
#include "Render/Material.h"
#include "Render/Renderer.h"
#include "Scene/LevelSerializer.h"
#include "Scene/Prefab.h"

#include <algorithm>
#include <filesystem>
#include <set>

namespace RS
{
	const std::vector<AssetKindInfo>& Assets::GetKinds()
	{
		static const std::vector<AssetKindInfo> s_Kinds = {
			{ AssetKind::Level,		"Level",	"Levels/",			{ LevelSerializer::FileExtension } },
			{ AssetKind::Prefab,	"Prefab",	"Prefabs/",			{ Prefabs::FileExtension } },
			{ AssetKind::Material,	"Material",	Materials::Folder,	{ Materials::FileExtension } },
			{ AssetKind::Mesh,		"Mesh",		RS_MODEL_PATH,		{ ".fbx" } },
			{ AssetKind::Texture,	"Texture",	RS_TEXTURE_PATH,	{ ".png", ".jpg", ".jpeg", ".tga", ".bmp" } },
			{ AssetKind::Sound,		"Sound",	RS_AUDIO_PATH,		{ ".mp3", ".wav", ".flac" } },
			{ AssetKind::Font,		"Font",		RS_FONT_PATH,		{ ".ttf", ".otf" } },
		};
		return s_Kinds;
	}

	const AssetKindInfo& Assets::GetInfo(AssetKind kind)
	{
		for (const AssetKindInfo& info : GetKinds())
		{
			if (info.kind == kind)
				return info;
		}
		RS_ASSERT(false, "Assets: the asset kind {} is not in GetKinds.", (int)kind);
		return GetKinds().front();
	}

	std::optional<AssetKind> Assets::FindKind(const std::string& kindName)
	{
		for (const AssetKindInfo& info : GetKinds())
		{
			if (kindName == info.name)
				return info.kind;
		}
		return std::nullopt;
	}

	std::string Assets::GetExtension(AssetKind kind, const std::string& name)
	{
		const std::string lower = Utils::ToLower(name);
		for (const std::string& extension : GetInfo(kind).extensions)
		{
			if (lower.ends_with(extension))
				return name.substr(name.size() - extension.size());
		}
		return {};
	}

	std::optional<AssetKind> Assets::GetKindOfFile(const std::string& path)
	{
		for (const AssetKindInfo& info : GetKinds())
		{
			if (!GetExtension(info.kind, path).empty())
				return info.kind;
		}
		return std::nullopt;
	}

	std::string Assets::GetLabel(const AssetId& asset)
	{
		const std::string fileName = asset.name.substr(asset.name.find_last_of('/') + 1);
		return fileName.substr(0, fileName.size() - GetExtension(asset.kind, fileName).size());
	}

	std::string Assets::GetFolder(AssetKind kind, bool isEngine)
	{
		return Engine::GetDataFilePath(isEngine) + GetInfo(kind).folder;
	}

	bool Assets::HasEngineFolder()
	{
		std::error_code error;
		return !std::filesystem::equivalent(Engine::GetDataFilePath(false), Engine::GetDataFilePath(true), error);
	}

	std::string Assets::FindFile(const AssetId& asset)
	{
		if (asset.name.empty())
			return {};
		for (bool isEngine : { false, true })
		{
			std::error_code error;
			const std::string path = GetFolder(asset.kind, isEngine) + asset.name;
			if (std::filesystem::is_regular_file(path, error))
				return path;
		}
		return {};
	}

	std::string Assets::NormalizeName(AssetKind kind, const std::string& name)
	{
		if (name.empty() || name[0] == '@')
			return name;
		if (kind != AssetKind::Level && kind != AssetKind::Prefab)
		{
			std::string normalized = name;
			std::replace(normalized.begin(), normalized.end(), '\\', '/');
			return Utils::ToLower(std::filesystem::path(normalized).lexically_normal().generic_string());
		}
		std::error_code error;
		const std::string resolved = LevelSerializer::ResolvePath(name, GetFolder(kind), GetInfo(kind).extensions.front());
		const std::filesystem::path path = std::filesystem::absolute(resolved, error).lexically_normal();
		const std::filesystem::path folder = std::filesystem::absolute(GetFolder(kind), error).lexically_normal();
		const std::string relative = path.lexically_relative(folder).generic_string();
		return Utils::ToLower(relative.empty() || relative.starts_with("..") ? path.generic_string() : relative);
	}

	void Assets::Reload(const AssetId& asset)
	{
		switch (asset.kind)
		{
		case AssetKind::Texture:
			Renderer::Get()->GetTextures().Reload(asset.name);
			break;
		case AssetKind::Mesh:
			Renderer::Get()->GetMeshes().Reload(asset.name);
			ColliderMeshes::Reload(asset.name);
			Animations::Reload(asset.name);
			break;
		case AssetKind::Font:
			Renderer::Get()->GetFonts().Clear(); // One texture has the letters of all fonts.
			break;
		case AssetKind::Material:
			Materials::Reload(asset.name);
			break;
		case AssetKind::Sound:
			AudioSystem::Get()->ReleaseUnusedFiles();
			break;
		case AssetKind::Prefab:
		case AssetKind::Level:
			break;
		}
	}

	namespace
	{
		struct ScanFolder
		{
			AssetKind	kind;
			std::string	path;
			bool		isEngine;
		};

		std::vector<ScanFolder> GetScanFolders()
		{
			std::vector<ScanFolder> folders;
			const bool hasEngineFolder = Assets::HasEngineFolder();
			for (const AssetKindInfo& info : Assets::GetKinds())
			{
				folders.push_back({ info.kind, Assets::GetFolder(info.kind, false), false });
				if (hasEngineFolder)
					folders.push_back({ info.kind, Assets::GetFolder(info.kind, true), true });
			}
			return folders;
		}

		AssetList ScanFiles(const std::vector<ScanFolder>& scanFolders)
		{
			RS_PROFILE_SCOPE_G("Assets", "Scan", 0);
			AssetList list;
			std::set<AssetId> names; // Normalized, of the application's files: those come first.
			for (const ScanFolder& scan : scanFolders)
			{
				const std::filesystem::path root(scan.path);
				std::error_code error;
				for (auto it = std::filesystem::recursive_directory_iterator(root, std::filesystem::directory_options::skip_permission_denied, error);
					!error && it != std::filesystem::recursive_directory_iterator(); it.increment(error))
				{
					std::error_code fileError;
					const std::string name = it->path().lexically_relative(root).generic_string();
					if (it->is_directory(fileError))
					{
						list.folders.push_back({ { scan.kind, name }, scan.isEngine });
						continue;
					}
					if (Assets::GetExtension(scan.kind, name).empty() || !it->is_regular_file(fileError))
						continue;
					if (!names.insert({ scan.kind, Utils::ToLower(name) }).second)
						continue;
					AssetFile file{ { scan.kind, name }, scan.isEngine };
					file.size = it->file_size(fileError);
					file.time = it->last_write_time(fileError).time_since_epoch().count();
					list.files.push_back(std::move(file));
				}
			}
			const auto isBefore = [](const auto& a, const auto& b) { return std::tie(a.id.kind, a.isEngine, a.id.name) < std::tie(b.id.kind, b.isEngine, b.id.name); };
			std::sort(list.files.begin(), list.files.end(), isBefore);
			std::sort(list.folders.begin(), list.folders.end(), isBefore);
			return list;
		}
	}

	AssetList AssetList::Scan()
	{
		return ScanFiles(GetScanFolders());
	}

	AssetLibrary::~AssetLibrary()
	{
		Release();
	}

	void AssetLibrary::Release()
	{
		if (m_pScan)
			JobSystem::Get()->Wait(m_pScan->counter);
		m_pScan.reset();
	}

	void AssetLibrary::Update()
	{
		if (m_pScan)
		{
			if (!m_pScan->counter.IsDone())
				return;
			Apply(std::move(m_pScan->list));
			m_pScan.reset();
		}
		const auto now = std::chrono::steady_clock::now();
		if (now < m_NextScan)
			return;
		m_NextScan = now + std::chrono::milliseconds((int64)(ScanInterval * 1000.f));
		m_pScan = std::make_shared<Scan>();
		JobSystem::Get()->Submit([pScan = m_pScan, folders = GetScanFolders()]() { pScan->list = ScanFiles(folders); }, m_pScan->counter);
	}

	void AssetLibrary::Refresh()
	{
		// One that is running may have looked before what the caller did.
		Release();
		AssetList list = AssetList::Scan();
		if (m_HasScanned)
			SetList(std::move(list));
		else
			Apply(std::move(list));
	}

	void AssetLibrary::SetList(AssetList list)
	{
		if (list == m_List)
			return;
		m_List = std::move(list);
		++m_Version;
	}

	void AssetLibrary::Apply(AssetList list)
	{
		SetList(std::move(list));
		std::map<AssetId, Stamp> seen;
		for (const AssetFile& file : m_List.files)
			seen[file.id] = { file.size, file.time };
		if (!m_HasScanned)
		{
			m_HasScanned = true;
			m_Known = std::move(seen);
			return;
		}

		std::map<AssetId, Stamp> different;
		for (const auto& [id, stamp] : seen)
		{
			const auto it = m_Known.find(id);
			if (it == m_Known.end() || it->second != stamp)
				different[id] = stamp;
		}
		for (const auto& [id, stamp] : m_Known)
		{
			if (!seen.contains(id))
				different[id] = {};
		}

		for (auto it = different.begin(); it != different.end();)
		{
			const auto& [id, stamp] = *it;
			const auto pending = m_Pending.find(id);
			if (pending == m_Pending.end() || pending->second != stamp)
			{
				++it;
				continue;
			}
			const bool isRemoved = stamp == Stamp{};
			m_Changes.push_back({ id, isRemoved ? Change::Type::Removed : m_Known.contains(id) ? Change::Type::Changed : Change::Type::Added });
			if (isRemoved)
				m_Known.erase(id);
			else
				m_Known[id] = stamp;
			it = different.erase(it);
		}
		m_Pending = std::move(different);
	}
}
