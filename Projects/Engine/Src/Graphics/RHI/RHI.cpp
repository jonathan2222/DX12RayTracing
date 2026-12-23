#include "PreCompiled.h"
#include <chrono>
#include <mutex>
#include <unordered_map>
#include <algorithm>
#include <atomic>
#include "Graphics/RHI/RHI.h"

#include "Graphics/RHI/RHIValidation.h"
#include "Graphics/RHI/RHIShaderPreprocessor.h"
#include <unordered_set>
#include <array>
#include "Graphics/RenderCore.h"

// Backends. This is the only file in Graphics/RHI that knows about them.
#include "DX12/RHI/DXRHIFactory.h"

namespace RS::RHI
{
	// --------------------------------------------------- ToString ---------------------------------------------------
	const char* ToString(GraphicsAPI api)
	{
		switch (api)
		{
		case GraphicsAPI::DX12:		return "DX12";
		case GraphicsAPI::Vulkan:	return "Vulkan";
		default:					return "Unknown";
		}
	}

	template<typename EnumType>
	static std::string FlagsToString(EnumType value, std::initializer_list<std::pair<EnumType, const char*>> names, const char* noneName)
	{
		using U = std::underlying_type_t<EnumType>;
		if ((U)value == 0)
			return noneName;
		std::string result;
		U remaining = (U)value;
		for (const auto& [flag, name] : names)
		{
			if ((U)flag != 0 && (remaining & (U)flag) == (U)flag)
			{
				if (!result.empty())
					result += " | ";
				result += name;
				remaining &= ~(U)flag;
			}
		}
		if (remaining != 0)
			result += std::format("{}0x{:X}", result.empty() ? "" : " | ", remaining);
		return result;
	}

	std::string ToString(ResourceState state)
	{
		using S = ResourceState;
		return FlagsToString(state, {
			{ S::GenericRead, "GenericRead" }, { S::ShaderResource, "ShaderResource" },
			{ S::VertexAndConstantBuffer, "VertexAndConstantBuffer" }, { S::IndexBuffer, "IndexBuffer" },
			{ S::RenderTarget, "RenderTarget" }, { S::UnorderedAccess, "UnorderedAccess" },
			{ S::DepthWrite, "DepthWrite" }, { S::DepthRead, "DepthRead" },
			{ S::NonPixelShaderResource, "NonPixelShaderResource" }, { S::PixelShaderResource, "PixelShaderResource" },
			{ S::IndirectArgument, "IndirectArgument" }, { S::CopyDest, "CopyDest" }, { S::CopySource, "CopySource" },
			{ S::ResolveDest, "ResolveDest" }, { S::ResolveSource, "ResolveSource" },
			{ S::Present, "Present" }, { S::Predication, "Predication" }, { S::AccelerationStructure, "AccelerationStructure" } }, "Common");
	}

	std::string ToString(BufferUsage usage)
	{
		using U = BufferUsage;
		return FlagsToString(usage, {
			{ U::Vertex, "Vertex" }, { U::Index, "Index" }, { U::Constant, "Constant" }, { U::ShaderResource, "ShaderResource" },
			{ U::UnorderedAccess, "UnorderedAccess" }, { U::IndirectArgs, "IndirectArgs" }, { U::Raw, "Raw" },
			{ U::AccelerationStructure, "AccelerationStructure" } }, "None");
	}

	std::string ToString(TextureUsage usage)
	{
		using U = TextureUsage;
		return FlagsToString(usage, {
			{ U::ShaderResource, "ShaderResource" }, { U::RenderTarget, "RenderTarget" },
			{ U::DepthStencil, "DepthStencil" }, { U::UnorderedAccess, "UnorderedAccess" } }, "None");
	}

	const char* ToString(MemoryType type)
	{
		switch (type)
		{
		case MemoryType::GPU:		return "GPU";
		case MemoryType::Upload:	return "Upload";
		case MemoryType::Readback:	return "Readback";
		default:					return "Unknown";
		}
	}

	const char* ToString(TextureDimension dimension)
	{
		switch (dimension)
		{
		case TextureDimension::Texture2D:		return "Texture2D";
		case TextureDimension::Texture2DArray:	return "Texture2DArray";
		case TextureDimension::TextureCube:		return "TextureCube";
		default:								return "Unknown";
		}
	}

	const char* ToString(QueueType type)
	{
		switch (type)
		{
		case QueueType::Graphics:	return "Graphics";
		case QueueType::Compute:	return "Compute";
		case QueueType::Copy:		return "Copy";
		default:					return "Unknown";
		}
	}

	const char* ToString(StateTracking tracking)
	{
		return tracking == StateTracking::Explicit ? "Explicit" : "Automatic";
	}

	bool IsWriteState(ResourceState state)
	{
		return HasAnyFlag(state, WriteResourceStates);
	}

	ResourceState GetQueueResourceStates(QueueType queue)
	{
		using S = ResourceState;
		switch (queue)
		{
		case QueueType::Compute:
			return S::VertexAndConstantBuffer | S::UnorderedAccess | S::NonPixelShaderResource | S::IndirectArgument | S::CopyDest | S::CopySource
				| S::AccelerationStructure;
		case QueueType::Copy:
			return S::CopyDest | S::CopySource;
		default:
			return (S)~0u;
		}
	}

	bool IsStateValidOnQueue(ResourceState state, QueueType queue)
	{
		// Common is 0, so it is always a subset.
		return HasAllFlags(GetQueueResourceStates(queue), state);
	}

	ResourceState AdaptStateToQueue(ResourceState state, QueueType queue)
	{
		if (queue == QueueType::Compute && HasAnyFlag(state, ResourceState::NonPixelShaderResource))
			return state & ~ResourceState::PixelShaderResource;
		return state;
	}

	bool IsStateCompatible(ResourceState current, ResourceState required)
	{
		if (current == required)
			return true;
		// Common (0) and write states need an exact match.
		if (required == ResourceState::Common || IsWriteState(required) || IsWriteState(current))
			return false;
		return HasAllFlags(current, required);
	}

	const char* ToString(BindingType type)
	{
		switch (type)
		{
		case BindingType::PushConstants:			return "PushConstants";
		case BindingType::ConstantBuffer:			return "ConstantBuffer";
		case BindingType::ShaderResourceBuffer:		return "ShaderResourceBuffer";
		case BindingType::UnorderedAccessBuffer:	return "UnorderedAccessBuffer";
		case BindingType::DescriptorTable:			return "DescriptorTable";
		default:									return "Unknown";
		}
	}

	namespace Experimental
	{
		const char* ToString(Feature feature)
		{
			switch (feature)
			{
			case Feature::Predication:			return "Predication";
			case Feature::AliasingBarriers:		return "AliasingBarriers";
			case Feature::ExecuteIndirect:		return "ExecuteIndirect";
			case Feature::Raytracing:			return "Raytracing";
			case Feature::MeshShaders:			return "MeshShaders";
			case Feature::VariableRateShading:	return "VariableRateShading";
			default:							return "Unknown";
			}
		}
	}

	// ------------------------------------------------- Descriptions -------------------------------------------------
	BufferDesc BufferDesc::VertexBuffer(const std::string& name, uint64 vertexCount, uint32 vertexStride, MemoryType memory)
	{
		BufferDesc desc;
		desc.name = name;
		desc.elementCount = vertexCount;
		desc.elementSize = vertexStride;
		desc.usage = BufferUsage::Vertex | BufferUsage::ShaderResource;
		desc.memoryType = memory;
		return desc;
	}

	BufferDesc BufferDesc::IndexBuffer(const std::string& name, uint64 indexCount, IndexFormat format, MemoryType memory)
	{
		BufferDesc desc;
		desc.name = name;
		desc.elementCount = indexCount;
		desc.elementSize = format == IndexFormat::UInt16 ? 2 : 4;
		desc.usage = BufferUsage::Index;
		desc.memoryType = memory;
		return desc;
	}

	BufferDesc BufferDesc::ConstantBuffer(const std::string& name, uint32 sizeInBytes, MemoryType memory)
	{
		BufferDesc desc;
		desc.name = name;
		desc.elementCount = 1;
		desc.elementSize = (sizeInBytes + 255u) & ~255u; // Constant buffers must be 256 byte aligned.
		desc.usage = BufferUsage::Constant;
		desc.memoryType = memory;
		return desc;
	}

	BufferDesc BufferDesc::StructuredBuffer(const std::string& name, uint64 elementCount, uint32 elementSize, bool unorderedAccess)
	{
		BufferDesc desc;
		desc.name = name;
		desc.elementCount = elementCount;
		desc.elementSize = elementSize;
		desc.usage = BufferUsage::ShaderResource | (unorderedAccess ? BufferUsage::UnorderedAccess : BufferUsage::None);
		return desc;
	}

	BufferDesc BufferDesc::RawBuffer(const std::string& name, uint64 sizeInBytes, bool unorderedAccess)
	{
		BufferDesc desc;
		desc.name = name;
		desc.elementCount = sizeInBytes / 4;
		desc.elementSize = 4;
		desc.usage = BufferUsage::ShaderResource | BufferUsage::Raw | (unorderedAccess ? BufferUsage::UnorderedAccess : BufferUsage::None);
		return desc;
	}

	BufferDesc BufferDesc::AccelerationStructure(const std::string& name, uint64 sizeInBytes)
	{
		BufferDesc desc;
		desc.name = name;
		desc.elementCount = sizeInBytes;
		desc.elementSize = 1;
		desc.usage = BufferUsage::AccelerationStructure;
		return desc;
	}

	BufferDesc BufferDesc::UploadBuffer(const std::string& name, uint64 sizeInBytes)
	{
		BufferDesc desc;
		desc.name = name;
		desc.elementCount = sizeInBytes;
		desc.elementSize = 1;
		desc.memoryType = MemoryType::Upload;
		return desc;
	}

	BufferDesc BufferDesc::ReadbackBuffer(const std::string& name, uint64 sizeInBytes)
	{
		BufferDesc desc;
		desc.name = name;
		desc.elementCount = sizeInBytes;
		desc.elementSize = 1;
		desc.memoryType = MemoryType::Readback;
		return desc;
	}

	TextureDesc TextureDesc::Texture2D(const std::string& name, uint32 width, uint32 height, Format format, TextureUsage usage, uint32 mipLevels)
	{
		TextureDesc desc;
		desc.name = name;
		desc.width = width;
		desc.height = height;
		desc.format = format;
		desc.usage = usage;
		desc.mipLevels = mipLevels;
		return desc;
	}

	TextureDesc TextureDesc::RenderTarget(const std::string& name, uint32 width, uint32 height, Format format, const ClearValue& clearValue)
	{
		TextureDesc desc = Texture2D(name, width, height, format, TextureUsage::RenderTarget | TextureUsage::ShaderResource);
		desc.clearValue = clearValue;
		return desc;
	}

	TextureDesc TextureDesc::DepthStencil(const std::string& name, uint32 width, uint32 height, Format format, float clearDepth, uint8 clearStencil)
	{
		TextureDesc desc = Texture2D(name, width, height, format, TextureUsage::DepthStencil);
		desc.clearValue = ClearValue::DepthStencil(clearDepth, clearStencil);
		return desc;
	}

	TextureDesc TextureDesc::ReadableDepthStencil(const std::string& name, uint32 width, uint32 height, Format format, float clearDepth, uint8 clearStencil)
	{
		TextureDesc desc = DepthStencil(name, width, height, format, clearDepth, clearStencil);
		desc.usage = desc.usage | TextureUsage::ShaderResource;
		return desc;
	}

	TextureDesc TextureDesc::TextureCube(const std::string& name, uint32 size, Format format)
	{
		TextureDesc desc = Texture2D(name, size, size, format);
		desc.dimension = TextureDimension::TextureCube;
		desc.arraySize = 6;
		return desc;
	}

	BindingParameter BindingParameter::PushConstants(uint32 shaderRegister, uint32 num32BitValues, uint32 space, ShaderVisibility visibility)
	{
		BindingParameter param;
		param.type = BindingType::PushConstants;
		param.shaderRegister = shaderRegister;
		param.num32BitValues = num32BitValues;
		param.registerSpace = space;
		param.visibility = visibility;
		return param;
	}

	BindingParameter BindingParameter::ConstantBuffer(uint32 shaderRegister, uint32 space, ShaderVisibility visibility)
	{
		BindingParameter param;
		param.type = BindingType::ConstantBuffer;
		param.shaderRegister = shaderRegister;
		param.registerSpace = space;
		param.visibility = visibility;
		return param;
	}

	BindingParameter BindingParameter::BufferSRV(uint32 shaderRegister, uint32 space, ShaderVisibility visibility)
	{
		BindingParameter param = ConstantBuffer(shaderRegister, space, visibility);
		param.type = BindingType::ShaderResourceBuffer;
		return param;
	}

	BindingParameter BindingParameter::BufferUAV(uint32 shaderRegister, uint32 space, ShaderVisibility visibility)
	{
		BindingParameter param = ConstantBuffer(shaderRegister, space, visibility);
		param.type = BindingType::UnorderedAccessBuffer;
		return param;
	}

	BindingParameter BindingParameter::Table(const std::vector<DescriptorRange>& ranges, ShaderVisibility visibility)
	{
		BindingParameter param;
		param.type = BindingType::DescriptorTable;
		param.ranges = ranges;
		param.visibility = visibility;
		return param;
	}

	// --------------------------------------------------- Resources ---------------------------------------------------
	bool Buffer::Write(const void* pData, uint64 sizeInBytes, uint64 offsetInBytes)
	{
		RS_RHI_VERIFY(m_Desc.memoryType == MemoryType::Upload, false, "Buffer::Write: '{}' is a {} buffer, only Upload buffers can be written from the CPU.", m_Desc.name, ToString(m_Desc.memoryType));
		RS_RHI_VERIFY(pData != nullptr, false, "Buffer::Write: pData is null for '{}'.", m_Desc.name);
		RS_RHI_VERIFY(offsetInBytes + sizeInBytes <= GetSize(), false, "Buffer::Write: Writing {} bytes at offset {} is out of range for '{}' ({} bytes).", sizeInBytes, offsetInBytes, m_Desc.name, GetSize());

		uint8* pMapped = (uint8*)Map();
		if (!pMapped)
			return false;
		memcpy(pMapped + offsetInBytes, pData, sizeInBytes);
		Unmap();
		return true;
	}

	Buffer::~Buffer() = default;

	BufferView* Buffer::GetDefaultView() { return GetDefaultViewImpl(false); }
	BufferView* Buffer::GetDefaultRWView() { return GetDefaultViewImpl(true); }

	BufferView* Buffer::GetDefaultViewImpl(bool writable)
	{
		std::lock_guard<std::mutex> lock(m_DefaultViewMutex);
		std::unique_ptr<BufferView>& pView = m_pDefaultViews[writable ? 1 : 0];
		if (!pView)
		{
			const bool accelerationStructure = HasAnyFlag(m_Desc.usage, BufferUsage::AccelerationStructure);
			RS_RHI_VERIFY(!(accelerationStructure && writable), nullptr, "Acceleration structure '{}' has no read/write view. Build it with BuildAccelerationStructure.", m_Desc.name);
			const BufferUsage needed = accelerationStructure ? BufferUsage::AccelerationStructure : writable ? BufferUsage::UnorderedAccess : BufferUsage::ShaderResource;
			RS_RHI_VERIFY(HasAnyFlag(m_Desc.usage, needed), nullptr, "Buffer '{}' has no {} usage, so it has no default {}view.",
				m_Desc.name, writable ? "UnorderedAccess" : "ShaderResource", writable ? "read/write " : "");
			pView = CreateDefaultView(writable);
			RS_RHI_VERIFY(pView != nullptr, nullptr, "Failed to create the default {}view of buffer '{}'.", writable ? "read/write " : "", m_Desc.name);
		}
		return pView.get();
	}

	Texture::~Texture() = default;

	TextureView* Texture::GetDefaultView() { return GetDefaultViewImpl(false); }
	TextureView* Texture::GetDefaultRWView() { return GetDefaultViewImpl(true); }

	TextureView* Texture::GetDefaultViewImpl(bool writable)
	{
		std::lock_guard<std::mutex> lock(m_DefaultViewMutex);
		std::unique_ptr<TextureView>& pView = m_pDefaultViews[writable ? 1 : 0];
		if (!pView)
		{
			const TextureUsage needed = writable ? TextureUsage::UnorderedAccess : TextureUsage::ShaderResource;
			RS_RHI_VERIFY(HasAnyFlag(m_Desc.usage, needed), nullptr, "Texture '{}' has no {} usage, so it has no default {}view.",
				m_Desc.name, writable ? "UnorderedAccess" : "ShaderResource", writable ? "read/write " : "");
			pView = CreateDefaultView(writable);
			RS_RHI_VERIFY(pView != nullptr, nullptr, "Failed to create the default {}view of texture '{}'.", writable ? "read/write " : "", m_Desc.name);
		}
		return pView.get();
	}

	const char* ToString(BufferViewType type)
	{
		switch (type)
		{
		case BufferViewType::Structured:	return "Structured";
		case BufferViewType::Raw:			return "Raw";
		case BufferViewType::Typed:			return "Typed";
		case BufferViewType::AccelerationStructure:	return "AccelerationStructure";
		default:							return "Unknown";
		}
	}

	bool Shader::UsesBindlessLayout() const
	{
		return ShaderPreprocessor::IsRShaderPath(m_Desc.path);
	}

	std::string Shader::GetDiskPath(const std::string& path, bool isInternalPath)
	{
		std::string finalPath(Engine::GetDataFilePath(isInternalPath));
		finalPath += RS_SHADER_PATH;
		finalPath += path;
		return finalPath;
	}

	// ------------------------------------------------ Command context ------------------------------------------------
	void CommandContext::SetBindings(const ShaderBindingLayout& layout, const void* pBindings)
	{
		RS_RHI_VERIFY_VOID(!m_IsFinished, "SetBindings: context '{}' is already finished.", m_Name);
		RS_RHI_VERIFY_VOID(pBindings != nullptr, "SetBindings: the bindings are null.");

		// The bound pipeline must be an .rshader pipeline compiled for this struct.
		const BindingLayout* pPipelineLayout = nullptr;
		const std::string* pPipelineName = nullptr;
		std::array<const Shader*, 6> shaders = {};
		if (m_IsComputePipelineBound && m_pBoundComputePipeline)
		{
			const ComputePipelineDesc& desc = m_pBoundComputePipeline->GetDesc();
			pPipelineLayout = desc.bindingLayout.get();
			pPipelineName = &desc.name;
			shaders[0] = desc.shader.get();
		}
		else if (!m_IsComputePipelineBound && m_pBoundGraphicsPipeline)
		{
			const GraphicsPipelineDesc& desc = m_pBoundGraphicsPipeline->GetDesc();
			pPipelineLayout = desc.bindingLayout.get();
			pPipelineName = &desc.name;
			shaders = { desc.shader.get(), desc.vertexShader.get(), desc.pixelShader.get(), desc.geometryShader.get(), desc.hullShader.get(), desc.domainShader.get() };
		}
		RS_RHI_VERIFY_VOID(pPipelineLayout != nullptr, "SetBindings('{}'): no pipeline is bound on '{}'. Call SetPipeline first.", layout.GetName(), m_Name);
		RS_RHI_VERIFY_VOID(pPipelineLayout->GetDesc().bindless, "SetBindings('{}'): pipeline '{}' does not use the bindless binding layout. Only .rshader pipelines take ShaderBindings.",
			layout.GetName(), *pPipelineName);
		for (const Shader* pShader : shaders)
		{
			if (pShader && pShader->GetDesc().bindings && pShader->GetDesc().bindings != &layout)
			{
				RS_RHI_LOG_ERROR("SetBindings('{}'): pipeline '{}' has shader '{}' that was compiled with the bindings struct '{}'.",
					layout.GetName(), *pPipelineName, pShader->GetDesc().path, pShader->GetDesc().bindings->GetName());
				return;
			}
		}

		Device* pDevice = Device::Get();
		const uint32 size = layout.GetConstantBufferSize();
		uint8 stackData[1024];
		std::vector<uint8> heapData;
		uint8* pData = stackData;
		if (size > sizeof(stackData))
		{
			heapData.resize(size);
			pData = heapData.data();
		}
		layout.Pack(pBindings, pData, InvalidBindlessIndex);

		// Missing or wrong resources are reported once per struct member, so a broken draw does not flood the log.
		static std::mutex s_ReportedMutex;
		static std::unordered_set<std::string> s_Reported;
		auto ReportOnce = [&](const ShaderBindingEntry& entry, const std::string& message)
			{
				std::lock_guard<std::mutex> lock(s_ReportedMutex);
				if (s_Reported.insert(layout.GetName() + "::" + entry.name).second)
					RS_RHI_LOG_ERROR("SetBindings('{}') for pipeline '{}': {} The shader reads zeros instead. (Reported once.)", layout.GetName(), *pPipelineName, message);
			};

		const ResourceState readState = m_IsComputePipelineBound ? ResourceState::NonPixelShaderResource : ResourceState::ShaderResource;
		const uint8* pSrc = (const uint8*)pBindings;
		for (const ShaderBindingEntry& entry : layout.GetEntries())
		{
			if (!IsResource(entry.kind))
				continue;

			bool valid = true;
			if (entry.kind == ShaderBindingKind::AccelerationStructure)
			{
				// Optional: unset gives the shader an empty scene, so it can run without ray tracing.
				BufferView* pView = ((const AccelerationStructureBinding*)(pSrc + entry.memberOffset))->GetView();
				if (!pView)
				{
					valid = false;
				}
				else if (pView->GetDesc().type != BufferViewType::AccelerationStructure || pView->GetBindlessIndex() == InvalidBindlessIndex)
				{
					ReportOnce(entry, std::format("'{}' needs an acceleration structure, got a {} view of '{}'.", entry.name,
						ToString(pView->GetDesc().type), pView->GetBuffer().GetName()));
					valid = false;
				}
				else
				{
					RequireState(pView->GetBuffer(), ResourceState::AccelerationStructure);
				}
			}
			else if (IsTexture(entry.kind))
			{
				TextureView* pView = ((const TextureBinding*)(pSrc + entry.memberOffset))->GetView();
				if (!pView)
				{
					ReportOnce(entry, std::format("'{}' is not set.", entry.name));
					valid = false;
				}
				else if (pView->IsWritable() != IsWritable(entry.kind) || pView->GetBindlessIndex() == InvalidBindlessIndex)
				{
					ReportOnce(entry, std::format("'{}' needs a {} view, got a {} view of '{}'.", entry.name, IsWritable(entry.kind) ? "read/write" : "read only",
						pView->IsWritable() ? "read/write" : "read only", pView->GetTexture().GetName()));
					valid = false;
				}
				else
				{
					RequireState(pView->GetTexture(), IsWritable(entry.kind) ? ResourceState::UnorderedAccess : readState);
				}
			}
			else
			{
				BufferView* pView = ((const BufferBinding*)(pSrc + entry.memberOffset))->GetView();
				if (!pView)
				{
					ReportOnce(entry, std::format("'{}' is not set.", entry.name));
					valid = false;
				}
				else if (pView->IsWritable() != IsWritable(entry.kind) || pView->GetBindlessIndex() == InvalidBindlessIndex)
				{
					ReportOnce(entry, std::format("'{}' needs a {} view, got a {} view of '{}'.", entry.name, IsWritable(entry.kind) ? "read/write" : "read only",
						pView->IsWritable() ? "read/write" : "read only", pView->GetBuffer().GetName()));
					valid = false;
				}
				else if (pView->GetBuffer().GetDesc().memoryType == MemoryType::GPU)
				{
					RequireState(pView->GetBuffer(), IsWritable(entry.kind) ? ResourceState::UnorderedAccess : readState);
				}
			}

			if (!valid)
			{
				const uint32 nullIndex = pDevice->GetNullBindlessIndex(entry.kind);
				memcpy(pData + entry.cbufferOffset, &nullIndex, sizeof(nullIndex));
			}
		}

		SetDynamicConstantBuffer(0, size, pData);
	}

	void CommandContext::SetRenderTarget(Texture* pColorTarget, Texture* pDepthTarget)
	{
		if (pColorTarget)
		{
			Texture* targets[] = { pColorTarget };
			SetRenderTargets(targets, pDepthTarget);
		}
		else
		{
			SetRenderTargets({}, pDepthTarget);
		}
	}

	void CommandContext::SetDepthTarget(Texture* pDepthTarget, bool readOnly)
	{
		SetRenderTargets({}, pDepthTarget, readOnly);
	}

	void CommandContext::SetViewportAndScissor(uint32 x, uint32 y, uint32 width, uint32 height)
	{
		Viewport viewport;
		viewport.x = (float)x;
		viewport.y = (float)y;
		viewport.width = (float)width;
		viewport.height = (float)height;
		SetViewport(viewport);
		SetScissor(Rect{ (int32)x, (int32)y, (int32)(x + width), (int32)(y + height) });
	}

	static uint32 DivideRoundUp(uint32 value, uint32 divisor)
	{
		return (value + divisor - 1) / divisor;
	}

	void CommandContext::Dispatch1D(uint32 threadCountX, uint32 groupSizeX)
	{
		RS_RHI_VERIFY_VOID(groupSizeX > 0, "Dispatch1D: group size is 0.");
		Dispatch(DivideRoundUp(threadCountX, groupSizeX), 1, 1);
	}

	void CommandContext::Dispatch2D(uint32 threadCountX, uint32 threadCountY, uint32 groupSizeX, uint32 groupSizeY)
	{
		RS_RHI_VERIFY_VOID(groupSizeX > 0 && groupSizeY > 0, "Dispatch2D: group size is 0.");
		Dispatch(DivideRoundUp(threadCountX, groupSizeX), DivideRoundUp(threadCountY, groupSizeY), 1);
	}

	void CommandContext::Dispatch3D(uint32 threadCountX, uint32 threadCountY, uint32 threadCountZ, uint32 groupSizeX, uint32 groupSizeY, uint32 groupSizeZ)
	{
		RS_RHI_VERIFY_VOID(groupSizeX > 0 && groupSizeY > 0 && groupSizeZ > 0, "Dispatch3D: group size is 0.");
		Dispatch(DivideRoundUp(threadCountX, groupSizeX), DivideRoundUp(threadCountY, groupSizeY), DivideRoundUp(threadCountZ, groupSizeZ));
	}

	// ----------------------------------------------------- Device -----------------------------------------------------
	static std::unique_ptr<Device> s_pDevice;

	bool Device::Create(const DeviceDesc& desc)
	{
		RS_RHI_VERIFY(!s_pDevice, false, "Device::Create: A device already exists. Call Device::Destroy first.");

		RS_RHI_LOG_INFO("Creating {} device (window: {}, {}x{}, vsync: {}, debug layer: {}, GPU validation: {}).",
			ToString(desc.api), desc.pNativeWindowHandle ? "yes" : "no (headless)", desc.width, desc.height,
			desc.vsync, desc.enableDebugLayer, desc.enableGPUValidation);

		if (desc.pNativeWindowHandle && (desc.width == 0 || desc.height == 0))
		{
			RS_RHI_LOG_ERROR("Device::Create: A window was given but the size is {}x{}.", desc.width, desc.height);
			return false;
		}

		RenderCore::InitCommonStates();

		std::unique_ptr<Device> pDevice;
		switch (desc.api)
		{
		case GraphicsAPI::DX12:
			pDevice = DX12::CreateRHIDevice(desc);
			break;
		default:
			RS_RHI_LOG_ERROR("Device::Create: Graphics API {} is not supported.", ToString(desc.api));
			return false;
		}

		if (!pDevice)
		{
			RS_RHI_LOG_ERROR("Device::Create: The backend failed to allocate the device.");
			return false;
		}

		if (!pDevice->Init())
		{
			RS_RHI_LOG_ERROR("Device::Create: Failed to initialize the {} device.", ToString(desc.api));
			pDevice->Shutdown();
			return false;
		}

		s_pDevice = std::move(pDevice);

		const DeviceCapabilities& caps = s_pDevice->GetCapabilities();
		RS_RHI_LOG_INFO("Device created. API: {}, Adapter: {}, Feature level: {}, VRAM: {} MB",
			caps.apiName, caps.adapterName, caps.featureLevel, caps.dedicatedVideoMemory / (1024 * 1024));
		RS_RHI_LOG_INFO("Capabilities: Raytracing: {}, Mesh shaders: {}, VRS: {}, Bindless: {}, Tearing: {}",
			caps.supportsRaytracing, caps.supportsMeshShaders, caps.supportsVariableRateShading, caps.supportsBindlessResources, caps.supportsTearing);
		return true;
	}

	void Device::Destroy()
	{
		if (!s_pDevice)
		{
			RS_RHI_LOG_WARNING("Device::Destroy: No device to destroy.");
			return;
		}
		RS_RHI_LOG_INFO("Destroying {} device.", ToString(s_pDevice->GetAPI()));

		// Everything should be released before the device. Report what is still alive, it is most likely a leak.
		std::vector<ResourceTracker::Entry> liveResources = ResourceTracker::GetSnapshot();
		if (!liveResources.empty())
		{
			RS_RHI_LOG_WARNING("Device::Destroy: {} resource(s) are still alive. They are released with the device:", liveResources.size());
			for (const ResourceTracker::Entry& entry : liveResources)
				RS_RHI_LOG_WARNING("\t[{}] {} '{}'", entry.id, entry.type == ResourceType::Buffer ? "Buffer" : "Texture", entry.name);
		}

		s_pDevice->ReleaseDeviceObjects();
		s_pDevice->WaitForIdle();
		s_pDevice->Shutdown();
		s_pDevice.reset();
	}

	Device* Device::Get()
	{
		RS_RHI_ASSERT(s_pDevice != nullptr, "Device::Get: The device has not been created. Call RHI::Device::Create first.");
		return s_pDevice.get();
	}

	bool Device::IsCreated()
	{
		return s_pDevice != nullptr;
	}

	// ------------------------------------------------ Resource tracker ------------------------------------------------
	namespace
	{
		struct TrackerData
		{
			std::mutex mutex;
			std::unordered_map<const Resource*, ResourceTracker::Entry> entries;
			ResourceTracker::Stats stats;
			uint64 nextID = 0;
			std::chrono::steady_clock::time_point startTime = std::chrono::steady_clock::now();
		};

		TrackerData& GetTrackerData()
		{
			static TrackerData s_Data; // Function static: safe to use from other static objects.
			return s_Data;
		}

		std::atomic<int32>& GetOtherObjectCount()
		{
			static std::atomic<int32> s_Count = 0;
			return s_Count;
		}
	}

	CountedObject::CountedObject() { GetOtherObjectCount().fetch_add(1, std::memory_order_relaxed); }
	CountedObject::CountedObject(const CountedObject&) { GetOtherObjectCount().fetch_add(1, std::memory_order_relaxed); }
	CountedObject::~CountedObject() { GetOtherObjectCount().fetch_sub(1, std::memory_order_relaxed); }

	Resource::~Resource()
	{
		ResourceTracker::Unregister(this);
	}

	void ResourceTracker::Register(const Resource* pResource)
	{
		if (!pResource)
			return;
		TrackerData& data = GetTrackerData();
		uint64 timeMs = GetTimeMs();
		std::lock_guard<std::mutex> lock(data.mutex);
		auto [it, inserted] = data.entries.try_emplace(pResource);
		Entry& entry = it->second;
		if (!inserted)
		{
			// Registered twice: undo the old numbers first.
			(entry.type == ResourceType::Buffer ? data.stats.bufferCount : data.stats.textureCount)--;
			(entry.type == ResourceType::Buffer ? data.stats.bufferBytes : data.stats.textureBytes) -= entry.sizeInBytes;
		}
		entry.id = data.nextID++;
		entry.name = pResource->GetName();
		entry.type = pResource->GetResourceType();
		entry.sizeInBytes = pResource->GetMemorySize();
		entry.creationTimeMs = timeMs;
		(entry.type == ResourceType::Buffer ? data.stats.bufferCount : data.stats.textureCount)++;
		(entry.type == ResourceType::Buffer ? data.stats.bufferBytes : data.stats.textureBytes) += entry.sizeInBytes;
	}

	void ResourceTracker::Unregister(const Resource* pResource)
	{
		TrackerData& data = GetTrackerData();
		std::lock_guard<std::mutex> lock(data.mutex);
		auto it = data.entries.find(pResource);
		if (it == data.entries.end())
			return; // Not an error: resources made outside the Device are not tracked.
		const Entry& entry = it->second;
		(entry.type == ResourceType::Buffer ? data.stats.bufferCount : data.stats.textureCount)--;
		(entry.type == ResourceType::Buffer ? data.stats.bufferBytes : data.stats.textureBytes) -= entry.sizeInBytes;
		data.entries.erase(it);
	}

	ResourceTracker::Stats ResourceTracker::GetStats()
	{
		TrackerData& data = GetTrackerData();
		Stats stats;
		{
			std::lock_guard<std::mutex> lock(data.mutex);
			stats = data.stats;
		}
		stats.otherCount = (uint32)std::max(0, GetOtherObjectCount().load(std::memory_order_relaxed));
		return stats;
	}

	std::vector<ResourceTracker::Entry> ResourceTracker::GetSnapshot()
	{
		TrackerData& data = GetTrackerData();
		std::vector<Entry> result;
		{
			std::lock_guard<std::mutex> lock(data.mutex);
			result.reserve(data.entries.size());
			for (auto& [pResource, entry] : data.entries)
				result.push_back(entry);
		}
		std::sort(result.begin(), result.end(), [](const Entry& a, const Entry& b) { return a.id < b.id; });
		return result;
	}

	uint32 ResourceTracker::GetLiveCount()
	{
		TrackerData& data = GetTrackerData();
		std::lock_guard<std::mutex> lock(data.mutex);
		return (uint32)data.entries.size();
	}

	uint64 ResourceTracker::GetTimeMs()
	{
		auto now = std::chrono::steady_clock::now();
		return (uint64)std::chrono::duration_cast<std::chrono::milliseconds>(now - GetTrackerData().startTime).count();
	}

	Ref<Buffer> Device::CreateBuffer(const BufferDesc& desc, const void* pInitialData)
	{
		if (!Validation::ValidateBufferDesc(desc, pInitialData))
			return nullptr;
		if (HasAnyFlag(desc.usage, BufferUsage::AccelerationStructure) && !m_Capabilities.supportsRaytracing)
		{
			RS_RHI_LOG_ERROR("Invalid buffer '{}': the device does not support ray tracing (Capabilities::supportsRaytracing).", desc.name);
			return nullptr;
		}
		Ref<Buffer> pBuffer = CreateBufferImpl(desc, pInitialData);
		if (!pBuffer)
			RS_RHI_LOG_ERROR("Failed to create buffer '{}'.", desc.name);
		else
			ResourceTracker::Register(pBuffer.get());
		if (pBuffer)
			RS_RHI_LOG_DEBUG("Created buffer '{}' ({} x {} bytes, usage: {}, memory: {}).", desc.name, desc.elementCount, desc.elementSize, ToString(desc.usage), ToString(desc.memoryType));
		return pBuffer;
	}

	Ref<Texture> Device::CreateTexture(const TextureDesc& desc, const TextureData* pInitialData, uint32 initialDataCount)
	{
		TextureDesc finalDesc = desc;
		if (finalDesc.mipLevels == 0)
			finalDesc.mipLevels = Validation::CalculateMipCount(desc.width, desc.height);

		if (!Validation::ValidateTextureDesc(finalDesc, pInitialData, initialDataCount))
			return nullptr;
		Ref<Texture> pTexture = CreateTextureImpl(finalDesc, pInitialData, initialDataCount);
		if (!pTexture)
			RS_RHI_LOG_ERROR("Failed to create texture '{}'.", desc.name);
		else
			ResourceTracker::Register(pTexture.get());
		if (pTexture)
			RS_RHI_LOG_DEBUG("Created texture '{}' ({}x{}, {} mips, {}, usage: {}).", desc.name, finalDesc.width, finalDesc.height,
				finalDesc.mipLevels, RS::ToString(finalDesc.format), ToString(finalDesc.usage));
		return pTexture;
	}

	Ref<Texture> Device::CreateTexture2D(const std::string& name, uint32 width, uint32 height, Format format, const void* pData)
	{
		TextureData data;
		data.pData = pData;
		data.rowPitch = GetFormatRowPitch(format, width);
		return CreateTexture(TextureDesc::Texture2D(name, width, height, format), pData ? &data : nullptr, pData ? 1 : 0);
	}

	Ref<Sampler> Device::CreateSampler(const SamplerDesc& desc)
	{
		if (!Validation::ValidateSamplerDesc(desc))
			return nullptr;
		Ref<Sampler> pSampler = CreateSamplerImpl(desc);
		if (!pSampler)
			RS_RHI_LOG_ERROR("Failed to create sampler.");
		return pSampler;
	}

	Ref<Shader> Device::CreateShader(const ShaderDesc& desc)
	{
		if (!Validation::ValidateShaderDesc(desc))
			return nullptr;
		Ref<Shader> pShader = CreateShaderImpl(desc);
		if (!pShader)
			RS_RHI_LOG_ERROR("Failed to create shader '{}'. See the shader compiler errors above.", desc.path);
		else
			RS_RHI_LOG_DEBUG("Created shader '{}'.", desc.path);
		return pShader;
	}

	Ref<BufferView> Device::CreateBufferView(const Ref<Buffer>& pBuffer, const BufferViewDesc& desc)
	{
		RS_RHI_VERIFY(pBuffer != nullptr, nullptr, "CreateBufferView: the buffer is null.");
		BufferViewDesc finalDesc = desc;
		if (!Validation::ResolveBufferViewDesc(pBuffer->GetDesc(), finalDesc))
			return nullptr;
		Ref<BufferView> pView = CreateBufferViewImpl(pBuffer, finalDesc);
		if (!pView)
			RS_RHI_LOG_ERROR("Failed to create a {} view of buffer '{}'.", ToString(finalDesc.type), pBuffer->GetName());
		return pView;
	}

	Ref<TextureView> Device::CreateTextureView(const Ref<Texture>& pTexture, const TextureViewDesc& desc)
	{
		RS_RHI_VERIFY(pTexture != nullptr, nullptr, "CreateTextureView: the texture is null.");
		TextureViewDesc finalDesc = desc;
		if (!Validation::ResolveTextureViewDesc(pTexture->GetDesc(), finalDesc))
			return nullptr;
		Ref<TextureView> pView = CreateTextureViewImpl(pTexture, finalDesc);
		if (!pView)
			RS_RHI_LOG_ERROR("Failed to create a view of texture '{}'.", pTexture->GetName());
		return pView;
	}

	Ref<BindingLayout> Device::GetBindlessBindingLayout()
	{
		std::lock_guard<std::mutex> lock(m_BindlessLayoutMutex);
		if (m_pBindlessLayout || m_BindlessLayoutFailed)
			return m_pBindlessLayout;

		if (!m_Capabilities.supportsBindlessResources)
		{
			RS_RHI_LOG_ERROR("The GPU '{}' has no bindless support (resource binding tier 3 and Shader Model 6.6). .rshader pipelines cannot be created.",
				m_Capabilities.adapterName);
			m_BindlessLayoutFailed = true;
			return nullptr;
		}

		BindingLayoutDesc desc;
		desc.name = "Bindless Binding Layout";
		desc.parameters = { BindingParameter::ConstantBuffer(0, 0) };
		for (const BindlessSampler& sampler : ShaderPreprocessor::GetSamplers())
			desc.staticSamplers.push_back({ sampler.desc, sampler.shaderRegister, 0, ShaderVisibility::All });
		desc.bindless = true;
		m_pBindlessLayout = CreateBindingLayout(desc);
		m_BindlessLayoutFailed = m_pBindlessLayout == nullptr;
		return m_pBindlessLayout;
	}

	void Device::ReleaseDeviceObjects()
	{
		std::lock_guard<std::mutex> lock(m_BindlessLayoutMutex);
		m_pBindlessLayout.reset();
	}

	Ref<BindingLayout> Device::CreateBindingLayout(const BindingLayoutDesc& desc)
	{
		if (!Validation::ValidateBindingLayoutDesc(desc))
			return nullptr;
		Ref<BindingLayout> pLayout = CreateBindingLayoutImpl(desc);
		if (!pLayout)
			RS_RHI_LOG_ERROR("Failed to create binding layout '{}'.", desc.name);
		else
			RS_RHI_LOG_DEBUG("Created binding layout '{}' ({} parameters, {} static samplers).", desc.name, desc.parameters.size(), desc.staticSamplers.size());
		return pLayout;
	}

	Ref<GraphicsPipeline> Device::CreateGraphicsPipeline(const GraphicsPipelineDesc& inDesc)
	{
		GraphicsPipelineDesc desc = inDesc;
		if (!desc.bindingLayout)
		{
			for (const Ref<Shader>& pShader : { desc.shader, desc.vertexShader, desc.pixelShader, desc.geometryShader, desc.hullShader, desc.domainShader })
				if (pShader && pShader->UsesBindlessLayout())
					desc.bindingLayout = GetBindlessBindingLayout();
		}
		if (!Validation::ValidateGraphicsPipelineDesc(desc))
			return nullptr;
		Ref<GraphicsPipeline> pPipeline = CreateGraphicsPipelineImpl(desc);
		if (!pPipeline)
			RS_RHI_LOG_ERROR("Failed to create graphics pipeline '{}'.", desc.name);
		else
			RS_RHI_LOG_DEBUG("Created graphics pipeline '{}'.", desc.name);
		return pPipeline;
	}

	Ref<ComputePipeline> Device::CreateComputePipeline(const ComputePipelineDesc& inDesc)
	{
		ComputePipelineDesc desc = inDesc;
		if (!desc.bindingLayout && desc.shader && desc.shader->UsesBindlessLayout())
			desc.bindingLayout = GetBindlessBindingLayout();
		if (!Validation::ValidateComputePipelineDesc(desc))
			return nullptr;
		Ref<ComputePipeline> pPipeline = CreateComputePipelineImpl(desc);
		if (!pPipeline)
			RS_RHI_LOG_ERROR("Failed to create compute pipeline '{}'.", desc.name);
		else
			RS_RHI_LOG_DEBUG("Created compute pipeline '{}'.", desc.name);
		return pPipeline;
	}

	Ref<QueryHeap> Device::CreateQueryHeap(const QueryHeapDesc& desc)
	{
		if (!Validation::ValidateQueryHeapDesc(desc))
			return nullptr;
		if (desc.type == QueryType::CopyQueueTimestamp && !GetCapabilities().supportsCopyQueueTimestamps)
		{
			RS_RHI_LOG_ERROR("Invalid query heap '{}': the device does not support copy queue timestamps (Capabilities::supportsCopyQueueTimestamps).", desc.name);
			return nullptr;
		}
		Ref<QueryHeap> pHeap = CreateQueryHeapImpl(desc);
		if (!pHeap)
			RS_RHI_LOG_ERROR("Failed to create query heap '{}'.", desc.name);
		return pHeap;
	}

	std::unique_ptr<CommandContext> Device::BeginCommandContext(const std::string& name, QueueType queueType, StateTracking stateTracking)
	{
		std::unique_ptr<CommandContext> pContext = BeginCommandContextImpl(name, queueType, stateTracking);
		RS_RHI_ASSERT(pContext != nullptr, "Failed to begin command context '{}' on the {} queue.", name, ToString(queueType));
		return pContext;
	}
}
