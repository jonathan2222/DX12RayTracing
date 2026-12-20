#include "PreCompiled.h"
#include "Render/RenderGraph.h"

#include "Profiler/Profiler.h"

#include <array>

namespace RS
{
	const char* ToString(RGQueue queue)
	{
		switch (queue)
		{
		case RGQueue::Graphics:		return "Graphics";
		case RGQueue::AsyncCompute:	return "AsyncCompute";
		case RGQueue::Copy:			return "Copy";
		default:					return "Unknown";
		}
	}

	namespace
	{
		std::string MakeKey(const RHI::TextureDesc& d)
		{
			return std::format("{}|{}|{}x{}x{}|{}|{}|{}|{}|{},{},{},{}|{}|{}", d.name, (uint32)d.dimension, d.width, d.height, d.arraySize,
				d.mipLevels, (uint32)d.format, (uint32)d.usage, d.sampleCount, d.clearValue.color[0], d.clearValue.color[1],
				d.clearValue.color[2], d.clearValue.color[3], d.clearValue.depth, d.clearValue.stencil);
		}

		std::string MakeKey(const RHI::BufferDesc& d)
		{
			return std::format("{}|{}|{}|{}|{}|{}", d.name, d.elementCount, d.elementSize, (uint32)d.usage, (uint32)d.memoryType, (uint32)d.format);
		}

		template<typename T, typename Desc, typename Create>
		RHI::Ref<T> Acquire(auto& entries, const Desc& desc, uint64 frame, Create&& create)
		{
			const std::string key = MakeKey(desc);
			for (auto& entry : entries)
			{
				if (!entry.inUse && entry.key == key)
				{
					entry.inUse = true;
					entry.lastUsedFrame = frame;
					return entry.pResource;
				}
			}
			RHI::Ref<T> pResource = create();
			if (!pResource)
				return nullptr;
			entries.push_back({ key, pResource, true, frame });
			return pResource;
		}
	}

	// ================================================== Resource pool ==================================================
	void RGResourcePool::BeginFrame(uint32 unusedFramesBeforeRelease)
	{
		++m_Frame;
		auto trim = [&](auto& entries)
		{
			std::erase_if(entries, [&](const auto& entry) { return !entry.inUse && entry.lastUsedFrame + unusedFramesBeforeRelease < m_Frame; });
		};
		trim(m_Textures);
		trim(m_Buffers);
	}

	RHI::Ref<RHI::Texture> RGResourcePool::AcquireTexture(const RHI::TextureDesc& desc)
	{
		return Acquire<RHI::Texture>(m_Textures, desc, m_Frame, [&]() { return RHI::GetDevice()->CreateTexture(desc); });
	}

	RHI::Ref<RHI::Buffer> RGResourcePool::AcquireBuffer(const RHI::BufferDesc& desc)
	{
		return Acquire<RHI::Buffer>(m_Buffers, desc, m_Frame, [&]() { return RHI::GetDevice()->CreateBuffer(desc); });
	}

	void RGResourcePool::ReleaseAll()
	{
		for (auto& entry : m_Textures)
			entry.inUse = false;
		for (auto& entry : m_Buffers)
			entry.inUse = false;
	}

	void RGResourcePool::Clear()
	{
		m_Textures.clear();
		m_Buffers.clear();
	}

	// ===================================================== Builder =====================================================
	RGTexture RGBuilder::Create(const RHI::TextureDesc& desc)
	{
		RenderGraph::Resource resource;
		resource.name = desc.name;
		resource.kind = RenderGraph::Kind::Texture;
		resource.textureDesc = desc;
		const uint32 index = m_Graph.AddResource(std::move(resource));
		m_Graph.m_Passes[m_PassIndex].creates.push_back(index);
		return { index };
	}

	RGBuffer RGBuilder::Create(const RHI::BufferDesc& desc)
	{
		RenderGraph::Resource resource;
		resource.name = desc.name;
		resource.kind = RenderGraph::Kind::Buffer;
		resource.bufferDesc = desc;
		const uint32 index = m_Graph.AddResource(std::move(resource));
		m_Graph.m_Passes[m_PassIndex].creates.push_back(index);
		return { index };
	}

	RGTexture RGBuilder::Read(RGTexture texture, RHI::ResourceState state) { m_Graph.AddAccess(m_PassIndex, texture.index, state, false); return texture; }
	RGBuffer RGBuilder::Read(RGBuffer buffer, RHI::ResourceState state) { m_Graph.AddAccess(m_PassIndex, buffer.index, state, false); return buffer; }
	RGTexture RGBuilder::Write(RGTexture texture, RHI::ResourceState state) { m_Graph.AddAccess(m_PassIndex, texture.index, state, true); return texture; }
	RGBuffer RGBuilder::Write(RGBuffer buffer, RHI::ResourceState state) { m_Graph.AddAccess(m_PassIndex, buffer.index, state, true); return buffer; }

	RGTexture RGBuilder::Read(const RHI::Ref<RHI::Texture>& pTexture, RHI::ResourceState state)
	{
		return pTexture ? Read(m_Graph.Import(pTexture), state) : RGTexture{};
	}

	RGBuffer RGBuilder::Read(const RHI::Ref<RHI::Buffer>& pBuffer, RHI::ResourceState state)
	{
		return pBuffer ? Read(m_Graph.Import(pBuffer), state) : RGBuffer{};
	}

	RGTexture RGBuilder::Write(const RHI::Ref<RHI::Texture>& pTexture, RHI::ResourceState state)
	{
		return pTexture ? Write(m_Graph.Import(pTexture), state) : RGTexture{};
	}

	RGBuffer RGBuilder::Write(const RHI::Ref<RHI::Buffer>& pBuffer, RHI::ResourceState state)
	{
		return pBuffer ? Write(m_Graph.Import(pBuffer), state) : RGBuffer{};
	}

	void RGBuilder::DependsOn(RGPass pass)
	{
		if (!pass.IsValid() || pass.index >= m_PassIndex)
		{
			RS_LOG_ERROR("RenderGraph: pass '{}' can only depend on a pass added before it.", m_Graph.m_Passes[m_PassIndex].name);
			return;
		}
		m_Graph.m_Passes[m_PassIndex].dependsOn.push_back(pass.index);
	}

	void RGBuilder::SideEffect()
	{
		m_Graph.m_Passes[m_PassIndex].sideEffect = true;
	}

	// ===================================================== Context =====================================================
	RHI::Texture& RGContext::Get(RGTexture texture) const { return *GetRef(texture); }
	RHI::Buffer& RGContext::Get(RGBuffer buffer) const { return *GetRef(buffer); }

	const RHI::Ref<RHI::Texture>& RGContext::GetRef(RGTexture texture) const
	{
		const RenderGraph::Resource& resource = m_Graph.GetResource(texture.index, RenderGraph::Kind::Texture);
		RS_ASSERT(resource.pTexture, "RenderGraph: '{}' is not created. Was it declared by the pass?", resource.name);
		return resource.pTexture;
	}

	const RHI::Ref<RHI::Buffer>& RGContext::GetRef(RGBuffer buffer) const
	{
		const RenderGraph::Resource& resource = m_Graph.GetResource(buffer.index, RenderGraph::Kind::Buffer);
		RS_ASSERT(resource.pBuffer, "RenderGraph: '{}' is not created. Was it declared by the pass?", resource.name);
		return resource.pBuffer;
	}

	// ====================================================== Graph ======================================================
	RenderGraph::RenderGraph() = default;
	RenderGraph::~RenderGraph() = default;

	uint32 RenderGraph::BeginPass(const std::string& name, RGQueue queue)
	{
		Pass pass;
		pass.name = name;
		pass.queue = queue;
		m_Passes.push_back(std::move(pass));
		m_IsCompiled = false;
		return (uint32)m_Passes.size() - 1;
	}

	void RenderGraph::SetExecute(uint32 pass, ExecuteFunction execute)
	{
		m_Passes[pass].execute = std::move(execute);
	}

	RGPass RenderGraph::AddPass(const std::string& name, RGQueue queue, const std::function<void(RGBuilder&)>& setup, ExecuteFunction execute)
	{
		const uint32 index = BeginPass(name, queue);
		if (setup)
		{
			RGBuilder builder(*this, index);
			setup(builder);
		}
		SetExecute(index, std::move(execute));
		return { index };
	}

	RGPass RenderGraph::AddCustomPass(const std::string& name, CustomFunction execute, const std::function<void(RGBuilder&)>& setup)
	{
		const uint32 index = BeginPass(name, RGQueue::Graphics);
		m_Passes[index].custom = true;
		m_Passes[index].sideEffect = true;
		m_Passes[index].customExecute = std::move(execute);
		if (setup)
		{
			RGBuilder builder(*this, index);
			setup(builder);
		}
		return { index };
	}

	uint32 RenderGraph::AddResource(Resource&& resource)
	{
		m_Resources.push_back(std::move(resource));
		m_IsCompiled = false;
		return (uint32)m_Resources.size() - 1;
	}

	uint32 RenderGraph::ImportResource(RHI::Resource* pResource, Kind kind, const RHI::Ref<RHI::Texture>& pTexture, const RHI::Ref<RHI::Buffer>& pBuffer)
	{
		auto it = m_Imported.find(pResource);
		if (it != m_Imported.end())
			return it->second;

		Resource resource;
		resource.name = pResource->GetName();
		resource.kind = kind;
		resource.imported = true;
		resource.pTexture = pTexture;
		resource.pBuffer = pBuffer;
		if (pTexture)
			resource.textureDesc = pTexture->GetDesc();
		if (pBuffer)
			resource.bufferDesc = pBuffer->GetDesc();
		const uint32 index = AddResource(std::move(resource));
		m_Imported[pResource] = index;
		return index;
	}

	RGTexture RenderGraph::Import(const RHI::Ref<RHI::Texture>& pTexture)
	{
		if (!pTexture)
		{
			RS_LOG_ERROR("RenderGraph::Import: the texture is null.");
			return {};
		}
		return { ImportResource(pTexture.get(), Kind::Texture, pTexture, nullptr) };
	}

	RGBuffer RenderGraph::Import(const RHI::Ref<RHI::Buffer>& pBuffer)
	{
		if (!pBuffer)
		{
			RS_LOG_ERROR("RenderGraph::Import: the buffer is null.");
			return {};
		}
		return { ImportResource(pBuffer.get(), Kind::Buffer, nullptr, pBuffer) };
	}

	void RenderGraph::SetFinalState(RGTexture texture, RHI::ResourceState state)
	{
		Resource& resource = const_cast<Resource&>(GetResource(texture.index, Kind::Texture));
		if (!resource.imported)
		{
			RS_LOG_ERROR("RenderGraph::SetFinalState: '{}' is transient. Only imported resources have a final state.", resource.name);
			return;
		}
		resource.hasFinalState = true;
		resource.finalState = state;
	}

	void RenderGraph::SetFinalState(RGBuffer buffer, RHI::ResourceState state)
	{
		Resource& resource = const_cast<Resource&>(GetResource(buffer.index, Kind::Buffer));
		if (!resource.imported)
		{
			RS_LOG_ERROR("RenderGraph::SetFinalState: '{}' is transient. Only imported resources have a final state.", resource.name);
			return;
		}
		resource.hasFinalState = true;
		resource.finalState = state;
	}

	const RHI::TextureDesc& RenderGraph::GetDesc(RGTexture texture) const { return GetResource(texture.index, Kind::Texture).textureDesc; }
	const RHI::BufferDesc& RenderGraph::GetDesc(RGBuffer buffer) const { return GetResource(buffer.index, Kind::Buffer).bufferDesc; }

	const RenderGraph::Resource& RenderGraph::GetResource(uint32 index, Kind kind) const
	{
		RS_ASSERT(index < m_Resources.size(), "RenderGraph: invalid resource handle.");
		const Resource& resource = m_Resources[index];
		RS_ASSERT(resource.kind == kind, "RenderGraph: '{}' is used with a handle of the wrong kind.", resource.name);
		return resource;
	}

	void RenderGraph::AddAccess(uint32 passIndex, uint32 resourceIndex, RHI::ResourceState state, bool write)
	{
		Pass& pass = m_Passes[passIndex];
		if (resourceIndex >= m_Resources.size())
		{
			RS_LOG_ERROR("RenderGraph: pass '{}' uses an invalid resource handle.", pass.name);
			return;
		}
		const Resource& resource = m_Resources[resourceIndex];
		// Acceleration structures have one state for building (a write) and tracing (a read).
		if (state != RHI::ResourceState::AccelerationStructure && write != RHI::IsWriteState(state))
		{
			RS_LOG_ERROR("RenderGraph: pass '{}' {} '{}' as {}, which is a {} state.", pass.name, write ? "writes" : "reads", resource.name,
				RHI::ToString(state), write ? "read" : "write");
			return;
		}
		if (pass.queue != RGQueue::Graphics)
		{
			// Checked against the queue the pass asks for, so a pass that is wrong is found with the queues on too.
			const RHI::QueueType queue = GetQueueType(pass.queue, {});
			if (!RHI::IsStateValidOnQueue(RHI::AdaptStateToQueue(state, queue), queue))
			{
				RS_LOG_ERROR("RenderGraph: pass '{}' uses '{}' as {}, which the {} queue cannot use (it can use {}). The pass runs on the graphics queue.",
					pass.name, resource.name, RHI::ToString(state), RHI::ToString(queue), RHI::ToString(RHI::GetQueueResourceStates(queue)));
				pass.queue = RGQueue::Graphics;
			}
		}

		// One access per resource and pass: reads are merged, a write wins.
		for (Access& access : pass.accesses)
		{
			if (access.resource != resourceIndex)
				continue;
			if (!access.write && !write)
				access.state |= state;
			else if (access.state != state)
				RS_LOG_ERROR("RenderGraph: pass '{}' uses '{}' as both {} and {}. A pass can use a written resource in one state only.",
					pass.name, resource.name, RHI::ToString(access.state), RHI::ToString(state));
			return;
		}
		pass.accesses.push_back({ resourceIndex, state, write });
		m_IsCompiled = false;
	}

	void RenderGraph::Compile()
	{
		RS_PROFILE_SCOPE_G("Renderer", "Graph Compile", 0);

		// Dependencies from the accesses, in the order the passes were added: a pass needs the last writer of what it
		// reads or writes (read after write, write after write) and, when it writes, the readers since (write after read).
		std::vector<uint32> lastWriter(m_Resources.size(), ~0u);
		std::vector<std::vector<uint32>> readersSinceWrite(m_Resources.size());
		for (uint32 p = 0; p < m_Passes.size(); ++p)
		{
			Pass& pass = m_Passes[p];
			auto addDependency = [&](uint32 other) {
				if (other != ~0u && other != p && std::find(pass.dependsOn.begin(), pass.dependsOn.end(), other) == pass.dependsOn.end())
					pass.dependsOn.push_back(other);
			};
			for (const Access& access : pass.accesses)
			{
				addDependency(lastWriter[access.resource]);
				if (access.write)
				{
					for (uint32 reader : readersSinceWrite[access.resource])
						addDependency(reader);
					readersSinceWrite[access.resource].clear();
				}
			}
			for (const Access& access : pass.accesses)
			{
				if (access.write)
					lastWriter[access.resource] = p;
				else
					readersSinceWrite[access.resource].push_back(p);
			}
		}

		// Culling: a pass is needed if it has an effect outside the graph (side effect, custom, writes an imported
		// resource) or a needed pass depends on it. Dependencies point to earlier passes, so one backwards walk is enough.
		std::vector<bool> needed(m_Passes.size(), false);
		for (int32 p = (int32)m_Passes.size() - 1; p >= 0; --p)
		{
			Pass& pass = m_Passes[p];
			if (pass.sideEffect || pass.custom)
				needed[p] = true;
			for (const Access& access : pass.accesses)
				if (access.write && m_Resources[access.resource].imported)
					needed[p] = true;
			if (needed[p])
				for (uint32 dependency : pass.dependsOn)
					needed[dependency] = true;
			pass.culled = !needed[p];
		}

		for (Resource& resource : m_Resources)
			resource.firstPass = resource.lastPass = ~0u;
		for (uint32 p = 0; p < m_Passes.size(); ++p)
		{
			if (m_Passes[p].culled)
				continue;
			for (const Access& access : m_Passes[p].accesses)
			{
				Resource& resource = m_Resources[access.resource];
				if (resource.firstPass == ~0u)
					resource.firstPass = p;
				resource.lastPass = p;
			}
		}

		m_IsCompiled = true;
	}

	RHI::QueueType RenderGraph::GetQueueType(RGQueue queue, const RGSettings& settings)
	{
		switch (queue)
		{
		case RGQueue::AsyncCompute:	return settings.asyncCompute ? RHI::QueueType::Compute : RHI::QueueType::Graphics;
		case RGQueue::Copy:			return settings.copyQueue ? RHI::QueueType::Copy : RHI::QueueType::Graphics;
		default:					return RHI::QueueType::Graphics;
		}
	}

	namespace
	{
		constexpr uint32 QueueCount = 3;
		constexpr uint32 None = ~0u;
		constexpr RHI::QueueType AllQueues[QueueCount] = { RHI::QueueType::Graphics, RHI::QueueType::Compute, RHI::QueueType::Copy };

		uint32 QueueIndex(RHI::QueueType queue)
		{
			switch (queue)
			{
			case RHI::QueueType::Compute:	return 1;
			case RHI::QueueType::Copy:		return 2;
			default:						return 0;
			}
		}
	}

	std::unique_ptr<RHI::CommandContext> RenderGraph::Execute(RGResourcePool& pool, const std::string& contextName, const RGSettings& settings)
	{
		RS_PROFILE_SCOPE_G("Renderer", "Graph Execute", 0);
		if (!m_IsCompiled)
			Compile();
		m_Settings = settings;
		m_Batches.clear();
		m_FinalBarriers.clear();

		RHI::Device* pDevice = RHI::GetDevice();

		// Transient resources that a pass that runs uses.
		for (Resource& resource : m_Resources)
		{
			if (resource.imported || resource.firstPass == ~0u)
				continue;
			if (resource.kind == Kind::Texture)
				resource.pTexture = pool.AcquireTexture(resource.textureDesc);
			else
				resource.pBuffer = pool.AcquireBuffer(resource.bufferDesc);
			if (!resource.GetRHI())
				RS_LOG_ERROR("RenderGraph: failed to create the transient resource '{}'.", resource.name);
		}

		// ------------------------------------------------- Batches -------------------------------------------------
		// One open context per queue. A batch is submitted when another queue needs its result (or a custom pass
		// runs), and the next batch of that queue starts.
		struct QueueData
		{
			std::unique_ptr<RHI::CommandContext> pContext;
			uint32 batch = 0;					// Index of the open batch, or of the next one.
			uint32 record = None;				// Its BatchRecord in m_Batches.
			bool hasWork = false;
			std::vector<uint64> fences;			// Fence of each submitted batch.
			uint64 waited[QueueCount] = {};		// The highest fence of each queue this queue waits for.
		};
		QueueData queues[QueueCount];
		auto data = [&](RHI::QueueType queue) -> QueueData& { return queues[QueueIndex(queue)]; };

		auto submit = [&](RHI::QueueType queue)
		{
			QueueData& q = data(queue);
			if (!q.pContext)
				return;
			q.fences.push_back(q.pContext->Finish());
			q.pContext.reset();
			q.record = None;
			q.hasWork = false;
			++q.batch;
		};
		// The fence of a batch, submitting it if it is still open.
		auto fenceOf = [&](RHI::QueueType queue, uint32 batch) -> uint64
		{
			QueueData& q = data(queue);
			if (batch == q.batch && q.pContext)
				submit(queue);
			return batch < q.fences.size() ? q.fences[batch] : 0;
		};
		auto begin = [&](RHI::QueueType queue)
		{
			QueueData& q = data(queue);
			if (q.pContext)
				return;
			const char* pSuffix = queue == RHI::QueueType::Compute ? " (Compute)" : queue == RHI::QueueType::Copy ? " (Copy)" : "";
			q.pContext = pDevice->BeginCommandContext(contextName + pSuffix, queue, RHI::StateTracking::Explicit);
			q.record = (uint32)m_Batches.size();
			m_Batches.push_back({ queue, q.batch });
		};
		// The next commands of 'queue' wait for batch 'batch' of 'other'. A batch with recorded work is submitted
		// first, so the wait does not hold back work that does not need it.
		auto addWait = [&](RHI::QueueType queue, RHI::QueueType other, uint32 batch)
		{
			if (queue == other)
				return; // A queue runs its batches in order.
			const uint64 fence = fenceOf(other, batch);
			QueueData& q = data(queue);
			uint64& waited = q.waited[QueueIndex(other)];
			if (fence == 0 || fence <= waited)
				return;
			if (q.pContext && q.hasWork)
				submit(queue);
			begin(queue);
			q.pContext->AddQueueWait(fence);
			waited = fence;
			m_Batches[q.record].waits.push_back({ other, batch });
		};

		// Every use of every resource before this graphics batch (earlier frames, custom passes) is complete before the
		// other queues start: the graphics queue may still be using what they touch first.
		uint32 baselineBatch = None;
		auto open = [&](RHI::QueueType queue)
		{
			begin(queue);
			if (queue != RHI::QueueType::Graphics && baselineBatch != None)
				addWait(queue, RHI::QueueType::Graphics, baselineBatch);
		};
		for (const Pass& pass : m_Passes)
		{
			if (!pass.culled && !pass.custom && GetQueueType(pass.queue, settings) != RHI::QueueType::Graphics)
			{
				begin(RHI::QueueType::Graphics);
				baselineBatch = data(RHI::QueueType::Graphics).batch;
				submit(RHI::QueueType::Graphics);
				break;
			}
		}

		// ------------------------------------------------- States -------------------------------------------------
		// The state of each resource after the work recorded so far, on any queue. Taken from the tracked state the
		// first time (or after a custom pass, which tracks states itself). 'touched' is the last batch of each queue
		// that used it: a queue that changes its state must wait for the others' use first.
		std::vector<RHI::ResourceState> states(m_Resources.size(), RHI::ResourceState::Common);
		std::vector<bool> known(m_Resources.size(), false);
		std::vector<std::array<uint32, QueueCount>> touched(m_Resources.size());
		for (auto& t : touched)
			t.fill(None);
		auto currentState = [&](uint32 r)
		{
			if (!known[r])
			{
				states[r] = m_Resources[r].GetRHI()->GetCurrentState();
				known[r] = true;
			}
			return states[r];
		};
		auto waitForOtherUses = [&](RHI::QueueType queue, uint32 r)
		{
			for (RHI::QueueType other : AllQueues)
				if (other != queue && touched[r][QueueIndex(other)] != None)
					addWait(queue, other, touched[r][QueueIndex(other)]);
		};

		for (uint32 p = 0; p < m_Passes.size(); ++p)
		{
			Pass& pass = m_Passes[p];
			pass.barriers.clear();
			pass.batch = None;
			if (pass.culled)
				continue;
			const RHI::QueueType queue = pass.custom ? RHI::QueueType::Graphics : GetQueueType(pass.queue, settings);
			const uint32 qi = QueueIndex(queue);
			pass.ranOn = queue;

#if RS_PROFILER_ENABLED
			// Passes are named at run time, so their timers are registered here (once per name, then looked up).
			const Profiler::TimerId cpuTimer = Profiler::RegisterTimer("Passes", pass.name.c_str(), 0, Profiler::TimerType::CPU);
			const Profiler::TimerId gpuTimer = Profiler::RegisterTimer("Passes", pass.name.c_str(), 0, Profiler::TimerType::GPU);
			Profiler::ScopeGuard cpuScope(cpuTimer);
#endif

			if (pass.custom)
			{
				// Submit what was recorded so far: the custom pass starts from the states it leaves, after the work of
				// every queue.
				for (RHI::QueueType other : AllQueues)
					submit(other);
				QueueData& graphics = data(RHI::QueueType::Graphics);
				std::unique_ptr<RHI::CommandContext> pCustom = pDevice->BeginCommandContext(pass.name);
				BatchRecord record{ RHI::QueueType::Graphics, graphics.batch };
				record.custom = true;
				record.passes.push_back(p);
				for (RHI::QueueType other : { RHI::QueueType::Compute, RHI::QueueType::Copy })
				{
					const QueueData& o = data(other);
					uint64& waited = graphics.waited[QueueIndex(other)];
					if (!o.fences.empty() && o.fences.back() > waited)
					{
						pCustom->AddQueueWait(o.fences.back());
						waited = o.fences.back();
						record.waits.push_back({ other, (uint32)o.fences.size() - 1 });
					}
				}
				m_Batches.push_back(std::move(record));
				{
#if RS_PROFILER_ENABLED
					Profiler::GpuScopeGuard gpuScope(*pCustom, gpuTimer, pass.name.c_str());
#else
					RS_RHI_SCOPED_EVENT(*pCustom, pass.name.c_str());
#endif
					if (pass.customExecute)
						pass.customExecute(*pCustom);
				}
				graphics.fences.push_back(pCustom->Finish());
				pass.batch = graphics.batch++;

				// Everything so far is ordered before this batch, and its states are tracked again.
				baselineBatch = pass.batch;
				std::fill(known.begin(), known.end(), false);
				for (auto& t : touched)
					t.fill(None);
				continue;
			}

			// 1. The barriers. One that this queue cannot record (its current state is not valid here, for example
			// RenderTarget before a compute pass) is recorded on the graphics queue, which this queue then waits for.
			struct Planned
			{
				uint32 resource;
				RHI::ResourceState before;
				RHI::ResourceState after;
				bool barrier;
				bool uav;
			};
			std::vector<Planned> planned;
			planned.reserve(pass.accesses.size());
			bool missing = false;
			bool handoff = false;
			for (const Access& access : pass.accesses)
			{
				const uint32 r = access.resource;
				RHI::Resource* pResource = m_Resources[r].GetRHI();
				if (!pResource)
				{
					missing = true;
					continue;
				}
				const RHI::ResourceState required = RHI::AdaptStateToQueue(access.state, queue);
				const RHI::ResourceState before = currentState(r);
				const bool beforeValid = RHI::IsStateValidOnQueue(before, queue);
				if (beforeValid && RHI::IsStateCompatible(before, required))
				{
					// Unordered access after unordered access on this queue: the writes must finish first. Another
					// queue's writes are complete through the fence wait.
					const bool uav = required == RHI::ResourceState::UnorderedAccess && touched[r][qi] != None;
					planned.push_back({ r, before, before, false, uav });
				}
				else if (beforeValid)
				{
					planned.push_back({ r, before, required, true, false });
					states[r] = required;
				}
				else
				{
					waitForOtherUses(RHI::QueueType::Graphics, r);
					open(RHI::QueueType::Graphics);
					QueueData& graphics = data(RHI::QueueType::Graphics);
					graphics.pContext->Barrier(*pResource, before, required);
					graphics.hasWork = true;
					pass.barriers.push_back({ r, before, required, false, RHI::QueueType::Graphics });
					touched[r][0] = graphics.batch;
					states[r] = required;
					planned.push_back({ r, required, required, false, false });
					handoff = true;
				}
			}

			// 2. The waits: for the passes this one needs, for the graphics queue's handoff barriers, and for the other
			// queues' uses of the resources whose state this queue changes.
			for (uint32 dependency : pass.dependsOn)
			{
				const Pass& other = m_Passes[dependency];
				if (!other.culled && other.batch != None)
					addWait(queue, other.ranOn, other.batch);
			}
			if (handoff)
				addWait(queue, RHI::QueueType::Graphics, data(RHI::QueueType::Graphics).batch);
			for (const Planned& plan : planned)
				if (plan.barrier)
					waitForOtherUses(queue, plan.resource);
			open(queue);

			// 3. Record.
			QueueData& q = data(queue);
			RHI::CommandContext& context = *q.pContext;
			{
#if RS_PROFILER_ENABLED
				Profiler::GpuScopeGuard gpuScope(context, gpuTimer, pass.name.c_str());
#else
				RS_RHI_SCOPED_EVENT(context, pass.name.c_str());
#endif
				for (const Planned& plan : planned)
				{
					RHI::Resource& resource = *m_Resources[plan.resource].GetRHI();
					// Also declares the state when no barrier is needed, so the context accepts the resource.
					context.Barrier(resource, plan.before, plan.after);
					if (plan.barrier)
						pass.barriers.push_back({ plan.resource, plan.before, plan.after, false, queue });
					if (plan.uav)
					{
						context.UAVBarrier(resource);
						pass.barriers.push_back({ plan.resource, plan.before, plan.after, true, queue });
					}
					touched[plan.resource][qi] = q.batch;
				}
				q.hasWork = true;
				pass.batch = q.batch;
				m_Batches[q.record].passes.push_back(p);

				if (missing)
					RS_LOG_ERROR("RenderGraph: pass '{}' is skipped, a resource it uses could not be created.", pass.name);
				else if (pass.execute)
				{
					RGContext ctx(*this, context);
					pass.execute(ctx);
				}
			}
		}

		// The graphics queue waits for the other queues: the frame's last graphics fence then covers all its work, so
		// the transient resources can be reused and the caller's fence (frame pacing) means the whole frame.
		for (RHI::QueueType other : { RHI::QueueType::Compute, RHI::QueueType::Copy })
		{
			const QueueData& o = data(other);
			if (o.pContext)
				addWait(RHI::QueueType::Graphics, other, o.batch);
			else if (!o.fences.empty())
				addWait(RHI::QueueType::Graphics, other, (uint32)o.fences.size() - 1);
		}

		// Imported resources that must leave the graph in a given state.
		for (uint32 r = 0; r < m_Resources.size(); ++r)
		{
			const Resource& resource = m_Resources[r];
			RHI::Resource* pResource = resource.GetRHI();
			if (!resource.imported || !resource.hasFinalState || !pResource)
				continue;
			open(RHI::QueueType::Graphics);
			const RHI::ResourceState before = currentState(r);
			if (before != resource.finalState)
			{
				data(RHI::QueueType::Graphics).pContext->Barrier(*pResource, before, resource.finalState);
				states[r] = resource.finalState;
				m_FinalBarriers.push_back({ r, before, resource.finalState, false, RHI::QueueType::Graphics });
			}
		}

		open(RHI::QueueType::Graphics);
		return std::move(data(RHI::QueueType::Graphics).pContext);
	}

	void RenderGraph::Reset()
	{
		m_Passes.clear();
		m_Resources.clear();
		m_Imported.clear();
		m_FinalBarriers.clear();
		m_Batches.clear();
		m_IsCompiled = false;
	}

	nlohmann::json RenderGraph::ToJson() const
	{
		auto barrierJson = [&](const BarrierRecord& barrier)
		{
			nlohmann::json json = { {"resource", m_Resources[barrier.resource].name}, {"queue", RHI::ToString(barrier.queue)} };
			if (barrier.uav)
				json["uav"] = true;
			else
			{
				json["before"] = RHI::ToString(barrier.before);
				json["after"] = RHI::ToString(barrier.after);
			}
			return json;
		};

		nlohmann::json passes = nlohmann::json::array();
		for (const Pass& pass : m_Passes)
		{
			nlohmann::json accesses = nlohmann::json::array();
			for (const Access& access : pass.accesses)
				accesses.push_back({ {"resource", m_Resources[access.resource].name}, {"state", RHI::ToString(access.state)}, {"write", access.write} });
			nlohmann::json dependsOn = nlohmann::json::array();
			for (uint32 dependency : pass.dependsOn)
				dependsOn.push_back(m_Passes[dependency].name);
			nlohmann::json barriers = nlohmann::json::array();
			for (const BarrierRecord& barrier : pass.barriers)
				barriers.push_back(barrierJson(barrier));

			passes.push_back({
				{"name", pass.name},
				{"queue", ToString(pass.queue)},
				{"culled", pass.culled},
				{"ranOn", pass.culled ? nlohmann::json() : nlohmann::json(RHI::ToString(pass.ranOn))},
				{"batch", pass.batch == ~0u ? nlohmann::json() : nlohmann::json(pass.batch)},
				{"custom", pass.custom},
				{"sideEffect", pass.sideEffect},
				{"accesses", accesses},
				{"dependsOn", dependsOn},
				{"barriers", barriers},
			});
		}

		nlohmann::json resources = nlohmann::json::array();
		for (const Resource& resource : m_Resources)
		{
			nlohmann::json json = {
				{"name", resource.name},
				{"kind", resource.kind == Kind::Texture ? "texture" : "buffer"},
				{"imported", resource.imported},
				{"used", resource.firstPass != ~0u},
			};
			if (resource.kind == Kind::Texture)
			{
				json["width"] = resource.textureDesc.width;
				json["height"] = resource.textureDesc.height;
				json["format"] = ToString(resource.textureDesc.format);
			}
			else
				json["size"] = resource.bufferDesc.GetSizeInBytes();
			if (resource.hasFinalState)
				json["finalState"] = RHI::ToString(resource.finalState);
			resources.push_back(std::move(json));
		}

		nlohmann::json finalBarriers = nlohmann::json::array();
		for (const BarrierRecord& barrier : m_FinalBarriers)
			finalBarriers.push_back(barrierJson(barrier));

		// Batches in the order they were started. "waits" are GPU waits on other queues' batches before this one.
		nlohmann::json batches = nlohmann::json::array();
		for (const BatchRecord& batch : m_Batches)
		{
			nlohmann::json names = nlohmann::json::array();
			for (uint32 pass : batch.passes)
				names.push_back(m_Passes[pass].name);
			nlohmann::json waits = nlohmann::json::array();
			for (const BatchRecord::Wait& wait : batch.waits)
				waits.push_back({ {"queue", RHI::ToString(wait.queue)}, {"batch", wait.batch} });
			nlohmann::json json = { {"queue", RHI::ToString(batch.queue)}, {"index", batch.index}, {"passes", names}, {"waits", waits} };
			if (batch.custom)
				json["custom"] = true;
			batches.push_back(std::move(json));
		}

		return {
			{"passes", passes},
			{"resources", resources},
			{"batches", batches},
			{"finalBarriers", finalBarriers},
			{"settings", { {"asyncCompute", m_Settings.asyncCompute}, {"copyQueue", m_Settings.copyQueue} }},
		};
	}
}
