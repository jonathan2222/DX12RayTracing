#pragma once

#include "Utils/Formatters.h"

#pragma warning( push )
#pragma warning( disable : 26451 )
#pragma warning( disable : 26439 )
#pragma warning( disable : 26495 )
#pragma warning( disable : 4244 )
#if defined(RS_CONFIG_DEVELOPMENT) && defined(LOG_DEBUG_ENABLED)
	#define SPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_DEBUG
#endif
#define SPDLOG_USE_STD_FORMAT
#include <spdlog/spdlog.h>
#pragma warning( pop )

#include <memory>
#include <deque>
#include <filesystem>

class rs_hook_sink;
namespace RS
{
	class Logger
	{
	public:
		using Listener = std::function<void(const std::string&, spdlog::level::level_enum)>;

		// One logged message as kept in memory for GetRecentLines (and the log.tail remote command).
		struct Line
		{
			uint64_t index = 0;	// 0 for the first message since Init, then +1 per message.
			spdlog::level::level_enum level = spdlog::level::info;
			std::string text;	// "[time] [file:line] message", without the level.
		};

		struct RecentLines
		{
			std::vector<Line> lines;	// Oldest first.
			uint64_t next = 0;			// Pass as 'since' to get only newer lines next time.
			uint64_t dropped = 0;			// Lines at or after 'since' that are no longer in memory.
		};

		static constexpr size_t RECENT_LINE_CAPACITY = 10000;

		// Opens a new log file for this run, Debug/Logs/<Project>_<Computer>_<Config>_<yyyy-mm-dd_HH-MM-SS>.txt (the
		// start time), and keeps the newest RECENT_LINE_CAPACITY messages in memory.
		// Critical messages (so also failed asserts) are followed by the callstack that logged them, the first
		// time each callstack occurs. The callstack is a message of its own, which listeners do not get.
		static void Init();

		static std::shared_ptr<spdlog::logger> GetMultiLogger()
		{
			return s_MultiLogger;
		}

		static void Flush();

		static constexpr float DEFAULT_LOG_MAX_AGE_DAYS = 2.f;

		// Deletes the log files in this run's log folder that were last written more than N days ago. N is the launch
		// argument -logMaxAgeDays N, else the config value Log/MaxAgeDays (written to the config with the default
		// DEFAULT_LOG_MAX_AGE_DAYS if it is missing). 0 or less keeps every file. Needs LaunchArguments and Config.
		static void DeleteOldLogs();

		// Deletes the .txt files in 'directory' last written more than 'maxAgeDays' days ago, except 'keep'. Returns how
		// many it deleted. 'maxAgeDays' <= 0 deletes nothing.
		static uint32_t DeleteOldLogFiles(const std::filesystem::path& directory, double maxAgeDays, const std::filesystem::path& keep = {});

		// The path of the log file, empty before Init.
		static const std::string& GetFilePath() { return s_FilePath; }

		// The newest messages with index >= 'since' and level >= 'minLevel' whose text contains 'filter' (case
		// insensitive, empty = all) and that 'skip' (if given) returns false for. At most 'maxCount' lines, the newest
		// ones. Thread safe; 'skip' runs with the lines locked and must not log.
		static RecentLines GetRecentLines(uint64_t since, size_t maxCount, spdlog::level::level_enum minLevel = spdlog::level::trace,
			const std::string& filter = {}, const std::function<bool(const Line&)>& skip = {});

		// Logs "Assertion failed: <expression>: <message>" as critical and flushes. Used by RS_ASSERT. 'pExpression' may be null.
		static void LogAssertFailure(const char* pFileName, int line, const char* pFuncName, const char* pExpression, const std::string& message);

		static void AddListener(Listener listener)
		{
			std::lock_guard<std::mutex> lock(s_LoggerMutex);
			s_Callbacks.push_back(listener);
		}

	private:
		static std::shared_ptr<spdlog::logger> s_MultiLogger;
		static std::vector<Listener> s_Callbacks;
		inline static std::mutex s_LoggerMutex;
		inline static std::string s_FilePath;
		inline static std::mutex s_RecentMutex;
		inline static std::deque<Line> s_RecentLines;
		inline static uint64_t s_NextLineIndex = 0;
		friend class rs_hook_sink;
	};
}

#ifdef RS_CONFIG_DEVELOPMENT
#define LOG_DETAILED(file, line, func, level, ...) RS::Logger::GetMultiLogger()->log(spdlog::source_loc{file, line, func}, level, __VA_ARGS__)
	#if LOG_DEBUG_ENABLED
		#define LOG_DEBUG(...)	LOG_DETAILED(__FILE__, __LINE__, SPDLOG_FUNCTION, spdlog::level::debug, __VA_ARGS__)
	#else
		#define LOG_DEBUG(...)
	#endif
#define LOG_INFO(...)		LOG_DETAILED(__FILE__, __LINE__, SPDLOG_FUNCTION, spdlog::level::info, __VA_ARGS__)
#define LOG_WARNING(...)	LOG_DETAILED(__FILE__, __LINE__, SPDLOG_FUNCTION, spdlog::level::warn, __VA_ARGS__)
#define LOG_ERROR(...)		LOG_DETAILED(__FILE__, __LINE__, SPDLOG_FUNCTION, spdlog::level::err, __VA_ARGS__)
#define LOG_CRITICAL(...)	LOG_DETAILED(__FILE__, __LINE__, SPDLOG_FUNCTION, spdlog::level::critical, __VA_ARGS__)
#define LOG_SUCCESS(...)	LOG_INFO(__VA_ARGS__)
#define LOG_FLUSH(...)		RS::Logger::Flush()

#define RS_LOG_DETAILED(file, line, func, level, ...) LOG_DETAILED(file, line, func, level, __VA_ARGS__)
#define RS_LOG_DEBUG(...)		LOG_DEBUG(__VA_ARGS__)
#define RS_LOG_INFO(...)		LOG_INFO(__VA_ARGS__)
#define RS_LOG_WARNING(...)		LOG_WARNING(__VA_ARGS__)
#define RS_LOG_ERROR(...)		LOG_ERROR(__VA_ARGS__)
#define RS_LOG_CRITICAL(...)	LOG_CRITICAL(__VA_ARGS__)
#define RS_LOG_SUCCESS(...)		LOG_INFO(__VA_ARGS__)
#define RS_LOG_FLUSH(...)		LOG_FLUSH(__VA_ARGS__)
#else
#define LOG_DEBUG(...)
#define LOG_INFO(...)
#define LOG_WARNING(...)
#define LOG_ERROR(...)
#define LOG_CRITICAL(...)
#define LOG_SUCCESS(...)
#define LOG_FLUSH(...)

#define RS_LOG_DEBUG(...)
#define RS_LOG_INFO(...)
#define RS_LOG_WARNING(...)
#define RS_LOG_ERROR(...)
#define RS_LOG_CRITICAL(...)
#define RS_LOG_SUCCESS(...)
#define RS_LOG_FLUSH(...)
#endif