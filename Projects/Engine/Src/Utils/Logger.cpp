#include "Logger.h"

#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/sinks/ansicolor_sink.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/pattern_formatter.h>

#if defined(RS_PLATFORM_WINDOWS) && defined(LOG_ENABLE_WINDOWS_DEBUGGER_LOGGING)
#include <spdlog/sinks/msvc_sink.h>
#include <spdlog/pattern_formatter.h>
#endif

#include "Core/Callstack.h"
#include "Core/Config.h"
#include "Core/CorePlatform.h"
#include "Core/LaunchArguments.h"
#include "Core/Remote/RemoteControl.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <ctime>
#include <filesystem>
#include <unordered_set>

using namespace RS;

std::shared_ptr<spdlog::logger> Logger::s_MultiLogger;
std::vector<Logger::Listener> Logger::s_Callbacks;

#if defined(RS_PLATFORM_WINDOWS) && defined(LOG_ENABLE_WINDOWS_DEBUGGER_LOGGING)
class FilePathFormatter : public spdlog::custom_flag_formatter
{
public:
    void format(const spdlog::details::log_msg& msg, const std::tm& /*tm_time*/, spdlog::memory_buf_t& dest) override
    {
        std::string someTxt = msg.source.filename;
        dest.append(someTxt.data(), someTxt.data() + someTxt.size());
    }

    std::unique_ptr<spdlog::custom_flag_formatter> clone() const override
    {
        return spdlog::details::make_unique<FilePathFormatter>();
    }
};
#endif


namespace
{
    // The logger name of the messages that hold a callstack.
    constexpr const char* CALLSTACK_LOGGER_NAME = "Callstack";

    std::string GetCallstackText(const Callstack& callstack)
    {
        // Start at the code that logged, not inside the logger.
        return "Callstack:\n" + callstack.ToString({ "RS::Callstack::", "RS::Logger::", "RS::CallstackLogger::", "RS_ASSERT_INTERNAL_", "spdlog::" });
    }
}

namespace RS
{
    // Logs the callstack after critical messages, once per unique callstack: a message logged every frame would
    // otherwise fill the log. The sinks run on the thread that logs, so the callstack is the one of the LOG_* call.
    class CallstackLogger : public spdlog::logger
    {
    public:
        using spdlog::logger::logger;

    protected:
        void sink_it_(const spdlog::details::log_msg& msg) override
        {
            spdlog::logger::sink_it_(msg);
            if (msg.level != spdlog::level::critical)
                return;

            const Callstack callstack = Callstack::Capture();
            {
                std::lock_guard<std::mutex> lock(m_Mutex);
                if (!m_LoggedCallstacks.insert(callstack.GetHash()).second)
                    return;
            }

            flush_(); // Looking up the names takes a while the first time. Have the message in the file before that.
            const std::string text = GetCallstackText(callstack);
            spdlog::logger::sink_it_(spdlog::details::log_msg(msg.source, CALLSTACK_LOGGER_NAME, msg.level, text));
        }

    private:
        std::mutex m_Mutex;
        std::unordered_set<uint64_t> m_LoggedCallstacks;
    };
}

class rs_hook_sink : public spdlog::sinks::base_sink<std::mutex>
{
public:
    rs_hook_sink() = default;

protected:
    void sink_it_(const spdlog::details::log_msg& msg) override
    {
        {
            // Keep the message for Logger::GetRecentLines (log.tail).
            spdlog::memory_buf_t lineText;
            m_LineFormatter.format(msg, lineText);
            std::lock_guard<std::mutex> lock(Logger::s_RecentMutex);
            Logger::s_RecentLines.push_back({ Logger::s_NextLineIndex++, msg.level, std::string(lineText.data(), lineText.size()) });
            if (Logger::s_RecentLines.size() > Logger::RECENT_LINE_CAPACITY)
                Logger::s_RecentLines.pop_front();
        }

        // Listeners react to the message itself (toasts, error counts), its callstack is only for reading.
        if (msg.logger_name == CALLSTACK_LOGGER_NAME)
            return;

        spdlog::memory_buf_t formatted;
        spdlog::sinks::base_sink<std::mutex>::formatter_->format(msg, formatted);
        formatted.push_back('\0'); // add a null terminator for OutputDebugString
#    if defined(SPDLOG_WCHAR_TO_UTF8_SUPPORT)
        //wmemory_buf_t wformatted;
        //details::os::utf8_to_wstrbuf(string_view_t(formatted.data(), formatted.size()), wformatted);
        //OutputDebugStringW(wformatted.data());
#    else
        std::lock_guard<std::mutex> lock(Logger::s_LoggerMutex);
        for (Logger::Listener listener : Logger::s_Callbacks)
            listener(formatted.data(), msg.level);
#    endif
    }

    void flush_() override {}

private:
    spdlog::pattern_formatter m_LineFormatter{ "[%T.%e] [%l] [%s:%#] %v", spdlog::pattern_time_type::local, "" };
};

namespace
{
    // <Project>_<Computer>_<Config>_<yyyy-mm-dd_HH-MM-SS>.txt: one file per run, named by when it started. The project is
    // the executable's name (Sandbox, Game1, Editor, ...).
    std::string MakeLogFileName()
    {
        const std::string projectName = std::filesystem::path(CorePlatform::GetExecutablePath()).stem().string();

        const std::time_t now = std::time(nullptr);
        std::tm localTime = {};
        localtime_s(&localTime, &now);
        char date[32] = {};
        std::strftime(date, sizeof(date), "%Y-%m-%d_%H-%M-%S", &localTime);

        return projectName + "_" + CorePlatform::Get()->GetComputerNameStr() + "_" + CorePlatform::Get()->GetConfigurationAsStr() + "_" + date + ".txt";
    }

    std::string ToLower(std::string text)
    {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        return text;
    }

#if RS_REMOTE_CONTROL_ENABLED
    void RegisterRemoteCommands()
    {
        RemoteControl::RegisterCommand({ "log.tail",
            "The newest lines of the application's log (everything LOG_* printed), oldest first, each as "
            "\"[time] [level] [file:line] message\". Leaves out the remote control's lines about log.tail calls. The application keeps the newest 10000 lines in memory; the whole log is "
            "in the file it returns. To follow the log, pass the returned 'next' as 'since' in the next call; 'dropped' "
            "counts the lines after 'since' that no longer are in memory.",
            R"({"type":"object","properties":{)"
            R"("lines":{"type":"integer","minimum":1,"maximum":10000,"description":"Most lines to return (the newest ones). Default 100."},)"
            R"("since":{"type":"integer","minimum":0,"description":"Only lines with this index or later. Default 0."},)"
            R"("level":{"type":"string","enum":["trace","debug","info","warning","error","critical"],"description":"Lowest level to return. Default trace."},)"
            R"("filter":{"type":"string","description":"Only lines containing this text (not case sensitive)."})"
            R"(}})" },
            [](const nlohmann::json& params, RemoteControl::Reply reply)
            {
                const std::string levelName = params.value("level", std::string("trace"));
                const spdlog::level::level_enum minLevel = spdlog::level::from_str(levelName);
                if (minLevel == spdlog::level::off && levelName != "off")
                {
                    reply.Error("Unknown level '" + levelName + "'.");
                    return;
                }

                // Leave out RemoteControl's lines about log.tail requests: they quote the filter, so they would match it,
                // and an agent following the log would mostly read its own calls.
                const auto isLogTailRequest = [](const Logger::Line& line)
                    {
                        return line.text.find("[RemoteControl]") != std::string::npos && line.text.find("'log.tail'") != std::string::npos;
                    };
                const Logger::RecentLines recent = Logger::GetRecentLines(params.value("since", (uint64_t)0),
                    std::clamp<size_t>(params.value("lines", (size_t)100), 1, Logger::RECENT_LINE_CAPACITY), minLevel,
                    params.value("filter", std::string()), isLogTailRequest);

                nlohmann::json lines = nlohmann::json::array();
                for (const Logger::Line& line : recent.lines)
                    lines.push_back(line.text);
                reply.Ok({
                    {"lines", std::move(lines)},
                    {"next", recent.next},
                    {"dropped", recent.dropped},
                    {"file", std::filesystem::absolute(Logger::GetFilePath()).lexically_normal().string()},
                });
            });
    }
#endif
}

void Logger::Init()
{
    spdlog::set_level(spdlog::level::trace);

#if defined(RS_PLATFORM_WINDOWS) && defined(LOG_ENABLE_WINDOWS_DEBUGGER_LOGGING)
    // Needed to make a new flag pattern for only displaying the filename with its path.
    // For some reason %s does not do that but %@ does. However I do not want the line number after a colon but instead within a parenthesis.
    // This is because I want the double-click functionality to work in VS output window.
    auto formatter = std::make_unique<spdlog::pattern_formatter>();
    formatter->add_flag<FilePathFormatter>('*').set_pattern("%^%*(%#) : [%T.%e] [%l] %v%$");
    auto msvcSink = std::make_shared<spdlog::sinks::msvc_sink_mt>();
    msvcSink->set_level(spdlog::level::trace);
    msvcSink->set_formatter(std::move(formatter));
#endif

    auto rsHookSink = std::make_shared<rs_hook_sink>();
    rsHookSink->set_level(spdlog::level::trace);
    rsHookSink->set_pattern("%^[%T.%e] [%s:%#] %v%$");

    auto consoleSink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
    consoleSink->set_level(spdlog::level::trace);
    consoleSink->set_pattern("%^[%T.%e] [%s:%#] [%l] %v%$");

    s_FilePath = Engine::GetDebugFilePath() + "Logs/" + MakeLogFileName();

    // spdlog cannot make folders below one with letters outside of the PC's code page.
    std::error_code folderError;
    std::filesystem::create_directories(std::filesystem::path(s_FilePath).parent_path(), folderError);
    std::shared_ptr<spdlog::sinks::basic_file_sink_mt> fileSink;
    std::string fileError;
    try
    {
        fileSink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(s_FilePath);
        fileSink->set_level(spdlog::level::trace);
        fileSink->set_pattern("%^[%T.%e] [%s:%#] [%l] %v%$");
    }
    catch (const spdlog::spdlog_ex& error)
    {
        fileError = error.what(); // A full or read-only disk must not stop the program.
    }

    s_MultiLogger = std::shared_ptr<spdlog::logger>(new CallstackLogger("MultiLogger",
        {
            consoleSink,
#if defined(RS_PLATFORM_WINDOWS) && defined(LOG_ENABLE_WINDOWS_DEBUGGER_LOGGING)
            msvcSink,
#endif
            rsHookSink
        }));
    if (fileSink)
        s_MultiLogger->sinks().push_back(fileSink);
    s_MultiLogger->set_level(spdlog::level::trace);
    spdlog::register_logger(s_MultiLogger);

    spdlog::flush_every(std::chrono::seconds(LOG_FLUSH_INTERVAL));
    if (!fileError.empty())
        LOG_WARNING("There is no log file: {}", fileError);

#if RS_REMOTE_CONTROL_ENABLED
    RegisterRemoteCommands();
#endif
}

void RS::Logger::Flush()
{
    if (s_MultiLogger)
        s_MultiLogger->flush();
}

void Logger::DeleteOldLogs()
{
    const std::string configKey = "Log/MaxAgeDays";
    if (!Config::Map.IsOfType<float>(configKey))
        Config::Map[configKey] = DEFAULT_LOG_MAX_AGE_DAYS; // Missing (or of another type): write the default so it shows in the config file.
    float maxAgeDays = (float)*Config::Map.GetIfExists(configKey);

    const std::vector<std::string> args = LaunchArguments::GetArgs(LaunchParams::logMaxAgeDays);
    if (!args.empty())
    {
        float value = 0.f;
        const auto [end, error] = std::from_chars(args[0].data(), args[0].data() + args[0].size(), value);
        if (error == std::errc() && end == args[0].data() + args[0].size())
            maxAgeDays = value;
        else
            LOG_WARNING("-logMaxAgeDays needs a number of days, got '{}'. Using {}.", args[0], maxAgeDays);
    }

    if (s_FilePath.empty() || maxAgeDays <= 0.f)
        return;
    const std::filesystem::path current(s_FilePath);
    const uint32_t deleted = DeleteOldLogFiles(current.parent_path(), maxAgeDays, current);
    if (deleted > 0)
        LOG_INFO("Deleted {} log file{} older than {} days.", deleted, deleted == 1 ? "" : "s", maxAgeDays);
}

uint32_t Logger::DeleteOldLogFiles(const std::filesystem::path& directory, double maxAgeDays, const std::filesystem::path& keep)
{
    if (maxAgeDays <= 0.0)
        return 0;

    namespace fs = std::filesystem;
    const auto maxAge = std::chrono::duration_cast<fs::file_time_type::duration>(std::chrono::duration<double, std::ratio<86400>>(maxAgeDays));
    const fs::file_time_type cutoff = fs::file_time_type::clock::now() - maxAge;

    std::error_code error;
    uint32_t deleted = 0;
    for (const fs::directory_entry& entry : fs::directory_iterator(directory, error))
    {
        if (!entry.is_regular_file(error) || entry.path().extension() != ".txt")
            continue;
        if (!keep.empty() && fs::equivalent(entry.path(), keep, error))
            continue;
        const fs::file_time_type lastWrite = entry.last_write_time(error);
        if (error || lastWrite >= cutoff)
            continue;
        if (fs::remove(entry.path(), error))
            deleted++;
        else
            LOG_WARNING("Could not delete the old log file '{}': {}", entry.path().string(), error.message());
    }
    return deleted;
}

Logger::RecentLines Logger::GetRecentLines(uint64_t since, size_t maxCount, spdlog::level::level_enum minLevel, const std::string& filter,
    const std::function<bool(const Line&)>& skip)
{
    const std::string lowerFilter = ToLower(filter);

    RecentLines result;
    std::lock_guard<std::mutex> lock(s_RecentMutex);
    result.next = s_NextLineIndex;
    const uint64_t oldestKept = s_RecentLines.empty() ? s_NextLineIndex : s_RecentLines.front().index;
    result.dropped = since < oldestKept ? oldestKept - since : 0;

    // Walk from the newest line back, so 'maxCount' keeps the newest matches.
    for (auto it = s_RecentLines.rbegin(); it != s_RecentLines.rend() && result.lines.size() < maxCount; ++it)
    {
        if (it->index < since)
            break;
        if (it->level < minLevel)
            continue;
        if (!lowerFilter.empty() && ToLower(it->text).find(lowerFilter) == std::string::npos)
            continue;
        if (skip && skip(*it))
            continue;
        result.lines.push_back(*it);
    }
    std::reverse(result.lines.begin(), result.lines.end());
    return result;
}

void Logger::LogAssertFailure(const char* pFileName, int line, const char* pFuncName, const char* pExpression, const std::string& message)
{
    std::string text = "Assertion failed";
    if (pExpression)
        text += std::string(": ") + pExpression;
    if (!message.empty())
        text += ": " + message;

    if (s_MultiLogger)
    {
        s_MultiLogger->log(spdlog::source_loc{ pFileName, line, pFuncName }, spdlog::level::critical, "{}", text);
        s_MultiLogger->flush();
    }
    else
    {
        std::fprintf(stderr, "%s(%d): %s\n", pFileName, line, text.c_str());
        std::fflush(stderr);
        std::fprintf(stderr, "%s\n", GetCallstackText(Callstack::Capture()).c_str());
        std::fflush(stderr);
    }
}
