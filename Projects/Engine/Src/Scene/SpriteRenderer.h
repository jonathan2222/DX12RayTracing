#pragma once

#include "Graphics/RHI/RHI.h"
#include "Scene/Level.h"

#include <string>
#include <unordered_map>

namespace RS
{
	/*
		Draws the SpriteComponents of a level, in draw order (Level::ForEachInDrawOrder): layers in order, parents
		before children. Hidden layers and invisible sprites are skipped. Alpha blended, no depth test.

		The caller owns the target and the camera:

			ctx->SetRenderTarget(pTarget);
			ctx->SetViewportAndScissor(0, 0, w, h);
			spriteRenderer.Render(*ctx, level, viewProjection);

		Textures are loaded from the Textures asset folder the first time a sprite uses them and kept until Release.
		A texture that cannot be loaded is drawn magenta.
	*/
	class SpriteRenderer
	{
	public:
		// Returns false (and logs why) if the pipeline could not be created; Render then does nothing.
		bool Init(Format targetFormat);
		void Release();
		bool IsReady() const { return m_pPipeline != nullptr; }

		void Render(RHI::CommandContext& context, const Level& level, const glm::mat4& viewProjection);

		uint32 GetLastSpriteCount() const { return m_LastSpriteCount; }
		uint32 GetLastDrawCount() const { return m_LastDrawCount; }

	private:
		RHI::Texture* GetTexture(const std::string& path);

	private:
		RHI::Ref<RHI::BindingLayout>	m_pBindingLayout;
		RHI::Ref<RHI::GraphicsPipeline>	m_pPipeline;
		RHI::Ref<RHI::Texture>			m_pWhiteTexture;
		std::unordered_map<std::string, RHI::Ref<RHI::Texture>> m_Textures;
		uint32							m_LastSpriteCount = 0;
		uint32							m_LastDrawCount = 0;
	};
}
