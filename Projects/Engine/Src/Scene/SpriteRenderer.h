#pragma once

#include "Graphics/RHI/RHI.h"
#include "Scene/Level.h"

#include <string>
#include <unordered_map>

namespace RS
{
	/*
		Draws the SpriteComponents of a level. A sprite is a flat rectangle in 3D: the entity's world matrix places it,
		so it can be moved, rotated and scaled on every axis. Hidden layers and invisible sprites are skipped.

		Two ways to order the sprites (SpriteRenderOptions::order):
		- DrawOrder: as a 2D game draws them, Level::ForEachInDrawOrder (layers in order, parents before children),
		  without a depth test. Use it with a camera looking down the Z axis.
		- BackToFront: as seen by a 3D camera. Sprites are sorted far to near by their center and drawn with a depth
		  test against 'pDepthTarget' (reversed depth, cleared to 0), so sprites that cross each other are cut
		  correctly. Fully transparent pixels write no depth.

		The caller owns the targets and the camera:

			ctx->SetRenderTarget(pTarget, pDepth);
			ctx->SetViewportAndScissor(0, 0, w, h);
			spriteRenderer.Render(*ctx, level, viewProjection, options);

		Textures are loaded from the Textures asset folder the first time a sprite uses them and kept until Release.
		A texture that cannot be loaded is drawn magenta.
	*/
	struct SpriteRenderOptions
	{
		enum class Order { DrawOrder, BackToFront };

		Order		order = Order::DrawOrder;
		glm::vec3	cameraPosition = glm::vec3(0.f);	// BackToFront: sprites are sorted by their distance to it...
		glm::vec3	cameraForward = glm::vec3(0.f, 0.f, -1.f);	// ...along this direction.
		bool		depthTest = false;					// BackToFront only. The depth target must be bound.
	};

	class SpriteRenderer
	{
	public:
		// Returns false (and logs why) if the pipeline could not be created; Render then does nothing. The depth tested
		// pipeline is made only when 'depthFormat' is given.
		bool Init(Format targetFormat, Format depthFormat = Format::UNKNOWN);
		void Release();
		bool IsReady() const { return m_pPipeline != nullptr; }

		void Render(RHI::CommandContext& context, const Level& level, const glm::mat4& viewProjection,
			const SpriteRenderOptions& options = {});

		uint32 GetLastSpriteCount() const { return m_LastSpriteCount; }
		uint32 GetLastDrawCount() const { return m_LastDrawCount; }

	private:
		RHI::Texture* GetTexture(const std::string& path);

	private:
		RHI::Ref<RHI::BindingLayout>	m_pBindingLayout;
		RHI::Ref<RHI::GraphicsPipeline>	m_pPipeline;
		RHI::Ref<RHI::GraphicsPipeline>	m_pDepthPipeline;	// Null without a depth format.
		RHI::Ref<RHI::Texture>			m_pWhiteTexture;
		std::unordered_map<std::string, RHI::Ref<RHI::Texture>> m_Textures;
		uint32							m_LastSpriteCount = 0;
		uint32							m_LastDrawCount = 0;
	};
}
