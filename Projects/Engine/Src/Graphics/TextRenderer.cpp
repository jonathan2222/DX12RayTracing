#include "PreCompiled.h"
#include "TextRenderer.h"

#include "Maths/GLMDefines.h"
#include "glm/gtc/matrix_transform.hpp"
#include "glm/ext/matrix_clip_space.hpp"

#include "Utils/Utils.h"
#include "Core/Console.h"
#include "Graphics/RenderCore.h"
#include "Profiler/Profiler.h"

RS_ADD_GLOBAL_CONSOLE_VAR(float, "Core.TextRenderer.threshold", g_Threshold, 0.55f, "SDF text threshold");

namespace
{
    // Parameter indices in the text binding layout.
    constexpr uint32 c_ParamConstants = 0;
    constexpr uint32 c_ParamGlyph = 1;

    struct TextConstants
    {
        glm::mat4 projection;
        glm::vec3 textColor;
        float threshold;
    };
}

std::shared_ptr<RS::TextRenderer> RS::TextRenderer::Get()
{
    static std::shared_ptr<TextRenderer> s_TextRenderer = std::make_shared<TextRenderer>();
    return s_TextRenderer;
}

void RS::TextRenderer::Init()
{
    RS_ASSERT(RHI::Device::IsCreated(), "TextRenderer::Init needs the RHI device. Call it after EngineLoop::Init.");

    FT_Error error = FT_Init_FreeType(&m_pLibrary);
    RS_ASSERT(error == FT_Err_Ok, "Could not initialize FreeType (error {})!", (int)error);

    std::string fontPath = Engine::GetDataFilePath(true) + RS_FONT_PATH "arial.ttf";
    if (!AddFont(fontPath))
        RS_LOG_ERROR("TextRenderer: the default font could not be loaded. No text will be rendered.");
}

void RS::TextRenderer::Destory()
{
    if (m_pLibrary)
        FT_Done_FreeType(m_pLibrary);
    m_pLibrary = nullptr;
    m_TextureMapList.clear();
    m_FontNameToTextureListIndex.clear();
    m_Characters.clear();
    m_RenderItems.clear();
    m_pPipeline.reset();
    m_pBindingLayout.reset();
    m_pShader.reset();
}

bool RS::TextRenderer::AddFont(const std::string& fontPath)
{
    FT_Face pFace;
    FT_Error error = FT_New_Face(m_pLibrary, fontPath.c_str(), 0, &pFace);
    if (error != FT_Err_Ok)
    {
        RS_LOG_ERROR("TextRenderer: could not load font '{}' (FreeType error {})!", fontPath, (int)error);
        return false;
    }

    FT_Set_Pixel_Sizes(pFace, 0, (FT_UInt)FontSize);
    FT_GlyphSlot slot = pFace->glyph;

    RHI::Device* pDevice = RHI::GetDevice();
    const uint fontIndex = (uint)m_TextureMapList.size();
    std::unordered_map<char, RHI::Ref<RHI::Texture>> textures;
    m_Characters.clear();
    uint32 failedGlyphs = 0;
    for (unsigned char c = 0; c < 255; c++)
    {
        if (FT_Load_Char(pFace, c, FT_LOAD_RENDER) != FT_Err_Ok || FT_Render_Glyph(slot, FT_RENDER_MODE_SDF) != FT_Err_Ok)
        {
            ++failedGlyphs;
            continue;
        }

        // TODO: Render to an atlas instead of one texture per glyph.
        RHI::Ref<RHI::Texture> pTexture;
        if (slot->bitmap.width != 0 && slot->bitmap.rows != 0)
        {
            RHI::TextureDesc desc = RHI::TextureDesc::Texture2D(std::format("Font {} Glyph {}", fontIndex, (int)c), slot->bitmap.width, slot->bitmap.rows, Format::R8_UNORM);
            RHI::TextureData data;
            data.pData = slot->bitmap.buffer;
            data.rowPitch = (uint64)std::abs(slot->bitmap.pitch);
            pTexture = pDevice->CreateTexture(desc, &data, 1);
            if (!pTexture)
                RS_LOG_ERROR("TextRenderer: could not create the texture for glyph {} of '{}'.", (int)c, fontPath);
        }
        textures[(char)c] = pTexture; // nullptr for glyphs without pixels, like space.

        Character character = {
            (int)slot->bitmap.width, (int)slot->bitmap.rows,
            slot->bitmap_left, slot->bitmap_top,
            (uint)slot->advance.x
        };
        m_Characters.insert(std::pair<char, Character>((char)c, character));
    }

    if (failedGlyphs > 0)
        RS_LOG_DEBUG("TextRenderer: {} glyphs of '{}' could not be rendered.", failedGlyphs, fontPath);

    m_FontNameToTextureListIndex.insert(std::pair<std::string, uint>(fontPath, fontIndex));
    m_TextureMapList.push_back(std::move(textures));
    FT_Done_Face(pFace);
    RS_LOG_INFO("TextRenderer: loaded font '{}'.", fontPath);
    return true;
}

void RS::TextRenderer::RenderText(const std::string& txt, uint posX, uint posY, float scale, const glm::vec3& color)
{
    RenderItem item;
    item.text = txt;
    item.x = (float)posX;
    item.y = (float)posY;
    item.scale = scale;
    item.color = Color::ToColor32(color);
    m_RenderItems.push_back(item);
}

float RS::TextRenderer::MeasureText(const std::string& text, float scale) const
{
    float width = 0.f;
    for (char c : text)
    {
        if (auto it = m_Characters.find(c); it != m_Characters.end())
            width += (it->second.Advance >> 6) * scale;
    }
    return width;
}

bool RS::TextRenderer::CreatePipeline(Format targetFormat)
{
    RHI::Device* pDevice = RHI::GetDevice();
    if (!m_pShader)
    {
        RHI::ShaderDesc shaderDesc;
        shaderDesc.isInternalPath = true;
        shaderDesc.path = "Core/TextRenderShader.hlsl";
        shaderDesc.typeFlags = ShaderTypeFlag::Pixel | ShaderTypeFlag::Vertex;
        m_pShader = pDevice->CreateShader(shaderDesc);
        if (!m_pShader)
            return false;
    }

    if (!m_pBindingLayout)
    {
        RHI::BindingLayoutDesc layoutDesc;
        layoutDesc.name = "Text Binding Layout";
        layoutDesc.parameters.resize(2);
        layoutDesc.parameters[c_ParamConstants] = RHI::BindingParameter::ConstantBuffer(0);
        layoutDesc.parameters[c_ParamGlyph] = RHI::BindingParameter::Table({ RHI::DescriptorRange::SRV(0, 1) }, RHI::ShaderVisibility::Pixel);
        layoutDesc.staticSamplers.push_back({ RenderCore::SamplerLinearClamp, 0, 0, RHI::ShaderVisibility::Pixel });
        m_pBindingLayout = pDevice->CreateBindingLayout(layoutDesc);
        if (!m_pBindingLayout)
            return false;
    }

    RHI::GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.name = "Text Pipeline";
    pipelineDesc.shader = m_pShader;
    pipelineDesc.bindingLayout = m_pBindingLayout;
    pipelineDesc.rasterizerState = RenderCore::RasterizerTwoSided;
    pipelineDesc.blendState = RenderCore::BlendDisable; // The shader discards pixels outside the glyph.
    pipelineDesc.depthStencilState = RenderCore::DepthStateDisabled;
    pipelineDesc.inputLayout = { { "POSITION", 0, Format::RGBA32_FLOAT, 0, 0, RHI::InputClassification::PerVertex, 0 } };
    pipelineDesc.renderTargetFormats = { targetFormat };
    m_pPipeline = pDevice->CreateGraphicsPipeline(pipelineDesc);
    if (!m_pPipeline)
        return false;
    m_PipelineFormat = targetFormat;
    return true;
}

std::vector<RS::TextRenderer::RenderItem> RS::TextRenderer::TakeRenderItems()
{
    std::vector<RenderItem> items;
    items.swap(m_RenderItems);
    return items;
}

void RS::TextRenderer::DeclareReads(RGBuilder& builder, const std::vector<RenderItem>& items) const
{
    if (items.empty() || m_TextureMapList.empty())
        return;

    const uint fontIndex = 0; // Same font as Render.
    const std::unordered_map<char, RHI::Ref<RHI::Texture>>& textureMap = m_TextureMapList[fontIndex];
    for (const RenderItem& item : items)
    {
        for (char c : item.text)
        {
            auto it = textureMap.find(c);
            if (it != textureMap.end() && it->second)
                builder.Read(it->second);
        }
    }
}

void RS::TextRenderer::Render(RHI::CommandContext& context, const RHI::Ref<RHI::Texture>& pRenderTarget, const std::vector<RenderItem>& items)
{
    if (items.empty() || m_TextureMapList.empty())
        return;

    if (!pRenderTarget)
    {
        RS_LOG_ERROR("TextRenderer::Render: the render target is null!");
        return;
    }

    if (!m_pPipeline || m_PipelineFormat != pRenderTarget->GetFormat())
    {
        if (!CreatePipeline(pRenderTarget->GetFormat()))
        {
            RS_LOG_ERROR("TextRenderer: failed to create the pipeline. No text is rendered.");
            return;
        }
    }

    RS_PROFILE_GPU_SCOPE(context, "Text");

    const float width = (float)pRenderTarget->GetWidth();
    const float height = (float)pRenderTarget->GetHeight();
    // Positions are in pixels from the bottom left corner.
    // Shaders are compiled with row-major matrix packing (DXShader), so glm (column-major) matrices are transposed.
    const glm::mat4 projection = glm::transpose(glm::orthoRH(0.f, width, 0.f, height, -10.f, 10.f));

    context.SetRenderTarget(pRenderTarget.get());
    context.SetPipeline(*m_pPipeline);
    context.SetViewportAndScissor(0, 0, (uint32)width, (uint32)height);

    const uint fontIndex = 0; // TODO: Make this customizable!
    const std::unordered_map<char, RHI::Ref<RHI::Texture>>& textureMap = m_TextureMapList[fontIndex];
    for (const RenderItem& item : items)
    {
        TextConstants constants = { projection, Color::ToVec3(item.color), g_Threshold };
        context.SetDynamicConstantBuffer(c_ParamConstants, constants);

        float x = item.x;
        const float y = item.y;
        for (char c : item.text)
        {
            auto it = m_Characters.find(c);
            if (it == m_Characters.end())
                continue;

            const Character& ch = it->second;
            auto textureIt = textureMap.find(c);
            if (textureIt != textureMap.end() && textureIt->second)
            {
                const float xpos = x + ch.BearingX * item.scale;
                const float ypos = y - (ch.SizeY - ch.BearingY) * item.scale;
                const float w = ch.SizeX * item.scale;
                const float h = ch.SizeY * item.scale;

                const glm::vec4 vertices[] =
                {
                    { xpos    , ypos + h, 0.0f, 0.0f }, // TL
                    { xpos + w, ypos + h, 1.0f, 0.0f }, // TR
                    { xpos    , ypos    , 0.0f, 1.0f }, // BL

                    { xpos + w, ypos + h, 1.0f, 0.0f }, // TR
                    { xpos + w, ypos    , 1.0f, 1.0f }, // BR
                    { xpos    , ypos    , 0.0f, 1.0f }  // BL
                };
                context.SetDynamicVertexBuffer(0, 6, sizeof(glm::vec4), vertices);
                context.SetShaderResource(c_ParamGlyph, 0, *textureIt->second);
                context.Draw(6);
            }

            x += (ch.Advance >> 6) * item.scale; // Advance is in 1/64 pixels.
        }
    }
}
