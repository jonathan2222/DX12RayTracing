#pragma once

#include "Graphics/RHI/RHI.h"
#include "Render/FontCache.h"
#include "Render/RenderGraph.h"
#include "Scene/Level.h"

#include <string>
#include <unordered_map>

namespace RS
{
	/*
		Draws the SpriteComponents of a level, and its TextComponents that are not UI. A sprite is a flat rectangle in 3D: the
		entity's world matrix places it, so it can be moved, rotated and scaled on every axis. Text is flat in the same way.
		Hidden layers and invisible sprites are skipped. ExtractUI does the same for the UI (Scene/UI.h).

		Two ways to order the sprites (SpriteRenderOptions::order):
		- DrawOrder: as a 2D game draws them, Level::ForEachInDrawOrder (layers in order, parents before children),
		  without a depth test. Use it with a camera looking down the Z axis.
		- BackToFront: as seen by a 3D camera. Sprites are sorted far to near by their center and drawn with a depth
		  test against 'pDepthTarget' (reversed depth, cleared to 0), so sprites that cross each other are cut
		  correctly. Fully transparent pixels write no depth.

		The sprites are collected on the game thread and drawn in a render graph pass on the render thread. The caller
		owns the targets and the camera:

			auto pSprites = std::make_shared<SpriteDrawList>(spriteRenderer.Extract(level, viewProjection, options));
			graph.AddPass("Sprites", RGQueue::Graphics,
				[&](RGBuilder& b) { b.WriteRenderTarget(target); SpriteRenderer::DeclareReads(b, *pSprites); },
				[pSprites, target](RGContext& ctx)
				{
					ctx->SetRenderTarget(&ctx.Get(target));
					ctx->SetViewportAndScissor(0, 0, w, h);
					SpriteRenderer::Draw(ctx.GetCommandContext(), *pSprites);
				});

		The draw list holds everything it draws with (vertices, textures, pipeline), so it can outlive the level's state.

		Textures come from Renderer::GetTextures(): files from the Textures asset folder, loaded the first time a sprite
		uses them, or textures the application registered ("@Name"). A texture that cannot be loaded is drawn magenta.
	*/
	struct SpriteRenderOptions
	{
		enum class Order { DrawOrder, BackToFront };

		Order		order = Order::DrawOrder;
		glm::vec3	cameraPosition = glm::vec3(0.f);	// BackToFront: sprites are sorted by their distance to it...
		glm::vec3	cameraForward = glm::vec3(0.f, 0.f, -1.f);	// ...along this direction.
		bool		depthTest = false;					// BackToFront only. The depth target must be bound.
	};

	// The sprites of one view, ready to draw: made by SpriteRenderer::Extract, drawn by SpriteRenderer::Draw. Code can add its
	// own to one from SpriteRenderer::MakeList.
	struct SpriteDrawList
	{
		struct Vertex
		{
			glm::vec3 position;
			glm::vec4 color;
			glm::vec2 uv;		// Of text: in texels.
		};
		// A run of sprites that share a texture, or of text.
		struct Batch
		{
			RHI::Ref<RHI::Texture> pTexture;	// Null for text: it is 'pFontAtlas'.
			uint32 firstVertex = 0;
			uint32 vertexCount = 0;
		};

		// A rectangle from 'min' to 'max' in the space of 'toWorld', where the texture's top left corner is at 'min'.
		void AddRectangle(const RHI::Ref<RHI::Texture>& pTexture, const glm::mat4& toWorld, const glm::vec2& min, const glm::vec2& max,
			const glm::vec4& color, const glm::vec2& uvMin = glm::vec2(0.f), const glm::vec2& uvMax = glm::vec2(1.f));
		// 'toWorld' takes the layout, whose Y goes down, to the world.
		void AddText(const TextLayout& text, const glm::mat4& toWorld, const glm::vec4& color);
		// Call it after the last text. Not needed for lists that SpriteRenderer fills.
		void Finish();

		RHI::Ref<RHI::GraphicsPipeline> pPipeline;
		glm::mat4 viewProjection = glm::mat4(1.f);
		std::vector<Vertex> vertices;
		std::vector<Batch> batches;
		RHI::Ref<RHI::Texture> pFontAtlas;	// Null without text.
		uint32 spriteCount = 0;

		bool IsEmpty() const { return vertices.empty() || !pPipeline; }

	private:
		void AddQuad(const RHI::Ref<RHI::Texture>& pTexture, const glm::mat4& toWorld, const glm::vec2& min, const glm::vec2& max,
			const glm::vec4& color, const glm::vec2& uvMin, const glm::vec2& uvMax);
	};

	struct TextComponent;
	struct UILayout;

	// The text of a component, and where its layout goes in the entity's space (Y up), if it is not UI: around the origin as
	// its alignment says.
	struct WorldText
	{
		TextLayout	layout;
		glm::vec2	topLeft = glm::vec2(0.f);
	};
	WorldText MakeWorldText(const TextComponent& text);

	class SpriteRenderer
	{
	public:
		// Returns false (and logs why) if the pipeline could not be created; Render then does nothing. The depth tested
		// pipeline is made only when 'depthFormat' is given.
		bool Init(Format targetFormat, Format depthFormat = Format::UNKNOWN);
		void Release();
		bool IsReady() const { return m_pPipeline != nullptr; }

		// Game thread: the visible sprites of 'level', in order, as seen with 'viewProjection'. Loads the textures
		// they use the first time.
		SpriteDrawList Extract(const Level& level, const glm::mat4& viewProjection, const SpriteRenderOptions& options = {});
		// The visible UI of 'level', laid out by UI::MakeLayout. 'viewProjection' takes the space of the layout, where Y goes
		// down, to the picture.
		SpriteDrawList ExtractUI(const Level& level, const UILayout& layout, const glm::mat4& viewProjection) const;
		// An empty list that is drawn without a depth test.
		SpriteDrawList MakeList(const glm::mat4& viewProjection) const;
		// Records 'list' into 'context' (render thread). The render target (and depth target, when the list was made
		// with a depth test) must be bound.
		static void Draw(RHI::CommandContext& context, const SpriteDrawList& list);
		// Declares the textures 'list' samples, for the render graph pass that draws it.
		static void DeclareReads(RGBuilder& builder, const SpriteDrawList& list);

		uint32 GetLastSpriteCount() const { return m_LastSpriteCount; }
		uint32 GetLastDrawCount() const { return m_LastDrawCount; }

	private:
		RHI::Ref<RHI::GraphicsPipeline>	m_pPipeline;
		RHI::Ref<RHI::GraphicsPipeline>	m_pDepthPipeline;	// Null without a depth format.
		uint32							m_LastSpriteCount = 0;
		uint32							m_LastDrawCount = 0;
	};
}
