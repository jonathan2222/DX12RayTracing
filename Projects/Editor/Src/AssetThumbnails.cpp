#include "PreCompiled.h"
#include "AssetThumbnails.h"

#include "Editor.h"
#include "Core/CorePlatform.h"
#include "Profiler/Profiler.h"
#include "Render/MeshAsset.h"
#include "Physics/ColliderGeometry.h"
#include "Scene/LevelSerializer.h"
#include "Scene/Prefab.h"
#include "Scene/Systems.h"
#include "Scene/UI.h"
#include "Windows/EditorCamera.h"
#include "Windows/EntityBounds.h"

#include <algorithm>

using namespace RS;

namespace
{
	constexpr size_t s_MaxImages = 8;		// At the same time.
	constexpr size_t s_MaxDrawings = 4;
	constexpr size_t s_MaxEntries = 1000;	// Those that were not shown for a while are forgotten when there are more.
	// Meshes are uploaded in the frame after they were loaded.
	constexpr int s_DrawFrames = 4;
	const glm::vec3 s_ClearColor(0.17f, 0.17f, 0.19f);

	// Every pixel is the average of those it covers.
	std::vector<uint8> ScaleDown(const uint8* pPixels, uint32 width, uint32 height, uint32 newWidth, uint32 newHeight)
	{
		std::vector<uint8> result((size_t)newWidth * newHeight * 4);
		for (uint32 y = 0; y < newHeight; ++y)
		{
			const uint32 y0 = (uint32)((uint64)y * height / newHeight);
			const uint32 y1 = std::max((uint32)((uint64)(y + 1) * height / newHeight), y0 + 1);
			for (uint32 x = 0; x < newWidth; ++x)
			{
				const uint32 x0 = (uint32)((uint64)x * width / newWidth);
				const uint32 x1 = std::max((uint32)((uint64)(x + 1) * width / newWidth), x0 + 1);
				uint64 sum[4] = {};
				for (uint32 sy = y0; sy < y1; ++sy)
				{
					for (uint32 sx = x0; sx < x1; ++sx)
					{
						const uint8* pPixel = pPixels + ((size_t)sy * width + sx) * 4;
						for (int channel = 0; channel < 3; ++channel)
							sum[channel] += (uint64)pPixel[channel] * pPixel[3]; // The color of what is transparent does not count.
						sum[3] += pPixel[3];
					}
				}
				uint8* pResult = &result[((size_t)y * newWidth + x) * 4];
				for (int channel = 0; channel < 3; ++channel)
					pResult[channel] = sum[3] > 0 ? (uint8)(sum[channel] / sum[3]) : 0;
				pResult[3] = (uint8)(sum[3] / ((uint64)(x1 - x0) * (y1 - y0)));
			}
		}
		return result;
	}

	void AddSun(Level& level, LayerId layer)
	{
		const ECS::Entity sun = level.CreateEntity("Sun", layer);
		LightComponent& light = level.GetRegistry().Add<LightComponent>(sun);
		light.type = LightType::Directional;
		light.castShadows = false;
		level.GetRegistry().Get<TransformComponent>(sun).rotation = glm::vec3(-40.f, 35.f, 0.f);
	}

	bool IsUsedByOthers(AssetKind kind)
	{
		return kind == AssetKind::Texture || kind == AssetKind::Mesh || kind == AssetKind::Material || kind == AssetKind::Prefab || kind == AssetKind::Font;
	}
}

void RSE::AssetThumbnails::Release()
{
	Clear();
	if (m_IsInitialized)
		m_SceneRenderer.Release();
	m_IsInitialized = false;
}

void RSE::AssetThumbnails::Clear()
{
	m_Drawings.clear();
	m_Entries.clear(); // A job that still loads an image keeps it alive.
}

RHI::Ref<RHI::Texture> RSE::AssetThumbnails::Get(const AssetId& asset)
{
	if (asset.kind == AssetKind::Sound || asset.name.empty())
		return nullptr;
	Entry& entry = m_Entries[asset];
	entry.lastAsked = m_Frame;
	return entry.pTexture;
}

void RSE::AssetThumbnails::Invalidate(const AssetId& asset)
{
	for (auto& [id, entry] : m_Entries)
	{
		const bool mayUseIt = IsUsedByOthers(asset.kind) && (id.kind == AssetKind::Material || id.kind == AssetKind::Prefab || id.kind == AssetKind::Level);
		if (id == asset || mayUseIt)
			entry.isStale = true;
	}
}

void RSE::AssetThumbnails::StartImage(const AssetId& asset, Entry& entry)
{
	entry.pImage = std::make_shared<Image>();
	const std::string path = Assets::FindFile(asset);
	const bool isEngine = !path.starts_with(Assets::GetFolder(asset.kind, false));
	JobSystem::Get()->Submit([pImage = entry.pImage, name = asset.name, path, isEngine]()
		{
			RS_PROFILE_SCOPE_G("Assets", "Thumbnail", 0);
			if (path.empty())
				return;
			const std::unique_ptr<CorePlatform::Image> pFile = CorePlatform::LoadImageData(name, Format::RGBA8_UNORM, CorePlatform::ImageFlag::NONE, isEngine);
			if (!pFile || !pFile->pData || pFile->width == 0 || pFile->height == 0)
				return;
			const float scale = std::min((float)Size / (float)std::max(pFile->width, pFile->height), 1.f);
			pImage->width = std::max((uint32)((float)pFile->width * scale), 1u);
			pImage->height = std::max((uint32)((float)pFile->height * scale), 1u);
			pImage->pixels = ScaleDown(pFile->pData, pFile->width, pFile->height, pImage->width, pImage->height);
		}, entry.pImage->counter);
}

bool RSE::AssetThumbnails::StartDrawing(const AssetId& asset)
{
	RS_PROFILE_SCOPE_G("Assets", "Prepare Thumbnail", 0);
	const std::string path = Assets::FindFile(asset);
	if (path.empty() && asset.name[0] != '@')
		return false;

	Drawing drawing;
	drawing.asset = asset;
	bool hasCamera = false;
	if (asset.kind == AssetKind::Level)
	{
		drawing.pLevel = LevelSerializer::LoadFromFile(path).pLevel;
		if (!drawing.pLevel)
			return false;
	}
	else
	{
		drawing.pLevel = std::make_unique<Level>("Thumbnail");
		Level& level = *drawing.pLevel;
		const LayerId layer = level.CreateLayer("Default");
		ECS::Registry& registry = level.GetRegistry();
		if (asset.kind == AssetKind::Prefab)
		{
			const std::shared_ptr<const Prefab> pPrefab = Prefabs::Get(asset.name);
			if (pPrefab->isMissing)
				return false;
			level.GetSettings().dimension = pPrefab->pLevel->GetSettings().dimension;
			Prefabs::Instantiate(level, asset.name, layer, ECS::NullEntity, glm::vec3(0.f));
		}
		else
		{
			const ECS::Entity entity = level.CreateEntity("Asset", layer);
			if (asset.kind == AssetKind::Font)
			{
				level.GetSettings().dimension = LevelDimension::TwoD;
				TextComponent& text = registry.Add<TextComponent>(entity);
				text.text = "Aa";
				text.font = asset.name;
			}
			else
			{
				const bool isMaterial = asset.kind == AssetKind::Material;
				MeshComponent mesh;
				mesh.mesh = isMaterial ? "@Sphere" : asset.name;
				if (isMaterial)
					mesh.materials = { asset.name };
				else
				{
					// As large as the camera likes it: files can be in any unit.
					const std::shared_ptr<const MeshAsset> pMesh = ColliderMeshes::Get(asset.name);
					if (!pMesh)
						return false;
					mesh.color = glm::vec4(0.8f, 0.8f, 0.8f, 1.f);
				}
				const std::shared_ptr<const MeshAsset> pMesh = ColliderMeshes::Get(mesh.mesh);
				const glm::vec3 extent = pMesh->boundsMax - pMesh->boundsMin;
				registry.Get<TransformComponent>(entity).scale = glm::vec3(100.f / std::max({ extent.x, extent.y, extent.z, 1e-6f }));
				registry.Add<MeshComponent>(entity) = mesh;
			}
		}
		if (!level.GetSettings().Is2D() && registry.GetEntitiesWith<LightComponent>().empty())
			AddSun(level, layer);
	}

	Level& level = *drawing.pLevel;
	Bounds bounds;
	for (const Layer& layer : level.GetLayers())
	{
		for (ECS::Entity root : layer.roots)
		{
			TransformSystem::UpdateSubtree(level.GetRegistry(), root);
			if (layer.visible && !level.GetRegistry().Has<LightComponent>(root))
				AddEntityBounds(level, root, bounds, true);
		}
	}

	// A level is seen as the player sees it, and UI in a picture.
	const bool isUI = asset.kind != AssetKind::Level && !bounds.IsValid() && !level.GetRegistry().GetEntitiesWith<UIElementComponent>().empty();
	const bool isWide = asset.kind == AssetKind::Level || isUI;
	const uint32 height = isWide ? Size * 9 / 16 : Size;
	const float aspect = (float)Size / (float)height;
	SceneTarget& target = drawing.target;
	target.name = "Thumbnail";
	if (asset.kind == AssetKind::Level)
	{
		if (const ECS::Entity camera = FindActiveCamera(level))
			target.view = MakeCameraView(level, camera, aspect);
		hasCamera = target.view.has_value();
	}
	if (isWide)
		target.ui = UIView{ UI::GetReferencePicture(aspect) };
	if (!hasCamera)
	{
		EditorCamera camera;
		camera.SetViewportSize((float)Size, (float)height);
		if (!level.GetSettings().Is2D())
		{
			camera.SetMode(EditorCamera::Mode::View3D);
			camera.SetDefaultAngle();
		}
		if (bounds.IsValid())
			camera.FitBox(bounds.min, bounds.max, 0.85f, 100.f);
		target.view = camera.GetSceneView(s_ClearColor);
	}

	RHI::Device* pDevice = RHI::GetDevice();
	const glm::vec3 clear = target.view->clearColor;
	target.pColor = pDevice->CreateTexture(RHI::TextureDesc::RenderTarget("Thumbnail", Size, height, Editor::SceneColorFormat,
		RHI::ClearValue::Color(clear.r, clear.g, clear.b, 1.f)));
	target.pDepth = pDevice->CreateTexture(RHI::TextureDesc::DepthStencil("Thumbnail Depth", Size, height, Editor::SceneDepthFormat, 0.f));
	if (!target.pColor || !target.pDepth)
		return false;
	drawing.framesLeft = s_DrawFrames;
	m_Drawings.push_back(std::move(drawing));
	return true;
}

void RSE::AssetThumbnails::Render(RenderGraph& graph)
{
	size_t imageCount = 0;
	for (auto& [asset, entry] : m_Entries)
	{
		if (!entry.pImage)
			continue;
		if (!entry.pImage->counter.IsDone())
		{
			++imageCount;
			continue;
		}
		const std::shared_ptr<Image> pImage = std::move(entry.pImage);
		entry.pImage.reset();
		entry.pTexture = pImage->pixels.empty() ? nullptr : RHI::GetDevice()->CreateTexture2D("Thumbnail " + asset.name, pImage->width, pImage->height,
			Format::RGBA8_UNORM, pImage->pixels.data());
	}

	// One of those that are drawn starts per frame, since its files are read here.
	bool hasStarted = false;
	for (auto& [asset, entry] : m_Entries)
	{
		if (!entry.isStale || entry.lastAsked != m_Frame || entry.pImage || entry.isDrawing)
			continue;
		if (asset.kind == AssetKind::Texture)
		{
			if (imageCount >= s_MaxImages)
				continue;
			++imageCount;
			entry.isStale = false;
			StartImage(asset, entry);
		}
		else if (!hasStarted && m_Drawings.size() < s_MaxDrawings)
		{
			hasStarted = true;
			entry.isStale = false;
			entry.isDrawing = StartDrawing(asset);
			if (!entry.isDrawing)
				entry.pTexture.reset();
		}
	}

	if (!m_Drawings.empty() && !m_IsInitialized)
	{
		m_SceneRenderer.Init(Editor::SceneColorFormat, Editor::SceneDepthFormat);
		m_IsInitialized = true;
	}
	for (Drawing& drawing : m_Drawings)
	{
		m_SceneRenderer.Render(graph, drawing.pLevel.get(), { drawing.target });
		if (--drawing.framesLeft > 0)
			continue;
		Entry& entry = m_Entries[drawing.asset];
		entry.pTexture = drawing.target.pColor;
		entry.isDrawing = false;
	}
	std::erase_if(m_Drawings, [](const Drawing& drawing) { return drawing.framesLeft <= 0; });

	if (m_Entries.size() > s_MaxEntries)
		std::erase_if(m_Entries, [&](const auto& pair) { return pair.second.lastAsked + 600 < m_Frame && !pair.second.isDrawing; });
	++m_Frame;
}
