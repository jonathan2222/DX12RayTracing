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
		Draws the MeshComponents of a level with Mesh.rshader, instanced and culled on the GPU:

		- Extract (game thread) groups the meshes into batches: one per mesh, submesh and texture. It writes one
		  instance per mesh and batch (world matrix, color, batch index) and adds two passes to the graph:
		  "Mesh Instances" (copy queue) uploads the instances, the batches and their indirect draw arguments, and
		  "Mesh Culling" (async compute, MeshCull.rshader) tests each instance's bounds against the view's frustum and
		  appends the visible ones to their batch, counting them in the batch's draw arguments.
		- Draw (render thread, in the caller's pass) makes one DrawIndirect per batch. Vertices come from the
		  MeshRegistry's shared buffers through bindless (no vertex buffers).

		Hidden layers and invisible meshes are skipped. A mesh not uploaded yet is drawn from the frame after it was
		loaded. r.meshCulling 0 turns the frustum test off (everything is drawn, still through the same passes).

			std::shared_ptr<const MeshDrawList> pMeshes = meshRenderer.Extract(graph, level, viewProjection);
			graph.AddPass("Meshes", RGQueue::Graphics,
				[&](RGBuilder& b) { b.WriteRenderTarget(color); b.WriteDepth(depth); MeshRenderer::DeclareReads(b, *pMeshes); },
				[pMeshes, color, depth](RGContext& ctx)
				{
					ctx->SetRenderTarget(&ctx.Get(color), &ctx.Get(depth));
					ctx->SetViewportAndScissor(0, 0, w, h);
					MeshRenderer::Draw(ctx, *pMeshes);
				});

		Depth is reversed (cleared to 0, nearer is larger), as in the rest of the engine. Without a depth target
		(MeshRenderOptions::depthTest false) meshes are drawn without a depth test, batch by batch, so they overlap in
		no particular order. Mesh files and textures come from Renderer::GetMeshes() and Renderer::GetTextures().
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
		// One indirect draw: the visible instances of one submesh of one mesh with one texture.
		struct Batch
		{
			std::shared_ptr<const MeshGpuInfo> pMesh;
			RHI::Ref<RHI::Texture> pTexture;
			uint32 submesh = 0;
			uint32 firstInstance = 0;	// In the instance and visible buffers.
			uint32 instanceCount = 0;	// Before culling.
		};

		RHI::Ref<RHI::GraphicsPipeline> pPipeline;
		RHI::Ref<RHI::Buffer> pPositions;
		RHI::Ref<RHI::Buffer> pAttributes;
		RHI::Ref<RHI::Buffer> pIndices;
		glm::mat4 viewProjection = glm::mat4(1.f);
		glm::vec3 lightDirection = glm::vec3(0.f, -1.f, 0.f);
		float ambient = 0.15f;
		std::vector<Batch> batches;
		uint32 meshCount = 0;		// Mesh components drawn (before culling).
		uint32 instanceCount = 0;	// One per mesh and submesh.

		// Graph resources written by the passes Extract added.
		RGBuffer instances;		// MeshInstance (Mesh.rshader) per instance.
		RGBuffer visible;		// Indices of the visible instances, per batch from Batch::firstInstance.
		RGBuffer args;			// Indirect draw arguments, 16 bytes per batch.

		bool IsEmpty() const { return batches.empty() || !pPipeline || !pPositions; }
	};

	struct MeshUploadData;

	class MeshRenderer
	{
	public:
		// Returns false (and logs why) if the pipelines could not be created; Extract then returns empty lists. The
		// depth tested pipeline is made only when 'depthFormat' is given.
		bool Init(Format targetFormat, Format depthFormat = Format::UNKNOWN);
		void Release();
		bool IsReady() const { return m_pPipeline != nullptr; }

		// Game thread: the meshes of 'level' as seen with 'viewProjection', with the upload and culling passes added
		// to 'graph' (none when there is nothing to draw). Loads the meshes and textures they name the first time.
		// Never null.
		std::shared_ptr<const MeshDrawList> Extract(RenderGraph& graph, const Level& level, const glm::mat4& viewProjection,
			const MeshRenderOptions& options = {});
		// Records the draws of 'list' (render thread). The targets must be bound.
		static void Draw(RGContext& context, const MeshDrawList& list);
		// Declares what the draws of 'list' read, for the render graph pass that draws it.
		static void DeclareReads(RGBuilder& builder, const MeshDrawList& list);

		uint32 GetLastMeshCount() const { return m_LastMeshCount; }		// Meshes in the last Extract.
		uint32 GetLastBatchCount() const { return m_LastBatchCount; }	// Indirect draws in the last Extract.

	private:
		void AddPasses(RenderGraph& graph, MeshDrawList& list, std::shared_ptr<const MeshUploadData> pData);

	private:
		RHI::Ref<RHI::GraphicsPipeline> m_pPipeline;		// No depth test.
		RHI::Ref<RHI::GraphicsPipeline> m_pDepthPipeline;	// Null without a depth format.
		RHI::Ref<RHI::ComputePipeline> m_pCullPipeline;
		uint32 m_LastMeshCount = 0;
		uint32 m_LastBatchCount = 0;
	};
}
