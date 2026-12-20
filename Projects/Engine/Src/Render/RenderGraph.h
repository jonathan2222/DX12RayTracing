#pragma once

#include "Graphics/RHI/RHI.h"

#include <nlohmann/json.hpp>

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace RS
{
	/*
		Render graph: one frame's GPU work as passes that declare what they read and write. The graph orders them,
		culls the ones whose results nobody uses, records every resource barrier and creates the transient resources.
		Features never call Transition.

		Building (game thread, through Renderer::GetGraph()):

			struct SceneData { RGTexture color, depth; };
			RenderGraph& graph = Renderer::Get()->GetGraph();
			RGTexture backBuffer = graph.Import(m_pColorTarget);
			graph.AddPass<SceneData>("Scene", RGQueue::Graphics,
				[&](RGBuilder& b, SceneData& d)
				{
					d.color = b.WriteRenderTarget(backBuffer);
					d.depth = b.WriteDepth(b.Create(RHI::TextureDesc::DepthStencil("Scene Depth", w, h, Format::D32_FLOAT)));
					b.Read(m_pDiffuseTexture);				// A persistent texture the pass samples.
				},
				[=](const SceneData& d, RGContext& ctx)	// Render thread. Capture by value, never 'this'.
				{
					ctx->SetRenderTarget(&ctx.Get(d.color), &ctx.Get(d.depth));
					...
				});

		The setup function runs immediately; the execute function runs later on the render thread, with the resources
		in the declared states. A resource used by a command must be declared in the pass: the pass records with
		StateTracking::Explicit, and an undeclared resource is reported by the RHI.

		Resources
		- Transient (RGBuilder::Create): taken from the RGResourcePool for this frame only. Contents are undefined at
		  the first access. Kept between frames (keyed on the description) and released when unused for a while.
		- Imported (RenderGraph::Import, or RGBuilder::Read/Write with a Ref<>): persistent resources. The graph starts
		  from their current state and leaves them in the state of their last access, or in the one given with
		  SetFinalState.

		Passes run in the order they were added. A pass is culled when nothing reads what it writes, unless it has a
		side effect (RGBuilder::SideEffect), writes an imported resource, or is a custom pass.

		Custom passes (AddCustomPass, decision 3 of Docs/RendererPlan.md) are the escape hatch: they get a context
		with automatic state tracking and may transition whatever they want. The graph submits the work recorded before
		them and continues afterwards from the states they left.

		Queues: each pass names the queue it runs on. RGQueue::AsyncCompute passes run on the compute queue and
		RGQueue::Copy passes on the copy queue (unless RGSettings turns them off: then they run on the graphics queue).
		A pass may only use states its queue supports (compute: no render target, depth or pixel shader states; copy:
		only CopySource/CopyDest). Consecutive passes of one queue are recorded into one batch (one command context).
		When a pass needs the result of a pass on another queue, the producer's batch is submitted and the consumer's
		next batch waits for it on the GPU. Barriers that the consumer's queue cannot record (for example from
		RenderTarget, which the compute queue cannot use) are recorded on the graphics queue first. At the end of the
		graph, the graphics queue waits for the other queues, so the frame's last graphics fence covers all its work.
	*/

	enum class RGQueue : uint32
	{
		Graphics,
		AsyncCompute,
		Copy,
	};
	const char* ToString(RGQueue queue);

	// How a graph is executed. The Renderer fills it from the r.asyncCompute and r.copyQueue console variables.
	struct RGSettings
	{
		bool asyncCompute = true;	// AsyncCompute passes on the compute queue. Off: on the graphics queue.
		bool copyQueue = true;		// Copy passes on the copy queue. Off: on the graphics queue.
	};

	// Handles into one RenderGraph. A default constructed handle is invalid.
	struct RGTexture
	{
		static constexpr uint32 Invalid = ~0u;
		uint32 index = Invalid;
		bool IsValid() const { return index != Invalid; }
		bool operator==(const RGTexture& other) const = default;
	};

	struct RGBuffer
	{
		static constexpr uint32 Invalid = ~0u;
		uint32 index = Invalid;
		bool IsValid() const { return index != Invalid; }
		bool operator==(const RGBuffer& other) const = default;
	};

	struct RGPass
	{
		static constexpr uint32 Invalid = ~0u;
		uint32 index = Invalid;
		bool IsValid() const { return index != Invalid; }
	};

	class RenderGraph;
	class RGResourcePool;

	// Declares a pass's resources. Only valid inside the setup function.
	class RGBuilder
	{
	public:
		// A transient resource, created (or reused from the pool) when the graph runs.
		RGTexture Create(const RHI::TextureDesc& desc);
		RGBuffer Create(const RHI::BufferDesc& desc);

		// Read access. Shader reads default to ShaderResource (pixel and non-pixel shaders).
		RGTexture Read(RGTexture texture, RHI::ResourceState state = RHI::ResourceState::ShaderResource);
		RGBuffer Read(RGBuffer buffer, RHI::ResourceState state = RHI::ResourceState::ShaderResource);
		// Write access (UnorderedAccess, CopyDest, ...). Two passes writing UnorderedAccess get a UAV barrier between.
		RGTexture Write(RGTexture texture, RHI::ResourceState state = RHI::ResourceState::UnorderedAccess);
		RGBuffer Write(RGBuffer buffer, RHI::ResourceState state = RHI::ResourceState::UnorderedAccess);

		RGTexture WriteRenderTarget(RGTexture texture) { return Write(texture, RHI::ResourceState::RenderTarget); }
		RGTexture WriteDepth(RGTexture texture) { return Write(texture, RHI::ResourceState::DepthWrite); }
		RGTexture ReadDepth(RGTexture texture) { return Read(texture, RHI::ResourceState::DepthRead); }
		// Acceleration structures stay in one state: building is a write, tracing rays a read (RHIResources.h).
		RGBuffer BuildAccelerationStructure(RGBuffer structure) { return Write(structure, RHI::ResourceState::AccelerationStructure); }
		RGBuffer ReadAccelerationStructure(RGBuffer structure) { return Read(structure, RHI::ResourceState::AccelerationStructure); }
		RGBuffer BuildAccelerationStructure(const RHI::Ref<RHI::Buffer>& pStructure) { return Write(pStructure, RHI::ResourceState::AccelerationStructure); }
		RGBuffer ReadAccelerationStructure(const RHI::Ref<RHI::Buffer>& pStructure) { return Read(pStructure, RHI::ResourceState::AccelerationStructure); }

		// Persistent resources: imported into the graph (once per resource) and accessed.
		RGTexture Read(const RHI::Ref<RHI::Texture>& pTexture, RHI::ResourceState state = RHI::ResourceState::ShaderResource);
		RGBuffer Read(const RHI::Ref<RHI::Buffer>& pBuffer, RHI::ResourceState state = RHI::ResourceState::ShaderResource);
		RGTexture Write(const RHI::Ref<RHI::Texture>& pTexture, RHI::ResourceState state);
		RGBuffer Write(const RHI::Ref<RHI::Buffer>& pBuffer, RHI::ResourceState state);

		// Runs after 'pass' even without a shared resource.
		void DependsOn(RGPass pass);
		// Never culled (presents, readbacks, work with effects outside the graph).
		void SideEffect();

	private:
		friend class RenderGraph;
		RGBuilder(RenderGraph& graph, uint32 passIndex) : m_Graph(graph), m_PassIndex(passIndex) {}

		RenderGraph& m_Graph;
		uint32 m_PassIndex;
	};

	// What a pass's execute function gets: the command context (with explicit state tracking) and the resources.
	class RGContext
	{
	public:
		RHI::CommandContext& GetCommandContext() const { return m_Context; }
		RHI::CommandContext* operator->() const { return &m_Context; }

		RHI::Texture& Get(RGTexture texture) const;
		RHI::Buffer& Get(RGBuffer buffer) const;
		const RHI::Ref<RHI::Texture>& GetRef(RGTexture texture) const;
		const RHI::Ref<RHI::Buffer>& GetRef(RGBuffer buffer) const;

	private:
		friend class RenderGraph;
		RGContext(const RenderGraph& graph, RHI::CommandContext& context) : m_Graph(graph), m_Context(context) {}

		const RenderGraph& m_Graph;
		RHI::CommandContext& m_Context;
	};

	// Keeps transient resources between frames. Owned by the Renderer; tests may make their own.
	class RGResourcePool
	{
	public:
		// Releases resources that were not used during the last 'unusedFramesBeforeRelease' frames.
		void BeginFrame(uint32 unusedFramesBeforeRelease = 60);
		RHI::Ref<RHI::Texture> AcquireTexture(const RHI::TextureDesc& desc);
		RHI::Ref<RHI::Buffer> AcquireBuffer(const RHI::BufferDesc& desc);
		// Gives every acquired resource back. Call when the frame's commands were submitted (the GPU runs the frames of
		// one queue in order, so the next frame may use them).
		void ReleaseAll();
		void Clear();

		uint32 GetTextureCount() const { return (uint32)m_Textures.size(); }
		uint32 GetBufferCount() const { return (uint32)m_Buffers.size(); }

	private:
		template<typename T>
		struct Entry
		{
			std::string key;
			RHI::Ref<T> pResource;
			bool inUse = false;
			uint64 lastUsedFrame = 0;
		};

		std::vector<Entry<RHI::Texture>> m_Textures;
		std::vector<Entry<RHI::Buffer>> m_Buffers;
		uint64 m_Frame = 0;
	};

	class RenderGraph
	{
	public:
		using ExecuteFunction = std::function<void(RGContext&)>;
		using CustomFunction = std::function<void(RHI::CommandContext&)>;

		RenderGraph();
		~RenderGraph();
		RenderGraph(const RenderGraph&) = delete;
		RenderGraph& operator=(const RenderGraph&) = delete;

		// Adds a pass with data that setup fills and execute reads. Returns the data (valid until the graph is reset).
		template<typename Data, typename Setup, typename Execute>
		const Data& AddPass(const std::string& name, RGQueue queue, Setup&& setup, Execute&& execute)
		{
			auto pData = std::make_shared<Data>();
			const uint32 index = BeginPass(name, queue);
			RGBuilder builder(*this, index);
			setup(builder, *pData);
			SetExecute(index, [pData, execute = std::forward<Execute>(execute)](RGContext& ctx) { execute(*pData, ctx); });
			return *pData;
		}
		// A pass without data.
		RGPass AddPass(const std::string& name, RGQueue queue, const std::function<void(RGBuilder&)>& setup, ExecuteFunction execute);
		// Escape hatch: 'execute' records with automatic state tracking. 'setup' may declare accesses (for ordering
		// and culling of other passes); the pass itself is never culled.
		RGPass AddCustomPass(const std::string& name, CustomFunction execute, const std::function<void(RGBuilder&)>& setup = {});

		RGTexture Import(const RHI::Ref<RHI::Texture>& pTexture);
		RGBuffer Import(const RHI::Ref<RHI::Buffer>& pBuffer);
		// The state an imported resource is left in after the graph.
		void SetFinalState(RGTexture texture, RHI::ResourceState state);
		void SetFinalState(RGBuffer buffer, RHI::ResourceState state);

		const RHI::TextureDesc& GetDesc(RGTexture texture) const;
		const RHI::BufferDesc& GetDesc(RGBuffer buffer) const;

		uint32 GetPassCount() const { return (uint32)m_Passes.size(); }
		bool IsEmpty() const { return m_Passes.empty(); }

		// ------------------------------------------------- Render thread -------------------------------------------------
		// Culls and orders the passes. Called by Execute when needed.
		void Compile();
		// Records and submits every pass. Returns the last graphics context, open, so the caller can add to it (Present)
		// and finish it. Its queue waits for the work of the other queues first. Transient resources come from 'pool'.
		std::unique_ptr<RHI::CommandContext> Execute(RGResourcePool& pool, const std::string& contextName = "Render Graph", const RGSettings& settings = {});
		// Drops every pass and resource (and their references).
		void Reset();

		// Passes, resources, culling, and the batches, waits and barriers of the last Execute, as JSON (renderer.graph).
		nlohmann::json ToJson() const;

		// The queue a pass runs on with these settings.
		static RHI::QueueType GetQueueType(RGQueue queue, const RGSettings& settings);

	private:
		friend class RGBuilder;
		friend class RGContext;

		enum class Kind : uint8 { Texture, Buffer };

		struct Resource
		{
			std::string name;
			Kind kind = Kind::Texture;
			bool imported = false;
			RHI::TextureDesc textureDesc;
			RHI::BufferDesc bufferDesc;
			RHI::Ref<RHI::Texture> pTexture;
			RHI::Ref<RHI::Buffer> pBuffer;
			bool hasFinalState = false;
			RHI::ResourceState finalState = RHI::ResourceState::Common;
			uint32 firstPass = ~0u;		// After Compile: the first and last pass (that is not culled) using it.
			uint32 lastPass = ~0u;

			RHI::Resource* GetRHI() const { return kind == Kind::Texture ? (RHI::Resource*)pTexture.get() : (RHI::Resource*)pBuffer.get(); }
		};

		struct Access
		{
			uint32 resource = 0;
			RHI::ResourceState state = RHI::ResourceState::Common;
			bool write = false;
		};

		struct BarrierRecord
		{
			uint32 resource = 0;
			RHI::ResourceState before = RHI::ResourceState::Common;
			RHI::ResourceState after = RHI::ResourceState::Common;
			bool uav = false;
			RHI::QueueType queue = RHI::QueueType::Graphics;	// Where it was recorded (graphics for a handoff).
		};

		// A command context of one queue: consecutive passes, and the waits on other queues before them.
		struct BatchRecord
		{
			struct Wait { RHI::QueueType queue; uint32 batch; };
			RHI::QueueType queue = RHI::QueueType::Graphics;
			uint32 index = 0;					// Per queue, in submission order.
			std::vector<uint32> passes;
			std::vector<Wait> waits;
			bool custom = false;
		};

		struct Pass
		{
			std::string name;
			RGQueue queue = RGQueue::Graphics;
			std::vector<Access> accesses;
			std::vector<uint32> dependsOn;		// Explicit (DependsOn) and, after Compile, the passes it needs.
			std::vector<uint32> creates;
			bool sideEffect = false;
			bool custom = false;
			bool culled = false;
			ExecuteFunction execute;
			CustomFunction customExecute;
			std::vector<BarrierRecord> barriers;	// Recorded before the pass in the last Execute.
			RHI::QueueType ranOn = RHI::QueueType::Graphics;	// In the last Execute.
			uint32 batch = ~0u;					// Index of its batch on that queue in the last Execute.
		};

		uint32 BeginPass(const std::string& name, RGQueue queue);
		void SetExecute(uint32 pass, ExecuteFunction execute);
		uint32 AddResource(Resource&& resource);
		uint32 ImportResource(RHI::Resource* pResource, Kind kind, const RHI::Ref<RHI::Texture>& pTexture, const RHI::Ref<RHI::Buffer>& pBuffer);
		void AddAccess(uint32 pass, uint32 resource, RHI::ResourceState state, bool write);
		const Resource& GetResource(uint32 index, Kind kind) const;

	private:
		std::vector<Pass> m_Passes;
		std::vector<Resource> m_Resources;
		std::unordered_map<RHI::Resource*, uint32> m_Imported;
		bool m_IsCompiled = false;
		std::vector<BarrierRecord> m_FinalBarriers;
		std::vector<BatchRecord> m_Batches;
		RGSettings m_Settings;
	};
}
