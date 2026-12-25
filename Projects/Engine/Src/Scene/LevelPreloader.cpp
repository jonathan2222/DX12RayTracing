#include "PreCompiled.h"
#include "Scene/LevelPreloader.h"

#include "Assets/AssetReferences.h"
#include "Audio/AudioSystem.h"
#include "Physics/ColliderGeometry.h"
#include "Profiler/Profiler.h"
#include "Render/Material.h"
#include "Render/Renderer.h"
#include "Scene/Level.h"
#include "Scene/LevelSerializer.h"
#include "Scene/Prefab.h"

#include <nlohmann/json.hpp>

#include <algorithm>

namespace RS
{
	void LevelPreloader::Start(const std::string& path, const std::vector<std::string>& files)
	{
		Cancel();
		RS_PROFILE_SCOPE_G("Assets", "Preload Level", 0);
		LevelLoadResult result = LevelSerializer::LoadFromFile(path);
		if (!result)
		{
			RS_LOG_WARNING("Cannot preload the level '{}': {}", path, result.error);
			return;
		}
		m_Path = path;
		std::vector<std::string> prefabs;
		Collect(*result.pLevel, prefabs);
		for (const std::string& file : files)
		{
			const std::optional<AssetKind> kind = Assets::GetKindOfFile(file);
			if (kind == AssetKind::Prefab)
				prefabs.push_back(file);
			else if (kind == AssetKind::Material)
				AddMaterial(file);
			else if (kind == AssetKind::Mesh)
				Add(*kind, file).isDrawn = true;
			else if (kind == AssetKind::Texture || kind == AssetKind::Sound)
				Add(*kind, file);
			else
				RS_LOG_WARNING("Cannot preload '{}': only meshes, textures, sounds, materials and prefabs.", file);
		}
		// Prefabs that the level can spawn, and those that they can.
		for (size_t i = 0; i < prefabs.size(); ++i)
		{
			const std::string prefab = prefabs[i];
			if (std::find(prefabs.begin(), prefabs.begin() + i, prefab) != prefabs.begin() + i)
				continue;
			if (LevelLoadResult loaded = Prefabs::LoadFile(Prefabs::ResolvePath(prefab)))
				Collect(*loaded.pLevel, prefabs);
		}

		for (File& file : m_Found)
		{
			if (file.kind == AssetKind::Sound)
				AudioSystem::Get()->Preload(file.name); // Has a thread of its own.
			else if (!IsLoaded(file))
				m_Waiting.push_back(std::move(file));
		}
		m_Found.clear();
		m_Left = m_Waiting.size();
		const size_t threadCount = std::min<size_t>(m_Left, std::clamp(std::thread::hardware_concurrency() / 4, 1u, 3u));
		for (size_t i = 0; i < threadCount; ++i)
			m_Threads.emplace_back([this]() { Run(); });
	}

	void LevelPreloader::Update()
	{
		if (m_Left == 0)
			return;
		File file;
		{
			std::scoped_lock lock(m_Mutex);
			if (m_Read.empty())
				return;
			file = std::move(m_Read.front());
			m_Read.pop_front();
		}
		Install(file);
		if (--m_Left == 0)
		{
			Cancel(); // The threads have nothing left to do.
			RS_LOG_INFO("Preloaded the level '{}'.", m_Path);
		}
	}

	void LevelPreloader::Finish()
	{
		while (m_Left > 0)
		{
			{
				std::unique_lock lock(m_Mutex);
				m_IsRead.wait(lock, [this]() { return !m_Read.empty(); });
			}
			Update();
		}
	}

	void LevelPreloader::Cancel()
	{
		{
			std::scoped_lock lock(m_Mutex);
			m_Waiting.clear();
		}
		for (std::thread& thread : m_Threads)
			thread.join();
		m_Threads.clear();
		m_Read.clear();
		m_Left = 0;
	}

	LevelPreloader::File& LevelPreloader::Add(AssetKind kind, const std::string& name, bool withMips)
	{
		const auto it = std::find_if(m_Found.begin(), m_Found.end(), [&](const File& file) { return file.kind == kind && file.name == name && file.withMips == withMips; });
		return it != m_Found.end() ? *it : m_Found.emplace_back(File{ .kind = kind, .name = name, .withMips = withMips });
	}

	void LevelPreloader::AddMaterial(const std::string& name)
	{
		const std::shared_ptr<const Material> pMaterial = Materials::Get(name);
		for (const std::string& texture : { pMaterial->baseColorTexture, pMaterial->metallicRoughnessTexture, pMaterial->normalTexture, pMaterial->emissiveTexture })
		{
			if (!texture.empty())
				Add(AssetKind::Texture, texture, true);
		}
	}

	void LevelPreloader::Collect(Level& level, std::vector<std::string>& prefabs)
	{
		// First what is used in a way of its own.
		std::vector<std::string> surfaces;
		level.GetRegistry().Each<MeshComponent>([&](ECS::Entity, MeshComponent& mesh)
			{
				if (!mesh.mesh.empty())
					Add(AssetKind::Mesh, mesh.mesh).isDrawn = true;
				if (!mesh.texture.empty())
				{
					Add(AssetKind::Texture, mesh.texture, true);
					surfaces.push_back(mesh.texture);
				}
			});
		level.GetRegistry().Each<ColliderComponent>([&](ECS::Entity entity, ColliderComponent& collider)
			{
				const std::string name = ColliderMeshes::GetName(level.GetRegistry(), entity, collider);
				if (!name.empty() && (collider.shape == ColliderShape::Mesh || collider.shape == ColliderShape::ConvexHull))
					Add(AssetKind::Mesh, name).isCollider = true;
			});
		nlohmann::json document = LevelSerializer::ToJson(level);
		AssetReferences::Visit(document, AssetKind::Level, [&](const AssetId& asset, const std::string&) -> std::optional<std::string>
			{
				if (asset.kind == AssetKind::Prefab)
					prefabs.push_back(asset.name);
				else if (asset.kind == AssetKind::Material)
					AddMaterial(asset.name);
				else if (asset.kind == AssetKind::Mesh || asset.kind == AssetKind::Sound)
					Add(asset.kind, asset.name);
				else if (asset.kind == AssetKind::Texture && std::find(surfaces.begin(), surfaces.end(), asset.name) == surfaces.end())
					Add(asset.kind, asset.name);
				return std::nullopt;
			});
	}

	void LevelPreloader::Run()
	{
		RS_PROFILE_THREAD("Preload");
		SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
		while (true)
		{
			File file;
			{
				std::scoped_lock lock(m_Mutex);
				if (m_Waiting.empty())
					return;
				file = std::move(m_Waiting.front());
				m_Waiting.pop_front();
			}
			Read(file);
			{
				std::scoped_lock lock(m_Mutex);
				m_Read.push_back(std::move(file));
			}
			m_IsRead.notify_one();
		}
	}

	bool LevelPreloader::IsLoaded(const File& file)
	{
		Renderer& renderer = *Renderer::Get();
		if (file.kind == AssetKind::Texture)
			return !renderer.IsInitialized() || renderer.GetTextures().IsLoaded(file.name, file.withMips);
		if (file.isCollider && !ColliderMeshes::IsLoaded(file.name))
			return false;
		// Its animations came with the mesh. Without a renderer there is no mesh, but they play all the same.
		if (file.isDrawn && renderer.IsInitialized())
			return renderer.GetMeshes().IsLoaded(file.name);
		return (file.isCollider && !file.isDrawn) || Animations::IsLoaded(file.name);
	}

	void LevelPreloader::Read(File& file)
	{
		if (file.name.empty() || file.name[0] == '@')
			return; // Made in code.
		if (file.kind == AssetKind::Texture)
		{
			file.pTexture = TextureCache::Read(file.name, file.withMips);
			return;
		}
		const std::optional<bool> isInternal = MeshAsset::FindFile(file.name);
		if (!isInternal)
			return;
		if (file.isDrawn || file.isCollider)
			file.pMesh = MeshAsset::Load(file.name);
		// One that no mesh or collider names has animations.
		if (!file.pMesh || file.pMesh->IsSkinned())
			file.pAnimations = Animations::Read(file.name);
	}

	void LevelPreloader::Install(File& file)
	{
		RS_PROFILE_SCOPE_G("Assets", "Install Preloaded", 0);
		// What could not be read is tried again, and logged, when it is used.
		if (file.pAnimations)
			Animations::Add(file.name, file.pAnimations);
		if (file.pMesh && file.isCollider)
			ColliderMeshes::Add(file.name, file.pMesh);
		if (!Renderer::Get()->IsInitialized())
			return;
		if (file.pMesh && file.isDrawn)
			Renderer::Get()->GetMeshes().Add(file.name, file.pMesh);
		if (file.pTexture)
			Renderer::Get()->GetTextures().Add(*file.pTexture);
	}
}
