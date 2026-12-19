#pragma once

#include "DX12/Final/DXRootSignature.h"
#include "DX12/Final/DXPipelineState.h"
#include "DX12/Final/DXCommandSignature.h"

namespace RS::DX12
{
	// D3D12 objects used internally by the DX12 backend (mip generation, indirect draws).
	// The API agnostic common states (samplers, blend states...) live in RS::RenderCore.
	class DXRenderCore
	{
	public:
		static void Init();
		static void Destroy();

		inline static DXRootSignature& GetCommonRootSignature() { return m_sCommonRootSignature; }

		inline static DXCommandSignature DispatchIndirectCommandSignature = DXCommandSignature(1);
		inline static DXCommandSignature DrawIndirectCommandSignature = DXCommandSignature(1);
		inline static DXCommandSignature DrawIndexedIndirectCommandSignature = DXCommandSignature(1);

		// Index: bit 0 = odd width, bit 1 = odd height.
		inline static DXComputePSO GenerateMipsLinearPSO[4] =
		{
			{ L"Generate Mips Linear CS" },
			{ L"Generate Mips Linear Odd X CS" },
			{ L"Generate Mips Linear Odd Y CS" },
			{ L"Generate Mips Linear Odd CS" },
		};
		inline static DXComputePSO GenerateMipsGammaPSO[4] =
		{
			{ L"Generate Mips Gamma CS" },
			{ L"Generate Mips Gamma Odd X CS" },
			{ L"Generate Mips Gamma Odd Y CS" },
			{ L"Generate Mips Gamma Odd CS" },
		};

	private:
		inline static DXRootSignature m_sCommonRootSignature;
	};
}
