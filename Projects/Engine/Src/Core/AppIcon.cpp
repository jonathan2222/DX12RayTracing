#include "PreCompiled.h"
#include "Core/AppIcon.h"

#include "Assets/AssetLibrary.h"
#include "Core/CorePlatform.h"

#include <algorithm>
#include <cmath>
#include <filesystem>

namespace RS::AppIcon
{
	namespace
	{
		constexpr uint32 Sizes[] = { 16, 24, 32, 48, 64, 128, 256 };

		// The structures of an icon in an executable. The one in the .ico file is almost the same.
#pragma pack(push, 2)
		struct GroupEntry
		{
			uint8	width = 0;		// 0: 256.
			uint8	height = 0;
			uint8	colorCount = 0;
			uint8	reserved = 0;
			uint16	planes = 1;
			uint16	bitCount = 32;
			uint32	byteCount = 0;
			uint16	id = 0;
		};
		struct GroupHeader
		{
			uint16	reserved = 0;
			uint16	type = 1;		// An icon.
			uint16	count = 0;
		};
#pragma pack(pop)

		template<typename T>
		void Append(std::vector<uint8>& data, const T& value)
		{
			const uint8* pValue = reinterpret_cast<const uint8*>(&value);
			data.insert(data.end(), pValue, pValue + sizeof(T));
		}

		// A bitmap with 32 bits per pixel, from the bottom up, and an empty mask: the alpha is used instead.
		std::vector<uint8> MakeBitmap(const Image& image)
		{
			BITMAPINFOHEADER header = {};
			header.biSize = sizeof(header);
			header.biWidth = (LONG)image.size;
			header.biHeight = (LONG)image.size * 2; // With the mask.
			header.biPlanes = 1;
			header.biBitCount = 32;
			std::vector<uint8> data;
			Append(data, header);
			for (uint32 y = image.size; y-- > 0;)
			{
				for (uint32 x = 0; x < image.size; ++x)
				{
					const uint8* pPixel = &image.pixels[(size_t(y) * image.size + x) * 4];
					data.insert(data.end(), { pPixel[2], pPixel[1], pPixel[0], pPixel[3] });
				}
			}
			const size_t maskRow = (image.size + 31) / 32 * 4;
			data.resize(data.size() + maskRow * image.size, 0);
			return data;
		}
	}

	std::vector<Image> MakeImages(const uint8* pPixels, uint32 width, uint32 height)
	{
		std::vector<Image> images;
		if (!pPixels || width == 0 || height == 0)
			return images;
		for (const uint32 size : Sizes)
		{
			Image& image = images.emplace_back();
			image.size = size;
			image.pixels.resize(size_t(size) * size * 4, 0);
			// The picture's pixels in one of the icon's.
			const float scale = (float)std::max(width, height) / (float)size;
			const float left = ((float)width - scale * (float)size) * 0.5f;
			const float top = ((float)height - scale * (float)size) * 0.5f;
			for (uint32 y = 0; y < size; ++y)
			{
				for (uint32 x = 0; x < size; ++x)
				{
					// The mean of what is below the pixel. Colors count as much as they are visible.
					const float x0 = left + scale * (float)x, x1 = x0 + scale;
					const float y0 = top + scale * (float)y, y1 = y0 + scale;
					float sum[4] = {};
					for (int sy = std::max(0, (int)std::floor(y0)); sy < std::min((int)height, (int)std::ceil(y1)); ++sy)
					{
						const float coverY = std::min(y1, (float)sy + 1.f) - std::max(y0, (float)sy);
						for (int sx = std::max(0, (int)std::floor(x0)); sx < std::min((int)width, (int)std::ceil(x1)); ++sx)
						{
							const float cover = coverY * (std::min(x1, (float)sx + 1.f) - std::max(x0, (float)sx));
							if (cover <= 0.f)
								continue;
							const uint8* pSource = pPixels + (size_t(sy) * width + sx) * 4;
							const float alpha = cover * (float)pSource[3];
							for (int channel = 0; channel < 3; ++channel)
								sum[channel] += alpha * (float)pSource[channel];
							sum[3] += alpha;
						}
					}
					if (sum[3] <= 0.f)
						continue;
					uint8* pTarget = &image.pixels[(size_t(y) * size + x) * 4];
					for (int channel = 0; channel < 3; ++channel)
						pTarget[channel] = (uint8)std::clamp(sum[channel] / sum[3] + 0.5f, 0.f, 255.f);
					pTarget[3] = (uint8)std::clamp(sum[3] / (scale * scale) + 0.5f, 0.f, 255.f);
				}
			}
		}
		return images;
	}

	std::vector<Image> LoadImages(const std::string& texture)
	{
		const std::string path = Assets::FindFile({ AssetKind::Texture, texture });
		if (path.empty())
		{
			RS_LOG_ERROR("The icon '{}' does not exist.", texture);
			return {};
		}
		const bool isEngine = !std::filesystem::exists(Assets::GetFolder(AssetKind::Texture) + texture);
		const std::unique_ptr<CorePlatform::Image> pImage = CorePlatform::LoadImageData(texture, Format::RGBA8_UNORM, CorePlatform::ImageFlag::NONE, isEngine);
		return pImage ? MakeImages(pImage->pData, pImage->width, pImage->height) : std::vector<Image>();
	}

	bool SetOfExecutable(const std::string& executable, const std::vector<Image>& images, std::string* pError)
	{
		const auto fail = [&]()
			{
				if (pError)
					*pError = "Could not write the icon to '" + executable + "' (Windows error " + std::to_string(GetLastError()) + ").";
				return false;
			};
		const HANDLE update = BeginUpdateResourceW(Utils::ToWString(executable).c_str(), FALSE);
		if (!update)
			return fail();

		std::vector<uint8> group;
		Append(group, GroupHeader{ .count = (uint16)images.size() });
		bool isWritten = true;
		for (size_t i = 0; i < images.size(); ++i)
		{
			std::vector<uint8> bitmap = MakeBitmap(images[i]);
			GroupEntry entry;
			entry.width = entry.height = (uint8)images[i].size; // 256 becomes 0.
			entry.byteCount = (uint32)bitmap.size();
			entry.id = (uint16)(i + 1);
			Append(group, entry);
			isWritten &= UpdateResourceW(update, MAKEINTRESOURCEW(3), MAKEINTRESOURCEW(entry.id), 0, bitmap.data(), (DWORD)bitmap.size()) != FALSE; // 3: RT_ICON.
		}
		// The name that GLFW looks for, so the window has it too. 14: RT_GROUP_ICON.
		isWritten &= UpdateResourceW(update, MAKEINTRESOURCEW(14), L"GLFW_ICON", 0, group.data(), (DWORD)group.size()) != FALSE;
		if (!isWritten)
		{
			const bool result = fail();
			EndUpdateResourceW(update, TRUE);
			return result;
		}
		return EndUpdateResourceW(update, FALSE) || fail();
	}
}
