#pragma once

#include "Graphics/RHI/RHI.h"
#include "Render/MeshRegistry.h"
#include "Render/RenderGraph.h"
#include "Scene/Level.h"

#include <memory>
#include <vector>

namespace RS
{
	/*
		Draws the MeshComponents of a level with Mesh.rshader. Vertices come from the MeshRegistry's shared buffers
		through bindless (no vertex buffers); each mesh is one draw. Hidden layers, invisible meshes and meshes not
		uploaded yet are skipped (a new mesh shows from the frame after it was loaded).

		The meshes are collected on the game thread and drawn in a render graph pass, like sprites:

			auto pMeshes = std::make_shared<MeshDrawList>(meshRenderer.Extract(level, viewProjection));
			graph.AddPass("Meshes", RGQueue::Graphics,
				[&](RGBuilder& b) { b.WriteRenderTarget(color); b.WriteDepth(depth); MeshRenderer::DeclareReads(b, *pMeshes); },
				[pMeshes, color, depth](RGContext& ctx)
				{
					ctx->SetRenderTarget(&ctx.Get(color), &ctx.Get(depth));
					ctx->SetViewportAndScissor(0, 0, w, h);
					MeshRenderer::Draw(ctx.GetCommandContext(), *pMeshes);
				});

		Depth is reversed (cleared to 0, nearer is larger), as in the rest of the engine. Without a depth target
		(MeshRenderOptions::depthTest false) meshes are drawn in level order without a depth test.
		Mesh files and textures come from Renderer::GetMeshes() and Renderer::GetTextures().
	*/
	struct MeshRenderOptions
	{
		bool		depthTest = true;							// The depth target must be bound.
		glm::vec3	lightDirection = glm::normalize(glm::vec3(0.5f, -1.f, -0.2f));	// World space, towards the scene.
		float		ambient = 0.15f;
	};

	// The meshes of one view, ready to draw: made by MeshRenderer::Extract, drawn by MeshRenderer::Draw.
	struct MeshDrawList
	{
		struct Item
		{
			std::shared_ptr<const MeshGpuInfo> pMesh;
			RHI::Ref<RHI::Texture> pTexture;
			glm::mat4 world = glm::mat4(1.f);
			glm::vec4 color = glm::vec4(1.f);
		};

		RHI::Ref<RHI::GraphicsPipeline> pPipeline;
		RHI::Ref<RHI::Buffer> pPositions;
		RHI::Ref<RHI::Buffer> pAttributes;
		RHI::Ref<RHI::Buffer> pIndices;
		glm::mat4 viewProjection = glm::mat4(1.f);
		glm::vec3 lightDirection = glm::vec3(0.f, -1.f, 0.f);
		float ambient = 0.15f;
		std::vector<Item> items;

		bool IsEmpty() const { return items.empty() || !pPipeline || !pPositions; }
	};

	class MeshRenderer
	{
	public:
		// Returns false (and logs why) if the pipeline could not be created; Extract then returns empty lists. The depth
		// tested pipeline is made only when 'depthFormat' is given.
		bool Init(Format targetFormat, Format depthFormat = Format::UNKNOWN);
		void Release();
		bool IsReady() const { return m_pPipeline != nullptr; }

		// Game thread: the visible meshes of 'level' as seen with 'viewProjection'. Loads the meshes and textures they
		// name the first time.
		MeshDrawList Extract(const Level& level, const glm::mat4& viewProjection, const MeshRenderOptions& options = {});
		// Records 'list' into 'context' (render thread). The targets must be bound.
		static void Draw(RHI::CommandContext& context, const MeshDrawList& list);
		// Declares the geometry buffers and textures 'list' reads, for the render graph pass that draws it.
		static void DeclareReads(RGBuilder& builder, const MeshDrawList& list);

		uint32 GetLastMeshCount() const { return m_LastMeshCount; }

	private:
		RHI::Ref<RHI::GraphicsPipeline> m_pPipeline;		// No depth test.
		RHI::Ref<RHI::GraphicsPipeline> m_pDepthPipeline;	// Null without a depth format.
		uint32 m_LastMeshCount = 0;
	};
}
