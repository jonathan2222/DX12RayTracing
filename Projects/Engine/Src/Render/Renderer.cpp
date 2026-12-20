#include "PreCompiled.h"
#include "Render/Renderer.h"

#include "Core/RenderDoc.h"
#include "Profiler/Profiler.h"

namespace RS
{
	Renderer* Renderer::Get()
	{
		static Renderer s_Renderer;
		return &s_Renderer;
	}

	void Renderer::Init(const RendererDesc& desc)
	{
		RS_ASSERT(RHI::Device::IsCreated(), "Renderer::Init needs the RHI device.");
		RS_ASSERT(!m_IsInitialized, "Renderer::Init was called twice.");

		m_Desc = desc;
		m_Desc.framesInFlight = std::max(1u, m_Desc.framesInFlight);
		m_SubmittedFrames = 0;
		m_RenderedFrames = 0;
		m_Quit = false;
		m_Busy = false;
		m_pBuilding = std::make_unique<FrameData>();
		m_IsInitialized = true;

#if RS_PROFILER_ENABLED
		// The render thread times the GPU frames now, so they line up with the frames it records.
		Profiler::SetGpuFramesExternal(true);
#endif

		if (m_Desc.singleThreaded)
		{
			m_RenderThreadId = std::this_thread::get_id();
			RS_LOG_INFO("[Renderer] Rendering on the game thread (-singleThreadedRender).");
		}
		else
		{
			m_Thread = std::thread([this]() { ThreadMain(); });
			RS_LOG_INFO("[Renderer] Started the render thread.");
		}
	}

	void Renderer::Release()
	{
		if (!m_IsInitialized)
			return;

		Flush();
		if (m_Thread.joinable())
		{
			{
				std::lock_guard<std::mutex> lock(m_Mutex);
				m_Quit = true;
			}
			m_Condition.notify_all();
			m_Thread.join();
		}

		// Commands enqueued after the last frame (for example a resize while closing) are dropped with the frame.
		m_pBuilding.reset();
		m_FrameFences.clear();
		m_RenderThreadId = {};
		m_IsInitialized = false;

#if RS_PROFILER_ENABLED
		Profiler::SetGpuFramesExternal(false);
#endif
	}

	bool Renderer::IsRenderThread() const
	{
		return std::this_thread::get_id() == m_RenderThreadId;
	}

	void Renderer::AddPass(const std::string& name, PassFunction execute)
	{
		if (!m_IsInitialized)
		{
			RS_LOG_WARNING_ONCE_IF(true, "Renderer::AddPass: the renderer is not initialized. The pass '{}' is dropped.", name);
			return;
		}
		if (!execute)
			return;
		std::lock_guard<std::mutex> lock(m_BuildMutex);
		m_pBuilding->passes.push_back({ name, std::move(execute) });
	}

	void Renderer::Present(const RHI::Ref<RHI::Texture>& pTarget)
	{
		if (!m_IsInitialized)
			return;
		if (pTarget && !HasAnyFlag(pTarget->GetDesc().usage, RHI::TextureUsage::ShaderResource))
		{
			RS_LOG_ERROR("Renderer::Present: '{}' is not a shader resource and cannot be presented.", pTarget->GetName());
			return;
		}
		std::lock_guard<std::mutex> lock(m_BuildMutex);
		m_pBuilding->pPresentTarget = pTarget;
	}

	void Renderer::Enqueue(Command command)
	{
		if (!m_IsInitialized || !command)
			return;
		std::lock_guard<std::mutex> lock(m_BuildMutex);
		m_pBuilding->commands.push_back(std::move(command));
	}

	void Renderer::SubmitFrame()
	{
		RS_ASSERT(m_IsInitialized, "Renderer::SubmitFrame: the renderer is not initialized.");
		RS_PROFILE_SCOPE_G("Renderer", "SubmitFrame", 0);

		std::unique_ptr<FrameData> pFrame;
		{
			std::lock_guard<std::mutex> lock(m_BuildMutex);
			pFrame = std::move(m_pBuilding);
			m_pBuilding = std::make_unique<FrameData>();
		}
		pFrame->frameIndex = ++m_SubmittedFrames;
#if RS_PROFILER_ENABLED
		pFrame->profilerFrameIndex = Profiler::GetFrameIndex();
#endif

		// ImGui is built here, on the game thread: its windows read game state. Only the draw data goes to the render
		// thread. Without a target to draw on, the ImGui frame is still ended so queued windows do not pile up.
		ImGuiRenderer* pImGui = ImGuiRenderer::Get();
		if (pImGui->IsInitialized())
			pImGui->BuildFrame(pFrame->imgui);

		Push(std::move(pFrame));
	}

	void Renderer::Push(std::unique_ptr<FrameData> pFrame)
	{
		if (m_Desc.singleThreaded)
		{
			RenderFrame(*pFrame);
			std::lock_guard<std::mutex> lock(m_Mutex);
			m_RenderedFrames = pFrame->frameIndex;
			return;
		}

		std::unique_lock<std::mutex> lock(m_Mutex);
		{
			// One frame ahead at most: the previous frame must be done before this one is handed over.
			RS_PROFILE_SCOPE_G("Renderer", "Wait for render thread", 0x808080);
			m_Condition.wait(lock, [this]() { return !m_pPending && !m_Busy; });
		}
		m_pPending = std::move(pFrame);
		lock.unlock();
		m_Condition.notify_all();
	}

	void Renderer::Flush()
	{
		if (!m_IsInitialized)
			return;
		if (!m_Desc.singleThreaded)
		{
			std::unique_lock<std::mutex> lock(m_Mutex);
			m_Condition.wait(lock, [this]() { return !m_pPending && !m_Busy; });
		}
		RHI::GetDevice()->WaitForIdle();
	}

	uint64 Renderer::GetRenderedFrameCount() const
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		return m_RenderedFrames;
	}

	void Renderer::ThreadMain()
	{
		m_RenderThreadId = std::this_thread::get_id();
		RS_PROFILE_THREAD("Render");

		while (true)
		{
			std::unique_ptr<FrameData> pFrame;
			{
				std::unique_lock<std::mutex> lock(m_Mutex);
				m_Condition.wait(lock, [this]() { return m_pPending || m_Quit; });
				if (!m_pPending)
					break; // Quit, and nothing left to render.
				pFrame = std::move(m_pPending);
				m_Busy = true;
			}

			RenderFrame(*pFrame);
			const uint64 frameIndex = pFrame->frameIndex;
			pFrame.reset(); // Release the frame's references on this thread, before the game thread continues.

			{
				std::lock_guard<std::mutex> lock(m_Mutex);
				m_Busy = false;
				m_RenderedFrames = frameIndex;
			}
			m_Condition.notify_all();
		}
	}

	void Renderer::WaitForFramesInFlight()
	{
		// Before recording a frame, the GPU must be done with the frame that used the same per-frame memory.
		while (m_FrameFences.size() >= m_Desc.framesInFlight)
		{
			const uint64 fence = m_FrameFences.front();
			m_FrameFences.pop_front();
			if (!RHI::GetDevice()->IsFenceComplete(fence))
			{
				RS_PROFILE_SCOPE_G("Renderer", "Wait for GPU", 0x808080);
				RHI::GetDevice()->WaitForFence(fence);
			}
		}
	}

	void Renderer::RenderFrame(FrameData& frame)
	{
		RS_PROFILE_SCOPE_G("Renderer", "RenderFrame", 0);
		RHI::Device* pDevice = RHI::GetDevice();

		WaitForFramesInFlight();
		{
			// Releases resources the GPU is done with and reports graphics debug layer messages.
			RS_PROFILE_SCOPE_G("Renderer", "Device BeginFrame", 0);
			pDevice->BeginFrame();
		}

		for (Command& command : frame.commands)
			command();

		if (m_Desc.pRenderDoc)
			m_Desc.pRenderDoc->StartFrameCapture();
#if RS_PROFILER_ENABLED
		Profiler::BeginGpuFrame(frame.profilerFrameIndex);
#endif

		std::unique_ptr<RHI::CommandContext> pContext = pDevice->BeginCommandContext("Frame");
		for (Pass& pass : frame.passes)
		{
#if RS_PROFILER_ENABLED
			// Passes are named at run time, so their timers are registered here (once per name, then looked up).
			const Profiler::TimerId cpuTimer = Profiler::RegisterTimer("Passes", pass.name.c_str(), 0, Profiler::TimerType::CPU);
			const Profiler::TimerId gpuTimer = Profiler::RegisterTimer("Passes", pass.name.c_str(), 0, Profiler::TimerType::GPU);
			Profiler::ScopeGuard cpuScope(cpuTimer);
			Profiler::GpuScopeGuard gpuScope(*pContext, gpuTimer, pass.name.c_str());
#else
			RS_RHI_SCOPED_EVENT(*pContext, pass.name.c_str());
#endif
			pass.execute(*pContext);
		}

		RHI::SwapChain* pSwapChain = pDevice->GetSwapChain();
		if (frame.pPresentTarget)
		{
			if (frame.imgui.IsValid())
			{
				RS_PROFILE_SCOPE_G("Renderer", "ImGui", 0);
				ImGuiRenderer::Get()->RenderFrame(frame.imgui, *frame.pPresentTarget, *pContext);
			}
		}

		if (frame.pPresentTarget && pSwapChain)
			pSwapChain->Present(*frame.pPresentTarget, pContext.get()); // Finishes the context.
		else
			pContext->Finish();
		pContext.reset();

#if RS_PROFILER_ENABLED
		Profiler::EndGpuFrame();
#endif
		if (m_Desc.pRenderDoc)
			m_Desc.pRenderDoc->EndFrameCapture();

		// Present submits its own work, so the frame's fence comes from an empty context submitted after it.
		std::unique_ptr<RHI::CommandContext> pEnd = pDevice->BeginCommandContext("Frame End");
		m_FrameFences.push_back(pEnd->Finish());
	}
}
