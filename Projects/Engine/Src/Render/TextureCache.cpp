#include "PreCompiled.h"
#include "Render/TextureCache.h"

#include "Core/CorePlatform.h"

#include <filesystem>

namespace RS
{
	const RHI::Ref<RHI::Texture>& TextureCache::Get(const std::string& name)
	{
		if (!name.empty() && name[0] == '@')
		{
			auto it = m_Named.find(name);
			return it != m_Named.end() ? it->second : GetMissing();
		}

		auto it = m_Files.find(name);
		if (it != m_Files.end())
			return it->second;

		RHI::Ref<RHI::Texture> pTexture;
		// The application's assets first, then the engine's.
		const bool inProject = std::filesystem::exists(Engine::GetDataFilePath(false) + RS_TEXTURE_PATH + name);
		const bool inEngine = !inProject && std::filesystem::exists(Engine::GetDataFilePath(true) + RS_TEXTURE_PATH + name);
		std::unique_ptr<CorePlatform::Image> pImage;
		if (inProject || inEngine)
			pImage = CorePlatform::LoadImageData(name, Format::RGBA8_UNORM, CorePlatform::ImageFlag::NONE, inEngine);
		if (pImage && pImage->pData)
			pTexture = RHI::GetDevice()->CreateTexture2D(name, pImage->width, pImage->height, pImage->format, pImage->pData);
		if (!pTexture)
		{
			RS_LOG_WARNING("Could not load the texture '{}'. It is drawn magenta.", name);
			pTexture = GetMissing();
		}
		return m_Files[name] = std::move(pTexture);
	}

	void TextureCache::SetNamed(const std::string& name, const RHI::Ref<RHI::Texture>& pTexture)
	{
		RS_ASSERT(!name.empty() && name[0] == '@', "TextureCache::SetNamed: names of application textures start with '@' ('{}').", name);
		if (pTexture)
			m_Named[name] = pTexture;
		else
			m_Named.erase(name);
	}

	const RHI::Ref<RHI::Texture>& TextureCache::GetWhite()
	{
		if (!m_pWhite)
		{
			const uint32 white = 0xFFFFFFFF;
			m_pWhite = RHI::GetDevice()->CreateTexture2D("White", 1, 1, Format::RGBA8_UNORM, &white);
		}
		return m_pWhite;
	}

	const RHI::Ref<RHI::Texture>& TextureCache::GetMissing()
	{
		if (!m_pMissing)
		{
			const uint32 magenta = 0xFFFF00FF;
			m_pMissing = RHI::GetDevice()->CreateTexture2D("Missing Texture", 1, 1, Format::RGBA8_UNORM, &magenta);
		}
		return m_pMissing;
	}

	void TextureCache::Clear()
	{
		m_Files.clear();
		m_Named.clear();
		m_pWhite.reset();
		m_pMissing.reset();
	}
}
