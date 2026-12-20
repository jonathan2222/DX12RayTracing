#pragma once

#include "Graphics/RHI/RHIStates.h"

#include <mutex>

namespace RS::RHI
{
	class BufferView;
	class TextureView;

	// Bindless index of a view that has none (for example a view that failed to create).
	static constexpr uint32 InvalidBindlessIndex = 0xFFFFFFFF;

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

		~Buffer() override;

		// Views of the whole buffer, created the first time they are asked for. The view type follows the description:
		// Raw usage = ByteAddressBuffer, a format = Buffer<T>, otherwise StructuredBuffer with elementSize as stride.
		// Returns nullptr if the buffer lacks the ShaderResource (or UnorderedAccess for the RW view) usage.
		BufferView* GetDefaultView();
		BufferView* GetDefaultRWView();

	protected:
		explicit Buffer(const BufferDesc& desc) : m_Desc(desc) {}
		virtual std::unique_ptr<BufferView> CreateDefaultView(bool writable) = 0;

		BufferDesc m_Desc;
		bool m_IsMapped = false;

	private:
		BufferView* GetDefaultViewImpl(bool writable);

		std::mutex m_DefaultViewMutex;
		std::unique_ptr<BufferView> m_pDefaultViews[2]; // [0] read only, [1] read/write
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

		~Texture() override;

		// Views of the whole texture (all mips and slices; the RW view is mip 0), created the first time they are
		// asked for. Returns nullptr if the texture lacks the ShaderResource (or UnorderedAccess) usage.
		TextureView* GetDefaultView();
		TextureView* GetDefaultRWView();

	protected:
		explicit Texture(const TextureDesc& desc) : m_Desc(desc) {}
		virtual std::unique_ptr<TextureView> CreateDefaultView(bool writable) = 0;

		TextureDesc m_Desc;

	private:
		TextureView* GetDefaultViewImpl(bool writable);

		std::mutex m_DefaultViewMutex;
		std::unique_ptr<TextureView> m_pDefaultViews[2]; // [0] read only, [1] read/write
	};

	// ------------------------------------------------------- Views -------------------------------------------------------
	/*
		A view says how a shader sees a buffer or a texture (which part, which format, read only or read/write).
		Every view has a bindless index: its slot in the global descriptor heap. ShaderBindings (RHIShaderBindings.h)
		send these indices to the shader, which reads the resource with ResourceDescriptorHeap[index].

		Buffers and textures have default views (GetDefaultView/GetDefaultRWView) for the common case. Create a view with
		Device::CreateBufferView/CreateTextureView to see only a part of a resource or to use another format.
		A view created by the device keeps its resource alive.
	*/
	enum class BufferViewType : uint32
	{
		Structured,		// StructuredBuffer<T>. The stride is the buffer's elementSize unless 'stride' is set.
		Raw,			// ByteAddressBuffer. firstElement and elementCount count 4 byte words.
		Typed,			// Buffer<T>, using 'format'.
	};
	const char* ToString(BufferViewType type);

	struct BufferViewDesc
	{
		BufferViewType type = BufferViewType::Structured;
		Format format = Format::UNKNOWN;	// Typed only. UNKNOWN = the buffer's format.
		uint32 stride = 0;					// Structured only. 0 = the buffer's elementSize.
		uint64 firstElement = 0;
		uint64 elementCount = 0;			// 0 = from firstElement to the end of the buffer.
		bool writable = false;				// true = RWStructuredBuffer, RWByteAddressBuffer or RWBuffer<T>.
	};

	class BufferView : public CountedObject
	{
	public:
		virtual ~BufferView() = default;

		const BufferViewDesc& GetDesc() const { return m_Desc; }
		Buffer& GetBuffer() const { return *m_pBuffer; }
		bool IsWritable() const { return m_Desc.writable; }
		uint32 GetBindlessIndex() const { return m_BindlessIndex; }

	protected:
		BufferView(Buffer& buffer, const BufferViewDesc& desc, Ref<Buffer> pOwner) : m_pBuffer(&buffer), m_pOwner(std::move(pOwner)), m_Desc(desc) {}

		Buffer* m_pBuffer;
		Ref<Buffer> m_pOwner;	// Keeps the buffer alive. Null for default views, which the buffer owns.
		BufferViewDesc m_Desc;
		uint32 m_BindlessIndex = InvalidBindlessIndex;
	};

	struct TextureViewDesc
	{
		Format format = Format::UNKNOWN;	// UNKNOWN = the texture's format.
		uint32 firstMip = 0;
		uint32 mipCount = 0;				// 0 = from firstMip to the last mip. Read/write views always use one mip.
		uint32 firstSlice = 0;				// Arrays and cube maps.
		uint32 sliceCount = 0;				// 0 = from firstSlice to the last slice.
		bool writable = false;				// true = RWTexture2D / RWTexture2DArray.
	};

	class TextureView : public CountedObject
	{
	public:
		virtual ~TextureView() = default;

		const TextureViewDesc& GetDesc() const { return m_Desc; }
		Texture& GetTexture() const { return *m_pTexture; }
		bool IsWritable() const { return m_Desc.writable; }
		uint32 GetBindlessIndex() const { return m_BindlessIndex; }

	protected:
		TextureView(Texture& texture, const TextureViewDesc& desc, Ref<Texture> pOwner) : m_pTexture(&texture), m_pOwner(std::move(pOwner)), m_Desc(desc) {}

		Texture* m_pTexture;
		Ref<Texture> m_pOwner;	// Keeps the texture alive. Null for default views, which the texture owns.
		TextureViewDesc m_Desc;
		uint32 m_BindlessIndex = InvalidBindlessIndex;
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
