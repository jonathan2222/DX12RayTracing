#include "PreCompiled.h"
#include "Project/Project.h"

#include "Core/Engine.h"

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
}
