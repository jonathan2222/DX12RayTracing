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
#include "Profiler/Profiler.h"

RS_ADD_GLOBAL_CONSOLE_VAR(bool, "Sandbox.debug1", g_Debug1, false, "A debug bool");
RS_ADD_GLOBAL_CONSOLE_VAR(float, "Sandbox.translation.x", g_TranslationX, 0.f, "Translation X");

using namespace RS;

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
    RHI::Device* pDevice = RHI::GetDevice();
    auto pContext = pDevice->BeginCommandContext("Sandbox");
    {
        RS_PROFILE_GPU_SCOPE(*pContext, "Meshes");

        pContext->SetRenderTarget(m_pColorTarget.get(), m_pDepthTarget.get());
        pContext->ClearColor(*m_pColorTarget);
        pContext->ClearDepth(*m_pDepthTarget);
        pContext->SetPipeline(*m_pPipeline);
        pContext->SetViewportAndScissor(0, 0, m_pColorTarget->GetWidth(), m_pColorTarget->GetHeight());

        struct PixelData
        {
            float tint[4] = { 1.0, 1.0, 1.0, 1.0 };
            uint32 texIndex[4] = { 0, 1, 1, 1 };
        } pixelData;
        pContext->SetPushConstants(Param::PixelData, pixelData);

        struct PixelData2
        {
            float miscData[4] = { 1.0, 1.0, 1.0, 1.0 };
        } pixelData2;
        pContext->SetDynamicConstantBuffer(Param::PixelData2, pixelData2);

        struct VertexData
        {
            glm::mat4 transform;
            glm::mat4 camera;
        } vertexData;

        static bool sCameraIsActive = false;
        if (RS::Input::Get()->IsKeyClicked(RS::Key::C))
        {
            sCameraIsActive ^= 1;
            if (sCameraIsActive) RS::Input::Get()->LockMouse();
            else                 RS::Input::Get()->UnlockMouse();
        }
        if (sCameraIsActive)
            m_Camera.Update(frameStats.frame.currentDT);

        const float scale = 0.5f;
        vertexData.camera = glm::transpose(m_Camera.GetMatrix());
        vertexData.transform =
        {
            scale, 0.f, 0.f, 0.f,
            0.f, scale, 0.f, 0.f,
            0.f, 0.f, scale, 0.0f,
            0.f, 0.f, 0.f, 1.f
        };
        pContext->SetDynamicConstantBuffer(Param::VertexData, vertexData);
        pContext->SetShaderResource(Param::Textures, 0, *m_pNormalTexture);
        pContext->SetShaderResource(Param::Textures, 1, *m_pNullTexture);

        pContext->SetVertexBuffer(0, *m_pVertexBuffer);
        pContext->Draw(m_NumVertices);

        vertexData.transform = glm::transpose(glm::translate(glm::vec3{ g_TranslationX, 0.0f, 0.0f }) * vertexData.transform * glm::rotate(-3.1415f * 0.5f, glm::vec3{ 1.f, 0.f, 0.0f }));
        pContext->SetDynamicConstantBuffer(Param::VertexData, vertexData);
        pContext->SetVertexBuffer(0, *m_pVertexBuffer2);
        pContext->Draw(m_NumVertices2);
    }

    if (RS::Console::Get()->IsEnabled())
        RS::ImGuiRenderer::Get()->Draw([]() { RS::Console::Get()->Render(); });
    // Draws the console and the profiler overlay (when open) on top of the scene.
    RS::ImGuiRenderer::Get()->Render(*m_pColorTarget, pContext.get());

    // Present finishes the context.
    pDevice->GetSwapChain()->Present(*m_pColorTarget, pContext.get());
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

    CreateRenderTargets(RS::Display::Get()->GetWidth(), RS::Display::Get()->GetHeight());

    float aspect = RS::Display::Get()->GetAspectRatio();
    m_Camera.Init(aspect, 45.f, { 0.f, 1.f, -2.f }, { 0.f, 1.0f, 1.0f }, 1.0f, 10.f);
}

void SandboxApp::CreateRenderTargets(uint32 width, uint32 height)
{
    RHI::Device* pDevice = RHI::GetDevice();
    m_pColorTarget = pDevice->CreateTexture(RHI::TextureDesc::RenderTarget("Sandbox Color", width, height, RS::Format::RGBA8_UNORM,
        RHI::ClearValue::Color(0.2f, 0.5f, 0.1f, 1.0f)));
    m_pDepthTarget = pDevice->CreateTexture(RHI::TextureDesc::DepthStencil("Sandbox Depth", width, height, RS::Format::D32_FLOAT));
    RS_ASSERT(m_pColorTarget && m_pDepthTarget, "Sandbox: failed to create the render targets ({}x{}).", width, height);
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
