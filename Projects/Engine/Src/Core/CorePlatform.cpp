#include "PreCompiled.h"
#include "CorePlatform.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_FAILURE_USERMSG
#include <stb_image.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include "GUI/LogNotifier.h"

#include <crtdbg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <thread>
#include "Profiler/Profiler.h"

namespace
{
	std::atomic<bool> s_ShowErrorDialogs = true;

	[[noreturn]] void EndAfterFailedCheck(const std::string& message)
	{
		// A check can fail while the first one is logged, for example when the heap is corrupt.
		static std::atomic<bool> s_IsEnding = false;
		if (s_IsEnding.exchange(true))
			_exit(3);
		RS::Logger::LogAssertFailure(__FILE__, __LINE__, "C++ runtime", nullptr, message);
		abort();
	}

#ifdef _DEBUG
	int __cdecl OnRuntimeReport(int type, wchar_t* pMessage, int*)
	{
		if (type == _CRT_WARN)
			return FALSE; // Such as memory leaks. They have no dialog.
		std::string message = RS::Utils::ToString(std::wstring(pMessage ? pMessage : L""));
		while (!message.empty() && (message.back() == '\n' || message.back() == '\r'))
			message.pop_back();
		EndAfterFailedCheck(message);
	}
#endif

	// The arguments are only known in Debug.
	void __cdecl OnInvalidParameter(const wchar_t* pExpression, const wchar_t* pFunction, const wchar_t*, unsigned int, uintptr_t)
	{
		std::string message = "Invalid parameter in a function of the C++ runtime";
		if (pFunction)
			message += ", " + RS::Utils::ToString(std::wstring(pFunction));
		if (pExpression)
			message += ": " + RS::Utils::ToString(std::wstring(pExpression));
		EndAfterFailedCheck(message);
	}
}

RS::CorePlatform::CorePlatform()
{
	m_sTemporaryDirectoryPath = CreateTemporaryPath();
}

std::shared_ptr<RS::CorePlatform> RS::CorePlatform::Get()
{
	static std::shared_ptr<CorePlatform> s_Platform = std::make_shared<CorePlatform>();
	return s_Platform;
}

std::string RS::CorePlatform::GetComputerNameStr() const
{
	const uint32 c_MaxStringSize = 256;

	uint32 stringSize = c_MaxStringSize;
	COMPUTER_NAME_FORMAT format = ComputerNameNetBIOS;
	WCHAR buffer[c_MaxStringSize] = {};
	bool res = GetComputerNameExW(format, buffer, (LPDWORD)&stringSize);
	RS_ASSERT(res, "Failed to get computer name!");

	return Utils::ToString(buffer);
}

std::string RS::CorePlatform::GetUserNameStr() const
{
	const uint32 c_MaxStringSize = 256;

	uint32 stringSize = c_MaxStringSize;
	WCHAR buffer[c_MaxStringSize] = {};
	bool res = GetUserNameW(buffer, (LPDWORD)&stringSize);
	RS_ASSERT(res, "Failed to get user name!");

	return Utils::ToString(buffer);
}

std::string RS::CorePlatform::GetConfigurationAsStr() const
{
#if defined(RS_CONFIG_DEBUG)
	return "Debug";
#elif defined(RS_CONFIG_RELEASE)
	return "Release";
#elif defined(RS_CONFIG_PRODUCTION)
	return "Production";
#else
	RS_ASSERT(false, "Unknown Configuration!");
	return "Unknown_Configuration";
#endif
}

void RS::CorePlatform::UseUtf8Paths()
{
	// The C runtime and std::filesystem follow it. Only for characters: numbers are written as before.
	if (!setlocale(LC_CTYPE, ".UTF-8"))
		RS_LOG_WARNING("UTF-8 paths are not supported. Files with letters outside of ASCII in their names cannot be used.");
}

std::vector<std::string> RS::CorePlatform::GetArguments()
{
	std::vector<std::string> arguments;
	int count = 0;
	if (LPWSTR* pArguments = CommandLineToArgvW(GetCommandLineW(), &count))
	{
		for (int i = 0; i < count; ++i)
			arguments.push_back(Utils::ToString(pArguments[i]));
		LocalFree(pArguments);
	}
	return arguments;
}

std::string RS::CorePlatform::GetExecutablePath()
{
	std::wstring path(32768, L'\0');
	path.resize(GetModuleFileNameW(nullptr, path.data(), (DWORD)path.size()));
	return Utils::ReplaceAll(Utils::ToString(path), "\\", "/");
}

std::string RS::CorePlatform::GetExecutableFolder()
{
	const std::string path = GetExecutablePath();
	return path.substr(0, path.find_last_of('/') + 1);
}

std::string RS::CorePlatform::GetLocalAppDataFolder()
{
	PWSTR pPath = nullptr;
	std::string folder;
	if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &pPath)))
		folder = Utils::ReplaceAll(Utils::ToString(pPath), "\\", "/") + "/";
	CoTaskMemFree(pPath);
	return folder;
}

void RS::CorePlatform::ShowInExplorer(const std::string& path)
{
	std::error_code ec;
	const std::wstring native = std::filesystem::absolute(path, ec).make_preferred().wstring();
	if (std::filesystem::is_directory(native, ec))
		ShellExecuteW(nullptr, L"explore", native.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
	else
		ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"/select,\"" + native + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
}

void RS::CorePlatform::ShowErrorBox(const std::string& title, const std::string& text)
{
	if (!s_ShowErrorDialogs)
		return;
	MessageBoxW(nullptr, Utils::ToWString(text).c_str(), Utils::ToWString(title).c_str(), MB_OK | MB_ICONERROR);
}

void RS::CorePlatform::DisableErrorDialogs()
{
	if (!s_ShowErrorDialogs.exchange(false))
		return;
	_set_error_mode(_OUT_TO_STDERR); // assert()
	_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
	_set_invalid_parameter_handler(OnInvalidParameter);
#ifdef _DEBUG
	_CrtSetReportHookW2(_CRT_RPTHOOK_INSTALL, OnRuntimeReport);
#endif
	// Those of Windows, for example after an access violation. The programs this one starts inherit it.
	SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
}

std::unique_ptr<RS::CorePlatform::Image> RS::CorePlatform::LoadImageData(const std::string& path, Format requestedFormat, ImageFlags flags, bool isInternalPath)
{
	RS_PROFILE_SCOPE_G("Assets", "Load Image", 0);
	std::string texturePath = Engine::GetDataFilePath(isInternalPath) + RS_TEXTURE_PATH + path;
	FormatInfo requestedFormatInfo = GetFormatInfo(requestedFormat);

	std::unique_ptr<RS::CorePlatform::Image> pImage = std::make_unique<RS::CorePlatform::Image>();
	int width, height, channelCount;
	const int requestedChannelCount = requestedFormatInfo.channelCount;
	pImage->pData = stbi_load(texturePath.c_str(), &width, &height, &channelCount, requestedChannelCount);
	if (pImage->pData == nullptr)
	{
		const std::string currentWorkingDirectory = RS::Engine::GetCurrentWorkingDirectory();
		LOG_ERROR("Could not load texture {} from current working directory {}! Reason: {}", texturePath, currentWorkingDirectory, stbi_failure_reason());
		return nullptr;
	}

	if (flags & ImageFlag::FLIP_Y)
	{
		size_t size = width * requestedChannelCount;
		for (int y = 0; y < height / 2; y++)
		{
			int top = y * width * requestedChannelCount;
			int bot = (height - y - 1) * width * requestedChannelCount;
			std::swap_ranges(pImage->pData + top, pImage->pData + top + size, pImage->pData + bot);
		}
	}

	pImage->format = GetFormat((uint32)requestedChannelCount, 8, requestedFormatInfo.formatType);
	pImage->width = (uint32)width;
	pImage->height = (uint32)height;

	return std::move(pImage);
}

RS::CorePlatform::Image::~Image()
{
	if (pData)
		stbi_image_free(pData);
	pData = nullptr;
	width = 0;
	height = 0;
	format = Format::UNKNOWN;
}

RS::CorePlatform::BinaryFile RS::CorePlatform::LoadBinaryFile(const std::string& path, uint32 offset)
{
	BinaryFile file;

	FILE* pFile = stbi__fopen(path.c_str(), "rb");
	if (!pFile)
	{
		LOG_ERROR("[LoadFileData] Cannot open file!");
		return file;
	}

	fseek(pFile, 0, SEEK_END);
	file.size = ftell(pFile);
	fseek(pFile, (long)offset, SEEK_SET);

	uint8* pContent = new uint8[file.size];
	fread(pContent, 1, file.size, pFile);

	fclose(pFile);

	file.pData = std::unique_ptr<uint8>(pContent);
	return file;
}

std::string RS::CorePlatform::GetLastErrorString()
{
	DWORD errorCode = GetLastError();
	
	LPTSTR errorText = NULL;
	FormatMessage(
	    FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_IGNORE_INSERTS,
	    NULL,
	    errorCode,
	    MAKELANGID(LANG_ENGLISH, SUBLANG_DEFAULT),
	    (LPTSTR)&errorText,  // output 
	    0, // minimum size for output buffer
	    NULL);
	if (errorText != NULL)
	{
	    std::string str = RS::Utils::ToString(std::wstring(errorText));
	    LOG_ERROR("Failed to start renderdoccmd process! {}", errorCode, str.c_str());
	    LocalFree(errorText);
	    errorText = NULL;
		return str;
	}
	return "?";
}

void RS::CorePlatform::SetCurrentThreadName(const std::string& name)
{
	std::wstring wname = Utils::ToWString(name);
	HRESULT hr = SetThreadDescription(GetCurrentThread(), wname.c_str());
	RS_ASSERT(SUCCEEDED(hr), "Failed to set name of current thread!");
}

void RS::CorePlatform::ThreadSleep(uint64 milliseconds)
{
	auto delay = std::chrono::duration<uint, std::milli>(milliseconds);
	std::this_thread::sleep_for(delay);
}

uint RS::CorePlatform::GetCoreCount(uint defaultCount)
{
	uint hardwareCount = (uint)std::thread::hardware_concurrency();
	return hardwareCount == 0u ? defaultCount : hardwareCount;
}

std::string RS::CorePlatform::CreateTemporaryPath()
{
	WCHAR documentsPath[MAX_PATH];
	HRESULT result = SHGetFolderPathW(NULL, CSIDL_PERSONAL, NULL, SHGFP_TYPE_CURRENT, documentsPath);
	if (result != S_OK)
	{
		std::string resultPath = "TemporaryData/";
		resultPath = Engine::GetTempFilePath() + resultPath;
		LOG_WARNING("Could not find OS Documents folder! Defaulting to {}", resultPath.c_str());
		return resultPath;
	}

	std::string resultPath = Utils::ToString(documentsPath);
	if (resultPath[resultPath.size() - 1] != '/')
		resultPath += "/";
	return Utils::ReplaceAll(resultPath, "\\", "/");
}

#include "Core/Display.h"
#include <commdlg.h> // GetOpenFileNameW, GetSaveFileNameW
#include <filesystem>
#pragma comment(lib, "comdlg32.lib")
namespace
{
	std::string RunFileDialog(bool save, const std::string& title, const std::string& filterName, const std::string& filterPattern,
		const std::string& initialFolder, const std::string& defaultFileName, const std::string& defaultExtension)
	{
		// The filter is "Name\0Pattern\0All files\0*.*\0\0".
		std::wstring filter = RS::Utils::ToWString(filterName + " (" + filterPattern + ")");
		filter.push_back(L'\0');
		filter += RS::Utils::ToWString(filterPattern);
		filter.push_back(L'\0');
		filter += L"All files (*.*)";
		filter.push_back(L'\0');
		filter += L"*.*";
		filter.push_back(L'\0');
		filter.push_back(L'\0');

		std::wstring folder;
		if (!initialFolder.empty())
		{
			std::error_code ec;
			std::filesystem::path absolute = std::filesystem::absolute(initialFolder, ec);
			if (!ec)
				folder = absolute.lexically_normal().make_preferred().wstring();
		}

		const std::wstring wideTitle = RS::Utils::ToWString(title);
		const std::wstring extension = RS::Utils::ToWString(defaultExtension);
		WCHAR fileName[MAX_PATH] = {};
		if (!defaultFileName.empty())
			wcsncpy_s(fileName, RS::Utils::ToWString(defaultFileName).c_str(), _TRUNCATE);

		OPENFILENAMEW ofn = {};
		ofn.lStructSize = sizeof(ofn);
		ofn.hwndOwner = RS::Display::Get() ? RS::Display::Get()->GetHWND() : nullptr;
		ofn.lpstrFilter = filter.c_str();
		ofn.nFilterIndex = 1;
		ofn.lpstrFile = fileName;
		ofn.nMaxFile = MAX_PATH;
		ofn.lpstrInitialDir = folder.empty() ? nullptr : folder.c_str();
		ofn.lpstrTitle = wideTitle.empty() ? nullptr : wideTitle.c_str();
		ofn.lpstrDefExt = extension.empty() ? nullptr : extension.c_str();
		// OFN_NOCHANGEDIR: asset paths are relative to the working directory, which must not move.
		ofn.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);

		const BOOL picked = save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn);
		if (!picked)
			return std::string();
		return RS::Utils::ReplaceAll(RS::Utils::ToString(fileName), "\\", "/");
	}
}

std::string RS::CorePlatform::OpenFileDialog(const std::string& title, const std::string& filterName, const std::string& filterPattern,
	const std::string& initialFolder)
{
	return RunFileDialog(false, title, filterName, filterPattern, initialFolder, "", "");
}

std::string RS::CorePlatform::SaveFileDialog(const std::string& title, const std::string& filterName, const std::string& filterPattern,
	const std::string& initialFolder, const std::string& defaultFileName, const std::string& defaultExtension)
{
	return RunFileDialog(true, title, filterName, filterPattern, initialFolder, defaultFileName, defaultExtension);
}
