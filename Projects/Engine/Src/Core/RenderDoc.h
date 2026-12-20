#pragma once

#include <renderdoc/renderdoc_app.h>

#include <mutex>

namespace RS
{
    /*
        In-application RenderDoc API, for GPU debugging.

        RenderDoc must be loaded before the graphics device is created:
          - Start the application from RenderDoc (or with the RenderDoc MCP server), or
          - Launch with -injectRenderDoc, which loads renderdoc.dll from the RenderDoc install folder.

        Captures:
          - Console: "RenderDoc.Capture" (optionally "-n <frames>").
          - Key F10 (F12/Print Screen are also handled by RenderDoc itself).
          - Launch with "-renderDocCaptureFrame <N>" to capture frame N automatically, add "-renderDocNoUI" to not open the UI.
        Captures are written to "<working directory>/Captures/".

        Threads: the capture is started and ended by the Renderer on the render thread; captures can be requested from
        any thread.
    */
    class RenderDoc
    {
    public:
        // Call before the graphics device is created.
        void Init();
        bool IsAvailable() const { return m_pRenderDocAPI != nullptr; }

        void TakeCapture();
        void TakeMultiFrameCapture(uint32 numFrames);

        // Game thread, once per frame: reads the capture key.
        void Update();

        // Call at the start and end of every rendered frame (the Renderer does).
        void StartFrameCapture();
        void EndFrameCapture();

        std::string GetLastCapturePath() const { std::lock_guard<std::mutex> lock(m_Mutex); return m_LastCapturePath; }

    private:
        bool FetchAPI();
        void RegisterCommands();
        void* GetDevicePointer() const;

        RENDERDOC_API_1_1_2* m_pRenderDocAPI = nullptr;

        mutable std::mutex m_Mutex; // The members below.

        uint32 m_FrameCounter = 0;
        uint32 m_CaptureFrame = 0;     // 0: no capture is requested.
        uint32 m_MaxCaptureFrames = 1;
        uint32 m_AutoCaptureFrame = 0; // From -renderDocCaptureFrame.
        bool m_IsCapturing = false;
        bool m_OpenUIAfterCapture = true;
        std::string m_LastCapturePath;
    };
}
