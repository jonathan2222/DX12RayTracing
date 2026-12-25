#include "PreCompiled.h"
#include "Project/Project.h"

#include "Core/CorePlatform.h"
#include "Core/Engine.h"
#include "Core/LaunchArguments.h"
#include "Project/GameModule.h"
#include "Scene/LevelSerializer.h"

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

		bool ReadBool(const json& document, const char* key, bool fallback)
		{
			const auto it = document.find(key);
			if (it == document.end())
				return fallback;
			if (!it->is_boolean())
				throw std::runtime_error(std::string("\"") + key + "\" must be true or false.");
			return it->get<bool>();
		}

		uint32 ReadSize(const json& document, const char* key, uint32 fallback)
		{
			const auto it = document.find(key);
			if (it == document.end())
				return fallback;
			if (!it->is_number_integer() || it->get<int64>() < Project::Window::MinSize || it->get<int64>() > Project::Window::MaxSize)
				throw std::runtime_error(std::string("\"") + key + "\" must be a number from " + std::to_string(Project::Window::MinSize) + " to " +
					std::to_string(Project::Window::MaxSize) + ".");
			return it->get<uint32>();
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
			project.company = ReadString(document, "company", "");
			project.icon = ReadString(document, "icon", "");
			if (const auto it = document.find("window"); it != document.end())
			{
				if (!it->is_object())
					throw std::runtime_error("\"window\" must be an object.");
				Window& window = project.window;
				window.width = ReadSize(*it, "width", window.width);
				window.height = ReadSize(*it, "height", window.height);
				window.fullscreen = ReadBool(*it, "fullscreen", window.fullscreen);
				window.borderless = ReadBool(*it, "borderless", window.borderless);
				window.vsync = ReadBool(*it, "vsync", window.vsync);
				if (it->value("maxRenderHeight", nlohmann::json(0)) != 0)
					window.maxRenderHeight = ReadSize(*it, "maxRenderHeight", 0);
			}
			return project;
		}
		catch (const std::exception& e)
		{
			if (pError)
				*pError = "Could not open the project '" + path + "': " + e.what();
			return std::nullopt;
		}
	}

	bool Project::Save(std::string* pError) const
	{
		const auto fail = [&](const std::string& reason)
			{
				if (pError)
					*pError = "Could not save the project '" + filePath + "': " + reason;
				return false;
			};
		using ordered_json = nlohmann::ordered_json; // Keeps the order of the file.
		ordered_json document;
		{
			std::ifstream file(filePath, std::ios::binary);
			if (!file)
				return fail("The file could not be opened.");
			document = ordered_json::parse(file, nullptr, false, true);
		}
		if (!document.is_object())
			return fail("The file is not valid JSON.");

		document["name"] = name;
		// Those that are empty and were not in the file stay out of it.
		const auto setText = [&](const char* key, const std::string& value)
			{
				if (!value.empty() || document.contains(key))
					document[key] = value;
			};
		setText("startLevel", startLevel);
		setText("company", company);
		setText("icon", icon);
		if (window != Window() || document.contains("window"))
		{
			ordered_json& target = document["window"];
			if (!target.is_object())
				target = ordered_json::object();
			target["width"] = window.width;
			target["height"] = window.height;
			target["fullscreen"] = window.fullscreen;
			target["borderless"] = window.borderless;
			target["vsync"] = window.vsync;
			if (window.maxRenderHeight != 0 || target.contains("maxRenderHeight"))
				target["maxRenderHeight"] = window.maxRenderHeight;
		}
		std::string error;
		return LevelSerializer::WriteTextFile(document.dump(1, '\t') + '\n', filePath, &error) || fail(error);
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

		ReportStartError(error);
		return false;
	}

	void Project::ReportStartError(const std::string& error)
	{
		RS_LOG_ERROR("{}", error);
		RS_LOG_FLUSH();
		CorePlatform::ShowErrorBox("Could not start", error);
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

	void Project::SetActiveIcon(const std::string& icon)
	{
		if (s_ActiveProject)
			s_ActiveProject->icon = icon;
	}

	bool Project::ChangeActive(const Project& changed, std::string* pError)
	{
		RS_ASSERT(s_ActiveProject && changed.filePath == s_ActiveProject->filePath);
		if (!changed.Save(pError))
			return false;
		s_ActiveProject = changed;
		return true;
	}
}
