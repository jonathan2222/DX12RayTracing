#pragma once

#include "Graphics/RHI/RHI.h"
#include "Render/MeshRegistry.h"
#include "Render/RenderGraph.h"
#include "Scene/Level.h"

#include <memory>
#include <unordered_map>
#include <vector>

namespace RS
{
	/*
		Draws the MeshComponents of a level with Mesh.rshader, instanced and culled on the GPU. They are lit by the level's
		LightComponents and LightingSettings (Scene/Lighting.h), and look as their materials say (Render/Material.h). The
		colors are linear and can be brighter than 1: the target should have a float format, and SceneRenderer tone maps it.
		Alpha is 1 where a mesh is.

		- Extract (game thread) groups the meshes into batches: one per mesh, submesh and material. It writes one
		  instance per mesh and batch (world matrix, color, batch index) and adds two passes to the graph:
		  "Mesh Instances" (copy queue) uploads the instances, the batches and their indirect draw arguments, and
		  "Mesh Culling" (async compute, MeshCull.rshader) tests each instance's bounds against the view's frustum and
		  appends the visible ones to their batch, counting them in the batch's draw arguments.
		- Draw (render thread, in the caller's pass) makes one DrawIndirect per batch. Vertices come from the
		  MeshRegistry's shared buffers through bindless (no vertex buffers).

		Skinned meshes of entities with an Animator (Scene/AnimationSystem.h) have batches and bounds of their own, made from
		their pose. "Mesh Skinning" (async compute, MeshSkinning.rshader) writes their vertices in this frame's pose, once for
		all views, and Draw reads those instead. Other skinned meshes are drawn as they are stored, in the bind pose.

		Hidden layers and invisible meshes are skipped. A mesh not uploaded yet is drawn from the frame after it was
		loaded. r.meshCulling 0 turns the frustum test off (everything is drawn, still through the same passes).

		Ray traced shadows (GPUs with inline ray tracing, MeshRenderOptions::raytracedShadows and r.raytracedShadows):
		- Each mesh and submesh gets a bottom level acceleration structure (BLAS), built once on async compute in
		  "Mesh BLAS Builds" after the mesh is uploaded, and kept while the mesh is drawn.
		- Every frame "Mesh Ray Tracing Instances" (async compute, MeshRaytracingInstances.rshader) turns the mesh
		  instances into top level instances, and "Mesh TLAS" builds the top level structure (TLAS) from them. Every
		  mesh is in it, culled or not, so meshes outside the view still cast shadows.
		- Mesh.rshader traces a ray per pixel towards each light that reaches it and casts shadows. A mesh whose BLAS is not
		  built yet casts no shadow for a frame or two.
		- Each animated entity has a BLAS of its own, with all submeshes. A build per entity and frame is too slow, so there is
		  one of the bind pose per mesh, and "Mesh Skinned BLAS" (async compute) updates it to the pose of each entity. Not
		  if the pose is the one of the last frame.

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
		bool		depthTest = true;			// The depth target must be bound.
		bool		raytracedShadows = true;	// When the GPU has inline ray tracing and r.raytracedShadows is on.
		float		shadowBias = 0.005f;		// How far shadow rays start off the surface, in world units. More when far away.
	};

	// One of several views drawn in the same frame (MeshRenderer::Extract).
	struct MeshView
	{
		glm::mat4	viewProjection = glm::mat4(1.f);
		bool		depthTest = true;			// Instead of MeshRenderOptions::depthTest.
		bool		surface = false;			// For a second target, of SurfaceFormat (InitSurface). Only with a depth test.
	};

	// A Material as Mesh.rshader takes it. Without a texture it is a white one.
	struct MeshMaterial
	{
		RHI::Ref<RHI::Texture> pBaseColor;
		RHI::Ref<RHI::Texture> pMetallicRoughness;
		RHI::Ref<RHI::Texture> pNormal;
		RHI::Ref<RHI::Texture> pEmissive;
		glm::vec3 baseColor = glm::vec3(1.f);	// Linear.
		glm::vec3 emissive = glm::vec3(0.f);	// Linear.
		glm::vec2 tiling = glm::vec2(1.f);
		float metallic = 0.f;
		float roughness = 0.5f;
		float normalStrength = 0.f;				// 0: no normal texture.
	};

	// The meshes of one view, ready to draw: made by MeshRenderer::Extract, drawn by MeshRenderer::Draw.
	struct MeshDrawList
	{
		// One indirect draw: the visible instances of one submesh of one mesh with one material.
		struct Batch
		{
			static constexpr uint32 NotSkinned = ~0u;
			std::shared_ptr<const MeshGpuInfo> pMesh;
			std::shared_ptr<const MeshMaterial> pMaterial;
			uint32 submesh = 0;
			uint32 firstInstance = 0;	// In the instance and visible buffers.
			uint32 instanceCount = 0;	// Before culling.
			uint32 skinnedOffset = NotSkinned;	// Where the mesh's vertices start in the skinned buffers.
		};

		RHI::Ref<RHI::GraphicsPipeline> pPipeline;
		RHI::Ref<RHI::GraphicsPipeline> pPrepassPipeline;	// Draws the depth first. Null if it is not worth it.
		RHI::Ref<RHI::Buffer> pPositions;
		RHI::Ref<RHI::Buffer> pAttributes;
		RHI::Ref<RHI::Buffer> pIndices;
		glm::mat4 viewProjection = glm::mat4(1.f);
		glm::vec4 eye = glm::vec4(0.f, 0.f, 1.f, 0.f);	// GetEye.
		glm::vec3 ambientSky = glm::vec3(0.f);
		glm::vec3 ambientGround = glm::vec3(0.f);
		uint32 lightCount = 0;		// In 'lights'.
		std::vector<Batch> batches;
		uint32 meshCount = 0;		// Mesh components drawn (before culling).
		uint32 instanceCount = 0;	// One per mesh and submesh.

		// Graph resources written by the passes Extract added.
		RGBuffer instances;		// MeshInstance (Mesh.rshader) per instance.
		RGBuffer visible;		// Indices of the visible instances, per batch from Batch::firstInstance.
		RGBuffer args;			// Indirect draw arguments, 16 bytes per batch.
		RGBuffer lights;		// Those that reach what the view shows.
		RGBuffer skinnedPositions;	// float3 per vertex of the animated meshes, in their space. Invalid without any.
		RGBuffer skinnedAttributes;	// MeshAttribute.
		RGBuffer scene;			// Top level acceleration structure for ray traced shadows. Invalid without them.
		std::vector<RHI::Ref<RHI::Buffer>> skinnedStructures;	// Those in 'scene' that change with the pose.
		float shadowBias = 0.005f;
		uint32 raytracingInstanceCount = 0;	// Instances in 'scene'.

		bool IsEmpty() const { return batches.empty() || !pPipeline || !pPositions; }
	};

	struct MeshUploadData;

	class MeshRenderer
	{
	public:
		static constexpr uint32 MaxLights = 64;	// Per view. If there are more, the nearest are used.

		// Returns false (and logs why) if the pipelines could not be created; Extract then returns empty lists. The
		// depth tested pipeline is made only when 'depthFormat' is given.
		bool Init(Format targetFormat, Format depthFormat = Format::UNKNOWN);
		// The format of the second target of views with MeshView::surface: what Mesh.rshader knows about the surface, for post
		// processes (Scene/PostProcess.h).
		static constexpr Format SurfaceFormat = Format::RGBA16_FLOAT;
		// Makes the pipelines for it, once. After Init, with a depth format. False if they cannot be made.
		bool InitSurface();
		void Release();
		bool IsReady() const { return m_pPipeline != nullptr; }

		// Game thread: the meshes of 'level' as seen with 'viewProjection', with the upload and culling passes added
		// to 'graph' (none when there is nothing to draw). Loads the meshes and textures they name the first time.
		// Never null.
		std::shared_ptr<const MeshDrawList> Extract(RenderGraph& graph, const Level& level, const glm::mat4& viewProjection,
			const MeshRenderOptions& options = {});
		// The same for several views of the level, one list per view. The instances and the ray tracing structures are made
		// once and shared; each view has its own culling pass and draw arguments. Cheaper than one Extract per view.
		std::vector<std::shared_ptr<const MeshDrawList>> Extract(RenderGraph& graph, const Level& level, const std::vector<MeshView>& views,
			const MeshRenderOptions& options = {});
		// Records the draws of 'list' (render thread). The targets must be bound.
		static void Draw(RGContext& context, const MeshDrawList& list);
		// Declares what the draws of 'list' read, for the render graph pass that draws it.
		static void DeclareReads(RGBuilder& builder, const MeshDrawList& list);

		uint32 GetLastMeshCount() const { return m_LastMeshCount; }		// Meshes in the last Extract.
		uint32 GetLastBatchCount() const { return m_LastBatchCount; }	// Indirect draws in the last Extract.
		uint32 GetLastSkinnedMeshCount() const { return m_LastSkinnedMeshCount; }	// Skinned by the last Extract.
		uint32 GetLastLightCount() const { return m_LastLightCount; }	// Of the view with the most in the last Extract.
		// Ray traced shadows: whether the GPU and the pipelines support them, the instances in the last TLAS, and the
		// bottom level structures in the cache (built or queued).
		bool SupportsRaytracedShadows() const { return m_pRaytracingPipeline != nullptr; }
		uint32 GetLastRaytracingInstanceCount() const { return m_LastRaytracingInstanceCount; }
		uint32 GetBottomLevelStructureCount() const { return (uint32)m_BottomLevel.size(); }
		uint32 GetSkinnedStructureCount() const { return (uint32)m_SkinnedBottomLevel.size(); }	// Of animated entities.
		uint32 GetLastStructureUpdateCount() const { return m_LastStructureUpdateCount; }	// Of those, by the last Extract.

	private:
		static void DrawBatches(RGContext& context, const MeshDrawList& list, RHI::GraphicsPipeline& pipeline);

		// 'lists' are the views' lists: the same batches, seen differently.
		void AddPasses(RenderGraph& graph, const std::vector<std::shared_ptr<MeshDrawList>>& lists, std::shared_ptr<const MeshUploadData> pData);
		static constexpr uint32 AllSubmeshes = ~0u;	// BottomLevelKey::submesh of the bind pose of an animated mesh.
		// The BLAS of each batch (null if not built yet), queuing builds for meshes that need one.
		void PrepareBottomLevel(MeshDrawList& list, MeshUploadData& data);
		// The same for the animated entities.
		void PrepareSkinnedBottomLevel(MeshDrawList& list, MeshUploadData& data);

		struct BottomLevelKey
		{
			const MeshGpuInfo* pMesh;
			uint32 submesh;
			bool operator==(const BottomLevelKey&) const = default;
		};
		struct BottomLevelKeyHash
		{
			size_t operator()(const BottomLevelKey& key) const { return std::hash<const void*>()(key.pMesh) * 31 + key.submesh; }
		};
		struct BottomLevel
		{
			std::shared_ptr<const MeshGpuInfo> pMesh;	// Keeps the key's pointer from being reused while cached.
			RHI::Ref<RHI::Buffer> pStructure;
			uint64 lastUsed = 0;						// Extract count.
			uint64 updateScratchSize = 0;				// Only of a bind pose that animated entities update.
		};
		struct SkinnedBottomLevel
		{
			std::shared_ptr<const MeshGpuInfo> pMesh;	// What the sizes are for.
			RHI::Ref<RHI::Buffer> pStructure;			// Null if it could not be made.
			std::vector<glm::vec4> joints;				// The pose it has: the rows of the matrices, as they are uploaded.
			uint64 lastUsed = 0;
		};

	private:
		RHI::Ref<RHI::GraphicsPipeline> m_pPipeline;		// No depth test.
		RHI::Ref<RHI::GraphicsPipeline> m_pDepthPipeline;	// Null without a depth format.
		RHI::Ref<RHI::GraphicsPipeline> m_pSurfacePipeline;	// The same with the second target. Null without InitSurface.
		RHI::Ref<RHI::ComputePipeline> m_pCullPipeline;
		RHI::Ref<RHI::ComputePipeline> m_pSkinningPipeline;	// Null if it failed: everything is in its bind pose.
		// Ray traced shadows. Null when the GPU has no inline ray tracing.
		RHI::Ref<RHI::GraphicsPipeline> m_pRaytracedPipeline;
		RHI::Ref<RHI::GraphicsPipeline> m_pRaytracedDepthPipeline;
		RHI::Ref<RHI::GraphicsPipeline> m_pRaytracedSurfacePipeline;
		// Only the depth, so that hidden pixels trace no shadow rays. For the targets of the two above.
		RHI::Ref<RHI::GraphicsPipeline> m_pPrepassPipeline;
		RHI::Ref<RHI::GraphicsPipeline> m_pSurfacePrepassPipeline;
		Format m_TargetFormat = Format::UNKNOWN;
		Format m_DepthFormat = Format::UNKNOWN;
		RHI::Ref<RHI::ComputePipeline> m_pRaytracingPipeline;	// MeshRaytracingInstances.rshader.
		std::unordered_map<BottomLevelKey, BottomLevel, BottomLevelKeyHash> m_BottomLevel;
		std::unordered_map<ECS::Entity, SkinnedBottomLevel> m_SkinnedBottomLevel;
		uint64 m_ExtractCount = 0;
		uint32 m_LastMeshCount = 0;
		uint32 m_LastBatchCount = 0;
		uint32 m_LastSkinnedMeshCount = 0;
		uint32 m_LastStructureUpdateCount = 0;
		uint32 m_LastLightCount = 0;
		uint32 m_LastRaytracingInstanceCount = 0;
	};
}
