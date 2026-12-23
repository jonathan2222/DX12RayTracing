#pragma once

#include "Graphics/RHI/RHI.h"
#include "Scene/Camera.h"

namespace RS
{
	// The plane of a grid, through the world's origin. The axes are two of the world's.
	struct SceneGrid
	{
		glm::vec3	axisU = glm::vec3(1.f, 0.f, 0.f);
		glm::vec3	axisV = glm::vec3(0.f, 0.f, 1.f);
		bool		showUpAxis = true;	// The world's third axis too. The two of the plane are always shown.
	};

	/*
		Draws an infinite grid for tools (Grid.rshader). It has white main lines and a gray sub grid ten times as fine. The
		size of the cells follows how large they are on the screen, in powers of ten: nearer, the sub grid fades in and its
		lines become the main ones. The world's axes are red (X), green (Y) and blue (Z).

		SceneRenderer draws it with a level: see SceneTarget::grid.
	*/
	class GridRenderer
	{
	public:
		// If a pipeline cannot be made it is logged, and the grid is not drawn.
		void Init(Format colorFormat, Format depthFormat);
		void Release();
		bool IsInitialized() const { return m_IsInitialized; }

		// Render thread. The targets and the viewport ('width' x 'height') must be set. With 'depthTest' the grid is behind what
		// is in the depth target and in front of it, as anything in the world. It writes no depth.
		void Draw(RHI::CommandContext& context, const SceneGrid& grid, const SceneView& view, uint32 width, uint32 height, bool depthTest) const;

	private:
		bool							m_IsInitialized = false;
		RHI::Ref<RHI::GraphicsPipeline>	m_pPipeline;
		RHI::Ref<RHI::GraphicsPipeline>	m_pDepthPipeline;
	};
}
