#include "PreCompiled.h"
#include "Render/RenderGraph.h"

#include "Profiler/Profiler.h"

#include <unordered_set>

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
		if (write != RHI::IsWriteState(state))
		{
			RS_LOG_ERROR("RenderGraph: pass '{}' {} '{}' as {}, which is a {} state.", pass.name, write ? "writes" : "reads", resource.name,
				RHI::ToString(state), write ? "read" : "write");
			return;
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

	std::unique_ptr<RHI::CommandContext> RenderGraph::Execute(RGResourcePool& pool, const std::string& contextName)
	{
		RS_PROFILE_SCOPE_G("Renderer", "Graph Execute", 0);
		if (!m_IsCompiled)
			Compile();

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

		// The states of the resources in the open context. Filled from the tracked states when a context starts: the
		// contexts before it were submitted (explicit) or recorded (automatic), so the tracked states are current.
		std::unique_ptr<RHI::CommandContext> pContext;
		std::unordered_map<RHI::Resource*, RHI::ResourceState> states;
		std::unordered_set<RHI::Resource*> usedInGraph;
		auto ensureContext = [&]()
		{
			if (!pContext)
			{
				pContext = pDevice->BeginCommandContext(contextName, RHI::QueueType::Graphics, RHI::StateTracking::Explicit);
				states.clear();
			}
		};
		auto currentState = [&](RHI::Resource* pResource)
		{
			auto it = states.find(pResource);
			return it != states.end() ? it->second : pResource->GetCurrentState();
		};

		for (Pass& pass : m_Passes)
		{
			pass.barriers.clear();
			if (pass.culled)
				continue;

			if (pass.queue != RGQueue::Graphics)
				RS_LOG_WARNING_ONCE_IF(true, "RenderGraph: pass '{}' asks for the {} queue. Only the graphics queue is used for now.", pass.name, ToString(pass.queue));

#if RS_PROFILER_ENABLED
			// Passes are named at run time, so their timers are registered here (once per name, then looked up).
			const Profiler::TimerId cpuTimer = Profiler::RegisterTimer("Passes", pass.name.c_str(), 0, Profiler::TimerType::CPU);
			const Profiler::TimerId gpuTimer = Profiler::RegisterTimer("Passes", pass.name.c_str(), 0, Profiler::TimerType::GPU);
			Profiler::ScopeGuard cpuScope(cpuTimer);
#endif

			if (pass.custom)
			{
				// Submit what was recorded so far: the custom pass starts from the states it leaves.
				if (pContext)
				{
					pContext->Finish();
					pContext.reset();
				}
				std::unique_ptr<RHI::CommandContext> pCustom = pDevice->BeginCommandContext(pass.name);
				{
#if RS_PROFILER_ENABLED
					Profiler::GpuScopeGuard gpuScope(*pCustom, gpuTimer, pass.name.c_str());
#else
					RS_RHI_SCOPED_EVENT(*pCustom, pass.name.c_str());
#endif
					if (pass.customExecute)
						pass.customExecute(*pCustom);
				}
				pCustom->Finish();
				for (const Access& access : pass.accesses)
					usedInGraph.insert(m_Resources[access.resource].GetRHI());
				continue;
			}

			ensureContext();
			{
#if RS_PROFILER_ENABLED
				Profiler::GpuScopeGuard gpuScope(*pContext, gpuTimer, pass.name.c_str());
#else
				RS_RHI_SCOPED_EVENT(*pContext, pass.name.c_str());
#endif
				bool missing = false;
				for (const Access& access : pass.accesses)
				{
					const Resource& resource = m_Resources[access.resource];
					RHI::Resource* pResource = resource.GetRHI();
					if (!pResource)
					{
						missing = true;
						continue;
					}
					const RHI::ResourceState required = RHI::AdaptStateToQueue(access.state, RHI::QueueType::Graphics);
					const RHI::ResourceState before = currentState(pResource);
					RHI::ResourceState after = before;
					if (!RHI::IsStateCompatible(before, required))
					{
						after = required;
						pass.barriers.push_back({ access.resource, before, after, false });
					}
					else if (required == RHI::ResourceState::UnorderedAccess && usedInGraph.contains(pResource))
					{
						// Unordered access after unordered access: the writes must finish before the next pass.
						pContext->UAVBarrier(*pResource);
						pass.barriers.push_back({ access.resource, before, after, true });
					}
					// Also declares the state when no barrier is needed, so the context accepts the resource.
					pContext->Barrier(*pResource, before, after);
					states[pResource] = after;
					usedInGraph.insert(pResource);
				}

				if (missing)
					RS_LOG_ERROR("RenderGraph: pass '{}' is skipped, a resource it uses could not be created.", pass.name);
				else if (pass.execute)
				{
					RGContext context(*this, *pContext);
					pass.execute(context);
				}
			}
		}

		// Imported resources that must leave the graph in a given state.
		m_FinalBarriers.clear();
		for (uint32 r = 0; r < m_Resources.size(); ++r)
		{
			const Resource& resource = m_Resources[r];
			RHI::Resource* pResource = resource.GetRHI();
			if (!resource.imported || !resource.hasFinalState || !pResource)
				continue;
			ensureContext();
			const RHI::ResourceState before = currentState(pResource);
			if (before != resource.finalState)
			{
				pContext->Barrier(*pResource, before, resource.finalState);
				states[pResource] = resource.finalState;
				m_FinalBarriers.push_back({ r, before, resource.finalState, false });
			}
		}

		ensureContext();
		return pContext;
	}

	void RenderGraph::Reset()
	{
		m_Passes.clear();
		m_Resources.clear();
		m_Imported.clear();
		m_FinalBarriers.clear();
		m_IsCompiled = false;
	}

	nlohmann::json RenderGraph::ToJson() const
	{
		auto barrierJson = [&](const BarrierRecord& barrier)
		{
			nlohmann::json json = { {"resource", m_Resources[barrier.resource].name} };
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

		return { {"passes", passes}, {"resources", resources}, {"finalBarriers", finalBarriers} };
	}
}
