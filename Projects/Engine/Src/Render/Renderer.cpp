#include "PreCompiled.h"
#include "Render/Renderer.h"

#include "Core/Console.h"
#include "Core/RenderDoc.h"
#include "Core/Remote/RemoteControl.h"
#include "Profiler/Profiler.h"

#include <stb_image_write.h>

#include <fstream>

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
		m_Meshes.Init(m_Desc.meshes);
		m_IsInitialized = true;
		RegisterRemoteCommands();

		// The renderer outlives the console's use of these pointers (it is a static singleton).
		Console* pConsole = Console::Get();
		if (!pConsole->GetVariable("r.asyncCompute"))
			pConsole->AddVar("r.asyncCompute", m_GraphSettings.asyncCompute, Console::Flag::NONE,
				"Render graph passes for the async compute queue run on it. 0: they run on the graphics queue.");
		if (!pConsole->GetVariable("r.copyQueue"))
			pConsole->AddVar("r.copyQueue", m_GraphSettings.copyQueue, Console::Flag::NONE,
				"Render graph passes for the copy queue run on it. 0: they run on the graphics queue.");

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
		m_ResourcePool.Clear();
		m_Meshes.Release();
		m_Textures.Clear();
		m_Fonts.Clear();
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

	RenderGraph& Renderer::GetGraph()
	{
		RS_ASSERT(m_IsInitialized, "Renderer::GetGraph: the renderer is not initialized.");
		RS_ASSERT(m_Desc.singleThreaded || !IsRenderThread(), "Renderer::GetGraph is for the game thread. Passes on the render thread add to the graph they run in.");
		return *m_pBuilding->pGraph;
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
		GetGraph().AddCustomPass(name, std::move(execute));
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

		// ImGui is built here, on the game thread: its windows read game state. Only the draw data goes to the render
		// thread. Without a target to draw on, the ImGui frame is still ended so queued windows do not pile up.
		// It is built before the frame's graph is taken, so passes its windows add (an editor viewport drawing the scene
		// with the camera the window's input just moved) are in this frame, together with the ImGui that shows them.
		ImGuiRenderer::FrameData imgui;
		ImGuiRenderer* pImGui = ImGuiRenderer::Get();
		if (pImGui->IsInitialized())
			pImGui->BuildFrame(imgui);

		std::unique_ptr<FrameData> pFrame;
		{
			std::lock_guard<std::mutex> lock(m_BuildMutex);
			pFrame = std::move(m_pBuilding);
			m_pBuilding = std::make_unique<FrameData>();
		}
		pFrame->frameIndex = ++m_SubmittedFrames;
		pFrame->graphSettings = m_GraphSettings;

		// The next frame's graph starts with the uploads of the meshes made so far. Frames up to 'completed' are done
		// on the GPU: frame R waited for frame R - framesInFlight before it was recorded.
		const uint64 rendered = GetRenderedFrameCount();
		const uint64 completed = rendered > m_Desc.framesInFlight ? rendered - m_Desc.framesInFlight : 0;
		m_Meshes.AddUploadPass(*m_pBuilding->pGraph, m_SubmittedFrames + 1, completed);
#if RS_PROFILER_ENABLED
		pFrame->profilerFrameIndex = Profiler::GetFrameIndex();
#endif
		pFrame->imgui = std::move(imgui);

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

	uint64 Renderer::GetLastGraph(nlohmann::json& out) const
	{
		std::lock_guard<std::mutex> lock(m_GraphDumpMutex);
		out = m_LastGraph;
		return m_LastGraphFrame;
	}

	void Renderer::RegisterRemoteCommands()
	{
#if RS_REMOTE_CONTROL_ENABLED
		RemoteControl::RegisterCommand({ "renderer.graph",
			"The render graph of the next rendered frame: its passes (queue asked for and queue it ran on, batch, culled or "
			"not, resources read and written with their states, dependencies, barriers recorded before the pass and on which "
			"queue), its resources (transient or imported, size, format), its batches (one command context each, in the order "
			"they were started, with the GPU waits on other queues' batches before them), the barriers at the end of the "
			"graph and the queue settings (r.asyncCompute, r.copyQueue).",
			R"({"type":"object","properties":{}})" },
			[](const nlohmann::json&, RemoteControl::Reply reply)
			{
				Renderer* pRenderer = Renderer::Get();
				if (!pRenderer->IsInitialized())
				{
					reply.Error("The renderer is not initialized.");
					return;
				}
				nlohmann::json unused;
				const uint64 previous = pRenderer->GetLastGraph(unused);
				pRenderer->RequestGraphDump();
				uint32 framesLeft = 600;
				RemoteControl::AddFrameTask([=]() mutable -> bool
					{
						nlohmann::json graph;
						const uint64 frame = pRenderer->GetLastGraph(graph);
						if (frame != previous)
						{
							graph["frame"] = frame;
							reply.Ok(graph);
							return true;
						}
						if (--framesLeft == 0)
						{
							reply.Error("No frame was rendered.");
							return true;
						}
						return false;
					});
			});

		RemoteControl::RegisterCommand({ "renderer.screenshot",
			"Writes the next frame to a PNG file, as the window shows it. Answers with the path and the size.",
			R"({"type":"object","properties":{"path":{"type":"string","description":"Full path of the PNG file. Its folder must exist."}},"required":["path"]})" },
			[](const nlohmann::json& params, RemoteControl::Reply reply)
			{
				Renderer* pRenderer = Renderer::Get();
				if (!pRenderer->IsInitialized())
				{
					reply.Error("The renderer is not initialized.");
					return;
				}
				struct Result
				{
					std::atomic<bool> isDone = false;
					std::string error;
					uint32 width = 0;
					uint32 height = 0;
				};
				auto pResult = std::make_shared<Result>();
				const std::string path = params.at("path").get<std::string>();
				pRenderer->RequestScreenshot(std::filesystem::path((const char8_t*)path.c_str()), [pResult](const std::string& error, uint32 width, uint32 height)
					{
						pResult->error = error;
						pResult->width = width;
						pResult->height = height;
						pResult->isDone = true;
					});
				uint32 framesLeft = 600;
				RemoteControl::AddFrameTask([=]() mutable -> bool
					{
						if (!pResult->isDone)
						{
							if (--framesLeft > 0)
								return false;
							reply.Error("No frame was presented.");
						}
						else if (!pResult->error.empty())
							reply.Error(pResult->error);
						else
							reply.Ok({ {"path", path}, {"width", pResult->width}, {"height", pResult->height} });
						return true;
					});
			});
#endif
	}

	void Renderer::RequestScreenshot(const std::filesystem::path& path, ScreenshotDone done)
	{
		std::optional<Screenshot> replaced = Screenshot{ path, std::move(done) };
		{
			std::lock_guard<std::mutex> lock(m_ScreenshotMutex);
			replaced.swap(m_ScreenshotRequest);
		}
		if (replaced && replaced->done)
			replaced->done("Another screenshot was requested before the next frame.", 0, 0);
	}

	void Renderer::WriteScreenshot(const Screenshot& screenshot)
	{
		// Rows in the buffer are aligned, and the alpha of the window means nothing.
		const uint8* pData = (const uint8*)screenshot.pBuffer->Map();
		if (!pData)
		{
			screenshot.done("The picture could not be read back.", 0, 0);
			return;
		}
		const size_t rowPitch = ((size_t)screenshot.width * 4 + 255) & ~(size_t)255;
		std::vector<uint8> pixels((size_t)screenshot.width * screenshot.height * 3);
		uint8* pOut = pixels.data();
		for (uint32 y = 0; y < screenshot.height; ++y)
		{
			const uint8* pRow = pData + y * rowPitch;
			for (uint32 x = 0; x < screenshot.width; ++x, pRow += 4, pOut += 3)
				std::copy_n(pRow, 3, pOut);
		}
		screenshot.pBuffer->Unmap();

		std::ofstream file(screenshot.path, std::ios::binary);
		const auto write = [](void* pContext, void* pBytes, int size) { ((std::ofstream*)pContext)->write((const char*)pBytes, size); };
		const bool isWritten = file && stbi_write_png_to_func(write, &file, (int)screenshot.width, (int)screenshot.height, 3, pixels.data(), 0) && file.good();
		screenshot.done(isWritten ? "" : "The file could not be written.", screenshot.width, screenshot.height);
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

		m_ResourcePool.BeginFrame();
		RenderGraph& graph = *frame.pGraph;
		RHI::SwapChain* pSwapChain = pDevice->GetSwapChain();
		std::optional<Screenshot> screenshot;
		if (frame.pPresentTarget)
		{
			// ImGui on top of the presented texture, reading the textures its windows show.
			const RGTexture target = graph.Import(frame.pPresentTarget);
			if (frame.imgui.IsValid())
			{
				const ImGuiRenderer::FrameData* pImGui = &frame.imgui;
				RHI::Texture* pTargetTexture = frame.pPresentTarget.get();
				graph.AddPass("ImGui", RGQueue::Graphics,
					[&](RGBuilder& builder)
					{
						builder.WriteRenderTarget(target);
						for (const RHI::Ref<RHI::Texture>& pTexture : pImGui->textures)
						{
							if (pTexture.get() != pTargetTexture)
								builder.Read(pTexture);
							else
								RS_LOG_WARNING_ONCE_IF(true, "ImGui shows '{}', the texture it is drawn on. It is not drawn.", pTexture->GetName());
						}
					},
					[pImGui, target](RGContext& ctx) { ImGuiRenderer::Get()->RenderFrame(*pImGui, ctx.Get(target), ctx.GetCommandContext()); });
			}
			{
				std::lock_guard<std::mutex> lock(m_ScreenshotMutex);
				screenshot.swap(m_ScreenshotRequest);
			}
			if (screenshot && frame.pPresentTarget->GetDesc().format != Format::RGBA8_UNORM)
			{
				screenshot->done("The presented texture is not RGBA8.", 0, 0);
				screenshot.reset();
			}
			if (screenshot)
			{
				screenshot->width = frame.pPresentTarget->GetDesc().width;
				screenshot->height = frame.pPresentTarget->GetDesc().height;
				const uint64 rowPitch = ((uint64)screenshot->width * 4 + 255) & ~(uint64)255;
				screenshot->pBuffer = pDevice->CreateBuffer(RHI::BufferDesc::ReadbackBuffer("Screenshot", rowPitch * screenshot->height));
				graph.AddPass("Screenshot", RGQueue::Graphics,
					[&](RGBuilder& builder)
					{
						builder.Read(target, RHI::ResourceState::CopySource);
						builder.Write(screenshot->pBuffer, RHI::ResourceState::CopyDest);
						builder.SideEffect();
					},
					[target, pBuffer = screenshot->pBuffer](RGContext& ctx) { ctx->ReadbackTexture(*pBuffer, ctx.Get(target)); });
			}
			graph.AddPass("Present", RGQueue::Graphics,
				[&](RGBuilder& builder)
				{
					builder.Read(target, RHI::ResourceState::PixelShaderResource);
					builder.SideEffect();
				},
				{});
		}

		std::unique_ptr<RHI::CommandContext> pContext = graph.Execute(m_ResourcePool, "Frame", frame.graphSettings);
		if (m_GraphDumpRequested.exchange(false))
		{
			nlohmann::json json = graph.ToJson();
			std::lock_guard<std::mutex> lock(m_GraphDumpMutex);
			m_LastGraph = std::move(json);
			m_LastGraphFrame = frame.frameIndex;
		}

		if (frame.pPresentTarget && pSwapChain)
			pSwapChain->Present(*frame.pPresentTarget, pContext.get()); // Finishes the context.
		else
			pContext->Finish();
		pContext.reset();
		// The frame's work is submitted: the next frame runs after it on the same queue, so it may reuse the resources.
		m_ResourcePool.ReleaseAll();

#if RS_PROFILER_ENABLED
		Profiler::EndGpuFrame();
#endif
		if (m_Desc.pRenderDoc)
			m_Desc.pRenderDoc->EndFrameCapture();

		// Present submits its own work, so the frame's fence comes from an empty context submitted after it.
		std::unique_ptr<RHI::CommandContext> pEnd = pDevice->BeginCommandContext("Frame End");
		m_FrameFences.push_back(pEnd->Finish());
		if (screenshot)
		{
			pDevice->WaitForFence(m_FrameFences.back());
			WriteScreenshot(*screenshot);
		}
	}
}
