#include "PreCompiled.h"
#include "DXRHIDevice.h"

#include "DX12/RHI/DXRHIFactory.h"
#include "DX12/RHI/DXRHIResources.h"
#include "DX12/RHI/DXRHIPipeline.h"
#include "DX12/RHI/DXRHICommandContext.h"
#include "DX12/Final/DXCore.h"
#include "DX12/Final/DXDisplay.h"
#include "DX12/Final/DXConversions.h"
#include "DX12/DXFormat.h"
#include "Profiler/Profiler.h"

namespace RS::DX12
{
	std::unique_ptr<RHI::Device> CreateRHIDevice(const RHI::DeviceDesc& desc)
	{
		return std::make_unique<DXRHIDevice>(desc);
	}

	// ================================================== Swap chain ==================================================
	static bool IsLinearColor(Format format)
	{
		// sRGB textures decode to linear when sampled, float targets hold linear (HDR) color.
		// Other UNORM targets are expected to already hold display (sRGB) encoded values, like UI.
		return IsSRGBFormat(format) || GetFormatInfo(format).formatType == FormatType::FLOAT;
	}

	void DXRHISwapChain::Present(RHI::Texture& source, RHI::CommandContext* pContext)
	{
		RS_PROFILE_SCOPE_G("Render", "Present", 0);
		DXRHITextureResource& resource = ToDX(source).GetDXResource();
		if (!resource.HasSRV())
		{
			RS_RHI_LOG_ERROR("SwapChain::Present: '{}' has no SRV (TextureUsage::ShaderResource) and cannot be presented.", source.GetName());
			if (pContext)
				pContext->Finish();
			return;
		}

		DXDisplay::PresentSource presentSource;
		presentSource.pResource = &resource;
		presentSource.srv = resource.GetSRV();
		presentSource.width = source.GetWidth();
		presentSource.height = source.GetHeight();
		presentSource.isLinear = IsLinearColor(source.GetFormat());

		if (pContext)
		{
			DXRHICommandContext* pDXContext = static_cast<DXRHICommandContext*>(pContext);
			if (pDXContext->IsFinished())
			{
				RS_RHI_LOG_ERROR("SwapChain::Present: context '{}' is already finished.", pContext->GetName());
				m_pDisplay->Present(presentSource, nullptr);
				return;
			}
			if (pContext->GetQueueType() != RHI::QueueType::Graphics || pContext->GetStateTracking() != RHI::StateTracking::Automatic)
			{
				// The display records into the context with automatic state tracking on the graphics queue. Submit this
				// one (its states become the tracked states) and present with a context of the display's own.
				const uint64 fence = pContext->Finish();
				DXCore::GetCommandListManager()->GetGraphicsQueue().StallForFence(fence);
				m_pDisplay->Present(presentSource, nullptr);
				return;
			}
			// The display finishes the wrapped context. Close the context's own event first.
			DXGraphicsContext& dxContext = pDXContext->GetDXGraphicsContext();
			dxContext.PIXEndEvent();
			m_pDisplay->Present(presentSource, &dxContext);
			pDXContext->MarkFinished();
		}
		else
		{
			m_pDisplay->Present(presentSource, nullptr);
		}
	}

	void DXRHISwapChain::Resize(uint32 width, uint32 height) { m_pDisplay->Resize(width, height); }
	void DXRHISwapChain::SetVSync(bool enabled) { m_pDisplay->SetVSync(enabled); RS_LOG_INFO("[DX12] VSync {}", enabled ? "on" : "off"); }
	bool DXRHISwapChain::GetVSync() const { return m_pDisplay->GetVSync(); }
	uint32 DXRHISwapChain::GetWidth() const { return m_pDisplay->GetWidth(); }
	uint32 DXRHISwapChain::GetHeight() const { return m_pDisplay->GetHeight(); }
	uint32 DXRHISwapChain::GetBufferCount() const { return DXDisplay::BufferCount; }
	uint32 DXRHISwapChain::GetCurrentBufferIndex() const { return m_pDisplay->GetCurrentBufferIndex(); }
	uint64 DXRHISwapChain::GetFrameIndex() const { return m_pDisplay->GetCurrentFrameIndex(); }

	// ================================================== Device ==================================================
	DXRHIDevice::~DXRHIDevice()
	{
		if (m_IsInitialized)
		{
			RS_LOG_WARNING("[DX12] The RHI device was destroyed without Shutdown. Shutting down now.");
			Shutdown();
		}
	}

	bool DXRHIDevice::Init()
	{
		DXCore::InitDesc coreDesc;
		coreDesc.hWnd = (HWND)m_Desc.pNativeWindowHandle;
		coreDesc.width = m_Desc.width;
		coreDesc.height = m_Desc.height;
		coreDesc.vsync = m_Desc.vsync;
		coreDesc.swapChainFormat = ToDXFormat(m_Desc.swapChainFormat);
		coreDesc.enableDebugLayer = m_Desc.enableDebugLayer;
		coreDesc.enableGPUValidation = m_Desc.enableGPUValidation;
		coreDesc.breakOnError = m_Desc.breakOnError;
		coreDesc.enableGPUCrashInfo = m_Desc.enableGPUCrashInfo;

		if (coreDesc.hWnd && coreDesc.swapChainFormat == DXGI_FORMAT_UNKNOWN)
		{
			RS_LOG_CRITICAL("[DX12] The swap chain format {} is not supported.", RS::ToString(m_Desc.swapChainFormat));
			return false;
		}

		if (!DXCore::Init(coreDesc))
		{
			RS_LOG_CRITICAL("[DX12] Failed to initialize the DX12 core. See the errors above.");
			return false;
		}
		m_IsInitialized = true;

		if (DXCore::GetDXDisplay())
			m_pSwapChain = std::make_unique<DXRHISwapChain>(DXCore::GetDXDisplay(), m_Desc.swapChainFormat);

		if (IDXGIAdapter1* pAdapter = DXCore::GetDXDevice()->GetAdapter())
		{
			if (FAILED(pAdapter->QueryInterface(IID_PPV_ARGS(&m_pAdapter3))))
				RS_LOG_WARNING("[DX12] IDXGIAdapter3 is not available. Video memory info is disabled.");
		}

		if (m_Desc.stablePowerState)
		{
			// Removes the device if Windows Developer Mode is off, so the caller must opt in.
			HRESULT hr = DXCore::GetDevice()->SetStablePowerState(TRUE);
			if (SUCCEEDED(hr))
				RS_LOG_INFO("[DX12] Stable power state is on. GPU clocks are locked for profiling.");
			else
				RS_LOG_ERROR("[DX12] SetStablePowerState failed (hr: 0x{:08X}). Is Windows Developer Mode on?", (uint32)hr);
		}

		QueryCapabilities();

		if (!DXRHINullViews::Create(m_Capabilities.supportsRaytracing))
		{
			RS_LOG_CRITICAL("[DX12] Failed to create the null views of the bindless descriptor heap.");
			return false;
		}
		return true;
	}

	void DXRHIDevice::Shutdown()
	{
		if (!m_IsInitialized)
			return;
		m_pSwapChain.reset();
		m_pAdapter3.Reset();
		DXRHINullViews::Destroy();
		DXCore::Destroy();
		m_IsInitialized = false;
	}

	void DXRHIDevice::QueryCapabilities()
	{
		const DXDevice::AdapterInfo& info = DXCore::GetDXDevice()->GetAdapterInfo();
		m_Capabilities.apiName = "DirectX 12";
		m_Capabilities.adapterName = info.name;
		m_Capabilities.vendorID = info.vendorID;
		m_Capabilities.deviceID = info.deviceID;
		m_Capabilities.dedicatedVideoMemory = info.dedicatedVideoMemory;
		m_Capabilities.featureLevel = DXDevice::FeatureLevelToString(info.featureLevel);
		m_Capabilities.supportsTearing = (DXCore::GetDXDevice()->GetDXGIFlags() & DXDevice::DXGIFlag::ALLOW_TEARING) != 0;
		m_Capabilities.maxTextureDimension2D = D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;

		ID3D12Device* pDevice = DXCore::GetDevice();
		D3D12_FEATURE_DATA_D3D12_OPTIONS options = {};
		if (SUCCEEDED(pDevice->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options))))
			m_Capabilities.supportsBindlessResources = options.ResourceBindingTier >= D3D12_RESOURCE_BINDING_TIER_3;

		// ResourceDescriptorHeap (used by .rshader files) needs Shader Model 6.6.
		D3D12_FEATURE_DATA_SHADER_MODEL shaderModel = { D3D_SHADER_MODEL_6_6 };
		if (FAILED(pDevice->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &shaderModel, sizeof(shaderModel))) || shaderModel.HighestShaderModel < D3D_SHADER_MODEL_6_6)
		{
			if (m_Capabilities.supportsBindlessResources)
				RS_LOG_WARNING("[DX12] The GPU or driver does not support Shader Model 6.6. Bindless (.rshader) shaders are disabled.");
			m_Capabilities.supportsBindlessResources = false;
		}

		D3D12_FEATURE_DATA_D3D12_OPTIONS5 options5 = {};
		if (SUCCEEDED(pDevice->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &options5, sizeof(options5))))
		{
			m_Capabilities.supportsRaytracing = options5.RaytracingTier >= D3D12_RAYTRACING_TIER_1_0;
			m_Capabilities.supportsInlineRaytracing = options5.RaytracingTier >= D3D12_RAYTRACING_TIER_1_1;
		}
		if (m_Desc.disableRaytracing)
		{
			m_Capabilities.supportsRaytracing = false;
			m_Capabilities.supportsInlineRaytracing = false;
		}

		D3D12_FEATURE_DATA_D3D12_OPTIONS6 options6 = {};
		if (SUCCEEDED(pDevice->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS6, &options6, sizeof(options6))))
			m_Capabilities.supportsVariableRateShading = options6.VariableShadingRateTier >= D3D12_VARIABLE_SHADING_RATE_TIER_1;

		D3D12_FEATURE_DATA_D3D12_OPTIONS7 options7 = {};
		if (SUCCEEDED(pDevice->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &options7, sizeof(options7))))
			m_Capabilities.supportsMeshShaders = options7.MeshShaderTier >= D3D12_MESH_SHADER_TIER_1;

		// Timestamps are always supported on the direct and compute queues; on the copy queue it depends on the driver.
		m_Capabilities.supportsTimestampQueries = true;
		D3D12_FEATURE_DATA_D3D12_OPTIONS3 options3 = {};
		if (SUCCEEDED(pDevice->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS3, &options3, sizeof(options3))))
			m_Capabilities.supportsCopyQueueTimestamps = options3.CopyQueueTimestampQueriesSupported;
	}

	void DXRHIDevice::WaitForFence(uint64 fenceValue)
	{
		DXCore::GetCommandListManager()->WaitForFence(fenceValue);
	}

	bool DXRHIDevice::IsFenceComplete(uint64 fenceValue)
	{
		return DXCore::GetCommandListManager()->IsFenceComplete(fenceValue);
	}

	void DXRHIDevice::QueueWait(RHI::QueueType queue, uint64 fenceValue)
	{
		DXCommandListManager* pManager = DXCore::GetCommandListManager();
		DXCommandQueue& waitingQueue = queue == RHI::QueueType::Compute ? pManager->GetComputeQueue()
			: queue == RHI::QueueType::Copy ? pManager->GetCopyQueue() : pManager->GetGraphicsQueue();
		waitingQueue.StallForFence(fenceValue);
	}

	void DXRHIDevice::WaitForIdle()
	{
		DXCore::IdleGPU();
	}

	uint64 DXRHIDevice::GetTimestampFrequency(RHI::QueueType queueType)
	{
		const D3D12_COMMAND_LIST_TYPE type = ToDXCommandListType(queueType);
		UINT64 frequency = 0;
		HRESULT hr = DXCore::GetCommandListManager()->GetQueue(type).GetCommandQueue()->GetTimestampFrequency(&frequency);
		if (FAILED(hr))
			RS_LOG_ERROR("[DX12] GetTimestampFrequency failed (hr: 0x{:08X}).", (uint32)hr);
		return frequency;
	}

	bool DXRHIDevice::GetClockCalibration(RHI::QueueType queueType, uint64& gpuTicks, uint64& cpuTicks)
	{
		const D3D12_COMMAND_LIST_TYPE type = ToDXCommandListType(queueType);
		UINT64 gpu = 0, cpu = 0;
		HRESULT hr = DXCore::GetCommandListManager()->GetQueue(type).GetCommandQueue()->GetClockCalibration(&gpu, &cpu);
		if (FAILED(hr))
		{
			RS_LOG_ERROR("[DX12] GetClockCalibration failed (hr: 0x{:08X}).", (uint32)hr);
			return false;
		}
		gpuTicks = gpu;
		cpuTicks = cpu;
		return true;
	}

	RHI::AccelerationStructureSizes DXRHIDevice::GetAccelerationStructureSizes(const RHI::AccelerationStructureInputs& inputs)
	{
		RHI::AccelerationStructureSizes sizes;
		if (!m_Capabilities.supportsRaytracing)
		{
			RS_LOG_ERROR("[DX12] GetAccelerationStructureSizes: the device does not support ray tracing.");
			return sizes;
		}
		DXAccelerationStructureInputs dxInputs;
		ToDXAccelerationStructureInputs(inputs, dxInputs);
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info = {};
		DXCore::GetDevice()->GetRaytracingAccelerationStructurePrebuildInfo(&dxInputs.inputs, &info);
		auto align = [](uint64 size) { return (size + D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT - 1) & ~(uint64)(D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT - 1); };
		sizes.resultSize = align(std::max<uint64>(info.ResultDataMaxSizeInBytes, 1));
		sizes.scratchSize = align(std::max<uint64>(info.ScratchDataSizeInBytes, 1));
		if (HasAnyFlag(inputs.flags, RHI::AccelerationStructureFlags::AllowUpdate))
			sizes.updateScratchSize = align(std::max<uint64>(info.UpdateScratchDataSizeInBytes, 1));
		return sizes;
	}

	RHI::MemoryInfo DXRHIDevice::GetMemoryInfo()
	{
		RHI::MemoryInfo info;
		if (!m_pAdapter3)
			return info;
		DXGI_QUERY_VIDEO_MEMORY_INFO local = {}, nonLocal = {};
		if (FAILED(m_pAdapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local)) ||
			FAILED(m_pAdapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &nonLocal)))
			return info;
		info.valid = true;
		info.localUsage = local.CurrentUsage;
		info.localBudget = local.Budget;
		info.nonLocalUsage = nonLocal.CurrentUsage;
		info.nonLocalBudget = nonLocal.Budget;
		return info;
	}

	void DXRHIDevice::BeginFrame()
	{
		// Release resources the GPU is done with and report debug layer messages from the last frame.
		DXCore::ProcessDeferredReleases();
		DXCore::GetDXDevice()->FlushDebugMessages();
	}

	bool DXRHIDevice::IsLost()
	{
		return DXCore::GetDXDevice()->CheckLost("Device::IsLost");
	}

	void* DXRHIDevice::GetNativeDevice() const
	{
		return DXCore::GetDevice();
	}

	bool DXRHIDevice::IsSupported(RHI::Experimental::Feature feature) const
	{
		using RHI::Experimental::Feature;
		switch (feature)
		{
		case Feature::Predication:
		case Feature::AliasingBarriers:
		case Feature::ExecuteIndirect:
			return true;
		case Feature::Raytracing:			return m_Capabilities.supportsRaytracing;
		case Feature::MeshShaders:			return m_Capabilities.supportsMeshShaders;
		case Feature::VariableRateShading:	return m_Capabilities.supportsVariableRateShading;
		default:							return false;
		}
	}

	RHI::Ref<RHI::Experimental::CommandSignature> DXRHIDevice::CreateCommandSignature(const RHI::Experimental::CommandSignatureDesc& desc)
	{
		auto pSignature = std::make_shared<DXRHICommandSignature>(desc);
		if (!pSignature->Init())
			return nullptr;
		return pSignature;
	}

	// ================================================== Creation ==================================================
	RHI::Ref<RHI::Buffer> DXRHIDevice::CreateBufferImpl(const RHI::BufferDesc& desc, const void* pInitialData)
	{
		auto pBuffer = std::make_shared<DXRHIBuffer>(desc);
		if (!pBuffer->Init(pInitialData))
			return nullptr;
		return pBuffer;
	}

	RHI::Ref<RHI::Texture> DXRHIDevice::CreateTextureImpl(const RHI::TextureDesc& desc, const RHI::TextureData* pInitialData, uint32 initialDataCount)
	{
		auto pTexture = std::make_shared<DXRHITexture>(desc);
		if (!pTexture->Init(pInitialData, initialDataCount))
			return nullptr;
		return pTexture;
	}

	RHI::Ref<RHI::Sampler> DXRHIDevice::CreateSamplerImpl(const RHI::SamplerDesc& desc)
	{
		return std::make_shared<DXRHISampler>(desc);
	}

	RHI::Ref<RHI::Shader> DXRHIDevice::CreateShaderImpl(const RHI::ShaderDesc& desc)
	{
		auto pShader = std::make_shared<DXRHIShader>(desc);
		if (!pShader->Init())
		{
			RS_LOG_ERROR("[DX12] Failed to compile shader '{}'. See the compile errors above.", desc.path);
			return nullptr;
		}
		return pShader;
	}

	RHI::Ref<RHI::BindingLayout> DXRHIDevice::CreateBindingLayoutImpl(const RHI::BindingLayoutDesc& desc)
	{
		auto pLayout = std::make_shared<DXRHIBindingLayout>(desc);
		if (!pLayout->Init())
			return nullptr;
		return pLayout;
	}

	RHI::Ref<RHI::GraphicsPipeline> DXRHIDevice::CreateGraphicsPipelineImpl(const RHI::GraphicsPipelineDesc& desc)
	{
		auto pPipeline = std::make_shared<DXRHIGraphicsPipeline>(desc);
		if (!pPipeline->Init())
			return nullptr;
		return pPipeline;
	}

	RHI::Ref<RHI::ComputePipeline> DXRHIDevice::CreateComputePipelineImpl(const RHI::ComputePipelineDesc& desc)
	{
		auto pPipeline = std::make_shared<DXRHIComputePipeline>(desc);
		if (!pPipeline->Init())
			return nullptr;
		return pPipeline;
	}

	RHI::Ref<RHI::QueryHeap> DXRHIDevice::CreateQueryHeapImpl(const RHI::QueryHeapDesc& desc)
	{
		auto pHeap = std::make_shared<DXRHIQueryHeap>(desc);
		if (!pHeap->Init())
			return nullptr;
		return pHeap;
	}

	RHI::Ref<RHI::BufferView> DXRHIDevice::CreateBufferViewImpl(const RHI::Ref<RHI::Buffer>& pBuffer, const RHI::BufferViewDesc& desc)
	{
		auto pView = std::make_shared<DXRHIBufferView>(*pBuffer, desc, pBuffer);
		if (!pView->Init())
			return nullptr;
		return pView;
	}

	RHI::Ref<RHI::TextureView> DXRHIDevice::CreateTextureViewImpl(const RHI::Ref<RHI::Texture>& pTexture, const RHI::TextureViewDesc& desc)
	{
		auto pView = std::make_shared<DXRHITextureView>(*pTexture, desc, pTexture);
		if (!pView->Init())
			return nullptr;
		return pView;
	}

	uint32 DXRHIDevice::GetNullBindlessIndex(RHI::ShaderBindingKind kind) const
	{
		return DXRHINullViews::GetIndex(kind);
	}

	std::unique_ptr<RHI::CommandContext> DXRHIDevice::BeginCommandContextImpl(const std::string& name, RHI::QueueType queueType, RHI::StateTracking stateTracking)
	{
		return std::make_unique<DXRHICommandContext>(name, queueType, stateTracking);
	}
}
