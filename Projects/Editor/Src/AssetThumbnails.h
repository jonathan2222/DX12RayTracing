#pragma once

#include "Assets/AssetLibrary.h"
#include "Scene/Level.h"
#include "Scene/SceneRenderer.h"

#include <map>
#include <memory>
#include <vector>

namespace RSE
{
	/*
		Small pictures of assets, made when they are asked for and kept in memory. Textures are scaled down on a worker
		thread. Meshes, materials, prefabs, levels and fonts are drawn, a few at a time. Sounds have none.
	*/
	class AssetThumbnails
	{
	public:
		static constexpr uint32 Size = 160;		// The longer side, in pixels.

		void Release();

		// Null until it is made, and if there is none. Ask every frame that it is shown: only those are made.
		RS::RHI::Ref<RS::RHI::Texture> Get(const RS::AssetId& asset);

		// The asset changed: its picture is made again, and those of what may use it. The old ones are shown until then.
		void Invalidate(const RS::AssetId& asset);
		void Clear();

		// Once per frame, after everything asked.
		void Render(RS::RenderGraph& graph);

	private:
		struct Image
		{
			std::vector<uint8>		pixels;		// RGBA. Empty if the file cannot be read.
			uint32					width = 0;
			uint32					height = 0;
			RS::JobSystem::Counter	counter;
		};
		struct Entry
		{
			RS::RHI::Ref<RS::RHI::Texture> pTexture;
			bool					isStale = true;
			std::shared_ptr<Image>	pImage;			// Being loaded.
			bool					isDrawing = false;
			uint64					lastAsked = 0;	// Frame.
		};
		struct Drawing
		{
			RS::AssetId				asset;
			std::unique_ptr<RS::Level> pLevel;
			RS::SceneTarget			target;
			int						framesLeft = 0;
		};

		void StartImage(const RS::AssetId& asset, Entry& entry);
		bool StartDrawing(const RS::AssetId& asset);

		std::map<RS::AssetId, Entry> m_Entries;
		std::vector<Drawing>	m_Drawings;
		RS::SceneRenderer		m_SceneRenderer;	// Of its own: the editor's keeps what it knows about the open level.
		bool					m_IsInitialized = false;
		uint64					m_Frame = 1;
	};
}
