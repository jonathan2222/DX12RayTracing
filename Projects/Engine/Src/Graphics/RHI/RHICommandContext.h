#pragma once

#include "Graphics/RHI/RHIPipeline.h"
#include <span>

namespace RS::RHI
{
	namespace Experimental { class ExperimentalCommandContext; }

	/*
		Records GPU commands. Get one from Device::BeginCommandContext and submit it with Finish().

		Example:
			auto ctx = RHI::GetDevice()->BeginCommandContext("My Pass");
			ctx->Transition(*pTarget, RHI::ResourceState::RenderTarget);
			ctx->SetRenderTarget(pTarget.get());
			ctx->ClearColor(*pTarget);
			ctx->SetPipeline(*pPipeline);
			ctx->SetViewportAndScissor(0, 0, pTarget->GetWidth(), pTarget->GetHeight());
			ctx->Draw(3);
			ctx->Finish();

		Binding functions take the parameter index in the BindingLayoutDesc of the bound pipeline.
		A context destroyed without Finish() is finished automatically and an error is logged.

		Resource states (see StateTracking in RHITypes.h):
		- Automatic (the default): commands transition the resources they use. Transition can also be called directly.
		- Explicit: every state change is declared with Barrier(resource, before, after). Commands only check.

		Queues: a Graphics context can record everything. A Compute context records compute, copy and clear UAV
		commands. A Copy context records only copies, uploads, readbacks and debug events. Commands that the queue
		cannot run log an error and are skipped. Resources can only be in the states GetQueueResourceStates allows.

		Work on different queues runs in parallel. To make one queue wait for another, pass the fence value of the
		producer's Finish/Flush to AddQueueWait on the consumer:

			auto upload = device->BeginCommandContext("Upload", RHI::QueueType::Copy);
			upload->UpdateBuffer(*pBuffer, 0, data, size);
			const uint64 uploaded = upload->Finish();

			auto ctx = device->BeginCommandContext("Use");
			ctx->AddQueueWait(uploaded);	// The graphics queue waits on the GPU, the CPU does not.
			...
	*/
	class CommandContext
	{
	public:
		virtual ~CommandContext() = default;

		const std::string& GetName() const { return m_Name; }
		QueueType GetQueueType() const { return m_QueueType; }
		StateTracking GetStateTracking() const { return m_StateTracking; }
		bool IsFinished() const { return m_IsFinished; }

		// ------------------------------------------------- Submission -------------------------------------------------
		// Submit the recorded commands and keep recording. Returns a fence value for Device::WaitForFence.
		virtual uint64 Flush(bool waitForCompletion = false) = 0;
		// Submit the recorded commands. The context cannot be used after this. Returns a fence value.
		virtual uint64 Finish(bool waitForCompletion = false) = 0;
		// Before this context's next submitted commands (Flush or Finish) run, its queue waits on the GPU until
		// 'fenceValue' (from any queue) is reached. The CPU does not wait. Waits on this context's own queue, on
		// complete fences and on 0 are skipped, since the queue already runs its work in order.
		virtual void AddQueueWait(uint64 fenceValue) = 0;

		// --------------------------------------------------- Debug ---------------------------------------------------
		// Named regions and markers that show up in RenderDoc, PIX and other GPU debuggers.
		virtual void BeginEvent(const std::string& name) = 0;
		virtual void EndEvent() = 0;
		virtual void SetMarker(const std::string& name) = 0;

		// -------------------------------------------------- Barriers --------------------------------------------------
		// Automatic tracking only: transition from the tracked state to 'newState'. An error with Explicit tracking.
		virtual void Transition(Resource& resource, ResourceState newState, bool flushImmediate = false) = 0;
		// Explicit tracking only: the resource is in 'before' and must be in 'after' for the next commands. 'before'
		// equal to 'after' records no barrier, it only declares the state (for example for a resource the context
		// uses in the state it already has). The states must be valid on this context's queue.
		virtual void Barrier(Resource& resource, ResourceState before, ResourceState after, bool flushImmediate = false) = 0;
		// The next command needs the resource in 'state'. Automatic tracking: transitions it if needed. Explicit
		// tracking: logs an error if no Barrier put it in a compatible state (see IsStateCompatible).
		virtual void RequireState(Resource& resource, ResourceState state) = 0;
		// Wait for all unordered access writes to the resource to finish before the next access.
		virtual void UAVBarrier(Resource& resource, bool flushImmediate = false) = 0;
		virtual void FlushBarriers() = 0;

		// --------------------------------------------------- Copy ---------------------------------------------------
		virtual void CopyBuffer(Buffer& dest, Buffer& src) = 0;
		virtual void CopyBufferRegion(Buffer& dest, uint64 destOffset, Buffer& src, uint64 srcOffset, uint64 numBytes) = 0;
		virtual void CopyTexture(Texture& dest, Texture& src) = 0;
		// Write CPU data into a GPU buffer. The data is copied immediately so pData can be freed after the call.
		virtual void UpdateBuffer(Buffer& dest, uint64 destOffset, const void* pData, uint64 numBytes) = 0;
		// Write CPU data into texture subresources, starting at subresource 0.
		virtual void UpdateTexture(Texture& dest, const TextureData* pData, uint32 subresourceCount) = 0;
		// Fill a buffer region with a repeated 32 bit value. Offset and size must be multiples of 4.
		virtual void FillBuffer(Buffer& dest, uint64 destOffset, uint32 value, uint64 numBytes) = 0;
		// Copy mip 0 of a 2D texture into a readback buffer. Rows are aligned to the value returned (row pitch in bytes).
		virtual uint64 ReadbackTexture(Buffer& readbackBuffer, Texture& src) = 0;

		// --------------------------------------------------- Clear ---------------------------------------------------
		virtual void ClearColor(Texture& target) = 0;										// Uses the texture's clear value.
		virtual void ClearColor(Texture& target, const float color[4], const Rect* pRect = nullptr) = 0;
		virtual void ClearDepth(Texture& target) = 0;
		virtual void ClearStencil(Texture& target) = 0;
		virtual void ClearDepthAndStencil(Texture& target) = 0;
		virtual void ClearUAV(Buffer& target) = 0;
		virtual void ClearUAV(Texture& target) = 0;

		// -------------------------------------------------- Pipeline --------------------------------------------------
		// Also binds the binding layout of the pipeline.
		virtual void SetPipeline(GraphicsPipeline& pipeline) = 0;
		virtual void SetPipeline(ComputePipeline& pipeline) = 0;

		// ------------------------------------------------ Render state ------------------------------------------------
		virtual void SetRenderTargets(std::span<Texture* const> colorTargets, Texture* pDepthTarget = nullptr, bool depthReadOnly = false) = 0;
		void SetRenderTarget(Texture* pColorTarget, Texture* pDepthTarget = nullptr);
		void SetDepthTarget(Texture* pDepthTarget, bool readOnly = false);
		virtual void SetViewport(const Viewport& viewport) = 0;
		virtual void SetScissor(const Rect& rect) = 0;
		void SetViewportAndScissor(uint32 x, uint32 y, uint32 width, uint32 height);
		virtual void SetPrimitiveTopology(PrimitiveTopology topology) = 0;
		virtual void SetStencilRef(uint32 stencilRef) = 0;
		virtual void SetBlendFactor(const float factor[4]) = 0;

		// ----------------------------------------------- Shader bindings -----------------------------------------------
		// Binds a ShaderBindings struct (see RHIShaderBindings.h) for the next draws/dispatches of the bound .rshader
		// pipeline: transitions its resources to the states the shader needs and uploads its values and view indices.
		// Call it after SetPipeline. Resources that are not set are logged and read as zeros by the shader.
		template<typename T>
		void SetBindings(const T& bindings) { SetBindings(ShaderBindingLayout::Get<T>(), &bindings); }
		void SetBindings(const ShaderBindingLayout& layout, const void* pBindings);

		// -------------------------------------------------- Bindings --------------------------------------------------
		// Push constants (parameter must be of type PushConstants).
		virtual void SetPushConstants(uint32 parameterIndex, uint32 num32BitValues, const void* pData, uint32 destOffsetIn32BitValues = 0) = 0;
		template<typename T>
		void SetPushConstants(uint32 parameterIndex, const T& data) { static_assert(sizeof(T) % 4 == 0, "Size must be a multiple of 4 bytes"); SetPushConstants(parameterIndex, sizeof(T) / 4, &data); }

		// Root/inline buffer bindings (parameter must be ConstantBuffer, ShaderResourceBuffer or UnorderedAccessBuffer).
		virtual void SetConstantBuffer(uint32 parameterIndex, Buffer& buffer, uint64 offset = 0) = 0;
		virtual void SetBufferSRV(uint32 parameterIndex, Buffer& buffer, uint64 offset = 0) = 0;
		virtual void SetBufferUAV(uint32 parameterIndex, Buffer& buffer, uint64 offset = 0) = 0;

		// Upload temporary data for this frame and bind it. The data is copied, so pData can be freed after the call.
		virtual void SetDynamicConstantBuffer(uint32 parameterIndex, uint64 sizeInBytes, const void* pData) = 0;
		template<typename T>
		void SetDynamicConstantBuffer(uint32 parameterIndex, const T& data) { SetDynamicConstantBuffer(parameterIndex, sizeof(T), &data); }
		virtual void SetDynamicBufferSRV(uint32 parameterIndex, uint64 sizeInBytes, const void* pData) = 0;

		// Descriptor table bindings (parameter must be a DescriptorTable). 'offset' is the slot in the table.
		virtual void SetShaderResource(uint32 parameterIndex, uint32 offset, Texture& texture) = 0;
		virtual void SetShaderResource(uint32 parameterIndex, uint32 offset, Buffer& buffer) = 0;
		virtual void SetUnorderedAccess(uint32 parameterIndex, uint32 offset, Texture& texture) = 0;
		virtual void SetUnorderedAccess(uint32 parameterIndex, uint32 offset, Buffer& buffer) = 0;
		virtual void SetSampler(uint32 parameterIndex, uint32 offset, Sampler& sampler) = 0;

		// ----------------------------------------------- Input assembly -----------------------------------------------
		virtual void SetVertexBuffer(uint32 slot, Buffer& buffer, uint64 offsetInBytes = 0) = 0;
		virtual void SetIndexBuffer(Buffer& buffer, uint64 offsetInBytes = 0) = 0;
		// Upload temporary vertices/indices for this frame and bind them.
		virtual void SetDynamicVertexBuffer(uint32 slot, uint64 vertexCount, uint32 vertexStride, const void* pData) = 0;
		virtual void SetDynamicIndexBuffer(uint64 indexCount, IndexFormat format, const void* pData) = 0;

		// ---------------------------------------------------- Draw ----------------------------------------------------
		virtual void Draw(uint32 vertexCount, uint32 startVertex = 0) = 0;
		virtual void DrawIndexed(uint32 indexCount, uint32 startIndex = 0, int32 baseVertex = 0) = 0;
		virtual void DrawInstanced(uint32 vertexCountPerInstance, uint32 instanceCount, uint32 startVertex = 0, uint32 startInstance = 0) = 0;
		virtual void DrawIndexedInstanced(uint32 indexCountPerInstance, uint32 instanceCount, uint32 startIndex = 0, int32 baseVertex = 0, uint32 startInstance = 0) = 0;
		// Arguments: { vertexCountPerInstance, instanceCount, startVertex, startInstance } as uint32.
		virtual void DrawIndirect(Buffer& argumentBuffer, uint64 argumentOffset = 0) = 0;

		// --------------------------------------------------- Compute ---------------------------------------------------
		virtual void Dispatch(uint32 groupCountX = 1, uint32 groupCountY = 1, uint32 groupCountZ = 1) = 0;
		// Dispatch enough groups to cover 'threadCount' threads with the given group size.
		void Dispatch1D(uint32 threadCountX, uint32 groupSizeX = 64);
		void Dispatch2D(uint32 threadCountX, uint32 threadCountY, uint32 groupSizeX = 8, uint32 groupSizeY = 8);
		void Dispatch3D(uint32 threadCountX, uint32 threadCountY, uint32 threadCountZ, uint32 groupSizeX, uint32 groupSizeY, uint32 groupSizeZ);
		// Arguments: { groupCountX, groupCountY, groupCountZ } as uint32.
		virtual void DispatchIndirect(Buffer& argumentBuffer, uint64 argumentOffset = 0) = 0;

		// ------------------------------------------------ Ray tracing ------------------------------------------------
		// Builds an acceleration structure into 'dest' (BufferUsage::AccelerationStructure, at least
		// GetAccelerationStructureSizes().resultSize bytes), using 'scratch' (UnorderedAccess, scratchSize bytes from
		// 'scratchOffset', a multiple of 256) as temporary memory. Graphics and compute queues. Adds UAV barriers before
		// and after, so the structure can be read by the next command and rebuilt after earlier reads.
		virtual void BuildAccelerationStructure(const AccelerationStructureInputs& inputs, Buffer& dest, Buffer& scratch, uint64 scratchOffset = 0) = 0;
		// Writes 'source' to 'dest' with the vertices moved to where they are in 'inputs', which is much faster than a build.
		// Both may be the same buffer. 'source' was built or updated with the same inputs (also AllowUpdate), except for the
		// addresses and values of the vertices. Rays get slower the more the triangles have moved apart since the build.
		// Needs updateScratchSize bytes of scratch memory.
		virtual void UpdateAccelerationStructure(const AccelerationStructureInputs& inputs, Buffer& source, Buffer& dest, Buffer& scratch, uint64 scratchOffset = 0) = 0;

		// --------------------------------------------------- Queries ---------------------------------------------------
		virtual void BeginQuery(QueryHeap& heap, uint32 index) = 0;
		virtual void EndQuery(QueryHeap& heap, uint32 index) = 0;
		virtual void WriteTimestamp(QueryHeap& heap, uint32 index) = 0;
		// Copy the query results as uint64 values into 'dest' (usually a readback buffer).
		virtual void ResolveQueries(QueryHeap& heap, uint32 startIndex, uint32 count, Buffer& dest, uint64 destOffset = 0) = 0;

		// ---------------------------------------------------- Mips ----------------------------------------------------
		// Generate mip 1..N from mip 0. The texture must have UnorderedAccess usage and more than one mip.
		virtual void GenerateMips(Texture& texture) = 0;

		// ------------------------------------------------ Experimental ------------------------------------------------
		// API specific features. Returns nullptr when the backend has none.
		virtual Experimental::ExperimentalCommandContext* GetExperimental() = 0;

	protected:
		CommandContext(const std::string& name, QueueType queueType, StateTracking stateTracking)
			: m_Name(name), m_QueueType(queueType), m_StateTracking(stateTracking) {}

		std::string m_Name;
		QueueType m_QueueType;
		StateTracking m_StateTracking;
		bool m_IsFinished = false;

		// The last bound pipelines, set by the backend in SetPipeline. Used to validate SetBindings.
		GraphicsPipeline* m_pBoundGraphicsPipeline = nullptr;
		ComputePipeline* m_pBoundComputePipeline = nullptr;
		bool m_IsComputePipelineBound = false;
	};

	// Opens a named debug region for the current scope.
	class ScopedEvent
	{
	public:
		ScopedEvent(CommandContext& context, const std::string& name) : m_Context(context) { m_Context.BeginEvent(name); }
		~ScopedEvent() { m_Context.EndEvent(); }
	private:
		CommandContext& m_Context;
	};
}

#define RS_RHI_CONCAT_INNER(a, b) a##b
#define RS_RHI_CONCAT(a, b) RS_RHI_CONCAT_INNER(a, b)
#define RS_RHI_SCOPED_EVENT(context, name) RS::RHI::ScopedEvent RS_RHI_CONCAT(_rhiScopedEvent, __LINE__)(context, name)
