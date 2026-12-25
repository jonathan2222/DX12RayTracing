#pragma once

#include <nlohmann/json_fwd.hpp>

#include <string>

namespace RS
{
	struct ComponentInfo;
	struct Project;
}

namespace RSE
{
	// What Project Settings changes in the project file (Project/Project.h), in the form that field widgets and JSON use.
	struct ProjectSettings
	{
		std::string	name;
		std::string	company;
		std::string	icon;
		std::string	startLevel;
		int			width = 0;
		int			height = 0;
		bool		fullscreen = false;
		bool		borderless = false;
		bool		vsync = false;
		int			maxRenderHeight = 0;

		bool operator==(const ProjectSettings&) const = default;

		static ProjectSettings Of(const RS::Project& project);
		void WriteTo(RS::Project& project) const;

		static const RS::ComponentInfo& GetInfo();
		nlohmann::json ToJson() const;
		// Sets the settings that are in 'json'. Throws std::runtime_error, and changes nothing, if one does not exist or fit.
		void Read(const nlohmann::json& json);
	};
}
