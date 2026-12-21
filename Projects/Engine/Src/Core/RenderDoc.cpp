#include "PreCompiled.h"
#include "RenderDoc.h"

#include "Core/Console.h"
#include "Core/CorePlatform.h"
#include "Core/LaunchArguments.h"
#include "Core/Display.h"
#include "Core/Input.h"
#include "Graphics/RHI/RHIDevice.h"

#include <filesystem>
#include <charconv>

using namespace RS;

void RenderDoc::Init()
{
    RegisterCommands();

    m_OpenUIAfterCapture = !LaunchArguments::Contains(LaunchParams::renderDocNoUI);
    if (LaunchArguments::Contains(LaunchParams::renderDocCaptureFrame))
    {
        std::vector<std::string> args = LaunchArguments::GetArgs(LaunchParams::renderDocCaptureFrame);
        uint32 frame = 0;
        if (!args.empty())
            std::from_chars(args[0].data(), args[0].data() + args[0].size(), frame);
        if (frame == 0)
            RS_LOG_ERROR("[RenderDoc] -renderDocCaptureFrame needs a frame number > 0, for example: -renderDocCaptureFrame 10");
        else
            m_AutoCaptureFrame = frame;
    }

    if (!FetchAPI())
    {
        if (m_AutoCaptureFrame != 0)
            RS_LOG_ERROR("[RenderDoc] A capture of frame {} was requested, but RenderDoc is not loaded. Launch with -injectRenderDoc or from RenderDoc.", m_AutoCaptureFrame);
        return;
    }

    m_pRenderDocAPI->MaskOverlayBits(RENDERDOC_OverlayBits::eRENDERDOC_Overlay_None, 0);
    m_pRenderDocAPI->SetCaptureOptionU32(eRENDERDOC_Option_APIValidation, 0);
    m_pRenderDocAPI->SetCaptureOptionU32(eRENDERDOC_Option_CaptureCallstacks, 0);
    m_pRenderDocAPI->SetCaptureOptionU32(eRENDERDOC_Option_RefAllResources, 0);

    // Write captures next to the application, such that they are easy to find (and to give to the RenderDoc MCP server).
    std::error_code error;
    std::filesystem::path captureFolder = std::filesystem::current_path() / "Captures";
    std::filesystem::create_directories(captureFolder, error);
    if (error)
        RS_LOG_WARNING("[RenderDoc] Could not create the capture folder '{}': {}", captureFolder.string(), error.message());
    const std::string pathTemplate = (captureFolder / "Capture").string();
    m_pRenderDocAPI->SetCaptureFilePathTemplate(pathTemplate.c_str());

    int major = 0, minor = 0, patch = 0;
    m_pRenderDocAPI->GetAPIVersion(&major, &minor, &patch);
    RS_LOG_INFO("[RenderDoc] Loaded API {}.{}.{}. Captures are written to '{}'. Press F10 or use the console command RenderDoc.Capture to capture a frame.",
        major, minor, patch, captureFolder.string());
}

bool RenderDoc::FetchAPI()
{
    if (m_pRenderDocAPI)
        return true;

    HMODULE mod = GetModuleHandleA("renderdoc.dll"); // Already injected (started from RenderDoc).
    if (mod == nullptr && LaunchArguments::Contains(LaunchParams::injectRenderDoc))
    {
        // RenderDoc's installer writes the install folder to the registry. Fall back to the default folder.
        std::string renderDocPath = "C:\\Program Files\\RenderDoc\\renderdoc.dll";
        char installPath[MAX_PATH] = {};
        DWORD size = sizeof(installPath);
        if (RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Classes\\RenderDoc.RDCCapture.1\\DefaultIcon", nullptr, RRF_RT_REG_SZ, nullptr, installPath, &size) == ERROR_SUCCESS)
        {
            std::filesystem::path iconPath = installPath; // "<folder>\qrenderdoc.exe" or "<folder>\qrenderdoc.exe,0"
            std::string iconStr = iconPath.string();
            if (size_t comma = iconStr.find(','); comma != std::string::npos)
                iconStr = iconStr.substr(0, comma);
            std::filesystem::path dllPath = std::filesystem::path(iconStr).parent_path() / "renderdoc.dll";
            if (std::filesystem::exists(dllPath))
                renderDocPath = dllPath.string();
        }

        mod = LoadLibraryA(renderDocPath.c_str());
        if (mod == nullptr)
        {
            RS_LOG_WARNING("[RenderDoc] Could not load '{}': {}", renderDocPath, CorePlatform::GetLastErrorString());
            return false;
        }
        RS_LOG_INFO("[RenderDoc] Injected '{}'.", renderDocPath);
    }

    if (mod == nullptr)
    {
        RS_LOG_DEBUG("[RenderDoc] Not loaded. Launch with -injectRenderDoc or start the application from RenderDoc to enable GPU captures.");
        return false;
    }

    pRENDERDOC_GetAPI RENDERDOC_GetAPI = (pRENDERDOC_GetAPI)GetProcAddress(mod, "RENDERDOC_GetAPI");
    if (RENDERDOC_GetAPI == nullptr)
    {
        RS_LOG_WARNING("[RenderDoc] Could not find the RENDERDOC_GetAPI function!");
        return false;
    }

    int ret = RENDERDOC_GetAPI(eRENDERDOC_API_Version_1_1_2, (void**)&m_pRenderDocAPI);
    if (ret != 1)
    {
        RS_LOG_WARNING("[RenderDoc] Could not load the RenderDoc 1.1.2 API!");
        m_pRenderDocAPI = nullptr;
        return false;
    }
    return true;
}

void* RenderDoc::GetDevicePointer() const
{
    RHI::Device* pDevice = RHI::GetDevice();
    return pDevice ? pDevice->GetNativeDevice() : nullptr;
}

void RenderDoc::TakeCapture()
{
    TakeMultiFrameCapture(1);
}

void RenderDoc::TakeMultiFrameCapture(uint32 numFrames)
{
    if (!m_pRenderDocAPI)
    {
        RS_LOG_WARNING("[RenderDoc] Cannot capture: RenderDoc is not loaded. Launch with -injectRenderDoc or start the application from RenderDoc.");
        return;
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (m_CaptureFrame != 0)
    {
        RS_LOG_WARNING("[RenderDoc] A capture is already in progress.");
        return;
    }

    m_MaxCaptureFrames = std::max(1u, numFrames);
    m_CaptureFrame = m_FrameCounter + 1; // Start at the next frame.
    RS_LOG_INFO("[RenderDoc] Capturing {} frame(s) starting at frame {}.", m_MaxCaptureFrames, m_CaptureFrame);
}

void RS::RenderDoc::Update()
{
    if (m_pRenderDocAPI && Input::Get()->IsKeyClicked(Key::F10))
        TakeCapture();
}

void RS::RenderDoc::StartFrameCapture()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_FrameCounter++;

    if (!m_pRenderDocAPI)
        return;

    if (m_AutoCaptureFrame != 0 && m_FrameCounter == m_AutoCaptureFrame)
    {
        m_MaxCaptureFrames = 1;
        m_CaptureFrame = m_FrameCounter;
    }

    if (m_CaptureFrame == 0 || m_FrameCounter < m_CaptureFrame)
        return;

    void* pDevice = GetDevicePointer();
    if (!pDevice)
    {
        RS_LOG_ERROR("[RenderDoc] Cannot capture without a graphics device.");
        m_CaptureFrame = 0;
        return;
    }

    if (m_FrameCounter == m_CaptureFrame)
    {
        m_pRenderDocAPI->StartFrameCapture(pDevice, Display::Get()->GetHWND());
        m_IsCapturing = true;
    }
}

void RS::RenderDoc::EndFrameCapture()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_pRenderDocAPI || !m_IsCapturing)
        return;

    const uint32 framesCaptured = m_FrameCounter - m_CaptureFrame + 1;
    if (framesCaptured < m_MaxCaptureFrames)
        return;

    m_IsCapturing = false;
    m_CaptureFrame = 0;

    uint32 result = m_pRenderDocAPI->EndFrameCapture(GetDevicePointer(), Display::Get()->GetHWND());
    if (result != 1)
    {
        RS_LOG_ERROR("[RenderDoc] The capture failed.");
        return;
    }

    const uint32 numCaptures = m_pRenderDocAPI->GetNumCaptures();
    char filePath[1024] = {};
    uint32 pathLength = sizeof(filePath);
    if (numCaptures == 0 || m_pRenderDocAPI->GetCapture(numCaptures - 1, filePath, &pathLength, nullptr) != 1)
    {
        RS_LOG_ERROR("[RenderDoc] The capture succeeded but its file path could not be read.");
        return;
    }
    m_LastCapturePath = filePath;
    RS_LOG_INFO("[RenderDoc] Saved capture: {}", m_LastCapturePath);

    if (!m_OpenUIAfterCapture)
        return;

    if (m_pRenderDocAPI->IsTargetControlConnected())
        m_pRenderDocAPI->ShowReplayUI();
    else
        m_pRenderDocAPI->LaunchReplayUI(1, m_LastCapturePath.c_str());
}

void RenderDoc::RegisterCommands()
{
    Console::Get()->AddFunction("RenderDoc.Capture", [this](Console::FuncArgs args)->bool
        {
            if (!RS::Console::ValidateFuncArgs(args, { {Console::FuncArg::TypeFlag::Int} }, Console::ValidateFuncArgsFlag::TypeMatchOnly))
                return false;

            bool specifiesNumberOfFrames = !args.empty();
            if (specifiesNumberOfFrames)
                TakeMultiFrameCapture((uint32)args[0].value);
            else
                TakeCapture();
            return true;
        },
        Console::Flag::NONE, "Take a render doc capture.\nUse -n <num frames> to capture n frames."
    );
    Console::Get()->SetArgSuggestions("RenderDoc.Capture", { "-n" });

    Console::Get()->AddFunction("RenderDoc.GetAPIVersion", [this](Console::FuncArgs)->bool
        {
            if (!FetchAPI())
                return false;

            int major = 0;
            int minor = 0;
            int patch = 0;
            m_pRenderDocAPI->GetAPIVersion(&major, &minor, &patch);
            Console::Get()->Print("{}.{}.{}", major, minor, patch);
            return true;
        },
        Console::Flag::NONE, "Returns the RenderDoc API version."
    );

    Console::Get()->AddFunction("RenderDoc.GetFilePathTemplate", [this](Console::FuncArgs)->bool
        {
            if (!FetchAPI())
                return false;

            const char* filePath = m_pRenderDocAPI->GetCaptureFilePathTemplate();
            Console::Get()->Print(filePath);
            return true;
        },
        Console::Flag::NONE, "Returns the RenderDoc capture file path template."
    );

    Console::Get()->AddFunction("RenderDoc.ShowReplayUI", [this](Console::FuncArgs)->bool
        {
            if (!FetchAPI())
                return false;

            m_pRenderDocAPI->ShowReplayUI();
            return true;
        },
        Console::Flag::NONE, "Raise the RenderDocUI window to the top."
    );

    Console::Get()->AddFunction("RenderDoc.GetNumCaptures", [this](Console::FuncArgs)->bool
        {
            if (!FetchAPI())
                return false;

            uint32 numCaptures = m_pRenderDocAPI->GetNumCaptures();
            Console::Get()->Print("{}", numCaptures);
            return true;
        },
        Console::Flag::NONE, "Returns the number of captures."
    );

    Console::Get()->AddFunction("RenderDoc.GetCapture", [this](Console::FuncArgs args)->bool
        {
            if (!FetchAPI())
                return false;

            if (!RS::Console::ValidateFuncArgs(args, { {"-i"} }, false))
                return false;

            bool hasIndex = args.Get("-i").has_value();
            uint32 index = !hasIndex ? 0 : args.Get("-i").value().types.ui32;

            char filePath[1024] = {};
            uint32 pathLength = sizeof(filePath);
            uint32 code = m_pRenderDocAPI->GetCapture(index, filePath, &pathLength, nullptr);
            if (code == 1)
                Console::Get()->Print(filePath);
            else
                Console::Get()->Print("Invalid capture index!");
            return true;
        },
        Console::Flag::NONE, "Get file path for a RenderDoc capture.\nUse -i <index> to get a specific capture, else takes index 0."
    );
    Console::Get()->SetArgSuggestions("RenderDoc.GetCapture", { "-i" });
}
