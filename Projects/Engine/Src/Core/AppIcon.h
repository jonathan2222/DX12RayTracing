#pragma once

#include <string>
#include <vector>

namespace RS
{
	// The icon of a program, made from one picture.
	namespace AppIcon
	{
		struct Image
		{
			uint32				size = 0;	// Pixels, in both directions.
			std::vector<uint8>	pixels;		// RGBA, from the top left.
		};

		// The picture in the sizes that Windows uses. One that is not square gets transparent borders.
		std::vector<Image> MakeImages(const uint8* pPixels, uint32 width, uint32 height);
		// From a texture file of the project (or else the engine). Empty, and logged, if it cannot be read.
		std::vector<Image> LoadImages(const std::string& texture);

		// Gives an executable file these as its icon.
		bool SetOfExecutable(const std::string& executable, const std::vector<Image>& images, std::string* pError = nullptr);
	}
}
