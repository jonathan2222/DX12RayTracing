#include "PreCompiled.h"
#include "Core/ImageScaling.h"

#include <algorithm>
#include <cmath>

std::vector<uint8> RS::ScaleImage(const uint8* pPixels, uint32 width, uint32 height, uint32 newWidth, uint32 newHeight)
{
	std::vector<uint8> pixels(size_t(newWidth) * newHeight * 4, 0);
	if (!pPixels || width == 0 || height == 0 || newWidth == 0 || newHeight == 0)
		return pixels;
	// The picture's pixels in one of the new ones.
	const float scale = std::max((float)width / (float)newWidth, (float)height / (float)newHeight);
	const float left = ((float)width - scale * (float)newWidth) * 0.5f;
	const float top = ((float)height - scale * (float)newHeight) * 0.5f;
	for (uint32 y = 0; y < newHeight; ++y)
	{
		for (uint32 x = 0; x < newWidth; ++x)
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
			uint8* pTarget = &pixels[(size_t(y) * newWidth + x) * 4];
			for (int channel = 0; channel < 3; ++channel)
				pTarget[channel] = (uint8)std::clamp(sum[channel] / sum[3] + 0.5f, 0.f, 255.f);
			pTarget[3] = (uint8)std::clamp(sum[3] / (scale * scale) + 0.5f, 0.f, 255.f);
		}
	}
	return pixels;
}
