#include "PreCompiled.h"
#include "DXConversions.h"

#include "DX12/DXFormat.h"

namespace RS::DX12
{
	D3D12_RASTERIZER_DESC ToDXRasterizerDesc(const RHI::RasterizerState& state)
	{
		D3D12_RASTERIZER_DESC desc = {};
		desc.FillMode = state.fillMode == RHI::RasterizerState::FillMode::Wireframe ? D3D12_FILL_MODE_WIREFRAME : D3D12_FILL_MODE_SOLID;
		switch (state.cullMode)
		{
		case RHI::RasterizerState::CullMode::None:	desc.CullMode = D3D12_CULL_MODE_NONE; break;
		case RHI::RasterizerState::CullMode::Front:	desc.CullMode = D3D12_CULL_MODE_FRONT; break;
		default:									desc.CullMode = D3D12_CULL_MODE_BACK; break;
		}
		desc.FrontCounterClockwise = state.winding == RHI::RasterizerState::Winding::CCW;
		desc.DepthBias = state.depthBias;
		desc.DepthBiasClamp = state.depthBiasClamp;
		desc.SlopeScaledDepthBias = state.slopeScaledDepthBias;
		desc.DepthClipEnable = state.depthClipEnabled;
		desc.MultisampleEnable = state.multisampleEnabled;
		desc.AntialiasedLineEnable = state.antialiasedLineEnabled;
		desc.ForcedSampleCount = state.forcedSampleCount;
		desc.ConservativeRaster = state.conservativeRasterizationEnabled ? D3D12_CONSERVATIVE_RASTERIZATION_MODE_ON : D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;
		return desc;
	}

	D3D12_STENCIL_OP ToDXStencilOp(RHI::StencilOp op)
	{
		switch (op)
		{
		case RHI::StencilOp::Keep:				return D3D12_STENCIL_OP_KEEP;
		case RHI::StencilOp::Zero:				return D3D12_STENCIL_OP_ZERO;
		case RHI::StencilOp::Replace:			return D3D12_STENCIL_OP_REPLACE;
		case RHI::StencilOp::IncrementSaturate:	return D3D12_STENCIL_OP_INCR_SAT;
		case RHI::StencilOp::DecrementSaturate:	return D3D12_STENCIL_OP_DECR_SAT;
		case RHI::StencilOp::Invert:			return D3D12_STENCIL_OP_INVERT;
		case RHI::StencilOp::Increment:			return D3D12_STENCIL_OP_INCR;
		case RHI::StencilOp::Decrement:			return D3D12_STENCIL_OP_DECR;
		}
		RS_LOG_ERROR("[DX12] Unknown stencil op {}", (uint32)op);
		return D3D12_STENCIL_OP_KEEP;
	}

	D3D12_COMPARISON_FUNC ToDXComparisonFunc(RHI::ComparisonFunc func)
	{
		switch (func)
		{
		case RHI::ComparisonFunc::Never:		return D3D12_COMPARISON_FUNC_NEVER;
		case RHI::ComparisonFunc::Less:			return D3D12_COMPARISON_FUNC_LESS;
		case RHI::ComparisonFunc::Equal:		return D3D12_COMPARISON_FUNC_EQUAL;
		case RHI::ComparisonFunc::LessEqual:	return D3D12_COMPARISON_FUNC_LESS_EQUAL;
		case RHI::ComparisonFunc::Greater:		return D3D12_COMPARISON_FUNC_GREATER;
		case RHI::ComparisonFunc::NotEqual:		return D3D12_COMPARISON_FUNC_NOT_EQUAL;
		case RHI::ComparisonFunc::GreaterEqual:	return D3D12_COMPARISON_FUNC_GREATER_EQUAL;
		case RHI::ComparisonFunc::Always:		return D3D12_COMPARISON_FUNC_ALWAYS;
		}
		RS_LOG_ERROR("[DX12] Unknown comparison func {}", (uint32)func);
		return D3D12_COMPARISON_FUNC_ALWAYS;
	}

	D3D12_DEPTH_STENCIL_DESC ToDXDepthStencilDesc(const RHI::DepthStencilState& state)
	{
		auto ToFace = [](const RHI::DepthStencilState::StencilFace& face)
			{
				D3D12_DEPTH_STENCILOP_DESC desc;
				desc.StencilFailOp = ToDXStencilOp(face.failOp);
				desc.StencilDepthFailOp = ToDXStencilOp(face.depthFailOp);
				desc.StencilPassOp = ToDXStencilOp(face.passOp);
				desc.StencilFunc = ToDXComparisonFunc(face.func);
				return desc;
			};

		D3D12_DEPTH_STENCIL_DESC desc = {};
		desc.DepthEnable = state.depthEnabled;
		desc.DepthWriteMask = state.depthWriteEnabled ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
		desc.DepthFunc = ToDXComparisonFunc(state.depthFunc);
		desc.StencilEnable = state.stencilEnabled;
		desc.StencilReadMask = state.stencilReadMask;
		desc.StencilWriteMask = state.stencilWriteMask;
		desc.FrontFace = ToFace(state.frontFace);
		desc.BackFace = ToFace(state.backFace);
		return desc;
	}

	D3D12_BLEND ToDXBlend(RHI::Blend blend)
	{
		switch (blend)
		{
		case RHI::Blend::Zero:				return D3D12_BLEND_ZERO;
		case RHI::Blend::One:				return D3D12_BLEND_ONE;
		case RHI::Blend::SrcColor:			return D3D12_BLEND_SRC_COLOR;
		case RHI::Blend::InvSrcColor:		return D3D12_BLEND_INV_SRC_COLOR;
		case RHI::Blend::SrcAlpha:			return D3D12_BLEND_SRC_ALPHA;
		case RHI::Blend::InvSrcAlpha:		return D3D12_BLEND_INV_SRC_ALPHA;
		case RHI::Blend::DestAlpha:			return D3D12_BLEND_DEST_ALPHA;
		case RHI::Blend::InvDestAlpha:		return D3D12_BLEND_INV_DEST_ALPHA;
		case RHI::Blend::DestColor:			return D3D12_BLEND_DEST_COLOR;
		case RHI::Blend::InvDestColor:		return D3D12_BLEND_INV_DEST_COLOR;
		case RHI::Blend::SrcAlphaSat:		return D3D12_BLEND_SRC_ALPHA_SAT;
		case RHI::Blend::BlendFactor:		return D3D12_BLEND_BLEND_FACTOR;
		case RHI::Blend::InvBlendFactor:	return D3D12_BLEND_INV_BLEND_FACTOR;
		case RHI::Blend::Src1Color:			return D3D12_BLEND_SRC1_COLOR;
		case RHI::Blend::InvSrc1Color:		return D3D12_BLEND_INV_SRC1_COLOR;
		case RHI::Blend::Src1Alpha:			return D3D12_BLEND_SRC1_ALPHA;
		case RHI::Blend::InvSrc1Alpha:		return D3D12_BLEND_INV_SRC1_ALPHA;
		}
		RS_LOG_ERROR("[DX12] Unknown blend {}", (uint32)blend);
		return D3D12_BLEND_ONE;
	}

	D3D12_BLEND_OP ToDXBlendOp(RHI::BlendOp op)
	{
		switch (op)
		{
		case RHI::BlendOp::Add:			return D3D12_BLEND_OP_ADD;
		case RHI::BlendOp::Subtract:	return D3D12_BLEND_OP_SUBTRACT;
		case RHI::BlendOp::RevSubtract:	return D3D12_BLEND_OP_REV_SUBTRACT;
		case RHI::BlendOp::Min:			return D3D12_BLEND_OP_MIN;
		case RHI::BlendOp::Max:			return D3D12_BLEND_OP_MAX;
		}
		RS_LOG_ERROR("[DX12] Unknown blend op {}", (uint32)op);
		return D3D12_BLEND_OP_ADD;
	}

	D3D12_LOGIC_OP ToDXLogicOp(RHI::LogicOp op)
	{
		// The RHI enum has the same order as D3D12_LOGIC_OP.
		static_assert((uint32)RHI::LogicOp::OrInverted == (uint32)D3D12_LOGIC_OP_OR_INVERTED);
		return (D3D12_LOGIC_OP)op;
	}

	D3D12_BLEND_DESC ToDXBlendDesc(const RHI::BlendState& state)
	{
		D3D12_BLEND_DESC desc = {};
		desc.AlphaToCoverageEnable = state.enableAlphaToCoverage;
		desc.IndependentBlendEnable = state.enableIndependentBlend;
		for (uint32 i = 0; i < RHI::BlendState::MaxRenderTargets; ++i)
		{
			const RHI::BlendState::RenderTarget& src = state.renderTargets[i];
			D3D12_RENDER_TARGET_BLEND_DESC& dst = desc.RenderTarget[i];
			dst.BlendEnable = src.enableBlend;
			dst.LogicOpEnable = src.enableLogicOp;
			dst.SrcBlend = ToDXBlend(src.srcBlend);
			dst.DestBlend = ToDXBlend(src.destBlend);
			dst.BlendOp = ToDXBlendOp(src.blendOp);
			dst.SrcBlendAlpha = ToDXBlend(src.srcBlendAlpha);
			dst.DestBlendAlpha = ToDXBlend(src.destBlendAlpha);
			dst.BlendOpAlpha = ToDXBlendOp(src.blendOpAlpha);
			dst.LogicOp = ToDXLogicOp(src.logicOp);
			dst.RenderTargetWriteMask = (UINT8)src.writeMask;
		}
		return desc;
	}

	D3D12_FILTER ToDXFilter(const RHI::SamplerDesc& sampler)
	{
		using Filter = RHI::SamplerDesc::Filter;
		using Reduction = RHI::SamplerDesc::Reduction;

		const bool anisotropic = sampler.minFilter == Filter::Anisotropic || sampler.magFilter == Filter::Anisotropic || sampler.mipFilter == Filter::Anisotropic;

		D3D12_FILTER_REDUCTION_TYPE reduction = D3D12_FILTER_REDUCTION_TYPE_STANDARD;
		switch (sampler.reduction)
		{
		case Reduction::Comparison: reduction = D3D12_FILTER_REDUCTION_TYPE_COMPARISON; break;
		case Reduction::Minimum:	reduction = D3D12_FILTER_REDUCTION_TYPE_MINIMUM; break;
		case Reduction::Maximum:	reduction = D3D12_FILTER_REDUCTION_TYPE_MAXIMUM; break;
		default: break;
		}

		if (anisotropic)
			return D3D12_ENCODE_ANISOTROPIC_FILTER(reduction);

		auto ToType = [](Filter filter) { return filter == Filter::Point ? D3D12_FILTER_TYPE_POINT : D3D12_FILTER_TYPE_LINEAR; };
		return D3D12_ENCODE_BASIC_FILTER(ToType(sampler.minFilter), ToType(sampler.magFilter), ToType(sampler.mipFilter), reduction);
	}

	D3D12_TEXTURE_ADDRESS_MODE ToDXAddressMode(RHI::SamplerDesc::AddressMode mode)
	{
		switch (mode)
		{
		case RHI::SamplerDesc::AddressMode::Wrap:		return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
		case RHI::SamplerDesc::AddressMode::Mirror:		return D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
		case RHI::SamplerDesc::AddressMode::Clamp:		return D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
		case RHI::SamplerDesc::AddressMode::Border:		return D3D12_TEXTURE_ADDRESS_MODE_BORDER;
		case RHI::SamplerDesc::AddressMode::MirrorOnce:	return D3D12_TEXTURE_ADDRESS_MODE_MIRROR_ONCE;
		}
		RS_LOG_ERROR("[DX12] Unknown address mode {}", (uint32)mode);
		return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
	}

	D3D12_SAMPLER_DESC ToDXSamplerDesc(const RHI::SamplerDesc& sampler)
	{
		D3D12_SAMPLER_DESC desc = {};
		desc.Filter = ToDXFilter(sampler);
		desc.AddressU = ToDXAddressMode(sampler.addressU);
		desc.AddressV = ToDXAddressMode(sampler.addressV);
		desc.AddressW = ToDXAddressMode(sampler.addressW);
		desc.MipLODBias = sampler.mipLODBias;
		desc.MaxAnisotropy = sampler.maxAnisotropy;
		desc.ComparisonFunc = ToDXComparisonFunc(sampler.comparisonFunc);
		for (int i = 0; i < 4; ++i)
			desc.BorderColor[i] = sampler.borderColor[i];
		desc.MinLOD = sampler.minLOD;
		desc.MaxLOD = sampler.maxLOD > D3D12_FLOAT32_MAX ? D3D12_FLOAT32_MAX : sampler.maxLOD;
		return desc;
	}

	D3D12_STATIC_SAMPLER_DESC ToDXStaticSamplerDesc(const RHI::SamplerDesc& sampler, uint32 shaderRegister, uint32 registerSpace, D3D12_SHADER_VISIBILITY visibility)
	{
		const D3D12_SAMPLER_DESC src = ToDXSamplerDesc(sampler);
		D3D12_STATIC_SAMPLER_DESC desc = {};
		desc.Filter = src.Filter;
		desc.AddressU = src.AddressU;
		desc.AddressV = src.AddressV;
		desc.AddressW = src.AddressW;
		desc.MipLODBias = src.MipLODBias;
		desc.MaxAnisotropy = src.MaxAnisotropy;
		desc.ComparisonFunc = src.ComparisonFunc;
		desc.MinLOD = src.MinLOD;
		desc.MaxLOD = src.MaxLOD;
		desc.ShaderRegister = shaderRegister;
		desc.RegisterSpace = registerSpace;
		desc.ShaderVisibility = visibility;

		const float* c = sampler.borderColor;
		if (c[0] == 0.f && c[1] == 0.f && c[2] == 0.f && c[3] == 0.f)
			desc.BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
		else if (c[0] == 0.f && c[1] == 0.f && c[2] == 0.f && c[3] == 1.f)
			desc.BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_BLACK;
		else
		{
			const bool isWhite = c[0] == 1.f && c[1] == 1.f && c[2] == 1.f && c[3] == 1.f;
			const bool usesBorder = desc.AddressU == D3D12_TEXTURE_ADDRESS_MODE_BORDER || desc.AddressV == D3D12_TEXTURE_ADDRESS_MODE_BORDER || desc.AddressW == D3D12_TEXTURE_ADDRESS_MODE_BORDER;
			if (!isWhite && usesBorder)
				RS_LOG_WARNING("[DX12] Static sampler s{} (space {}) uses an unsupported border color ({}, {}, {}, {}). Using opaque white.",
					shaderRegister, registerSpace, c[0], c[1], c[2], c[3]);
			desc.BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
		}
		return desc;
	}

	D3D12_PRIMITIVE_TOPOLOGY_TYPE ToDXPrimitiveTopologyType(RHI::PrimitiveTopologyType type)
	{
		switch (type)
		{
		case RHI::PrimitiveTopologyType::Undefined:	return D3D12_PRIMITIVE_TOPOLOGY_TYPE_UNDEFINED;
		case RHI::PrimitiveTopologyType::Point:		return D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
		case RHI::PrimitiveTopologyType::Line:		return D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
		case RHI::PrimitiveTopologyType::Triangle:	return D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
		case RHI::PrimitiveTopologyType::Patch:		return D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH;
		}
		RS_LOG_ERROR("[DX12] Unknown primitive topology type {}", (uint32)type);
		return D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
	}

	D3D12_PRIMITIVE_TOPOLOGY ToDXPrimitiveTopology(RHI::PrimitiveTopology topology)
	{
		switch (topology)
		{
		case RHI::PrimitiveTopology::PointList:		return D3D_PRIMITIVE_TOPOLOGY_POINTLIST;
		case RHI::PrimitiveTopology::LineList:		return D3D_PRIMITIVE_TOPOLOGY_LINELIST;
		case RHI::PrimitiveTopology::LineStrip:		return D3D_PRIMITIVE_TOPOLOGY_LINESTRIP;
		case RHI::PrimitiveTopology::TriangleList:	return D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
		case RHI::PrimitiveTopology::TriangleStrip:	return D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
		}
		RS_LOG_ERROR("[DX12] Unknown primitive topology {}", (uint32)topology);
		return D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
	}

	D3D12_INDEX_BUFFER_STRIP_CUT_VALUE ToDXIndexBufferStripCutValue(RHI::IndexBufferStripCutValue cutValue)
	{
		switch (cutValue)
		{
		case RHI::IndexBufferStripCutValue::Value0xFFFF:		return D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_0xFFFF;
		case RHI::IndexBufferStripCutValue::Value0xFFFFFFFF:	return D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_0xFFFFFFFF;
		default:												return D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;
		}
	}

	D3D12_INPUT_CLASSIFICATION ToDXInputClassification(RHI::InputClassification classification)
	{
		return classification == RHI::InputClassification::PerInstance ? D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA : D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
	}

	D3D12_INPUT_ELEMENT_DESC ToDXInputElementDesc(const RHI::InputElementDesc& element)
	{
		D3D12_INPUT_ELEMENT_DESC desc = {};
		desc.SemanticName = element.semanticName.c_str();
		desc.SemanticIndex = element.semanticIndex;
		desc.Format = ToDXFormat(element.format);
		desc.InputSlot = element.inputSlot;
		desc.AlignedByteOffset = element.alignedByteOffset == RHI::InputElementDesc::AppendAligned ? D3D12_APPEND_ALIGNED_ELEMENT : element.alignedByteOffset;
		desc.InputSlotClass = ToDXInputClassification(element.inputSlotClass);
		desc.InstanceDataStepRate = element.instanceDataStepRate;
		return desc;
	}

	D3D12_RESOURCE_STATES ToDXResourceState(RHI::ResourceState state)
	{
		using RS_ = RHI::ResourceState;
		if (state == RS_::Common)
			return D3D12_RESOURCE_STATE_COMMON;
		if (state == RS_::Present)
			return D3D12_RESOURCE_STATE_PRESENT;
		if (state == RS_::GenericRead)
			return D3D12_RESOURCE_STATE_GENERIC_READ;

		D3D12_RESOURCE_STATES result = D3D12_RESOURCE_STATE_COMMON;
		if (HasAnyFlag(state, RS_::VertexAndConstantBuffer))	result |= D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
		if (HasAnyFlag(state, RS_::IndexBuffer))				result |= D3D12_RESOURCE_STATE_INDEX_BUFFER;
		if (HasAnyFlag(state, RS_::RenderTarget))				result |= D3D12_RESOURCE_STATE_RENDER_TARGET;
		if (HasAnyFlag(state, RS_::UnorderedAccess))			result |= D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
		if (HasAnyFlag(state, RS_::DepthWrite))					result |= D3D12_RESOURCE_STATE_DEPTH_WRITE;
		if (HasAnyFlag(state, RS_::DepthRead))					result |= D3D12_RESOURCE_STATE_DEPTH_READ;
		if (HasAnyFlag(state, RS_::NonPixelShaderResource))		result |= D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
		if (HasAnyFlag(state, RS_::PixelShaderResource))		result |= D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		if (HasAnyFlag(state, RS_::IndirectArgument))			result |= D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
		if (HasAnyFlag(state, RS_::CopyDest))					result |= D3D12_RESOURCE_STATE_COPY_DEST;
		if (HasAnyFlag(state, RS_::CopySource))					result |= D3D12_RESOURCE_STATE_COPY_SOURCE;
		if (HasAnyFlag(state, RS_::ResolveDest))				result |= D3D12_RESOURCE_STATE_RESOLVE_DEST;
		if (HasAnyFlag(state, RS_::ResolveSource))				result |= D3D12_RESOURCE_STATE_RESOLVE_SOURCE;
		if (HasAnyFlag(state, RS_::Predication))				result |= D3D12_RESOURCE_STATE_PREDICATION;
		if (HasAnyFlag(state, RS_::AccelerationStructure))		result |= D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE;
		return result;
	}

	RHI::ResourceState FromDXResourceState(D3D12_RESOURCE_STATES state)
	{
		using RS_ = RHI::ResourceState;
		if (state == D3D12_RESOURCE_STATE_COMMON) // Also D3D12_RESOURCE_STATE_PRESENT
			return RS_::Common;
		if (state == D3D12_RESOURCE_STATE_GENERIC_READ)
			return RS_::GenericRead;

		RS_ result = RS_::Common;
		if (state & D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER)	result |= RS_::VertexAndConstantBuffer;
		if (state & D3D12_RESOURCE_STATE_INDEX_BUFFER)					result |= RS_::IndexBuffer;
		if (state & D3D12_RESOURCE_STATE_RENDER_TARGET)					result |= RS_::RenderTarget;
		if (state & D3D12_RESOURCE_STATE_UNORDERED_ACCESS)				result |= RS_::UnorderedAccess;
		if (state & D3D12_RESOURCE_STATE_DEPTH_WRITE)					result |= RS_::DepthWrite;
		if (state & D3D12_RESOURCE_STATE_DEPTH_READ)					result |= RS_::DepthRead;
		if (state & D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)		result |= RS_::NonPixelShaderResource;
		if (state & D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE)			result |= RS_::PixelShaderResource;
		if (state & D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT)				result |= RS_::IndirectArgument; // Same bit as PREDICATION
		if (state & D3D12_RESOURCE_STATE_COPY_DEST)						result |= RS_::CopyDest;
		if (state & D3D12_RESOURCE_STATE_COPY_SOURCE)					result |= RS_::CopySource;
		if (state & D3D12_RESOURCE_STATE_RESOLVE_DEST)					result |= RS_::ResolveDest;
		if (state & D3D12_RESOURCE_STATE_RESOLVE_SOURCE)				result |= RS_::ResolveSource;
		if (state & D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE)	result |= RS_::AccelerationStructure;
		return result;
	}

	D3D12_SHADER_VISIBILITY ToDXShaderVisibility(RHI::ShaderVisibility visibility)
	{
		switch (visibility)
		{
		case RHI::ShaderVisibility::Vertex:		return D3D12_SHADER_VISIBILITY_VERTEX;
		case RHI::ShaderVisibility::Hull:		return D3D12_SHADER_VISIBILITY_HULL;
		case RHI::ShaderVisibility::Domain:		return D3D12_SHADER_VISIBILITY_DOMAIN;
		case RHI::ShaderVisibility::Geometry:	return D3D12_SHADER_VISIBILITY_GEOMETRY;
		case RHI::ShaderVisibility::Pixel:		return D3D12_SHADER_VISIBILITY_PIXEL;
		default:								return D3D12_SHADER_VISIBILITY_ALL;
		}
	}

	D3D12_DESCRIPTOR_RANGE_TYPE ToDXDescriptorRangeType(RHI::DescriptorRangeType type)
	{
		switch (type)
		{
		case RHI::DescriptorRangeType::ShaderResource:	return D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
		case RHI::DescriptorRangeType::UnorderedAccess:	return D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
		case RHI::DescriptorRangeType::ConstantBuffer:	return D3D12_DESCRIPTOR_RANGE_TYPE_CBV;
		case RHI::DescriptorRangeType::Sampler:			return D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
		}
		RS_LOG_ERROR("[DX12] Unknown descriptor range type {}", (uint32)type);
		return D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
	}

	D3D12_COMMAND_LIST_TYPE ToDXCommandListType(RHI::QueueType type)
	{
		switch (type)
		{
		case RHI::QueueType::Compute:	return D3D12_COMMAND_LIST_TYPE_COMPUTE;
		case RHI::QueueType::Copy:		return D3D12_COMMAND_LIST_TYPE_COPY;
		default:						return D3D12_COMMAND_LIST_TYPE_DIRECT;
		}
	}

	D3D12_QUERY_TYPE ToDXQueryType(RHI::QueryType type)
	{
		return type == RHI::QueryType::Occlusion ? D3D12_QUERY_TYPE_OCCLUSION : D3D12_QUERY_TYPE_TIMESTAMP;
	}

	D3D12_QUERY_HEAP_TYPE ToDXQueryHeapType(RHI::QueryType type)
	{
		switch (type)
		{
		case RHI::QueryType::Occlusion:				return D3D12_QUERY_HEAP_TYPE_OCCLUSION;
		case RHI::QueryType::CopyQueueTimestamp:	return D3D12_QUERY_HEAP_TYPE_COPY_QUEUE_TIMESTAMP;
		default:									return D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
		}
	}

	void ToDXAccelerationStructureInputs(const RHI::AccelerationStructureInputs& inputs, DXAccelerationStructureInputs& out)
	{
		out.inputs = {};
		out.geometries.clear();
		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS& d = out.inputs;
		d.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
		d.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE;
		if (HasAnyFlag(inputs.flags, RHI::AccelerationStructureFlags::PreferFastTrace))
			d.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
		if (HasAnyFlag(inputs.flags, RHI::AccelerationStructureFlags::PreferFastBuild))
			d.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;
		if (HasAnyFlag(inputs.flags, RHI::AccelerationStructureFlags::AllowUpdate))
			d.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE;

		if (inputs.type == RHI::AccelerationStructureType::TopLevel)
		{
			d.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
			d.NumDescs = inputs.instanceCount;
			d.InstanceDescs = inputs.pInstances && inputs.instanceCount > 0 ? inputs.pInstances->GetGPUAddress() + inputs.instanceOffset : 0;
			return;
		}

		d.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
		out.geometries.reserve(inputs.triangles.size());
		for (const RHI::RaytracingTriangles& triangles : inputs.triangles)
		{
			D3D12_RAYTRACING_GEOMETRY_DESC geometry = {};
			geometry.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
			geometry.Flags = triangles.opaque ? D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE : D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
			D3D12_RAYTRACING_GEOMETRY_TRIANGLES_DESC& t = geometry.Triangles;
			t.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
			t.VertexCount = triangles.vertexCount;
			t.VertexBuffer.StartAddress = triangles.pVertices ? triangles.pVertices->GetGPUAddress() + triangles.vertexOffset : 0;
			t.VertexBuffer.StrideInBytes = triangles.vertexStride;
			if (triangles.pIndices || triangles.indexCount > 0)
			{
				t.IndexFormat = triangles.indexFormat == RHI::IndexFormat::UInt16 ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT;
				t.IndexCount = triangles.indexCount;
				t.IndexBuffer = triangles.pIndices ? triangles.pIndices->GetGPUAddress() + triangles.indexOffset : 0;
			}
			out.geometries.push_back(geometry);
		}
		d.NumDescs = (UINT)out.geometries.size();
		d.pGeometryDescs = out.geometries.data();
	}
}
