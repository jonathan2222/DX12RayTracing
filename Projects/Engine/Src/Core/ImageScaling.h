#pragma once

#include <vector>

namespace RS
{
	// The RGBA picture in another size, each pixel the mean of what is below it, so small ones are smooth. It keeps its
	// proportions: what it does not fill is transparent.
	std::vector<uint8> ScaleImage(const uint8* pPixels, uint32 width, uint32 height, uint32 newWidth, uint32 newHeight);
}
