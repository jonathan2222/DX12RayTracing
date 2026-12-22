#include "PreCompiled.h"
#include "Project/Project.h"

#include "Core/Engine.h"
#include "Core/LaunchArguments.h"
#include "Project/GameModule.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace RS
{
	namespace
	{
		using json = nlohmann::json;

		std::optional<Project> s_ActiveProject;

		std::string ReadString(const json& document, const char* key, const std::string& fallback)
		{
			const auto it = document.find(key);
			if (it == document.end())
				return fallback;
			if (!it->is_string())
				throw std::runtime_error(std::string("\"") + key + "\" must be a string.");
			return it->get<std::string>();
		}

		std::string ToFolder(const std::filesystem::path& path)
		{
			std::string folder = path.lexically_normal().generic_string();
			if (!folder.ends_with('/'))
				folder += '/';
			return folder;
		}
	}

	std::optional<Project> Project::Load(const std::string& path, std::string* pError)
	{
		try
		{
			const std::filesystem::path filePath = std::filesystem::absolute(path).lexically_normal();
			if (!std::filesystem::is_regular_file(filePath))
				throw std::runtime_error("The file does not exist.");
			std::ifstream file(filePath, std::ios::binary);
			if (!file)
				throw std::runtime_error("The file could not be opened.");

			const json document = json::parse(file, nullptr, false, true); // No exceptions; comments allowed.
			if (document.is_discarded())
				throw std::runtime_error("The file is not valid JSON.");
			if (!document.is_object() || ReadString(document, "format", "") != FormatName)
				throw std::runtime_error(std::string("The file is not a project: \"format\" is not \"") + FormatName + "\".");
			if (!document.contains("version") || !document["version"].is_number_integer())
				throw std::runtime_error("The project has no \"version\".");
			const int version = document["version"].get<int>();
			if (version > FormatVersion)
				throw std::runtime_error("The project is version " + std::to_string(version) + "; this build reads up to version " +
					std::to_string(FormatVersion) + ".");

			Project project;
			project.name = ReadString(document, "name", filePath.stem().string());
			project.module = ReadString(document, "module", "");
			project.filePath = filePath.generic_string();
			project.rootFolder = ToFolder(filePath.parent_path());
			project.assetFolder = ToFolder(filePath.parent_path() / ReadString(document, "assets", "Assets"));
			project.startLevel = ReadString(document, "startLevel", "");
			return project;
		}
		catch (const std::exception& e)
		{
			if (pError)
				*pError = "Could not open the project '" + path + "': " + e.what();
			return std::nullopt;
		}
	}

	bool Project::CheckModule(const GameModule* pModule, std::string* pError) const
	{
		const std::string linkedModule = pModule ? pModule->GetName() : "";
		if (module.empty() || module == linkedModule)
			return true;
		if (pError)
			*pError = "The project '" + name + "' needs the module '" + module + "', but this program has " +
				(linkedModule.empty() ? "no module" : "the module '" + linkedModule + "'") + ". Open it with a program built for that module.";
		return false;
	}

	bool Project::OpenAtStartup(const std::string& defaultPath, const GameModule* pModule)
	{
		std::string path = defaultPath;
		std::string error;
		if (LaunchArguments::Contains(LaunchParams::project))
		{
			const std::vector<std::string> args = LaunchArguments::GetArgs(LaunchParams::project);
			path = args.empty() ? "" : args[0];
			if (path.empty())
				error = "-project needs a project file.";
		}
		if (error.empty())
		{
			if (path.empty())
				return true;
			const std::optional<Project> project = Load(path, &error);
			if (project && project->CheckModule(pModule, &error))
			{
				project->Apply();
				return true;
			}
		}

		RS_LOG_ERROR("{}", error);
		RS_LOG_FLUSH();
		// There is no window yet. Automated runs must not wait for someone to click.
		if (!LaunchArguments::Contains(LaunchParams::quitAfterFrames))
			MessageBoxA(nullptr, error.c_str(), "Could not start", MB_OK | MB_ICONERROR);
		return false;
	}

	void Project::Apply() const
	{
		s_ActiveProject = *this;
		Engine::SetDataFilePath(assetFolder);
		Engine::SetTempFilePath(rootFolder + "Debug/Tmp/");
	}

	const Project* Project::GetActive()
	{
		return s_ActiveProject ? &*s_ActiveProject : nullptr;
	}

	void Project::SetActiveStartLevel(const std::string& startLevel)
	{
		if (s_ActiveProject)
			s_ActiveProject->startLevel = startLevel;
	}
}
