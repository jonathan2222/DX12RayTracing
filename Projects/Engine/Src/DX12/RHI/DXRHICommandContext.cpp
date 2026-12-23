#include "PreCompiled.h"
#include "DXRHICommandContext.h"

#include "DX12/RHI/DXRHIResources.h"
#include "DX12/RHI/DXRHIPipeline.h"
#include "Graphics/RHI/RHIDevice.h"
#include "DX12/Final/DXCore.h"
#include "DX12/Final/DXRenderCore.h"
#include "DX12/Final/DXConversions.h"
#include "DX12/DXFormat.h"

#define DX_RHI_CHECK_OPEN(...) if (!CheckOpen(__FUNCTION__)) return __VA_ARGS__
// Skips (and logs) commands the context's queue cannot run.
#define DX_RHI_CHECK_QUEUE(allowedQueues) if (!CheckQueue(__FUNCTION__, allowedQueues)) return

namespace RS::DX12
{
	static D3D12_COMMAND_LIST_TYPE ToContextType(RHI::QueueType queueType)
	{
		switch (queueType)
		{
		case RHI::QueueType::Compute:	return D3D12_COMMAND_LIST_TYPE_COMPUTE;
		case RHI::QueueType::Copy:		return D3D12_COMMAND_LIST_TYPE_COPY;
		default:						return D3D12_COMMAND_LIST_TYPE_DIRECT;
		}
	}

	DXRHICommandContext::DXRHICommandContext(const std::string& name, RHI::QueueType queueType, RHI::StateTracking stateTracking)
		: RHI::CommandContext(name, queueType, stateTracking)
	{
		m_pContext = &DXCommandContext::Begin(ToContextType(queueType), Utils::ToWString(name));
		RS_ASSERT(m_pContext != nullptr, "[DX12] Failed to allocate a command context for '{}'.", name);
		m_pContext->SetExplicitStateTracking(stateTracking == RHI::StateTracking::Explicit);
		// Every context starts with an event, such that each context is a named region in RenderDoc and PIX.
		m_pContext->PIXBeginEvent(Utils::ToWString(name).c_str());
	}

	DXRHICommandContext::~DXRHICommandContext()
	{
		if (!m_IsFinished)
		{
			RS_RHI_LOG_WARNING("Command context '{}' was destroyed without calling Finish. Submitting it now.", m_Name);
			Finish(false);
		}
	}

	bool DXRHICommandContext::CheckOpen(const char* pFunction) const
	{
		if (m_IsFinished || m_pContext == nullptr)
		{
			RS_RHI_LOG_ERROR("{}: Command context '{}' is already finished. Begin a new context.", pFunction, m_Name);
			RS_ASSERT(false, "Recording on a finished command context!");
			return false;
		}
		return true;
	}

	bool DXRHICommandContext::CheckQueue(const char* pFunction, uint32 allowedQueues) const
	{
		const uint32 queueBit = 1u << (uint32)m_QueueType;
		if (allowedQueues & queueBit)
			return true;
		RS_RHI_LOG_ERROR("{}: cannot be recorded on '{}', a {} queue context. The command is skipped.", pFunction, m_Name, RHI::ToString(m_QueueType));
		return false;
	}

	bool DXRHICommandContext::CheckPipelineBound(const char* pFunction, bool compute) const
	{
		const bool isBound = compute ? (m_pComputePipeline != nullptr && m_IsComputeBound) : (m_pGraphicsPipeline != nullptr && !m_IsComputeBound);
		if (!isBound)
		{
			RS_RHI_LOG_ERROR("{}: No {} pipeline is bound on context '{}'. Call SetPipeline first.", pFunction, compute ? "compute" : "graphics", m_Name);
			return false;
		}
		return true;
	}

	uint64 DXRHICommandContext::Flush(bool waitForCompletion)
	{
		DX_RHI_CHECK_OPEN(0);
		const uint64 fence = m_pContext->Flush(waitForCompletion);
		DXCore::GetDXDevice()->FlushDebugMessages();
		return fence;
	}

	uint64 DXRHICommandContext::Finish(bool waitForCompletion)
	{
		DX_RHI_CHECK_OPEN(0);
		if (m_EventDepth != 0)
		{
			RS_RHI_LOG_ERROR("Command context '{}' finished with {} unbalanced BeginEvent/EndEvent calls.", m_Name, m_EventDepth);
			for (; m_EventDepth > 0; --m_EventDepth)
				m_pContext->PIXEndEvent();
		}
		m_pContext->PIXEndEvent(); // The context's own event.

		const uint64 fence = m_pContext->Finish(waitForCompletion);
		MarkFinished();
		DXCore::GetDXDevice()->FlushDebugMessages();
		return fence;
	}

	// ================================================== Debug ==================================================
	void DXRHICommandContext::BeginEvent(const std::string& name)
	{
		DX_RHI_CHECK_OPEN();
		++m_EventDepth;
		m_pContext->PIXBeginEvent(Utils::ToWString(name).c_str());
	}

	void DXRHICommandContext::EndEvent()
	{
		DX_RHI_CHECK_OPEN();
		if (m_EventDepth <= 0)
		{
			RS_RHI_LOG_ERROR("EndEvent called without a matching BeginEvent on context '{}'.", m_Name);
			return;
		}
		--m_EventDepth;
		m_pContext->PIXEndEvent();
	}

	void DXRHICommandContext::SetMarker(const std::string& name)
	{
		DX_RHI_CHECK_OPEN();
		m_pContext->PIXSetMarker(Utils::ToWString(name).c_str());
	}

	void DXRHICommandContext::AddQueueWait(uint64 fenceValue)
	{
		DX_RHI_CHECK_OPEN();
		if (RHI::GetFenceQueue(fenceValue) == m_QueueType || RHI::GetFenceCounter(fenceValue) == 0)
			return; // Work on one queue already runs in order.
		m_pContext->AddQueueWait(fenceValue);
	}

	// ================================================== Barriers ==================================================
	void DXRHICommandContext::Transition(RHI::Resource& resource, RHI::ResourceState newState, bool flushImmediate)
	{
		DX_RHI_CHECK_OPEN();
		if (m_StateTracking == RHI::StateTracking::Explicit)
		{
			RS_RHI_LOG_ERROR("Transition('{}', {}) on '{}': contexts with explicit state tracking need Barrier(resource, before, after).",
				resource.GetName(), RHI::ToString(newState), m_Name);
			return;
		}
		m_pContext->TransitionResource(ToDXResource(resource), ToDXResourceState(newState), flushImmediate);
	}

	void DXRHICommandContext::Barrier(RHI::Resource& resource, RHI::ResourceState before, RHI::ResourceState after, bool flushImmediate)
	{
		DX_RHI_CHECK_OPEN();
		if (m_StateTracking != RHI::StateTracking::Explicit)
		{
			RS_RHI_LOG_ERROR("Barrier('{}', {} -> {}) on '{}': only contexts with explicit state tracking take barriers. Use Transition.",
				resource.GetName(), RHI::ToString(before), RHI::ToString(after), m_Name);
			return;
		}
		m_pContext->ExplicitTransition(ToDXResource(resource), ToDXResourceState(before), ToDXResourceState(after), flushImmediate);
	}

	void DXRHICommandContext::RequireState(RHI::Resource& resource, RHI::ResourceState state)
	{
		DX_RHI_CHECK_OPEN();
		m_pContext->TransitionResource(ToDXResource(resource), ToDXResourceState(state));
	}

	void DXRHICommandContext::UAVBarrier(RHI::Resource& resource, bool flushImmediate)
	{
		DX_RHI_CHECK_OPEN();
		m_pContext->InsertUAVBarrier(ToDXResource(resource), flushImmediate);
	}

	void DXRHICommandContext::FlushBarriers()
	{
		DX_RHI_CHECK_OPEN();
		m_pContext->FlushResourceBarriers();
	}

	// ================================================== Copies ==================================================
	void DXRHICommandContext::CopyBuffer(RHI::Buffer& dest, RHI::Buffer& src)
	{
		DX_RHI_CHECK_OPEN();
		RS_RHI_VERIFY_VOID(dest.GetSize() == src.GetSize(), "CopyBuffer: '{}' ({} bytes) and '{}' ({} bytes) have different sizes. Use CopyBufferRegion.",
			dest.GetName(), dest.GetSize(), src.GetName(), src.GetSize());
		m_pContext->CopyBuffer(ToDX(dest).GetDXResource(), ToDX(src).GetDXResource());
	}

	void DXRHICommandContext::CopyBufferRegion(RHI::Buffer& dest, uint64 destOffset, RHI::Buffer& src, uint64 srcOffset, uint64 numBytes)
	{
		DX_RHI_CHECK_OPEN();
		RS_RHI_VERIFY_VOID(destOffset + numBytes <= dest.GetSize(), "CopyBufferRegion: writing {} bytes at offset {} overflows '{}' ({} bytes).", numBytes, destOffset, dest.GetName(), dest.GetSize());
		RS_RHI_VERIFY_VOID(srcOffset + numBytes <= src.GetSize(), "CopyBufferRegion: reading {} bytes at offset {} overflows '{}' ({} bytes).", numBytes, srcOffset, src.GetName(), src.GetSize());
		m_pContext->CopyBufferRegion(ToDX(dest).GetDXResource(), (size_t)destOffset, ToDX(src).GetDXResource(), (size_t)srcOffset, (size_t)numBytes);
	}

	void DXRHICommandContext::CopyTexture(RHI::Texture& dest, RHI::Texture& src)
	{
		DX_RHI_CHECK_OPEN();
		const RHI::TextureDesc& d = dest.GetDesc();
		const RHI::TextureDesc& s = src.GetDesc();
		RS_RHI_VERIFY_VOID(d.width == s.width && d.height == s.height && d.arraySize == s.arraySize && d.mipLevels == s.mipLevels && d.sampleCount == s.sampleCount,
			"CopyTexture: '{}' and '{}' have different sizes, mip counts or sample counts.", dest.GetName(), src.GetName());
		m_pContext->CopyBuffer(ToDX(dest).GetDXResource(), ToDX(src).GetDXResource()); // CopyResource, works for textures too.
	}

	D3D12_GPU_VIRTUAL_ADDRESS DXRHICommandContext::UploadTemporary(const void* pData, uint64 sizeInBytes, uint64 alignment)
	{
		// Only reads sizeInBytes from pData (MiniEngine's SetDynamic* helpers read past the end).
		DXDynAlloc mem = m_pContext->ReserveUploadMemory((size_t)sizeInBytes, (size_t)alignment);
		memcpy(mem.DataPtr, pData, (size_t)sizeInBytes);
		return mem.GpuAddress;
	}

	void DXRHICommandContext::UpdateBuffer(RHI::Buffer& dest, uint64 destOffset, const void* pData, uint64 numBytes)
	{
		DX_RHI_CHECK_OPEN();
		RS_RHI_VERIFY_VOID(pData != nullptr && numBytes > 0, "UpdateBuffer: no data for '{}'.", dest.GetName());
		RS_RHI_VERIFY_VOID(destOffset + numBytes <= dest.GetSize(), "UpdateBuffer: writing {} bytes at offset {} overflows '{}' ({} bytes).", numBytes, destOffset, dest.GetName(), dest.GetSize());

		DXRHIBuffer& dxDest = ToDX(dest);
		if (dest.GetDesc().memoryType == RHI::MemoryType::Upload)
		{
			// The CPU writes directly. The caller must make sure the GPU is not reading the range.
			uint8* pMapped = (uint8*)dxDest.Map();
			if (pMapped)
				memcpy(pMapped + destOffset, pData, (size_t)numBytes);
			return;
		}

		DXDynAlloc mem = m_pContext->ReserveUploadMemory((size_t)numBytes);
		memcpy(mem.DataPtr, pData, (size_t)numBytes);
		m_pContext->CopyBufferRegion(dxDest.GetDXResource(), (size_t)destOffset, mem.Buffer, mem.Offset, (size_t)numBytes);
	}

	void DXRHICommandContext::UpdateTexture(RHI::Texture& dest, const RHI::TextureData* pData, uint32 subresourceCount)
	{
		DX_RHI_CHECK_OPEN();
		DXRHITextureResource& resource = ToDX(dest).GetDXResource();
		RS_RHI_VERIFY_VOID(pData != nullptr && subresourceCount > 0, "UpdateTexture: no data for '{}'.", dest.GetName());
		RS_RHI_VERIFY_VOID(subresourceCount <= resource.GetSubresourceCount(), "UpdateTexture: '{}' has {} subresources but {} were given.",
			dest.GetName(), resource.GetSubresourceCount(), subresourceCount);

		const RHI::TextureDesc& desc = dest.GetDesc();
		std::vector<D3D12_SUBRESOURCE_DATA> subresources(subresourceCount);
		for (uint32 i = 0; i < subresourceCount; ++i)
		{
			const uint32 mip = i % desc.mipLevels;
			const uint32 mipWidth = std::max(1u, desc.width >> mip);
			const uint32 mipHeight = std::max(1u, desc.height >> mip);
			const uint32 rows = IsCompressedFormat(desc.format) ? std::max(1u, (mipHeight + 3) / 4) : mipHeight;
			const uint64 rowPitch = pData[i].rowPitch != 0 ? pData[i].rowPitch : GetFormatRowPitch(desc.format, mipWidth);
			subresources[i].pData = pData[i].pData;
			subresources[i].RowPitch = (LONG_PTR)rowPitch;
			subresources[i].SlicePitch = (LONG_PTR)(pData[i].slicePitch != 0 ? pData[i].slicePitch : rowPitch * rows);
		}

		const UINT64 uploadSize = GetRequiredIntermediateSize(resource.GetResource(), 0, subresourceCount);
		DXDynAlloc mem = m_pContext->ReserveUploadMemory((size_t)uploadSize, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
		m_pContext->TransitionResource(resource, D3D12_RESOURCE_STATE_COPY_DEST, true);
		if (UpdateSubresources(m_pContext->GetCommandList(), resource.GetResource(), mem.Buffer.GetResource(), mem.Offset, 0, subresourceCount, subresources.data()) == 0)
			RS_RHI_LOG_ERROR("UpdateTexture: UpdateSubresources failed for '{}'.", dest.GetName());
	}

	void DXRHICommandContext::FillBuffer(RHI::Buffer& dest, uint64 destOffset, uint32 value, uint64 numBytes)
	{
		DX_RHI_CHECK_OPEN();
		RS_RHI_VERIFY_VOID(numBytes % 4 == 0 && destOffset % 4 == 0, "FillBuffer: offset ({}) and size ({}) must be multiples of 4.", destOffset, numBytes);
		RS_RHI_VERIFY_VOID(destOffset + numBytes <= dest.GetSize(), "FillBuffer: {} bytes at offset {} overflows '{}' ({} bytes).", numBytes, destOffset, dest.GetName(), dest.GetSize());

		DXDynAlloc mem = m_pContext->ReserveUploadMemory((size_t)numBytes);
		uint32* pDst = (uint32*)mem.DataPtr;
		for (uint64 i = 0; i < numBytes / 4; ++i)
			pDst[i] = value;
		m_pContext->CopyBufferRegion(ToDX(dest).GetDXResource(), (size_t)destOffset, mem.Buffer, mem.Offset, (size_t)numBytes);
	}

	uint64 DXRHICommandContext::ReadbackTexture(RHI::Buffer& readbackBuffer, RHI::Texture& src)
	{
		DX_RHI_CHECK_OPEN(0);
		RS_RHI_VERIFY(readbackBuffer.GetDesc().memoryType == RHI::MemoryType::Readback, 0, "ReadbackTexture: '{}' is not a readback buffer.", readbackBuffer.GetName());

		DXRHITextureResource& texture = ToDX(src).GetDXResource();
		D3D12_RESOURCE_DESC desc = texture.GetResource()->GetDesc();
		D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
		UINT64 totalBytes = 0;
		DXCore::GetDevice()->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &totalBytes);
		RS_RHI_VERIFY(totalBytes <= readbackBuffer.GetSize(), 0, "ReadbackTexture: '{}' needs {} bytes (rows are aligned to {} bytes) but '{}' has {}.",
			src.GetName(), totalBytes, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT, readbackBuffer.GetName(), readbackBuffer.GetSize());

		m_pContext->TransitionResource(texture, D3D12_RESOURCE_STATE_COPY_SOURCE, true);
		CD3DX12_TEXTURE_COPY_LOCATION dstLocation(ToDX(readbackBuffer).GetDXResource().GetResource(), footprint);
		CD3DX12_TEXTURE_COPY_LOCATION srcLocation(texture.GetResource(), 0);
		m_pContext->GetCommandList()->CopyTextureRegion(&dstLocation, 0, 0, 0, &srcLocation, nullptr);
		return footprint.Footprint.RowPitch;
	}

	// ================================================== Clears ==================================================
	void DXRHICommandContext::ClearColor(RHI::Texture& target)
	{
		ClearColor(target, target.GetDesc().clearValue.color, nullptr);
	}

	void DXRHICommandContext::ClearColor(RHI::Texture& target, const float color[4], const RHI::Rect* pRect)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics);
		DXRHITextureResource& resource = ToDX(target).GetDXResource();
		RS_RHI_VERIFY_VOID(resource.HasRTV(), "ClearColor: '{}' is not a render target (TextureUsage::RenderTarget).", target.GetName());

		m_pContext->TransitionResource(resource, D3D12_RESOURCE_STATE_RENDER_TARGET, true);
		D3D12_RECT rect = {};
		if (pRect)
			rect = { pRect->left, pRect->top, pRect->right, pRect->bottom };
		m_pContext->GetCommandList()->ClearRenderTargetView(resource.GetRTV(), color, pRect ? 1 : 0, pRect ? &rect : nullptr);
	}

	static void ClearDepthStencil(DXCommandContext& context, DXRHITextureResource& resource, const RHI::Texture& target, D3D12_CLEAR_FLAGS flags)
	{
		context.TransitionResource(resource, D3D12_RESOURCE_STATE_DEPTH_WRITE, true);
		const RHI::ClearValue& clear = target.GetDesc().clearValue;
		context.GetCommandList()->ClearDepthStencilView(resource.GetDSV(), flags, clear.depth, clear.stencil, 0, nullptr);
	}

	void DXRHICommandContext::ClearDepth(RHI::Texture& target)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics);
		DXRHITextureResource& resource = ToDX(target).GetDXResource();
		RS_RHI_VERIFY_VOID(resource.HasDSV(), "ClearDepth: '{}' is not a depth target (TextureUsage::DepthStencil).", target.GetName());
		ClearDepthStencil(*m_pContext, resource, target, D3D12_CLEAR_FLAG_DEPTH);
	}

	void DXRHICommandContext::ClearStencil(RHI::Texture& target)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics);
		DXRHITextureResource& resource = ToDX(target).GetDXResource();
		RS_RHI_VERIFY_VOID(resource.HasDSV() && HasStencil(target.GetFormat()), "ClearStencil: '{}' has no stencil.", target.GetName());
		ClearDepthStencil(*m_pContext, resource, target, D3D12_CLEAR_FLAG_STENCIL);
	}

	void DXRHICommandContext::ClearDepthAndStencil(RHI::Texture& target)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics);
		DXRHITextureResource& resource = ToDX(target).GetDXResource();
		RS_RHI_VERIFY_VOID(resource.HasDSV() && HasStencil(target.GetFormat()), "ClearDepthAndStencil: '{}' has no stencil.", target.GetName());
		ClearDepthStencil(*m_pContext, resource, target, D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL);
	}

	void DXRHICommandContext::ClearUAV(RHI::Buffer& target)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		DXRHIBufferResource& resource = ToDX(target).GetDXResource();
		RS_RHI_VERIFY_VOID(resource.HasUAV(), "ClearUAV: '{}' has no UAV (BufferUsage::UnorderedAccess).", target.GetName());
		m_pContext->TransitionResource(resource, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
		const D3D12_GPU_DESCRIPTOR_HANDLE gpuHandle = m_pContext->UploadDescriptorDirect(resource.GetUAVHandle());
		const UINT clearValue[4] = {};
		m_pContext->GetCommandList()->ClearUnorderedAccessViewUint(gpuHandle, resource.GetUAVHandle(), resource.GetResource(), clearValue, 0, nullptr);
	}

	void DXRHICommandContext::ClearUAV(RHI::Texture& target)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		DXRHITextureResource& resource = ToDX(target).GetDXResource();
		RS_RHI_VERIFY_VOID(resource.HasUAV(), "ClearUAV: '{}' has no UAV (TextureUsage::UnorderedAccess).", target.GetName());
		m_pContext->TransitionResource(resource, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
		const D3D12_GPU_DESCRIPTOR_HANDLE gpuHandle = m_pContext->UploadDescriptorDirect(resource.GetUAV());
		m_pContext->GetCommandList()->ClearUnorderedAccessViewFloat(gpuHandle, resource.GetUAV(), resource.GetResource(), target.GetDesc().clearValue.color, 0, nullptr);
	}

	// ================================================== State ==================================================
	DXGraphicsContext& DXRHICommandContext::GetDXGraphicsContext()
	{
		RS_ASSERT(m_pContext != nullptr && m_pContext->GetType() == D3D12_COMMAND_LIST_TYPE_DIRECT, "[DX12] '{}' is not an open graphics context.", m_Name);
		return Graphics();
	}

	void DXRHICommandContext::SetPipeline(RHI::GraphicsPipeline& pipeline)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics);
		RS_RHI_VERIFY_VOID(m_pContext->GetType() == D3D12_COMMAND_LIST_TYPE_DIRECT, "SetPipeline: graphics pipeline '{}' cannot be used on compute queue context '{}'.", pipeline.GetDesc().name, m_Name);
		DXRHIGraphicsPipeline& dxPipeline = static_cast<DXRHIGraphicsPipeline&>(pipeline);
		Graphics().SetRootSignature(dxPipeline.GetBindingLayout().GetRootSignature());
		Graphics().SetPipelineState(dxPipeline.GetPSO());
		if (m_pGraphicsPipeline == nullptr || m_IsComputeBound)
			Graphics().SetPrimitiveTopology(dxPipeline.GetDefaultTopology());
		m_pGraphicsPipeline = &dxPipeline;
		m_IsComputeBound = false;
		m_pBoundGraphicsPipeline = &pipeline;
		m_IsComputePipelineBound = false;
	}

	void DXRHICommandContext::SetPipeline(RHI::ComputePipeline& pipeline)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		DXRHIComputePipeline& dxPipeline = static_cast<DXRHIComputePipeline&>(pipeline);
		Compute().SetRootSignature(dxPipeline.GetBindingLayout().GetRootSignature());
		Compute().SetPipelineState(dxPipeline.GetPSO());
		m_pComputePipeline = &dxPipeline;
		m_IsComputeBound = true;
		m_pBoundComputePipeline = &pipeline;
		m_IsComputePipelineBound = true;
	}

	void DXRHICommandContext::SetRenderTargets(std::span<RHI::Texture* const> colorTargets, RHI::Texture* pDepthTarget, bool depthReadOnly)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics);
		RS_RHI_VERIFY_VOID(colorTargets.size() <= RHI::GraphicsPipelineDesc::MaxRenderTargets, "SetRenderTargets: {} targets given, the maximum is {}.",
			colorTargets.size(), RHI::GraphicsPipelineDesc::MaxRenderTargets);

		D3D12_CPU_DESCRIPTOR_HANDLE rtvs[RHI::GraphicsPipelineDesc::MaxRenderTargets] = {};
		for (size_t i = 0; i < colorTargets.size(); ++i)
		{
			RS_RHI_VERIFY_VOID(colorTargets[i] != nullptr, "SetRenderTargets: color target {} is null.", i);
			DXRHITextureResource& resource = ToDX(*colorTargets[i]).GetDXResource();
			RS_RHI_VERIFY_VOID(resource.HasRTV(), "SetRenderTargets: '{}' is not a render target (TextureUsage::RenderTarget).", colorTargets[i]->GetName());
			m_pContext->TransitionResource(resource, D3D12_RESOURCE_STATE_RENDER_TARGET);
			rtvs[i] = resource.GetRTV();
		}

		if (pDepthTarget)
		{
			DXRHITextureResource& depth = ToDX(*pDepthTarget).GetDXResource();
			RS_RHI_VERIFY_VOID(depth.HasDSV(), "SetRenderTargets: '{}' is not a depth target (TextureUsage::DepthStencil).", pDepthTarget->GetName());
			m_pContext->TransitionResource(depth, depthReadOnly ? D3D12_RESOURCE_STATE_DEPTH_READ : D3D12_RESOURCE_STATE_DEPTH_WRITE);
			Graphics().SetRenderTargets((UINT)colorTargets.size(), rtvs, depth.GetDSV(depthReadOnly));
		}
		else
		{
			Graphics().SetRenderTargets((UINT)colorTargets.size(), rtvs);
		}
		m_pContext->FlushResourceBarriers();
	}

	void DXRHICommandContext::SetViewport(const RHI::Viewport& viewport)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics);
		Graphics().SetViewport(viewport.x, viewport.y, viewport.width, viewport.height, viewport.minDepth, viewport.maxDepth);
	}

	void DXRHICommandContext::SetScissor(const RHI::Rect& rect)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics);
		Graphics().SetScissor((UINT)rect.left, (UINT)rect.top, (UINT)rect.right, (UINT)rect.bottom);
	}

	void DXRHICommandContext::SetPrimitiveTopology(RHI::PrimitiveTopology topology)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics);
		Graphics().SetPrimitiveTopology(ToDXPrimitiveTopology(topology));
	}

	void DXRHICommandContext::SetStencilRef(uint32 stencilRef)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics);
		Graphics().SetStencilRef(stencilRef);
	}

	void DXRHICommandContext::SetBlendFactor(const float factor[4])
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics);
		m_pContext->GetCommandList()->OMSetBlendFactor(factor);
	}

	// ================================================== Bindings ==================================================
	void DXRHICommandContext::SetPushConstants(uint32 parameterIndex, uint32 num32BitValues, const void* pData, uint32 destOffsetIn32BitValues)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		ID3D12GraphicsCommandList* pList = m_pContext->GetCommandList();
		if (m_IsComputeBound)
			pList->SetComputeRoot32BitConstants(parameterIndex, num32BitValues, pData, destOffsetIn32BitValues);
		else
			pList->SetGraphicsRoot32BitConstants(parameterIndex, num32BitValues, pData, destOffsetIn32BitValues);
	}

	void DXRHICommandContext::SetConstantBuffer(uint32 parameterIndex, RHI::Buffer& buffer, uint64 offset)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		RS_RHI_VERIFY_VOID(offset % 256 == 0, "SetConstantBuffer: offset {} into '{}' must be a multiple of 256.", offset, buffer.GetName());
		DXRHIBufferResource& resource = ToDX(buffer).GetDXResource();
		if (buffer.GetDesc().memoryType == RHI::MemoryType::GPU)
			m_pContext->TransitionResource(resource, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
		const D3D12_GPU_VIRTUAL_ADDRESS address = resource.GetGpuVirtualAddress() + offset;
		if (m_IsComputeBound)
			Compute().SetConstantBuffer(parameterIndex, address);
		else
			Graphics().SetConstantBuffer(parameterIndex, address);
	}

	void DXRHICommandContext::SetBufferSRV(uint32 parameterIndex, RHI::Buffer& buffer, uint64 offset)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		DXRHIBufferResource& resource = ToDX(buffer).GetDXResource();
		if (buffer.GetDesc().memoryType == RHI::MemoryType::GPU)
			m_pContext->TransitionResource(resource, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		if (m_IsComputeBound)
			Compute().SetBufferSRV(parameterIndex, resource, offset);
		else
			Graphics().SetBufferSRV(parameterIndex, resource, offset);
	}

	void DXRHICommandContext::SetBufferUAV(uint32 parameterIndex, RHI::Buffer& buffer, uint64 offset)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		DXRHIBufferResource& resource = ToDX(buffer).GetDXResource();
		m_pContext->TransitionResource(resource, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		if (m_IsComputeBound)
			Compute().SetBufferUAV(parameterIndex, resource, offset);
		else
			Graphics().SetBufferUAV(parameterIndex, resource, offset);
	}

	void DXRHICommandContext::SetDynamicConstantBuffer(uint32 parameterIndex, uint64 sizeInBytes, const void* pData)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		RS_RHI_VERIFY_VOID(pData != nullptr && sizeInBytes > 0, "SetDynamicConstantBuffer: no data.");
		const D3D12_GPU_VIRTUAL_ADDRESS address = UploadTemporary(pData, sizeInBytes, D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
		if (m_IsComputeBound)
			Compute().SetConstantBuffer(parameterIndex, address);
		else
			Graphics().SetConstantBuffer(parameterIndex, address);
	}

	void DXRHICommandContext::SetDynamicBufferSRV(uint32 parameterIndex, uint64 sizeInBytes, const void* pData)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		RS_RHI_VERIFY_VOID(pData != nullptr && sizeInBytes > 0, "SetDynamicBufferSRV: no data.");
		const D3D12_GPU_VIRTUAL_ADDRESS address = UploadTemporary(pData, sizeInBytes, 16);
		ID3D12GraphicsCommandList* pList = m_pContext->GetCommandList();
		if (m_IsComputeBound)
			pList->SetComputeRootShaderResourceView(parameterIndex, address);
		else
			pList->SetGraphicsRootShaderResourceView(parameterIndex, address);
	}

	void DXRHICommandContext::SetShaderResource(uint32 parameterIndex, uint32 offset, RHI::Texture& texture)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		DXRHITextureResource& resource = ToDX(texture).GetDXResource();
		RS_RHI_VERIFY_VOID(resource.HasSRV(), "SetShaderResource: '{}' has no SRV (TextureUsage::ShaderResource).", texture.GetName());
		m_pContext->TransitionResource(resource, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		if (m_IsComputeBound)
			Compute().SetDynamicDescriptor(parameterIndex, offset, resource.GetSRV());
		else
			Graphics().SetDynamicDescriptor(parameterIndex, offset, resource.GetSRV());
	}

	void DXRHICommandContext::SetShaderResource(uint32 parameterIndex, uint32 offset, RHI::Buffer& buffer)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		DXRHIBufferResource& resource = ToDX(buffer).GetDXResource();
		RS_RHI_VERIFY_VOID(resource.HasSRV(), "SetShaderResource: '{}' has no SRV (BufferUsage::ShaderResource).", buffer.GetName());
		if (buffer.GetDesc().memoryType == RHI::MemoryType::GPU)
			m_pContext->TransitionResource(resource, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		if (m_IsComputeBound)
			Compute().SetDynamicDescriptor(parameterIndex, offset, resource.GetSRV());
		else
			Graphics().SetDynamicDescriptor(parameterIndex, offset, resource.GetSRV());
	}

	void DXRHICommandContext::SetUnorderedAccess(uint32 parameterIndex, uint32 offset, RHI::Texture& texture)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		DXRHITextureResource& resource = ToDX(texture).GetDXResource();
		RS_RHI_VERIFY_VOID(resource.HasUAV(), "SetUnorderedAccess: '{}' has no UAV (TextureUsage::UnorderedAccess).", texture.GetName());
		m_pContext->TransitionResource(resource, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		if (m_IsComputeBound)
			Compute().SetDynamicDescriptor(parameterIndex, offset, resource.GetUAV());
		else
			Graphics().SetDynamicDescriptor(parameterIndex, offset, resource.GetUAV());
	}

	void DXRHICommandContext::SetUnorderedAccess(uint32 parameterIndex, uint32 offset, RHI::Buffer& buffer)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		DXRHIBufferResource& resource = ToDX(buffer).GetDXResource();
		RS_RHI_VERIFY_VOID(resource.HasUAV(), "SetUnorderedAccess: '{}' has no UAV (BufferUsage::UnorderedAccess).", buffer.GetName());
		m_pContext->TransitionResource(resource, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		if (m_IsComputeBound)
			Compute().SetDynamicDescriptor(parameterIndex, offset, resource.GetUAVHandle());
		else
			Graphics().SetDynamicDescriptor(parameterIndex, offset, resource.GetUAVHandle());
	}

	void DXRHICommandContext::SetSampler(uint32 parameterIndex, uint32 offset, RHI::Sampler& sampler)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		const D3D12_CPU_DESCRIPTOR_HANDLE handle = static_cast<DXRHISampler&>(sampler).GetHandle();
		if (m_IsComputeBound)
			Compute().SetDynamicSampler(parameterIndex, offset, handle);
		else
			Graphics().SetDynamicSampler(parameterIndex, offset, handle);
	}

	// ================================================== Geometry ==================================================
	void DXRHICommandContext::SetVertexBuffer(uint32 slot, RHI::Buffer& buffer, uint64 offsetInBytes)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics);
		RS_RHI_VERIFY_VOID(HasAnyFlag(buffer.GetDesc().usage, RHI::BufferUsage::Vertex) || buffer.GetDesc().memoryType == RHI::MemoryType::Upload,
			"SetVertexBuffer: '{}' was not created with BufferUsage::Vertex.", buffer.GetName());
		RS_RHI_VERIFY_VOID(offsetInBytes < buffer.GetSize(), "SetVertexBuffer: offset {} is past the end of '{}'.", offsetInBytes, buffer.GetName());
		DXRHIBufferResource& resource = ToDX(buffer).GetDXResource();
		if (buffer.GetDesc().memoryType == RHI::MemoryType::GPU)
			m_pContext->TransitionResource(resource, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
		Graphics().SetVertexBuffer(slot, resource.VertexBufferView((size_t)offsetInBytes, (uint32_t)(buffer.GetSize() - offsetInBytes), buffer.GetDesc().elementSize));
	}

	void DXRHICommandContext::SetIndexBuffer(RHI::Buffer& buffer, uint64 offsetInBytes)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics);
		const uint32 elementSize = buffer.GetDesc().elementSize;
		RS_RHI_VERIFY_VOID(elementSize == 2 || elementSize == 4, "SetIndexBuffer: '{}' has element size {}, must be 2 (uint16) or 4 (uint32).", buffer.GetName(), elementSize);
		RS_RHI_VERIFY_VOID(offsetInBytes < buffer.GetSize(), "SetIndexBuffer: offset {} is past the end of '{}'.", offsetInBytes, buffer.GetName());
		DXRHIBufferResource& resource = ToDX(buffer).GetDXResource();
		if (buffer.GetDesc().memoryType == RHI::MemoryType::GPU)
			m_pContext->TransitionResource(resource, D3D12_RESOURCE_STATE_INDEX_BUFFER);
		Graphics().SetIndexBuffer(resource.IndexBufferView((size_t)offsetInBytes, (uint32_t)(buffer.GetSize() - offsetInBytes), elementSize == 4));
	}

	void DXRHICommandContext::SetDynamicVertexBuffer(uint32 slot, uint64 vertexCount, uint32 vertexStride, const void* pData)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics);
		RS_RHI_VERIFY_VOID(pData != nullptr && vertexCount > 0 && vertexStride > 0, "SetDynamicVertexBuffer: no data.");
		const uint64 size = vertexCount * vertexStride;
		D3D12_VERTEX_BUFFER_VIEW view = {};
		view.BufferLocation = UploadTemporary(pData, size, 16);
		view.SizeInBytes = (UINT)size;
		view.StrideInBytes = vertexStride;
		Graphics().SetVertexBuffer(slot, view);
	}

	void DXRHICommandContext::SetDynamicIndexBuffer(uint64 indexCount, RHI::IndexFormat format, const void* pData)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics);
		RS_RHI_VERIFY_VOID(pData != nullptr && indexCount > 0, "SetDynamicIndexBuffer: no data.");
		const uint32 indexSize = format == RHI::IndexFormat::UInt32 ? 4 : 2;
		const uint64 size = indexCount * indexSize;
		D3D12_INDEX_BUFFER_VIEW view = {};
		view.BufferLocation = UploadTemporary(pData, size, 16);
		view.SizeInBytes = (UINT)size;
		view.Format = indexSize == 4 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT;
		Graphics().SetIndexBuffer(view);
	}

	// ================================================== Draw & dispatch ==================================================
	void DXRHICommandContext::Draw(uint32 vertexCount, uint32 startVertex)
	{
		DrawInstanced(vertexCount, 1, startVertex, 0);
	}

	void DXRHICommandContext::DrawIndexed(uint32 indexCount, uint32 startIndex, int32 baseVertex)
	{
		DrawIndexedInstanced(indexCount, 1, startIndex, baseVertex, 0);
	}

	void DXRHICommandContext::DrawInstanced(uint32 vertexCountPerInstance, uint32 instanceCount, uint32 startVertex, uint32 startInstance)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics);
		if (!CheckPipelineBound(__FUNCTION__, false))
			return;
		Graphics().DrawInstanced(vertexCountPerInstance, instanceCount, startVertex, startInstance);
	}

	void DXRHICommandContext::DrawIndexedInstanced(uint32 indexCountPerInstance, uint32 instanceCount, uint32 startIndex, int32 baseVertex, uint32 startInstance)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics);
		if (!CheckPipelineBound(__FUNCTION__, false))
			return;
		Graphics().DrawIndexedInstanced(indexCountPerInstance, instanceCount, startIndex, baseVertex, startInstance);
	}

	void DXRHICommandContext::DrawIndirect(RHI::Buffer& argumentBuffer, uint64 argumentOffset)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics);
		if (!CheckPipelineBound(__FUNCTION__, false))
			return;
		RS_RHI_VERIFY_VOID(HasAnyFlag(argumentBuffer.GetDesc().usage, RHI::BufferUsage::IndirectArgs), "DrawIndirect: '{}' was not created with BufferUsage::IndirectArgs.", argumentBuffer.GetName());
		DXRHIBufferResource& resource = ToDX(argumentBuffer).GetDXResource();
		m_pContext->TransitionResource(resource, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
		Graphics().ExecuteIndirect(DXRenderCore::DrawIndirectCommandSignature, resource, argumentOffset);
	}

	void DXRHICommandContext::Dispatch(uint32 groupCountX, uint32 groupCountY, uint32 groupCountZ)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		if (!CheckPipelineBound(__FUNCTION__, true))
			return;
		RS_RHI_VERIFY_VOID(groupCountX > 0 && groupCountY > 0 && groupCountZ > 0, "Dispatch: group counts must be > 0 ({}, {}, {}).", groupCountX, groupCountY, groupCountZ);
		Compute().Dispatch(groupCountX, groupCountY, groupCountZ);
	}

	void DXRHICommandContext::DispatchIndirect(RHI::Buffer& argumentBuffer, uint64 argumentOffset)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		if (!CheckPipelineBound(__FUNCTION__, true))
			return;
		RS_RHI_VERIFY_VOID(HasAnyFlag(argumentBuffer.GetDesc().usage, RHI::BufferUsage::IndirectArgs), "DispatchIndirect: '{}' was not created with BufferUsage::IndirectArgs.", argumentBuffer.GetName());
		DXRHIBufferResource& resource = ToDX(argumentBuffer).GetDXResource();
		m_pContext->TransitionResource(resource, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
		Compute().ExecuteIndirect(DXRenderCore::DispatchIndirectCommandSignature, resource, argumentOffset);
	}

	// ================================================ Ray tracing ================================================
	void DXRHICommandContext::BuildAccelerationStructure(const RHI::AccelerationStructureInputs& inputs, RHI::Buffer& dest, RHI::Buffer& scratch, uint64 scratchOffset)
	{
		WriteAccelerationStructure(inputs, nullptr, dest, scratch, scratchOffset);
	}

	void DXRHICommandContext::UpdateAccelerationStructure(const RHI::AccelerationStructureInputs& inputs, RHI::Buffer& source, RHI::Buffer& dest, RHI::Buffer& scratch, uint64 scratchOffset)
	{
		WriteAccelerationStructure(inputs, &source, dest, scratch, scratchOffset);
	}

	void DXRHICommandContext::WriteAccelerationStructure(const RHI::AccelerationStructureInputs& inputs, RHI::Buffer* pSource, RHI::Buffer& dest, RHI::Buffer& scratch, uint64 scratchOffset)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		RS_RHI_VERIFY_VOID(RHI::GetDevice()->GetCapabilities().supportsRaytracing, "Acceleration structures: the device does not support ray tracing.");
		RS_RHI_VERIFY_VOID(HasAnyFlag(dest.GetDesc().usage, RHI::BufferUsage::AccelerationStructure),
			"Acceleration structures: '{}' was not created with BufferDesc::AccelerationStructure.", dest.GetName());
		RS_RHI_VERIFY_VOID(HasAnyFlag(scratch.GetDesc().usage, RHI::BufferUsage::UnorderedAccess) && scratch.GetDesc().memoryType == RHI::MemoryType::GPU,
			"Acceleration structures: the scratch buffer '{}' needs UnorderedAccess usage in GPU memory.", scratch.GetName());
		RS_RHI_VERIFY_VOID(scratchOffset % D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT == 0, "Acceleration structures: the scratch offset {} is not a multiple of 256.", scratchOffset);
		const bool topLevel = inputs.type == RHI::AccelerationStructureType::TopLevel;
		RS_RHI_VERIFY_VOID(topLevel || !inputs.triangles.empty(), "Acceleration structures: bottom level structure '{}' has no triangles.", dest.GetName());
		RS_RHI_VERIFY_VOID(!topLevel || inputs.instanceCount == 0 || inputs.pInstances, "Acceleration structures: top level structure '{}' has {} instances but no instance buffer.", dest.GetName(), inputs.instanceCount);
		RS_RHI_VERIFY_VOID(!topLevel || inputs.instanceOffset % 16 == 0, "Acceleration structures: the instance offset {} is not a multiple of 16.", inputs.instanceOffset);
		RS_RHI_VERIFY_VOID(!topLevel || !inputs.pInstances || inputs.instanceOffset + (uint64)inputs.instanceCount * sizeof(RHI::RaytracingInstance) <= inputs.pInstances->GetSize(),
			"Acceleration structures: '{}' is too small for {} instances.", inputs.pInstances ? inputs.pInstances->GetName() : "", inputs.instanceCount);

		if (pSource)
		{
			RS_RHI_VERIFY_VOID(HasAnyFlag(inputs.flags, RHI::AccelerationStructureFlags::AllowUpdate), "UpdateAccelerationStructure: '{}' needs AllowUpdate, and '{}' to be built with it.", dest.GetName(), pSource->GetName());
			RS_RHI_VERIFY_VOID(HasAnyFlag(pSource->GetDesc().usage, RHI::BufferUsage::AccelerationStructure), "UpdateAccelerationStructure: the source '{}' is not an acceleration structure.", pSource->GetName());
		}
		const RHI::AccelerationStructureSizes sizes = RHI::GetDevice()->GetAccelerationStructureSizes(inputs);
		const uint64 scratchSize = pSource ? sizes.updateScratchSize : sizes.scratchSize;
		RS_RHI_VERIFY_VOID(sizes.resultSize <= dest.GetSize(), "Acceleration structures: '{}' has {} bytes, the structure needs {}.", dest.GetName(), dest.GetSize(), sizes.resultSize);
		RS_RHI_VERIFY_VOID(scratchOffset + scratchSize <= scratch.GetSize(), "Acceleration structures: '{}' has {} bytes from offset {}, the build needs {}.",
			scratch.GetName(), scratch.GetSize() - std::min(scratch.GetSize(), scratchOffset), scratchOffset, scratchSize);

		// The inputs are read as non pixel shader resources (upload memory is always readable).
		auto requireInput = [&](RHI::Buffer* pBuffer)
			{
				if (pBuffer && pBuffer->GetDesc().memoryType == RHI::MemoryType::GPU)
					m_pContext->TransitionResource(ToDX(*pBuffer).GetDXResource(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			};
		for (const RHI::RaytracingTriangles& triangles : inputs.triangles)
		{
			requireInput(triangles.pVertices);
			requireInput(triangles.pIndices);
		}
		requireInput(inputs.pInstances);
		DXRHIBufferResource& destResource = ToDX(dest).GetDXResource();
		DXRHIBufferResource& scratchResource = ToDX(scratch).GetDXResource();
		m_pContext->TransitionResource(destResource, D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
		m_pContext->TransitionResource(scratchResource, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		// Earlier reads of the structure (a rebuild) and earlier uses of the scratch memory finish first.
		if (pSource && pSource != &dest)
			m_pContext->TransitionResource(ToDX(*pSource).GetDXResource(), D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
		m_pContext->InsertUAVBarrier(destResource);
		m_pContext->InsertUAVBarrier(scratchResource);
		m_pContext->FlushResourceBarriers();

		Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> pList;
		if (FAILED(m_pContext->GetCommandList()->QueryInterface(IID_PPV_ARGS(&pList))))
		{
			RS_RHI_LOG_ERROR("Acceleration structures: the command list has no ID3D12GraphicsCommandList4 interface.");
			return;
		}
		DXAccelerationStructureInputs dxInputs;
		ToDXAccelerationStructureInputs(inputs, dxInputs);
		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc = {};
		desc.Inputs = dxInputs.inputs;
		desc.DestAccelerationStructureData = dest.GetGPUAddress();
		if (pSource)
		{
			desc.Inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;
			desc.SourceAccelerationStructureData = pSource->GetGPUAddress();
		}
		desc.ScratchAccelerationStructureData = scratch.GetGPUAddress() + scratchOffset;
		pList->BuildRaytracingAccelerationStructure(&desc, 0, nullptr);

		// The structure can be read, and the scratch memory reused, by the next command.
		m_pContext->InsertUAVBarrier(destResource);
		m_pContext->InsertUAVBarrier(scratchResource, true);
	}

	// ================================================== Queries ==================================================
	void DXRHICommandContext::BeginQuery(RHI::QueryHeap& heap, uint32 index)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		RS_RHI_VERIFY_VOID(heap.GetDesc().type != RHI::QueryType::Timestamp, "BeginQuery: timestamp queries have no begin. Use WriteTimestamp.");
		RS_RHI_VERIFY_VOID(index < heap.GetDesc().count, "BeginQuery: index {} is out of range for '{}' ({} queries).", index, heap.GetDesc().name, heap.GetDesc().count);
		m_pContext->GetCommandList()->BeginQuery(static_cast<DXRHIQueryHeap&>(heap).GetHeap(), ToDXQueryType(heap.GetDesc().type), index);
	}

	void DXRHICommandContext::EndQuery(RHI::QueryHeap& heap, uint32 index)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		RS_RHI_VERIFY_VOID(index < heap.GetDesc().count, "EndQuery: index {} is out of range for '{}' ({} queries).", index, heap.GetDesc().name, heap.GetDesc().count);
		m_pContext->GetCommandList()->EndQuery(static_cast<DXRHIQueryHeap&>(heap).GetHeap(), ToDXQueryType(heap.GetDesc().type), index);
	}

	void DXRHICommandContext::WriteTimestamp(RHI::QueryHeap& heap, uint32 index)
	{
		DX_RHI_CHECK_OPEN();
		const RHI::QueryType type = heap.GetDesc().type;
		const bool copy = GetQueueType() == RHI::QueueType::Copy;
		RS_RHI_VERIFY_VOID(type == (copy ? RHI::QueryType::CopyQueueTimestamp : RHI::QueryType::Timestamp),
			"WriteTimestamp: '{}' is not a {} heap, which the {} queue needs.", heap.GetDesc().name,
			copy ? "CopyQueueTimestamp" : "Timestamp", RHI::ToString(GetQueueType()));
		RS_RHI_VERIFY_VOID(index < heap.GetDesc().count, "WriteTimestamp: index {} is out of range for '{}' ({} queries).", index, heap.GetDesc().name, heap.GetDesc().count);
		m_pContext->GetCommandList()->EndQuery(static_cast<DXRHIQueryHeap&>(heap).GetHeap(), D3D12_QUERY_TYPE_TIMESTAMP, index);
	}

	void DXRHICommandContext::ResolveQueries(RHI::QueryHeap& heap, uint32 startIndex, uint32 count, RHI::Buffer& dest, uint64 destOffset)
	{
		DX_RHI_CHECK_OPEN();
		if (heap.GetDesc().type == RHI::QueryType::CopyQueueTimestamp)
		{
			DX_RHI_CHECK_QUEUE(QueueCopy);
		}
		else
		{
			DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		}
		RS_RHI_VERIFY_VOID(startIndex + count <= heap.GetDesc().count, "ResolveQueries: range [{}, {}) is out of range for '{}' ({} queries).", startIndex, startIndex + count, heap.GetDesc().name, heap.GetDesc().count);
		RS_RHI_VERIFY_VOID(destOffset % 8 == 0, "ResolveQueries: the destination offset must be a multiple of 8.");
		RS_RHI_VERIFY_VOID(destOffset + count * sizeof(uint64) <= dest.GetSize(), "ResolveQueries: '{}' is too small for {} results.", dest.GetName(), count);
		DXRHIBufferResource& resource = ToDX(dest).GetDXResource();
		if (dest.GetDesc().memoryType == RHI::MemoryType::GPU)
			m_pContext->TransitionResource(resource, D3D12_RESOURCE_STATE_COPY_DEST, true);
		m_pContext->GetCommandList()->ResolveQueryData(static_cast<DXRHIQueryHeap&>(heap).GetHeap(), ToDXQueryType(heap.GetDesc().type),
			startIndex, count, resource.GetResource(), destOffset);
	}

	// ================================================== Mips ==================================================
	void DXRHICommandContext::GenerateMips(RHI::Texture& texture)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		DXRHITextureResource& resource = ToDX(texture).GetDXResource();
		const RHI::TextureDesc& desc = texture.GetDesc();
		if (resource.GetMipCount() <= 1)
		{
			RS_RHI_LOG_WARNING("GenerateMips: '{}' has only one mip, nothing to do.", texture.GetName());
			return;
		}
		RS_RHI_VERIFY_VOID(resource.HasUAV() && resource.HasSRV(), "GenerateMips: '{}' needs TextureUsage::ShaderResource and TextureUsage::UnorderedAccess.", texture.GetName());
		RS_RHI_VERIFY_VOID(desc.dimension == RHI::TextureDimension::Texture2D, "GenerateMips: only 2D textures are supported ('{}').", texture.GetName());

		RS_RHI_SCOPED_EVENT(*this, "Generate Mips: " + texture.GetName());

		DXComputeContext& context = Compute();
		context.SetRootSignature(DXRenderCore::GetCommonRootSignature());
		context.TransitionResource(resource, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		context.SetDynamicDescriptor(1, 0, resource.GetSRV());

		const uint32 numMips = resource.GetMipCount() - 1;
		const bool isSRGB = IsSRGBFormat(desc.format);
		for (uint32 topMip = 0; topMip < numMips; )
		{
			const uint32 srcWidth = std::max(1u, desc.width >> topMip);
			const uint32 srcHeight = std::max(1u, desc.height >> topMip);
			const uint32 dstWidth = std::max(1u, srcWidth >> 1);
			const uint32 dstHeight = std::max(1u, srcHeight >> 1);

			// Odd sizes need the slower 4 tap filter.
			const uint32 nonPowerOfTwo = (srcWidth & 1) | ((srcHeight & 1) << 1);
			context.SetPipelineState(isSRGB ? DXRenderCore::GenerateMipsGammaPSO[nonPowerOfTwo] : DXRenderCore::GenerateMipsLinearPSO[nonPowerOfTwo]);

			// Up to 4 mips per dispatch, as long as each level halves exactly.
			unsigned long additionalMips = 0;
			_BitScanForward(&additionalMips, (dstWidth == 1 ? dstHeight : dstWidth) | (dstHeight == 1 ? dstWidth : dstHeight));
			uint32 mipsThisPass = 1 + std::min(3u, (uint32)additionalMips);
			mipsThisPass = std::min(mipsThisPass, numMips - topMip);

			context.SetConstants(0, topMip, mipsThisPass, 1.0f / dstWidth, 1.0f / dstHeight);
			context.SetDynamicDescriptors(2, 0, mipsThisPass, resource.GetUAVs() + topMip + 1);
			context.Dispatch2D(dstWidth, dstHeight);
			context.InsertUAVBarrier(resource);

			topMip += mipsThisPass;
		}

		context.TransitionResource(resource, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

		// The common root signature replaced the user's. Rebind the user's pipeline, if any.
		if (m_IsComputeBound && m_pComputePipeline)
			SetPipeline(*m_pComputePipeline);
		else if (!m_IsComputeBound && m_pGraphicsPipeline)
			SetPipeline(*m_pGraphicsPipeline);
		else
			m_IsComputeBound = true;
	}

	// ================================================== Experimental ==================================================
	void DXRHICommandContext::SetPredication(RHI::Buffer* pBuffer, uint64 offset, RHI::Experimental::PredicationOp op)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		if (!pBuffer)
		{
			m_pContext->SetPredication(nullptr, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
			return;
		}
		DXRHIBufferResource& resource = ToDX(*pBuffer).GetDXResource();
		m_pContext->TransitionResource(resource, D3D12_RESOURCE_STATE_PREDICATION, true);
		m_pContext->SetPredication(resource.GetResource(), offset,
			op == RHI::Experimental::PredicationOp::EqualZero ? D3D12_PREDICATION_OP_EQUAL_ZERO : D3D12_PREDICATION_OP_NOT_EQUAL_ZERO);
	}

	void DXRHICommandContext::AliasingBarrier(RHI::Resource* pBefore, RHI::Resource* pAfter)
	{
		DX_RHI_CHECK_OPEN();
		RS_RHI_VERIFY_VOID(pBefore && pAfter, "AliasingBarrier: both resources must be given.");
		m_pContext->InsertAliasBarrier(ToDXResource(*pBefore), ToDXResource(*pAfter));
	}

	void DXRHICommandContext::ExecuteIndirect(RHI::Experimental::CommandSignature& signature, RHI::Buffer& argumentBuffer, uint64 argumentOffset,
		uint32 maxCommands, RHI::Buffer* pCountBuffer, uint64 countOffset)
	{
		DX_RHI_CHECK_OPEN();
		DX_RHI_CHECK_QUEUE(QueueGraphics | QueueCompute);
		DXRHIBufferResource& args = ToDX(argumentBuffer).GetDXResource();
		DXRHIBufferResource* pCount = pCountBuffer ? &ToDX(*pCountBuffer).GetDXResource() : nullptr;
		m_pContext->TransitionResource(args, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
		if (pCount)
			m_pContext->TransitionResource(*pCount, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);

		DXCommandSignature& dxSignature = static_cast<DXRHICommandSignature&>(signature).GetSignature();
		if (m_IsComputeBound)
			Compute().ExecuteIndirect(dxSignature, args, argumentOffset, maxCommands, pCount, countOffset);
		else
			Graphics().ExecuteIndirect(dxSignature, args, argumentOffset, maxCommands, pCount, countOffset);
	}

	void* DXRHICommandContext::GetNativeCommandList()
	{
		DX_RHI_CHECK_OPEN(nullptr);
		return m_pContext->GetCommandList();
	}
}
