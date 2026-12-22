#pragma once

#include <RSEngine.h>

#include "Camera.h"
#include "Graphics/RHI/RHI.h"
#include "Scene/Level.h"
#include "Scene/SceneRenderer.h"

/*
	A small 3D test scene: two FBX models (MeshComponents in a Level, drawn by the SceneRenderer) and an async compute
	pass that writes the pattern Suzanne is textured with. Press C to move the camera.
*/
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
	void CreateLevel();
	void UpdateMeshGrid(int32 size);
	void CreatePatternPass();
	void CreateRenderTargets(uint32 width, uint32 height);

private:
	RS::Level m_Level;
	RS::ECS::Entity m_Suzanne;
	RS::SceneRenderer m_SceneRenderer;
	// Sandbox.meshGrid: the stress test grid.
	RS::LayerId m_GridLayer = RS::InvalidLayerId;
	int32 m_GridSize = 0;
	std::vector<RS::ECS::Entity> m_GridEntities;

	RS::RHI::Ref<RS::RHI::Texture> m_pColorTarget;
	RS::RHI::Ref<RS::RHI::Texture> m_pDepthTarget;

	// Async compute demo: a pattern written on the compute queue into one texture while the meshes sample the other
	// (written the frame before), so the two queues overlap.
	RS::RHI::Ref<RS::RHI::ComputePipeline> m_pPatternPipeline;
	RS::RHI::Ref<RS::RHI::Texture> m_pPatternTextures[2];
	uint64 m_PatternFrame = 0;
	float m_PatternTime = 0.f;

	RS::Camera m_Camera;
};
