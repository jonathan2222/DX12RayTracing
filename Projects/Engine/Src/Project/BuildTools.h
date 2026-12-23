#pragma once

#include <optional>
#include <string>

namespace RS
{
	// The programs that compile a game.
	namespace BuildTools
	{
		struct VisualStudio
		{
			std::string	name;			// "Visual Studio Community 2026".
			std::string	msBuild;		// Its path.
			int			version = 0;	// 18 is 2026.
		};
		// The newest one that can compile C++. Without one 'pError' says what to install.
		std::optional<VisualStudio> FindVisualStudio(std::string* pError = nullptr);
		// Reads what vswhere writes.
		std::optional<VisualStudio> ParseVisualStudio(const std::string& json);
		// What premake calls it ("vs2026"). Empty if it is too old.
		std::string GetPremakeAction(const VisualStudio& visualStudio);
	}
}
