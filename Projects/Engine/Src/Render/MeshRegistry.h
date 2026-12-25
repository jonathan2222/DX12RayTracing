#pragma once

#include "Graphics/RHI/RHI.h"
#include "Render/MeshAsset.h"
#include "Render/RangeAllocator.h"

#include <atomic>
#include <deque>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace RS
{
	class RenderGraph;

	// A mesh in the MeshRegistry: index and generation, so a handle to a destroyed mesh is never valid again.
	struct MeshHandle
	{
		static constexpr uint32 Invalid = ~0u;
		uint32 index = Invalid;
		uint32 generation = 0;
		bool IsValid() const { return index != Invalid; }
		bool operator==(const MeshHandle& other) const = default;
	};

	// Where a mesh is in the shared geometry buffers. Immutable once made, except 'uploaded'.
	struct MeshGpuInfo
	{
		std::string name;
		uint32 vertexOffset = 0;	// In vertices, into the position and attribute buffers.
		uint32 vertexCount = 0;
		uint32 indexOffset = 0;		// In indices, into the index buffer. The indices are relative to vertexOffset.
		uint32 indexCount = 0;
		std::vector<Submesh> submeshes;	// Index ranges relative to indexOffset.
		glm::vec3 boundsMin = glm::vec3(0.f);
		glm::vec3 boundsMax = glm::vec3(0.f);
		// Only of a skinned mesh, as in MeshAsset.
		std::shared_ptr<const Skeleton> pSkeleton;
		std::vector<Bounds> jointBounds;
		// Set on the render thread by the upload pass. Draws skip meshes that are not uploaded yet: they never wait.
		std::atomic<bool> uploaded = false;
	};

	struct MeshRegistryDesc
	{
		uint32 vertexCapacity = 1536 * 1024;		// Positions: 12 bytes each, attributes: 20 bytes each.
		uint32 indexCapacity = 4 * 1024 * 1024;		// 4 bytes each.
		uint64 uploadBudgetPerFrame = 64ull << 20;	// Bytes uploaded per frame; at least one mesh is.
	};

	/*
		The meshes of the renderer (Renderer::GetMeshes()), all in three shared GPU buffers: positions (float3),
		attributes (MeshAttribute: normal, uv) and indices (uint32). Shaders read them through bindless (Mesh.rshader),
		so there are no per-mesh vertex buffers or input layouts. Ranges are suballocated with a RangeAllocator.
		Skinned meshes also have a SkinVertex per vertex, in a fourth buffer that is made with the first of them.

		Game thread:
			MeshHandle handle = Renderer::Get()->GetMeshes().Load("Suzanne.fbx");	// Cached by path.
			std::shared_ptr<const MeshGpuInfo> pInfo = meshes.GetInfo(handle);		// For a draw list.
			meshes.Destroy(handle);

		Uploads: a created mesh is queued. When the Renderer starts building a frame it calls AddUploadPass, which adds a
		pass on the copy queue (RGQueue::Copy) that writes the queued meshes into the buffers, up to the budget per
		frame. The render graph orders it before the passes that read the buffers in that frame and adds the fences.
		A mesh is drawable once its upload pass ran (MeshGpuInfo::uploaded). A mesh made during a frame is uploaded at
		the start of the next one.

		Destroyed meshes give their ranges back once the GPU is done with the frames that may still draw them.
		The buffers are created with the first mesh, so applications without meshes pay nothing.
	*/
	class MeshRegistry
	{
	public:
		enum class State : uint8 { Invalid, Queued, Uploaded };

		void Init(const MeshRegistryDesc& desc = {});
		void Release();

		// ----------------------------------------------- Game thread -----------------------------------------------
		// A built-in mesh ("@Cube", "@Sphere", "@Plane") or an FBX file in the Models folder. The same path gives the
		// same handle. Returns an invalid handle when it cannot be loaded (logged once per path).
		MeshHandle Load(const std::string& path);
		// As Load, with a mesh that was read from the file before (by another thread: MeshAsset::Load). Does nothing if the file
		// is loaded already.
		void Add(const std::string& path, std::shared_ptr<const MeshAsset> pAsset);
		bool IsLoaded(const std::string& path) const { return m_ByPath.contains(path); }
		// A mesh made in code. Not cached.
		MeshHandle Create(std::shared_ptr<const MeshAsset> pAsset);
		void Destroy(MeshHandle handle);
		// Reads the file again the next time. Handles to the mesh are not valid any more.
		void Reload(const std::string& path);

		bool IsValid(MeshHandle handle) const;
		State GetState(MeshHandle handle) const;
		// Null for an invalid handle.
		std::shared_ptr<const MeshGpuInfo> GetInfo(MeshHandle handle) const;
		uint32 GetMeshCount() const { return m_MeshCount; }

		// Adds the upload pass for 'frameIndex' (the frame being built), if anything is queued, and frees the ranges
		// of destroyed meshes the GPU is done with: those of frames up to 'completedFrame'.
		void AddUploadPass(RenderGraph& graph, uint64 frameIndex, uint64 completedFrame);

		// The shared buffers. Null until the first mesh is created.
		const RHI::Ref<RHI::Buffer>& GetPositionBuffer() const { return m_pPositions; }
		const RHI::Ref<RHI::Buffer>& GetAttributeBuffer() const { return m_pAttributes; }
		const RHI::Ref<RHI::Buffer>& GetIndexBuffer() const { return m_pIndices; }
		// SkinVertex, at the same offsets as the positions. Null until the first skinned mesh is created.
		const RHI::Ref<RHI::Buffer>& GetSkinBuffer() const { return m_pSkin; }
		uint64 GetUsedVertices() const { return m_Vertices.GetUsed(); }
		uint64 GetUsedIndices() const { return m_Indices.GetUsed(); }
		uint64 GetQueuedUploadCount() const { return m_Queued.size(); }

	private:
		struct Slot
		{
			uint32 generation = 0;
			std::shared_ptr<MeshGpuInfo> pInfo;	// Null when the slot is free.
			std::string path;					// Empty for meshes made with Create.
		};
		struct Upload
		{
			std::shared_ptr<MeshGpuInfo> pInfo;
			std::shared_ptr<const MeshAsset> pAsset;
		};
		struct PendingFree
		{
			uint32 vertexOffset, vertexCount, indexOffset, indexCount;
			uint64 frame;
		};

		bool CreateBuffers();
		const Slot* GetSlot(MeshHandle handle) const;

	private:
		MeshRegistryDesc m_Desc;
		bool m_IsInitialized = false;
		RHI::Ref<RHI::Buffer> m_pPositions;
		RHI::Ref<RHI::Buffer> m_pAttributes;
		RHI::Ref<RHI::Buffer> m_pIndices;
		RHI::Ref<RHI::Buffer> m_pSkin;
		RangeAllocator m_Vertices;
		RangeAllocator m_Indices;

		std::vector<Slot> m_Slots;
		std::vector<uint32> m_FreeSlots;
		uint32 m_MeshCount = 0;
		std::unordered_map<std::string, MeshHandle> m_ByPath;
		std::unordered_set<std::string> m_FailedPaths;
		std::deque<Upload> m_Queued;
		std::vector<PendingFree> m_PendingFrees;
		uint64 m_BuildingFrame = 0;	// The last frameIndex given to AddUploadPass.
	};
}
