#pragma once

#include "Graphics/RHI/RHI.h"

#include <imgui.h>
#include <mutex>
#include <functional>

#include "GUI/IconsFontAwesome6.h"
#include "GUI/ImGuiNotify.h"

namespace RS
{
	/*
		Renders Dear ImGui with the RHI.
		Usage:
			ImGuiRenderer::Get()->Init();								// After the RHI device is created.
			ImGuiRenderer::Get()->Draw([]() { ImGui::Text("Hi"); });	// Every frame, any number of times.
			ImGuiRenderer::Get()->Render(target, pContext);				// Once per frame, draws everything queued by Draw.
		Images: ImGui::Image(ImGuiRenderer::Get()->GetImTextureID(pTexture), size). The texture is kept alive for the frame.
	*/
	class ImGuiRenderer
	{
	public:
		RS_NO_COPY_AND_MOVE(ImGuiRenderer);
		ImGuiRenderer() = default;
		~ImGuiRenderer() = default;

		static ImGuiRenderer* Get();

		void Init();
		void Release();
		bool IsInitialized() const { return m_IsInitialized; }

		void Draw(std::function<void(void)> callback);

		// Renders on top of target (which must be a render target). Uses pContext if given, else its own context.
		void Render(RHI::Texture& target, RHI::CommandContext* pContext = nullptr);

		bool WantKeyInput();

		void Resize();

		float GetGuiScale();

		ImTextureID GetImTextureID(const RHI::Ref<RHI::Texture>& pTexture);

		std::function<void(uint32, uint32)> additionalResizeFunction;

	private:
		struct VertexConstants
		{
			float mvp[4][4];
		};

		void InternalInit();
		void InternalRelease();
		void InternalResize();
		void ReScale(uint32 width, uint32 height);

		bool CreateDeviceObjects(Format targetFormat);
		void CreateFontsTexture();
		void SetupRenderState(ImDrawData* pDrawData, RHI::CommandContext& context);
		void RenderDrawData(ImDrawData* pDrawData, RHI::CommandContext& context);

	private:
		bool									m_IsInitialized = false;
		std::vector<std::function<void(void)>>	m_DrawCalls;
		std::mutex								m_Mutex;
		bool									m_ShouldRescale = false;
		float									m_Scale = 1.f;
		uint32									m_OldWidth = 0;
		uint32									m_OldHeight = 0;

		ImGuiConfigFlags						m_ImGuiConfigFlags = 0;

		RHI::Ref<RHI::Shader>					m_pShader;
		RHI::Ref<RHI::BindingLayout>			m_pBindingLayout;
		RHI::Ref<RHI::GraphicsPipeline>			m_pPipeline;
		Format									m_PipelineFormat = Format::UNKNOWN;
		RHI::Ref<RHI::Texture>					m_pFontTexture;

		// Textures used by ImGui::Image this frame. ImTextureID is the raw texture pointer.
		std::unordered_map<RHI::Texture*, RHI::Ref<RHI::Texture>>	m_TrackedTextures;
	};
}
