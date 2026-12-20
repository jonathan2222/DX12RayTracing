#pragma once

#include "Graphics/RHI/RHIPipeline.h"

/*
	Validation of RHI descriptions. These functions are pure CPU code without any GPU or API dependency,
	which makes them easy to unit test. Each function logs every problem it finds as an error and returns false
	if the description cannot be used.
*/
namespace RS::RHI::Validation
{
	bool ValidateBufferDesc(const BufferDesc& desc, const void* pInitialData = nullptr);
	bool ValidateTextureDesc(const TextureDesc& desc, const TextureData* pInitialData = nullptr, uint32 initialDataCount = 0);
	bool ValidateSamplerDesc(const SamplerDesc& desc);
	bool ValidateShaderDesc(const ShaderDesc& desc);
	bool ValidateBindingLayoutDesc(const BindingLayoutDesc& desc);
	bool ValidateGraphicsPipelineDesc(const GraphicsPipelineDesc& desc);
	bool ValidateComputePipelineDesc(const ComputePipelineDesc& desc);
	bool ValidateQueryHeapDesc(const QueryHeapDesc& desc);

	// Fill in the defaults of a view description (counts of 0, UNKNOWN formats, stride 0) from the resource and check
	// that the view fits the resource. Logs every problem and returns false if the view cannot be created.
	bool ResolveBufferViewDesc(const BufferDesc& buffer, BufferViewDesc& desc);
	bool ResolveTextureViewDesc(const TextureDesc& texture, TextureViewDesc& desc);
	// The description of a default view (Buffer::GetDefaultView / GetDefaultRWView), already resolved.
	BufferViewDesc GetDefaultBufferViewDesc(const BufferDesc& buffer, bool writable);
	TextureViewDesc GetDefaultTextureViewDesc(const TextureDesc& texture, bool writable);

	// Number of mips in a full chain for a texture of the given size. (1x1 = 1, 256x128 = 9)
	uint32 CalculateMipCount(uint32 width, uint32 height);

	// The resource states a buffer/texture can legally be transitioned to given how it was created.
	bool IsStateAllowedForBuffer(const BufferDesc& desc, ResourceState state);
	bool IsStateAllowedForTexture(const TextureDesc& desc, ResourceState state);
}
