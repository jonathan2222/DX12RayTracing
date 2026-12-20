#include "PreCompiled.h"
#include "Editor.h"

#include "Core/CorePlatform.h"
#include "Core/Console.h"
#include "Core/Display.h"
#include "GUI/LogNotifier.h"

#include "Windows/ConsoleInspector.h"
#include "Windows/LifetimeTracker.h"
#include "Windows/Canvas.h"
#include "Windows/Hierarchy.h"
#include "Windows/Properties.h"
#include "Profiler/Profiler.h"
#include "Render/Renderer.h"
#include "Core/Remote/RemoteControl.h"
#include "Scene/SceneManager.h"
#include "Scene/SceneRemote.h"
#include "Scene/Systems.h"

#include <imgui_internal.h>
#include <nlohmann/json.hpp>

RSE::Editor* RSE::Editor::Get()
{
    static std::unique_ptr<Editor> pEditor(new Editor());
    return pEditor.get();
}

void RSE::Editor::Init()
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

    // The level being edited. Saving and loading levels comes later; for now the editor starts with an empty one.
    RS::SceneManager::Get()->Init();
    RS::SceneManager::Get()->NewLevel("Untitled");
    RegisterRemoteCommands();

    RegisterEditorWindows();

    for (EditorWindow* pWindow : m_EditorWindows)
        pWindow->Init();
}

void RSE::Editor::Release()
{
    // Windows can also be closed with their own close button, so read the state here.
    for (EditorWindow* pWindow : m_EditorWindows)
        m_PersistentData["Windows"][pWindow->GetName()]["Active"] = pWindow->GetEnable();
    SavePersistentData();

    for (EditorWindow* pWindow : m_EditorWindows)
    {
        pWindow->Release();
        delete pWindow;
    }
    m_EditorWindows.clear();

    UnregisterRemoteCommands();
    m_Selection.Clear();
    RS::SceneManager::Get()->Release();

    m_pWindowTarget.reset();
}

void RSE::Editor::Update()
{
    RS_PROFILE_SCOPE_G("Editor", "Update", 0);

    // Drop a selection whose entity or layer is gone (deleted from a window, the console or a remote command).
    RS::Level* pLevel = GetLevel();
    if ((m_Selection.kind == EditorSelection::Kind::Entity && (!pLevel || !pLevel->IsValid(m_Selection.entity))) ||
        (m_Selection.kind == EditorSelection::Kind::Layer && (!pLevel || !pLevel->GetLayer(m_Selection.layer))))
        m_Selection.Clear();

    // Editing, not playing: only the systems that keep derived data current (transforms) run.
    RS::SceneManager::Get()->Update(ImGui::GetIO().DeltaTime, false);

    for (EditorWindow* pWindow : m_EditorWindows)
        pWindow->SuperUpdate();
}

void RSE::Editor::FixedUpdate()
{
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
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::Begin("DockSpace Demo", &dockspaceOpen, window_flags);
    ImGui::PopStyleVar(); // ImGuiStyleVar_WindowPadding

    ImGui::PopStyleVar(2); // ImGuiStyleVar_WindowRounding, ImGuiStyleVar_WindowBorderSize

    // Submit dockspace
    ImGuiIO& io = ImGui::GetIO();
    if (io.ConfigFlags & ImGuiConfigFlags_DockingEnable)
    {
        ImGuiID dockspace_id = ImGui::GetID("MyDockSpace");
        SaveSelectedDockTabs();
        SetupDefaultLayout(dockspace_id);
        ImGui::DockSpace(dockspace_id, ImVec2(0.0f, 0.0f), m_DockspaceFlags);
    }

    RenderMenuBar();

    ImGui::End();

    for (EditorWindow* pWindow : m_EditorWindows)
        pWindow->SuperRender();
    RestoreSelectedDockTabs();

    // Level changes the windows asked for while drawing.
    std::vector<std::function<void()>> actions;
    actions.swap(m_DeferredActions);
    for (std::function<void()>& action : actions)
        action();

    // Debug stuff
    if (m_ShowImGuiDemoWindow)
        ImGui::ShowDemoWindow(&m_ShowImGuiDemoWindow);
    if (m_ShowToastDemoWindow)
        RenderToastDemo();

    // Console (toggled with § or Windows > Console) on top of the editor windows.
    RS::Console::Get()->Render();

    // Notifications last so they are drawn on top of every other window.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 5.f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(43.f / 255.f, 43.f / 255.f, 43.f / 255.f, 100.f / 255.f));
    ImGui::RenderNotifications();
    ImGui::PopStyleVar(1);
    ImGui::PopStyleColor(1);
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
}

void RSE::Editor::RenderMenuBar()
{
    if (ImGui::BeginMenuBar())
    {
        if (ImGui::BeginMenu("File"))
        {
            if (ImGui::MenuItem("New", NULL))
                RS_NOTIFY_ERROR("New is not implemented!");
            if (ImGui::MenuItem("Open", NULL))
                RS_NOTIFY_ERROR("Open is not implemented!");
            ImGui::Separator();

            if (ImGui::MenuItem("Flag: NoSplit", "", (m_DockspaceFlags & ImGuiDockNodeFlags_NoSplit) != 0)) { m_DockspaceFlags ^= ImGuiDockNodeFlags_NoSplit; }
            if (ImGui::MenuItem("Flag: NoResize", "", (m_DockspaceFlags & ImGuiDockNodeFlags_NoResize) != 0)) { m_DockspaceFlags ^= ImGuiDockNodeFlags_NoResize; }
            if (ImGui::MenuItem("Flag: NoDockingInCentralNode", "", (m_DockspaceFlags & ImGuiDockNodeFlags_NoDockingInCentralNode) != 0)) { m_DockspaceFlags ^= ImGuiDockNodeFlags_NoDockingInCentralNode; }
            if (ImGui::MenuItem("Flag: AutoHideTabBar", "", (m_DockspaceFlags & ImGuiDockNodeFlags_AutoHideTabBar) != 0)) { m_DockspaceFlags ^= ImGuiDockNodeFlags_AutoHideTabBar; }
            if (ImGui::MenuItem("Flag: PassthruCentralNode", "", (m_DockspaceFlags & ImGuiDockNodeFlags_PassthruCentralNode) != 0)) { m_DockspaceFlags ^= ImGuiDockNodeFlags_PassthruCentralNode; }
            ImGui::Separator();

            if (ImGui::MenuItem("Close", NULL, false))
                RS::Display::Get()->Close();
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

        ImGui::HelpMarker(
            "When docking is enabled, you can ALWAYS dock MOST window into another! Try it now!" "\n"
            "- Drag from window title bar or their tab to dock/undock." "\n"
            "- Drag from window menu button (upper-left button) to undock an entire node (all windows)." "\n"
            "- Hold SHIFT to disable docking (if io.ConfigDockingWithShift == false, default)" "\n"
            "- Hold SHIFT to enable docking (if io.ConfigDockingWithShift == true)" "\n"
            "This demo app has nothing to do with enabling docking!" "\n\n"
            "This demo app only demonstrate the use of ImGui::DockSpace() which allows you to manually create a docking node _within_ another window." "\n\n"
            "Read comments in ShowExampleAppDockSpace() for more details.");

        ImGui::EndMenuBar();
    }

    m_PersistentData["Windows"][m_sImGuiDemoWindowName]["Active"] = m_ShowImGuiDemoWindow;
    m_PersistentData["Windows"][m_sToastDemoWindowName]["Active"] = m_ShowToastDemoWindow;
}

void RSE::Editor::RegisterEditorWindows()
{
    RegisterEditorWindow<Hierarchy>(Hierarchy::Name, true);
    RegisterEditorWindow<Canvas>("Canvas", true);
    RegisterEditorWindow<Properties>(Properties::Name, true);
    RegisterEditorWindow<ConsoleInspector>("Console Inspector");
    RegisterEditorWindow<LifetimeTracker>("Lifetime Tracker");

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
        return;

    // Rebuild the dock space: the saved layout is not built yet on the first frame, so its nodes cannot be split.
    // Windows that were docked elsewhere float until the user docks them again.
    ImGui::DockBuilderRemoveNode(dockspaceId);
    ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspaceId, ImGui::GetMainViewport()->WorkSize);

    ImGuiID centerId = dockspaceId;
    ImGuiID leftId = 0, rightId = 0;
    ImGui::DockBuilderSplitNode(centerId, ImGuiDir_Left, 0.18f, &leftId, &centerId);
    ImGui::DockBuilderSplitNode(centerId, ImGuiDir_Right, 0.25f, &rightId, &centerId);
    ImGui::DockBuilderDockWindow(Hierarchy::Name, leftId);
    ImGui::DockBuilderDockWindow(Properties::Name, rightId);
    ImGui::DockBuilderDockWindow("Canvas", centerId);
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

RS::ECS::Entity RSE::Editor::AddEntity(const std::string& name, bool withSprite, RS::ECS::Entity parent, std::optional<glm::vec3> worldPosition)
{
    RS::Level* pLevel = GetLevel();
    if (!pLevel)
        return RS::ECS::NullEntity;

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
    // Built-in meshes are 1 unit across; a new sprite is 100. Same hue spread as new sprites.
    registry.Get<RS::TransformComponent>(entity).scale = glm::vec3(100.f);
    const float hue = std::fmod(0.61803398875f * (float)m_CreatedEntityCount, 1.f);
    ImVec4 color(1.f, 1.f, 1.f, 1.f);
    ImGui::ColorConvertHSVtoRGB(hue, 0.45f, 0.95f, color.x, color.y, color.z);
    RS::MeshComponent& component = registry.Add<RS::MeshComponent>(entity);
    component.mesh = mesh;
    component.color = glm::vec4(color.x, color.y, color.z, 1.f);
    RS::TransformSystem::UpdateSubtree(registry, entity);
    return entity;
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
        pLevel->DestroyEntity(m_Selection.entity);
    else if (m_Selection.kind == EditorSelection::Kind::Layer)
        pLevel->DestroyLayer(m_Selection.layer);
    m_Selection.Clear();
}

void RSE::Editor::DuplicateSelection()
{
    RS::Level* pLevel = GetLevel();
    if (pLevel && m_Selection.kind == EditorSelection::Kind::Entity)
    {
        RS::ECS::Entity copy = pLevel->DuplicateEntity(m_Selection.entity);
        if (copy)
            m_Selection.SelectEntity(copy);
    }
}

void RSE::Editor::HandleSelectionShortcuts()
{
    if (ImGui::GetIO().WantTextInput)
        return;
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false))
        Defer([this]() { DeleteSelection(); });
    if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false))
        Defer([this]() { DuplicateSelection(); });
}

namespace
{
    const char* s_EditorCommandNames[] = { "editor.select", "editor.get_selection" };
}

void RSE::Editor::RegisterRemoteCommands()
{
#if RS_REMOTE_CONTROL_ENABLED
    using json = nlohmann::json;
    RS::RemoteControl::RegisterCommand({ "editor.select",
        "Selects an entity or a layer in the editor, as clicking it would: the Properties panel shows it. "
        "Give 'entity' or 'layer'; neither clears the selection.",
        R"({"type":"object","properties":{"entity":{"type":"integer"},"layer":{"type":"integer"}}})" },
        [this](const json& params, RS::RemoteControl::Reply reply)
        {
            RS::Level* pLevel = GetLevel();
            if (!pLevel)
                throw std::runtime_error("No level is open.");
            if (params.contains("entity") && !params["entity"].is_null())
                m_Selection.SelectEntity(RS::SceneRemote::ReadEntity(*pLevel, params["entity"]));
            else if (params.contains("layer") && !params["layer"].is_null())
                m_Selection.SelectLayer(RS::SceneRemote::ReadLayer(*pLevel, params["layer"]));
            else
                m_Selection.Clear();
            reply.Ok({ {"selected", true} });
        });

    RS::RemoteControl::RegisterCommand({ "editor.get_selection",
        "What is selected in the editor: an entity (with its components), a layer, or nothing.",
        R"({"type":"object","properties":{}})" },
        [this](const json&, RS::RemoteControl::Reply reply)
        {
            RS::Level* pLevel = GetLevel();
            if (pLevel && m_Selection.kind == EditorSelection::Kind::Entity && pLevel->IsValid(m_Selection.entity))
                reply.Ok({ {"kind", "entity"}, {"entity", RS::SceneRemote::EntityToJson(*pLevel, m_Selection.entity, true)} });
            else if (pLevel && m_Selection.kind == EditorSelection::Kind::Layer && pLevel->GetLayer(m_Selection.layer))
                reply.Ok({ {"kind", "layer"}, {"layer", m_Selection.layer}, {"name", pLevel->GetLayer(m_Selection.layer)->name} });
            else
                reply.Ok({ {"kind", "none"} });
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

void RSE::Editor::LoadPersistentData()
{
    std::string filePath = RS::CorePlatform::GetTemporaryDirectoryPath();
    filePath += m_sPersistentDataPath;

    m_PersistentData = RS::VMap::ReadFromDisk(filePath);
}

void RSE::Editor::SavePersistentData()
{
    std::string filePath = RS::CorePlatform::GetTemporaryDirectoryPath();
    filePath += m_sPersistentDataPath;
    RS::VMap::WriteToDisk(m_PersistentData, filePath, true);
}
