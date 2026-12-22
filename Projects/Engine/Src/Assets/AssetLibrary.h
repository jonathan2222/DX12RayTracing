#pragma once

#include "Core/JobSystem.h"
#include "Scene/ComponentReflection.h"

#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace RS
{
	/*
		The files that components name. An asset is identified by its kind and its name: the path of its file in the folder
		of the kind, with '/', in the application's assets or else in the engine's. So Texture "Walls/Brick.png" is
		Assets/Textures/Walls/Brick.png.
	*/
	struct AssetKindInfo
	{
		AssetKind					kind;
		const char*					name;			// "Texture".
		const char*					folder;			// "Textures/", in the asset folder.
		std::vector<std::string>	extensions;		// Lower case, with the dot. No two kinds share one.
	};

	struct AssetId
	{
		AssetKind	kind = AssetKind::Texture;
		std::string	name;

		auto operator<=>(const AssetId&) const = default;
	};

	namespace Assets
	{
		const std::vector<AssetKindInfo>& GetKinds();
		const AssetKindInfo& GetInfo(AssetKind kind);
		std::optional<AssetKind> FindKind(const std::string& kindName);		// By AssetKindInfo::name.
		// By the extension. Nothing if it is no asset.
		std::optional<AssetKind> GetKindOfFile(const std::string& path);
		// The extension of the file, of those of its kind (".level.json"). Empty if it has another one.
		std::string GetExtension(AssetKind kind, const std::string& name);
		// The file's name without folder and extension, for the user.
		std::string GetLabel(const AssetId& asset);

		std::string GetFolder(AssetKind kind, bool isEngine = false);		// Ends with '/'.
		// Whether the application has asset folders of its own: tools without a project use the engine's.
		bool HasEngineFolder();
		// The path of its file, of the application or else of the engine. Empty if there is none.
		std::string FindFile(const AssetId& asset);

		// One form for all the ways to write a name, to compare them: Windows does not see upper and lower case, and levels and
		// prefabs can be named without extension or with their whole path.
		std::string NormalizeName(AssetKind kind, const std::string& name);

		// Forgets what was loaded from the file, so it is read again when it is used next. Not for levels, and prefabs also
		// need SceneManager::ReloadPrefabs.
		void Reload(const AssetId& asset);
	}

	struct AssetFile
	{
		AssetId		id;
		bool		isEngine = false;
		uint64		size = 0;
		int64		time = 0;		// When it was written. For comparing.

		bool operator==(const AssetFile&) const = default;
	};

	struct AssetFolder
	{
		AssetId		id;				// Its path in the folder of the kind, without '/' at the end.
		bool		isEngine = false;

		bool operator==(const AssetFolder&) const = default;
	};

	// Sorted by kind and name, the application's first.
	struct AssetList
	{
		std::vector<AssetFile>		files;		// Of the engine's only those that the application has no file for.
		std::vector<AssetFolder>	folders;	// Below those of the kinds.

		bool operator==(const AssetList&) const = default;
		static AssetList Scan();
	};

	/*
		The assets there are, kept up to date with the files on a worker thread, and what happened to them. Game thread only.

		A file counts as changed when two scans saw the same, so one that is still being written is not read.
	*/
	class AssetLibrary
	{
	public:
		static constexpr float ScanInterval = 0.5f;	// Seconds.

		struct Change
		{
			enum class Type { Added, Changed, Removed };
			AssetId	asset;
			Type	type = Type::Changed;

			bool operator==(const Change&) const = default;
		};

		~AssetLibrary();

		// Waits for a scan that runs. Call it before JobSystem goes away.
		void Release();

		// Once per frame.
		void Update();
		// Scans now, for the list. What changed is still reported later.
		void Refresh();

		const AssetList& GetList() const { return m_List; }
		// Changes with the list.
		uint64 GetVersion() const { return m_Version; }
		// What happened to files since the last call, also what the program itself did. Not what the first scan found.
		std::vector<Change> TakeChanges() { return std::exchange(m_Changes, {}); }

		// What Update does with a scan. For tests.
		void Apply(AssetList list);

	private:
		struct Stamp
		{
			uint64	size = 0;
			int64	time = 0;	// Both 0: there is no file.

			bool operator==(const Stamp&) const = default;
		};
		struct Scan
		{
			AssetList			list;
			JobSystem::Counter	counter;
		};

		void SetList(AssetList list);

		AssetList					m_List;
		uint64						m_Version = 0;
		bool						m_HasScanned = false;
		std::map<AssetId, Stamp>	m_Known;	// What was reported.
		std::map<AssetId, Stamp>	m_Pending;	// What the last scan saw that is not.
		std::vector<Change>			m_Changes;
		std::shared_ptr<Scan>		m_pScan;	// The one that runs.
		std::chrono::steady_clock::time_point m_NextScan;
	};
}
