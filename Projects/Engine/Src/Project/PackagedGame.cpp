#include "PreCompiled.h"
#include "Project/PackagedGame.h"

#include "Core/CorePlatform.h"
#include "Project/Project.h"

#include <algorithm>
#include <filesystem>

namespace RS
{
	std::string PackagedGame::MakeFileName(const std::string& name)
	{
		std::string result;
		for (const char c : name)
		{
			if ((uint8)c >= 32 && std::string_view("<>:\"/\\|?*").find(c) == std::string_view::npos)
				result += c;
		}
		// Windows drops these at the end, and spaces in front are only confusing.
		while (!result.empty() && (result.back() == ' ' || result.back() == '.'))
			result.pop_back();
		result.erase(0, result.find_first_not_of(' '));

		// Names of devices, also with an extension.
		static const char* s_Reserved[] = { "con", "prn", "aux", "nul", "com1", "com2", "com3", "com4", "com5", "com6", "com7", "com8", "com9",
			"lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9" };
		const std::string stem = Utils::ToLower(result.substr(0, result.find('.')));
		if (std::find(std::begin(s_Reserved), std::end(s_Reserved), stem) != std::end(s_Reserved))
			result = "_" + result;
		return result.empty() ? "Game" : result;
	}

	std::string PackagedGame::GetUserFolder(const Project& project)
	{
		std::string root = CorePlatform::GetLocalAppDataFolder();
		if (root.empty())
			root = std::filesystem::temp_directory_path().generic_string();
		if (!root.ends_with('/'))
			root += '/';
		if (!project.company.empty())
			root += MakeFileName(project.company) + "/";
		return root + MakeFileName(project.name) + "/";
	}
}
