#pragma once

#include "DX12/Final/DX12Defines.h"

#include <atomic>

namespace RS::DX12
{
	class DXDevice
	{
	public:
		RS_ENUM_FLAGS(uint32, DXGIFlag,
			ALLOW_TEARING,
			REQUIRE_TEARING_SUPPORT // Fails if tearing is not supported.
		);

		struct Options
		{
			D3D_FEATURE_LEVEL minFeatureLevel = D3D_FEATURE_LEVEL_11_0;
			DXGIFlags dxgiFlags = DXGIFlag::ALLOW_TEARING;
			bool enableDebugLayer = false;
			bool enableGPUValidation = false;
			bool breakOnError = false;
			bool enableGPUCrashInfo = false; // Always on with the debug layer.
		};

		struct AdapterInfo
		{
			std::string name;
			uint32 vendorID = 0;
			uint32 deviceID = 0;
			uint64 dedicatedVideoMemory = 0;
			D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_1_0_CORE;
		};

	public:
		RS_NO_COPY_AND_MOVE(DXDevice);
		DXDevice() = default;
		~DXDevice() = default;

		// Returns false and logs the reason if no device could be created.
		bool Init(const Options& options);
		void Release();

		DX12_DEVICE_PTR GetD3D12Device() const { return m_pDevice; }
		DX12_FACTORY_PTR GetDXGIFactory() const { return m_pFactory; }
		DXGIFlags GetDXGIFlags() const { return m_DxgiFlags; }
		const AdapterInfo& GetAdapterInfo() const { return m_AdapterInfo; }
		IDXGIAdapter1* GetAdapter() const { return m_pAdapter; }
		bool IsDebugLayerEnabled() const { return m_DebugLayerEnabled; }

		// Writes all messages stored by the D3D12 debug layer to the log. Called automatically after each submit.
		// Does nothing if the debug layer is disabled or if the messages are already forwarded through a callback.
		void FlushDebugMessages();

		// Returns true if the GPU device was lost (removed, hung or reset). The first time, logs one report: the reason,
		// the submissions that were not finished and, with GPU crash info, the commands the GPU stopped at and page faults.
		// Call it when a D3D12 call fails. 'pWhere' says what the engine was doing.
		bool CheckLost(const char* pWhere);
		bool IsGPUCrashInfoEnabled() const { return m_GPUCrashInfoEnabled; }

		static const char* FeatureLevelToString(D3D_FEATURE_LEVEL level);

		operator DX12_DEVICE_TYPE& () { RS_ASSERT(m_pDevice); return *m_pDevice; }

	private:
		void EnableGPUCrashInfo();
		bool CreateFactory();
		bool FetchDX12Adapter(IDXGIAdapter1** ppAdapter);
		bool CreateDevice();
		void SetupInfoQueue();

	private:
		IDXGIAdapter1*		m_pAdapter = nullptr;
		DX12_FACTORY_PTR	m_pFactory = nullptr;
		DX12_DEVICE_PTR		m_pDevice = nullptr;
		DXGIFlags			m_DxgiFlags = 0;
		Options				m_Options;
		AdapterInfo			m_AdapterInfo;
		bool				m_DebugLayerEnabled = false;
		bool				m_GPUCrashInfoEnabled = false;
		std::atomic<bool>	m_IsLost = false; // Set when the loss was reported.

		ID3D12InfoQueue*	m_pInfoQueue = nullptr;
		DWORD				m_InfoQueueCallbackCookie = 0;
		bool				m_UsesInfoQueueCallback = false;
		std::mutex			m_DebugMessageMutex; // FlushDebugMessages is called by contexts finished on any thread.
	};
}
