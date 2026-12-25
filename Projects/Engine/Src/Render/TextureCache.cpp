#include "PreCompiled.h"
#include "Render/TextureCache.h"

#include "Core/CorePlatform.h"

#include <filesystem>

namespace RS
{
	namespace
	{
		// Every level down to 1x1 after the first, each the average of the one before.
		void AddMips(std::vector<std::vector<uint8>>& levels, uint32 width, uint32 height)
		{
			for (uint32 w = width, h = height; w > 1 || h > 1;)
			{
				const uint8* pSource = levels.back().data();
				const uint32 mipWidth = std::max(w / 2, 1u);
				const uint32 mipHeight = std::max(h / 2, 1u);
				std::vector<uint8> mip((size_t)mipWidth * mipHeight * 4);
				for (uint32 y = 0; y < mipHeight; ++y)
				{
					for (uint32 x = 0; x < mipWidth; ++x)
					{
						const size_t x0 = std::min(x * 2, w - 1), x1 = std::min(x * 2 + 1, w - 1);
						const size_t y0 = std::min(y * 2, h - 1), y1 = std::min(y * 2 + 1, h - 1);
						for (size_t channel = 0; channel < 4; ++channel)
						{
							const uint32 sum = pSource[(y0 * w + x0) * 4 + channel] + pSource[(y0 * w + x1) * 4 + channel] +
								pSource[(y1 * w + x0) * 4 + channel] + pSource[(y1 * w + x1) * 4 + channel];
							mip[((size_t)y * mipWidth + x) * 4 + channel] = (uint8)((sum + 2) / 4);
						}
					}
				}
				levels.push_back(std::move(mip));
				w = mipWidth;
				h = mipHeight;
			}
		}

		RHI::Ref<RHI::Texture> CreateTexture(const TextureFile& file)
		{
			std::vector<RHI::TextureData> data;
			for (size_t level = 0; level < file.levels.size(); ++level)
				data.push_back({ file.levels[level].data(), GetFormatRowPitch(file.desc.format, std::max(file.desc.width >> level, 1u)) });
			return RHI::GetDevice()->CreateTexture(file.desc, data.data(), (uint32)data.size());
		}
	}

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
		return m_Files[name] = Load(name, false);
	}

	const RHI::Ref<RHI::Texture>& TextureCache::GetWithMips(const std::string& name)
	{
		if (!name.empty() && name[0] == '@')
			return Get(name);
		auto it = m_FilesWithMips.find(name);
		if (it != m_FilesWithMips.end())
			return it->second;
		return m_FilesWithMips[name] = Load(name, true);
	}

	std::shared_ptr<TextureFile> TextureCache::Read(const std::string& name, bool withMips)
	{
		// The application's assets first, then the engine's.
		const bool inProject = std::filesystem::exists(Engine::GetDataFilePath(false) + RS_TEXTURE_PATH + name);
		const bool inEngine = !inProject && std::filesystem::exists(Engine::GetDataFilePath(true) + RS_TEXTURE_PATH + name);
		std::unique_ptr<CorePlatform::Image> pImage;
		if (inProject || inEngine)
			pImage = CorePlatform::LoadImageData(name, Format::RGBA8_UNORM, CorePlatform::ImageFlag::NONE, inEngine);
		if (!pImage || !pImage->pData)
			return nullptr;
		auto pFile = std::make_shared<TextureFile>();
		pFile->name = name;
		pFile->withMips = withMips;
		pFile->levels.emplace_back(pImage->pData, pImage->pData + GetFormatRowPitch(pImage->format, pImage->width) * pImage->height);
		if (withMips && pImage->format == Format::RGBA8_UNORM)
			AddMips(pFile->levels, pImage->width, pImage->height);
		pFile->desc = RHI::TextureDesc::Texture2D(withMips ? name + " (Mips)" : name, pImage->width, pImage->height, pImage->format,
			RHI::TextureUsage::ShaderResource, (uint32)pFile->levels.size());
		return pFile;
	}

	void TextureCache::Add(const TextureFile& file)
	{
		if (IsLoaded(file.name, file.withMips))
			return;
		if (RHI::Ref<RHI::Texture> pTexture = CreateTexture(file))
			(file.withMips ? m_FilesWithMips : m_Files)[file.name] = std::move(pTexture);
	}

	RHI::Ref<RHI::Texture> TextureCache::Load(const std::string& name, bool withMips)
	{
		const std::shared_ptr<TextureFile> pFile = Read(name, withMips);
		RHI::Ref<RHI::Texture> pTexture = pFile ? CreateTexture(*pFile) : nullptr;
		if (!pTexture)
		{
			RS_LOG_WARNING("Could not load the texture '{}'. It is drawn magenta.", name);
			pTexture = GetMissing();
		}
		return pTexture;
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

	void TextureCache::Reload(const std::string& name)
	{
		m_Files.erase(name);
		m_FilesWithMips.erase(name);
	}

	void TextureCache::Clear()
	{
		m_Files.clear();
		m_FilesWithMips.clear();
		m_Named.clear();
		m_pWhite.reset();
		m_pMissing.reset();
	}
}
