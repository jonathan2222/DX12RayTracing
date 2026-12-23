#include "PreCompiled.h"
#include "Core/Process.h"

#include <chrono>
#include <filesystem>

namespace RS::Process
{
	namespace
	{
		struct Handle
		{
			HANDLE value = nullptr;

			Handle() = default;
			Handle(const Handle&) = delete;
			Handle& operator=(const Handle&) = delete;
			~Handle() { Close(); }
			void Close()
			{
				if (value)
					CloseHandle(value);
				value = nullptr;
			}
		};

		void SetError(std::string* pError, const std::string& message)
		{
			if (pError)
				*pError = message;
		}

		std::string Quote(const std::string& argument)
		{
			if (!argument.empty() && argument.find_first_of(" \t\"") == std::string::npos)
				return argument;
			std::string result = "\"";
			size_t backslashes = 0;
			for (const char c : argument)
			{
				if (c == '\\')
				{
					++backslashes;
					continue;
				}
				// Backslashes are only special in front of a quote.
				result.append(c == '"' ? backslashes * 2 + 1 : backslashes, '\\');
				backslashes = 0;
				result += c;
			}
			result.append(backslashes * 2, '\\');
			return result + "\"";
		}

		// Tools write UTF-8, or what a console uses.
		std::string ToUtf8(const std::string& line)
		{
			if (line.empty() || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, line.data(), (int)line.size(), nullptr, 0) > 0)
				return line;
			std::wstring wide((size_t)MultiByteToWideChar(CP_OEMCP, 0, line.data(), (int)line.size(), nullptr, 0), L'\0');
			MultiByteToWideChar(CP_OEMCP, 0, line.data(), (int)line.size(), wide.data(), (int)wide.size());
			return Utils::ToString(wide);
		}

		bool Create(const Desc& desc, STARTUPINFOEXW& startup, DWORD flags, PROCESS_INFORMATION& outInfo, std::string* pError)
		{
			std::error_code ec;
			std::wstring program = std::filesystem::path(desc.program).make_preferred().wstring();
			std::wstring commandLine = Utils::ToWString(MakeCommandLine(desc));
			const std::wstring folder = std::filesystem::path(desc.workingFolder).make_preferred().wstring();
			if (CreateProcessW(program.c_str(), commandLine.data(), nullptr, nullptr, startup.StartupInfo.hStdOutput != nullptr, flags, nullptr,
				folder.empty() ? nullptr : folder.c_str(), &startup.StartupInfo, &outInfo))
				return true;
			const DWORD code = GetLastError();
			SetError(pError, "Could not start '" + desc.program + "'" + (std::filesystem::exists(program, ec) ?
				" (Windows error " + std::to_string(code) + ")." : ": it does not exist."));
			return false;
		}
	}

	std::string MakeCommandLine(const Desc& desc)
	{
		std::string result = Quote(desc.program);
		for (const std::string& argument : desc.arguments)
			result += " " + Quote(argument);
		return result;
	}

	std::optional<int> Run(const Desc& desc, const std::function<void(const std::string& line)>& onLine, const std::function<bool()>& isCancelled,
		std::string* pError)
	{
		Handle readEnd, writeEnd, job, process, thread, input;
		SECURITY_ATTRIBUTES inherit = { sizeof(inherit), nullptr, TRUE };
		if (!CreatePipe(&readEnd.value, &writeEnd.value, &inherit, 1 << 16))
		{
			SetError(pError, "Could not create a pipe.");
			return std::nullopt;
		}
		SetHandleInformation(readEnd.value, HANDLE_FLAG_INHERIT, 0);
		input.value = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr);

		// Everything the program starts belongs to the job, and ends with it.
		job.value = CreateJobObjectW(nullptr, nullptr);
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
		limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits));

		// It inherits these two handles only, and not for example those of the sockets of this program.
		STARTUPINFOEXW startup = {};
		startup.StartupInfo.cb = sizeof(startup);
		startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
		startup.StartupInfo.hStdInput = input.value;
		startup.StartupInfo.hStdOutput = writeEnd.value;
		startup.StartupInfo.hStdError = writeEnd.value;
		HANDLE inherited[] = { input.value, writeEnd.value };
		SIZE_T attributeSize = 0;
		InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeSize);
		std::vector<uint8> attributes(attributeSize);
		startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
		InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &attributeSize);
		UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, sizeof(inherited), nullptr, nullptr);

		PROCESS_INFORMATION info = {};
		const bool isStarted = Create(desc, startup, CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, info, pError);
		DeleteProcThreadAttributeList(startup.lpAttributeList);
		if (!isStarted)
			return std::nullopt;
		process.value = info.hProcess;
		thread.value = info.hThread;
		AssignProcessToJobObject(job.value, info.hProcess);
		ResumeThread(info.hThread);
		writeEnd.Close();

		std::string pending;
		const auto read = [&]()
			{
				bool hasRead = false;
				DWORD available = 0;
				while (PeekNamedPipe(readEnd.value, nullptr, 0, nullptr, &available, nullptr) && available > 0)
				{
					const size_t size = pending.size();
					pending.resize(size + available);
					DWORD count = 0;
					ReadFile(readEnd.value, pending.data() + size, available, &count, nullptr);
					pending.resize(size + count);
					hasRead = true;
				}
				size_t begin = 0;
				for (size_t end = pending.find('\n'); end != std::string::npos; begin = end + 1, end = pending.find('\n', begin))
				{
					std::string line = pending.substr(begin, end - begin);
					if (line.ends_with('\r'))
						line.pop_back();
					if (onLine)
						onLine(ToUtf8(line));
				}
				pending.erase(0, begin);
				return hasRead;
			};

		const auto start = std::chrono::steady_clock::now();
		while (WaitForSingleObject(process.value, read() ? 0 : 20) == WAIT_TIMEOUT)
		{
			const float seconds = std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count();
			const bool isTooLong = desc.timeout > 0.f && seconds > desc.timeout;
			if (isTooLong || (isCancelled && isCancelled()))
			{
				TerminateJobObject(job.value, 1);
				WaitForSingleObject(process.value, 5000);
				read();
				SetError(pError, isTooLong ? "'" + desc.program + "' did not finish in " + std::to_string((int)desc.timeout) + " seconds." : "Cancelled.");
				return std::nullopt;
			}
		}
		read();
		if (!pending.empty() && onLine)
			onLine(ToUtf8(pending));
		DWORD exitCode = 0;
		GetExitCodeProcess(process.value, &exitCode);
		return (int)exitCode;
	}

	bool Start(const Desc& desc, std::string* pError)
	{
		STARTUPINFOEXW startup = {};
		startup.StartupInfo.cb = sizeof(startup.StartupInfo);
		PROCESS_INFORMATION info = {};
		if (!Create(desc, startup, CREATE_NEW_CONSOLE, info, pError))
			return false;
		CloseHandle(info.hThread);
		CloseHandle(info.hProcess);
		return true;
	}
}
