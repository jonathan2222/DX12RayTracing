#include "PreCompiled.h"
#include "RHIValidation.h"

#include <functional>

namespace RS::RHI::Validation
{
	bool ValidateBufferDesc(const BufferDesc& desc, const void* pInitialData)
	{
		bool valid = true;
		auto Fail = [&](const std::string& reason) { RS_RHI_LOG_ERROR("Invalid buffer '{}': {}", desc.name, reason); valid = false; };

		if (desc.elementCount == 0)
			Fail("elementCount is 0.");
		if (desc.elementSize == 0)
			Fail("elementSize is 0.");
		if (desc.elementCount > 0 && desc.elementSize > 0 && desc.GetSizeInBytes() / desc.elementSize != desc.elementCount)
			Fail("Size in bytes overflows.");

		if (HasAnyFlag(desc.usage, BufferUsage::Index) && desc.elementSize != 2 && desc.elementSize != 4)
			Fail(std::format("Index buffers must have an elementSize of 2 or 4, got {}.", desc.elementSize));

		if (desc.memoryType != MemoryType::GPU && HasAnyFlag(desc.usage, BufferUsage::UnorderedAccess))
			Fail(std::format("{} buffers cannot have UnorderedAccess usage.", ToString(desc.memoryType)));

		if (desc.memoryType == MemoryType::Readback && pInitialData != nullptr)
			Fail("Readback buffers cannot have initial data.");

		if (desc.format != Format::UNKNOWN && HasAnyFlag(desc.usage, BufferUsage::Raw))
			Fail("A buffer cannot be both typed (format set) and Raw.");

		if (HasAnyFlag(desc.usage, BufferUsage::AccelerationStructure))
		{
			if (desc.usage != BufferUsage::AccelerationStructure)
				Fail(std::format("acceleration structure buffers have no other usage, got {}.", ToString(desc.usage)));
			if (desc.memoryType != MemoryType::GPU)
				Fail("acceleration structure buffers must be in GPU memory.");
			if (desc.format != Format::UNKNOWN)
				Fail("acceleration structure buffers have no format.");
			if (pInitialData)
				Fail("acceleration structure buffers cannot have initial data. Build them with BuildAccelerationStructure.");
		}

		if (HasAnyFlag(desc.usage, BufferUsage::Raw) && desc.GetSizeInBytes() % 4 != 0)
			Fail("Raw buffers must have a size that is a multiple of 4 bytes.");

		if (desc.format != Format::UNKNOWN && desc.format < Format::COUNT && !IsCompressedFormat(desc.format) && !IsDepthFormat(desc.format))
		{
			const uint32 formatSize = GetFormatBitsPerPixel(desc.format) / 8;
			if (formatSize != desc.elementSize)
				Fail(std::format("Typed buffer format {} is {} bytes but elementSize is {}.", RS::ToString(desc.format), formatSize, desc.elementSize));
		}
		else if (desc.format != Format::UNKNOWN)
		{
			Fail(std::format("Format {} cannot be used for a typed buffer.", RS::ToString(desc.format)));
		}

		return valid;
	}

	bool ValidateTextureDesc(const TextureDesc& desc, const TextureData* pInitialData, uint32 initialDataCount)
	{
		bool valid = true;
		auto Fail = [&](const std::string& reason) { RS_RHI_LOG_ERROR("Invalid texture '{}': {}", desc.name, reason); valid = false; };

		if (desc.width == 0 || desc.height == 0)
			Fail(std::format("Size must be at least 1x1, got {}x{}.", desc.width, desc.height));
		if (desc.format == Format::UNKNOWN || desc.format >= Format::COUNT)
			Fail("Format is UNKNOWN or invalid.");
		if (desc.usage == TextureUsage::None)
			Fail("usage is None.");
		if (desc.arraySize == 0)
			Fail("arraySize is 0.");
		if (desc.sampleCount == 0)
			Fail("sampleCount is 0.");

		const bool isDepth = desc.format < Format::COUNT && IsDepthFormat(desc.format);
		if (HasAnyFlag(desc.usage, TextureUsage::DepthStencil))
		{
			if (!isDepth)
				Fail(std::format("DepthStencil usage needs a depth format, got {}.", RS::ToString(desc.format)));
			if (HasAnyFlag(desc.usage, TextureUsage::RenderTarget | TextureUsage::UnorderedAccess))
				Fail("DepthStencil usage cannot be combined with RenderTarget or UnorderedAccess.");
			if (desc.dimension != TextureDimension::Texture2D)
				Fail("Depth stencil textures must be Texture2D.");
		}
		else if (isDepth)
		{
			Fail(std::format("Depth format {} needs DepthStencil usage.", RS::ToString(desc.format)));
		}

		if (desc.dimension == TextureDimension::TextureCube)
		{
			if (desc.arraySize != 6)
				Fail(std::format("Cube textures must have arraySize 6, got {}.", desc.arraySize));
			if (desc.width != desc.height)
				Fail(std::format("Cube textures must be square, got {}x{}.", desc.width, desc.height));
		}
		if (desc.dimension == TextureDimension::Texture2D && desc.arraySize != 1)
			Fail("Texture2D must have arraySize 1. Use Texture2DArray for arrays.");

		if (desc.width > 0 && desc.height > 0 && desc.mipLevels > CalculateMipCount(desc.width, desc.height))
			Fail(std::format("mipLevels {} is larger than the full chain ({}).", desc.mipLevels, CalculateMipCount(desc.width, desc.height)));

		if (desc.sampleCount > 1 && desc.mipLevels > 1)
			Fail("Multisampled textures cannot have mips.");
		if (desc.sampleCount > 1 && HasAnyFlag(desc.usage, TextureUsage::UnorderedAccess))
			Fail("Multisampled textures cannot have UnorderedAccess usage.");

		if (desc.format < Format::COUNT && IsCompressedFormat(desc.format))
		{
			if (HasAnyFlag(desc.usage, TextureUsage::RenderTarget | TextureUsage::UnorderedAccess))
				Fail("Block compressed textures can only be used as ShaderResource.");
			if (desc.width % 4 != 0 || desc.height % 4 != 0)
				Fail(std::format("Block compressed textures must have a size that is a multiple of 4, got {}x{}.", desc.width, desc.height));
		}

		if (pInitialData != nullptr)
		{
			const uint32 mipLevels = desc.mipLevels == 0 ? CalculateMipCount(desc.width, desc.height) : desc.mipLevels;
			const uint32 subresourceCount = mipLevels * desc.arraySize;
			if (initialDataCount == 0 || initialDataCount > subresourceCount)
				Fail(std::format("initialDataCount must be in [1, {}], got {}.", subresourceCount, initialDataCount));
			for (uint32 i = 0; i < initialDataCount; ++i)
				if (pInitialData[i].pData == nullptr)
					Fail(std::format("Initial data for subresource {} is null.", i));
			if (isDepth)
				Fail("Depth stencil textures cannot have initial data.");
		}
		else if (initialDataCount != 0)
		{
			Fail("initialDataCount is set but pInitialData is null.");
		}

		return valid;
	}

	bool ValidateSamplerDesc(const SamplerDesc& desc)
	{
		bool valid = true;
		if (desc.maxAnisotropy < 1 || desc.maxAnisotropy > 16)
		{
			RS_RHI_LOG_ERROR("Invalid sampler: maxAnisotropy must be in [1, 16], got {}.", desc.maxAnisotropy);
			valid = false;
		}
		if (desc.minLOD > desc.maxLOD)
		{
			RS_RHI_LOG_ERROR("Invalid sampler: minLOD ({}) is larger than maxLOD ({}).", desc.minLOD, desc.maxLOD);
			valid = false;
		}
		return valid;
	}

	bool ValidateShaderDesc(const ShaderDesc& desc)
	{
		if (desc.path.empty())
		{
			RS_RHI_LOG_ERROR("Invalid shader: path is empty.");
			return false;
		}
		if (desc.typeFlags == ShaderTypeFlag::NONE)
		{
			RS_RHI_LOG_ERROR("Invalid shader '{}': typeFlags is NONE.", desc.path);
			return false;
		}
		if (desc.bindings && !desc.path.ends_with(".rshader"))
		{
			RS_RHI_LOG_ERROR("Invalid shader '{}': ShaderDesc::bindings ('{}') is only used by .rshader files.", desc.path, desc.bindings->GetName());
			return false;
		}
		return true;
	}

	// .rshader shaders read their resources through ResourceDescriptorHeap, so they need the bindless layout.
	static void ValidateBindlessShaders(std::initializer_list<const Shader*> shaders, const BindingLayout* pLayout, const std::function<void(const std::string&)>& Fail)
	{
		for (const Shader* pShader : shaders)
		{
			if (!pShader || !pLayout)
				continue;
			if (pShader->UsesBindlessLayout() && !pLayout->GetDesc().bindless)
				Fail(std::format("Shader '{}' is an .rshader file and needs the bindless binding layout, but '{}' is set. Leave bindingLayout empty.",
					pShader->GetDesc().path, pLayout->GetDesc().name));
		}
	}

	bool ValidateBindingLayoutDesc(const BindingLayoutDesc& desc)
	{
		bool valid = true;
		auto Fail = [&](const std::string& reason) { RS_RHI_LOG_ERROR("Invalid binding layout '{}': {}", desc.name, reason); valid = false; };

		if (desc.parameters.size() > BindingLayoutDesc::MaxParameters)
			Fail(std::format("Has {} parameters, the max is {}.", desc.parameters.size(), BindingLayoutDesc::MaxParameters));

		uint32 totalDWords = 0;
		for (uint32 i = 0; i < (uint32)desc.parameters.size(); ++i)
		{
			const BindingParameter& param = desc.parameters[i];
			switch (param.type)
			{
			case BindingType::PushConstants:
				if (param.num32BitValues == 0)
					Fail(std::format("Parameter {} has PushConstants with 0 values.", i));
				totalDWords += param.num32BitValues;
				break;
			case BindingType::ConstantBuffer:
			case BindingType::ShaderResourceBuffer:
			case BindingType::UnorderedAccessBuffer:
				totalDWords += 2;
				break;
			case BindingType::DescriptorTable:
			{
				totalDWords += 1;
				if (param.ranges.empty())
				{
					Fail(std::format("Parameter {} is a descriptor table without ranges.", i));
					break;
				}
				bool hasSamplers = false;
				bool hasViews = false;
				for (const DescriptorRange& range : param.ranges)
				{
					if (range.count == 0)
						Fail(std::format("Parameter {} has a descriptor range with count 0.", i));
					if (range.type == DescriptorRangeType::Sampler)
						hasSamplers = true;
					else
						hasViews = true;
				}
				if (hasSamplers && hasViews)
					Fail(std::format("Parameter {} mixes sampler ranges with other ranges. Use separate tables.", i));
				break;
			}
			default:
				Fail(std::format("Parameter {} has an unknown type {}.", i, (uint32)param.type));
				break;
			}
		}

		// D3D12 and most Vulkan implementations limit root signatures/push constants to 64 DWORDs (256 bytes).
		if (totalDWords > 64)
			Fail(std::format("Uses {} DWORDs, the max is 64. Move push constants to constant buffers.", totalDWords));

		for (uint32 i = 0; i < (uint32)desc.staticSamplers.size(); ++i)
			if (!ValidateSamplerDesc(desc.staticSamplers[i].sampler))
				Fail(std::format("Static sampler {} is invalid.", i));

		return valid;
	}

	bool ValidateGraphicsPipelineDesc(const GraphicsPipelineDesc& desc)
	{
		bool valid = true;
		auto Fail = [&](const std::string& reason) { RS_RHI_LOG_ERROR("Invalid graphics pipeline '{}': {}", desc.name, reason); valid = false; };

		if (!desc.bindingLayout)
			Fail("bindingLayout is null.");

		const bool hasVertexStage = (desc.vertexShader && desc.vertexShader->HasStage(ShaderTypeFlag::Vertex))
			|| (desc.shader && desc.shader->HasStage(ShaderTypeFlag::Vertex));
		if (!hasVertexStage)
			Fail("No vertex shader. Set 'shader' or 'vertexShader' to a shader with a compiled vertex stage.");

		if (desc.renderTargetFormats.size() > GraphicsPipelineDesc::MaxRenderTargets)
			Fail(std::format("Has {} render targets, the max is {}.", desc.renderTargetFormats.size(), GraphicsPipelineDesc::MaxRenderTargets));

		for (uint32 i = 0; i < (uint32)desc.renderTargetFormats.size(); ++i)
		{
			const Format format = desc.renderTargetFormats[i];
			if (format == Format::UNKNOWN || format >= Format::COUNT)
				Fail(std::format("Render target {} has an UNKNOWN or invalid format.", i));
			else if (IsDepthFormat(format) || IsCompressedFormat(format))
				Fail(std::format("Render target {} has format {} which cannot be rendered to as color.", i, RS::ToString(format)));
		}

		if (desc.depthStencilFormat != Format::UNKNOWN && (desc.depthStencilFormat >= Format::COUNT || !IsDepthFormat(desc.depthStencilFormat)))
			Fail(std::format("depthStencilFormat {} is not a depth format.", RS::ToString(desc.depthStencilFormat)));

		if (desc.depthStencilState.depthEnabled && desc.depthStencilFormat == Format::UNKNOWN)
			Fail("Depth testing is enabled but depthStencilFormat is UNKNOWN.");

		if (desc.renderTargetFormats.empty() && desc.depthStencilFormat == Format::UNKNOWN)
			RS_RHI_LOG_WARNING("Graphics pipeline '{}' has no render targets and no depth target.", desc.name);

		if (desc.sampleCount == 0)
			Fail("sampleCount is 0.");

		for (uint32 i = 0; i < (uint32)desc.inputLayout.size(); ++i)
		{
			const InputElementDesc& element = desc.inputLayout[i];
			if (element.semanticName.empty())
				Fail(std::format("Input element {} has no semantic name.", i));
			if (element.format == Format::UNKNOWN)
				Fail(std::format("Input element {} ('{}') has an UNKNOWN format.", i, element.semanticName));
		}

		if (!desc.inputLayout.empty() && desc.bindingLayout && !desc.bindingLayout->GetDesc().allowInputLayout)
			Fail(std::format("Has an input layout but the binding layout '{}' does not allow input layouts.", desc.bindingLayout->GetDesc().name));

		ValidateBindlessShaders({ desc.shader.get(), desc.vertexShader.get(), desc.pixelShader.get(), desc.geometryShader.get(), desc.hullShader.get(), desc.domainShader.get() },
			desc.bindingLayout.get(), Fail);

		return valid;
	}

	bool ValidateComputePipelineDesc(const ComputePipelineDesc& desc)
	{
		bool valid = true;
		auto Fail = [&](const std::string& reason) { RS_RHI_LOG_ERROR("Invalid compute pipeline '{}': {}", desc.name, reason); valid = false; };

		if (!desc.bindingLayout)
			Fail("bindingLayout is null.");
		if (!desc.shader)
			Fail("shader is null.");
		else if (!desc.shader->HasStage(ShaderTypeFlag::Compute))
			Fail(std::format("Shader '{}' has no compiled compute stage.", desc.shader->GetDesc().path));
		ValidateBindlessShaders({ desc.shader.get() }, desc.bindingLayout.get(), Fail);
		return valid;
	}

	bool ValidateQueryHeapDesc(const QueryHeapDesc& desc)
	{
		if (desc.count == 0)
		{
			RS_RHI_LOG_ERROR("Invalid query heap '{}': count is 0.", desc.name);
			return false;
		}
		return true;
	}

	uint32 CalculateMipCount(uint32 width, uint32 height)
	{
		uint32 size = std::max(width, height);
		uint32 count = 1;
		while (size > 1)
		{
			size >>= 1;
			++count;
		}
		return count;
	}

	bool IsStateAllowedForBuffer(const BufferDesc& desc, ResourceState state)
	{
		// Upload heaps must stay in GenericRead and readback heaps in CopyDest.
		if (desc.memoryType == MemoryType::Upload)
			return state == ResourceState::GenericRead || HasAllFlags(ResourceState::GenericRead, state);
		if (desc.memoryType == MemoryType::Readback)
			return state == ResourceState::CopyDest;

		const ResourceState textureOnly = ResourceState::RenderTarget | ResourceState::DepthWrite | ResourceState::DepthRead
			| ResourceState::Present | ResourceState::ResolveDest | ResourceState::ResolveSource;
		if (HasAnyFlag(state, textureOnly))
			return false;
		if (HasAnyFlag(state, ResourceState::UnorderedAccess) && !HasAnyFlag(desc.usage, BufferUsage::UnorderedAccess))
			return false;
		return true;
	}

	bool IsStateAllowedForTexture(const TextureDesc& desc, ResourceState state)
	{
		const ResourceState bufferOnly = ResourceState::VertexAndConstantBuffer | ResourceState::IndexBuffer
			| ResourceState::IndirectArgument | ResourceState::Predication;
		if (HasAnyFlag(state, bufferOnly))
			return false;
		if (HasAnyFlag(state, ResourceState::RenderTarget) && !HasAnyFlag(desc.usage, TextureUsage::RenderTarget))
			return false;
		if (HasAnyFlag(state, ResourceState::DepthWrite | ResourceState::DepthRead) && !HasAnyFlag(desc.usage, TextureUsage::DepthStencil))
			return false;
		if (HasAnyFlag(state, ResourceState::UnorderedAccess) && !HasAnyFlag(desc.usage, TextureUsage::UnorderedAccess))
			return false;
		return true;
	}
	bool ResolveBufferViewDesc(const BufferDesc& buffer, BufferViewDesc& desc)
	{
		bool valid = true;
		auto Fail = [&](const std::string& reason) { RS_RHI_LOG_ERROR("Invalid {} view of buffer '{}': {}", ToString(desc.type), buffer.name, reason); valid = false; };

		if (desc.type == BufferViewType::AccelerationStructure)
		{
			if (!HasAnyFlag(buffer.usage, BufferUsage::AccelerationStructure))
				Fail("the buffer has no AccelerationStructure usage.");
			if (desc.writable)
				Fail("acceleration structure views are read only. Build the structure with BuildAccelerationStructure.");
			if (desc.firstElement != 0 || (desc.elementCount != 0 && desc.elementCount != buffer.GetSizeInBytes()))
				Fail("acceleration structure views always see the whole buffer.");
			desc.firstElement = 0;
			desc.elementCount = buffer.GetSizeInBytes();
			return valid;
		}
		if (HasAnyFlag(buffer.usage, BufferUsage::AccelerationStructure))
		{
			Fail("an acceleration structure buffer can only have an AccelerationStructure view.");
			return false;
		}

		const BufferUsage needed = desc.writable ? BufferUsage::UnorderedAccess : BufferUsage::ShaderResource;
		if (!HasAnyFlag(buffer.usage, needed))
			Fail(std::format("the buffer has no {} usage.", desc.writable ? "UnorderedAccess" : "ShaderResource"));

		const uint64 sizeInBytes = buffer.GetSizeInBytes();
		uint64 elementSize = 0;
		switch (desc.type)
		{
		case BufferViewType::Structured:
			if (desc.stride == 0)
				desc.stride = buffer.elementSize;
			if (desc.format != Format::UNKNOWN)
				Fail("structured views have no format.");
			elementSize = desc.stride;
			if (elementSize == 0)
				Fail("the stride is 0.");
			break;
		case BufferViewType::Raw:
			elementSize = 4;
			break;
		case BufferViewType::Typed:
			if (desc.format == Format::UNKNOWN)
				desc.format = buffer.format;
			if (desc.format == Format::UNKNOWN || desc.format >= Format::COUNT || IsCompressedFormat(desc.format) || IsDepthFormat(desc.format))
				Fail("typed views need a color format (set BufferViewDesc::format or BufferDesc::format).");
			else
				elementSize = GetFormatBitsPerPixel(desc.format) / 8;
			break;
		}
		if (!valid || elementSize == 0)
			return false;

		const uint64 totalElements = sizeInBytes / elementSize;
		if (desc.firstElement >= totalElements)
			Fail(std::format("firstElement {} is outside the buffer ({} elements of {} bytes).", desc.firstElement, totalElements, elementSize));
		else if (desc.elementCount == 0)
			desc.elementCount = totalElements - desc.firstElement;
		else if (desc.firstElement + desc.elementCount > totalElements)
			Fail(std::format("elements {} to {} are outside the buffer ({} elements of {} bytes).", desc.firstElement, desc.firstElement + desc.elementCount, totalElements, elementSize));
		return valid;
	}

	bool ResolveTextureViewDesc(const TextureDesc& texture, TextureViewDesc& desc)
	{
		bool valid = true;
		auto Fail = [&](const std::string& reason) { RS_RHI_LOG_ERROR("Invalid view of texture '{}': {}", texture.name, reason); valid = false; };

		const TextureUsage needed = desc.writable ? TextureUsage::UnorderedAccess : TextureUsage::ShaderResource;
		if (!HasAnyFlag(texture.usage, needed))
			Fail(std::format("the texture has no {} usage.", desc.writable ? "UnorderedAccess" : "ShaderResource"));
		if (desc.writable && texture.sampleCount > 1)
			Fail("multisampled textures cannot have read/write views.");

		if (desc.format == Format::UNKNOWN)
			desc.format = texture.format;

		const uint32 mipLevels = std::max(1u, texture.mipLevels);
		if (desc.firstMip >= mipLevels)
			Fail(std::format("firstMip {} is outside the texture ({} mips).", desc.firstMip, mipLevels));
		else if (desc.mipCount == 0)
			desc.mipCount = desc.writable ? 1 : mipLevels - desc.firstMip;
		else if (desc.firstMip + desc.mipCount > mipLevels)
			Fail(std::format("mips {} to {} are outside the texture ({} mips).", desc.firstMip, desc.firstMip + desc.mipCount, mipLevels));
		if (desc.writable && desc.mipCount != 1)
			Fail(std::format("read/write views use exactly one mip, got {}.", desc.mipCount));

		const uint32 slices = std::max(1u, texture.arraySize);
		if (desc.firstSlice >= slices)
			Fail(std::format("firstSlice {} is outside the texture ({} slices).", desc.firstSlice, slices));
		else if (desc.sliceCount == 0)
			desc.sliceCount = slices - desc.firstSlice;
		else if (desc.firstSlice + desc.sliceCount > slices)
			Fail(std::format("slices {} to {} are outside the texture ({} slices).", desc.firstSlice, desc.firstSlice + desc.sliceCount, slices));
		return valid;
	}

	BufferViewDesc GetDefaultBufferViewDesc(const BufferDesc& buffer, bool writable)
	{
		BufferViewDesc desc;
		desc.writable = writable;
		if (HasAnyFlag(buffer.usage, BufferUsage::AccelerationStructure))
			desc.type = BufferViewType::AccelerationStructure;
		else if (HasAnyFlag(buffer.usage, BufferUsage::Raw))
			desc.type = BufferViewType::Raw;
		else if (buffer.format != Format::UNKNOWN)
			desc.type = BufferViewType::Typed;
		else
			desc.type = BufferViewType::Structured;
		return desc;
	}

	TextureViewDesc GetDefaultTextureViewDesc(const TextureDesc& texture, bool writable)
	{
		TextureViewDesc desc;
		desc.writable = writable;
		(void)texture;
		return desc;
	}
}
