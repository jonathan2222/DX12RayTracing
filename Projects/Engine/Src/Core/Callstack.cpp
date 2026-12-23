#include "Callstack.h"

#pragma warning( push )
#pragma warning( disable : 4091 ) // 'typedef ': ignored on left of '' when no variable is declared.
#include <DbgHelp.h>
#pragma warning( pop )

#include <algorithm>
#include <filesystem>
#include <format>
#include <mutex>

using namespace RS;

namespace
{
	constexpr DWORD MAX_FRAMES = 64;
	constexpr DWORD MAX_NAME_LENGTH = 1024;

	std::mutex s_SymbolMutex; // DbgHelp is single threaded.

	struct Frame
	{
		std::string function;	// Empty if unknown.
		std::string text;
	};

	// The DbgHelp session, or null if it could not be started. Needs s_SymbolMutex.
	HANDLE GetSymbolSession()
	{
		static const HANDLE s_Session = []() -> HANDLE
			{
				// A handle of our own identifies the session, so it does not clash with other DbgHelp users in the process.
				HANDLE process = nullptr;
				if (!DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(), &process, 0, FALSE, DUPLICATE_SAME_ACCESS))
					return nullptr;

				SymSetOptions(SymGetOptions() | SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS);

				// Only search next to the executable (and the .pdb path stored in each module). The default path includes
				// _NT_SYMBOL_PATH, which could make an error wait for a symbol server.
				wchar_t modulePath[MAX_PATH] = {};
				GetModuleFileNameW(nullptr, modulePath, MAX_PATH);
				const std::wstring searchPath = std::filesystem::path(modulePath).parent_path().wstring();
				if (!SymInitializeW(process, searchPath.c_str(), TRUE))
				{
					CloseHandle(process);
					return nullptr;
				}
				return process;
			}();
		return s_Session;
	}

	std::string GetModuleName(DWORD64 address)
	{
		HMODULE module = nullptr;
		wchar_t path[MAX_PATH] = {};
		if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)address, &module)
			|| !GetModuleFileNameW(module, path, MAX_PATH))
			return "<unknown module>";
		return std::format("{}+0x{:x}", std::filesystem::path(path).filename().string(), address - (DWORD64)module);
	}

	Frame MakeFrame(DWORD64 address, const SYMBOL_INFO* pSymbol, const IMAGEHLP_LINE64* pLine)
	{
		Frame frame;
		if (pSymbol)
			frame.function = pSymbol->Name;
		const std::string function = pSymbol ? frame.function : "<unknown function>";
		if (pLine)
			frame.text = std::format("    {}({}): {}", pLine->FileName, pLine->LineNumber, function);
		else
			frame.text = std::format("    {}!{}", GetModuleName(address), function);
		return frame;
	}

	// Adds the functions inlined at 'address', then the function that holds it.
	void ResolveAddress(HANDLE session, DWORD64 address, std::vector<Frame>& frames)
	{
		alignas(SYMBOL_INFO) char symbolBuffer[sizeof(SYMBOL_INFO) + MAX_NAME_LENGTH] = {};
		SYMBOL_INFO* pSymbol = reinterpret_cast<SYMBOL_INFO*>(symbolBuffer);
		pSymbol->SizeOfStruct = sizeof(SYMBOL_INFO);
		pSymbol->MaxNameLen = MAX_NAME_LENGTH;
		IMAGEHLP_LINE64 line = {};
		line.SizeOfStruct = sizeof(line);
		DWORD64 symbolOffset = 0;
		DWORD lineOffset = 0;

		const DWORD inlineCount = SymAddrIncludeInlineTrace(session, address);
		DWORD inlineContext = 0;
		DWORD inlineIndex = 0;
		if (inlineCount > 0 && SymQueryInlineTrace(session, address, 0, address, address, &inlineContext, &inlineIndex))
		{
			for (DWORD i = 0; i < inlineCount; i++, inlineContext++)
			{
				const bool hasSymbol = SymFromInlineContext(session, address, inlineContext, &symbolOffset, pSymbol);
				const bool hasLine = SymGetLineFromInlineContext(session, address, inlineContext, 0, &lineOffset, &line);
				if (hasSymbol)
					frames.push_back(MakeFrame(address, pSymbol, hasLine ? &line : nullptr));
			}
		}

		const bool hasSymbol = SymFromAddr(session, address, &symbolOffset, pSymbol);
		const bool hasLine = SymGetLineFromAddr64(session, address, &lineOffset, &line);
		frames.push_back(MakeFrame(address, hasSymbol ? pSymbol : nullptr, hasLine ? &line : nullptr));
	}
}

Callstack Callstack::Capture()
{
	void* frames[MAX_FRAMES];
	const USHORT count = CaptureStackBackTrace(0, MAX_FRAMES, frames, nullptr);
	Callstack callstack;
	callstack.m_Frames.assign(frames, frames + count);
	return callstack;
}

uint64_t Callstack::GetHash() const
{
	uint64_t hash = 14695981039346656037ull; // FNV-1a, one address at a time.
	for (void* pFrame : m_Frames)
		hash = (hash ^ (uint64_t)pFrame) * 1099511628211ull;
	return hash;
}

std::string Callstack::ToString(std::initializer_list<std::string_view> skipPrefixes) const
{
	std::vector<Frame> frames;
	{
		std::lock_guard<std::mutex> lock(s_SymbolMutex);
		const HANDLE session = GetSymbolSession();
		if (session)
			SymRefreshModuleList(session); // DLLs may have been loaded since the last call.
		for (void* pFrame : m_Frames)
		{
			// The return address can belong to the line after the call, so look up the byte before it.
			const DWORD64 address = (DWORD64)pFrame - 1;
			if (session)
				ResolveAddress(session, address, frames);
			else
				frames.push_back(MakeFrame(address, nullptr, nullptr));
		}
	}

	const auto isSkipped = [&](const Frame& frame)
		{
			return std::any_of(skipPrefixes.begin(), skipPrefixes.end(), [&](std::string_view prefix) { return frame.function.starts_with(prefix); });
		};
	const auto first = std::find_if_not(frames.begin(), frames.end(), isSkipped);

	std::string text;
	for (auto it = first; it != frames.end(); ++it)
	{
		if (!text.empty())
			text += '\n';
		text += it->text;
	}
	return text;
}
