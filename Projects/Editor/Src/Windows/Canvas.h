#pragma once

#include "Graphics/RHI/RHI.h"

#include "EditorWindow.h"

namespace RSE
{
	/*
		Renders a small test scene into an offscreen texture and shows it in an ImGui window.
		The scene is rendered in Update() and the texture is shown in Render().
		The texture follows the size of the window.
	*/
	class Canvas : public EditorWindow
	{
	public:
		Canvas(const std::string& name, bool enabled) : EditorWindow(name, enabled) {}

		virtual void Init() override;
		virtual void Release() override;

	protected:
		virtual void Update() override;
		virtual void Render() override;

	private:
		void CreatePipeline();
		void CreateRenderTarget(uint32 width, uint32 height);
		RS::RHI::Ref<RS::RHI::Texture> LoadTexture(const std::string& path);

	private:
		RS::RHI::Ref<RS::RHI::BindingLayout>	m_pBindingLayout;
		RS::RHI::Ref<RS::RHI::GraphicsPipeline>	m_pPipeline;
		RS::RHI::Ref<RS::RHI::Buffer>			m_pVertexBuffer;
		RS::RHI::Ref<RS::RHI::Texture>			m_pNullTexture;
		RS::RHI::Ref<RS::RHI::Texture>			m_pNormalTexture;
		RS::RHI::Ref<RS::RHI::Texture>			m_pRenderTarget;
		uint32									m_NumVertices = 0;

		// Size of the ImGui window content, the render target is resized to it in Update().
		uint32									m_WantedWidth = 0;
		uint32									m_WantedHeight = 0;

		struct Param
		{
			static const uint32 PixelData = 0;	// Push constants b0
			static const uint32 PixelData2 = 1; // Constant buffer b1
			static const uint32 Textures = 2;	// SRV table t0-t1, space2
		};
	};
}
