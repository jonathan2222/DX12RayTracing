#pragma once

#include "Core/Process.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace RS
{
	// Something long that runs programs, on a thread of its own, with a log that can be shown meanwhile.
	class BuildJob
	{
	public:
		enum class State { None, Running, Succeeded, Failed, Cancelled };
		enum class LineType { Info, Step, Warning, Error };

		struct Line
		{
			LineType	type = LineType::Info;
			std::string	text;
		};
		struct Status
		{
			State		state = State::None;
			std::string	title;
			std::string	step;			// What it is doing, or was doing when it failed.
			std::string	error;			// Why it failed.
			std::string	result;			// Set by the work: the file that it made.
			float		seconds = 0.f;
			size_t		lineCount = 0;
			size_t		warningCount = 0;
		};

		~BuildJob();

		// Runs 'work', unless another one is running. It fails by throwing std::exception. The log starts again.
		bool Start(const std::string& title, std::function<void(BuildJob&)> work);
		// Asks it to stop. It is still running until it has.
		void Cancel() { m_IsCancelled = true; }
		void Wait();

		bool IsRunning() const;
		Status GetStatus() const;
		std::vector<Line> GetLines(size_t first = 0) const;

		// ------------------------------------------------- For the work -------------------------------------------------
		void Step(const std::string& text);		// Throws if the job is cancelled.
		void Log(LineType type, const std::string& text);
		void SetResult(const std::string& result);
		bool IsCancelled() const { return m_IsCancelled; }
		void ThrowIfCancelled() const;
		// Its output goes to the log. Lines that say so are warnings and errors. Throws if it cannot be started, takes too
		// long or is cancelled.
		int Run(const Process::Desc& desc);

		// What a line of a compiler, or of the log of a game, is.
		static LineType GetTypeOfOutput(const std::string& line);

	private:
		struct Cancelled {};

		void Finish(State state, const std::string& error);

		mutable std::mutex	m_Mutex;
		Status				m_Status;
		std::vector<Line>	m_Lines;
		std::chrono::steady_clock::time_point m_StartTime;
		std::atomic<bool>	m_IsCancelled = false;
		std::thread			m_Thread;
	};
}
