#pragma once

#include "Graphics/RHI/RHIDefines.h"
#include "Core/Format.h"
#include "Utils/EnumDefines.h"

namespace RS
{
	// Shader stages. Kept in the RS namespace since the shader system existed before the RHI.
	RS_ENUM_FLAGS(uint32, ShaderTypeFlag,
		Vertex,		// Vertex shader
		Pixel,		// Pixel shader
		Compute,	// Compute shader
		Geometry,	// Geometry shader
		Domain,		// Domain shader
		Hull,		// Hull shader
		Auto		// Let the shader find all the shader types.
	);
}

namespace RS::RHI
{
	// The state a resource is in on the GPU. Resources must be transitioned to the state matching the next usage.
	enum class ResourceState : uint32
	{
		Common					= 0,
		VertexAndConstantBuffer	= 1 << 0,
		IndexBuffer				= 1 << 1,
		RenderTarget			= 1 << 2,
		UnorderedAccess			= 1 << 3,
		DepthWrite				= 1 << 4,
		DepthRead				= 1 << 5,
		NonPixelShaderResource	= 1 << 6,  // Read by any stage except the pixel shader.
		PixelShaderResource		= 1 << 7,  // Read by the pixel shader.
		IndirectArgument		= 1 << 8,
		CopyDest				= 1 << 9,
		CopySource				= 1 << 10,
		ResolveDest				= 1 << 11,
		ResolveSource			= 1 << 12,
		Present					= 1 << 13,
		Predication				= 1 << 14,

		ShaderResource = NonPixelShaderResource | PixelShaderResource, // Read by any shader stage.
		GenericRead = VertexAndConstantBuffer | IndexBuffer | ShaderResource | IndirectArgument | CopySource,
	};
	RS_RHI_FLAG_OPERATORS(ResourceState);
	std::string ToString(ResourceState state);

	enum class BufferUsage : uint32
	{
		None			= 0,
		Vertex			= 1 << 0,
		Index			= 1 << 1,
		Constant		= 1 << 2,
		ShaderResource	= 1 << 3,	// Readable from shaders (StructuredBuffer, ByteAddressBuffer, Buffer<T>).
		UnorderedAccess	= 1 << 4,	// Writable from shaders (RWStructuredBuffer...).
		IndirectArgs	= 1 << 5,	// Can be used as arguments for DrawIndirect/DispatchIndirect.
		Raw				= 1 << 6,	// View the buffer as a ByteAddressBuffer instead of a StructuredBuffer.
	};
	RS_RHI_FLAG_OPERATORS(BufferUsage);
	std::string ToString(BufferUsage usage);

	// Where the memory of a buffer lives.
	enum class MemoryType : uint32
	{
		GPU,		// Fast GPU memory. Filled with initial data, copies or UpdateBuffer.
		Upload,		// CPU writable, GPU readable. Use Map/Unmap to write. Good for data that changes every frame.
		Readback,	// GPU writable (copy destination), CPU readable. Use Map/Unmap after the GPU is done.
	};
	const char* ToString(MemoryType type);

	enum class TextureUsage : uint32
	{
		None			= 0,
		ShaderResource	= 1 << 0,	// Sampled/read in shaders.
		RenderTarget	= 1 << 1,	// Color attachment.
		DepthStencil	= 1 << 2,	// Depth/stencil attachment.
		UnorderedAccess	= 1 << 3,	// Writable from shaders (RWTexture2D).
	};
	RS_RHI_FLAG_OPERATORS(TextureUsage);
	std::string ToString(TextureUsage usage);

	enum class TextureDimension : uint32
	{
		Texture2D,
		Texture2DArray,
		TextureCube,
	};
	const char* ToString(TextureDimension dimension);

	enum class QueueType : uint32
	{
		Graphics,	// Can do everything.
		Compute,	// Async compute queue. Only compute and copy commands.
		Copy,		// Copy queue. Only copy commands.
	};
	const char* ToString(QueueType type);

	enum class IndexFormat : uint32
	{
		UInt16,
		UInt32,
	};

	enum class PrimitiveTopology : uint32
	{
		PointList,
		LineList,
		LineStrip,
		TriangleList,
		TriangleStrip,
	};

	enum class PrimitiveTopologyType : uint32
	{
		Undefined,
		Point,
		Line,
		Triangle,
		Patch
	};

	enum class ComparisonFunc : uint32
	{
		Never,
		Less,
		Equal,
		LessEqual,
		Greater,
		NotEqual,
		GreaterEqual,
		Always
	};

	enum class IndexBufferStripCutValue : uint32
	{
		Disabled,
		Value0xFFFF,
		Value0xFFFFFFFF
	};

	// Which shader stages can see a binding.
	enum class ShaderVisibility : uint32
	{
		All,
		Vertex,
		Hull,
		Domain,
		Geometry,
		Pixel,
	};

	enum class QueryType : uint32
	{
		Timestamp,	// GPU time stamp. Use Device::GetTimestampFrequency to convert to seconds.
		Occlusion,	// Number of samples that passed the depth/stencil test.
	};

	struct Viewport
	{
		float x = 0.f;
		float y = 0.f;
		float width = 0.f;
		float height = 0.f;
		float minDepth = 0.f;
		float maxDepth = 1.f;
	};

	// A rectangle in pixels. right and bottom are exclusive.
	struct Rect
	{
		int32 left = 0;
		int32 top = 0;
		int32 right = 0;
		int32 bottom = 0;
	};

	struct ClearValue
	{
		float color[4] = { 0.f, 0.f, 0.f, 0.f };
		float depth = 0.f;		// The engine uses reversed depth (near = 1, far = 0), so we clear to 0.
		uint8 stencil = 0;

		static ClearValue Color(float r, float g, float b, float a) { ClearValue v; v.color[0] = r; v.color[1] = g; v.color[2] = b; v.color[3] = a; return v; }
		static ClearValue DepthStencil(float depth, uint8 stencil = 0) { ClearValue v; v.depth = depth; v.stencil = stencil; return v; }
	};
}
