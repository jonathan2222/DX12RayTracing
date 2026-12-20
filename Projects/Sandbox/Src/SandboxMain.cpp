#include <iostream>

#include <RSEngine.h>
#include "SandboxApp.h"
#include "Render/ImGuiRenderer.h"

int main(int argc, char* argv[])
{
    RS::Logger::Init();
    RS::LaunchArguments::Init(argc, argv);
    RS::Config::Get()->Init(RS_CONFIG_FILE_PATH);

    RS::DisplayDescription displayDesc = {};
    displayDesc.Title                   = RS::Config::Get()->Fetch<std::string>("Display/InitialState/Title", "Sandbox DX12");
    displayDesc.Width                   = RS::Config::Get()->Fetch<uint32>("Display/InitialState/DefaultWidth", 1920);
    displayDesc.Height                  = RS::Config::Get()->Fetch<uint32>("Display/InitialState/DefaultHeight", 1080);
    displayDesc.Fullscreen              = RS::Config::Get()->Fetch<bool>("Display/InitialState/Fullscreen", false);
    displayDesc.UseWindowedFullscreen   = RS::Config::Get()->Fetch<bool>("Display/Settings/WindowedFullscreen", false);
    displayDesc.VSync                   = RS::Config::Get()->Fetch<bool>("Display/Settings/VSync", true);
    RS::Display::Get()->Init(displayDesc);
    RS::Input::Get()->Init();

    auto pEngineLook = RS::EngineLoop::Get();
    pEngineLook->Init();
    RS::ImGuiRenderer::Get()->Init(); // For the profiler overlay and the console.
    {
        SandboxApp app; // Need to be here such that it calls descructor before we release the engine loop.
        pEngineLook->additionalFixedTickFunction = [&]() { app.FixedTick(); };
        pEngineLook->additionalTickFunction = [&](const RS::FrameStats& frameStats) { app.Tick(frameStats); };
        RS::Display::Get()->AddOnSizeChangeCallback("EngineLoop SizeCahngeCallback", dynamic_cast<RS::IDisplaySizeChange*>(pEngineLook.get()));
        RS::Display::Get()->AddOnSizeChangeCallback("Sandbox SizeChangeCallback", &app);
        pEngineLook->Run();
        RS::Display::Get()->RemoveOnSizeChangeCallback("Sandbox SizeChangeCallback");
    }
    RS::ImGuiRenderer::Get()->Release();
    pEngineLook->Release();

    // Save the window state and the settings other systems put in the config (profiler, log), as the Editor does.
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
