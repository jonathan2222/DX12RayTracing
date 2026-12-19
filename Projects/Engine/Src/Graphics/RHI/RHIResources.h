#pragma once

#include "Graphics/RHI/RHIStates.h"

namespace RS::RHI
{
	enum class ResourceType : uint32
	{
		Buffer,
		Texture,
	};

	// Counts the live RHI objects that are not buffers or textures (samplers, query heaps, shaders, binding layouts
	// and pipelines). The count is reported by ResourceTracker::GetStats.
	class CountedObject
	{
	protected:
		CountedObject();
		CountedObject(const CountedObject&);
		~CountedObject();
	};

	// Base class of all GPU memory resources (buffers and textures).
	class Resource
	{
	public:
		virtual ~Resource(); // Removes the resource from the ResourceTracker.

		virtual ResourceType GetResourceType() const = 0;
		virtual const std::string& GetName() const = 0;

		// Bytes of GPU memory the resource uses. An estimate when the backend cannot tell exactly.
		virtual uint64 GetMemorySize() const = 0;

		// The state the backend currently tracks for the resource (the state after all recorded transitions).
		virtual ResourceState GetCurrentState() const = 0;

		// API specific object (for example ID3D12Resource*). Only for debugging tools and experimental features.
		virtual void* GetNativeResource() const = 0;
	};

	// -------------------------------------------------- Resource tracker --------------------------------------------------
	// Keeps a list of the live buffers and textures. Device::CreateBuffer/CreateTexture register them,
	// the Resource destructor removes them. Used by debug windows and to report leaks when the device is destroyed.
	class ResourceTracker
	{
	public:
		struct Entry
		{
			uint64 id = 0;			// Increases for each created resource.
			std::string name;
			ResourceType type = ResourceType::Buffer;
			uint64 sizeInBytes = 0;
			uint64 creationTimeMs = 0; // Milliseconds since the tracker was first used.
		};

		// Live object counts and bytes per kind. Cheap: kept up to date by Register/Unregister.
		struct Stats
		{
			uint32 bufferCount = 0;
			uint64 bufferBytes = 0;
			uint32 textureCount = 0;
			uint64 textureBytes = 0;
			uint32 otherCount = 0;	// Samplers, query heaps, shaders, binding layouts and pipelines.
		};

		static void Register(const Resource* pResource);
		static void Unregister(const Resource* pResource);
		static std::vector<Entry> GetSnapshot();	// Sorted by id.
		static uint32 GetLiveCount();
		static uint64 GetTimeMs();					// Same clock as Entry::creationTimeMs.
		static Stats GetStats();
	};

	// ------------------------------------------------------ Buffer ------------------------------------------------------
	struct BufferDesc
	{
		std::string name = "Unnamed Buffer";
		uint64 elementCount = 0;
		uint32 elementSize = 0;					// Stride in bytes. Also the vertex stride for vertex buffers, and 2 or 4 for index buffers.
		BufferUsage usage = BufferUsage::None;
		MemoryType memoryType = MemoryType::GPU;
		Format format = Format::UNKNOWN;		// Set to view the buffer as a typed buffer (Buffer<float4>).

		uint64 GetSizeInBytes() const { return elementCount * (uint64)elementSize; }

		// Helpers for the common buffer types.
		static BufferDesc VertexBuffer(const std::string& name, uint64 vertexCount, uint32 vertexStride, MemoryType memory = MemoryType::GPU);
		static BufferDesc IndexBuffer(const std::string& name, uint64 indexCount, IndexFormat format = IndexFormat::UInt32, MemoryType memory = MemoryType::GPU);
		static BufferDesc ConstantBuffer(const std::string& name, uint32 sizeInBytes, MemoryType memory = MemoryType::Upload);
		static BufferDesc StructuredBuffer(const std::string& name, uint64 elementCount, uint32 elementSize, bool unorderedAccess = false);
		static BufferDesc RawBuffer(const std::string& name, uint64 sizeInBytes, bool unorderedAccess = false);
		static BufferDesc UploadBuffer(const std::string& name, uint64 sizeInBytes);
		static BufferDesc ReadbackBuffer(const std::string& name, uint64 sizeInBytes);
	};

	class Buffer : public Resource
	{
	public:
		ResourceType GetResourceType() const override { return ResourceType::Buffer; }
		const std::string& GetName() const override { return m_Desc.name; }

		const BufferDesc& GetDesc() const { return m_Desc; }
		uint64 GetSize() const { return m_Desc.GetSizeInBytes(); }
		uint64 GetMemorySize() const override { return GetSize(); }

		// Map the buffer memory to the CPU. Only valid for Upload (write) and Readback (read) buffers.
		// Returns nullptr on failure. Readback buffers must only be mapped after the GPU finished writing them.
		virtual void* Map() = 0;
		virtual void Unmap() = 0;
		bool IsMapped() const { return m_IsMapped; }

		// Helper for upload buffers: Map, copy and Unmap. Returns false if the write failed.
		bool Write(const void* pData, uint64 sizeInBytes, uint64 offsetInBytes = 0);

	protected:
		explicit Buffer(const BufferDesc& desc) : m_Desc(desc) {}

		BufferDesc m_Desc;
		bool m_IsMapped = false;
	};

	// ------------------------------------------------------ Texture ------------------------------------------------------
	struct TextureDesc
	{
		std::string name = "Unnamed Texture";
		TextureDimension dimension = TextureDimension::Texture2D;
		uint32 width = 0;
		uint32 height = 0;
		uint32 arraySize = 1;			// Number of slices for arrays. Must be 6 for cube maps.
		uint32 mipLevels = 1;			// 0 = full mip chain.
		Format format = Format::UNKNOWN;
		TextureUsage usage = TextureUsage::ShaderResource;
		uint32 sampleCount = 1;
		ClearValue clearValue;			// Optimized clear value for render targets and depth stencil textures.

		static TextureDesc Texture2D(const std::string& name, uint32 width, uint32 height, Format format,
			TextureUsage usage = TextureUsage::ShaderResource, uint32 mipLevels = 1);
		static TextureDesc RenderTarget(const std::string& name, uint32 width, uint32 height, Format format, const ClearValue& clearValue = {});
		static TextureDesc DepthStencil(const std::string& name, uint32 width, uint32 height, Format format, float clearDepth = 0.f, uint8 clearStencil = 0);
		static TextureDesc TextureCube(const std::string& name, uint32 size, Format format);
	};

	// Data for one subresource (one mip of one array slice). Subresource index = mip + arraySlice * mipLevels.
	struct TextureData
	{
		const void* pData = nullptr;
		uint64 rowPitch = 0;		// Bytes between two rows. 0 = tightly packed.
		uint64 slicePitch = 0;		// Bytes for the whole subresource. 0 = rowPitch * height.
	};

	class Texture : public Resource
	{
	public:
		ResourceType GetResourceType() const override { return ResourceType::Texture; }
		const std::string& GetName() const override { return m_Desc.name; }

		const TextureDesc& GetDesc() const { return m_Desc; }
		uint32 GetWidth() const { return m_Desc.width; }
		uint32 GetHeight() const { return m_Desc.height; }
		Format GetFormat() const { return m_Desc.format; }
		uint32 GetMipLevels() const { return m_Desc.mipLevels; }

	protected:
		explicit Texture(const TextureDesc& desc) : m_Desc(desc) {}

		TextureDesc m_Desc;
	};

	// ------------------------------------------------------ Sampler ------------------------------------------------------
	// A sampler object that can be bound in a sampler descriptor table at runtime.
	// For samplers that never change, prefer static samplers in the BindingLayout.
	class Sampler : public CountedObject
	{
	public:
		virtual ~Sampler() = default;
		const SamplerDesc& GetDesc() const { return m_Desc; }

	protected:
		explicit Sampler(const SamplerDesc& desc) : m_Desc(desc) {}
		SamplerDesc m_Desc;
	};

	// ---------------------------------------------------- Query heap ----------------------------------------------------
	struct QueryHeapDesc
	{
		std::string name = "Unnamed Query Heap";
		QueryType type = QueryType::Timestamp;
		uint32 count = 0;
	};

	class QueryHeap : public CountedObject
	{
	public:
		virtual ~QueryHeap() = default;
		const QueryHeapDesc& GetDesc() const { return m_Desc; }

	protected:
		explicit QueryHeap(const QueryHeapDesc& desc) : m_Desc(desc) {}
		QueryHeapDesc m_Desc;
	};
}
