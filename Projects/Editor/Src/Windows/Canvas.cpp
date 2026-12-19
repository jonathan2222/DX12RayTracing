#include "PreCompiled.h"
#include "Canvas.h"

#include "Core/Display.h"
#include "Core/Console.h"
#include "Core/CorePlatform.h"
#include "Graphics/RenderCore.h"
#include "Profiler/Profiler.h"

using namespace RS;

RS_ADD_GLOBAL_CONSOLE_VAR(bool, "Canvas.debug1", g_Debug1, false, "A debug var");

void RSE::Canvas::Init()
{
    RHI::Device* pDevice = RHI::GetDevice();
    RS_ASSERT(pDevice, "Canvas: the RHI device must be created before the editor windows.");

    CreatePipeline();

    struct Vertex
    {
        float position[3];
        float color[4];
        float uv[2];
    };

    const float scale = 0.5f;
    Vertex quadVertices[] =
    {
        { { -scale, +scale, 0.0f }, { 1.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 1.0f } }, // TL
        { { +scale, +scale, 0.0f }, { 0.0f, 1.0f, 0.0f, 1.0f }, { 1.0f, 1.0f } }, // TR
        { { -scale, -scale, 0.0f }, { 1.0f, 0.0f, 1.0f, 1.0f }, { 0.0f, 0.0f } }, // BL

        { { +scale, +scale, 0.0f }, { 0.0f, 1.0f, 0.0f, 1.0f }, { 1.0f, 1.0f } }, // TR
        { { +scale, -scale, 0.0f }, { 0.0f, 0.0f, 1.0f, 1.0f }, { 1.0f, 0.0f } }, // BR
        { { -scale, -scale, 0.0f }, { 1.0f, 0.0f, 1.0f, 1.0f }, { 0.0f, 0.0f } }  // BL
    };
    m_NumVertices = 6;
    m_pVertexBuffer = pDevice->CreateBuffer(RHI::BufferDesc::VertexBuffer("Canvas Quad", m_NumVertices, sizeof(Vertex)), quadVertices);

    m_pNormalTexture = LoadTexture("flyToYourDream.jpg");
    m_pNullTexture = LoadTexture("NullTexture.png");

    CreateRenderTarget(Display::Get()->GetWidth(), Display::Get()->GetHeight());
}

void RSE::Canvas::Release()
{
    // The device keeps the GPU objects alive until the GPU is done with them.
    m_pRenderTarget.reset();
    m_pNormalTexture.reset();
    m_pNullTexture.reset();
    m_pVertexBuffer.reset();
    m_pPipeline.reset();
    m_pBindingLayout.reset();
}

void RSE::Canvas::Update()
{
    if (!m_pPipeline || !m_pRenderTarget)
        return;

    // Follow the size of the window.
    if (m_WantedWidth > 0 && m_WantedHeight > 0 &&
        (m_WantedWidth != m_pRenderTarget->GetWidth() || m_WantedHeight != m_pRenderTarget->GetHeight()))
    {
        CreateRenderTarget(m_WantedWidth, m_WantedHeight);
        if (!m_pRenderTarget)
            return;
    }

    RS_PROFILE_SCOPE_G("Editor", "Canvas", 0);
    auto pContext = RHI::GetDevice()->BeginCommandContext("Canvas");
    {
        RS_PROFILE_GPU_SCOPE_G(*pContext, "Editor", "Canvas", 0);
        pContext->SetRenderTarget(m_pRenderTarget.get());
        const float clearColor[4] = { 0.1f, 0.7f, 0.3f, 1.0f };
        pContext->ClearColor(*m_pRenderTarget, clearColor);
        pContext->SetViewportAndScissor(0, 0, m_pRenderTarget->GetWidth(), m_pRenderTarget->GetHeight());
        pContext->SetPipeline(*m_pPipeline);

        struct PixelData
        {
            float tint[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
            uint32 texIndex[4] = { 0, 1, 1, 1 };
        } pixelData;
        pContext->SetPushConstants(Param::PixelData, pixelData);

        struct PixelData2
        {
            float tint[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
        } pixelData2;
        if (g_Debug1)
            pixelData2.tint[1] = 0.f;
        pContext->SetDynamicConstantBuffer(Param::PixelData2, pixelData2);

        pContext->SetShaderResource(Param::Textures, 0, *m_pNormalTexture);
        pContext->SetShaderResource(Param::Textures, 1, *m_pNullTexture);
        pContext->SetVertexBuffer(0, *m_pVertexBuffer);
        pContext->Draw(m_NumVertices);
    }
    // The texture is read by ImGui later this frame.
    pContext->Transition(*m_pRenderTarget, RHI::ResourceState::PixelShaderResource);
    pContext->Finish();
}

void RSE::Canvas::Render()
{
    if (ImGui::Begin(m_Name.c_str()))
    {
        // Allows us to fill the window.
        ImGui::BeginChild("Canvas Texture Child");
        ImVec2 windowSize = ImGui::GetContentRegionAvail();
        m_WantedWidth = (uint32)std::max(windowSize.x, 0.f);
        m_WantedHeight = (uint32)std::max(windowSize.y, 0.f);

        if (m_pRenderTarget)
            ImGui::Image(ImGuiRenderer::Get()->GetImTextureID(m_pRenderTarget), windowSize);
        else
            ImGui::TextColored(ImVec4(1.0f, 0.0f, 0.0f, 1.0f), "Canvas render target is missing, see the log.");
        ImGui::EndChild();
    }
    ImGui::End();
}

void RSE::Canvas::CreatePipeline()
{
    RHI::Device* pDevice = RHI::GetDevice();

    const uint32 bindlessTextureSpace = 2;
    RHI::BindingLayoutDesc layoutDesc;
    layoutDesc.name = "Canvas Binding Layout";
    layoutDesc.parameters.resize(3);
    layoutDesc.parameters[Param::PixelData] = RHI::BindingParameter::PushConstants(0, 8, 0, RHI::ShaderVisibility::Pixel);
    layoutDesc.parameters[Param::PixelData2] = RHI::BindingParameter::ConstantBuffer(1, 0, RHI::ShaderVisibility::Pixel);
    layoutDesc.parameters[Param::Textures] = RHI::BindingParameter::Table({ RHI::DescriptorRange::SRV(0, 2, bindlessTextureSpace) }, RHI::ShaderVisibility::Pixel);
    layoutDesc.staticSamplers.push_back({ RHI::SamplerDesc::Create(RHI::SamplerDesc::Filter::Point, RHI::SamplerDesc::AddressMode::Wrap), 0 });
    m_pBindingLayout = pDevice->CreateBindingLayout(layoutDesc);
    if (!m_pBindingLayout)
    {
        RS_LOG_ERROR("Canvas: failed to create the binding layout. The canvas will not render.");
        return;
    }

    RHI::ShaderDesc shaderDesc;
    shaderDesc.path = "TmpCore3Shaders.hlsl";
    shaderDesc.isInternalPath = true;
    shaderDesc.typeFlags = ShaderTypeFlag::Pixel | ShaderTypeFlag::Vertex;
    RHI::Ref<RHI::Shader> pShader = pDevice->CreateShader(shaderDesc);
    if (!pShader)
    {
        RS_LOG_ERROR("Canvas: failed to compile '{}'. The canvas will not render.", shaderDesc.path);
        return;
    }

    RHI::GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.name = "Canvas Pipeline";
    pipelineDesc.shader = pShader;
    pipelineDesc.bindingLayout = m_pBindingLayout;
    pipelineDesc.blendState = RenderCore::BlendDisable;
    pipelineDesc.depthStencilState = RenderCore::DepthStateDisabled;
    pipelineDesc.rasterizerState = RenderCore::RasterizerTwoSided;
    pipelineDesc.inputLayout = {
        { "POSITION", 0, Format::RGB32_FLOAT, 0, 0, RHI::InputClassification::PerVertex, 0 },
        { "COLOR", 0, Format::RGBA32_FLOAT, 0, 12, RHI::InputClassification::PerVertex, 0 },
        { "UV", 0, Format::RG32_FLOAT, 0, 28, RHI::InputClassification::PerVertex, 0 },
    };
    pipelineDesc.renderTargetFormats = { Format::RGBA8_UNORM };
    m_pPipeline = pDevice->CreateGraphicsPipeline(pipelineDesc);
    if (!m_pPipeline)
        RS_LOG_ERROR("Canvas: failed to create the pipeline. The canvas will not render.");
}

void RSE::Canvas::CreateRenderTarget(uint32 width, uint32 height)
{
    m_pRenderTarget = RHI::GetDevice()->CreateTexture(RHI::TextureDesc::RenderTarget("Canvas Texture", width, height, Format::RGBA8_UNORM,
        RHI::ClearValue::Color(0.1f, 0.7f, 0.3f, 1.0f)));
    if (!m_pRenderTarget)
        RS_LOG_ERROR("Canvas: failed to create the render target ({}x{}).", width, height);
}

RHI::Ref<RHI::Texture> RSE::Canvas::LoadTexture(const std::string& path)
{
    RHI::Device* pDevice = RHI::GetDevice();
    std::unique_ptr<CorePlatform::Image> pImage = CorePlatform::Get()->LoadImageData(path, Format::RGBA8_UNORM, CorePlatform::ImageFlag::FLIP_Y, true);
    if (!pImage || !pImage->pData)
    {
        RS_LOG_WARNING("Canvas: could not load '{}', using a magenta texture instead.", path);
        const uint32 magenta = 0xFFFF00FF;
        return pDevice->CreateTexture2D(path + " (missing)", 1, 1, Format::RGBA8_UNORM, &magenta);
    }
    return pDevice->CreateTexture2D(path, pImage->width, pImage->height, pImage->format, pImage->pData);
}
