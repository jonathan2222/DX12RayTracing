#include "PreCompiled.h"
#include "Project/BuildTools.h"

#include "Core/Process.h"

#include <nlohmann/json.hpp>

#include <filesystem>

namespace RS
{
	std::optional<BuildTools::VisualStudio> BuildTools::ParseVisualStudio(const std::string& text)
	{
		const nlohmann::json document = nlohmann::json::parse(text, nullptr, false);
		if (!document.is_array() || document.empty() || !document[0].is_object())
			return std::nullopt;
		const nlohmann::json& found = document[0];
		VisualStudio result;
		const auto read = [&](const char* key) { return found.contains(key) && found[key].is_string() ? found[key].get<std::string>() : std::string(); };
		result.name = read("displayName");
		result.version = std::atoi(read("installationVersion").c_str());
		const std::string folder = Utils::ReplaceAll(read("installationPath"), "\\", "/");
		if (folder.empty() || result.version == 0)
			return std::nullopt;
		result.msBuild = folder + "/MSBuild/Current/Bin/MSBuild.exe";
		return result;
	}

	std::optional<BuildTools::VisualStudio> BuildTools::FindVisualStudio(std::string* pError)
	{
		// The installer of Visual Studio always puts it here.
		wchar_t programFiles[MAX_PATH] = {};
		GetEnvironmentVariableW(L"ProgramFiles(x86)", programFiles, MAX_PATH);
		const std::string vswhere = Utils::ReplaceAll(Utils::ToString(programFiles), "\\", "/") + "/Microsoft Visual Studio/Installer/vswhere.exe";
		std::error_code ec;
		std::optional<VisualStudio> result;
		if (std::filesystem::exists(vswhere, ec))
		{
			std::string output;
			Process::Run({ vswhere, { "-latest", "-products", "*", "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-format", "json", "-utf8" }, "", 60.f },
				[&](const std::string& line) { output += line + '\n'; });
			result = ParseVisualStudio(output);
		}
		if (result && std::filesystem::exists(result->msBuild, ec))
			return result;
		if (pError)
			*pError = "There is no Visual Studio with C++ on this PC, which compiles the game. Install Visual Studio 2022 or later (Community is free) "
				"with the workload \"Desktop development with C++\" from https://visualstudio.microsoft.com, and try again.";
		return std::nullopt;
	}

	std::string BuildTools::GetPremakeAction(const VisualStudio& visualStudio)
	{
		switch (visualStudio.version)
		{
		case 16: return "vs2019";
		case 17: return "vs2022";
		case 18: return "vs2026";
		default: return visualStudio.version > 18 ? "vs2026" : "";
		}
	}
}
