#include "PreCompiled.h"
#include "Editor.h"
#include "EditorStyle.h"

#include "Core/CorePlatform.h"
#include "Core/Console.h"
#include "Core/Display.h"
#include "Core/EngineLoop.h"
#include "GUI/ImGuiNotify.h"

#include "Windows/AssetsWindow.h"
#include "Windows/BuildWindow.h"
#include "Windows/ConsoleInspector.h"
#include "Windows/LifetimeTracker.h"
#include "Windows/Canvas.h"
#include "Windows/GameView.h"
#include "Windows/Hierarchy.h"
#include "Windows/Properties.h"
#include "Windows/HistoryWindow.h"
#include "Windows/InputWindow.h"
#include "Windows/MaterialsWindow.h"
#include "Windows/PhysicsWindow.h"
#include "Windows/ProjectWindow.h"
#include "Windows/EditorWidgets.h"
#include "Audio/AudioSystem.h"
#include "Core/Input.h"
#include "GUI/IconsFontAwesome6.h"
#include "Physics/ColliderGeometry.h"
#include "Profiler/Profiler.h"
#include "Project/GameBuilder.h"
#include "Project/GameTemplate.h"
#include "Project/Project.h"
#include "Render/Renderer.h"
#include "Core/Remote/RemoteControl.h"
#include "Scene/Camera.h"
#include "Scene/EntityGroup.h"
#include "Scene/LevelSerializer.h"
#include "Scene/SceneManager.h"
#include "Scene/SceneRemote.h"
#include "Scene/Systems.h"

#include <imgui_internal.h>
#include <filesystem>
#include <nlohmann/json.hpp>

namespace
{
    // The editor's saved paths must not depend on the folder it was started from. Empty stays empty.
    std::string ToAbsolutePath(const std::string& path)
    {
        if (path.empty())
            return path;
        std::error_code ec;
        return std::filesystem::absolute(path, ec).lexically_normal().generic_string();
    }
}

RSE::Editor* RSE::Editor::Get()
{
    static std::unique_ptr<Editor> pEditor(new Editor());
    return pEditor.get();
}

void RSE::Editor::Init(RS::GameModule* pModule)
{
    LoadPersistentData();

    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    //io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable; // For Multiple windows. TODO: Need to implemented this in the ImGuiRenderer first!

    m_ShowImGuiDemoWindow = m_PersistentData["Windows"][m_sImGuiDemoWindowName].Fetch("Active", false);
    m_ShowToastDemoWindow = m_PersistentData["Windows"][m_sToastDemoWindowName].Fetch("Active", false);

    RS::Console* pConsole = RS::Console::Get();
    pConsole->AddFunction("Editor.CloseAllWindows", [this](RS::Console::FuncArgs args)->bool
        {
            if (!RS::Console::ValidateFuncArgs(args, { {"-a"} }, 0))
                return false;

            bool closeCanvasWindow = args.Get("-a").has_value();
            for (EditorWindow* pWindow : m_EditorWindows)
            {
                if (closeCanvasWindow || dynamic_cast<Canvas*>(pWindow) == nullptr)
                {
                    pWindow->GetEnable() = false;
                    m_PersistentData["Windows"][pWindow->GetName()]["Active"] = false;
                }
            }
            m_ShowImGuiDemoWindow = false;
            m_ShowToastDemoWindow = false;
            m_PersistentData["Windows"][m_sImGuiDemoWindowName]["Active"] = false;
            m_PersistentData["Windows"][m_sToastDemoWindowName]["Active"] = false;

            return true;
        },
        RS::Console::Flag::NONE, "Closes all windows except the Canvas window.\nUse '-a' to also close the canvas window."
    );
    pConsole->SetArgSuggestions("Editor.CloseAllWindows", { "-a" });

    // The level being edited: the one of -level, the one open when the editor last closed, the project's start level, or a
    // new one.
    RS::SceneManager* pScene = RS::SceneManager::Get();
    pScene->Init(pModule);
    LoadRecentLevels();
    const std::string lastLevel = m_PersistentData["Level"].Fetch("LastPath", "");
    const RS::Project* pProject = RS::Project::GetActive();
    const std::vector<std::string> levelArgs = RS::LaunchArguments::GetArgs(RS::LaunchParams::level);
    bool opened = !levelArgs.empty() && pScene->LoadLevel(levelArgs[0]);
    if (!opened)
        opened = !lastLevel.empty() && std::filesystem::exists(lastLevel) && pScene->LoadLevel(lastLevel);
    if (!opened && pProject && !pProject->startLevel.empty())
        opened = pScene->LoadLevel(pProject->startLevel);
    if (!opened)
        pScene->NewLevel("Untitled");
    m_LevelGeneration = pScene->GetLevelGeneration();
    RS::Display::Get()->TakeDroppedFiles();
    RegisterRemoteCommands();

    m_SceneRenderer.Init(SceneColorFormat, SceneDepthFormat);
    m_AssetLibrary.Refresh();
    RegisterEditorWindows();

    for (EditorWindow* pWindow : m_EditorWindows)
        pWindow->Init();

    // The editor as it opened is the first step of the undo history.
    m_History.Reset();
}

void RSE::Editor::Release()
{
    m_BuildJob.Cancel();
    m_BuildJob.Wait();

    // The level that was opened, not one the game went to, is the one to open next time.
    if (RS::SceneManager::Get()->IsPlaying())
        StopPlay();

    // Windows can also be closed with their own close button, so read the state here.
    for (EditorWindow* pWindow : m_EditorWindows)
        m_PersistentData["Windows"][pWindow->GetName()]["Active"] = pWindow->GetEnable();
    // Reopen this level next time (none if it was never saved).
    m_PersistentData["Level"]["LastPath"] = ToAbsolutePath(RS::SceneManager::Get()->GetActiveLevelPath());
    SaveRecentLevels();
    SavePersistentData();

    for (EditorWindow* pWindow : m_EditorWindows)
    {
        pWindow->Release();
        delete pWindow;
    }
    m_EditorWindows.clear();
    m_pCanvas = nullptr;
    m_pGameView = nullptr;
    m_pMaterials = nullptr;
    m_pAssets = nullptr;
    m_Thumbnails.Release();
    m_AssetLibrary.Release();
    m_SceneRenderer.Release();

    UnregisterRemoteCommands();
    m_Selection.Clear();
    RS::SceneManager::Get()->Release();

    m_pWindowTarget.reset();
}

void RSE::Editor::Update()
{
    RS_PROFILE_SCOPE_G("Editor", "Update", 0);

    InterceptClose();

    // While editing only the systems that keep derived data current (transforms) run. First, since the update may destroy
    // entities or replace the level, which the checks below handle.
    RS::SceneManager* pScene = RS::SceneManager::Get();
    if (m_PendingSteps > 0 && pScene->IsPaused())
    {
        --m_PendingSteps;
        if (!pScene->Step(RS::EngineLoop::Get()->GetFixedDeltaTime()))
            m_PendingSteps = 0;
    }
    else
    {
        m_PendingSteps = 0;
        pScene->Update(ImGui::GetIO().DeltaTime, RS::EngineLoop::Get()->GetFixedTickFraction());
    }
    if (pScene->TakeQuitRequest())
        StopPlay();
    UpdateGameInput();
    UpdateAssets();
    UpdateBuild();

    // A new or loaded level (from the menu, the console or a remote command) has other entities, and an old handle
    // could name one of them: drop the selection.
    if (m_LevelGeneration != pScene->GetLevelGeneration())
    {
        m_LevelGeneration = pScene->GetLevelGeneration();
        m_Selection.Clear();
    }

    // Drop a selection whose entity or layer is gone (deleted from a window, the console or a remote command).
    RS::Level* pLevel = GetLevel();
    if (m_Selection.kind == EditorSelection::Kind::Entity)
    {
        std::vector<RS::ECS::Entity> valid = m_Selection.entities;
        std::erase_if(valid, [pLevel](RS::ECS::Entity entity) { return !pLevel || !pLevel->IsValid(entity); });
        if (valid.size() != m_Selection.entities.size())
            m_Selection.SelectEntities(valid);
    }
    else if (m_Selection.kind == EditorSelection::Kind::Layer && (!pLevel || !pLevel->GetLayer(m_Selection.layer)))
        m_Selection.Clear();

    for (EditorWindow* pWindow : m_EditorWindows)
        pWindow->SuperUpdate();
}

void RSE::Editor::FixedUpdate()
{
    RS::SceneManager::Get()->FixedUpdate(RS::EngineLoop::Get()->GetFixedDeltaTime());

    for (EditorWindow* pWindow : m_EditorWindows)
        pWindow->SuperFixedUpdate();
}

void RSE::Editor::Render()
{
    RS_PROFILE_SCOPE_G("Editor", "Render", 0);
    ImGuiWindowFlags window_flags = ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoDocking;

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    window_flags |= ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove;
    window_flags |= ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;

    // When using ImGuiDockNodeFlags_PassthruCentralNode, DockSpace() will render our background
    // and handle the pass-thru hole, so we ask Begin() to not render a background.
    if (m_DockspaceFlags & ImGuiDockNodeFlags_PassthruCentralNode)
        window_flags |= ImGuiWindowFlags_NoBackground;

    static bool dockspaceOpen = true;
    RS::SceneManager* pScene = RS::SceneManager::Get();
    const bool isPlaying = pScene->IsPlaying();
    if (isPlaying)
        ImGui::PushStyleColor(ImGuiCol_MenuBarBg, Widgets::PlayColor(pScene->IsPaused()));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::Begin("DockSpace Demo", &dockspaceOpen, window_flags);
    ImGui::PopStyleVar(); // ImGuiStyleVar_WindowPadding
    if (isPlaying)
        ImGui::PopStyleColor();

    ImGui::PopStyleVar(2); // ImGuiStyleVar_WindowRounding, ImGuiStyleVar_WindowBorderSize

    // Submit dockspace
    ImGuiIO& io = ImGui::GetIO();
    if (io.ConfigFlags & ImGuiConfigFlags_DockingEnable)
    {
        ImGuiID dockspace_id = ImGui::GetID("MyDockSpace");
        SaveSelectedDockTabs();
        SetupDefaultLayout(dockspace_id);
        DockAssetsWindow(dockspace_id);
        ImGui::DockSpace(dockspace_id, ImVec2(0.0f, 0.0f), m_DockspaceFlags);
    }

    RenderMenuBar();

    ImGui::End();

    HandleGlobalShortcuts();
    RenderUnsavedChangesPopup();
    RenderNewGamePopup();
    RenderAboutPopup();
    if (const RS::Display::DroppedFiles dropped = RS::Display::Get()->TakeDroppedFiles(); !dropped.paths.empty() && m_pAssets && !m_PendingLevelChange)
        m_pAssets->DropFiles(dropped.paths, dropped.position);

    for (EditorWindow* pWindow : m_EditorWindows)
        pWindow->SuperRender();
    RestoreSelectedDockTabs();

    // Level changes the windows asked for while drawing.
    std::vector<std::function<void()>> actions;
    actions.swap(m_DeferredActions);
    for (std::function<void()>& action : actions)
        action();

    // The level is drawn now, with the cameras and the transforms that every window and deferred action left this frame,
    // so the image matches the gizmo and outlines drawn over it.
    std::vector<RS::SceneTarget> sceneTargets;
    for (EditorWindow* pWindow : m_EditorWindows)
        if (pWindow->GetEnable())
            pWindow->AddSceneTargets(sceneTargets);
    m_SceneRenderer.Render(RS::Renderer::Get()->GetGraph(), GetLevel(), sceneTargets);
    m_Thumbnails.Render(RS::Renderer::Get()->GetGraph());

    // Debug stuff
    if (m_ShowImGuiDemoWindow)
        ImGui::ShowDemoWindow(&m_ShowImGuiDemoWindow);
    if (m_ShowToastDemoWindow)
        RenderToastDemo();

    // Console (toggled with § or Windows > Console) on top of the editor windows.
    RS::Console::Get()->Render();

    // Notifications last so they are drawn on top of every other window.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 5.f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.12f, 0.1f, 0.17f, 0.85f));
    ImGui::RenderNotifications();
    ImGui::PopStyleVar(1);
    ImGui::PopStyleColor(1);

    const ImGuiContext& context = *GImGui;
    m_IsEscapeForImGui = context.OpenPopupStack.Size > 0 || context.ActiveId != 0 || context.DragDropActive || io.WantTextInput;

    // Last: a step of what the user changed this frame, once they are done.
    m_History.Update(!actions.empty());
}

void RSE::Editor::Present()
{
    RS_PROFILE_SCOPE_G("Editor", "Present", 0);
    RS::RHI::Device* pDevice = RS::RHI::GetDevice();
    const uint32 width = RS::Display::Get()->GetWidth();
    const uint32 height = RS::Display::Get()->GetHeight();
    if (width == 0 || height == 0)
        return; // Minimized

    if (!m_pWindowTarget || m_pWindowTarget->GetWidth() != width || m_pWindowTarget->GetHeight() != height)
    {
        m_pWindowTarget = pDevice->CreateTexture(RS::RHI::TextureDesc::RenderTarget("Editor Window Target", width, height, RS::Format::RGBA8_UNORM,
            RS::RHI::ClearValue::Color(0.1f, 0.1f, 0.1f, 1.0f)));
        if (!m_pWindowTarget)
        {
            RS_LOG_CRITICAL("Editor: failed to create the window target ({}x{}).", width, height);
            RS_ASSERT_ALWAYS("Editor: failed to create the window target!");
            return;
        }
    }

    // The editor is all ImGui: clear the window, and the Renderer draws ImGui on it and presents it.
    RS::RenderGraph& graph = RS::Renderer::Get()->GetGraph();
    const RS::RGTexture target = graph.Import(m_pWindowTarget);
    graph.AddPass("Editor Clear", RS::RGQueue::Graphics,
        [&](RS::RGBuilder& builder) { builder.WriteRenderTarget(target); },
        [target](RS::RGContext& ctx) { ctx->ClearColor(ctx.Get(target)); });
    RS::Renderer::Get()->Present(m_pWindowTarget);
}

void RSE::Editor::Resize(uint32 /*width*/, uint32 /*height*/)
{
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    EditorStyle::Apply(RS::ImGuiRenderer::Get()->GetGuiScale());
}

void RSE::Editor::RenderMenuBar()
{
    if (ImGui::BeginMenuBar())
    {
        if (ImGui::BeginMenu("File"))
        {
            if (ImGui::MenuItemEx("New Level", ICON_FA_FILE, "Ctrl+N"))
                NewLevel();
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("An empty level of the same kind (2D or 3D) as the open one.");
            if (ImGui::BeginMenu("New Level Of Kind"))
            {
                if (ImGui::MenuItem("2D Level"))
                    NewLevel(RS::LevelDimension::TwoD);
                if (ImGui::MenuItem("3D Level"))
                    NewLevel(RS::LevelDimension::ThreeD);
                ImGui::EndMenu();
            }
            if (ImGui::MenuItemEx("Open Level...", ICON_FA_FOLDER_OPEN, "Ctrl+O"))
                OpenLevel();
            if (ImGui::MenuItem("Open Prefab..."))
            {
                Defer([this]()
                    {
                        const std::string folder = RS::Prefabs::GetFolder();
                        std::error_code ec;
                        std::filesystem::create_directories(folder, ec);
                        const std::string path = RS::CorePlatform::OpenFileDialog("Open Prefab", "Prefab files",
                            std::string("*") + RS::Prefabs::FileExtension, folder);
                        if (!path.empty())
                            OpenPrefab(path);
                    });
            }
            if (ImGui::BeginMenu("Open Recent", !m_RecentLevels.empty()))
            {
                const std::filesystem::path levelsFolder = std::filesystem::absolute(RS::LevelSerializer::GetLevelsFolder()).lexically_normal();
                std::string clicked;
                for (const std::string& path : m_RecentLevels)
                {
                    // Levels in the Levels folder by their path in it, others in full.
                    std::string label = std::filesystem::path(path).lexically_relative(levelsFolder).generic_string();
                    if (label.empty() || label.starts_with(".."))
                        label = path;
                    if (ImGui::MenuItem(label.c_str()))
                        clicked = path;
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("%s", path.c_str());
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Clear Recent"))
                {
                    m_RecentLevels.clear();
                    SaveRecentLevels();
                }
                ImGui::EndMenu();
                if (!clicked.empty())
                    OpenLevel(clicked);
            }
            ImGui::Separator();

            const bool canSave = !RS::SceneManager::Get()->IsPlaying();
            if (ImGui::MenuItemEx("Save Level", ICON_FA_FLOPPY_DISK, "Ctrl+S", false, canSave))
                Defer([this]() { SaveLevel(); });
            if (ImGui::MenuItem("Save Level As...", "Ctrl+Shift+S", false, canSave))
                Defer([this]() { SaveLevelAs(); });
            ImGui::Separator();

            if (ImGui::MenuItemEx("New Game...", ICON_FA_GEM, nullptr, false, !m_BuildJob.IsRunning()))
                m_OpenNewGamePopup = true;
            if (ImGui::MenuItemEx("Project Settings", ICON_FA_GEAR))
                ShowWindow(ProjectWindow::Name);
            if (ImGui::MenuItemEx("Build Game...", ICON_FA_SCREWDRIVER_WRENCH))
                ShowWindow(BuildWindow::Name);
            ImGui::Separator();

            if (ImGui::MenuItem("Flag: NoSplit", "", (m_DockspaceFlags & ImGuiDockNodeFlags_NoSplit) != 0)) { m_DockspaceFlags ^= ImGuiDockNodeFlags_NoSplit; }
            if (ImGui::MenuItem("Flag: NoResize", "", (m_DockspaceFlags & ImGuiDockNodeFlags_NoResize) != 0)) { m_DockspaceFlags ^= ImGuiDockNodeFlags_NoResize; }
            if (ImGui::MenuItem("Flag: NoDockingInCentralNode", "", (m_DockspaceFlags & ImGuiDockNodeFlags_NoDockingInCentralNode) != 0)) { m_DockspaceFlags ^= ImGuiDockNodeFlags_NoDockingInCentralNode; }
            if (ImGui::MenuItem("Flag: AutoHideTabBar", "", (m_DockspaceFlags & ImGuiDockNodeFlags_AutoHideTabBar) != 0)) { m_DockspaceFlags ^= ImGuiDockNodeFlags_AutoHideTabBar; }
            if (ImGui::MenuItem("Flag: PassthruCentralNode", "", (m_DockspaceFlags & ImGuiDockNodeFlags_PassthruCentralNode) != 0)) { m_DockspaceFlags ^= ImGuiDockNodeFlags_PassthruCentralNode; }
            ImGui::Separator();

            if (ImGui::MenuItemEx("Close", ICON_FA_POWER_OFF))
                RequestClose();
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Edit"))
        {
            const std::vector<EditorHistory::Entry>& entries = m_History.GetEntries();
            const size_t current = m_History.GetCurrentIndex();
            const std::string undoLabel = m_History.CanUndo() ? "Undo " + entries[current].label : "Undo";
            const std::string redoLabel = m_History.CanRedo() ? "Redo " + entries[current + 1].label : "Redo";
            if (ImGui::MenuItem(undoLabel.c_str(), "Ctrl+Z", false, m_History.CanUndo()))
                Undo();
            if (ImGui::MenuItem(redoLabel.c_str(), "Ctrl+Y", false, m_History.CanRedo()))
                Redo();
            ImGui::Separator();
            DrawSelectionMenuItems();
            if (ImGui::MenuItem("Select All", "Ctrl+A"))
                Defer([this]() { SelectAll(); });
            ImGui::Separator();
            for (EditorWindow* pWindow : m_EditorWindows)
            {
                if (pWindow->GetName() == HistoryWindow::Name && ImGui::MenuItem("History", "", &pWindow->GetEnable()))
                    m_PersistentData["Windows"][pWindow->GetName()]["Active"] = pWindow->GetEnable();
            }
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Windows"))
        {
            RS::Console* pConsole = RS::Console::Get();
            bool selected = pConsole ? pConsole->IsEnabled() : false;
            if (ImGui::MenuItem("Console", (const char*)u8"\uE447", selected, pConsole))
            {
                if (selected) pConsole->Disable();
                else pConsole->Enable();
            }

            for (EditorWindow* pWindow : m_EditorWindows)
            {
                if (ImGui::MenuItem(pWindow->GetName().c_str(), "", &pWindow->GetEnable(), pWindow->GetEnableRequirements()))
                    m_PersistentData["Windows"][pWindow->GetName()]["Active"] = pWindow->GetEnable();
            }
            
            if (ImGui::BeginMenu("Other"))
            {
                ImGui::MenuItem(m_sImGuiDemoWindowName.c_str(), "", &m_ShowImGuiDemoWindow);
                ImGui::MenuItem(m_sToastDemoWindowName.c_str(), "", &m_ShowToastDemoWindow);
                ImGui::EndMenu();
            }

            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Help"))
        {
            if (ImGui::MenuItemEx("About Runestone", ICON_FA_CIRCLE_INFO))
                m_OpenAboutPopup = true;
            ImGui::EndMenu();
        }

        ImGui::HelpMarker(
            "When docking is enabled, you can ALWAYS dock MOST window into another! Try it now!" "\n"
            "- Drag from window title bar or their tab to dock/undock." "\n"
            "- Drag from window menu button (upper-left button) to undock an entire node (all windows)." "\n"
            "- Hold SHIFT to disable docking (if io.ConfigDockingWithShift == false, default)" "\n"
            "- Hold SHIFT to enable docking (if io.ConfigDockingWithShift == true)" "\n"
            "This demo app has nothing to do with enabling docking!" "\n\n"
            "This demo app only demonstrate the use of ImGui::DockSpace() which allows you to manually create a docking node _within_ another window." "\n\n"
            "Read comments in ShowExampleAppDockSpace() for more details.");

        RenderPlayControls();
        RenderLevelStatus();

        ImGui::EndMenuBar();

        const ImRect bar = ImGui::GetCurrentWindow()->MenuBarRect();
        const float bottom = std::floor(bar.Max.y);
        ImDrawList* pDrawList = ImGui::GetWindowDrawList();
        pDrawList->PushClipRectFullScreen();
        EditorStyle::DrawGlowLine(pDrawList, ImVec2(bar.Min.x, bottom - 1.f), ImVec2(bar.Max.x, bottom));
        pDrawList->PopClipRect();
    }

    m_PersistentData["Windows"][m_sImGuiDemoWindowName]["Active"] = m_ShowImGuiDemoWindow;
    m_PersistentData["Windows"][m_sToastDemoWindowName]["Active"] = m_ShowToastDemoWindow;
}

void RSE::Editor::RenderAboutPopup()
{
    if (std::exchange(m_OpenAboutPopup, false))
        ImGui::OpenPopup(s_AboutPopupName);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    bool isOpen = true;
    if (!ImGui::BeginPopupModal(s_AboutPopupName, &isOpen, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar))
        return;

    const auto centered = [](const std::string& text, bool isDim)
        {
            ImGui::SetCursorPosX((ImGui::GetWindowWidth() - ImGui::CalcTextSize(text.c_str()).x) * 0.5f);
            if (isDim)
                ImGui::TextDisabled("%s", text.c_str());
            else
                ImGui::TextUnformatted(text.c_str());
        };
    EditorStyle::DrawLogo(std::round(ImGui::GetFontSize() * 46.f));
    centered("A game engine for Windows with DirectX 12, and its editor.", false);
    ImGui::Spacing();
#if defined(RS_CONFIG_DEBUG)
    const std::string config = "Debug";
#elif defined(RS_CONFIG_RELEASE)
    const std::string config = "Release";
#else
    const std::string config = "Production";
#endif
    centered(config + " build of " __DATE__, true);
    ImGui::Spacing();
    const float width = ImGui::GetFontSize() * 8.f;
    ImGui::SetCursorPosX((ImGui::GetWindowWidth() - width) * 0.5f);
    if (ImGui::Button("Close", ImVec2(width, 0.f)))
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void RSE::Editor::RenderPlayControls()
{
    // In the middle of the menu bar.
    RS::SceneManager* pScene = RS::SceneManager::Get();
    const bool isPlaying = pScene->IsPlaying();
    const bool isPaused = pScene->IsPaused();
    const ImGuiStyle& style = ImGui::GetStyle();
    const char* pState = isPaused ? "Paused" : "Playing";
    float width = 0.f;
    for (const char* pIcon : { ICON_FA_PLAY, ICON_FA_PAUSE, ICON_FA_FORWARD_STEP, ICON_FA_STOP })
        width += ImGui::CalcTextSize(pIcon).x + style.FramePadding.x * 2.f + style.ItemSpacing.x;
    const float x = (ImGui::GetWindowWidth() - width) * 0.5f;
    if (x > ImGui::GetCursorPosX())
        ImGui::SetCursorPosX(x);

    ImGui::BeginDisabled(!GetLevel() || (isPlaying && !isPaused));
    if (ImGui::Button(ICON_FA_PLAY))
        Play();
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("%s", isPaused ? "Resume (F5)" : "Play the level (F5). What changes while it plays is not kept.");
    ImGui::BeginDisabled(!isPlaying || isPaused);
    if (ImGui::Button(ICON_FA_PAUSE))
        SetPaused(true);
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Pause (F6)");
    ImGui::BeginDisabled(!isPlaying);
    if (ImGui::Button(ICON_FA_FORWARD_STEP))
        StepFrames(1);
    ImGui::SetItemTooltip("Pause and run one frame (F7)");
    if (ImGui::Button(ICON_FA_STOP))
        Stop();
    ImGui::SetItemTooltip("Stop and go back to the level as it was (Shift+F5)");
    ImGui::EndDisabled();
    if (isPlaying)
        ImGui::TextUnformatted(pState);
}

void RSE::Editor::RenderLevelStatus()
{
    // "Game1   Main *   Main.level.json" at the right end of the menu bar: the project (if one is open), the level's
    // name in bold, with '*' and in another color while it has unsaved changes, then its file.
    RS::Level* pLevel = GetLevel();
    if (!pLevel)
        return;

    const std::string& path = RS::SceneManager::Get()->GetActiveLevelPath();
    const std::string name = pLevel->GetName() + (m_HasUnsavedChanges ? " *" : "");
    const std::string file = path.empty() ? "(not saved)" : std::filesystem::path(path).filename().string();

    const ImGuiStyle& style = ImGui::GetStyle();
    const RS::Project* pProject = RS::Project::GetActive();
    const float projectWidth = pProject ? ImGui::CalcTextSize(pProject->name.c_str()).x + style.ItemSpacing.x * 2.f : 0.f;
    const float width = projectWidth + ImGui::CalcTextSize(name.c_str()).x + 1.f + style.ItemSpacing.x * 2.f + ImGui::CalcTextSize(file.c_str()).x;
    const float x = ImGui::GetWindowContentRegionMax().x - width - style.ItemSpacing.x;
    if (x > ImGui::GetCursorPosX())
        ImGui::SetCursorPosX(x);

    if (pProject)
    {
        ImGui::TextUnformatted(pProject->name.c_str());
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", pProject->filePath.c_str());
        ImGui::SameLine(0.f, style.ItemSpacing.x * 2.f);
    }
    Widgets::TextBold(name, m_HasUnsavedChanges ? Widgets::UnsavedChangesColor() : style.Colors[ImGuiCol_Text]);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", m_HasUnsavedChanges ? "Unsaved changes (Ctrl+S to save)." : "No unsaved changes.");
    ImGui::SameLine(0.f, style.ItemSpacing.x * 2.f);
    ImGui::TextDisabled("%s", file.c_str());
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", path.empty() ? "The level has not been saved yet (Ctrl+S)." : path.c_str());
}

void RSE::Editor::HandleGlobalShortcuts()
{
    const ImGuiIO& io = ImGui::GetIO();
    if (m_PendingLevelChange || RS::Input::Get()->IsListening())
        return;

    // While the game has the input, only the play controls. Read as the game does: ImGui gets no keys while the mouse is
    // locked.
    const std::shared_ptr<RS::Input> pInput = RS::Input::Get();
    const bool gameHasInput = m_GameHasInput;
    const auto isPressed = [&](ImGuiKey key, RS::Key gameKey)
        {
            return gameHasInput ? pInput->IsKeyClicked(gameKey, RS::Input::ActiveState::RISING_EDGE) : ImGui::IsKeyPressed(key, false);
        };

    // F focuses the selected entity from any window, but not while typing or while the right button flies the 3D camera
    // (W/A/S/D/Q/E).
    if (!gameHasInput && !io.WantTextInput && !io.KeyCtrl && !io.KeyAlt && !ImGui::IsMouseDown(ImGuiMouseButton_Right) && ImGui::IsKeyPressed(ImGuiKey_F, false))
        FocusSelection();

    const RS::SceneManager* pScene = RS::SceneManager::Get();
    if (isPressed(ImGuiKey_F5, RS::Key::F5))
    {
        if (gameHasInput ? (pInput->GetKeyMods(RS::Key::F5) & RS::Input::ModFlag::SHIFT) != 0 : io.KeyShift)
            Stop();
        else
            Play();
    }
    if (isPressed(ImGuiKey_F6, RS::Key::F6))
        SetPaused(!pScene->IsPaused());
    if (gameHasInput ? isPressed(ImGuiKey_F7, RS::Key::F7) : ImGui::IsKeyPressed(ImGuiKey_F7)) // Repeats while held.
        StepFrames(1);

    if (!io.KeyCtrl || gameHasInput)
        return;

    // Undo and redo, repeating while held. A text field being typed in has its own.
    if (!io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Z))
    {
        if (io.KeyShift)
            Redo();
        else
            Undo();
    }
    else if (!io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Y))
        Redo();
    else if (ImGui::IsKeyPressed(ImGuiKey_N, false))
        NewLevel();
    else if (ImGui::IsKeyPressed(ImGuiKey_O, false))
        OpenLevel();
    else if (ImGui::IsKeyPressed(ImGuiKey_S, false))
    {
        if (io.KeyShift)
            Defer([this]() { SaveLevelAs(); });
        else
            Defer([this]() { SaveLevel(); });
    }
}

void RSE::Editor::NewLevel(std::optional<RS::LevelDimension> dimension)
{
    RS::Level* pLevel = GetLevel();
    const RS::LevelDimension kind = dimension.value_or(pLevel ? pLevel->GetSettings().dimension : RS::LevelDimension::ThreeD);
    RequestLevelChange([kind]() { RS::SceneManager::Get()->NewLevel("Untitled").GetSettings().dimension = kind; });
}

void RSE::Editor::OpenLevel()
{
    // After the windows are drawn: the dialog blocks the frame.
    Defer([this]()
        {
            const std::string folder = RS::LevelSerializer::GetLevelsFolder();
            std::error_code ec;
            std::filesystem::create_directories(folder, ec);
            const std::string path = RS::CorePlatform::OpenFileDialog("Open Level", "Level files",
                std::string("*") + RS::LevelSerializer::FileExtension, folder);
            if (!path.empty())
                OpenLevel(path);
        });
}

void RSE::Editor::OpenLevel(const std::string& path)
{
    RequestLevelChange([this, path]()
        {
            if (!RS::SceneManager::Get()->LoadLevel(path))
            {
                // LoadLevel logged the error, which shows it as a toast. Forget a recent level that is gone.
                if (!std::filesystem::exists(RS::LevelSerializer::ResolvePath(path)))
                {
                    std::erase(m_RecentLevels, path);
                    SaveRecentLevels();
                }
                return;
            }
            OnLevelFileChanged();
            ImGui::InsertNotification({ ImGuiToastType_Success, "Opened the {} '{}'.",
                RS::SceneManager::Get()->IsEditingPrefab() ? "prefab" : "level", GetLevel()->GetName() });
        });
}

bool RSE::Editor::SaveLevel()
{
    RS::SceneManager* pScene = RS::SceneManager::Get();
    if (pScene->IsPlaying())
    {
        ImGui::InsertNotification({ ImGuiToastType_Warning, "Stop the game to save the level." });
        return false;
    }
    if (pScene->GetActiveLevelPath().empty())
        return SaveLevelAs();

    // Saving is not a step of the history: what the user did before is one, and what saving changes is not.
    m_History.Commit();
    if (!pScene->SaveActiveLevel())
        return false; // Logged, so shown as a toast.
    m_History.AdoptLiveState();
    OnLevelFileChanged();
    ImGui::InsertNotification({ ImGuiToastType_Success, "Saved the {} '{}'.", pScene->IsEditingPrefab() ? "prefab" : "level", GetLevel()->GetName() });
    return true;
}

bool RSE::Editor::SaveLevelAs()
{
    RS::Level* pLevel = GetLevel();
    if (!pLevel)
        return false;
    if (RS::SceneManager::Get()->IsPlaying())
    {
        ImGui::InsertNotification({ ImGuiToastType_Warning, "Stop the game to save the level." });
        return false;
    }

    const bool isPrefab = RS::SceneManager::Get()->IsEditingPrefab();
    const std::string folder = isPrefab ? RS::Prefabs::GetFolder() : RS::LevelSerializer::GetLevelsFolder();
    const std::string extension = isPrefab ? RS::Prefabs::FileExtension : RS::LevelSerializer::FileExtension;
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    const std::string path = RS::CorePlatform::SaveFileDialog(isPrefab ? "Save Prefab As" : "Save Level As", isPrefab ? "Prefab files" : "Level files",
        "*" + extension, folder, pLevel->GetName() + extension);
    if (path.empty())
        return false;

    // A level is named after its file. That rename is part of saving, not a step of the history.
    m_History.Commit();
    const std::string resolved = RS::LevelSerializer::ResolvePath(path);
    const std::string previousName = pLevel->GetName();
    pLevel->SetName(RS::LevelSerializer::GetLevelNameFromPath(resolved));
    if (!RS::SceneManager::Get()->SaveActiveLevel(resolved))
    {
        pLevel->SetName(previousName);
        return false;
    }
    m_History.AdoptLiveState();
    OnLevelFileChanged();
    ImGui::InsertNotification({ ImGuiToastType_Success, "Saved the level '{}'.", pLevel->GetName() });
    return true;
}

void RSE::Editor::RequestLevelChange(std::function<void()> action)
{
    if (m_PendingLevelChange)
        return; // Already asking about another change.
    if (RS::SceneManager::Get()->IsPlaying())
    {
        // Not now: windows may be drawing the level.
        Defer([this, action = std::move(action)]() mutable
            {
                StopPlay();
                RequestLevelChange(std::move(action));
            });
        return;
    }

    if (!RS::SceneManager::Get()->HasUnsavedChanges())
    {
        Defer(std::move(action));
        return;
    }
    m_PendingLevelChange = std::move(action);
    m_OpenUnsavedChangesPopup = true;
}

void RSE::Editor::InterceptClose()
{
    std::shared_ptr<RS::Display> pDisplay = RS::Display::Get();
    const bool escape = RS::Input::Get()->IsKeyPressed(RS::Key::ESCAPE);
    if (!escape)
        m_EscapeHandled = false;
    if (m_CloseConfirmed || !pDisplay->ShouldClose())
        return;

    const bool isPlaying = RS::SceneManager::Get()->IsPlaying();
    if (escape && (isPlaying || m_EscapeHandled))
    {
        // The input changes hands after this frame's update (UpdateGameInput), so the game sees the key too.
        m_EscapeHandled = true;
        TakeInputBack();
        pDisplay->CancelClose();
        return;
    }
    if (escape && m_IsEscapeForImGui)
    {
        m_EscapeHandled = true;
        pDisplay->CancelClose();
        return;
    }
    if (isPlaying)
        StopPlay();

    if (m_PendingLevelChange)
    {
        pDisplay->CancelClose(); // Already asking (Escape while the popup is open lands here too).
        return;
    }
    if (!RS::SceneManager::Get()->HasUnsavedChanges())
        return;

    pDisplay->CancelClose();
    RequestClose();
}

void RSE::Editor::RequestClose()
{
    // Not Display::Close directly: the main loop could end before InterceptClose sees it.
    RequestLevelChange([this]()
        {
            m_CloseConfirmed = true;
            RS::Display::Get()->Close();
        });
}

void RSE::Editor::RenderUnsavedChangesPopup()
{
    if (m_OpenUnsavedChangesPopup)
    {
        ImGui::OpenPopup(s_UnsavedChangesPopupName);
        m_OpenUnsavedChangesPopup = false;
    }

    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(s_UnsavedChangesPopupName, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;

    RS::Level* pLevel = GetLevel();
    ImGui::Text("The level '%s' has unsaved changes.", pLevel ? pLevel->GetName().c_str() : "");
    ImGui::Text("Save them first?");
    ImGui::Spacing();

    bool close = false;
    std::function<void()> action;
    if (ImGui::Button("Save", ImVec2(100.f, 0.f)))
    {
        if (SaveLevel())
            action = std::move(m_PendingLevelChange);
        close = true; // Not saved (cancelled or failed): drop the change too, so nothing is lost.
    }
    ImGui::SameLine();
    if (ImGui::Button("Don't Save", ImVec2(100.f, 0.f)))
    {
        action = std::move(m_PendingLevelChange);
        close = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(100.f, 0.f)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        close = true;

    if (close)
    {
        m_PendingLevelChange = nullptr;
        ImGui::CloseCurrentPopup();
        if (action)
            Defer(std::move(action));
    }
    ImGui::EndPopup();
}

bool RSE::Editor::SetProjectSettings(const ProjectSettings& settings, std::string* pError)
{
    std::string error = "No project is open.";
    if (const RS::Project* pProject = RS::Project::GetActive())
    {
        RS::Project changed = *pProject;
        settings.WriteTo(changed);
        if (RS::Project::ChangeActive(changed, &error))
            return true;
    }
    RS_LOG_ERROR("{}", error);
    if (pError)
        *pError = error;
    return false;
}

void RSE::Editor::RequestBuild()
{
    // The files are built, so the level that is open is saved first.
    RequestLevelChange([this]()
        {
            std::string error;
            if (!StartBuild("", &error))
                ImGui::InsertNotification({ ImGuiToastType_Error, "{}", error });
        });
}

bool RSE::Editor::StartBuild(const std::string& outputFolder, std::string* pError)
{
    const RS::Project* pProject = RS::Project::GetActive();
    if (!pProject)
    {
        if (pError)
            *pError = "No project is open.";
        return false;
    }
    if (!RS::GameBuilder::StartBuild(m_BuildJob, *pProject, RS_ENGINE_ROOT "/", outputFolder.empty() ? BuildWindow::GetOutputFolder() : outputFolder, pError))
        return false;
    m_IsBuildOfEditor = false;
    m_WasBuilding = true;
    return true;
}

bool RSE::Editor::StartNewGame(const std::string& name, std::string* pError)
{
    if (!RS::GameBuilder::StartNewGame(m_BuildJob, RS_ENGINE_ROOT "/", name, pError))
        return false;
    m_IsBuildOfEditor = true;
    m_WasBuilding = true;
    return true;
}

void RSE::Editor::UpdateBuild()
{
    if (!m_WasBuilding || m_BuildJob.IsRunning())
        return;
    m_WasBuilding = false;
    const RS::BuildJob::Status status = m_BuildJob.GetStatus();
    if (status.state == RS::BuildJob::State::Succeeded)
    {
        RS_LOG_INFO("{}: {}", status.title, status.result);
        ImGui::InsertNotification({ ImGuiToastType_Success, "{} succeeded.", status.title });
    }
    else if (status.state == RS::BuildJob::State::Failed)
        RS_LOG_ERROR("{} failed at \"{}\": {}", status.title, status.step, status.error); // A toast too.
}

void RSE::Editor::ShowWindow(const std::string& name)
{
    for (EditorWindow* pWindow : m_EditorWindows)
    {
        if (pWindow->GetName() != name)
            continue;
        pWindow->GetEnable() = true;
        // It may be drawn for the first time this frame.
        Defer([name]() { ImGui::SetWindowFocus(name.c_str()); });
    }
}

void RSE::Editor::RenderNewGamePopup()
{
    if (std::exchange(m_OpenNewGamePopup, false))
    {
        m_NewGameName.clear();
        ImGui::OpenPopup(s_NewGamePopupName);
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal(s_NewGamePopupName, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;

    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.f);
    ImGui::TextWrapped("Makes a project in %s with a level, code to start from and an editor of its own, and compiles that editor.", RS::GameTemplate::GamesFolder);
    ImGui::Spacing();
    if (ImGui::IsWindowAppearing())
        ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 30.f);
    const bool isEntered = Widgets::InputString("##Name", m_NewGameName, ImGuiInputTextFlags_EnterReturnsTrue, "Name");
    std::string error;
    const bool isValid = RS::GameTemplate::CheckName(RS_ENGINE_ROOT "/", m_NewGameName, &error);
    // One that needs two lines must not move the buttons.
    const float bottom = ImGui::GetCursorPosY() + ImGui::GetTextLineHeightWithSpacing() * 3.f;
    if (!isValid && !m_NewGameName.empty())
        ImGui::TextColored(ImVec4(1.f, 0.45f, 0.4f, 1.f), "%s", error.c_str());
    ImGui::SetCursorPosY(bottom);
    ImGui::PopTextWrapPos();

    ImGui::BeginDisabled(!isValid);
    if (ImGui::Button("Create", ImVec2(100.f, 0.f)) || (isEntered && isValid))
    {
        if (StartNewGame(m_NewGameName, &error))
        {
            ShowWindow(BuildWindow::Name);
            ImGui::CloseCurrentPopup();
        }
        else
            ImGui::InsertNotification({ ImGuiToastType_Error, "{}", error });
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(100.f, 0.f)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void RSE::Editor::OnLevelFileChanged()
{
    m_HasUnsavedChanges = false;

    const std::string& activePath = RS::SceneManager::Get()->GetActiveLevelPath();
    if (activePath.empty())
        return;

    const std::string path = ToAbsolutePath(activePath);
    if (RS::Prefabs::IsPrefabFile(path))
        return; // The next start opens the level.
    m_LevelBeforePrefab = path;
    std::erase(m_RecentLevels, path);
    m_RecentLevels.insert(m_RecentLevels.begin(), path);
    if (m_RecentLevels.size() > s_MaxRecentLevels)
        m_RecentLevels.resize(s_MaxRecentLevels);

    // Saved right away, so a crash still reopens this level.
    m_PersistentData["Level"]["LastPath"] = path;
    SaveRecentLevels();
    SavePersistentData();
}

void RSE::Editor::LoadRecentLevels()
{
    // One string, paths separated by '|' (not allowed in Windows paths).
    const std::string recent = m_PersistentData["Level"].Fetch("Recent", "");
    m_RecentLevels.clear();
    size_t start = 0;
    while (start < recent.size())
    {
        size_t end = recent.find('|', start);
        if (end == std::string::npos)
            end = recent.size();
        if (end > start && m_RecentLevels.size() < s_MaxRecentLevels)
            m_RecentLevels.push_back(recent.substr(start, end - start));
        start = end + 1;
    }
}

void RSE::Editor::SaveRecentLevels()
{
    std::string recent;
    for (const std::string& path : m_RecentLevels)
        recent += (recent.empty() ? "" : "|") + path;
    m_PersistentData["Level"]["Recent"] = recent;
}

void RSE::Editor::RegisterEditorWindows()
{
    RegisterEditorWindow<Hierarchy>(Hierarchy::Name, true);
    m_pCanvas = static_cast<Canvas*>(RegisterEditorWindow<Canvas>("Canvas", true));
    m_pGameView = static_cast<GameView*>(RegisterEditorWindow<GameView>(GameView::Name, true));
    RegisterEditorWindow<Properties>(Properties::Name, true);
    RegisterEditorWindow<ConsoleInspector>("Console Inspector");
    RegisterEditorWindow<LifetimeTracker>("Lifetime Tracker");
    RegisterEditorWindow<HistoryWindow>(HistoryWindow::Name);
    RegisterEditorWindow<InputWindow>(InputWindow::Name);
    RegisterEditorWindow<PhysicsWindow>(PhysicsWindow::Name);
    RegisterEditorWindow<ProjectWindow>(ProjectWindow::Name);
    RegisterEditorWindow<BuildWindow>(BuildWindow::Name);
    m_pMaterials = static_cast<MaterialsWindow*>(RegisterEditorWindow<MaterialsWindow>(MaterialsWindow::Name));
    m_pAssets = static_cast<AssetsWindow*>(RegisterEditorWindow<AssetsWindow>(AssetsWindow::Name, true));

    for (EditorWindow* pWindow : m_EditorWindows)
        pWindow->GetEnable() = m_PersistentData["Windows"][pWindow->GetName()].Fetch("Active", pWindow->GetEnable());
}

void RSE::Editor::SetupDefaultLayout(ImGuiID dockspaceId)
{
    // The first time the Hierarchy and Properties windows exist (no saved settings for them), dock them left and right
    // of the canvas. After that ImGui remembers where the user put them.
    static bool s_Checked = false;
    if (s_Checked)
        return;
    s_Checked = true;

    if (ImGui::FindWindowSettingsByID(ImHashStr(Hierarchy::Name)) || ImGui::FindWindowSettingsByID(ImHashStr(Properties::Name)))
    {
        m_DockAssets = !ImGui::FindWindowSettingsByID(ImHashStr(AssetsWindow::Name));
        return;
    }

    // Rebuild the dock space: the saved layout is not built yet on the first frame, so its nodes cannot be split.
    // Windows that were docked elsewhere float until the user docks them again.
    ImGui::DockBuilderRemoveNode(dockspaceId);
    ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspaceId, ImGui::GetMainViewport()->WorkSize);

    ImGuiID centerId = dockspaceId;
    ImGuiID leftId = 0, rightId = 0, bottomId = 0;
    ImGui::DockBuilderSplitNode(centerId, ImGuiDir_Left, 0.18f, &leftId, &centerId);
    ImGui::DockBuilderSplitNode(centerId, ImGuiDir_Right, 0.25f, &rightId, &centerId);
    ImGui::DockBuilderSplitNode(centerId, ImGuiDir_Down, 0.3f, &bottomId, &centerId);
    ImGui::DockBuilderDockWindow(AssetsWindow::Name, bottomId);
    ImGui::DockBuilderDockWindow(Hierarchy::Name, leftId);
    ImGui::DockBuilderDockWindow(Properties::Name, rightId);
    ImGui::DockBuilderDockWindow("Canvas", centerId);
    ImGui::DockBuilderDockWindow(GameView::Name, centerId);
    ImGui::DockBuilderFinish(dockspaceId);
}

void RSE::Editor::DockAssetsWindow(ImGuiID dockspaceId)
{
    // After the first frames, when the windows are in their nodes.
    if (!m_DockAssets || m_DockTabRestoreFrames > 0)
        return;
    m_DockAssets = false;
    const ImGuiWindow* pCanvas = ImGui::FindWindowByName("Canvas");
    const ImGuiDockNode* pNode = pCanvas ? pCanvas->DockNode : nullptr;
    if (!pNode || ImGui::DockNodeGetRootNode(const_cast<ImGuiDockNode*>(pNode))->ID != dockspaceId)
        return; // It floats, and can be docked by hand.
    ImGuiID bottomId = 0, topId = 0;
    ImGui::DockBuilderSplitNode(pNode->ID, ImGuiDir_Down, 0.3f, &bottomId, &topId);
    ImGui::DockBuilderDockWindow(AssetsWindow::Name, bottomId);
    ImGui::DockBuilderFinish(dockspaceId);
}

void RSE::Editor::SaveSelectedDockTabs()
{
    // Called at the start of the first frame, after imgui.ini built the dock nodes and before any window is submitted.
    static bool s_Saved = false;
    if (s_Saved)
        return;
    s_Saved = true;

    for (const ImGuiStorage::ImGuiStoragePair& pair : GImGui->DockContext.Nodes.Data)
        if (const ImGuiDockNode* pNode = static_cast<const ImGuiDockNode*>(pair.val_p); pNode && pNode->SelectedTabId)
            m_SavedDockTabs.emplace_back(pNode->ID, pNode->SelectedTabId);
}

void RSE::Editor::RestoreSelectedDockTabs()
{
    // Every window takes focus on the frame it first appears, and focusing a docked window selects its tab. At startup each
    // dock node would therefore show the window submitted last (and save that) instead of the tab selected when the editor
    // closed. Select the saved tabs again for the first frames, until the windows are in their nodes' tab bars.
    if (m_DockTabRestoreFrames <= 0)
        return;
    --m_DockTabRestoreFrames;

    ImGuiContext& g = *GImGui;
    ImGuiWindow* pFocus = nullptr;
    for (const auto& [nodeId, tabId] : m_SavedDockTabs)
    {
        ImGuiDockNode* pNode = ImGui::DockContextFindNodeByID(&g, nodeId);
        if (!pNode)
            continue;

        for (ImGuiWindow* pWindow : pNode->Windows)
        {
            if (pWindow->TabId != tabId)
                continue;

            pNode->SelectedTabId = tabId;
            if (pNode->TabBar)
                pNode->TabBar->SelectedTabId = pNode->TabBar->NextSelectedTabId = tabId;
            // The focused window's tab is selected in its node every frame, so focus one of the saved tabs (the canvas if it is one).
            if (!pFocus || pNode->IsCentralNode())
                pFocus = pWindow;
        }
    }

    if (pFocus)
        ImGui::FocusWindow(pFocus);
    if (m_DockTabRestoreFrames == 0)
        m_SavedDockTabs.clear();
}

RS::Level* RSE::Editor::GetLevel()
{
    return RS::SceneManager::Get()->GetActiveLevel();
}

RS::LayerId RSE::Editor::GetTargetLayer()
{
    RS::Level* pLevel = GetLevel();
    if (!pLevel)
        return RS::InvalidLayerId;

    if (m_Selection.kind == EditorSelection::Kind::Layer && pLevel->GetLayer(m_Selection.layer))
        return m_Selection.layer;
    if (m_Selection.kind == EditorSelection::Kind::Entity && pLevel->IsValid(m_Selection.entity))
        return pLevel->GetLayerOf(m_Selection.entity);
    if (pLevel->GetLayers().empty())
        return pLevel->CreateLayer("Default");
    return pLevel->GetLayers().front().id;
}

RS::ECS::Entity RSE::Editor::GetDefaultParent()
{
    const RS::Level* pLevel = GetLevel();
    if (pLevel && RS::SceneManager::Get()->IsEditingPrefab())
    {
        for (const RS::Layer& layer : pLevel->GetLayers())
        {
            if (!layer.roots.empty())
                return layer.roots.front();
        }
    }
    return RS::ECS::NullEntity;
}

RS::ECS::Entity RSE::Editor::AddPrefab(const std::string& prefab, RS::ECS::Entity parent, std::optional<glm::vec3> worldPosition)
{
    RS::Level* pLevel = GetLevel();
    if (!pLevel)
        return RS::ECS::NullEntity;
    if (parent.IsNull())
        parent = GetDefaultParent();
    const RS::LayerId layer = parent.IsNull() ? GetTargetLayer() : RS::InvalidLayerId;
    std::optional<glm::vec3> position;
    if (worldPosition)
    {
        const RS::WorldTransformComponent* pParentWorld = pLevel->GetRegistry().TryGet<RS::WorldTransformComponent>(parent);
        position = glm::vec3(glm::inverse(pParentWorld ? pParentWorld->matrix : glm::mat4(1.f)) * glm::vec4(*worldPosition, 1.f));
    }
    const RS::ECS::Entity entity = RS::Prefabs::Instantiate(*pLevel, prefab, layer, parent, position);
    if (entity)
        m_Selection.SelectEntity(entity);
    return entity;
}

void RSE::Editor::DrawAddPrefabMenu(RS::ECS::Entity parent, std::optional<glm::vec3> worldPosition)
{
    if (!ImGui::BeginMenu(ICON_FA_CUBES " Add Prefab"))
        return;
    static std::vector<std::string> s_Prefabs; // Read each time the menu is opened.
    if (ImGui::IsWindowAppearing())
        s_Prefabs = RS::Prefabs::ListFiles();
    for (const std::string& prefab : s_Prefabs)
    {
        const std::string label = prefab.substr(0, prefab.size() - std::string(RS::Prefabs::FileExtension).size());
        if (ImGui::MenuItem(label.c_str()))
            Defer([this, prefab, parent, worldPosition]() { AddPrefab(prefab, parent, worldPosition); });
    }
    if (s_Prefabs.empty())
        ImGui::TextDisabled("There are none. Right-click an entity in the Hierarchy to create one.");
    ImGui::EndMenu();
}

void RSE::Editor::KeepSelection(const std::function<void()>& fn, const RS::AssetRenames* pRenames)
{
    std::vector<RS::EntityId> ids;
    if (GetLevel())
    {
        for (const RS::ECS::Entity entity : m_Selection.entities)
            ids.push_back(GetLevel()->GetId(entity));
    }
    const int32 layerIndex = GetLevel() && m_Selection.kind == EditorSelection::Kind::Layer ? GetLevel()->GetLayerIndex(m_Selection.layer) : -1;
    std::vector<nlohmann::json> windowStates;
    for (const EditorWindow* pWindow : m_EditorWindows)
        windowStates.push_back(pWindow->GetHistoryState());
    fn();
    if (pRenames && !pRenames->IsEmpty())
    {
        for (size_t i = 0; i < m_EditorWindows.size(); ++i)
        {
            m_EditorWindows[i]->RenameAssets(*pRenames);
            m_EditorWindows[i]->RenameInHistoryState(windowStates[i], *pRenames);
        }
    }
    RS::Level* pLevel = GetLevel();
    if (m_LevelGeneration != RS::SceneManager::Get()->GetLevelGeneration())
    {
        // The same level: the windows keep their views of it.
        m_LevelGeneration = RS::SceneManager::Get()->GetLevelGeneration();
        for (size_t i = 0; i < m_EditorWindows.size(); ++i)
            if (!windowStates[i].is_null())
                m_EditorWindows[i]->SetHistoryState(windowStates[i]);
    }
    if (!ids.empty())
    {
        std::vector<RS::ECS::Entity> entities;
        for (const RS::EntityId id : ids)
        {
            if (const RS::ECS::Entity entity = pLevel->Resolve(RS::EntityRef{ id }))
                entities.push_back(entity);
        }
        m_Selection.SelectEntities(entities);
    }
    else if (layerIndex >= 0 && layerIndex < (int32)pLevel->GetLayers().size())
        m_Selection.SelectLayer(pLevel->GetLayers()[layerIndex].id);
}

void RSE::Editor::CreatePrefab(RS::ECS::Entity entity)
{
    RS::Level* pLevel = GetLevel();
    if (!pLevel || !pLevel->IsValid(entity))
        return;
    const std::string folder = RS::Prefabs::GetFolder();
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    const std::string path = RS::CorePlatform::SaveFileDialog("Create Prefab", "Prefab files", std::string("*") + RS::Prefabs::FileExtension,
        folder, pLevel->GetEntityName(entity) + RS::Prefabs::FileExtension);
    if (!path.empty())
        CreatePrefab(entity, path);
}

bool RSE::Editor::CreatePrefab(RS::ECS::Entity entity, const std::string& path)
{
    bool isCreated = false;
    KeepSelection([&]()
        {
            std::string error;
            isCreated = RS::SceneManager::Get()->CreatePrefab(entity, path, &error);
            if (isCreated)
                ImGui::InsertNotification({ ImGuiToastType_Success, "Created the prefab '{}'.", RS::Prefabs::GetReference(path) });
            else
                ImGui::InsertNotification({ ImGuiToastType_Error, "{}", error.c_str() });
        });
    m_AssetLibrary.Refresh();
    return isCreated;
}

void RSE::Editor::UpdateAssets()
{
    m_AssetLibrary.Update();
    RS::SceneManager* pScene = RS::SceneManager::Get();
    for (const RS::AssetLibrary::Change& change : m_AssetLibrary.TakeChanges())
    {
        RS::Assets::Reload(change.asset);
        m_Thumbnails.Invalidate(change.asset);
        m_CheckPrefabs |= change.asset.kind == RS::AssetKind::Prefab;
        if (change.asset.kind == RS::AssetKind::Level || change.asset.kind == RS::AssetKind::Prefab)
        {
            const std::string& path = pScene->GetActiveLevelPath();
            m_CheckLevelFile |= !path.empty() && RS::Assets::GetKindOfFile(path) == change.asset.kind &&
                RS::Assets::NormalizeName(change.asset.kind, path) == RS::Assets::NormalizeName(change.asset.kind, change.asset.name);
        }
    }
    if ((!m_CheckPrefabs && !m_CheckLevelFile) || m_History.IsBusy() || ImGui::GetDragDropPayload())
        return;

    if (std::exchange(m_CheckPrefabs, false))
    {
        // Those that the editor saved itself are loaded as they are.
        bool isOutdated = false;
        for (const std::string& prefab : RS::Prefabs::ListFiles())
            isOutdated |= RS::Prefabs::IsOutdated(prefab);
        if (isOutdated)
            KeepSelection([pScene]() { pScene->ReloadPrefabs(); });
    }
    if (!std::exchange(m_CheckLevelFile, false) || !pScene->IsActiveFileChanged())
        return;
    const std::string path = pScene->GetActiveLevelPath();
    const std::string name = RS::LevelSerializer::GetLevelNameFromPath(path);
    if (pScene->HasUnsavedChanges())
    {
        ImGui::InsertNotification({ ImGuiToastType_Warning, "The file of '{}' was changed outside the editor. Saving replaces it with the level as it is here.", name });
        return;
    }
    bool isLoaded = false;
    KeepSelection([&]() { isLoaded = pScene->LoadLevel(path); });
    if (isLoaded)
        ImGui::InsertNotification({ ImGuiToastType_Info, "'{}' was changed outside the editor, and is loaded again.", name });
}

void RSE::Editor::ShowAsset(const RS::AssetId& asset)
{
    if (m_pAssets)
        m_pAssets->Show(asset);
}

RS::ECS::Entity RSE::Editor::PlaceAsset(const RS::AssetId& asset, const Placement& placement)
{
    RS::Level* pLevel = GetLevel();
    if (asset.kind == RS::AssetKind::Level)
    {
        OpenLevel(RS::Assets::FindFile(asset));
        return RS::ECS::NullEntity;
    }
    if (!pLevel || (!placement.parent.IsNull() && !pLevel->IsValid(placement.parent)))
        return RS::ECS::NullEntity;
    if (asset.kind == RS::AssetKind::Material)
    {
        if (!AssignMaterial(placement.parent, asset.name))
            ImGui::InsertNotification({ ImGuiToastType_Info, "A material needs an entity with a mesh. Drop it on one." });
        return RS::ECS::NullEntity;
    }

    const RS::ECS::Entity parent = placement.parent;
    if (parent.IsNull() && placement.layer != RS::InvalidLayerId)
        m_Selection.SelectLayer(placement.layer);
    std::optional<glm::vec3> world = placement.world;
    if (!world && parent.IsNull() && !placement.ui && m_pCanvas)
        world = m_pCanvas->GetCamera().GetFocus();
    const bool isUI = placement.ui || (!parent.IsNull() && pLevel->GetRegistry().Has<RS::UIElementComponent>(parent));
    const std::string label = RS::Assets::GetLabel(asset);
    RS::ECS::Registry& registry = pLevel->GetRegistry();
    RS::ECS::Entity entity;
    switch (asset.kind)
    {
    case RS::AssetKind::Texture:
    {
        glm::vec2 size(100.f);
        const bool isEngine = !RS::Assets::FindFile(asset).starts_with(RS::Assets::GetFolder(asset.kind));
        if (const auto pImage = RS::CorePlatform::LoadImageData(asset.name, RS::Format::RGBA8_UNORM, RS::CorePlatform::ImageFlag::NONE, isEngine);
            pImage && pImage->width > 0 && pImage->height > 0)
            size = glm::vec2(pImage->width, pImage->height);
        if (isUI)
        {
            // As large as the picture is, if that fits well on the screen.
            size = glm::max(glm::round(size * std::min(600.f / std::max(size.x, size.y), 1.f)), glm::vec2(1.f));
            entity = AddUI(UIKind::Image, parent, placement.ui, size);
            if (entity)
                registry.Get<RS::UIImageComponent>(entity).texture = asset.name;
        }
        else
        {
            entity = AddEntity(label, true, parent, world);
            if (entity)
            {
                RS::SpriteComponent& sprite = registry.Get<RS::SpriteComponent>(entity);
                sprite.size = size * (100.f / std::max(size.x, size.y));
                sprite.color = glm::vec4(1.f);
                sprite.texture = asset.name;
            }
        }
        break;
    }
    case RS::AssetKind::Mesh:
        entity = AddMeshEntity(label, asset.name, parent, world);
        if (entity)
            registry.Get<RS::MeshComponent>(entity).color = glm::vec4(1.f);
        break;
    case RS::AssetKind::Prefab:
        entity = AddPrefab(asset.name, parent, world);
        break;
    case RS::AssetKind::Sound:
        entity = AddEntity(label, false, parent, world);
        if (entity)
        {
            RS::SoundComponent sound = MakeDefaultSound();
            sound.file = asset.name;
            registry.Add<RS::SoundComponent>(entity) = sound;
        }
        break;
    case RS::AssetKind::Font:
        entity = isUI ? AddUI(UIKind::Text, parent, placement.ui) : AddText(parent, world);
        if (entity)
            registry.Get<RS::TextComponent>(entity).font = asset.name;
        break;
    default:
        break;
    }
    if (entity && asset.kind != RS::AssetKind::Prefab)
        pLevel->SetEntityName(entity, label);
    return entity;
}

bool RSE::Editor::AssignMaterial(RS::ECS::Entity entity, const std::string& material)
{
    RS::Level* pLevel = GetLevel();
    RS::MeshComponent* pMesh = pLevel && pLevel->IsValid(entity) ? pLevel->GetRegistry().TryGet<RS::MeshComponent>(entity) : nullptr;
    if (!pMesh)
        return false;
    pMesh->materials = { material };
    m_Selection.SelectEntity(entity);
    return true;
}

bool RSE::Editor::MoveAsset(const RS::AssetId& asset, const std::string& newName, std::string* pError)
{
    if (m_pMaterials)
        m_pMaterials->SaveEdit();
    if (!RS::SceneManager::Get()->IsPlaying())
        m_History.Commit();
    RS::AssetRenames renames;
    bool isMoved = false;
    KeepSelection([&]() { isMoved = RS::AssetFiles::Move(asset, newName, pError, &renames); }, &renames);
    m_AssetLibrary.Refresh();
    if (!isMoved || renames.IsEmpty())
        return isMoved;

    m_Thumbnails.Clear();
    const auto renamePath = [&](std::string& path) { path = ToAbsolutePath(renames.FindPath(path).value_or(path)); };
    for (std::string& path : m_RecentLevels)
        renamePath(path);
    renamePath(m_LevelBeforePrefab);
    std::string lastLevel = m_PersistentData["Level"].Fetch("LastPath", "");
    renamePath(lastLevel);
    m_PersistentData["Level"]["LastPath"] = lastLevel;
    SaveRecentLevels();
    SavePersistentData();

    m_History.RenameAssets(renames);
    m_History.AdoptLiveState();
    return true;
}

bool RSE::Editor::DeleteAsset(const RS::AssetId& asset, std::string* pError)
{
    if (m_pMaterials)
        m_pMaterials->SaveEdit();
    const bool isDeleted = RS::AssetFiles::Delete(asset, pError);
    m_AssetLibrary.Refresh();
    return isDeleted;
}

std::vector<RS::AssetId> RSE::Editor::ImportAssets(const RS::AssetFiles::ImportPlan& plan, RS::AssetFiles::ExistingFiles existing,
    std::vector<std::string>* pErrors)
{
    std::vector<RS::AssetId> imported = RS::AssetFiles::Import(plan, existing, pErrors);
    m_AssetLibrary.Refresh();
    return imported;
}

void RSE::Editor::OpenPrefab(const std::string& path)
{
    const RS::SceneManager* pScene = RS::SceneManager::Get();
    if (!pScene->IsEditingPrefab())
        m_LevelBeforePrefab = pScene->GetActiveLevelPath();
    OpenLevel(path);
}

void RSE::Editor::LeavePrefab()
{
    if (CanLeavePrefab())
        OpenLevel(m_LevelBeforePrefab);
}

void RSE::Editor::ChangeOverrides(RS::ECS::Entity root, const RS::PrefabChange& change, bool apply)
{
    Defer([this, root, change, apply]()
        {
            KeepSelection([&]()
                {
                    if (!apply)
                    {
                        RS::Prefabs::Revert(*GetLevel(), root, change);
                        return;
                    }
                    std::string error;
                    if (RS::SceneManager::Get()->ApplyPrefab(root, change, &error))
                        ImGui::InsertNotification({ ImGuiToastType_Success, "The prefab was changed." });
                    else
                        ImGui::InsertNotification({ ImGuiToastType_Warning, "{}", error.c_str() });
                });
        });
}

RS::ECS::Entity RSE::Editor::AddEntity(const std::string& name, bool withSprite, RS::ECS::Entity parent, std::optional<glm::vec3> worldPosition)
{
    RS::Level* pLevel = GetLevel();
    if (!pLevel)
        return RS::ECS::NullEntity;
    if (parent.IsNull())
        parent = GetDefaultParent();

    const RS::LayerId layer = parent.IsNull() ? GetTargetLayer() : RS::InvalidLayerId;
    RS::ECS::Entity entity = pLevel->CreateEntity(name, layer, parent);
    if (!entity)
        return entity;

    RS::ECS::Registry& registry = pLevel->GetRegistry();
    if (worldPosition)
    {
        glm::mat4 parentWorld(1.f);
        if (const RS::WorldTransformComponent* pParentWorld = registry.TryGet<RS::WorldTransformComponent>(parent))
            parentWorld = pParentWorld->matrix;
        const glm::vec4 local = glm::inverse(parentWorld) * glm::vec4(*worldPosition, 1.f);
        registry.Get<RS::TransformComponent>(entity).position = glm::vec3(local);
    }

    if (withSprite)
    {
        // Spread the hues (golden ratio) so new sprites are easy to tell apart.
        const float hue = std::fmod(0.61803398875f * (float)m_CreatedEntityCount, 1.f);
        ImVec4 color(1.f, 1.f, 1.f, 1.f);
        ImGui::ColorConvertHSVtoRGB(hue, 0.55f, 0.9f, color.x, color.y, color.z);
        registry.Add<RS::SpriteComponent>(entity).color = glm::vec4(color.x, color.y, color.z, 1.f);
    }
    ++m_CreatedEntityCount;

    RS::TransformSystem::UpdateSubtree(registry, entity);
    m_Selection.SelectEntity(entity);
    return entity;
}

RS::ECS::Entity RSE::Editor::AddMeshEntity(const std::string& name, const std::string& mesh, RS::ECS::Entity parent, std::optional<glm::vec3> worldPosition)
{
    RS::ECS::Entity entity = AddEntity(name, false, parent, worldPosition);
    if (!entity)
        return entity;

    RS::ECS::Registry& registry = GetLevel()->GetRegistry();
    // As large as a new sprite, 100. Built-in meshes are 1 unit across, and files are in any unit. Same hue spread as new
    // sprites.
    float extent = 1.f;
    if (const std::shared_ptr<const RS::MeshAsset> pMesh = mesh.starts_with('@') ? nullptr : RS::ColliderMeshes::Get(mesh))
    {
        const glm::vec3 size = pMesh->boundsMax - pMesh->boundsMin;
        if (const float largest = std::max({ size.x, size.y, size.z }); largest > 0.f)
            extent = largest;
    }
    registry.Get<RS::TransformComponent>(entity).scale = glm::vec3(100.f / extent);
    const float hue = std::fmod(0.61803398875f * (float)m_CreatedEntityCount, 1.f);
    ImVec4 color(1.f, 1.f, 1.f, 1.f);
    ImGui::ColorConvertHSVtoRGB(hue, 0.45f, 0.95f, color.x, color.y, color.z);
    RS::MeshComponent& component = registry.Add<RS::MeshComponent>(entity);
    component.mesh = mesh;
    component.color = glm::vec4(color.x, color.y, color.z, 1.f);
    RS::TransformSystem::UpdateSubtree(registry, entity);
    return entity;
}

RS::ECS::Entity RSE::Editor::AddCamera(RS::ECS::Entity parent)
{
    const RS::ECS::Entity entity = AddEntity("Camera", false, parent);
    if (!entity)
        return entity;

    RS::ECS::Registry& registry = GetLevel()->GetRegistry();
    const RS::LevelDimension dimension = GetLevel()->GetSettings().dimension;
    registry.Add<RS::CameraComponent>(entity) = RS::MakeDefaultCamera(dimension);
    if (parent.IsNull())
    {
        const bool is2D = dimension == RS::LevelDimension::TwoD;
        if (m_pCanvas && m_pCanvas->Is2D() == is2D)
            m_pCanvas->AlignCameraToView(entity);
        else
        {
            // The Canvas shows the level as the other kind: start in front of the origin.
            registry.Get<RS::TransformComponent>(entity).position = glm::vec3(0.f, 0.f, 1000.f);
            RS::TransformSystem::UpdateSubtree(registry, entity);
        }
    }
    return entity;
}

RS::ECS::Entity RSE::Editor::AddLight(RS::LightType type, RS::ECS::Entity parent, std::optional<glm::vec3> worldPosition)
{
    const RS::LightComponent light = MakeDefaultLight(type);
    if (parent.IsNull())
    {
        // Above the place, so it lights what is there.
        if (!worldPosition && m_pCanvas)
            worldPosition = m_pCanvas->GetCamera().GetFocus();
        worldPosition = worldPosition.value_or(glm::vec3(0.f)) + glm::vec3(0.f, light.range * 0.25f, 0.f);
    }
    const char* pName = type == RS::LightType::Directional ? "Sun" : type == RS::LightType::Point ? "Point Light" : "Spot Light";
    const RS::ECS::Entity entity = AddEntity(pName, false, parent, worldPosition);
    if (!entity)
        return entity;
    RS::ECS::Registry& registry = GetLevel()->GetRegistry();
    registry.Add<RS::LightComponent>(entity) = light;
    if (type != RS::LightType::Point)
        registry.Get<RS::TransformComponent>(entity).rotation = type == RS::LightType::Spot ? glm::vec3(-90.f, 0.f, 0.f) : glm::vec3(-55.f, 30.f, 0.f);
    RS::TransformSystem::UpdateSubtree(registry, entity);
    return entity;
}

RS::LightComponent RSE::Editor::MakeDefaultLight(RS::LightType type) const
{
    RS::LightComponent light;
    light.type = type;
    light.intensity = type == RS::LightType::Directional ? 1.f : 4.f; // The light of the others gets weaker with the distance.
    if (m_pCanvas)
        light.range = std::max(std::round(m_pCanvas->GetCamera().GetVisibleHeight()), 1.f);
    return light;
}

RS::SoundComponent RSE::Editor::MakeDefaultSound() const
{
    RS::SoundComponent sound;
    if (m_pCanvas)
    {
        sound.maxDistance = std::max(std::round(m_pCanvas->GetCamera().GetVisibleHeight()), 1.f);
        sound.minDistance = sound.maxDistance * 0.1f;
    }
    return sound;
}

void RSE::Editor::DrawAddLightMenu(RS::ECS::Entity parent, std::optional<glm::vec3> worldPosition)
{
    if (!ImGui::BeginMenu(ICON_FA_LIGHTBULB " Add Light"))
        return;
    for (const auto& [pLabel, type] : { std::pair{ ICON_FA_SUN " Directional", RS::LightType::Directional },
        std::pair{ ICON_FA_LIGHTBULB " Point", RS::LightType::Point }, std::pair{ ICON_FA_LIGHTBULB " Spot", RS::LightType::Spot } })
    {
        if (ImGui::MenuItem(pLabel))
            Defer([this, type = type, parent, worldPosition]() { AddLight(type, parent, worldPosition); });
    }
    ImGui::EndMenu();
}

RS::TextComponent RSE::Editor::MakeDefaultText() const
{
    RS::TextComponent text;
    if (m_pCanvas)
    {
        const float height = m_pCanvas->GetCamera().GetVisibleHeight();
        text.size = height > 100.f ? std::round(height * 0.05f) : height * 0.05f;
        text.wrapWidth = text.size * 12.f;
    }
    return text;
}

RS::ECS::Entity RSE::Editor::AddText(RS::ECS::Entity parent, std::optional<glm::vec3> worldPosition)
{
    if (parent.IsNull() && !worldPosition && m_pCanvas)
        worldPosition = m_pCanvas->GetCamera().GetFocus();
    const RS::ECS::Entity entity = AddEntity("Text", false, parent, worldPosition);
    if (entity)
        GetLevel()->GetRegistry().Add<RS::TextComponent>(entity) = MakeDefaultText();
    return entity;
}

RS::ECS::Entity RSE::Editor::AddUI(UIKind kind, RS::ECS::Entity parent, std::optional<glm::vec2> point, std::optional<glm::vec2> size)
{
    const char* pName = kind == UIKind::Panel ? "Panel" : kind == UIKind::Image ? "Image" : kind == UIKind::Text ? "Text" : kind == UIKind::Button ? "Button"
        : kind == UIKind::ProgressBar ? "Progress Bar" : "Group";
    const RS::ECS::Entity entity = AddEntity(pName, false, parent);
    if (!entity)
        return entity;

    RS::Level& level = *GetLevel();
    RS::ECS::Registry& registry = level.GetRegistry();
    RS::UIElementComponent element;
    switch (kind)
    {
    case UIKind::Panel: // Covers what is behind it.
        element.anchorMin = glm::vec2(0.f);
        element.anchorMax = glm::vec2(1.f);
        element.size = glm::vec2(0.f);
        element.blocksInput = true;
        registry.Add<RS::UIImageComponent>(entity).color = glm::vec4(0.f, 0.f, 0.f, 0.6f);
        break;
    case UIKind::Image:
        element.size = glm::vec2(200.f);
        registry.Add<RS::UIImageComponent>(entity);
        break;
    case UIKind::Text:
        element.size = glm::vec2(400.f, 60.f);
        registry.Add<RS::TextComponent>(entity);
        break;
    case UIKind::Button:
    {
        element.size = glm::vec2(360.f, 80.f);
        registry.Add<RS::UIImageComponent>(entity).color = glm::vec4(0.16f, 0.2f, 0.3f, 1.f);
        registry.Add<RS::UIButtonComponent>(entity);
        const RS::ECS::Entity label = level.CreateEntity("Label", RS::InvalidLayerId, entity);
        RS::UIElementComponent& labelElement = registry.Add<RS::UIElementComponent>(label);
        labelElement.anchorMin = glm::vec2(0.f);
        labelElement.anchorMax = glm::vec2(1.f);
        labelElement.size = glm::vec2(0.f);
        RS::TextComponent& text = registry.Add<RS::TextComponent>(label);
        text.text = "Button";
        text.size = 40.f;
        break;
    }
    case UIKind::ProgressBar:
        element.size = glm::vec2(400.f, 30.f);
        registry.Add<RS::UIImageComponent>(entity).color = glm::vec4(0.1f, 0.1f, 0.12f, 0.8f);
        registry.Add<RS::UIProgressBarComponent>(entity).value = 0.5f;
        break;
    default:
        element.size = glm::vec2(400.f);
        break;
    }
    if (size)
        element.size = *size;
    registry.Add<RS::UIElementComponent>(entity) = element;

    if (point && kind != UIKind::Panel)
    {
        const RS::UILayout layout = UIEditing::MakeLayout(level);
        if (const RS::UILayout::Item* pItem = layout.Find(entity))
        {
            const glm::vec2 min = glm::round(*point - element.size * 0.5f);
            RS::UIElementComponent& placed = registry.Get<RS::UIElementComponent>(entity);
            RS::UI::SetRect(placed, pItem->parentRect, { min, min + element.size });
            placed.position = glm::round(placed.position);
        }
    }
    if (m_pCanvas)
        m_pCanvas->ShowUI();
    return entity;
}

void RSE::Editor::DrawAddUIItems(RS::ECS::Entity parent, std::optional<glm::vec2> point)
{
    for (const auto& [pLabel, kind, pTooltip] : {
        std::tuple{ ICON_FA_FONT " Text", UIKind::Text, "" },
        std::tuple{ ICON_FA_SQUARE " Image", UIKind::Image, "" },
        std::tuple{ ICON_FA_HAND_POINTER " Button", UIKind::Button, "An image with a label. Give it an Action that the game asks for." },
        std::tuple{ ICON_FA_BARS_PROGRESS " Progress Bar", UIKind::ProgressBar, "" },
        std::tuple{ ICON_FA_WINDOW_MAXIMIZE " Panel", UIKind::Panel, "Fills its parent and blocks what is behind it, such as the background of a menu." },
        std::tuple{ ICON_FA_OBJECT_GROUP " Group", UIKind::Group, "Shows nothing itself. What is in it moves and hides together." } })
    {
        if (ImGui::MenuItem(pLabel))
            Defer([this, kind = kind, parent, point]() { AddUI(kind, parent, point); });
        if (*pTooltip)
            ImGui::SetItemTooltip("%s", pTooltip);
    }
}

void RSE::Editor::DrawAddUIMenu(RS::ECS::Entity parent, std::optional<glm::vec3> worldPosition)
{
    if (!ImGui::BeginMenu(ICON_FA_FONT " Add Text or UI"))
        return;
    if (ImGui::MenuItem(ICON_FA_FONT " Text in the World"))
        Defer([this, parent, worldPosition]() { AddText(parent, worldPosition); });
    ImGui::SeparatorText("On the Screen");
    DrawAddUIItems(parent);
    ImGui::EndMenu();
}

void RSE::Editor::ShowMaterial(const std::string& material)
{
    if (m_pMaterials)
        m_pMaterials->Show(material);
}

RS::LayerId RSE::Editor::AddLayer()
{
    RS::Level* pLevel = GetLevel();
    if (!pLevel)
        return RS::InvalidLayerId;

    std::string name;
    for (uint32 i = (uint32)pLevel->GetLayers().size() + 1;; ++i)
    {
        name = "Layer " + std::to_string(i);
        if (!pLevel->FindLayer(name))
            break;
    }
    const RS::LayerId layer = pLevel->CreateLayer(name);
    m_Selection.SelectLayer(layer);
    return layer;
}

void RSE::Editor::DeleteSelection()
{
    RS::Level* pLevel = GetLevel();
    if (!pLevel)
        return;

    if (m_Selection.kind == EditorSelection::Kind::Entity)
        RS::EntityGroup::Destroy(*pLevel, m_Selection.entities);
    else if (m_Selection.kind == EditorSelection::Kind::Layer)
        pLevel->DestroyLayer(m_Selection.layer);
    m_Selection.Clear();
}

void RSE::Editor::DuplicateSelection()
{
    RS::Level* pLevel = GetLevel();
    if (pLevel && m_Selection.kind == EditorSelection::Kind::Entity)
        m_Selection.SelectEntities(pLevel->DuplicateEntities(RS::EntityGroup::GetTopmost(*pLevel, m_Selection.entities)));
}

void RSE::Editor::SelectAll()
{
    const RS::Level* pLevel = GetLevel();
    if (!pLevel)
        return;
    std::vector<RS::ECS::Entity> entities;
    pLevel->ForEachInDrawOrder([&](RS::ECS::Entity entity, const RS::Layer& layer, uint32)
        {
            if (layer.visible && !layer.locked)
                entities.push_back(entity);
        });
    m_Selection.SelectEntities(entities);
}

bool RSE::Editor::CopySelection()
{
    RS::Level* pLevel = GetLevel();
    if (!pLevel || m_Selection.kind != EditorSelection::Kind::Entity)
        return false;
    const std::string text = RS::EntityGroup::Copy(*pLevel, m_Selection.entities);
    if (text.empty())
        return false;
    ImGui::SetClipboardText(text.c_str());

    // Another program can have the clipboard open. Cut must not delete what was not copied.
    const char* pCopied = ImGui::GetClipboardText();
    if (!pCopied || text != pCopied)
    {
        ImGui::InsertNotification({ ImGuiToastType_Error, "Could not copy: another program is using the clipboard." });
        return false;
    }
    return true;
}

void RSE::Editor::CutSelection()
{
    if (CopySelection())
        DeleteSelection();
}

std::vector<RS::ECS::Entity> RSE::Editor::PasteEntities(bool below, std::optional<glm::vec3> position, std::string* pError)
{
    RS::Level* pLevel = GetLevel();
    const char* pText = ImGui::GetClipboardText();
    if (!pLevel || !pText || !RS::EntityGroup::CanPaste(pText))
    {
        if (pError)
            *pError = "There are no entities in the clipboard.";
        return {};
    }
    RS::EntityGroup::PasteTarget target;
    if (m_Selection.kind == EditorSelection::Kind::Entity && pLevel->IsValid(m_Selection.entity))
        target.parent = below ? m_Selection.entity : pLevel->GetParent(m_Selection.entity);
    if (target.parent.IsNull())
        target.parent = GetDefaultParent();
    target.layer = GetTargetLayer();
    target.position = position;

    std::string error;
    const std::vector<RS::ECS::Entity> entities = RS::EntityGroup::Paste(*pLevel, pText, target, &error);
    if (!entities.empty())
        m_Selection.SelectEntities(entities);
    else if (!error.empty())
    {
        if (pError)
            *pError = error;
        else
            ImGui::InsertNotification({ ImGuiToastType_Error, "{}", error });
    }
    return entities;
}

void RSE::Editor::DrawSelectionMenuItems(std::optional<glm::vec3> pastePosition)
{
    const bool hasEntity = m_Selection.kind == EditorSelection::Kind::Entity;
    const char* pText = ImGui::GetClipboardText();
    const bool canPaste = pText && RS::EntityGroup::CanPaste(pText);
    if (ImGui::MenuItem(ICON_FA_SCISSORS " Cut", "Ctrl+X", false, hasEntity))
        Defer([this]() { CutSelection(); });
    if (ImGui::MenuItem(ICON_FA_COPY " Copy", "Ctrl+C", false, hasEntity))
        Defer([this]() { CopySelection(); });
    if (ImGui::MenuItem(ICON_FA_PASTE " Paste", "Ctrl+V", false, canPaste))
        Defer([this]() { PasteEntities(); });
    if (pastePosition && ImGui::MenuItem("Paste Here", nullptr, false, canPaste))
        Defer([this, pastePosition]() { PasteEntities(false, pastePosition); });
    if (ImGui::MenuItem("Paste as Child", "Ctrl+Shift+V", false, canPaste && hasEntity))
        Defer([this]() { PasteEntities(true); });
    if (ImGui::MenuItem(ICON_FA_CLONE " Duplicate", "Ctrl+D", false, hasEntity))
        Defer([this]() { DuplicateSelection(); });
    if (ImGui::MenuItem(ICON_FA_TRASH " Delete", "Del", false, hasEntity || m_Selection.kind == EditorSelection::Kind::Layer))
        Defer([this]() { DeleteSelection(); });
}

std::vector<RS::ECS::Entity> RSE::Editor::GetDragged(RS::ECS::Entity entity) const
{
    return m_Selection.IsEntity(entity) ? m_Selection.entities : std::vector{ entity };
}

void RSE::Editor::MoveDragged(RS::ECS::Entity entity, RS::ECS::Entity parent, RS::LayerId layer)
{
    Defer([this, entities = GetDragged(entity), parent, layer]()
        {
            RS::Level* pLevel = GetLevel();
            if (!pLevel)
                return;
            for (const RS::ECS::Entity topmost : RS::EntityGroup::GetTopmost(*pLevel, entities))
            {
                if (!RS::Prefabs::IsPartOfPrefab(*pLevel, topmost))
                    continue;
                ImGui::InsertNotification({ ImGuiToastType_Warning, "'{}' belongs to a prefab. Unpack the instance to move it, or change the prefab.",
                    pLevel->GetEntityName(topmost) });
                break;
            }
            RS::EntityGroup::Move(*pLevel, entities, parent, layer);
        });
}

void RSE::Editor::HandleSelectionShortcuts()
{
    if (ImGui::GetIO().WantTextInput)
        return;
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false))
        Defer([this]() { DeleteSelection(); });
    if (!ImGui::GetIO().KeyCtrl)
        return;
    if (ImGui::IsKeyPressed(ImGuiKey_D, false))
        Defer([this]() { DuplicateSelection(); });
    if (ImGui::IsKeyPressed(ImGuiKey_A, false))
        Defer([this]() { SelectAll(); });
    if (ImGui::IsKeyPressed(ImGuiKey_C, false))
        Defer([this]() { CopySelection(); });
    if (ImGui::IsKeyPressed(ImGuiKey_X, false))
        Defer([this]() { CutSelection(); });
    if (ImGui::IsKeyPressed(ImGuiKey_V, false))
        Defer([this, below = ImGui::GetIO().KeyShift]() { PasteEntities(below); });
}

void RSE::EditorSelection::SelectEntities(const std::vector<RS::ECS::Entity>& list)
{
    std::vector<RS::ECS::Entity> unique;
    std::unordered_set<RS::ECS::Entity> seen;
    for (auto it = list.rbegin(); it != list.rend(); ++it) // From the back, so that the last one stays last.
    {
        if (!it->IsNull() && seen.insert(*it).second)
            unique.push_back(*it);
    }
    if (unique.empty())
    {
        Clear();
        return;
    }
    Reset(Kind::Entity);
    entities.assign(unique.rbegin(), unique.rend());
    entity = entities.back();
}

void RSE::EditorSelection::ToggleEntity(RS::ECS::Entity e)
{
    std::vector<RS::ECS::Entity> list = entities;
    if (std::erase(list, e) == 0)
        list.push_back(e);
    SelectEntities(list);
}

void RSE::Editor::Play()
{
    Defer([this]() { StartPlay(); });
}

void RSE::Editor::SetPaused(bool paused)
{
    Defer([this, paused]()
        {
            m_PendingSteps = 0;
            ApplyPaused(paused);
        });
}

void RSE::Editor::ApplyPaused(bool paused)
{
    RS::SceneManager* pScene = RS::SceneManager::Get();
    pScene->SetPaused(paused);
    if (!pScene->IsPaused() && m_GiveInputOnResume)
        GiveGameInput();
}

void RSE::Editor::StepFrames(uint32 count)
{
    Defer([this, count]()
        {
            RS::SceneManager* pScene = RS::SceneManager::Get();
            pScene->SetPaused(true);
            if (pScene->IsPaused()) // Not when nothing is playing.
                m_PendingSteps += count;
        });
}

void RSE::Editor::Stop()
{
    Defer([this]() { StopPlay(); });
}

void RSE::Editor::StartPlay()
{
    RS::SceneManager* pScene = RS::SceneManager::Get();
    if (m_PendingLevelChange || !GetLevel())
        return;
    m_PendingSteps = 0;
    if (pScene->IsPlaying())
    {
        ApplyPaused(false);
        return;
    }
    m_History.BeginPlay();
    m_PlayedLevelPath = pScene->GetActiveLevelPath();
    pScene->StartPlaying();

    // To the game, if there is something to see.
    m_ShowCanvasOnStop = false;
    if (m_pGameView && m_pGameView->GetEnable() && !RS::FindActiveCamera(*GetLevel()).IsNull())
    {
        const ImGuiWindow* pCanvas = ImGui::FindWindowByName("Canvas");
        const ImGuiWindow* pGame = ImGui::FindWindowByName(GameView::Name);
        m_ShowCanvasOnStop = pCanvas && pGame && pCanvas->DockId != 0 && pCanvas->DockId == pGame->DockId && !m_pGameView->IsVisible();
        GiveGameInput();
    }
}

void RSE::Editor::GiveGameInput()
{
    const RS::SceneManager* pScene = RS::SceneManager::Get();
    if (!pScene->IsPlaying() || pScene->IsPaused() || !m_pGameView || !m_pGameView->GetEnable())
        return;
    m_GameHasInput = true;
    m_GameFocusFrames = 3; // A tab that was behind another one is shown a frame or two later.
    ImGui::SetWindowFocus(GameView::Name);
}

void RSE::Editor::OnGameViewNotFocused()
{
    if (m_GameFocusFrames > 0)
        --m_GameFocusFrames;
    else
        m_GameHasInput = false;
}

float RSE::Editor::GetGameAspect() const
{
    return m_pGameView ? m_pGameView->GetPictureAspect() : 16.f / 9.f;
}

void RSE::Editor::StopPlay()
{
    RS::SceneManager* pScene = RS::SceneManager::Get();
    if (!pScene->IsPlaying())
        return;
    const bool otherLevel = pScene->GetActiveLevelPath() != m_PlayedLevelPath;
    m_PendingSteps = 0;
    pScene->StopPlaying();
    m_History.EndPlay(otherLevel);
    UpdateGameInput();
    if (m_ShowCanvasOnStop)
        ImGui::SetWindowFocus("Canvas");
    m_ShowCanvasOnStop = false;
}

void RSE::Editor::UpdateGameInput()
{
    const RS::SceneManager* pScene = RS::SceneManager::Get();
    std::shared_ptr<RS::Input> pInput = RS::Input::Get();
    const bool isPlaying = pScene->IsPlaying();
    const bool isRunning = isPlaying && !pScene->IsPaused();
    if (!isPlaying)
    {
        m_GiveInputOnResume = false;
        m_RelockMouse = false;
    }
    // Pausing also happens without the user, when a system fails.
    if (!isRunning && m_GameHasInput)
    {
        m_GameHasInput = false;
        m_GiveInputOnResume = isPlaying;
    }
    else if (isRunning)
        m_GiveInputOnResume = false;
    // Usually InterceptClose sees the key first, but not a tap that was over within a frame.
    if (m_GameHasInput && pInput->IsKeyClicked(RS::Key::ESCAPE, RS::Input::ActiveState::RISING_EDGE))
        m_GameHasInput = false;
    if (m_pGameView && !m_pGameView->GetEnable())
        m_GameHasInput = false; // Closed: it cannot tell that it lost the focus.

    pInput->SetRoute(m_GameHasInput ? RS::Input::Route::Game : isPlaying ? RS::Input::Route::UI : RS::Input::Route::Automatic);
    // The arrow keys, Space and Alt must not also move through the editor's widgets.
    ImGuiIO& io = ImGui::GetIO();
    if (m_GameHasInput)
        io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
    else
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    if (!m_GameHasInput && pInput->IsMouseLocked())
    {
        pInput->UnlockMouse();
        m_RelockMouse = isPlaying;
    }
    else if (m_GameHasInput && m_RelockMouse)
    {
        pInput->LockMouse();
        m_RelockMouse = false;
    }
}

void RSE::Editor::Undo()
{
    Defer([this]() { m_History.Undo(); });
}

void RSE::Editor::Redo()
{
    Defer([this]() { m_History.Redo(); });
}

void RSE::Editor::JumpToHistoryStep(size_t index)
{
    Defer([this, index]() { m_History.JumpTo(index); });
}

void RSE::Editor::FocusSelection()
{
    for (EditorWindow* pWindow : m_EditorWindows)
    {
        if (Canvas* pCanvas = dynamic_cast<Canvas*>(pWindow))
            Defer([pCanvas]() { pCanvas->FrameSelection(); });
    }
}

namespace
{
    const char* s_EditorCommandNames[] = { "editor.select", "editor.get_selection", "editor.copy", "editor.paste", "editor.undo", "editor.redo", "editor.history",
        "editor.play", "editor.pause", "editor.step", "editor.stop", "editor.play_state",
        "asset.list", "asset.uses", "asset.move", "asset.delete", "asset.import", "editor.place_asset", "editor.show_asset",
        "project.get", "project.set", "project.build", "project.build_state", "project.new" };
}

void RSE::Editor::RegisterRemoteCommands()
{
#if RS_REMOTE_CONTROL_ENABLED
    using json = nlohmann::json;
    RS::RemoteControl::RegisterCommand({ "editor.select",
        "Selects an entity or a layer in the editor, as clicking it would: the Properties panel shows it. "
        "Give 'entity', 'entities' (several; the last is the main one), 'layer' or 'level': true (the level's settings); none clears the selection.",
        R"({"type":"object","properties":{"entity":{"type":"integer"},"entities":{"type":"array","items":{"type":"integer"}},"layer":{"type":"integer"},"level":{"type":"boolean"}}})" },
        [this](const json& params, RS::RemoteControl::Reply reply)
        {
            RS::Level* pLevel = GetLevel();
            if (!pLevel)
                throw std::runtime_error("No level is open.");
            if (params.contains("entity") && !params["entity"].is_null())
                m_Selection.SelectEntity(RS::SceneRemote::ReadEntity(*pLevel, params["entity"]));
            else if (params.contains("entities"))
            {
                std::vector<RS::ECS::Entity> entities;
                for (const json& entity : params["entities"])
                    entities.push_back(RS::SceneRemote::ReadEntity(*pLevel, entity));
                m_Selection.SelectEntities(entities);
            }
            else if (params.contains("layer") && !params["layer"].is_null())
                m_Selection.SelectLayer(RS::SceneRemote::ReadLayer(*pLevel, params["layer"]));
            else if (params.value("level", false))
                m_Selection.SelectLevel();
            else
                m_Selection.Clear();
            reply.Ok({ {"selected", true} });
        });

    const auto entitiesJson = [this](const std::vector<RS::ECS::Entity>& entities)
        {
            json result = json::array();
            for (const RS::ECS::Entity entity : entities)
                result.push_back({ {"id", GetLevel()->GetId(entity)}, {"name", GetLevel()->GetEntityName(entity)} });
            return result;
        };
    RS::RemoteControl::RegisterCommand({ "editor.get_selection",
        "What is selected in the editor: an entity (with its components), a layer, the level (its settings), or nothing. With several "
        "entities, 'entity' is the main one and 'entities' has the ids and names of all.",
        R"({"type":"object","properties":{}})" },
        [this, entitiesJson](const json&, RS::RemoteControl::Reply reply)
        {
            RS::Level* pLevel = GetLevel();
            if (pLevel && m_Selection.kind == EditorSelection::Kind::Entity && pLevel->IsValid(m_Selection.entity))
            {
                json result{ {"kind", "entity"}, {"entity", RS::SceneRemote::EntityToJson(*pLevel, m_Selection.entity, true)} };
                if (m_Selection.HasSeveral())
                    result["entities"] = entitiesJson(m_Selection.entities);
                reply.Ok(std::move(result));
            }
            else if (pLevel && m_Selection.kind == EditorSelection::Kind::Layer && pLevel->GetLayer(m_Selection.layer))
                reply.Ok({ {"kind", "layer"}, {"layer", m_Selection.layer}, {"name", pLevel->GetLayer(m_Selection.layer)->name} });
            else if (pLevel && m_Selection.kind == EditorSelection::Kind::Level)
                reply.Ok({ {"kind", "level"}, {"name", pLevel->GetName()},
                    {"dimension", RS::LevelDimensionToString(pLevel->GetSettings().dimension)} });
            else
                reply.Ok({ {"kind", "none"} });
        });

    RS::RemoteControl::RegisterCommand({ "editor.copy",
        "Copies the selected entities, with what is below them, to the clipboard of Windows. With 'cut' they are deleted from the level.",
        R"({"type":"object","properties":{"cut":{"type":"boolean"}}})" },
        [this](const json& params, RS::RemoteControl::Reply reply)
        {
            if (!CopySelection())
                throw std::runtime_error("No entity is selected, or another program is using the clipboard.");
            if (params.value("cut", false))
                DeleteSelection();
            reply.Ok({ {"copied", true} });
        });

    RS::RemoteControl::RegisterCommand({ "editor.paste",
        "Adds the entities in the clipboard next to the main selected entity ('below': true: below it), or to the selected layer, and "
        "selects them. They keep their place in the world, unless 'position' says where the middle of them goes. Answers with the new entities.",
        R"({"type":"object","properties":{"below":{"type":"boolean"},"position":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3}}})" },
        [this, entitiesJson](const json& params, RS::RemoteControl::Reply reply)
        {
            std::optional<glm::vec3> position;
            if (params.contains("position"))
                position = glm::vec3(params["position"].at(0).get<float>(), params["position"].at(1).get<float>(), params["position"].at(2).get<float>());
            std::string error;
            const std::vector<RS::ECS::Entity> entities = PasteEntities(params.value("below", false), position, &error);
            if (entities.empty())
                throw std::runtime_error(error);
            reply.Ok({ {"entities", entitiesJson(entities)} });
        });

    // The history as the commands answer: the steps (oldest first) and the one the editor is at.
    const auto historyJson = [this](bool changed)
        {
            json steps = json::array();
            for (size_t i = 0; i < m_History.GetEntries().size(); ++i)
                steps.push_back({ {"index", i}, {"label", m_History.GetEntries()[i].label} });
            return json{ {"changed", changed}, {"current", m_History.GetCurrentIndex()}, {"steps", std::move(steps)} };
        };

    RS::RemoteControl::RegisterCommand({ "editor.undo",
        "Undoes the last step of the editor's history, as Ctrl+Z does: level edits, selection, camera, open windows and "
        "console variables (saving is not undone). The answer is the history afterwards; 'changed' is false at the start "
        "of the history or while the user is in the middle of an interaction.",
        R"({"type":"object","properties":{}})" },
        [this, historyJson](const json&, RS::RemoteControl::Reply reply)
        {
            Defer([this, historyJson, reply]() mutable { reply.Ok(historyJson(m_History.Undo())); });
        });

    RS::RemoteControl::RegisterCommand({ "editor.redo",
        "Redoes the step undone last, as Ctrl+Y does. The answer is the history afterwards; 'changed' is false when "
        "there is nothing to redo.",
        R"({"type":"object","properties":{}})" },
        [this, historyJson](const json&, RS::RemoteControl::Reply reply)
        {
            Defer([this, historyJson, reply]() mutable { reply.Ok(historyJson(m_History.Redo())); });
        });

    RS::RemoteControl::RegisterCommand({ "editor.history",
        "The editor's undo history: its steps, oldest first, each with what it did, and 'current', the step the editor "
        "is at (later steps can be redone). Give 'jump' (a step index) to undo or redo to that step, as clicking it in "
        "the History window does.",
        R"({"type":"object","properties":{"jump":{"type":"integer","minimum":0}}})" },
        [this, historyJson](const json& params, RS::RemoteControl::Reply reply)
        {
            if (!params.contains("jump") || params["jump"].is_null())
            {
                reply.Ok(historyJson(false));
                return;
            }
            const size_t index = params["jump"].get<size_t>();
            Defer([this, historyJson, index, reply]() mutable { reply.Ok(historyJson(m_History.JumpTo(index))); });
        });

    // What the play commands answer.
    const auto playJson = []()
        {
            RS::SceneManager* pScene = RS::SceneManager::Get();
            const RS::Level* pLevel = pScene->GetActiveLevel();
            return json{ {"state", !pScene->IsPlaying() ? "editing" : pScene->IsPaused() ? "paused" : "playing"},
                {"level", pLevel ? json(pLevel->GetName()) : json()}, {"path", pScene->GetActiveLevelPath()} };
        };
    const auto requirePlaying = []()
        {
            if (!RS::SceneManager::Get()->IsPlaying())
                throw std::runtime_error("The level is not playing: call editor_play first.");
        };

    RS::RemoteControl::RegisterCommand({ "editor.play",
        "Plays the open level in the editor (its game systems run), or resumes it when paused. The running level can be read "
        "and changed with the scene commands, but not saved, and editor_stop brings back the level as it was. The answer is "
        "the state (editing, playing or paused), the active level and its file.",
        R"({"type":"object","properties":{}})" },
        [this, playJson](const json&, RS::RemoteControl::Reply reply)
        {
            if (m_PendingLevelChange)
                throw std::runtime_error("The editor is asking the user about unsaved changes.");
            Defer([this, playJson, reply]() mutable { StartPlay(); reply.Ok(playJson()); });
        });

    RS::RemoteControl::RegisterCommand({ "editor.pause",
        "Pauses the level that is playing, or resumes it with 'paused': false. Answers as editor_play does.",
        R"({"type":"object","properties":{"paused":{"type":"boolean"}}})" },
        [this, playJson, requirePlaying](const json& params, RS::RemoteControl::Reply reply)
        {
            requirePlaying();
            const bool paused = params.value("paused", true);
            Defer([this, playJson, paused, reply]() mutable
                {
                    m_PendingSteps = 0;
                    ApplyPaused(paused);
                    reply.Ok(playJson());
                });
        });

    RS::RemoteControl::RegisterCommand({ "editor.step",
        "Pauses the level that is playing and runs 'frames' frames of it (default 1), each one fixed update and one update "
        "of the same length. Answers as editor_play does, when they have run.",
        R"({"type":"object","properties":{"frames":{"type":"integer","minimum":1}}})" },
        [this, playJson, requirePlaying](const json& params, RS::RemoteControl::Reply reply)
        {
            requirePlaying();
            const int64 frames = params.value("frames", (int64)1);
            if (frames < 1 || frames > 100000)
                throw std::runtime_error("'frames' must be 1 to 100000.");
            RS::SceneManager::Get()->SetPaused(true);
            m_PendingSteps = (uint32)frames;
            RS::RemoteControl::AddFrameTask([this, playJson, reply]() mutable
                {
                    if (m_PendingSteps > 0)
                        return false;
                    reply.Ok(playJson());
                    return true;
                });
        });

    RS::RemoteControl::RegisterCommand({ "editor.stop",
        "Stops the level that is playing and brings it back as it was when play started, with its file and its unsaved "
        "changes. Entity ids may change. Answers as editor_play does.",
        R"({"type":"object","properties":{}})" },
        [this, playJson](const json&, RS::RemoteControl::Reply reply)
        {
            Defer([this, playJson, reply]() mutable { StopPlay(); reply.Ok(playJson()); });
        });

    RS::RemoteControl::RegisterCommand({ "editor.play_state",
        "Whether the editor is editing, playing or paused, with the active level and its file.",
        R"({"type":"object","properties":{}})" },
        [playJson](const json&, RS::RemoteControl::Reply reply) { reply.Ok(playJson()); });

    // Assets.
    const auto readKind = [](const json& params)
        {
            const std::string name = params.at("kind").get<std::string>();
            const std::optional<RS::AssetKind> kind = RS::Assets::FindKind(name);
            if (!kind)
                throw std::runtime_error("'" + name + "' is no kind of asset: Texture, Mesh, Level, Sound, Prefab, Material or Font.");
            return *kind;
        };
    const auto readAsset = [readKind](const json& params) { return RS::AssetId{ readKind(params), params.at("name").get<std::string>() }; };
    const auto assetJson = [](const RS::AssetId& asset) { return json{ {"kind", RS::Assets::GetInfo(asset.kind).name}, {"name", asset.name} }; };
    RS::RemoteControl::RegisterCommand({ "asset.list",
        "The asset files of the project and of the engine, and their folders. A name is the path in the folder of its kind, as "
        "components give it. Filter with 'kind' (Texture, Mesh, Level, Sound, Prefab, Material, Font) and 'filter' (a part of the name).",
        R"({"type":"object","properties":{"kind":{"type":"string"},"filter":{"type":"string"}}})" },
        [this, readKind, assetJson](const json& params, RS::RemoteControl::Reply reply)
        {
            const std::optional<RS::AssetKind> kind = params.contains("kind") ? std::optional(readKind(params)) : std::nullopt;
            const std::string filter = RS::Utils::ToLower(params.value("filter", std::string()));
            const auto fits = [&](const RS::AssetId& asset)
                {
                    return (!kind || asset.kind == *kind) && RS::Utils::ToLower(asset.name).find(filter) != std::string::npos;
                };
            m_AssetLibrary.Refresh();
            json files = json::array(), folders = json::array();
            for (const RS::AssetFile& file : m_AssetLibrary.GetList().files)
            {
                if (!fits(file.id))
                    continue;
                json entry = assetJson(file.id);
                entry["engine"] = file.isEngine;
                entry["bytes"] = file.size;
                files.push_back(std::move(entry));
            }
            for (const RS::AssetFolder& folder : m_AssetLibrary.GetList().folders)
            {
                if (!fits(folder.id))
                    continue;
                json entry = assetJson(folder.id);
                entry["engine"] = folder.isEngine;
                folders.push_back(std::move(entry));
            }
            reply.Ok({ {"assets", std::move(files)}, {"folders", std::move(folders)} });
        });
    RS::RemoteControl::RegisterCommand({ "asset.uses",
        "Where an asset, or what is in a folder of assets, is used: the levels, prefabs and materials of the project, and where in them.",
        R"({"type":"object","properties":{"kind":{"type":"string"},"name":{"type":"string"}},"required":["kind","name"]})" },
        [readAsset](const json& params, RS::RemoteControl::Reply reply)
        {
            json uses = json::array();
            for (const RS::AssetUse& use : RS::AssetFiles::FindUses(readAsset(params)))
                uses.push_back({ {"file", use.file}, {"where", use.where} });
            reply.Ok({ {"uses", std::move(uses)} });
        });
    RS::RemoteControl::RegisterCommand({ "asset.move",
        "Renames an asset of the project or a folder of them, or moves it to another folder, and changes everything that uses it: "
        "levels, prefabs, materials, the project and the open level. 'to' is the new name with its folder. Not while a level plays. "
        "Entity handles change.",
        R"({"type":"object","properties":{"kind":{"type":"string"},"name":{"type":"string"},"to":{"type":"string"}},"required":["kind","name","to"]})" },
        [this, readAsset](const json& params, RS::RemoteControl::Reply reply)
        {
            Defer([this, asset = readAsset(params), to = params.at("to").get<std::string>(), reply]() mutable
                {
                    std::string error;
                    if (MoveAsset(asset, to, &error))
                        reply.Ok({ {"moved", true} });
                    else
                        reply.Error(error);
                });
        });
    RS::RemoteControl::RegisterCommand({ "asset.delete",
        "Moves an asset of the project, or a folder of them, to the recycle bin. What uses it is not changed, and is in the answer.",
        R"({"type":"object","properties":{"kind":{"type":"string"},"name":{"type":"string"}},"required":["kind","name"]})" },
        [this, readAsset](const json& params, RS::RemoteControl::Reply reply)
        {
            Defer([this, asset = readAsset(params), reply]() mutable
                {
                    json uses = json::array();
                    for (const RS::AssetUse& use : RS::AssetFiles::FindUses(asset))
                        uses.push_back({ {"file", use.file}, {"where", use.where} });
                    std::string error;
                    if (DeleteAsset(asset, &error))
                        reply.Ok({ {"deleted", true}, {"uses", std::move(uses)} });
                    else
                        reply.Error(error);
                });
        });
    RS::RemoteControl::RegisterCommand({ "asset.import",
        "Copies files or folders into the project's assets, each to the folder of its kind, as dropping them on the Assets window "
        "does. 'folder' is a folder in that of 'kind', for files of that kind. 'existing' tells what to do with files that the project "
        "has already: skip (default), replace or keep_both. Answers with the new assets.",
        R"({"type":"object","properties":{"paths":{"type":"array","items":{"type":"string"}},"kind":{"type":"string"},"folder":{"type":"string"},"existing":{"type":"string","enum":["skip","replace","keep_both"]}},"required":["paths"]})" },
        [this, readKind, assetJson](const json& params, RS::RemoteControl::Reply reply)
        {
            if (RS::SceneManager::Get()->IsPlaying())
                throw std::runtime_error("Stop the game to import assets.");
            const std::string existing = params.value("existing", std::string("skip"));
            if (existing != "skip" && existing != "replace" && existing != "keep_both")
                throw std::runtime_error("'existing' must be skip, replace or keep_both.");
            RS::AssetId folder;
            if (params.contains("kind"))
                folder = { readKind(params), params.value("folder", std::string()) };
            const RS::AssetFiles::ImportPlan plan = RS::AssetFiles::PlanImport(params.at("paths").get<std::vector<std::string>>(), folder);
            Defer([this, plan, existing, assetJson, reply]() mutable
                {
                    std::vector<std::string> errors;
                    json assets = json::array();
                    for (const RS::AssetId& asset : ImportAssets(plan, existing == "replace" ? RS::AssetFiles::ExistingFiles::Replace
                        : existing == "keep_both" ? RS::AssetFiles::ExistingFiles::KeepBoth : RS::AssetFiles::ExistingFiles::Skip, &errors))
                        assets.push_back(assetJson(asset));
                    reply.Ok({ {"assets", std::move(assets)}, {"unsupported", plan.unsupported}, {"errors", errors} });
                });
        });
    RS::RemoteControl::RegisterCommand({ "editor.show_asset",
        "Shows and selects an asset in the Assets window.",
        R"({"type":"object","properties":{"kind":{"type":"string"},"name":{"type":"string"}},"required":["kind","name"]})" },
        [this, readAsset](const json& params, RS::RemoteControl::Reply reply)
        {
            const RS::AssetId asset = readAsset(params);
            if (RS::Assets::FindFile(asset).empty())
                throw std::runtime_error("There is no '" + asset.name + "'.");
            ShowAsset(asset);
            reply.Ok({ {"shown", true} });
        });
    RS::RemoteControl::RegisterCommand({ "editor.place_asset",
        "Puts an asset in the open level, as dragging it from the Assets window does: a texture becomes a sprite, a mesh, a prefab, a "
        "sound or text with a font an entity, below 'parent' if given and at 'position' in the world. With 'uiPosition' textures and "
        "fonts become UI. A material is given to 'parent', and a level is opened. Answers with the new entity, or null.",
        R"({"type":"object","properties":{"kind":{"type":"string"},"name":{"type":"string"},"parent":{"type":"integer"},"layer":{"type":"integer"},"position":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3},"uiPosition":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":2}},"required":["kind","name"]})" },
        [this, readAsset](const json& params, RS::RemoteControl::Reply reply)
        {
            RS::Level* pLevel = GetLevel();
            const RS::AssetId asset = readAsset(params);
            if (!pLevel)
                throw std::runtime_error("No level is open.");
            if (RS::Assets::FindFile(asset).empty())
                throw std::runtime_error("There is no '" + asset.name + "'.");
            Placement placement;
            if (params.contains("parent"))
                placement.parent = RS::SceneRemote::ReadEntity(*pLevel, params["parent"]);
            if (params.contains("layer"))
                placement.layer = RS::SceneRemote::ReadLayer(*pLevel, params["layer"]);
            if (params.contains("position"))
                placement.world = glm::vec3(params["position"].at(0).get<float>(), params["position"].at(1).get<float>(), params["position"].at(2).get<float>());
            if (params.contains("uiPosition"))
                placement.ui = glm::vec2(params["uiPosition"].at(0).get<float>(), params["uiPosition"].at(1).get<float>());
            Defer([this, asset, placement, reply]() mutable
                {
                    const RS::ECS::Entity entity = PlaceAsset(asset, placement);
                    reply.Ok({ {"entity", entity ? RS::SceneRemote::EntityToJson(*GetLevel(), entity, true) : json()} });
                });
        });

    const auto projectJson = []()
        {
            const RS::Project* pProject = RS::Project::GetActive();
            if (!pProject)
                throw std::runtime_error("No project is open.");
            std::string error;
            RS::GameBuilder::CanBuild(*pProject, &error);
            return json{ {"file", pProject->filePath}, {"module", pProject->module}, {"assets", pProject->assetFolder}, {"settings", ProjectSettings::Of(*pProject).ToJson()},
                {"outputFolder", BuildWindow::GetOutputFolder()}, {"cannotBuild", error.empty() ? json() : json(error)} };
        };
    RS::RemoteControl::RegisterCommand({ "project.get",
        "The open project: its file, module and settings (as in the Project Settings window), where a build of it goes, and why it cannot be built, if so.",
        R"({"type":"object","properties":{}})" },
        [projectJson](const json&, RS::RemoteControl::Reply reply) { reply.Ok(projectJson()); });
    RS::RemoteControl::RegisterCommand({ "project.set",
        "Changes settings of the open project and saves them. 'settings' has those to change, with the names of project.get. A step of the undo history.",
        R"({"type":"object","properties":{"settings":{"type":"object"}},"required":["settings"]})" },
        [this, projectJson](const json& params, RS::RemoteControl::Reply reply)
        {
            const RS::Project* pProject = RS::Project::GetActive();
            if (!pProject)
                throw std::runtime_error("No project is open.");
            ProjectSettings settings = ProjectSettings::Of(*pProject);
            settings.Read(params.at("settings"));
            Defer([this, settings, projectJson, reply]() mutable
                {
                    std::string error;
                    if (SetProjectSettings(settings, &error))
                        reply.Ok(projectJson());
                    else
                        reply.Error(error);
                });
        });
    RS::RemoteControl::RegisterCommand({ "project.build",
        "Starts building the game: a folder that runs on other PCs, from the files of the project. Save the open level first. 'outputFolder' is "
        "that of the Build Game window unless given; what an earlier build made there is replaced. It takes minutes: ask project.build_state.",
        R"({"type":"object","properties":{"outputFolder":{"type":"string"}}})" },
        [this](const json& params, RS::RemoteControl::Reply reply)
        {
            std::string error;
            if (!StartBuild(params.value("outputFolder", std::string()), &error))
                throw std::runtime_error(error);
            reply.Ok({ {"started", true} });
        });
    RS::RemoteControl::RegisterCommand({ "project.new",
        "Starts making a new game: a project in Projects/Games with a level, code to start from and an editor of its own, which is compiled. "
        "Ask project.build_state; its result is that editor.",
        R"({"type":"object","properties":{"name":{"type":"string"}},"required":["name"]})" },
        [this](const json& params, RS::RemoteControl::Reply reply)
        {
            std::string error;
            if (!StartNewGame(params.at("name").get<std::string>(), &error))
                throw std::runtime_error(error);
            reply.Ok({ {"started", true} });
        });
    RS::RemoteControl::RegisterCommand({ "project.build_state",
        "What the last project.build or project.new is doing or did: none, running, succeeded, failed or cancelled, with its log from line 'first' on "
        "(default: the last 40 lines). With 'cancel' it is stopped.",
        R"({"type":"object","properties":{"first":{"type":"integer","minimum":0},"cancel":{"type":"boolean"}}})" },
        [this](const json& params, RS::RemoteControl::Reply reply)
        {
            if (params.value("cancel", false))
                m_BuildJob.Cancel();
            static const char* s_States[] = { "none", "running", "succeeded", "failed", "cancelled" };
            static const char* s_Types[] = { "info", "step", "warning", "error" };
            const RS::BuildJob::Status status = m_BuildJob.GetStatus();
            json lines = json::array();
            for (const RS::BuildJob::Line& line : m_BuildJob.GetLines(params.value("first", status.lineCount - std::min<size_t>(status.lineCount, 40))))
                lines.push_back({ {"type", s_Types[(int)line.type]}, {"text", line.text} });
            reply.Ok({ {"state", s_States[(int)status.state]}, {"title", status.title}, {"step", status.step}, {"error", status.error}, {"result", status.result},
                {"seconds", status.seconds}, {"lineCount", status.lineCount}, {"warningCount", status.warningCount}, {"lines", std::move(lines)} });
        });
#endif
}

void RSE::Editor::UnregisterRemoteCommands()
{
#if RS_REMOTE_CONTROL_ENABLED
    for (const char* pName : s_EditorCommandNames)
        RS::RemoteControl::UnregisterCommand(pName);
#endif
}

void RSE::Editor::RenderToastDemo()
{
    static uint32_t position = ImGuiToastPos_COUNT;
    if (position == ImGuiToastPos_COUNT)
    {
        position = m_PersistentData["Windows"][m_sToastDemoWindowName].Fetch("NotificationsPosition", ImGui::GetDefaultNotificationPosition());
        ImGui::SetNotificationPosition(position);
    }

    ImGui::Begin("Notification Test", &m_ShowToastDemoWindow);

    if (ImGui::Button("Warning"))
        ImGui::InsertNotification({ ImGuiToastType_Warning, 3000, "Hello World! This is a warning! {}", 0x1337 });
    if (ImGui::Button("Success"))
        ImGui::InsertNotification({ ImGuiToastType_Success, 3000, "Hello World! This is a success! {}", "We can also format here:)" });
    if (ImGui::Button("Error"))
        ImGui::InsertNotification({ ImGuiToastType_Error, 3000, "Hello World! This is an error! {:#10X}", 0xDEADBEEF });
    if (ImGui::Button("Info"))
        ImGui::InsertNotification({ ImGuiToastType_Info, 3000, "Hello World! This is an info!" });
    if (ImGui::Button("Info Long"))
        ImGui::InsertNotification({ ImGuiToastType_Info, 3000, "Lorem ipsum dolor sit amet, consectetur adipiscing elit, sed do eiusmod tempor incididunt ut labore et dolore magna aliqua. Ut enim ad minim veniam, quis nostrud exercitation" });

    if (ImGui::Button("Critical"))
        ImGui::InsertNotification({ ImGuiToastType_Critical, "Hello World! This is an info!" });
    if (ImGui::Button("Debug"))
        ImGui::InsertNotification({ ImGuiToastType_Debug, "Hello World! This is an info!" });

    if (ImGui::Button("Custom title"))
    {
        // Now using a custom title...
        ImGuiToast toast(ImGuiToastType_Success, 3000); // <-- content can also be passed here as above
        toast.set_title("This is a {} title", "wonderful");
        toast.set_content("Lorem ipsum dolor sit amet");
        ImGui::InsertNotification(toast);
    }

    if (ImGui::Button("No dismiss"))
    {
        ImGuiToast toast = { ImGuiToastType_Error, IMGUI_NOTIFY_NO_DISMISS, "Test 0x%X", 0xDEADBEEF };
        toast.bind([]()
            {
                ImGui::InsertNotification({ ImGuiToastType_Info, "Signaled" });
            }
        ).dismissOnSignal();
        ImGui::InsertNotification(toast);
    }

    if (ImGui::BeginPopupContextWindow())
    {
        if (ImGui::MenuItem("Top-left", NULL, position == ImGuiToastPos_TopLeft)) { position = ImGuiToastPos_TopLeft; ImGui::SetNotificationPosition(position); }
        if (ImGui::MenuItem("Top-Center", NULL, position == ImGuiToastPos_TopCenter)) { position = ImGuiToastPos_TopCenter; ImGui::SetNotificationPosition(position); }
        if (ImGui::MenuItem("Top-right", NULL, position == ImGuiToastPos_TopRight)) { position = ImGuiToastPos_TopRight; ImGui::SetNotificationPosition(position); }
        if (ImGui::MenuItem("Bottom-left", NULL, position == ImGuiToastPos_BottomLeft)) { position = ImGuiToastPos_BottomLeft; ImGui::SetNotificationPosition(position); }
        if (ImGui::MenuItem("Bottom-Center", NULL, position == ImGuiToastPos_BottomCenter)) { position = ImGuiToastPos_BottomCenter; ImGui::SetNotificationPosition(position); }
        if (ImGui::MenuItem("Bottom-right", NULL, position == ImGuiToastPos_BottomRight)) { position = ImGuiToastPos_BottomRight; ImGui::SetNotificationPosition(position); }
        m_PersistentData["Windows"][m_sToastDemoWindowName]["NotificationsPosition"] = position;
        ImGui::EndPopup();
    }

    ImGui::End();
}

std::string RSE::Editor::GetProjectDataFolder()
{
    return RS::Engine::GetTempFilePath() + "Editor/";
}

std::string RSE::Editor::GetPersistentDataPath()
{
    // Each project has its own. Without one it is in the user's documents.
    if (RS::Project::GetActive())
        return GetProjectDataFolder() + "PersistentData.cfg";
    return RS::CorePlatform::GetTemporaryDirectoryPath() + RS_PROJECT_NAME "/PersistentData.cfg";
}

void RSE::Editor::LoadPersistentData()
{
    m_PersistentData = RS::VMap::ReadFromDisk(GetPersistentDataPath());
}

void RSE::Editor::SavePersistentData()
{
    RS::VMap::WriteToDisk(m_PersistentData, GetPersistentDataPath(), true);
}
