#pragma once

#include "DX12/Final/DX12Defines.h"
#include "DX12/Final/DXColorBuffer.h"
#include "DX12/Final/DXRootSignature.h"
#include "DX12/Final/DXPipelineState.h"

namespace RS::DX12
{
	class DXGraphicsContext;

	// The swap chain. Presents a texture to the window by drawing it into the back buffer.
	class DXDisplay
	{
	public:
		inline static constexpr uint BufferCount = 3;

		// What the presented texture contains.
		struct PresentSource
		{
			DXGPUResource* pResource = nullptr;
			D3D12_CPU_DESCRIPTOR_HANDLE srv = {};
			uint32 width = 0;
			uint32 height = 0;
			bool isLinear = true; // Linear color gets the sRGB curve applied. Otherwise it is copied as is.
		};

	public:
		DXDisplay();

		bool Init(HWND hWnd, uint32 width, uint32 height, DXGI_FORMAT format = DXGI_FORMAT_R10G10B10A2_UNORM);
		void Remove();

		// Draws the source into the back buffer and presents. If pContext is given it is finished by this call.
		uint Present(const PresentSource& source, DXGraphicsContext* pContext = nullptr);
		void Resize(uint32 width, uint32 height);

		void SetVSync(bool enabled) { m_EnableVSync = enabled; }
		bool GetVSync() const { return m_EnableVSync; }
		DXGI_FORMAT GetFormat() const { return m_SwapChainFormat; }
		uint32 GetWidth() const { return m_Width; }
		uint32 GetHeight() const { return m_Height; }
		uint GetCurrentBufferIndex() const { return m_CurrentBufferIndex; }
		uint64 GetCurrentFrameIndex() const { return m_FrameIndex; }

	private:
		void PresentSDR(const PresentSource& source, DXGraphicsContext* pContext);
		void CreateBackBuffers();
		void ReleaseBackBuffers();

	private:
		DXColorBuffer m_DisplayPlanes[BufferCount];
		IDXGISwapChain1* m_pSwapChain1 = nullptr;
		DXGI_FORMAT m_SwapChainFormat = DXGI_FORMAT_UNKNOWN;
		uint m_CurrentBufferIndex = 0;
		uint64 m_FrameIndex = 0;

		DXRootSignature m_PresentRootSignature;
		// Index: bit 0 = needs scaling, bit 1 = source is display encoded.
		DXGraphicsPSO m_PresentSDRPSO[4];

		uint32 m_Width = 0;
		uint32 m_Height = 0;
		bool m_EnableVSync = true;
		bool m_AllowTearing = false;
		bool m_EnableHDROutput = false;
	};
}
