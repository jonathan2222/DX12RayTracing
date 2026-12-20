#pragma once

#include "Graphics/RHI/RHIShaderBindings.h"

#include <span>

namespace RS::RHI
{
	/*
		Turns an .rshader file into plain HLSL. An .rshader file is HLSL with an optional 'bindings' block that gives
		the HLSL types of the resources in a C++ bindings struct (see RHIShaderBindings.h):

			bindings BlurBindings
			{
				StructuredBuffer<float> weights;
				RWTexture2D<float4> destination;
			}

		The preprocessor checks the block against the C++ struct and generates:
		- At the top of the file: the engine samplers, the constants and the constant buffer with the scalar values and
		  the bindless indices of the resources. Scalars and constants can be used by name anywhere in the file.
		- In place of the block: one accessor per resource that reads it from ResourceDescriptorHeap, and a macro so the
		  resource is used by its name (destination[id.xy] = ...). Types declared above the block can be used in it.
		Resources missing from the block get a default type: ByteAddressBuffer, RWByteAddressBuffer, Texture2D<float4>
		or RWTexture2D<float4>.

		#line directives keep compiler errors pointing at the lines of the .rshader file.
		.rshader files are compiled with Shader Model 6.6 and the bindless binding layout (Device::GetBindlessBindingLayout).
	*/
	struct BindlessSampler
	{
		const char* pName;		// Name in HLSL.
		SamplerDesc desc;
		uint32 shaderRegister;	// s register, space0.
	};

	class ShaderPreprocessor
	{
	public:
		static constexpr const char* Extension = ".rshader";

		static bool IsRShaderPath(std::string_view path);

		// The samplers every .rshader file can use (also the static samplers of the bindless binding layout).
		static std::span<const BindlessSampler> GetSamplers();

		// 'pLayout' may be null when the file has no bindings block. On failure 'error' holds messages in the form
		// "path(line): error: message".
		static bool Process(std::string_view source, const std::string& path, const ShaderBindingLayout* pLayout,
			std::string& output, std::string& error);
	};
}
