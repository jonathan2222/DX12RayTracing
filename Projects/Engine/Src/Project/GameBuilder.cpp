#include "PreCompiled.h"
#include "Project/GameBuilder.h"

#include "Core/AppIcon.h"
#include "Core/CorePlatform.h"
#include "Project/BuildTools.h"
#include "Project/GamePackage.h"
#include "Project/GameTemplate.h"
#include "Project/PackagedGame.h"
#include "Project/Project.h"
#include "Scene/LevelSerializer.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <format>
#include <stdexcept>

namespace RS
{
	namespace
	{
		using LineType = BuildJob::LineType;

		// Starting a game takes seconds. One that hangs, or waits for a click, must not hang the build.
		constexpr float RunTimeout = 120.f;

		// Next to the output folder while a build runs. They are deleted without asking, so nobody else may use such names.
		constexpr const char* NewFolderSuffix = ".rsbuild-new";
		constexpr const char* OldFolderSuffix = ".rsbuild-old";

		// A folder that is removed at the end.
		struct WorkFolder
		{
			std::string path;

			explicit WorkFolder(const std::string& folder) : path(folder)
			{
				std::error_code ec;
				std::filesystem::remove_all(path, ec);
				std::filesystem::create_directories(path, ec);
				if (ec)
					throw std::runtime_error("Could not make the folder '" + path + "'.");
			}
			~WorkFolder()
			{
				std::error_code ec;
				std::filesystem::remove_all(path, ec);
			}
		};

		std::string GetBinary(const std::string& engineRoot, const std::string& configuration, const std::string& name)
		{
			return engineRoot + "Build/bin/" + configuration + "-windows-x86_64-x64/" + name + "/" + name + ".exe";
		}

		std::string GetPlayerProject(const Project& project) { return project.rootFolder + project.module + "Player.vcxproj"; }

		// The folder is only replaced if it is what an earlier build made.
		bool CheckOutputFolder(const std::string& folder, std::string* pError)
		{
			std::error_code ec;
			const bool isFree = !std::filesystem::exists(folder, ec) || (std::filesystem::is_directory(folder, ec) && std::filesystem::is_empty(folder, ec));
			if (isFree || std::filesystem::exists(folder + "/" + PackagedGame::ProjectFile, ec))
				return true;
			if (pError)
				*pError = "'" + folder + "' has files that are not of a built game. Choose an empty or new folder.";
			return false;
		}

		void Compile(BuildJob& job, const BuildTools::VisualStudio& visualStudio, const std::string& engineRoot, const std::string& project,
			const std::string& configuration)
		{
			// The projects expect that of the solution, with the slashes of Windows.
			const std::string solutionFolder = Utils::ReplaceAll(engineRoot, "/", "\\");
			const int exitCode = job.Run({ visualStudio.msBuild, { project, "-nologo", "-verbosity:minimal", "-maxCpuCount", "-nodeReuse:false",
				"-property:Configuration=" + configuration, "-property:Platform=x64", "-property:SolutionDir=" + solutionFolder }, engineRoot });
			if (exitCode != 0)
				throw std::runtime_error("The code could not be compiled. The errors are in the log.");
		}

		// Runs the game without a window. Errors in its log become warnings: it can still be played.
		void RunGameHidden(BuildJob& job, const std::string& executable, std::vector<std::string> arguments, const std::string& userFolder, const std::string& failure)
		{
			arguments.insert(arguments.end(), { "-hideWindow", "-noSound", "-userFolder", userFolder });
			std::vector<std::string> errors;
			std::string error;
			const std::optional<int> exitCode = Process::Run({ executable, arguments, userFolder, RunTimeout },
				[&](const std::string& line)
				{
					if (BuildJob::GetTypeOfOutput(line) == LineType::Error)
						errors.push_back(line);
				},
				[&]() { return job.IsCancelled(); }, &error);
			for (const std::string& line : errors)
				job.Log(LineType::Warning, line);
			job.ThrowIfCancelled();
			if (!exitCode || *exitCode != 0)
				throw std::runtime_error(failure + (exitCode ? (errors.empty() ? " It ended with the code " + std::format("{:#x}", (uint32)*exitCode) + "." :
					" What its log says is above.") : " " + error));
		}

		// The project file of the package: the paths are others, and only what the game needs is in it.
		void WriteProject(const Project& project, const std::string& path)
		{
			std::string error;
			const nlohmann::json document = { {"format", Project::FormatName}, {"version", Project::FormatVersion}, {"module", project.module}, {"assets", "Assets"} };
			Project packaged = project;
			packaged.filePath = path;
			if (!LevelSerializer::WriteJsonFile(document, path, &error) || !packaged.Save(&error))
				throw std::runtime_error(error);
		}

		// Puts the finished folder in the place of the old one. If something is in use, the old one stays.
		void ReplaceFolder(const std::string& newFolder, const std::string& folder)
		{
			const std::string oldFolder = folder + OldFolderSuffix;
			std::error_code ec;
			std::filesystem::remove_all(oldFolder, ec);
			const bool hasOld = std::filesystem::exists(folder, ec);
			if (hasOld)
			{
				std::filesystem::rename(folder, oldFolder, ec);
				if (ec)
					throw std::runtime_error("The old game in '" + folder + "' could not be replaced. Close it, and every window that shows its folder.");
			}
			std::filesystem::rename(newFolder, folder, ec);
			if (ec)
			{
				std::error_code ignored;
				if (hasOld)
					std::filesystem::rename(oldFolder, folder, ignored);
				throw std::runtime_error("The game could not be moved to '" + folder + "'.");
			}
			std::filesystem::remove_all(oldFolder, ec);
		}
	}

	std::string GameBuilder::GetDefaultOutputFolder(const Project& project)
	{
		return project.rootFolder + "Build/" + PackagedGame::MakeFileName(project.name);
	}

	bool GameBuilder::CanBuild(const Project& project, std::string* pError)
	{
		const auto fail = [&](const std::string& error)
			{
				if (pError)
					*pError = error;
				return false;
			};
		std::error_code ec;
		if (project.module.empty())
			return fail("The project has no \"module\", so there is no program to build. File > New Game makes a game that has one.");
		if (!std::filesystem::exists(GetPlayerProject(project), ec))
			return fail("There is no '" + GetPlayerProject(project) + "', which compiles the game. Run premake5 in the root of the repository "
				"(\"Premake vs2026.bat\"), and check that the game's premake5.lua calls GameExecutable(\"" + project.module + "Player\", ...).");
		if (project.startLevel.empty())
			return fail("The project has no start level. Choose one in Project Settings.");
		if (!std::filesystem::exists(LevelSerializer::ResolvePath(project.startLevel), ec))
			return fail("The start level '" + project.startLevel + "' does not exist. Choose another one in Project Settings.");
		return true;
	}

	bool GameBuilder::StartBuild(BuildJob& job, const Project& project, const std::string& engineRoot, const std::string& outputFolder, std::string* pError)
	{
		if (job.IsRunning())
		{
			if (pError)
				*pError = "Something is being built already.";
			return false;
		}
		std::error_code ec;
		std::string folder = std::filesystem::absolute(outputFolder, ec).lexically_normal().generic_string();
		while (folder.ends_with('/'))
			folder.pop_back();
		if (!CanBuild(project, pError) || !CheckOutputFolder(folder, pError))
			return false;

		// These look at the active project, so not on the thread.
		const GamePackage package = GamePackage::Make(project, project.rootFolder + "Module");
		const std::vector<AppIcon::Image> icon = project.icon.empty() ? std::vector<AppIcon::Image>() : AppIcon::LoadImages(project.icon);

		return job.Start("Build " + project.name, [=](BuildJob& job)
			{
				const std::string player = GetBinary(engineRoot, "Production", project.module + "Player");
				const std::string fileName = PackagedGame::MakeFileName(project.name) + ".exe";
				std::string error;

				job.Step("Looking for Visual Studio");
				const std::optional<BuildTools::VisualStudio> visualStudio = BuildTools::FindVisualStudio(&error);
				if (!visualStudio)
					throw std::runtime_error(error);
				job.Log(LineType::Info, visualStudio->name);

				job.Step("Compiling the game");
				Compile(job, *visualStudio, engineRoot, GetPlayerProject(project), "Production");

				const WorkFolder newFolder(folder + NewFolderSuffix);
				const WorkFolder userFolder(std::filesystem::temp_directory_path().generic_string() + "RSBuildGame" + std::to_string(GetCurrentProcessId()));
				job.Step("Compiling the shaders");
				const std::string shaders = newFolder.path + "/" + PackagedGame::ShaderFile;
				RunGameHidden(job, player, { "-project", project.filePath, "-packShaders", shaders, "-quitAfterFrames", "5" }, userFolder.path,
					"The game did not start, so its shaders are not known.");
				if (!std::filesystem::exists(shaders))
					throw std::runtime_error("The game wrote no shaders.");

				job.Step("Copying " + std::to_string(package.files.size()) + " files");
				for (const std::string& warning : package.warnings)
					job.Log(LineType::Warning, warning);
				const bool isCopied = package.Copy(newFolder.path, [&]() { return job.IsCancelled(); }, &error);
				job.ThrowIfCancelled();
				if (!isCopied)
					throw std::runtime_error(error);
				WriteProject(project, newFolder.path + "/" + PackagedGame::ProjectFile);
				const std::string executable = newFolder.path + "/" + fileName;
				std::filesystem::copy_file(player, executable);
				if (!icon.empty() && !AppIcon::SetOfExecutable(executable, icon, &error))
					throw std::runtime_error(error);

				job.Step("Starting the game to check it");
				RunGameHidden(job, executable, { "-quitAfterFrames", "30" }, userFolder.path, "The game was built, but does not start.");

				job.Step("Moving it to " + folder);
				uint64 size = 0;
				for (const auto& entry : std::filesystem::recursive_directory_iterator(newFolder.path))
					size += entry.is_regular_file() ? entry.file_size() : 0;
				ReplaceFolder(newFolder.path, folder);
				job.SetResult(folder + "/" + fileName);
				job.Step(std::format("Built {} ({:.1f} MB)", fileName, (double)size / (1024.0 * 1024.0)));
			});
	}

	bool GameBuilder::StartNewGame(BuildJob& job, const std::string& engineRoot, const std::string& name, std::string* pError)
	{
		if (job.IsRunning())
		{
			if (pError)
				*pError = "Something is being built already.";
			return false;
		}
		if (!GameTemplate::CheckName(engineRoot, name, pError))
			return false;

		return job.Start("New game " + name, [=](BuildJob& job)
			{
#ifdef RS_CONFIG_DEBUG
				const std::string configuration = "Debug";
#else
				const std::string configuration = "Release";
#endif
				std::string error;
				job.Step("Looking for Visual Studio");
				const std::optional<BuildTools::VisualStudio> visualStudio = BuildTools::FindVisualStudio(&error);
				if (!visualStudio)
					throw std::runtime_error(error);
				job.Log(LineType::Info, visualStudio->name);
				const std::string action = BuildTools::GetPremakeAction(*visualStudio);
				if (action.empty())
					throw std::runtime_error(visualStudio->name + " is too old.");

				job.Step("Copying the template");
				if (!GameTemplate::Create(engineRoot, name, &error))
					throw std::runtime_error(error);
				const std::string folder = engineRoot + GameTemplate::GamesFolder + name;

				job.Step("Making the C++ projects");
				if (job.Run({ engineRoot + "premake5.exe", { action }, engineRoot }) != 0)
					throw std::runtime_error("premake5 failed. The new game is in '" + folder + "'.");

				job.Step("Compiling " + name + "'s editor");
				Compile(job, *visualStudio, engineRoot, folder + "/" + name + "Editor.vcxproj", configuration);
				job.SetResult(GetBinary(engineRoot, configuration, name + "Editor"));
				job.Step("Made " + folder);
			});
	}
}
