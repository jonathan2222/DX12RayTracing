#pragma once

#include "Graphics/RHI/RHI.h"
#include "Render/ImGuiRenderer.h"
#include "Render/MeshRegistry.h"
#include "Render/RenderGraph.h"
#include "Render/FontCache.h"
#include "Render/TextureCache.h"

#include <atomic>

#include <condition_variable>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>

namespace RS
{
	class RenderDoc;

	/*
		Owns the render thread. The game thread never records GPU commands: during its frame it describes the GPU work,
		and at the end of the frame the description (FrameData) is handed to the render thread, which records, submits
		and presents it while the game thread runs the next frame.

		During a frame, on the game thread, passes are added to the frame's render graph (see RenderGraph.h):

			Renderer* pRenderer = Renderer::Get();
			RenderGraph& graph = pRenderer->GetGraph();
			RGTexture target = graph.Import(m_pColorTarget);
			graph.AddPass("Sandbox", RGQueue::Graphics,
				[&](RGBuilder& b) { b.WriteRenderTarget(target); },
				[target, viewProjection](RGContext& ctx)
				{
					ctx->SetRenderTarget(&ctx.Get(target));
					...
				});
			pRenderer->Present(m_pColorTarget);		// Shown this frame. ImGui is drawn on top of it first.

		A pass runs later, on the render thread, while the game thread already changes its state for the next frame. So
		a pass must capture what it reads by value: resources as Ref<> or graph handles, and values as copies. Never
		capture 'this' or references to game state.

		AddPass(name, function) adds a custom pass (RenderGraph::AddCustomPass): it records with automatic state
		tracking and declares nothing. For code that is not ported to the graph.

		Enqueue(command) runs a function on the render thread before the passes of the frame being built, for work
		that must not race with recording: swap chain resizes, RenderDoc captures, ...

		The game thread may be one frame ahead: SubmitFrame waits until the render thread finished the previous frame.
		With -singleThreadedRender the frame is rendered inside SubmitFrame on the game thread, for debugging.

		The render thread also calls Device::BeginFrame, brackets RenderDoc captures, and drives the profiler's GPU
		frames. EngineLoop calls Init, SubmitFrame, Flush and Release; applications only add passes and present.
	*/
	struct RendererDesc
	{
		bool singleThreaded = false;	// Render on the calling thread inside SubmitFrame (-singleThreadedRender).
		uint32 framesInFlight = 2;		// GPU frames that may be queued before the render thread waits for the GPU.
		RenderDoc* pRenderDoc = nullptr;// Frame captures are started and ended around each rendered frame.
		MeshRegistryDesc meshes;		// Capacity of the shared geometry buffers.
	};

	class Renderer
	{
	public:
		using PassFunction = std::function<void(RHI::CommandContext&)>;
		using Command = std::function<void()>;

		static Renderer* Get();

		// After the RHI device is created. Starts the render thread unless desc.singleThreaded.
		void Init(const RendererDesc& desc = {});
		// Renders what was submitted, stops the render thread and waits for the GPU.
		void Release();
		bool IsInitialized() const { return m_IsInitialized; }
		bool IsSingleThreaded() const { return m_Desc.singleThreaded; }
		// True on the thread that records the frames (the calling thread in single threaded mode).
		bool IsRenderThread() const;

		// ------------------------------------------ Game thread, during a frame ------------------------------------------
		// The render graph of the frame being built. Game thread only. It starts with the "Mesh Uploads" pass when
		// meshes are waiting to be uploaded.
		RenderGraph& GetGraph();
		// The meshes in the shared geometry buffers (see MeshRegistry.h). Game thread only.
		MeshRegistry& GetMeshes() { return m_Meshes; }
		// Textures by file name or registered name (see TextureCache.h). Game thread only.
		TextureCache& GetTextures() { return m_Textures; }
		// The letters of text (see FontCache.h). Game thread only. Also works before Init, for measuring text.
		FontCache& GetFonts() { return m_Fonts; }
		// Adds a custom pass to the graph: 'execute' records with automatic state tracking on the render thread.
		void AddPass(const std::string& name, PassFunction execute);
		// The texture shown this frame (needs TextureUsage::ShaderResource and RenderTarget, for ImGui). The ImGui of
		// the frame is drawn on top of it, then it is presented, scaled to the window. Without it nothing is presented.
		void Present(const RHI::Ref<RHI::Texture>& pTarget);
		// Runs 'command' on the render thread before the passes of the frame being built. Any thread may call it.
		void Enqueue(Command command);

		// ------------------------------------------------- Engine loop -------------------------------------------------
		// Ends the frame on the game thread: builds the ImGui draw data and hands the frame to the render thread. Waits
		// while the render thread is still busy with the previous frame. ImGui windows run before the frame is handed over,
		// so passes they add to GetGraph() are part of this frame.
		void SubmitFrame();
		// Waits until every submitted frame was rendered, and the GPU is idle. Run Release-time code after this.
		void Flush();

		// Frames handed to the render thread, and frames it finished recording and submitting.
		uint64 GetSubmittedFrameCount() const { return m_SubmittedFrames; }
		uint64 GetRenderedFrameCount() const;

		// The next rendered frame stores its graph as JSON (RenderGraph::ToJson). GetLastGraph returns it, with the
		// frame index it was rendered in (0 = none yet). Used by the renderer.graph remote command.
		void RequestGraphDump() { m_GraphDumpRequested = true; }
		uint64 GetLastGraph(nlohmann::json& out) const;

		// Writes the next presented frame to a PNG file, with the ImGui on it. 'done' gets an error, or an empty text and
		// the size. It is called on the render thread. Used by the renderer.screenshot remote command.
		using ScreenshotDone = std::function<void(const std::string& error, uint32 width, uint32 height)>;
		void RequestScreenshot(const std::filesystem::path& path, ScreenshotDone done);

		// How the frame graphs run (game thread; used from the next submitted frame). Also the console variables
		// r.asyncCompute and r.copyQueue: with one off, those passes run on the graphics queue.
		const RGSettings& GetGraphSettings() const { return m_GraphSettings; }
		void SetGraphSettings(const RGSettings& settings) { m_GraphSettings = settings; }

	private:
		struct FrameData
		{
			uint64 frameIndex = 0;			// Counts submitted frames, from 1.
			uint64 profilerFrameIndex = 0;	// The profiler frame the game thread was in.
			std::vector<Command> commands;
			std::unique_ptr<RenderGraph> pGraph = std::make_unique<RenderGraph>();
			RGSettings graphSettings;
			RHI::Ref<RHI::Texture> pPresentTarget;
			ImGuiRenderer::FrameData imgui;
		};

		void ThreadMain();
		void RenderFrame(FrameData& frame);
		void WaitForFramesInFlight();
		void Push(std::unique_ptr<FrameData> pFrame);
		void RegisterRemoteCommands();

	private:
		RendererDesc m_Desc;
		bool m_IsInitialized = false;

		// The frame the game thread is building. Enqueue may come from any thread, so it is guarded.
		std::mutex m_BuildMutex;
		std::unique_ptr<FrameData> m_pBuilding;
		uint64 m_SubmittedFrames = 0;

		// Hand-off to the render thread: at most one frame waits, and the game thread waits for 'busy' to clear.
		mutable std::mutex m_Mutex;
		std::condition_variable m_Condition;
		std::unique_ptr<FrameData> m_pPending;
		bool m_Busy = false;
		bool m_Quit = false;
		uint64 m_RenderedFrames = 0;

		std::thread m_Thread;
		std::thread::id m_RenderThreadId;

		// Render thread: the fence of each rendered frame, oldest first.
		std::deque<uint64> m_FrameFences;
		// Render thread: the transient resources of the graphs.
		RGResourcePool m_ResourcePool;
		MeshRegistry m_Meshes;			// Game thread (the upload pass runs on the render thread).
		TextureCache m_Textures;		// Game thread.
		FontCache m_Fonts;				// Game thread.
		RGSettings m_GraphSettings;		// Game thread. Copied into each FrameData.

		std::atomic<bool> m_GraphDumpRequested = false;
		mutable std::mutex m_GraphDumpMutex;
		nlohmann::json m_LastGraph;
		uint64 m_LastGraphFrame = 0;

		struct Screenshot
		{
			std::filesystem::path path;
			ScreenshotDone done;
			RHI::Ref<RHI::Buffer> pBuffer;
			uint32 width = 0;
			uint32 height = 0;
		};
		void WriteScreenshot(const Screenshot& screenshot);
		std::mutex m_ScreenshotMutex;
		std::optional<Screenshot> m_ScreenshotRequest;
	};
}
