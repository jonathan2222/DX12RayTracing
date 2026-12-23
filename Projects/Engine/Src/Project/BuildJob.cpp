#include "PreCompiled.h"
#include "Project/BuildJob.h"

#include "Core/CorePlatform.h"

#include <regex>
#include <stdexcept>

namespace RS
{
	BuildJob::~BuildJob()
	{
		Cancel();
		Wait();
	}

	bool BuildJob::Start(const std::string& title, std::function<void(BuildJob&)> work)
	{
		if (IsRunning())
			return false;
		Wait();
		m_IsCancelled = false;
		m_Lines.clear();
		m_Status = Status{ .state = State::Running, .title = title };
		m_StartTime = std::chrono::steady_clock::now();
		m_Thread = std::thread([this, work = std::move(work)]()
			{
				CorePlatform::SetCurrentThreadName("Build");
				try
				{
					work(*this);
					Finish(State::Succeeded, "");
				}
				catch (const Cancelled&)
				{
					Finish(State::Cancelled, "");
				}
				catch (const std::exception& e)
				{
					Finish(State::Failed, e.what());
				}
			});
		return true;
	}

	void BuildJob::Wait()
	{
		if (m_Thread.joinable())
			m_Thread.join();
	}

	void BuildJob::Finish(State state, const std::string& error)
	{
		if (state == State::Failed)
			Log(LineType::Error, error);
		std::lock_guard<std::mutex> lock(m_Mutex);
		m_Status.seconds = std::chrono::duration<float>(std::chrono::steady_clock::now() - m_StartTime).count();
		m_Status.state = state;
		m_Status.error = error;
	}

	bool BuildJob::IsRunning() const
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		return m_Status.state == State::Running;
	}

	BuildJob::Status BuildJob::GetStatus() const
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		Status status = m_Status;
		if (status.state == State::Running)
			status.seconds = std::chrono::duration<float>(std::chrono::steady_clock::now() - m_StartTime).count();
		status.lineCount = m_Lines.size();
		return status;
	}

	std::vector<BuildJob::Line> BuildJob::GetLines(size_t first) const
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		return first < m_Lines.size() ? std::vector<Line>(m_Lines.begin() + (ptrdiff_t)first, m_Lines.end()) : std::vector<Line>();
	}

	void BuildJob::Step(const std::string& text)
	{
		ThrowIfCancelled();
		Log(LineType::Step, text);
		std::lock_guard<std::mutex> lock(m_Mutex);
		m_Status.step = text;
	}

	void BuildJob::Log(LineType type, const std::string& text)
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		m_Lines.push_back({ type, text });
		if (type == LineType::Warning)
			++m_Status.warningCount;
	}

	void BuildJob::ThrowIfCancelled() const
	{
		if (m_IsCancelled)
			throw Cancelled();
	}

	void BuildJob::SetResult(const std::string& result)
	{
		std::lock_guard<std::mutex> lock(m_Mutex);
		m_Status.result = result;
	}

	int BuildJob::Run(const Process::Desc& desc)
	{
		std::string error;
		const std::optional<int> exitCode = Process::Run(desc,
			[this](const std::string& line)
			{
				if (!line.empty())
					Log(GetTypeOfOutput(line), line);
			},
			[this]() { return m_IsCancelled.load(); }, &error);
		ThrowIfCancelled();
		if (!exitCode)
			throw std::runtime_error(error);
		return *exitCode;
	}

	BuildJob::LineType BuildJob::GetTypeOfOutput(const std::string& line)
	{
		// "File.cpp(12): error C2065: ...", "LINK : fatal error LNK1104: ...", and "[error]" of the engine's log.
		static const std::regex s_Error(R"((\b(fatal )?error [A-Z]+[0-9]+ ?:)|\[(error|critical)\])", std::regex::optimize);
		static const std::regex s_Warning(R"(\bwarning [A-Z]+[0-9]+ ?:)", std::regex::optimize);
		if (std::regex_search(line, s_Error))
			return LineType::Error;
		return std::regex_search(line, s_Warning) ? LineType::Warning : LineType::Info;
	}
}
