#pragma once

#include "Render/AnimationClip.h"
#include "Render/MeshAsset.h"
#include "Render/TextureCache.h"
#include "Scene/ComponentReflection.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace RS
{
	class Level;

	/*
		Reads the files of a level before it is opened, while another one is played: SceneManager::PreloadLevel. Afterwards
		opening it finds its meshes, animations, textures, materials and sounds in the caches they are always taken from
		(MeshRegistry, TextureCache, ...), so nothing else has to know about it.

		Threads of its own read the files, not the jobs: whoever waits for a job helps with other ones, and a frame would
		wait for a big texture. The game thread puts what is ready in the caches, one file per frame.
	*/
	class LevelPreloader
	{
	public:
		~LevelPreloader() { Cancel(); }

		// 'path' is a level's file. 'files' are more, that no component names. Drops what an earlier call has not read yet.
		void Start(const std::string& path, const std::vector<std::string>& files);
		// Once per frame.
		void Update();
		// Waits for everything.
		void Finish();
		// Drops what is not read yet.
		void Cancel();

		bool IsBusy() const { return m_Left > 0; }
		const std::string& GetPath() const { return m_Path; }

	private:
		struct File
		{
			AssetKind	kind = AssetKind::Mesh;
			std::string	name;
			bool		isDrawn = false;		// Mesh: by a mesh component.
			bool		isCollider = false;
			bool		withMips = false;		// Texture.

			std::shared_ptr<MeshAsset>			pMesh;
			std::shared_ptr<const AnimationSet>	pAnimations;
			std::shared_ptr<TextureFile>		pTexture;
		};

		void Collect(Level& level, std::vector<std::string>& prefabs);
		File& Add(AssetKind kind, const std::string& name, bool withMips = false);
		void AddMaterial(const std::string& name);
		void Run();
		static void Read(File& file);
		static void Install(File& file);
		static bool IsLoaded(const File& file);

		std::string m_Path;
		std::vector<std::thread> m_Threads;
		size_t m_Left = 0;				// Not in the caches yet. Game thread.
		std::vector<File> m_Found;		// While the files are collected.

		std::mutex m_Mutex;
		std::condition_variable m_IsRead;
		std::deque<File> m_Waiting;
		std::deque<File> m_Read;
	};
}
