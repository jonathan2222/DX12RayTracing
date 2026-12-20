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
		Renders Dear ImGui with the RHI. ImGui is built on the game thread and drawn on the render thread:
			ImGuiRenderer::Get()->Init();								// After the RHI device is created.
			ImGuiRenderer::Get()->Draw([]() { ImGui::Text("Hi"); });	// Every frame, any number of times.
		The Renderer ends the ImGui frame (BuildFrame, game thread) and draws its copy of the draw data on top of the
		texture presented that frame (RenderFrame, render thread). Applications only call Draw.
		Images: ImGui::Image(ImGuiRenderer::Get()->GetImTextureID(pTexture), size). The frame keeps the texture alive.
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

		// A copy of one frame's draw data, made on the game thread and drawn on the render thread.
		struct FrameData
		{
			struct Command
			{
				ImVec4 clipRect;				// In ImGui space.
				RHI::Texture* pTexture = nullptr;
				uint32 elementCount = 0;
				uint32 indexOffset = 0;			// Into the merged index buffer.
				uint32 vertexOffset = 0;		// Into the merged vertex buffer.
				bool resetRenderState = false;	// ImDrawCallback_ResetRenderState.
			};

			ImVec2 displayPos = ImVec2(0.f, 0.f);
			ImVec2 displaySize = ImVec2(0.f, 0.f);
			std::vector<ImDrawVert> vertices;
			std::vector<ImDrawIdx> indices;
			std::vector<Command> commands;
			std::vector<RHI::Ref<RHI::Texture>> textures;	// Keeps every texture the commands use alive.

			bool IsValid() const { return !commands.empty() && displaySize.x > 0.f && displaySize.y > 0.f; }
		};

		void Draw(std::function<void(void)> callback);

		// Game thread: runs the queued Draw callbacks as one ImGui frame and copies the result into 'out'. 'out' stays
		// empty when nothing was queued.
		void BuildFrame(FrameData& out);
		// Render thread: draws 'frame' on top of 'target' (a render target) into 'context'.
		void RenderFrame(const FrameData& frame, RHI::Texture& target, RHI::CommandContext& context);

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

		bool CreatePipeline(Format targetFormat);
		void CreateFontsTexture();
		void SetupRenderState(const FrameData& frame, RHI::CommandContext& context);

	private:
		bool									m_IsInitialized = false;
		std::vector<std::function<void(void)>>	m_DrawCalls;
		std::mutex								m_Mutex;
		bool									m_ShouldRescale = false;
		float									m_Scale = 1.f;
		uint32									m_OldWidth = 0;
		uint32									m_OldHeight = 0;

		ImGuiConfigFlags						m_ImGuiConfigFlags = 0;

		// Render thread only (created when first drawn, released in Release).
		RHI::Ref<RHI::Shader>					m_pShader;
		RHI::Ref<RHI::BindingLayout>			m_pBindingLayout;
		RHI::Ref<RHI::GraphicsPipeline>			m_pPipeline;
		Format									m_PipelineFormat = Format::UNKNOWN;
		bool									m_PipelineFailed = false;

		// Game thread only.
		RHI::Ref<RHI::Texture>					m_pFontTexture;
		// Textures used by ImGui::Image this frame. ImTextureID is the raw texture pointer.
		std::unordered_map<RHI::Texture*, RHI::Ref<RHI::Texture>>	m_TrackedTextures;
	};
}
