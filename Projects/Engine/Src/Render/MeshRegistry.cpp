#include "PreCompiled.h"
#include "Render/MeshRegistry.h"

#include "Profiler/Profiler.h"
#include "Render/RenderGraph.h"

namespace RS
{
	void MeshRegistry::Init(const MeshRegistryDesc& desc)
	{
		Release();
		m_Desc = desc;
		m_Vertices.Reset(desc.vertexCapacity);
		m_Indices.Reset(desc.indexCapacity);
		m_BuildingFrame = 1; // The Renderer's first frame (frame indices start at 1).
		m_IsInitialized = true;
	}

	void MeshRegistry::Release()
	{
		m_Slots.clear();
		m_FreeSlots.clear();
		m_ByPath.clear();
		m_FailedPaths.clear();
		m_Queued.clear();
		m_PendingFrees.clear();
		m_MeshCount = 0;
		m_pPositions.reset();
		m_pAttributes.reset();
		m_pIndices.reset();
		m_pSkin.reset();
		m_IsInitialized = false;
	}

	bool MeshRegistry::CreateBuffers()
	{
		if (m_pPositions)
			return true;
		RHI::Device* pDevice = RHI::GetDevice();
		m_pPositions = pDevice->CreateBuffer(RHI::BufferDesc::StructuredBuffer("Mesh Positions", m_Desc.vertexCapacity, sizeof(glm::vec3)));
		m_pAttributes = pDevice->CreateBuffer(RHI::BufferDesc::StructuredBuffer("Mesh Attributes", m_Desc.vertexCapacity, sizeof(MeshAttribute)));
		m_pIndices = pDevice->CreateBuffer(RHI::BufferDesc::StructuredBuffer("Mesh Indices", m_Desc.indexCapacity, sizeof(uint32)));
		if (m_pPositions && m_pAttributes && m_pIndices)
			return true;
		RS_LOG_ERROR("MeshRegistry: failed to create the geometry buffers ({} vertices, {} indices). Meshes will not render.",
			m_Desc.vertexCapacity, m_Desc.indexCapacity);
		m_pPositions.reset();
		m_pAttributes.reset();
		m_pIndices.reset();
		return false;
	}

	MeshHandle MeshRegistry::Load(const std::string& path)
	{
		auto it = m_ByPath.find(path);
		if (it != m_ByPath.end())
			return it->second;
		if (m_FailedPaths.contains(path))
			return {};

		std::shared_ptr<MeshAsset> pAsset = MeshAsset::Load(path); // Logs why it failed.
		MeshHandle handle = pAsset ? Create(std::move(pAsset)) : MeshHandle{};
		if (!handle.IsValid())
		{
			m_FailedPaths.insert(path);
			return {};
		}
		m_Slots[handle.index].path = path;
		m_ByPath[path] = handle;
		return handle;
	}

	void MeshRegistry::Add(const std::string& path, std::shared_ptr<const MeshAsset> pAsset)
	{
		if (IsLoaded(path))
			return;
		const MeshHandle handle = Create(std::move(pAsset));
		if (!handle.IsValid())
			return;
		m_FailedPaths.erase(path);
		m_Slots[handle.index].path = path;
		m_ByPath[path] = handle;
	}

	MeshHandle MeshRegistry::Create(std::shared_ptr<const MeshAsset> pAsset)
	{
		RS_ASSERT(m_IsInitialized, "MeshRegistry: Init was not called (the Renderer does it).");
		if (!pAsset || pAsset->positions.empty() || pAsset->indices.empty() || pAsset->attributes.size() != pAsset->positions.size())
		{
			RS_LOG_ERROR("MeshRegistry::Create: mesh '{}' has no vertices or indices, or streams of different sizes. Call MeshAsset::Finalize first.",
				pAsset ? pAsset->name : std::string("null"));
			return {};
		}
		if (!CreateBuffers())
			return {};

		const uint64 vertexOffset = m_Vertices.Allocate(pAsset->GetVertexCount());
		const uint64 indexOffset = vertexOffset == RangeAllocator::Invalid ? RangeAllocator::Invalid : m_Indices.Allocate(pAsset->GetIndexCount());
		if (indexOffset == RangeAllocator::Invalid)
		{
			if (vertexOffset != RangeAllocator::Invalid)
				m_Vertices.Free(vertexOffset, pAsset->GetVertexCount());
			RS_LOG_ERROR("MeshRegistry: no room for mesh '{}' ({} vertices, {} indices). Used: {}/{} vertices, {}/{} indices. "
				"Raise MeshRegistryDesc::vertexCapacity/indexCapacity.", pAsset->name, pAsset->GetVertexCount(), pAsset->GetIndexCount(),
				m_Vertices.GetUsed(), m_Vertices.GetCapacity(), m_Indices.GetUsed(), m_Indices.GetCapacity());
			return {};
		}

		auto pInfo = std::make_shared<MeshGpuInfo>();
		pInfo->name = pAsset->name;
		pInfo->vertexOffset = (uint32)vertexOffset;
		pInfo->vertexCount = pAsset->GetVertexCount();
		pInfo->indexOffset = (uint32)indexOffset;
		pInfo->indexCount = pAsset->GetIndexCount();
		pInfo->submeshes = pAsset->submeshes;
		if (pInfo->submeshes.empty())
			pInfo->submeshes.push_back({ 0, pInfo->indexCount, 0 });
		pInfo->boundsMin = pAsset->boundsMin;
		pInfo->boundsMax = pAsset->boundsMax;
		if (pAsset->IsSkinned())
		{
			if (!m_pSkin)
				m_pSkin = RHI::GetDevice()->CreateBuffer(RHI::BufferDesc::StructuredBuffer("Mesh Skin", m_Desc.vertexCapacity, sizeof(SkinVertex)));
			if (m_pSkin)
			{
				pInfo->pSkeleton = pAsset->pSkeleton;
				pInfo->jointBounds = pAsset->jointBounds;
			}
			else
			{
				RS_LOG_ERROR("MeshRegistry: failed to create the skin buffer. '{}' will not be animated.", pAsset->name);
			}
		}

		uint32 index;
		if (!m_FreeSlots.empty())
		{
			index = m_FreeSlots.back();
			m_FreeSlots.pop_back();
		}
		else
		{
			index = (uint32)m_Slots.size();
			m_Slots.emplace_back();
		}
		Slot& slot = m_Slots[index];
		slot.pInfo = pInfo;
		slot.path.clear();
		++m_MeshCount;
		m_Queued.push_back({ std::move(pInfo), std::move(pAsset) });
		return { index, slot.generation };
	}

	void MeshRegistry::Destroy(MeshHandle handle)
	{
		const Slot* pConstSlot = GetSlot(handle);
		if (!pConstSlot)
			return;
		Slot& slot = m_Slots[handle.index];
		const std::shared_ptr<MeshGpuInfo> pInfo = std::move(slot.pInfo);
		if (!slot.path.empty())
			m_ByPath.erase(slot.path);
		slot.path.clear();
		++slot.generation;
		m_FreeSlots.push_back(handle.index);
		--m_MeshCount;

		// Not uploaded yet: no upload. Its range is freed like the others, since an upload pass of the frame being
		// built may already hold it.
		std::erase_if(m_Queued, [&](const Upload& upload) { return upload.pInfo == pInfo; });
		m_PendingFrees.push_back({ pInfo->vertexOffset, pInfo->vertexCount, pInfo->indexOffset, pInfo->indexCount, m_BuildingFrame });
	}

	void MeshRegistry::Reload(const std::string& path)
	{
		m_FailedPaths.erase(path);
		if (const auto it = m_ByPath.find(path); it != m_ByPath.end())
			Destroy(MeshHandle(it->second));
	}

	const MeshRegistry::Slot* MeshRegistry::GetSlot(MeshHandle handle) const
	{
		if (handle.index >= m_Slots.size())
			return nullptr;
		const Slot& slot = m_Slots[handle.index];
		return slot.generation == handle.generation && slot.pInfo ? &slot : nullptr;
	}

	bool MeshRegistry::IsValid(MeshHandle handle) const
	{
		return GetSlot(handle) != nullptr;
	}

	MeshRegistry::State MeshRegistry::GetState(MeshHandle handle) const
	{
		const Slot* pSlot = GetSlot(handle);
		if (!pSlot)
			return State::Invalid;
		return pSlot->pInfo->uploaded.load(std::memory_order_acquire) ? State::Uploaded : State::Queued;
	}

	std::shared_ptr<const MeshGpuInfo> MeshRegistry::GetInfo(MeshHandle handle) const
	{
		const Slot* pSlot = GetSlot(handle);
		return pSlot ? pSlot->pInfo : nullptr;
	}

	void MeshRegistry::AddUploadPass(RenderGraph& graph, uint64 frameIndex, uint64 completedFrame)
	{
		m_BuildingFrame = frameIndex;

		// Ranges of destroyed meshes whose last possible draw has finished on the GPU.
		std::erase_if(m_PendingFrees, [&](const PendingFree& pending)
			{
				if (pending.frame > completedFrame)
					return false;
				m_Vertices.Free(pending.vertexOffset, pending.vertexCount);
				m_Indices.Free(pending.indexOffset, pending.indexCount);
				return true;
			});

		if (m_Queued.empty() || !m_pPositions)
			return;

		// The queued meshes that fit the budget (at least one, so a large mesh is not stuck).
		auto pUploads = std::make_shared<std::vector<Upload>>();
		uint64 bytes = 0;
		while (!m_Queued.empty())
		{
			const uint64 size = m_Queued.front().pAsset->GetGpuSize();
			if (!pUploads->empty() && bytes + size > m_Desc.uploadBudgetPerFrame)
				break;
			bytes += size;
			pUploads->push_back(std::move(m_Queued.front()));
			m_Queued.pop_front();
		}

		RHI::Ref<RHI::Buffer> pPositions = m_pPositions, pAttributes = m_pAttributes, pIndices = m_pIndices, pSkin;
		if (std::any_of(pUploads->begin(), pUploads->end(), [](const Upload& upload) { return upload.pInfo->pSkeleton != nullptr; }))
			pSkin = m_pSkin;
		graph.AddPass("Mesh Uploads", RGQueue::Copy,
			[&](RGBuilder& builder)
			{
				builder.Write(pPositions, RHI::ResourceState::CopyDest);
				builder.Write(pAttributes, RHI::ResourceState::CopyDest);
				builder.Write(pIndices, RHI::ResourceState::CopyDest);
				if (pSkin)
					builder.Write(pSkin, RHI::ResourceState::CopyDest);
			},
			[pUploads, pPositions, pAttributes, pIndices, pSkin](RGContext& ctx)
			{
				RS_PROFILE_SCOPE_G("Renderer", "Mesh Uploads", 0);
				for (const Upload& upload : *pUploads)
				{
					const MeshAsset& asset = *upload.pAsset;
					const MeshGpuInfo& info = *upload.pInfo;
					ctx->UpdateBuffer(*pPositions, (uint64)info.vertexOffset * sizeof(glm::vec3), asset.positions.data(), asset.positions.size() * sizeof(glm::vec3));
					ctx->UpdateBuffer(*pAttributes, (uint64)info.vertexOffset * sizeof(MeshAttribute), asset.attributes.data(), asset.attributes.size() * sizeof(MeshAttribute));
					ctx->UpdateBuffer(*pIndices, (uint64)info.indexOffset * sizeof(uint32), asset.indices.data(), asset.indices.size() * sizeof(uint32));
					if (info.pSkeleton)
						ctx->UpdateBuffer(*pSkin, (uint64)info.vertexOffset * sizeof(SkinVertex), asset.skin.data(), asset.skin.size() * sizeof(SkinVertex));
					// Passes after this one in the graph read the buffers after the copy (the graph adds the fence).
					upload.pInfo->uploaded.store(true, std::memory_order_release);
				}
			});
	}
}
