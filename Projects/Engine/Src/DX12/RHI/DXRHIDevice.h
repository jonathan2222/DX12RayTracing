#pragma once

#include "Graphics/RHI/RHIDevice.h"
#include "Graphics/RHI/RHIExperimental.h"
#include "DX12/Final/DX12Defines.h"

namespace RS::DX12
{
	class DXDisplay;

	class DXRHISwapChain : public RHI::SwapChain
	{
	public:
		DXRHISwapChain(DXDisplay* pDisplay, Format format) : m_pDisplay(pDisplay), m_Format(format) {}

		void Present(RHI::Texture& source, RHI::CommandContext* pContext = nullptr) override;
		void Resize(uint32 width, uint32 height) override;

		void SetVSync(bool enabled) override;
		bool GetVSync() const override;
		Format GetFormat() const override { return m_Format; }
		uint32 GetWidth() const override;
		uint32 GetHeight() const override;
		uint32 GetBufferCount() const override;
		uint32 GetCurrentBufferIndex() const override;
		uint64 GetFrameIndex() const override;

	private:
		DXDisplay* m_pDisplay = nullptr;
		Format m_Format = Format::UNKNOWN;
	};

	class DXRHIDevice : public RHI::Device, public RHI::Experimental::ExperimentalDevice
	{
	public:
		explicit DXRHIDevice(const RHI::DeviceDesc& desc) : RHI::Device(desc) {}
		~DXRHIDevice() override;

		void WaitForFence(uint64 fenceValue) override;
		bool IsFenceComplete(uint64 fenceValue) override;
		void QueueWait(RHI::QueueType queue, uint64 fenceValue) override;
		void WaitForIdle() override;
		uint64 GetTimestampFrequency(RHI::QueueType queueType = RHI::QueueType::Graphics) override;
		bool GetClockCalibration(RHI::QueueType queueType, uint64& gpuTicks, uint64& cpuTicks) override;
		RHI::MemoryInfo GetMemoryInfo() override;
		RHI::AccelerationStructureSizes GetAccelerationStructureSizes(const RHI::AccelerationStructureInputs& inputs) override;
		void BeginFrame() override;
		bool IsLost() override;
		RHI::SwapChain* GetSwapChain() override { return m_pSwapChain.get(); }
		void* GetNativeDevice() const override;
		RHI::Experimental::ExperimentalDevice* GetExperimental() override { return this; }
		uint32 GetNullBindlessIndex(RHI::ShaderBindingKind kind) const override;

		// Experimental
		bool IsSupported(RHI::Experimental::Feature feature) const override;
		RHI::Ref<RHI::Experimental::CommandSignature> CreateCommandSignature(const RHI::Experimental::CommandSignatureDesc& desc) override;

	protected:
		bool Init() override;
		void Shutdown() override;

		RHI::Ref<RHI::Buffer> CreateBufferImpl(const RHI::BufferDesc& desc, const void* pInitialData) override;
		RHI::Ref<RHI::Texture> CreateTextureImpl(const RHI::TextureDesc& desc, const RHI::TextureData* pInitialData, uint32 initialDataCount) override;
		RHI::Ref<RHI::Sampler> CreateSamplerImpl(const RHI::SamplerDesc& desc) override;
		RHI::Ref<RHI::Shader> CreateShaderImpl(const RHI::ShaderDesc& desc) override;
		RHI::Ref<RHI::BindingLayout> CreateBindingLayoutImpl(const RHI::BindingLayoutDesc& desc) override;
		RHI::Ref<RHI::GraphicsPipeline> CreateGraphicsPipelineImpl(const RHI::GraphicsPipelineDesc& desc) override;
		RHI::Ref<RHI::ComputePipeline> CreateComputePipelineImpl(const RHI::ComputePipelineDesc& desc) override;
		RHI::Ref<RHI::QueryHeap> CreateQueryHeapImpl(const RHI::QueryHeapDesc& desc) override;
		RHI::Ref<RHI::BufferView> CreateBufferViewImpl(const RHI::Ref<RHI::Buffer>& pBuffer, const RHI::BufferViewDesc& desc) override;
		RHI::Ref<RHI::TextureView> CreateTextureViewImpl(const RHI::Ref<RHI::Texture>& pTexture, const RHI::TextureViewDesc& desc) override;
		std::unique_ptr<RHI::CommandContext> BeginCommandContextImpl(const std::string& name, RHI::QueueType queueType, RHI::StateTracking stateTracking) override;

	private:
		void QueryCapabilities();

		std::unique_ptr<DXRHISwapChain> m_pSwapChain;
		Microsoft::WRL::ComPtr<IDXGIAdapter3> m_pAdapter3; // For video memory info. Null on old systems.
		bool m_IsInitialized = false;
	};
}
