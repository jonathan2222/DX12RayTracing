#pragma once

#include <RSEngine.h>

#include "Camera.h"
#include "Graphics/RHI/RHI.h"

class SandboxApp : public RS::IDisplaySizeChange
{
public:
	SandboxApp();
	virtual ~SandboxApp();

    void FixedTick();
    void Tick(const RS::FrameStats& frameStats);

	void OnSizeChange(uint32 width, uint32 height, bool isFullscreen, bool windowed) override;

private:
	void Init();
	bool CreatePipeline();
	void CreatePatternPass();
	void CreateRenderTargets(uint32 width, uint32 height);

private:
	// Parameter indices in m_pBindingLayout. They match the registers in MeshShader.hlsl.
	struct Param
	{
		static constexpr uint32 PixelData = 0;	// b0, push constants
		static constexpr uint32 PixelData2 = 1;	// b1
		static constexpr uint32 VertexData = 2;	// b2
		static constexpr uint32 Textures = 3;	// t0-t1, space2
	};

	RS::RHI::Ref<RS::RHI::BindingLayout> m_pBindingLayout;
	RS::RHI::Ref<RS::RHI::GraphicsPipeline> m_pPipeline;
	RS::RHI::Ref<RS::RHI::Buffer> m_pVertexBuffer;
	RS::RHI::Ref<RS::RHI::Buffer> m_pVertexBuffer2;
	RS::RHI::Ref<RS::RHI::Texture> m_pNullTexture;
	RS::RHI::Ref<RS::RHI::Texture> m_pNormalTexture;

	RS::RHI::Ref<RS::RHI::Texture> m_pColorTarget;

	// Async compute demo: a pattern written on the compute queue into one texture while the meshes sample the other
	// (written the frame before), so the two queues overlap.
	RS::RHI::Ref<RS::RHI::ComputePipeline> m_pPatternPipeline;
	RS::RHI::Ref<RS::RHI::Texture> m_pPatternTextures[2];
	uint64 m_PatternFrame = 0;
	float m_PatternTime = 0.f;

	uint32 m_NumVertices = 0;
	uint32 m_NumVertices2 = 0;

	RS::Camera m_Camera;
};
