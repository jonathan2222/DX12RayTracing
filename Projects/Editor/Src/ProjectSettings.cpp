#include "PreCompiled.h"
#include "ProjectSettings.h"

#include "Project/Project.h"
#include "Scene/ComponentReflection.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <stdexcept>

using namespace RS;

RSE::ProjectSettings RSE::ProjectSettings::Of(const Project& project)
{
	return { project.name, project.company, project.icon, project.startLevel, (int)project.window.width, (int)project.window.height,
		project.window.fullscreen, project.window.borderless, project.window.vsync, (int)project.window.maxRenderHeight };
}

void RSE::ProjectSettings::WriteTo(Project& project) const
{
	const auto size = [](int value) { return std::clamp((uint32)std::max(value, 0), Project::Window::MinSize, Project::Window::MaxSize); };
	project.name = name;
	project.company = company;
	project.icon = icon;
	project.startLevel = startLevel;
	project.window = { size(width), size(height), fullscreen, borderless, vsync, maxRenderHeight > 0 ? size(maxRenderHeight) : 0 };
}

const ComponentInfo& RSE::ProjectSettings::GetInfo()
{
	static const ComponentInfo s_Info = []()
		{
			constexpr float MinSize = (float)Project::Window::MinSize;
			constexpr float MaxSize = (float)Project::Window::MaxSize;
			ComponentInfo info;
			info.name = "Project Settings";
			ComponentReflection::Builder<ProjectSettings>(info)
				.Field("Name", &ProjectSettings::name).Tooltip("What players see: of the window, the program and its folder.")
				.Field("Company", &ProjectSettings::company)
					.Tooltip("Who makes the game. The player's settings are in a folder with this name and the game's.\nChanging one of them after the game is released loses them.")
				.Asset("Icon", &ProjectSettings::icon, AssetKind::Texture).Tooltip("Of the window and the program. Best a square picture of 256 x 256 or more.")
				.Asset("Start Level", &ProjectSettings::startLevel, AssetKind::Level).Tooltip("The first level of the game.")
				.Group("Window")
				.Field("Width", &ProjectSettings::width).Range(MinSize, MaxSize).Tooltip("In pixels, when the game is not in full screen.")
				.Field("Height", &ProjectSettings::height).Range(MinSize, MaxSize)
				.Field("Full Screen", &ProjectSettings::fullscreen).Tooltip("The game starts in full screen. The player can change it with F11.")
				.Field("Borderless", &ProjectSettings::borderless).Tooltip("Full screen is a window that covers the screen: switching to other programs is faster.")
				.Field("V-Sync", &ProjectSettings::vsync).Tooltip("Show a new picture only when the screen is ready for it. Without it the picture can tear.")
				.Field("Max Render Height", &ProjectSettings::maxRenderHeight).Range(0.f, MaxSize)
					.Tooltip("The level is drawn with no more rows of pixels than this, and stretched to the window. The UI stays sharp.\nFor a game that costs too much in large windows. 0: always all.");
			return info;
		}();
	return s_Info;
}

nlohmann::json RSE::ProjectSettings::ToJson() const
{
	return ComponentReflection::ComponentToJson(GetInfo(), const_cast<ProjectSettings*>(this));
}

void RSE::ProjectSettings::Read(const nlohmann::json& json)
{
	ProjectSettings changed = *this;
	ComponentReflection::ComponentFromJson(GetInfo(), &changed, json);
	if (changed.name.empty())
		throw std::runtime_error("The project needs a name.");
	*this = changed;
}
