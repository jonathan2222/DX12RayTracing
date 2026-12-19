#include "PreCompiled.h"
#include "ImGuiRenderer.h"

#include "GUI/ImGuiAdapter.h"
#include "Core/Display.h"
#include "Core/Console.h"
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
	InternalRelease();
}

void RS::ImGuiRenderer::InternalRelease()
{
	// The GPU might still use the font texture or the pipeline.
	RHI::GetDevice()->WaitForIdle();

	m_TrackedTextures.clear();
	m_pFontTexture.reset();
	m_pPipeline.reset();
	m_pBindingLayout.reset();
	m_pShader.reset();
	m_PipelineFormat = Format::UNKNOWN;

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

void RS::ImGuiRenderer::Render(RHI::Texture& target, RHI::CommandContext* pContext)
{
	if (!m_IsInitialized)
	{
		RS_LOG_WARNING("ImGuiRenderer::Render: the renderer is not initialized!");
		return;
	}

	if (m_DrawCalls.empty())
		return;

	if (m_ShouldRescale)
	{
		m_ShouldRescale = false;
		InternalResize();
	}

	if (!m_pPipeline || m_PipelineFormat != target.GetFormat())
	{
		if (!CreateDeviceObjects(target.GetFormat()))
		{
			RS_LOG_ERROR("ImGuiRenderer: failed to create the GPU objects. Nothing is rendered.");
			m_DrawCalls.clear();
			return;
		}
	}

	ImGuiAdapter::NewFrame();
	ImGui::NewFrame();

	ImGuiIO& io = ImGui::GetIO();
	io.FontGlobalScale = m_Scale;
	m_ImGuiConfigFlags = io.ConfigFlags;

	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		for (auto& drawCall : m_DrawCalls)
			drawCall();
		m_DrawCalls.clear();
	}

	ImGui::Render();

	std::unique_ptr<RHI::CommandContext> pOwnContext;
	RHI::CommandContext* pCtx = pContext;
	if (!pCtx)
	{
		pOwnContext = RHI::GetDevice()->BeginCommandContext("ImGui");
		pCtx = pOwnContext.get();
	}

	{
		RS_PROFILE_SCOPE_G("Render", "ImGui Record", 0);
		RS_PROFILE_GPU_SCOPE(*pCtx, "ImGui");
		pCtx->SetRenderTarget(&target);
		RenderDrawData(ImGui::GetDrawData(), *pCtx);
	}

	if (pOwnContext)
		pOwnContext->Finish();

	// Textures only need to live until the GPU is done with this frame. The RHI keeps them alive until then.
	m_TrackedTextures.clear();
	m_TrackedTextures[m_pFontTexture.get()] = m_pFontTexture;
}

bool RS::ImGuiRenderer::WantKeyInput()
{
	if (!m_IsInitialized)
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
	io.Fonts->AddFontDefault();
	static const ImWchar icons_ranges[] = { ICON_MIN_FA, ICON_MAX_FA, 0 }; // Must stay in scope, it is not copied.
	ImFontConfig config;
	config.MergeMode = true;
	config.FontDataOwnedByAtlas = true;
	config.PixelSnapH = true;
	config.GlyphMinAdvanceX = pixelSize;
	std::string faSolid900 = Engine::GetDataFilePath(true) + RS_FONT_PATH FONT_ICON_FILE_NAME_FAS;
	if (!io.Fonts->AddFontFromFileTTF(faSolid900.c_str(), pixelSize, &config, icons_ranges))
		RS_LOG_ERROR("ImGuiRenderer: could not load the icon font '{}'.", faSolid900);
	io.Fonts->Build();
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

bool RS::ImGuiRenderer::CreateDeviceObjects(Format targetFormat)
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

	if (!m_pFontTexture)
		CreateFontsTexture();
	return m_pFontTexture != nullptr;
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

void RS::ImGuiRenderer::SetupRenderState(ImDrawData* pDrawData, RHI::CommandContext& context)
{
	// Orthographic projection from ImGui space (top left = DisplayPos) to clip space.
	VertexConstants constants;
	{
		float L = pDrawData->DisplayPos.x;
		float R = pDrawData->DisplayPos.x + pDrawData->DisplaySize.x;
		float T = pDrawData->DisplayPos.y;
		float B = pDrawData->DisplayPos.y + pDrawData->DisplaySize.y;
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
	viewport.width = pDrawData->DisplaySize.x;
	viewport.height = pDrawData->DisplaySize.y;
	context.SetViewport(viewport);
	context.SetPrimitiveTopology(RHI::PrimitiveTopology::TriangleList);
	context.SetPushConstants(c_ParamConstants, constants);
	const float blendFactor[4] = { 0.f, 0.f, 0.f, 0.f };
	context.SetBlendFactor(blendFactor);
}

void RS::ImGuiRenderer::RenderDrawData(ImDrawData* pDrawData, RHI::CommandContext& context)
{
	// Avoid rendering when minimized.
	if (pDrawData->DisplaySize.x <= 0.0f || pDrawData->DisplaySize.y <= 0.0f || pDrawData->TotalVtxCount == 0)
		return;

	// Copy all vertices and indices into one contiguous array each. They are uploaded to temporary GPU memory.
	std::vector<ImDrawVert> vertices;
	std::vector<ImDrawIdx> indices;
	vertices.reserve(pDrawData->TotalVtxCount);
	indices.reserve(pDrawData->TotalIdxCount);
	for (int n = 0; n < pDrawData->CmdListsCount; n++)
	{
		const ImDrawList* pCmdList = pDrawData->CmdLists[n];
		vertices.insert(vertices.end(), pCmdList->VtxBuffer.Data, pCmdList->VtxBuffer.Data + pCmdList->VtxBuffer.Size);
		indices.insert(indices.end(), pCmdList->IdxBuffer.Data, pCmdList->IdxBuffer.Data + pCmdList->IdxBuffer.Size);
	}

	SetupRenderState(pDrawData, context);
	context.SetDynamicVertexBuffer(0, vertices.size(), sizeof(ImDrawVert), vertices.data());
	context.SetDynamicIndexBuffer(indices.size(), sizeof(ImDrawIdx) == 2 ? RHI::IndexFormat::UInt16 : RHI::IndexFormat::UInt32, indices.data());

	// Render command lists. All lists are merged into one buffer, so keep track of the offsets.
	int globalVtxOffset = 0;
	int globalIdxOffset = 0;
	ImVec2 clipOff = pDrawData->DisplayPos;
	RHI::Texture* pBoundTexture = nullptr;
	for (int n = 0; n < pDrawData->CmdListsCount; n++)
	{
		const ImDrawList* pCmdList = pDrawData->CmdLists[n];
		for (int cmdIndex = 0; cmdIndex < pCmdList->CmdBuffer.Size; cmdIndex++)
		{
			const ImDrawCmd* pCmd = &pCmdList->CmdBuffer[cmdIndex];
			if (pCmd->UserCallback != nullptr)
			{
				// ImDrawCallback_ResetRenderState is a special value to request a reset of the render state.
				if (pCmd->UserCallback == ImDrawCallback_ResetRenderState)
				{
					SetupRenderState(pDrawData, context);
					context.SetDynamicVertexBuffer(0, vertices.size(), sizeof(ImDrawVert), vertices.data());
					context.SetDynamicIndexBuffer(indices.size(), sizeof(ImDrawIdx) == 2 ? RHI::IndexFormat::UInt16 : RHI::IndexFormat::UInt32, indices.data());
					pBoundTexture = nullptr;
				}
				else
					pCmd->UserCallback(pCmdList, pCmd);
				continue;
			}

			// Project the clip rectangle into framebuffer space.
			ImVec2 clipMin(pCmd->ClipRect.x - clipOff.x, pCmd->ClipRect.y - clipOff.y);
			ImVec2 clipMax(pCmd->ClipRect.z - clipOff.x, pCmd->ClipRect.w - clipOff.y);
			if (clipMax.x <= clipMin.x || clipMax.y <= clipMin.y)
				continue;

			RHI::Texture* pTexture = (RHI::Texture*)pCmd->GetTexID();
			if (pTexture != pBoundTexture)
			{
				auto it = m_TrackedTextures.find(pTexture);
				if (it == m_TrackedTextures.end())
				{
					RS_LOG_ERROR("ImGuiRenderer: an ImTextureID was not created with GetImTextureID. Using the font texture instead.");
					pTexture = m_pFontTexture.get();
				}
				context.SetShaderResource(c_ParamTexture, 0, *pTexture);
				pBoundTexture = pTexture;
			}

			RHI::Rect scissor;
			scissor.left = (int32)clipMin.x;
			scissor.top = (int32)clipMin.y;
			scissor.right = (int32)clipMax.x;
			scissor.bottom = (int32)clipMax.y;
			context.SetScissor(scissor);
			context.DrawIndexedInstanced(pCmd->ElemCount, 1, pCmd->IdxOffset + globalIdxOffset, pCmd->VtxOffset + globalVtxOffset, 0);
		}
		globalIdxOffset += pCmdList->IdxBuffer.Size;
		globalVtxOffset += pCmdList->VtxBuffer.Size;
	}
}
