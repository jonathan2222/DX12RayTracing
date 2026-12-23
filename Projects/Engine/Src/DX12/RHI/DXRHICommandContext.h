#pragma once

#include "Graphics/RHI/RHICommandContext.h"
#include "Graphics/RHI/RHIExperimental.h"

#include "DX12/Final/DXCommandContext.h"

namespace RS::DX12
{
	class DXRHIGraphicsPipeline;
	class DXRHIComputePipeline;

	// Wraps a pooled MiniEngine command context. The wrapped context is returned to the pool when Finish is called.
	class DXRHICommandContext : public RHI::CommandContext, public RHI::Experimental::ExperimentalCommandContext
	{
	public:
		DXRHICommandContext(const std::string& name, RHI::QueueType queueType, RHI::StateTracking stateTracking);
		~DXRHICommandContext() override;

		uint64 Flush(bool waitForCompletion = false) override;
		uint64 Finish(bool waitForCompletion = false) override;
		void AddQueueWait(uint64 fenceValue) override;

		// Debug
		void BeginEvent(const std::string& name) override;
		void EndEvent() override;
		void SetMarker(const std::string& name) override;

		// Barriers
		void Transition(RHI::Resource& resource, RHI::ResourceState newState, bool flushImmediate = false) override;
		void Barrier(RHI::Resource& resource, RHI::ResourceState before, RHI::ResourceState after, bool flushImmediate = false) override;
		void RequireState(RHI::Resource& resource, RHI::ResourceState state) override;
		void UAVBarrier(RHI::Resource& resource, bool flushImmediate = false) override;
		void FlushBarriers() override;

		// Copies
		void CopyBuffer(RHI::Buffer& dest, RHI::Buffer& src) override;
		void CopyBufferRegion(RHI::Buffer& dest, uint64 destOffset, RHI::Buffer& src, uint64 srcOffset, uint64 numBytes) override;
		void CopyTexture(RHI::Texture& dest, RHI::Texture& src) override;
		void UpdateBuffer(RHI::Buffer& dest, uint64 destOffset, const void* pData, uint64 numBytes) override;
		void UpdateTexture(RHI::Texture& dest, const RHI::TextureData* pData, uint32 subresourceCount) override;
		void FillBuffer(RHI::Buffer& dest, uint64 destOffset, uint32 value, uint64 numBytes) override;
		uint64 ReadbackTexture(RHI::Buffer& readbackBuffer, RHI::Texture& src) override;

		// Clears
		void ClearColor(RHI::Texture& target) override;
		void ClearColor(RHI::Texture& target, const float color[4], const RHI::Rect* pRect = nullptr) override;
		void ClearDepth(RHI::Texture& target) override;
		void ClearStencil(RHI::Texture& target) override;
		void ClearDepthAndStencil(RHI::Texture& target) override;
		void ClearUAV(RHI::Buffer& target) override;
		void ClearUAV(RHI::Texture& target) override;

		// State
		void SetPipeline(RHI::GraphicsPipeline& pipeline) override;
		void SetPipeline(RHI::ComputePipeline& pipeline) override;
		void SetRenderTargets(std::span<RHI::Texture* const> colorTargets, RHI::Texture* pDepthTarget = nullptr, bool depthReadOnly = false) override;
		void SetViewport(const RHI::Viewport& viewport) override;
		void SetScissor(const RHI::Rect& rect) override;
		void SetPrimitiveTopology(RHI::PrimitiveTopology topology) override;
		void SetStencilRef(uint32 stencilRef) override;
		void SetBlendFactor(const float factor[4]) override;

		// Bindings
		void SetPushConstants(uint32 parameterIndex, uint32 num32BitValues, const void* pData, uint32 destOffsetIn32BitValues = 0) override;
		void SetConstantBuffer(uint32 parameterIndex, RHI::Buffer& buffer, uint64 offset = 0) override;
		void SetBufferSRV(uint32 parameterIndex, RHI::Buffer& buffer, uint64 offset = 0) override;
		void SetBufferUAV(uint32 parameterIndex, RHI::Buffer& buffer, uint64 offset = 0) override;
		void SetDynamicConstantBuffer(uint32 parameterIndex, uint64 sizeInBytes, const void* pData) override;
		void SetDynamicBufferSRV(uint32 parameterIndex, uint64 sizeInBytes, const void* pData) override;
		void SetShaderResource(uint32 parameterIndex, uint32 offset, RHI::Texture& texture) override;
		void SetShaderResource(uint32 parameterIndex, uint32 offset, RHI::Buffer& buffer) override;
		void SetUnorderedAccess(uint32 parameterIndex, uint32 offset, RHI::Texture& texture) override;
		void SetUnorderedAccess(uint32 parameterIndex, uint32 offset, RHI::Buffer& buffer) override;
		void SetSampler(uint32 parameterIndex, uint32 offset, RHI::Sampler& sampler) override;

		// Geometry
		void SetVertexBuffer(uint32 slot, RHI::Buffer& buffer, uint64 offsetInBytes = 0) override;
		void SetIndexBuffer(RHI::Buffer& buffer, uint64 offsetInBytes = 0) override;
		void SetDynamicVertexBuffer(uint32 slot, uint64 vertexCount, uint32 vertexStride, const void* pData) override;
		void SetDynamicIndexBuffer(uint64 indexCount, RHI::IndexFormat format, const void* pData) override;

		// Draw & dispatch
		void Draw(uint32 vertexCount, uint32 startVertex = 0) override;
		void DrawIndexed(uint32 indexCount, uint32 startIndex = 0, int32 baseVertex = 0) override;
		void DrawInstanced(uint32 vertexCountPerInstance, uint32 instanceCount, uint32 startVertex = 0, uint32 startInstance = 0) override;
		void DrawIndexedInstanced(uint32 indexCountPerInstance, uint32 instanceCount, uint32 startIndex = 0, int32 baseVertex = 0, uint32 startInstance = 0) override;
		void DrawIndirect(RHI::Buffer& argumentBuffer, uint64 argumentOffset = 0) override;
		void Dispatch(uint32 groupCountX = 1, uint32 groupCountY = 1, uint32 groupCountZ = 1) override;
		void DispatchIndirect(RHI::Buffer& argumentBuffer, uint64 argumentOffset = 0) override;

		// Ray tracing
		void BuildAccelerationStructure(const RHI::AccelerationStructureInputs& inputs, RHI::Buffer& dest, RHI::Buffer& scratch, uint64 scratchOffset = 0) override;
		void UpdateAccelerationStructure(const RHI::AccelerationStructureInputs& inputs, RHI::Buffer& source, RHI::Buffer& dest, RHI::Buffer& scratch, uint64 scratchOffset = 0) override;

		// Queries
		void BeginQuery(RHI::QueryHeap& heap, uint32 index) override;
		void EndQuery(RHI::QueryHeap& heap, uint32 index) override;
		void WriteTimestamp(RHI::QueryHeap& heap, uint32 index) override;
		void ResolveQueries(RHI::QueryHeap& heap, uint32 startIndex, uint32 count, RHI::Buffer& dest, uint64 destOffset = 0) override;

		void GenerateMips(RHI::Texture& texture) override;

		RHI::Experimental::ExperimentalCommandContext* GetExperimental() override { return this; }

		// Experimental
		void SetPredication(RHI::Buffer* pBuffer, uint64 offset, RHI::Experimental::PredicationOp op) override;
		void AliasingBarrier(RHI::Resource* pBefore, RHI::Resource* pAfter) override;
		void ExecuteIndirect(RHI::Experimental::CommandSignature& signature, RHI::Buffer& argumentBuffer, uint64 argumentOffset = 0,
			uint32 maxCommands = 1, RHI::Buffer* pCountBuffer = nullptr, uint64 countOffset = 0) override;
		void* GetNativeCommandList() override;

		// DX12 only, used by the swap chain.
		DXGraphicsContext& GetDXGraphicsContext();
		DXCommandContext& GetDXContext() { RS_ASSERT(m_pContext, "[DX12] Context '{}' is already finished!", m_Name); return *m_pContext; }
		void MarkFinished() { m_IsFinished = true; m_pContext = nullptr; }

	private:
		// An update of 'pSource', or a build without it.
		void WriteAccelerationStructure(const RHI::AccelerationStructureInputs& inputs, RHI::Buffer* pSource, RHI::Buffer& dest, RHI::Buffer& scratch, uint64 scratchOffset);
		bool CheckOpen(const char* pFunction) const;
		// Bit masks of RHI::QueueType for CheckQueue.
		static constexpr uint32 QueueGraphics = 1u << (uint32)RHI::QueueType::Graphics;
		static constexpr uint32 QueueCompute = 1u << (uint32)RHI::QueueType::Compute;
		static constexpr uint32 QueueCopy = 1u << (uint32)RHI::QueueType::Copy;
		bool CheckQueue(const char* pFunction, uint32 allowedQueues) const;
		bool CheckPipelineBound(const char* pFunction, bool compute) const;
		DXComputeContext& Compute() { return m_pContext->GetComputeContext(); }
		DXGraphicsContext& Graphics() { return m_pContext->GetGraphicsContext(); }
		D3D12_GPU_VIRTUAL_ADDRESS UploadTemporary(const void* pData, uint64 sizeInBytes, uint64 alignment);

	private:
		DXCommandContext* m_pContext = nullptr;
		DXRHIGraphicsPipeline* m_pGraphicsPipeline = nullptr;
		DXRHIComputePipeline* m_pComputePipeline = nullptr;
		bool m_IsComputeBound = false; // The last SetPipeline was a compute pipeline. Bindings go to the compute root signature.
		int32 m_EventDepth = 0;
	};
}
