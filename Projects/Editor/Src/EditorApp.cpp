#include "PreCompiled.h"
#include "EditorApp.h"

#include "RSEngine.h"
#include "Editor.h"
#include "EditorStyle.h"
#include "Core/CorePlatform.h"
#include "Project/Project.h"

#include <filesystem>


int RSE::RunEditor(int argc, char* argv[], const EditorAppDesc& desc)
{
    RS::CorePlatform::UseUtf8Paths();

    // Absolute, so the editor can be started from any folder.
    const std::string engineRoot = RS_ENGINE_ROOT "/";
    RS::Engine::SetInternalDataFilePath(engineRoot + "Assets/");
    RS::Engine::SetDataFilePath(engineRoot + "Assets/");
    RS::Engine::SetDebugFilePath(engineRoot + "Debug/");
    RS::Engine::SetTempFilePath(engineRoot + "Debug/Tmp/");

    RS::Logger::Init();
    RS::LaunchArguments::Init(argc, argv);

    // Before the config is read: it is in the project's folder.
    if (!RS::Project::OpenAtStartup(desc.defaultProject, desc.pModule))
    {
        RS::LaunchArguments::Release();
        return 1;
    }
    const RS::Project* pProject = RS::Project::GetActive();

    RS::Config::Get()->Init(RS_CONFIG_FILE_PATH);

    RS::DisplayDescription displayDesc = {};
    displayDesc.Title = pProject ? pProject->name + " - Editor" : "Editor";
    displayDesc.LoadFromConfig();
    RS::Display::Get()->Init(displayDesc);
    RSE::EditorStyle::ApplyToTitleBar();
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
    // toasts must be asked for in code with ImGui::InsertNotification (or RS_NOTIFY_INFO etc., which Production leaves out).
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
    RSE::EditorStyle::LoadIcons();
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
    RSE::EditorStyle::Release();
    RS::ImGuiRenderer::Get()->Release();
    pEngineLoop->Release();

    RS::Display::Get()->GetDescriptionToSave().SaveToConfig();
    RS::Display::Get()->Release();
    RS::Config::Get()->Destroy();
    RS::LaunchArguments::Release();
    return 0;
}