#include "SandboxApp.h"

#include "Maths/GLMDefines.h"
#include "glm/vec4.hpp"
#include "glm/mat4x4.hpp"

#include "Core/Console.h"
#include "Render/ImGuiRenderer.h"
#include "Render/Renderer.h"
#include "Profiler/Profiler.h"
#include "Scene/Components.h"

RS_ADD_GLOBAL_CONSOLE_VAR(bool, "Sandbox.debug1", g_Debug1, false, "A debug bool");
RS_ADD_GLOBAL_CONSOLE_VAR(float, "Sandbox.translation.x", g_TranslationX, 0.f, "Translation X of Suzanne");
RS_ADD_GLOBAL_CONSOLE_VAR(int32, "Sandbox.meshGrid", g_MeshGrid, 0, "Stress test: a grid of N x N meshes (cubes, spheres and Suzannes) in front of the camera. 0: none.");

using namespace RS;

namespace
{
    constexpr uint32 PatternSize = 1024;
    constexpr int32 GFX_PATTERN_OCTAVES = 48;
    constexpr const char* PatternTextureName = "@SandboxPattern";

    struct PatternBindings : public RHI::ShaderBindings
    {
        RSE_TEXTURE_RW_BINDING(output);
        RSE_SCALAR_CONSTANT_BINDING(GFX_PATTERN_OCTAVES);
        RSE_SCALAR_BINDING(uint32, size);
        RSE_SCALAR_BINDING(float, time);
    };
}

SandboxApp::SandboxApp()
    : m_Level("Sandbox")
{
    Init();
}

SandboxApp::~SandboxApp()
{
    // Resources are released when the GPU is done with them.
    m_MeshRenderer.Release();
}

void SandboxApp::FixedTick()
{
}

void SandboxApp::OnSizeChange(uint32 width, uint32 height, bool isFullscreen, bool windowed)
{
    RS_UNUSED(isFullscreen);
    RS_UNUSED(windowed);
    if (width == 0 || height == 0)
        return;
    CreateRenderTargets(width, height);
    m_Camera.Init((float)width / (float)height, 45.f, { 0.f, 1.f, -2.f }, { 0.f, 1.0f, 1.0f }, 1.0f, 10.f);
}

void SandboxApp::Tick(const RS::FrameStats& frameStats)
{
    if (!m_MeshRenderer.IsReady())
        return;

    RS_PROFILE_FUNCTION();

    static bool sCameraIsActive = false;
    if (RS::Input::Get()->IsKeyClicked(RS::Key::C))
    {
        sCameraIsActive ^= 1;
        if (sCameraIsActive) RS::Input::Get()->LockMouse();
        else                 RS::Input::Get()->UnlockMouse();
    }
    if (sCameraIsActive)
        m_Camera.Update(frameStats.frame.currentDT);

    // The level: Suzanne follows the console variable, then the world transforms are updated.
    if (m_Level.IsValid(m_Suzanne))
        m_Level.GetRegistry().Get<TransformComponent>(m_Suzanne).position.x = g_TranslationX;
    if (g_MeshGrid != m_GridSize)
        UpdateMeshGrid(std::clamp(g_MeshGrid, 0, 1000));
    m_Level.Update(frameStats.frame.currentDT, true);

    RS::Renderer* pRenderer = RS::Renderer::Get();
    RS::RenderGraph& graph = pRenderer->GetGraph();

    // The pattern: this frame's compute pass writes one texture, the meshes sample the one written the frame before
    // (as the application texture "@SandboxPattern", which Suzanne's MeshComponent names). The passes share no
    // resource, so the compute queue runs next to the graphics queue (r.asyncCompute 0: in order).
    if (m_pPatternPipeline)
    {
        const uint64 write = m_PatternFrame++ % 2;
        pRenderer->GetTextures().SetNamed(PatternTextureName, m_pPatternTextures[1 - write]);
        m_PatternTime += frameStats.frame.currentDT;
        struct PatternData { RS::RGTexture output; };
        graph.AddPass<PatternData>("Sandbox Pattern", RS::RGQueue::AsyncCompute,
            [&](RS::RGBuilder& builder, PatternData& data) { data.output = builder.Write(m_pPatternTextures[write], RHI::ResourceState::UnorderedAccess); },
            [pPipeline = m_pPatternPipeline, time = m_PatternTime](const PatternData& data, RS::RGContext& ctx)
            {
                PatternBindings bindings;
                bindings.output = ctx.GetRef(data.output);
                bindings.size = PatternSize;
                bindings.time = time;
                ctx->SetPipeline(*pPipeline);
                ctx->SetBindings(bindings);
                ctx->Dispatch2D(PatternSize, PatternSize, 8, 8);
            });
    }

    // The meshes, collected now: they are drawn on the render thread while the next frame is updated. The depth
    // buffer only lives during the pass, so it is a transient resource of the graph.
    std::shared_ptr<const MeshDrawList> pMeshes = m_MeshRenderer.Extract(graph, m_Level, m_Camera.GetMatrix());
    const RS::RGTexture color = graph.Import(m_pColorTarget);
    struct MeshPassData { RS::RGTexture color, depth; };
    graph.AddPass<MeshPassData>("Sandbox Meshes", RS::RGQueue::Graphics,
        [&](RS::RGBuilder& builder, MeshPassData& data)
        {
            data.color = builder.WriteRenderTarget(color);
            data.depth = builder.WriteDepth(builder.Create(RHI::TextureDesc::DepthStencil("Sandbox Depth",
                m_pColorTarget->GetWidth(), m_pColorTarget->GetHeight(), RS::Format::D32_FLOAT)));
            MeshRenderer::DeclareReads(builder, *pMeshes);
        },
        [pMeshes](const MeshPassData& data, RS::RGContext& ctx)
        {
            RHI::Texture* pColor = &ctx.Get(data.color);
            RHI::Texture* pDepth = &ctx.Get(data.depth);
            ctx->SetRenderTarget(pColor, pDepth);
            ctx->ClearColor(*pColor);
            ctx->ClearDepth(*pDepth);
            ctx->SetViewportAndScissor(0, 0, pColor->GetWidth(), pColor->GetHeight());
            MeshRenderer::Draw(ctx, *pMeshes);
        });

    if (RS::Console::Get()->IsEnabled())
        RS::ImGuiRenderer::Get()->Draw([]() { RS::Console::Get()->Render(); });
    // The console and the profiler overlay (when open) are drawn on top of the scene.
    pRenderer->Present(m_pColorTarget);
}

void SandboxApp::Init()
{
    RS::Engine::SetInternalDataFilePath("./../../Assets/");
    RS::Engine::SetDataFilePath("./Assets/");

    RHI::Device* pDevice = RHI::GetDevice();
    RS_ASSERT(pDevice != nullptr, "The sandbox needs the RHI device. Initialize the EngineLoop first.");

    if (!m_MeshRenderer.Init(RS::Format::RGBA8_UNORM, RS::Format::D32_FLOAT))
        RS_LOG_CRITICAL("Sandbox: failed to create the mesh renderer. Nothing will be rendered.");
    CreatePatternPass();
    CreateLevel();

    CreateRenderTargets(RS::Display::Get()->GetWidth(), RS::Display::Get()->GetHeight());

    float aspect = RS::Display::Get()->GetAspectRatio();
    m_Camera.Init(aspect, 45.f, { 0.f, 1.f, -2.f }, { 0.f, 1.0f, 1.0f }, 1.0f, 10.f);
}

void SandboxApp::CreateLevel()
{
    // Two FBX models, half size. The meshes and textures are loaded by the MeshRenderer when it first draws them.
    const LayerId layer = m_Level.CreateLayer("Models");
    ECS::Registry& registry = m_Level.GetRegistry();

    ECS::Entity sword = m_Level.CreateEntity("Sword", layer);
    registry.Get<TransformComponent>(sword).scale = glm::vec3(0.5f);
    MeshComponent& swordMesh = registry.Add<MeshComponent>(sword);
    swordMesh.mesh = "Sword2.fbx";
    swordMesh.texture = "flyToYourDream.jpg";

    m_Suzanne = m_Level.CreateEntity("Suzanne", layer);
    TransformComponent& transform = registry.Get<TransformComponent>(m_Suzanne);
    transform.rotation = glm::vec3(-90.f, 0.f, 0.f);
    transform.scale = glm::vec3(0.5f);
    MeshComponent& suzanneMesh = registry.Add<MeshComponent>(m_Suzanne);
    suzanneMesh.mesh = "Suzanne.fbx";
    suzanneMesh.texture = m_pPatternPipeline ? PatternTextureName : "NullTexture.png";

    // A floor below the models (and below the mesh grid) that their ray traced shadows fall on.
    ECS::Entity ground = m_Level.CreateEntity("Ground", layer);
    TransformComponent& groundTransform = registry.Get<TransformComponent>(ground);
    groundTransform.position = glm::vec3(0.f, -0.6f, 2.f);
    groundTransform.scale = glm::vec3(8.f, 1.f, 8.f);
    MeshComponent& groundMesh = registry.Add<MeshComponent>(ground);
    groundMesh.mesh = "@Plane";
    groundMesh.color = glm::vec4(0.6f, 0.6f, 0.65f, 1.f);
}

void SandboxApp::UpdateMeshGrid(int32 size)
{
    RS_PROFILE_FUNCTION();
    for (ECS::Entity entity : m_GridEntities)
        m_Level.DestroyEntity(entity);
    m_GridEntities.clear();
    m_GridSize = size;
    if (size <= 0)
        return;

    if (m_GridLayer == RS::InvalidLayerId)
        m_GridLayer = m_Level.CreateLayer("Grid");
    // In the XZ plane below the models, from in front of the camera away from it. Three meshes take turns.
    static const char* s_Meshes[] = { "@Cube", "@Sphere", "Suzanne.fbx" };
    ECS::Registry& registry = m_Level.GetRegistry();
    const float spacing = 0.3f;
    m_GridEntities.reserve((size_t)size * size);
    for (int32 z = 0; z < size; ++z)
    {
        for (int32 x = 0; x < size; ++x)
        {
            const ECS::Entity entity = m_Level.CreateEntity("Grid", m_GridLayer);
            TransformComponent& transform = registry.Get<TransformComponent>(entity);
            transform.position = glm::vec3(((float)x - (float)(size - 1) * 0.5f) * spacing, -0.5f, 0.5f + (float)z * spacing);
            transform.scale = glm::vec3(0.15f);
            const uint32 kind = (uint32)(x + z) % 3;
            if (kind == 2)
                transform.rotation = glm::vec3(-90.f, 0.f, 0.f);
            MeshComponent& mesh = registry.Add<MeshComponent>(entity);
            mesh.mesh = s_Meshes[kind];
            mesh.color = glm::vec4((float)x / (float)size, 0.4f, (float)z / (float)size, 1.f);
            m_GridEntities.push_back(entity);
        }
    }
    RS_LOG_INFO("Sandbox: mesh grid of {} meshes.", m_GridEntities.size());
}

void SandboxApp::CreatePatternPass()
{
    RHI::Device* pDevice = RHI::GetDevice();
    if (!pDevice->GetCapabilities().supportsBindlessResources)
        return;

    RHI::ShaderDesc shaderDesc;
    shaderDesc.path = "Pattern.rshader";
    shaderDesc.typeFlags = ShaderTypeFlag::Compute;
    shaderDesc.bindings = &RHI::ShaderBindingLayout::Get<PatternBindings>();
    RHI::ComputePipelineDesc pipelineDesc;
    pipelineDesc.name = "Sandbox Pattern Pipeline";
    pipelineDesc.shader = pDevice->CreateShader(shaderDesc);
    if (!pipelineDesc.shader)
    {
        RS_LOG_ERROR("Sandbox: failed to compile Pattern.rshader. Suzanne gets the null texture instead.");
        return;
    }
    for (uint32 i = 0; i < 2; ++i)
    {
        m_pPatternTextures[i] = pDevice->CreateTexture(RHI::TextureDesc::Texture2D(std::format("Sandbox Pattern {}", i), PatternSize, PatternSize,
            RS::Format::RGBA8_UNORM, RHI::TextureUsage::ShaderResource | RHI::TextureUsage::UnorderedAccess));
        if (!m_pPatternTextures[i])
            return;
    }
    m_pPatternPipeline = pDevice->CreateComputePipeline(pipelineDesc); // The device's bindless layout.
}

void SandboxApp::CreateRenderTargets(uint32 width, uint32 height)
{
    RHI::Device* pDevice = RHI::GetDevice();
    m_pColorTarget = pDevice->CreateTexture(RHI::TextureDesc::RenderTarget("Sandbox Color", width, height, RS::Format::RGBA8_UNORM,
        RHI::ClearValue::Color(0.2f, 0.5f, 0.1f, 1.0f)));
    RS_ASSERT(m_pColorTarget, "Sandbox: failed to create the render targets ({}x{}).", width, height);
}
