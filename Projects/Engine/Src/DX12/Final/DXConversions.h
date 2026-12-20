#pragma once

#include "Graphics/RHI/RHIPipeline.h"
#include "DX12/Final/DX12Defines.h"

// Conversions from the API agnostic RHI types to D3D12 types.
namespace RS::DX12
{
	D3D12_RASTERIZER_DESC ToDXRasterizerDesc(const RHI::RasterizerState& rasterizerState);
	D3D12_DEPTH_STENCIL_DESC ToDXDepthStencilDesc(const RHI::DepthStencilState& depthStencilState);
	D3D12_BLEND_DESC ToDXBlendDesc(const RHI::BlendState& blendState);
	D3D12_BLEND ToDXBlend(RHI::Blend blend);
	D3D12_BLEND_OP ToDXBlendOp(RHI::BlendOp op);
	D3D12_LOGIC_OP ToDXLogicOp(RHI::LogicOp op);
	D3D12_STENCIL_OP ToDXStencilOp(RHI::StencilOp op);
	D3D12_COMPARISON_FUNC ToDXComparisonFunc(RHI::ComparisonFunc comparisonFunc);

	D3D12_FILTER ToDXFilter(const RHI::SamplerDesc& sampler);
	D3D12_TEXTURE_ADDRESS_MODE ToDXAddressMode(RHI::SamplerDesc::AddressMode addressMode);
	D3D12_SAMPLER_DESC ToDXSamplerDesc(const RHI::SamplerDesc& sampler);
	// Static samplers only support three border colors. Logs a warning if the color is not one of them.
	D3D12_STATIC_SAMPLER_DESC ToDXStaticSamplerDesc(const RHI::SamplerDesc& sampler, uint32 shaderRegister, uint32 registerSpace, D3D12_SHADER_VISIBILITY visibility);

	D3D12_PRIMITIVE_TOPOLOGY_TYPE ToDXPrimitiveTopologyType(RHI::PrimitiveTopologyType primitiveTopologyType);
	D3D12_PRIMITIVE_TOPOLOGY ToDXPrimitiveTopology(RHI::PrimitiveTopology topology);
	D3D12_INDEX_BUFFER_STRIP_CUT_VALUE ToDXIndexBufferStripCutValue(RHI::IndexBufferStripCutValue cutValue);
	D3D12_INPUT_CLASSIFICATION ToDXInputClassification(RHI::InputClassification inputClassification);
	// The semantic name pointer points into 'inputElementDesc', which must outlive the result.
	D3D12_INPUT_ELEMENT_DESC ToDXInputElementDesc(const RHI::InputElementDesc& inputElementDesc);

	D3D12_RESOURCE_STATES ToDXResourceState(RHI::ResourceState state);
	RHI::ResourceState FromDXResourceState(D3D12_RESOURCE_STATES state);
	D3D12_SHADER_VISIBILITY ToDXShaderVisibility(RHI::ShaderVisibility visibility);
	D3D12_DESCRIPTOR_RANGE_TYPE ToDXDescriptorRangeType(RHI::DescriptorRangeType type);
	D3D12_COMMAND_LIST_TYPE ToDXCommandListType(RHI::QueueType type);
	D3D12_QUERY_TYPE ToDXQueryType(RHI::QueryType type);
	D3D12_QUERY_HEAP_TYPE ToDXQueryHeapType(RHI::QueryType type);

	// Acceleration structure inputs. The inputs point into 'geometries', which must outlive them.
	struct DXAccelerationStructureInputs
	{
		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs = {};
		std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> geometries;
	};
	void ToDXAccelerationStructureInputs(const RHI::AccelerationStructureInputs& inputs, DXAccelerationStructureInputs& out);
}
