#include "PreCompiled.h"
#include "ImGuiRenderer.h"

#include "GUI/ImGuiAdapter.h"
#include "Core/Display.h"
#include "Core/Console.h"
#include "Core/ImageScaling.h"
#include "Graphics/RenderCore.h"
#include "Profiler/Profiler.h"

namespace
{
	// Parameter indices in the ImGui binding layout.
	constexpr uint32 c_ParamConstants = 0;
	constexpr uint32 c_ParamTexture = 1;
}

RS::ImGuiRenderer* RS::ImGuiRenderer::Get()
{
	static std::unique_ptr<RS::ImGuiRenderer> pImGuiRenderer{ std::make_unique<RS::ImGuiRenderer>() };
	return pImGuiRenderer.get();
}

void RS::ImGuiRenderer::Init()
{
	RS_ASSERT(RHI::Device::IsCreated(), "ImGuiRenderer::Init needs the RHI device. Call it after EngineLoop::Init.");
	Console::Get()->AddVar("ImGui.ConfigFlags", m_ImGuiConfigFlags, Console::Flag::ReadOnly, "ConfigFlags");
	InternalResize();
}

void RS::ImGuiRenderer::Release()
{
	if (!m_IsInitialized)
		return;
	// No frame may be in flight on the render thread (Renderer::Flush). The device keeps the GPU objects alive until
	// the GPU is done with them.
	m_pPipeline.reset();
	m_pBindingLayout.reset();
	m_pShader.reset();
	m_PipelineFormat = Format::UNKNOWN;
	m_PipelineFailed = false;
	InternalRelease();
}

void RS::ImGuiRenderer::InternalRelease()
{
	// Frames already handed to the render thread hold their own references to the font texture.
	m_TrackedTextures.clear();
	m_pFontTexture.reset();

	ImGuiAdapter::Release();
	ImGui::DestroyContext();
	m_IsInitialized = false;
}

void RS::ImGuiRenderer::Draw(std::function<void(void)> callback)
{
	if (!m_IsInitialized)
	{
		RS_LOG_WARNING("ImGuiRenderer::Draw: the renderer is not initialized!");
		return;
	}

	std::lock_guard<std::mutex> lock(m_Mutex);
	m_DrawCalls.emplace_back(callback);
}

void RS::ImGuiRenderer::BuildFrame(FrameData& out)
{
	out = FrameData();
	if (!m_IsInitialized)
	{
		RS_LOG_WARNING("ImGuiRenderer::BuildFrame: the renderer is not initialized!");
		return;
	}

	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		if (m_DrawCalls.empty())
			return;
	}

	if (m_ShouldRescale)
	{
		m_ShouldRescale = false;
		InternalResize();
	}

	if (!m_pFontTexture)
	{
		CreateFontsTexture();
		if (!m_pFontTexture)
		{
			std::lock_guard<std::mutex> lock(m_Mutex);
			m_DrawCalls.clear();
			return;
		}
	}

	RS_PROFILE_SCOPE_G("Render", "ImGui Build", 0);
	ImGuiAdapter::NewFrame();
	ImGui::NewFrame();

	ImGuiIO& io = ImGui::GetIO();
	io.FontGlobalScale = m_Scale;
	m_ImGuiConfigFlags = io.ConfigFlags;

	{
		std::vector<std::function<void(void)>> drawCalls;
		{
			std::lock_guard<std::mutex> lock(m_Mutex);
			drawCalls.swap(m_DrawCalls);
		}
		for (auto& drawCall : drawCalls)
			drawCall();
	}

	ImGui::Render();

	// Copy the draw data: the render thread draws it while the game thread builds the next ImGui frame.
	ImDrawData* pDrawData = ImGui::GetDrawData();
	if (pDrawData && pDrawData->TotalVtxCount > 0 && pDrawData->DisplaySize.x > 0.0f && pDrawData->DisplaySize.y > 0.0f)
	{
		out.displayPos = pDrawData->DisplayPos;
		out.displaySize = pDrawData->DisplaySize;
		out.vertices.reserve(pDrawData->TotalVtxCount);
		out.indices.reserve(pDrawData->TotalIdxCount);

		uint32 globalVtxOffset = 0;
		uint32 globalIdxOffset = 0;
		for (int n = 0; n < pDrawData->CmdListsCount; n++)
		{
			const ImDrawList* pCmdList = pDrawData->CmdLists[n];
			out.vertices.insert(out.vertices.end(), pCmdList->VtxBuffer.Data, pCmdList->VtxBuffer.Data + pCmdList->VtxBuffer.Size);
			out.indices.insert(out.indices.end(), pCmdList->IdxBuffer.Data, pCmdList->IdxBuffer.Data + pCmdList->IdxBuffer.Size);
			for (int cmdIndex = 0; cmdIndex < pCmdList->CmdBuffer.Size; cmdIndex++)
			{
				const ImDrawCmd* pCmd = &pCmdList->CmdBuffer[cmdIndex];
				FrameData::Command command;
				if (pCmd->UserCallback != nullptr)
				{
					if (pCmd->UserCallback != ImDrawCallback_ResetRenderState)
					{
						// The callback would run on the render thread, where game state must not be touched.
						RS_LOG_WARNING_ONCE_IF(true, "ImGuiRenderer: ImDrawList callbacks are not supported and are skipped.");
						continue;
					}
					command.resetRenderState = true;
					out.commands.push_back(command);
					continue;
				}

				RHI::Texture* pTexture = (RHI::Texture*)pCmd->GetTexID();
				if (m_TrackedTextures.find(pTexture) == m_TrackedTextures.end())
				{
					RS_LOG_ERROR("ImGuiRenderer: an ImTextureID was not created with GetImTextureID. Using the font texture instead.");
					pTexture = m_pFontTexture.get();
				}
				command.clipRect = pCmd->ClipRect;
				command.pTexture = pTexture;
				command.elementCount = pCmd->ElemCount;
				command.indexOffset = pCmd->IdxOffset + globalIdxOffset;
				command.vertexOffset = pCmd->VtxOffset + globalVtxOffset;
				out.commands.push_back(command);
			}
			globalIdxOffset += (uint32)pCmdList->IdxBuffer.Size;
			globalVtxOffset += (uint32)pCmdList->VtxBuffer.Size;
		}

		out.textures.reserve(m_TrackedTextures.size());
		for (auto& [pRaw, pTexture] : m_TrackedTextures)
			out.textures.push_back(pTexture);
	}

	// The next frame starts with only the font texture tracked.
	m_TrackedTextures.clear();
	m_TrackedTextures[m_pFontTexture.get()] = m_pFontTexture;
}

void RS::ImGuiRenderer::RenderFrame(const FrameData& frame, RHI::Texture& target, RHI::CommandContext& context)
{
	if (!frame.IsValid())
		return;

	if (!m_pPipeline || m_PipelineFormat != target.GetFormat())
	{
		if (m_PipelineFailed && m_PipelineFormat == target.GetFormat())
			return;
		if (!CreatePipeline(target.GetFormat()))
		{
			RS_LOG_ERROR("ImGuiRenderer: failed to create the pipeline. Nothing is rendered.");
			m_PipelineFailed = true;
			m_PipelineFormat = target.GetFormat();
			return;
		}
	}

	RS_PROFILE_SCOPE_G("Render", "ImGui Record", 0);
	RS_PROFILE_GPU_SCOPE(context, "ImGui");
	context.SetRenderTarget(&target);

	auto bindBuffers = [&]()
	{
		SetupRenderState(frame, context);
		context.SetDynamicVertexBuffer(0, frame.vertices.size(), sizeof(ImDrawVert), frame.vertices.data());
		context.SetDynamicIndexBuffer(frame.indices.size(), sizeof(ImDrawIdx) == 2 ? RHI::IndexFormat::UInt16 : RHI::IndexFormat::UInt32, frame.indices.data());
	};
	bindBuffers();

	const ImVec2 clipOff = frame.displayPos;
	RHI::Texture* pBoundTexture = nullptr;
	for (const FrameData::Command& command : frame.commands)
	{
		if (command.resetRenderState)
		{
			bindBuffers();
			pBoundTexture = nullptr;
			continue;
		}

		// Project the clip rectangle into framebuffer space.
		ImVec2 clipMin(command.clipRect.x - clipOff.x, command.clipRect.y - clipOff.y);
		ImVec2 clipMax(command.clipRect.z - clipOff.x, command.clipRect.w - clipOff.y);
		if (clipMax.x <= clipMin.x || clipMax.y <= clipMin.y)
			continue;

		if (command.pTexture != pBoundTexture)
		{
			context.SetShaderResource(c_ParamTexture, 0, *command.pTexture);
			pBoundTexture = command.pTexture;
		}

		RHI::Rect scissor;
		scissor.left = (int32)clipMin.x;
		scissor.top = (int32)clipMin.y;
		scissor.right = (int32)clipMax.x;
		scissor.bottom = (int32)clipMax.y;
		context.SetScissor(scissor);
		context.DrawIndexedInstanced(command.elementCount, 1, command.indexOffset, command.vertexOffset, 0);
	}
}

bool RS::ImGuiRenderer::WantKeyInput()
{
	if (!m_IsInitialized)
		return false;

	// ImGui gets no input while the game has locked the mouse, whatever window was focused or hovered before that.
	if (!ImGuiAdapter::IsInputActive())
		return false;

	ImGuiIO& io = ImGui::GetIO();
	return io.WantCaptureKeyboard || io.WantCaptureMouse;
}

void RS::ImGuiRenderer::Resize()
{
	if (!m_IsInitialized)
		RS_LOG_WARNING("ImGuiRenderer::Resize: the renderer is not initialized!");

	m_ShouldRescale = true;
}

float RS::ImGuiRenderer::GetGuiScale()
{
	if (!m_IsInitialized)
		RS_LOG_WARNING("ImGuiRenderer::GetGuiScale: the renderer is not initialized!");

	return m_Scale;
}

ImTextureID RS::ImGuiRenderer::GetImTextureID(const RHI::Ref<RHI::Texture>& pTexture)
{
	if (!pTexture)
	{
		RS_LOG_ERROR("ImGuiRenderer::GetImTextureID: the texture is null!");
		return (ImTextureID)m_pFontTexture.get();
	}
	if (!HasAnyFlag(pTexture->GetDesc().usage, RHI::TextureUsage::ShaderResource))
	{
		RS_LOG_ERROR("ImGuiRenderer::GetImTextureID: '{}' is not a shader resource and cannot be shown.", pTexture->GetName());
		return (ImTextureID)m_pFontTexture.get();
	}
	m_TrackedTextures[pTexture.get()] = pTexture;
	return (ImTextureID)pTexture.get();
}

void RS::ImGuiRenderer::InternalInit()
{
	m_IsInitialized = true;

	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	ImGuiIO& io = ImGui::GetIO();
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
	io.BackendRendererName = "RS RHI";
	io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset; // We honor ImDrawCmd::VtxOffset.

	ImGui::StyleColorsDark();

	std::shared_ptr<Display> pDisplay = Display::Get();
	ReScale(pDisplay->GetWidth(), pDisplay->GetHeight());

	ImGuiAdapter::Init(pDisplay->GetGLFWWindow(), true, ImGuiAdapter::ClientAPI::DX12);

	// Default font with the Font Awesome icons merged in.
	float pixelSize = 13.f;
	ImFont* pFont = io.Fonts->AddFontDefault();
	static const ImWchar icons_ranges[] = { ICON_MIN_FA, ICON_MAX_FA, 0 }; // Must stay in scope, it is not copied.
	ImFontConfig config;
	config.MergeMode = true;
	config.FontDataOwnedByAtlas = true;
	config.PixelSnapH = true;
	config.GlyphMinAdvanceX = pixelSize;
	std::string faSolid900 = Engine::GetDataFilePath(true) + RS_FONT_PATH FONT_ICON_FILE_NAME_FAS;
	if (!io.Fonts->AddFontFromFileTTF(faSolid900.c_str(), pixelSize, &config, icons_ranges))
		RS_LOG_ERROR("ImGuiRenderer: could not load the icon font '{}'.", faSolid900);
	BuildFont(pFont);
}

void RS::ImGuiRenderer::BuildFont(ImFont* pFont)
{
	// The icon keeps the room it had in the text. The picture is a little larger, and covers a part of the space around it.
	constexpr float Advance = 13.f, Size = 15.f, Offset = -1.f;
	ImFontAtlas& atlas = *ImGui::GetIO().Fonts;
	// The text is scaled with the window, but the pictures have the pixels that are shown.
	const int pixels = std::max((int)std::lround(Size * m_Scale), 1);
	m_IconPictureRects.clear();
	for (const IconPicture& picture : m_IconPictures)
		m_IconPictureRects.push_back(atlas.AddCustomRectFontGlyph(pFont, picture.icon, pixels, pixels, Advance));
	atlas.Build();

	unsigned char* pAtlasPixels = nullptr;
	int width = 0, height = 0;
	atlas.GetTexDataAsRGBA32(&pAtlasPixels, &width, &height);

	// The icon font's own, also of the icons that get a picture: those are not seen.
	for (const ImFontGlyph& glyph : pFont->Glyphs)
	{
		if (glyph.Codepoint < ICON_MIN_FA || glyph.Codepoint > ICON_MAX_FA || glyph.Y1 <= glyph.Y0)
			continue;
		const int x0 = (int)std::lround(glyph.U0 * width), x1 = (int)std::lround(glyph.U1 * width);
		const int y0 = (int)std::lround(glyph.V0 * height), y1 = (int)std::lround(glyph.V1 * height);
		for (int y = y0; y < y1; ++y)
		{
			const glm::vec3 color = glm::mix(m_IconColorTop, m_IconColorBottom, ((float)(y - y0) + 0.5f) / (float)(y1 - y0)) * 255.f;
			for (int x = x0; x < x1; ++x)
			{
				unsigned char* pPixel = pAtlasPixels + (size_t(y) * width + x) * 4;
				for (int channel = 0; channel < 3; ++channel)
					pPixel[channel] = (unsigned char)(color[channel] + 0.5f);
			}
		}
	}

	for (size_t i = 0; i < m_IconPictures.size(); ++i)
	{
		const IconPicture& picture = m_IconPictures[i];
		const ImFontAtlasCustomRect* pRect = atlas.GetCustomRectByIndex(m_IconPictureRects[i]);
		ImFontGlyph* pGlyph = const_cast<ImFontGlyph*>(pFont->FindGlyphNoFallback(picture.icon));
		if (!pRect->IsPacked() || !pGlyph)
			continue;
		const std::vector<uint8> scaled = ScaleImage(picture.pixels.data(), picture.width, picture.height, (uint32)pixels, (uint32)pixels);
		for (int y = 0; y < pixels; ++y)
			std::memcpy(pAtlasPixels + (size_t(pRect->Y + y) * width + pRect->X) * 4, &scaled[size_t(y) * pixels * 4], size_t(pixels) * 4);
		pGlyph->Colored = true;
		pGlyph->Visible = true;
		pGlyph->X0 = pGlyph->Y0 = Offset;
		pGlyph->X1 = pGlyph->Y1 = Offset + Size;
	}
}

void RS::ImGuiRenderer::InternalResize()
{
	auto pDisplay = RS::Display::Get();
	uint32 width = pDisplay->GetWidth();
	uint32 height = pDisplay->GetHeight();
	if (width != 0 && height != 0 && (width != m_OldWidth || height != m_OldHeight))
	{
		// The style is scaled with the window, which needs a new context.
		if (m_IsInitialized)
			InternalRelease();
		InternalInit();

		if (additionalResizeFunction)
			additionalResizeFunction(width, height);

		m_OldWidth = width;
		m_OldHeight = height;
	}
}

void RS::ImGuiRenderer::ReScale(uint32 width, uint32 height)
{
	ImGuiStyle& style = ImGui::GetStyle();
	float widthScale = width / 1920.f;
	float heightScale = height / 1080.f;
	m_Scale = widthScale > heightScale ? widthScale : heightScale;
	style.ScaleAllSizes(m_Scale);

	RS_LOG_INFO("ImGui Scale: {}", m_Scale);
}

bool RS::ImGuiRenderer::CreatePipeline(Format targetFormat)
{
	RHI::Device* pDevice = RHI::GetDevice();

	if (!m_pShader)
	{
		RHI::ShaderDesc shaderDesc;
		shaderDesc.isInternalPath = true;
		shaderDesc.path = "ImGui/ImGuiShader.hlsl";
		shaderDesc.typeFlags = ShaderTypeFlag::Pixel | ShaderTypeFlag::Vertex;
		m_pShader = pDevice->CreateShader(shaderDesc);
		if (!m_pShader)
			return false;
	}

	if (!m_pBindingLayout)
	{
		RHI::BindingLayoutDesc layoutDesc;
		layoutDesc.name = "ImGui Binding Layout";
		layoutDesc.parameters.resize(2);
		layoutDesc.parameters[c_ParamConstants] = RHI::BindingParameter::PushConstants(0, sizeof(VertexConstants) / 4, 0, RHI::ShaderVisibility::Vertex);
		layoutDesc.parameters[c_ParamTexture] = RHI::BindingParameter::Table({ RHI::DescriptorRange::SRV(0, 1) }, RHI::ShaderVisibility::Pixel);
		layoutDesc.staticSamplers.push_back({ RenderCore::SamplerLinearWrap, 0, 0, RHI::ShaderVisibility::Pixel });
		m_pBindingLayout = pDevice->CreateBindingLayout(layoutDesc);
		if (!m_pBindingLayout)
			return false;
	}

	RHI::GraphicsPipelineDesc pipelineDesc;
	pipelineDesc.name = "ImGui Pipeline";
	pipelineDesc.shader = m_pShader;
	pipelineDesc.bindingLayout = m_pBindingLayout;
	pipelineDesc.rasterizerState = RenderCore::RasterizerTwoSided;
	pipelineDesc.blendState = RenderCore::BlendTraditional;
	pipelineDesc.depthStencilState = RenderCore::DepthStateDisabled;
	pipelineDesc.inputLayout = {
		{ "POSITION", 0, Format::RG32_FLOAT,  0, (uint32)offsetof(ImDrawVert, pos), RHI::InputClassification::PerVertex, 0 },
		{ "TEXCOORD", 0, Format::RG32_FLOAT,  0, (uint32)offsetof(ImDrawVert, uv),  RHI::InputClassification::PerVertex, 0 },
		{ "COLOR",    0, Format::RGBA8_UNORM, 0, (uint32)offsetof(ImDrawVert, col), RHI::InputClassification::PerVertex, 0 },
	};
	pipelineDesc.renderTargetFormats = { targetFormat };
	m_pPipeline = pDevice->CreateGraphicsPipeline(pipelineDesc);
	if (!m_pPipeline)
		return false;
	m_PipelineFormat = targetFormat;
	m_PipelineFailed = false;
	return true;
}

void RS::ImGuiRenderer::CreateFontsTexture()
{
	ImGuiIO& io = ImGui::GetIO();
	unsigned char* pPixels = nullptr;
	int width = 0, height = 0;
	io.Fonts->GetTexDataAsRGBA32(&pPixels, &width, &height);

	m_pFontTexture = RHI::GetDevice()->CreateTexture2D("ImGui Font Atlas", (uint32)width, (uint32)height, Format::RGBA8_UNORM, pPixels);
	if (!m_pFontTexture)
	{
		RS_LOG_ERROR("ImGuiRenderer: failed to create the font texture ({}x{}).", width, height);
		return;
	}
	m_TrackedTextures[m_pFontTexture.get()] = m_pFontTexture;
	io.Fonts->SetTexID((ImTextureID)m_pFontTexture.get());
}

void RS::ImGuiRenderer::SetupRenderState(const FrameData& frame, RHI::CommandContext& context)
{
	// Orthographic projection from ImGui space (top left = DisplayPos) to clip space.
	VertexConstants constants;
	{
		float L = frame.displayPos.x;
		float R = frame.displayPos.x + frame.displaySize.x;
		float T = frame.displayPos.y;
		float B = frame.displayPos.y + frame.displaySize.y;
		float mvp[4][4] =
		{
			{ 2.0f / (R - L),		0.0f,				0.0f,	0.0f },
			{ 0.0f,					2.0f / (T - B),		0.0f,	0.0f },
			{ 0.0f,					0.0f,				0.5f,	0.0f },
			{ (R + L) / (L - R),	(T + B) / (B - T),	0.5f,	1.0f },
		};
		memcpy(&constants.mvp, mvp, sizeof(mvp));
	}

	context.SetPipeline(*m_pPipeline);
	RHI::Viewport viewport;
	viewport.width = frame.displaySize.x;
	viewport.height = frame.displaySize.y;
	context.SetViewport(viewport);
	context.SetPrimitiveTopology(RHI::PrimitiveTopology::TriangleList);
	context.SetPushConstants(c_ParamConstants, constants);
	const float blendFactor[4] = { 0.f, 0.f, 0.f, 0.f };
	context.SetBlendFactor(blendFactor);
}
