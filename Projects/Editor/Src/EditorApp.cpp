#include "PreCompiled.h"
#include "EditorApp.h"

#include "RSEngine.h"
#include "Editor.h"
#include "Project/GameModule.h"
#include "Project/Project.h"

#include <filesystem>

namespace
{
    // Opens the project of -project, or the default one. True without a project. On failure 'error' says why.
    bool OpenProject(const RSE::EditorAppDesc& desc, std::string& error)
    {
        std::string path = desc.defaultProject;
        if (RS::LaunchArguments::Contains(RS::LaunchParams::project))
        {
            const std::vector<std::string> args = RS::LaunchArguments::GetArgs(RS::LaunchParams::project);
            if (args.empty())
            {
                error = "-project needs a project file.";
                return false;
            }
            path = args[0];
        }
        if (path.empty())
            return true;

        const std::optional<RS::Project> project = RS::Project::Load(path, &error);
        if (!project)
            return false;

        // Without its module, all of the game's components would be missing.
        const std::string module = desc.pModule ? desc.pModule->GetName() : "";
        if (!project->module.empty() && project->module != module)
        {
            error = "The project '" + project->name + "' needs the module '" + project->module + "', but this editor has " +
                (module.empty() ? "no module" : "the module '" + module + "'") + ". Open it with the editor built for that module.";
            return false;
        }

        project->Apply();
        return true;
    }
}

int RSE::RunEditor(int argc, char* argv[], const EditorAppDesc& desc)
{
    // Absolute, so the editor can be started from any folder.
    const std::string engineRoot = RS_ENGINE_ROOT "/";
    RS::Engine::SetInternalDataFilePath(engineRoot + "Assets/");
    RS::Engine::SetDataFilePath(engineRoot + "Assets/");
    RS::Engine::SetDebugFilePath(engineRoot + "Debug/");
    RS::Engine::SetTempFilePath(engineRoot + "Debug/Tmp/");

    RS::Logger::Init();
    RS::LaunchArguments::Init(argc, argv);

    // Before the config is read: it is in the project's folder.
    std::string projectError;
    if (!OpenProject(desc, projectError))
    {
        RS_LOG_ERROR("{}", projectError);
        RS_LOG_FLUSH();
        // There is no window for a toast yet. Automated runs must not wait for someone to click.
        if (!RS::LaunchArguments::Contains(RS::LaunchParams::quitAfterFrames))
            MessageBoxA(nullptr, projectError.c_str(), "Editor", MB_OK | MB_ICONERROR);
        RS::LaunchArguments::Release();
        return 1;
    }
    const RS::Project* pProject = RS::Project::GetActive();

    RS::Config::Get()->Init(RS_CONFIG_FILE_PATH);

    RS::DisplayDescription displayDesc = {};
    displayDesc.Title                   = RS::Config::Map.Fetch("Display/InitialState/Title", "Editor");
    if (pProject)
        displayDesc.Title               = pProject->name + " - Editor"; // Not the title saved in the config.
    displayDesc.Width                   = RS::Config::Map.Fetch("Display/InitialState/DefaultWidth", 1920u);
    displayDesc.Height                  = RS::Config::Map.Fetch("Display/InitialState/DefaultHeight", 1080u);
    displayDesc.Fullscreen              = RS::Config::Map.Fetch("Display/InitialState/Fullscreen", false);
    displayDesc.UseWindowedFullscreen   = RS::Config::Map.Fetch("Display/Settings/WindowedFullscreen", false);
    displayDesc.VSync                   = RS::Config::Map.Fetch("Display/Settings/VSync", true);
    RS::Display::Get()->Init(displayDesc);
    RS::Input::Get()->Init();

    RS::ImGuiRenderer::Get()->additionalResizeFunction = [](uint32 width, uint32 height) { RSE::Editor::Get()->Resize(width, height); };
    auto pEngineLoop = RS::EngineLoop::Get();
    pEngineLoop->additionalFixedTickFunction = []() { RSE::Editor::Get()->FixedUpdate(); };
    pEngineLoop->additionalTickFunction = [](const RS::FrameStats&)
        {
            RSE::Editor::Get()->Update();
            RS::ImGuiRenderer::Get()->Draw([&]()
            {
                RSE::Editor::Get()->Render();
            }
        );
            RSE::Editor::Get()->Present();
    };

    // Only warnings and errors become toasts on their own. Info, success and debug
    // toasts must be asked for in code with RS_NOTIFY_INFO / RS_NOTIFY_DEBUG etc. (GUI/LogNotifier.h).
    RS::Logger::AddListener([](const std::string& msg, spdlog::level::level_enum level)
        {
            if (level == spdlog::level::level_enum::warn)
                ImGui::InsertNotification({ ImGuiToastType_Warning, msg.c_str() });
            if (level == spdlog::level::level_enum::err)
                ImGui::InsertNotification({ ImGuiToastType_Error, msg.c_str() });
            if (level == spdlog::level::level_enum::critical)
                ImGui::InsertNotification({ ImGuiToastType_Critical, msg.c_str() });
        });

    pEngineLoop->Init(); // Creates the graphics device.
    RS::ImGuiRenderer::Get()->Init();

    // The window layout belongs to the project. ImGui keeps only the pointer, and reads the file in the first frame.
    std::string imguiIniPath;
    if (pProject)
    {
        const std::string folder = RSE::Editor::GetProjectDataFolder();
        std::error_code ec;
        std::filesystem::create_directories(folder, ec); // ImGui does not create it.
        imguiIniPath = folder + "imgui.ini";
        ImGui::GetIO().IniFilename = imguiIniPath.c_str();
    }

    RSE::Editor::Get()->Init(desc.pModule);
    RS::Display::Get()->AddOnSizeChangeCallback("EngineLoop SizeChangeCallback", dynamic_cast<RS::IDisplaySizeChange*>(pEngineLoop.get()));
    pEngineLoop->Run();

    RS::Display::Get()->RemoveOnSizeChangeCallback("EngineLoop SizeChangeCallback");
    RSE::Editor::Get()->Release();
    RS::ImGuiRenderer::Get()->Release();
    pEngineLoop->Release();

    displayDesc = RS::Display::Get()->GetDescription();
    RS::Config::Map["Display/InitialState/Title"] = displayDesc.Title;
    RS::Config::Map["Display/InitialState/DefaultWidth"] = displayDesc.Width;
    RS::Config::Map["Display/InitialState/DefaultHeight"] = displayDesc.Height;
    RS::Config::Map["Display/InitialState/Fullscreen"] = displayDesc.Fullscreen;
    RS::Config::Map["Display/Settings/WindowedFullscreen"] = displayDesc.UseWindowedFullscreen;
    RS::Config::Map["Display/Settings/VSync"] = displayDesc.VSync;

    RS::Display::Get()->Release();
    RS::Config::Get()->Destroy();
    RS::LaunchArguments::Release();
    return 0;
}