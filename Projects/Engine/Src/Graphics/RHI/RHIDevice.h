#pragma once

#include "Graphics/RHI/RHICommandContext.h"

namespace RS::RHI
{
	namespace Experimental { class ExperimentalDevice; }

	// --------------------------------------------------- Swap chain ---------------------------------------------------
	class SwapChain
	{
	public:
		virtual ~SwapChain() = default;

		// Draws 'source' to the back buffer (scaled to fit) and presents it.
		// If pContext is given, the commands are recorded into it and it is finished. Otherwise a new context is used.
		virtual void Present(Texture& source, CommandContext* pContext = nullptr) = 0;
		virtual void Resize(uint32 width, uint32 height) = 0;

		virtual void SetVSync(bool enabled) = 0;
		virtual bool GetVSync() const = 0;
		virtual Format GetFormat() const = 0;
		virtual uint32 GetWidth() const = 0;
		virtual uint32 GetHeight() const = 0;
		virtual uint32 GetBufferCount() const = 0;
		virtual uint32 GetCurrentBufferIndex() const = 0;
		// Number of presented frames.
		virtual uint64 GetFrameIndex() const = 0;
	};

	// ----------------------------------------------------- Device -----------------------------------------------------
	struct DeviceDesc
	{
		GraphicsAPI api = GraphicsAPI::DX12;

		// Native window (HWND on Windows) to present to. Leave as nullptr to create a device without a swap chain,
		// which is useful for tools and tests.
		void* pNativeWindowHandle = nullptr;
		uint32 width = 0;
		uint32 height = 0;
		bool vsync = true;
		Format swapChainFormat = Format::RGB10A2_UNORM;

		bool enableDebugLayer = false;		// API validation. Slower, but reports misuse in the log.
		bool enableGPUValidation = false;	// Validation on the GPU. Much slower, catches errors the debug layer cannot.
		bool breakOnError = false;			// Break in the debugger when the debug layer reports an error.
		// Record what the GPU executes, so the report of a lost device (a GPU crash or hang) says which commands it stopped at.
		// Costs some GPU time. Always on with the debug layer.
		bool enableGPUCrashInfo = false;
		// Lock the GPU clocks for repeatable timings. D3D12 needs Windows Developer Mode for this, otherwise the device
		// is removed. Only use it for profiling.
		bool stablePowerState = false;
		// Report no ray tracing support even when the GPU has it, to test the paths for GPUs without DXR.
		bool disableRaytracing = false;
	};

	// GPU memory use of this process, as reported by the OS.
	struct MemoryInfo
	{
		bool valid = false;			// False if the backend or the OS cannot report it.
		uint64 localUsage = 0;		// Bytes of dedicated video memory in use.
		uint64 localBudget = 0;		// Bytes of dedicated video memory the OS lets the process use.
		uint64 nonLocalUsage = 0;	// Bytes of system memory used by the GPU.
		uint64 nonLocalBudget = 0;
	};

	struct DeviceCapabilities
	{
		std::string apiName;
		std::string adapterName;
		uint32 vendorID = 0;
		uint32 deviceID = 0;
		uint64 dedicatedVideoMemory = 0;
		std::string featureLevel;

		bool supportsRaytracing = false;		// Acceleration structures (DXR tier 1.0).
		bool supportsInlineRaytracing = false;	// RayQuery in any shader (DXR tier 1.1).
		bool supportsMeshShaders = false;
		bool supportsVariableRateShading = false;
		bool supportsBindlessResources = false;
		bool supportsTearing = false;
		bool supportsTimestampQueries = true;
		bool supportsCopyQueueTimestamps = false;	// QueryType::CopyQueueTimestamp.
		uint32 maxTextureDimension2D = 0;
	};

	class Device
	{
	public:
		// --------------------------------------------- Global device ---------------------------------------------
		// Creates the global device for the API in the description. Returns false (and logs why) on failure.
		static bool Create(const DeviceDesc& desc);
		static void Destroy();
		static Device* Get();
		static bool IsCreated();

	public:
		virtual ~Device() = default;

		GraphicsAPI GetAPI() const { return m_Desc.api; }
		const DeviceDesc& GetDesc() const { return m_Desc; }
		const DeviceCapabilities& GetCapabilities() const { return m_Capabilities; }

		// ------------------------------------------------ Creation ------------------------------------------------
		// All create functions validate the description, log errors and return nullptr on failure.
		Ref<Buffer> CreateBuffer(const BufferDesc& desc, const void* pInitialData = nullptr);
		Ref<Texture> CreateTexture(const TextureDesc& desc, const TextureData* pInitialData = nullptr, uint32 initialDataCount = 0);
		// Helper: a 2D shader resource texture with tightly packed data for mip 0.
		Ref<Texture> CreateTexture2D(const std::string& name, uint32 width, uint32 height, Format format, const void* pData);
		Ref<Sampler> CreateSampler(const SamplerDesc& desc);
		Ref<Shader> CreateShader(const ShaderDesc& desc);
		Ref<BindingLayout> CreateBindingLayout(const BindingLayoutDesc& desc);
		Ref<GraphicsPipeline> CreateGraphicsPipeline(const GraphicsPipelineDesc& desc);
		Ref<ComputePipeline> CreateComputePipeline(const ComputePipelineDesc& desc);
		Ref<QueryHeap> CreateQueryHeap(const QueryHeapDesc& desc);
		// A view of a part of a buffer or texture, for ShaderBindings. The view keeps the resource alive.
		// For the whole resource use Buffer::GetDefaultView / Texture::GetDefaultView instead.
		Ref<BufferView> CreateBufferView(const Ref<Buffer>& pBuffer, const BufferViewDesc& desc);
		Ref<TextureView> CreateTextureView(const Ref<Texture>& pTexture, const TextureViewDesc& desc);

		// The binding layout of every .rshader pipeline: one constant buffer (b0, the ShaderBindings values) and the
		// engine samplers (ShaderPreprocessor::GetSamplers). Resources are read through ResourceDescriptorHeap.
		// Returns nullptr (and logs why) if the GPU has no bindless support.
		Ref<BindingLayout> GetBindlessBindingLayout();
		// The index a missing resource gets in SetBindings: a null descriptor of the right kind, so the shader reads zeros.
		virtual uint32 GetNullBindlessIndex(ShaderBindingKind kind) const = 0;

		// ------------------------------------------------ Commands ------------------------------------------------
		// Contexts can be begun, recorded and finished on any thread. With StateTracking::Automatic, two threads must not
		// record commands that use the same resource at the same time (see StateTracking in RHITypes.h).
		std::unique_ptr<CommandContext> BeginCommandContext(const std::string& name, QueueType queueType = QueueType::Graphics,
			StateTracking stateTracking = StateTracking::Automatic);

		// Wait on the CPU until the GPU reached the fence value returned by CommandContext::Finish/Flush (any queue).
		virtual void WaitForFence(uint64 fenceValue) = 0;
		virtual bool IsFenceComplete(uint64 fenceValue) = 0;
		// Make 'queue' wait on the GPU until 'fenceValue' (from another queue) is reached. Work submitted to 'queue'
		// after this call runs after the wait; the CPU does not wait. Prefer CommandContext::AddQueueWait, which ties
		// the wait to the context that needs it.
		virtual void QueueWait(QueueType queue, uint64 fenceValue) = 0;
		// Wait until the GPU finished all submitted work.
		virtual void WaitForIdle() = 0;
		// Ticks per second of the timestamp queries on the given queue.
		virtual uint64 GetTimestampFrequency(QueueType queueType = QueueType::Graphics) = 0;
		// A GPU timestamp and the CPU time (QueryPerformanceCounter ticks on Windows) sampled at the same moment.
		// Used to place GPU timestamps on the CPU timeline. Returns false if the queue cannot tell.
		virtual bool GetClockCalibration(QueueType queueType, uint64& gpuTicks, uint64& cpuTicks) = 0;
		// Sizes of the buffers to build an acceleration structure from these inputs. Only the counts, formats and flags
		// are read, not the buffers. Needs Capabilities::supportsRaytracing; returns zeros without it.
		virtual AccelerationStructureSizes GetAccelerationStructureSizes(const AccelerationStructureInputs& inputs) = 0;
		// Video memory usage and budget. Can be called every frame, but it is not free (a few microseconds).
		virtual MemoryInfo GetMemoryInfo() = 0;

		// Call once per frame. Releases GPU memory of resources the GPU is done with.
		virtual void BeginFrame() = 0;

		// True if the GPU crashed, hung or was removed. The first time that is noticed (here or by a failing call), a report is
		// logged. The device cannot be used after that.
		virtual bool IsLost() = 0;

		// nullptr if the device was created without a window.
		virtual SwapChain* GetSwapChain() = 0;

		// API specific device object (for example ID3D12Device*). Used by GPU debuggers like RenderDoc.
		virtual void* GetNativeDevice() const = 0;

		// API specific features. Returns nullptr when the backend has none.
		virtual Experimental::ExperimentalDevice* GetExperimental() = 0;

	protected:
		explicit Device(const DeviceDesc& desc) : m_Desc(desc) {}

		virtual bool Init() = 0;
		virtual void Shutdown() = 0;

		// Called after the description passed validation.
		virtual Ref<Buffer> CreateBufferImpl(const BufferDesc& desc, const void* pInitialData) = 0;
		virtual Ref<Texture> CreateTextureImpl(const TextureDesc& desc, const TextureData* pInitialData, uint32 initialDataCount) = 0;
		virtual Ref<Sampler> CreateSamplerImpl(const SamplerDesc& desc) = 0;
		virtual Ref<Shader> CreateShaderImpl(const ShaderDesc& desc) = 0;
		virtual Ref<BindingLayout> CreateBindingLayoutImpl(const BindingLayoutDesc& desc) = 0;
		virtual Ref<GraphicsPipeline> CreateGraphicsPipelineImpl(const GraphicsPipelineDesc& desc) = 0;
		virtual Ref<ComputePipeline> CreateComputePipelineImpl(const ComputePipelineDesc& desc) = 0;
		virtual Ref<QueryHeap> CreateQueryHeapImpl(const QueryHeapDesc& desc) = 0;
		// 'desc' is complete (no zero counts or UNKNOWN formats) and valid for the resource.
		virtual Ref<BufferView> CreateBufferViewImpl(const Ref<Buffer>& pBuffer, const BufferViewDesc& desc) = 0;
		virtual Ref<TextureView> CreateTextureViewImpl(const Ref<Texture>& pTexture, const TextureViewDesc& desc) = 0;
		// Releases objects the device created itself. Called by Destroy before Shutdown.
		void ReleaseDeviceObjects();
		virtual std::unique_ptr<CommandContext> BeginCommandContextImpl(const std::string& name, QueueType queueType, StateTracking stateTracking) = 0;

	protected:
		DeviceDesc m_Desc;
		DeviceCapabilities m_Capabilities;

	private:
		std::mutex m_BindlessLayoutMutex;
		Ref<BindingLayout> m_pBindlessLayout;
		bool m_BindlessLayoutFailed = false;
	};

	// Short hand for Device::Get().
	inline Device* GetDevice() { return Device::Get(); }
}
