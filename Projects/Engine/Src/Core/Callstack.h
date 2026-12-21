#pragma once

#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace RS
{
	/*
	* The functions the calling thread is inside. Capturing is cheap (microseconds); turning the addresses into names,
	* files and lines is slow the first time, since that loads the .pdb files.
	*/
	class Callstack
	{
	public:
		// Captures the calling thread's stack, innermost function first.
		static Callstack Capture();

		// The same call path gives the same hash during a run.
		uint64_t GetHash() const;

		// One line per function, innermost first: "    <file>(<line>): <function>" (double-click works in the Visual Studio
		// output window), or "    <module>+<offset>!<function>" without line information. Includes inlined functions.
		// The innermost functions whose names start with any of 'skipPrefixes' are left out. Thread safe. Does not log.
		std::string ToString(std::initializer_list<std::string_view> skipPrefixes = {}) const;

	private:
		std::vector<void*> m_Frames; // Return addresses.
	};
}
