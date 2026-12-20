#include "SandboxApp.h"

#include "Core/CorePlatform.h"
#include "Loaders/openfbx/FBXLoader.h"

#include "Maths/GLMDefines.h"
#include "glm/vec4.hpp"
#include "glm/mat4x4.hpp"
#include "glm/ext/matrix_transform.hpp"
#include "glm/ext/matrix_clip_space.hpp"

#include "Graphics/RenderCore.h"
#include "Core/Console.h"
#include "Render/ImGuiRenderer.h"
#include "Render/Renderer.h"
#include "Profiler/Profiler.h"

RS_ADD_GLOBAL_CONSOLE_VAR(bool, "Sandbox.debug1", g_Debug1, false, "A debug bool");
RS_ADD_GLOBAL_CONSOLE_VAR(float, "Sandbox.translation.x", g_TranslationX, 0.f, "Translation X");

using namespace RS;

namespace
{
    constexpr uint32 PatternSize = 1024;
    constexpr int32 GFX_PATTERN_OCTAVES = 48;

    struct PatternBindings : public RHI::ShaderBindings
    {
        RSE_TEXTURE_RW_BINDING(output);
        RSE_SCALAR_CONSTANT_BINDING(GFX_PATTERN_OCTAVES);
        RSE_SCALAR_BINDING(uint32, size);
        RSE_SCALAR_BINDING(float, time);
    };
}

SandboxApp::SandboxApp()
{
    Init();
}

SandboxApp::~SandboxApp()
{
    // Resources are released when the GPU is done with them.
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
    if (!m_pPipeline)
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

    // Everything the pass reads, copied now: it is recorded on the render thread while the next frame is updated.
    struct VertexData
    {
        glm::mat4 transform;
        glm::mat4 camera;
    };
    const float scale = 0.5f;
    VertexData sword;
    sword.camera = glm::transpose(m_Camera.GetMatrix());
    sword.transform =
    {
        scale, 0.f, 0.f, 0.f,
        0.f, scale, 0.f, 0.f,
        0.f, 0.f, scale, 0.0f,
        0.f, 0.f, 0.f, 1.f
    };
    VertexData suzanne = sword;
    suzanne.transform = glm::transpose(glm::translate(glm::vec3{ g_TranslationX, 0.0f, 0.0f }) * sword.transform * glm::rotate(-3.1415f * 0.5f, glm::vec3{ 1.f, 0.f, 0.0f }));

    RS::RenderGraph& graph = RS::Renderer::Get()->GetGraph();

    // The pattern: this frame's compute pass writes one texture, the meshes sample the one written the frame before.
    // The passes share no resource, so the compute queue runs next to the graphics queue (r.asyncCompute 0: in order).
    RHI::Ref<RHI::Texture> pPattern = m_pNullTexture;
    if (m_pPatternPipeline)
    {
        const uint64 write = m_PatternFrame++ % 2;
        pPattern = m_pPatternTextures[1 - write];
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

    // The depth buffer only lives during the pass, so it is a transient resource of the graph.
    const RS::RGTexture color = graph.Import(m_pColorTarget);
    struct MeshPassData { RS::RGTexture color, depth; };
    graph.AddPass<MeshPassData>("Sandbox Meshes", RS::RGQueue::Graphics,
        [&](RS::RGBuilder& builder, MeshPassData& data)
        {
            data.color = builder.WriteRenderTarget(color);
            data.depth = builder.WriteDepth(builder.Create(RHI::TextureDesc::DepthStencil("Sandbox Depth",
                m_pColorTarget->GetWidth(), m_pColorTarget->GetHeight(), RS::Format::D32_FLOAT)));
            builder.Read(m_pNormalTexture);
            builder.Read(pPattern);
            builder.Read(m_pVertexBuffer, RHI::ResourceState::VertexAndConstantBuffer);
            builder.Read(m_pVertexBuffer2, RHI::ResourceState::VertexAndConstantBuffer);
        },
        [pPipeline = m_pPipeline, pNormalTexture = m_pNormalTexture,
         pPattern, pVertexBuffer = m_pVertexBuffer, pVertexBuffer2 = m_pVertexBuffer2,
         numVertices = m_NumVertices, numVertices2 = m_NumVertices2, sword, suzanne](const MeshPassData& data, RS::RGContext& ctx)
        {
            RHI::CommandContext& context = ctx.GetCommandContext();
            RHI::Texture* pColor = &ctx.Get(data.color);
            RHI::Texture* pDepth = &ctx.Get(data.depth);
            context.SetRenderTarget(pColor, pDepth);
            context.ClearColor(*pColor);
            context.ClearDepth(*pDepth);
            context.SetPipeline(*pPipeline);
            context.SetViewportAndScissor(0, 0, pColor->GetWidth(), pColor->GetHeight());

            struct PixelData
            {
                float tint[4] = { 1.0, 1.0, 1.0, 1.0 };
                uint32 texIndex[4] = { 0, 1, 1, 1 };
            } pixelData;
            context.SetPushConstants(Param::PixelData, pixelData);

            struct PixelData2
            {
                float miscData[4] = { 1.0, 1.0, 1.0, 1.0 };
            } pixelData2;
            context.SetDynamicConstantBuffer(Param::PixelData2, pixelData2);

            context.SetDynamicConstantBuffer(Param::VertexData, sword);
            context.SetShaderResource(Param::Textures, 0, *pNormalTexture);
            context.SetShaderResource(Param::Textures, 1, *pPattern);
            if (pVertexBuffer)
            {
                context.SetVertexBuffer(0, *pVertexBuffer);
                context.Draw(numVertices);
            }

            context.SetDynamicConstantBuffer(Param::VertexData, suzanne);
            if (pVertexBuffer2)
            {
                context.SetVertexBuffer(0, *pVertexBuffer2);
                context.Draw(numVertices2);
            }
        });

    if (RS::Console::Get()->IsEnabled())
        RS::ImGuiRenderer::Get()->Draw([]() { RS::Console::Get()->Render(); });
    // The console and the profiler overlay (when open) are drawn on top of the scene.
    RS::Renderer::Get()->Present(m_pColorTarget);
}

void SandboxApp::Init()
{
    RS::Engine::SetInternalDataFilePath("./../../Assets/");
    RS::Engine::SetDataFilePath("./Assets/");

    RHI::Device* pDevice = RHI::GetDevice();
    RS_ASSERT(pDevice != nullptr, "The sandbox needs the RHI device. Initialize the EngineLoop first.");

    if (!CreatePipeline())
        RS_LOG_CRITICAL("Sandbox: failed to create the mesh pipeline. Nothing will be rendered.");

    auto createVertexBuffer = [&](const char* pFileName, const std::string& name, uint32& outVertexCount) -> RHI::Ref<RHI::Buffer>
    {
        std::unique_ptr<RS::Mesh> pMesh(RS::FBXLoader::Load(pFileName));
        if (!pMesh || pMesh->vertices.empty())
        {
            RS_LOG_ERROR("Sandbox: could not load the mesh '{}'.", pFileName);
            outVertexCount = 0;
            return nullptr;
        }
        outVertexCount = (uint32)pMesh->vertices.size();
        return pDevice->CreateBuffer(RHI::BufferDesc::VertexBuffer(name, outVertexCount, sizeof(RS::Vertex)), pMesh->vertices.data());
    };
    m_pVertexBuffer = createVertexBuffer("Sword2.fbx", "Sword Vertex Buffer", m_NumVertices);
    m_pVertexBuffer2 = createVertexBuffer("Suzanne.fbx", "Suzanne Vertex Buffer", m_NumVertices2);

    auto loadTexture = [&](const std::string& path) -> RHI::Ref<RHI::Texture>
    {
        std::unique_ptr<RS::CorePlatform::Image> pImage = RS::CorePlatform::Get()->LoadImageData(path, RS::Format::RGBA8_UNORM, RS::CorePlatform::ImageFlag::FLIP_Y);
        if (!pImage || !pImage->pData)
        {
            RS_LOG_ERROR("Sandbox: could not load the texture '{}'.", path);
            const uint32 magenta = 0xFFFF00FF;
            return pDevice->CreateTexture2D(path + " (missing)", 1, 1, RS::Format::RGBA8_UNORM, &magenta);
        }
        return pDevice->CreateTexture2D(path, pImage->width, pImage->height, pImage->format, pImage->pData);
    };
    m_pNormalTexture = loadTexture("flyToYourDream.jpg");
    m_pNullTexture = loadTexture("NullTexture.png");
    CreatePatternPass();

    CreateRenderTargets(RS::Display::Get()->GetWidth(), RS::Display::Get()->GetHeight());

    float aspect = RS::Display::Get()->GetAspectRatio();
    m_Camera.Init(aspect, 45.f, { 0.f, 1.f, -2.f }, { 0.f, 1.0f, 1.0f }, 1.0f, 10.f);
}

void SandboxApp::CreatePatternPass()
{
    RHI::Device* pDevice = RHI::GetDevice();
    if (!pDevice->GetCapabilities().supportsBindlessResources)
        return; // The meshes sample the null texture instead.

    RHI::ShaderDesc shaderDesc;
    shaderDesc.path = "Pattern.rshader";
    shaderDesc.typeFlags = ShaderTypeFlag::Compute;
    shaderDesc.bindings = &RHI::ShaderBindingLayout::Get<PatternBindings>();
    RHI::ComputePipelineDesc pipelineDesc;
    pipelineDesc.name = "Sandbox Pattern Pipeline";
    pipelineDesc.shader = pDevice->CreateShader(shaderDesc);
    if (!pipelineDesc.shader)
    {
        RS_LOG_ERROR("Sandbox: failed to compile Pattern.rshader. The meshes sample the null texture instead.");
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

bool SandboxApp::CreatePipeline()
{
    RHI::Device* pDevice = RHI::GetDevice();

    RHI::ShaderDesc shaderDesc;
    shaderDesc.path = "MeshShader.hlsl";
    shaderDesc.typeFlags = ShaderTypeFlag::Pixel | ShaderTypeFlag::Vertex;
    RHI::Ref<RHI::Shader> pShader = pDevice->CreateShader(shaderDesc);
    if (!pShader)
        return false;

    const uint32 bindlessTextureSpace = 2;
    RHI::BindingLayoutDesc layoutDesc;
    layoutDesc.name = "Sandbox Binding Layout";
    layoutDesc.parameters.resize(4);
    layoutDesc.parameters[Param::PixelData] = RHI::BindingParameter::PushConstants(0, 4 * 2);
    layoutDesc.parameters[Param::PixelData2] = RHI::BindingParameter::ConstantBuffer(1);
    layoutDesc.parameters[Param::VertexData] = RHI::BindingParameter::ConstantBuffer(2);
    layoutDesc.parameters[Param::Textures] = RHI::BindingParameter::Table({ RHI::DescriptorRange::SRV(0, 2, bindlessTextureSpace) });
    RHI::SamplerDesc pointSampler = RHI::SamplerDesc::Create(RHI::SamplerDesc::Filter::Point, RHI::SamplerDesc::AddressMode::Wrap);
    layoutDesc.staticSamplers.push_back({ pointSampler, 0 });
    m_pBindingLayout = pDevice->CreateBindingLayout(layoutDesc);
    if (!m_pBindingLayout)
        return false;

    RHI::GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.name = "Sandbox Mesh Pipeline";
    pipelineDesc.shader = pShader;
    pipelineDesc.bindingLayout = m_pBindingLayout;
    pipelineDesc.rasterizerState = RenderCore::RasterizerTwoSided;
    pipelineDesc.blendState = RenderCore::BlendPreMultiplied;
    pipelineDesc.depthStencilState = RenderCore::DepthStateReadWrite;
    pipelineDesc.inputLayout = {
        { "SV_POSITION", 0, RS::Format::RGB32_FLOAT, 0, 0, RHI::InputClassification::PerVertex, 0 },
        { "NORMAL", 0, RS::Format::RGB32_FLOAT, 0, 12, RHI::InputClassification::PerVertex, 0 },
        { "UV", 0, RS::Format::RG32_FLOAT, 0, 24, RHI::InputClassification::PerVertex, 0 },
    };
    pipelineDesc.renderTargetFormats = { RS::Format::RGBA8_UNORM };
    pipelineDesc.depthStencilFormat = RS::Format::D32_FLOAT;
    m_pPipeline = pDevice->CreateGraphicsPipeline(pipelineDesc);
    return m_pPipeline != nullptr;
}
