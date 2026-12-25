#pragma once

#include "Scene/Camera.h"
#include "Scene/GridRenderer.h"
#include "Scene/MeshRenderer.h"
#include "Scene/SpriteRenderer.h"

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace RS
{
	// How the level's UI is seen (Scene/UI.h).
	struct UIView
	{
		glm::vec2					pictureSize = glm::vec2(1.f);	// The UI is laid out for it.
		std::optional<glm::mat4>	viewProjection;					// From the space of the layout. None: it fills the target.
		ECS::Entity					shown;							// Also if it is hidden (UI::MakeLayout).
	};

	// A texture to draw a level into, and how to see the level.
	struct SceneTarget
	{
		std::string					name;		// Of the render pass.
		std::optional<SceneView>	view;		// None: the texture is cleared to black.
		RHI::Ref<RHI::Texture>		pColor;
		RHI::Ref<RHI::Texture>		pDepth;		// For views that are depth sorted. Null: they are drawn without a depth test.
												// Post processes need TextureUsage::ShaderResource.
		std::optional<UIView>		ui;			// None: the UI is not drawn.
		bool						drawLevel = true;	// False: only the clear color and the UI.
		RHI::Ref<RHI::Texture>		pPicture;	// Without drawLevel: fills the target instead of the clear color. It may be the color
												// of an earlier target of the same call that is smaller, so the level costs less than the UI is sharp.
		std::optional<SceneGrid>	grid;		// Needs a view.
	};

	/*
		Draws the meshes and sprites of a level into textures, each with its own view. Draw every view of a frame with one
		call: what does not depend on the view (the mesh instances and the ray tracing structures) is then made once.

			SceneTarget target{ "Game", MakeCameraView(level, FindActiveCamera(level), aspect), pColor, pDepth };
			sceneRenderer.Render(Renderer::Get()->GetGraph(), &level, { target });

		Meshes are drawn first, into an HDR texture that is then tone mapped onto the target (Tonemap.rshader) with the level's
		exposure. Transparent sprites and text blend over them, and the UI comes last, without a depth test. Without meshes that
		first part is left out. The clear color, sprites, text and UI are shown as they are.

		A game can replace the tone mapping with a shader of its own: see Scene/PostProcess.h.

		A grid is part of the world when the view is depth sorted: it comes after the sprites, and what is in front of it covers
		it. In a view without depth, where the level has a draw order, it is behind everything.
	*/
	class SceneRenderer
	{
	public:
		// The formats of the targets. If a pipeline cannot be made it is logged, and what needs it is not drawn.
		void Init(Format colorFormat, Format depthFormat);
		void Release();

		// Game thread: collects what is drawn and adds a graphics pass per target to 'graph'. The level may change as soon as
		// this returns. Without a level the targets are only cleared.
		void Render(RenderGraph& graph, const Level* pLevel, const std::vector<SceneTarget>& targets);

		// What was in the level in the last Render, before culling.
		const MeshRenderer& GetMeshRenderer() const { return m_MeshRenderer; }
		const SpriteRenderer& GetSpriteRenderer() const { return m_SpriteRenderer; }

	private:
		// Makes the pipelines of the post processes if they changed.
		void UpdatePostProcesses();
		void InitStretch();
		// Null if the level has none.
		RHI::Ref<RHI::GraphicsPipeline> FindPostProcess(const Level& level, const PostProcessComponent*& pOutComponent) const;

		static constexpr Format HdrFormat = Format::RGBA16_FLOAT;

		MeshRenderer	m_MeshRenderer;
		SpriteRenderer	m_SpriteRenderer;
		GridRenderer	m_GridRenderer;		// Made when the first grid is drawn: games have none.
		Format			m_ColorFormat = Format::UNKNOWN;
		Format			m_DepthFormat = Format::UNKNOWN;
		RHI::Ref<RHI::GraphicsPipeline> m_pTonemapPipeline;
		RHI::Ref<RHI::GraphicsPipeline> m_pStretchPipeline;	// Of SceneTarget::pPicture. Made when it is used first.
		std::unordered_map<std::string, RHI::Ref<RHI::GraphicsPipeline>> m_PostProcesses;	// By the name of the effect.
		uint32			m_PostProcessVersion = 0;	// PostProcesses::GetVersion of m_PostProcesses.
	};
}
