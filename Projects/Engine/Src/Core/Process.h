#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace RS
{
	// Another program. All text is UTF-8.
	namespace Process
	{
		struct Desc
		{
			std::string					program;			// Its path.
			std::vector<std::string>	arguments;
			std::string					workingFolder;		// Empty: that of this program.
			float						timeout = 0.f;		// Seconds until it is stopped. 0: none.
		};

		// Runs it without a console window, and waits. 'onLine' gets each line it writes, on this thread. When 'isCancelled'
		// says so, it and everything it started are stopped. Returns its exit code. Nothing, with the reason, if it could not
		// be started or was stopped.
		std::optional<int> Run(const Desc& desc, const std::function<void(const std::string& line)>& onLine = nullptr,
			const std::function<bool()>& isCancelled = nullptr, std::string* pError = nullptr);

		// Starts it, and does not wait.
		bool Start(const Desc& desc, std::string* pError = nullptr);

		// The command line that CommandLineToArgvW takes apart into the same arguments.
		std::string MakeCommandLine(const Desc& desc);
	}
}
