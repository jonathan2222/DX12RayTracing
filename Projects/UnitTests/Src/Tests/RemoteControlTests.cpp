#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>

#include "TestEnvironment.h"
#include "Catch2/catch_amalgamated.hpp"

#include "Core/CorePlatform.h"
#include "Core/Remote/RemoteControl.h"
#include "Profiler/Profiler.h"

#if RS_REMOTE_CONTROL_ENABLED

#include "Profiler/ProfilerCore.h"
#include "Profiler/ProfilerRemote.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

using json = nlohmann::json;
using namespace RS;

namespace
{
	// A blocking line based client, as EngineMCP uses.
	class TestClient
	{
	public:
		~TestClient() { Close(); }

		bool Connect(uint16 port)
		{
			m_Socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
			sockaddr_in address = {};
			address.sin_family = AF_INET;
			address.sin_port = htons(port);
			address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
			DWORD timeoutMs = 5000;
			setsockopt(m_Socket, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeoutMs, sizeof(timeoutMs));
			return connect(m_Socket, (sockaddr*)&address, sizeof(address)) == 0;
		}

		void Close()
		{
			if (m_Socket != INVALID_SOCKET)
				closesocket(m_Socket);
			m_Socket = INVALID_SOCKET;
		}

		void SendLine(const std::string& line)
		{
			const std::string text = line + "\n";
			send(m_Socket, text.data(), (int)text.size(), 0);
		}

		// Returns false when the connection closed or timed out.
		bool ReadLine(std::string& out)
		{
			char buffer[4096];
			for (;;)
			{
				const size_t end = m_Buffer.find('\n');
				if (end != std::string::npos)
				{
					out = m_Buffer.substr(0, end);
					m_Buffer.erase(0, end + 1);
					return true;
				}
				const int n = recv(m_Socket, buffer, sizeof(buffer), 0);
				if (n <= 0)
					return false;
				m_Buffer.append(buffer, (size_t)n);
			}
		}

		json Call(const std::string& method, const json& params = json::object())
		{
			SendLine(json{ {"id", ++m_NextId}, {"method", method}, {"params", params} }.dump());
			std::string line;
			if (!ReadLine(line))
				return json();
			return json::parse(line, nullptr, false);
		}

	private:
		SOCKET m_Socket = INVALID_SOCKET;
		std::string m_Buffer;
		int m_NextId = 0;
	};

	json Hello()
	{
		return json{ {"magic", Remote::Magic}, {"version", Remote::Version} };
	}

	void RegisterTestCommands()
	{
		RemoteControl::RegisterCommand({ "test.echo", "Echoes its params.", R"({"type":"object","properties":{"value":{}}})" },
			[](const json& params, RemoteControl::Reply reply) { reply.Ok(params); });
		RemoteControl::RegisterCommand({ "test.throw", "Throws." },
			[](const json& params, RemoteControl::Reply) { (void)params.at("missing").get<int>(); });
		RemoteControl::RegisterCommand({ "test.later", "Answers after 'frames' Update calls." },
			[](const json& params, RemoteControl::Reply reply)
			{
				const uint64 target = RemoteControl::GetFrameCount() + params.value("frames", 3u);
				RemoteControl::AddFrameTask([=]() mutable
					{
						if (RemoteControl::GetFrameCount() < target)
							return false;
						reply.Ok({ {"frame", RemoteControl::GetFrameCount()} });
						reply.Ok({ {"ignored", true} }); // Only the first answer is sent.
						return true;
					});
			});
	}
}

TEST_CASE("Remote control dispatches commands, errors and deferred replies", "[remote]")
{
	RegisterTestCommands();

	json response = RemoteControl::ExecuteForTest("test.echo", { {"value", 42} });
	REQUIRE(response.contains("result"));
	CHECK(response["result"]["value"] == 42);

	response = RemoteControl::ExecuteForTest("test.missing");
	REQUIRE(response.contains("error"));
	CHECK(response["error"]["message"].get<std::string>().find("Unknown command") != std::string::npos);

	response = RemoteControl::ExecuteForTest("test.throw");
	REQUIRE(response.contains("error"));
	CHECK(response["error"]["message"].get<std::string>().find("test.throw failed") != std::string::npos);

	const uint64 before = RemoteControl::GetFrameCount();
	response = RemoteControl::ExecuteForTest("test.later", { {"frames", 5} });
	REQUIRE(response.contains("result"));
	CHECK(response["result"]["frame"].get<uint64>() >= before + 5);

	response = RemoteControl::ExecuteForTest("commands.list");
	REQUIRE(response.contains("result"));
	bool found = false;
	for (const json& command : response["result"]["commands"])
		if (command["name"] == "test.echo")
		{
			found = true;
			CHECK(command["description"] == "Echoes its params.");
			CHECK(command["inputSchema"]["type"] == "object");
		}
	CHECK(found);
}

TEST_CASE("Remote control serves clients over TCP", "[remote]")
{
	RegisterTestCommands();
	REQUIRE(RemoteControl::Init());
	const uint16 port = RemoteControl::GetPort();
	CHECK(port >= Remote::DefaultPortFirst);
	CHECK(port < Remote::DefaultPortFirst + Remote::PortCount);

	std::atomic<bool> done = false;
	json helloResult, echoResult, laterResult;
	bool httpRejected = false;
	bool badHelloRejected = false;

	std::thread client([&]()
		{
			{
				// Anything but a hello closes the connection.
				TestClient http;
				if (http.Connect(port))
				{
					http.SendLine("GET / HTTP/1.1");
					std::string line;
					httpRejected = !http.ReadLine(line);
				}
			}
			{
				TestClient wrong;
				if (wrong.Connect(port))
				{
					const json response = wrong.Call("hello", { {"magic", "Wrong"}, {"version", Remote::Version} });
					std::string line;
					badHelloRejected = response.contains("error") && !wrong.ReadLine(line);
				}
			}
			TestClient c;
			if (c.Connect(port))
			{
				helloResult = c.Call("hello", Hello());
				echoResult = c.Call("test.echo", { {"value", "abc"} });
				laterResult = c.Call("test.later", { {"frames", 2} });
			}
			done = true;
		});

	// The main thread runs the commands, as EngineLoop does.
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
	while (!done && std::chrono::steady_clock::now() < deadline)
	{
		RemoteControl::Update();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	client.join();
	RemoteControl::Release();

	CHECK(httpRejected);
	CHECK(badHelloRejected);
	REQUIRE(helloResult.contains("result"));
	CHECK(helloResult["result"]["pid"].get<uint32>() == GetCurrentProcessId());
	CHECK(helloResult["result"]["port"].get<uint16>() == port);
	CHECK(helloResult["result"]["protocolVersion"].get<uint32>() == Remote::Version);
	REQUIRE(echoResult.contains("result"));
	CHECK(echoResult["result"]["value"] == "abc");
	REQUIRE(laterResult.contains("result"));
	CHECK_FALSE(RemoteControl::IsRunning());
}

TEST_CASE("Remote log.tail returns the newest log lines", "[remote][log]")
{
	// A marker no other test logs, so the filter finds only these lines.
	const std::string marker = std::format("LogTailTest{}", GetTickCount64());
	LOG_INFO("{} first", marker);
	LOG_WARNING("{} second", marker);
	LOG_INFO("{} third", marker);

	json response = RemoteControl::ExecuteForTest("log.tail", { {"filter", marker} });
	REQUIRE(response.contains("result"));
	json result = response["result"];
	REQUIRE(result["lines"].size() == 3);
	CHECK(result["lines"][0].get<std::string>().find(marker + " first") != std::string::npos);
	CHECK(result["lines"][1].get<std::string>().find("[warning]") != std::string::npos);
	CHECK(result["lines"][2].get<std::string>().find(marker + " third") != std::string::npos);
	CHECK(std::filesystem::path(result["file"].get<std::string>()).filename().string().find(CorePlatform::Get()->GetComputerNameStr()) != std::string::npos);

	// 'lines' keeps the newest, 'level' drops lower levels, 'filter' ignores case.
	std::string lowerMarker = marker;
	for (char& c : lowerMarker)
		c = (char)std::tolower((unsigned char)c);
	response = RemoteControl::ExecuteForTest("log.tail", { {"filter", lowerMarker}, {"lines", 1} });
	REQUIRE(response["result"]["lines"].size() == 1);
	CHECK(response["result"]["lines"][0].get<std::string>().find(marker + " third") != std::string::npos);
	response = RemoteControl::ExecuteForTest("log.tail", { {"filter", marker}, {"level", "warning"} });
	REQUIRE(response["result"]["lines"].size() == 1);
	CHECK(response["result"]["lines"][0].get<std::string>().find(marker + " second") != std::string::npos);

	// 'since' with the returned 'next' gives only newer lines.
	const uint64 next = Logger::GetRecentLines(0, 1).next;
	LOG_INFO("{} fourth", marker);
	response = RemoteControl::ExecuteForTest("log.tail", { {"filter", marker}, {"since", next} });
	REQUIRE(response["result"]["lines"].size() == 1);
	CHECK(response["result"]["lines"][0].get<std::string>().find(marker + " fourth") != std::string::npos);
	CHECK(response["result"]["dropped"] == 0);

	response = RemoteControl::ExecuteForTest("log.tail", { {"level", "loud"} });
	CHECK(response.contains("error"));
}

TEST_CASE("A failed assert logs its expression and message", "[log]")
{
	const std::string marker = std::format("AssertLogTest{}", GetTickCount64());
	Logger::LogAssertFailure(__FILE__, __LINE__, "Test", "value == 3", marker);
	const Logger::RecentLines recent = Logger::GetRecentLines(0, 1, spdlog::level::critical, marker);
	REQUIRE(recent.lines.size() == 1);
	CHECK(recent.lines[0].text.find("Assertion failed: value == 3: " + marker) != std::string::npos);
}

namespace
{
	__declspec(noinline) void LogFromCallstackTest(spdlog::level::level_enum level, const std::string& marker)
	{
		RS_LOG_DETAILED(__FILE__, __LINE__, SPDLOG_FUNCTION, level, "{}", marker);
	}
}

TEST_CASE("Critical messages and failed asserts log their callstack once", "[log]")
{
	const std::string marker = std::format("CallstackTest{}", GetTickCount64());
	const Test::ErrorLogCounter errors;
	const uint64 start = Logger::GetRecentLines(0, 1).next;

	LogFromCallstackTest(spdlog::level::err, marker);
	CHECK(Logger::GetRecentLines(start, 10).lines.size() == 1); // No callstack for errors.

	for (int i = 0; i < 3; i++)
		LogFromCallstackTest(spdlog::level::critical, marker);
	Logger::RecentLines recent = Logger::GetRecentLines(start, 10, spdlog::level::critical);
	REQUIRE(recent.lines.size() == 4); // Three messages, and the callstack after the first.
	CHECK(recent.lines[1].level == spdlog::level::critical);
	const std::string& callstack = recent.lines[1].text;
	CHECK(callstack.find("Callstack:\n") != std::string::npos);
	CHECK(callstack.find("spdlog::") == std::string::npos); // Starts at the code that logged.
	CHECK(errors.GetCount() == 4); // The error and three critical messages. Listeners do not get the callstack.
#ifndef RS_CONFIG_PRODUCTION // Has no .pdb files.
	const size_t firstFrame = callstack.find('\n') + 1;
	const std::string firstLine = callstack.substr(firstFrame, callstack.find('\n', firstFrame) - firstFrame);
	CHECK(firstLine.find("RemoteControlTests.cpp(") != std::string::npos);
	CHECK(firstLine.find("LogFromCallstackTest") != std::string::npos);
#endif

	const uint64 assertStart = Logger::GetRecentLines(0, 1).next;
	Logger::LogAssertFailure(__FILE__, __LINE__, "Test", "value == 3", marker);
	recent = Logger::GetRecentLines(assertStart, 10, spdlog::level::critical);
	REQUIRE(recent.lines.size() == 2);
	CHECK(recent.lines[1].text.find("Callstack:\n") != std::string::npos);
#ifndef RS_CONFIG_PRODUCTION
	CHECK(recent.lines[1].text.find("RemoteControlTests.cpp(") != std::string::npos);
#endif
}

TEST_CASE("Old log files are deleted", "[log]")
{
	namespace fs = std::filesystem;
	const fs::path directory = fs::temp_directory_path() / std::format("RSLogCleanupTest{}", GetTickCount64());
	fs::create_directories(directory);
	const auto write = [&](const std::string& name, std::chrono::hours age)
		{
			std::ofstream(directory / name) << "log";
			fs::last_write_time(directory / name, fs::file_time_type::clock::now() - age);
		};
	write("old.txt", std::chrono::hours(72));
	write("oldButCurrent.txt", std::chrono::hours(72));
	write("new.txt", std::chrono::hours(1));
	write("old.cfg", std::chrono::hours(72)); // Not a log file.

	CHECK(Logger::DeleteOldLogFiles(directory, 0.0) == 0); // 0 keeps everything.
	CHECK(Logger::DeleteOldLogFiles(directory, 2.0, directory / "oldButCurrent.txt") == 1);
	CHECK_FALSE(fs::exists(directory / "old.txt"));
	CHECK(fs::exists(directory / "oldButCurrent.txt"));
	CHECK(fs::exists(directory / "new.txt"));
	CHECK(fs::exists(directory / "old.cfg"));

	// Fractions of a day work: 0.5 days deletes the file but not the one hour old one.
	CHECK(Logger::DeleteOldLogFiles(directory, 0.5) == 1);
	CHECK(fs::exists(directory / "new.txt"));

	fs::remove_all(directory);
}

#if RS_PROFILER_ENABLED

using namespace RS::Profiler;

namespace
{
	ProfilerDesc MakeRemoteTestDesc()
	{
		ProfilerDesc desc;
		desc.enableGPU = false;
		desc.enableOverlay = false;
		desc.loadSettings = false;
		desc.registerConsoleCommands = false;
		desc.registerRemoteCommands = true;
		return desc;
	}

	struct ScopedRemoteProfiler
	{
		ScopedRemoteProfiler() { Init(MakeRemoteTestDesc()); }
		~ScopedRemoteProfiler() { Release(); }
	};

	void BusyWaitMs(double ms)
	{
		const uint64 end = GetTicks() + (uint64)(ms * (double)GetTicksPerSecond() / 1000.0);
		while (GetTicks() < end) {}
	}

	// One frame with a "Remote/Work" scope of about 'workMs' (two calls) and a counter.
	void RunFrame(double workMs)
	{
		static const TimerId s_Work = RegisterTimer("Remote", "Work");
		static const CounterId s_Counter = RegisterCounter("Remote/Value");
		BeginFrame();
		for (int i = 0; i < 2; ++i)
		{
			RS_PROFILE_SCOPE_VAR(s_Work);
			BusyWaitMs(workMs / 2.0);
		}
		CounterSet(s_Counter, workMs);
		EndFrame();
	}

	const json* FindTimer(const json& stats, const std::string& name)
	{
		for (const json& timer : stats["timers"])
			if (timer["name"] == name)
				return &timer;
		return nullptr;
	}
}

TEST_CASE("Remote profiler commands", "[remote][profiler]")
{
	ScopedRemoteProfiler profiler;
	for (int f = 0; f < 20; ++f)
		RunFrame(f == 10 ? 8.0 : 1.0);	// Frame 10 is a hitch.

	SECTION("status")
	{
		const json r = RemoteControl::ExecuteForTest("profiler.status")["result"];
		CHECK(r["initialized"] == true);
		CHECK(r["historyFrames"] == 20);
		CHECK(r["nextFrame"] == 20);
		CHECK(r["recording"]["active"] == false);
	}

	SECTION("frames")
	{
		const json r = RemoteControl::ExecuteForTest("profiler.frames", { {"frames", 0}, {"includeFrames", true}, {"hitchMs", 5.0} })["result"];
		CHECK(r["frames"] == 20);
		CHECK(r["firstFrame"] == 0);
		CHECK(r["lastFrame"] == 19);
		CHECK(r["cpu"]["maxMs"].get<double>() >= 8.0);
		CHECK(r["cpu"]["p50Ms"].get<double>() < 4.0);
		CHECK(r["hitches"]["count"] == 1);
		CHECK(r["hitches"]["slowest"][0]["frame"] == 10);
		CHECK(r["frameList"].size() == 20);
		CHECK(r["gpu"]["frames"] == 0);	// GPU timing is off in the test.
	}

	SECTION("stats")
	{
		const json r = RemoteControl::ExecuteForTest("profiler.stats", { {"frames", 0}, {"filter", "remote/"} })["result"];
		CHECK(r["frames"] == 20);
		const json* pWork = FindTimer(r, "Remote/Work");
		REQUIRE(pWork);
		CHECK((*pWork)["type"] == "cpu");
		CHECK((*pWork)["callsPerFrame"].get<double>() == Catch::Approx(2.0));
		CHECK((*pWork)["maxMs"].get<double>() >= 8.0);
		CHECK((*pWork)["avgMs"].get<double>() >= 1.0);
		CHECK((*pWork)["activeFrames"] == 20);
		CHECK((*pWork)["percentOfFrame"].get<double>() > 50.0);
		CHECK_FALSE(FindTimer(r, "Frame/CPU"));	// Filtered out.

		const json limited = RemoteControl::ExecuteForTest("profiler.stats", { {"limit", 1}, {"sort", "max"} })["result"];
		CHECK(limited["timers"].size() == 1);
		CHECK(limited["matchingTimers"].get<int>() > 1);

		const json bad = RemoteControl::ExecuteForTest("profiler.stats", { {"sort", "nope"} });
		CHECK(bad.contains("error"));
	}

	SECTION("frame detail")
	{
		const json r = RemoteControl::ExecuteForTest("profiler.frame", { {"pick", "slowest_cpu"}, {"minMs", 0.0} })["result"];
		CHECK(r["frame"] == 10);
		REQUIRE(!r["threads"].empty());
		CHECK(r["threads"][0]["thread"] == "Main");
		int workScopes = 0;
		for (const json& scope : r["threads"][0]["scopes"])
			workScopes += scope["name"] == "Remote/Work" ? 1 : 0;
		CHECK(workScopes == 2);

		const json byIndex = RemoteControl::ExecuteForTest("profiler.frame", { {"frame", 3} })["result"];
		CHECK(byIndex["frame"] == 3);
		CHECK(RemoteControl::ExecuteForTest("profiler.frame", { {"frame", 999} }).contains("error"));
	}

	SECTION("counters")
	{
		const json r = RemoteControl::ExecuteForTest("profiler.counters", { {"filter", "remote/value"}, {"frames", 0} })["result"];
		REQUIRE(r["counters"].size() == 1);
		CHECK(r["counters"][0]["current"].get<double>() == Catch::Approx(1.0));
		CHECK(r["counters"][0]["max"].get<double>() == Catch::Approx(8.0));
	}

	SECTION("measure waits for the next frames")
	{
		const json r = RemoteControl::ExecuteForTest("profiler.measure", { {"frames", 5}, {"filter", "Remote"} }, 50, []() { RunFrame(2.0); })["result"];
		CHECK(r["frames"] == 5);
		CHECK(r["firstFrame"] == 20);
		CHECK(r["lastFrame"] == 24);
		const json* pWork = FindTimer(r["timerStats"], "Remote/Work");
		REQUIRE(pWork);
		CHECK((*pWork)["avgMs"].get<double>() >= 2.0);
		CHECK((*pWork)["maxMs"].get<double>() < 8.0);	// The hitch is not in the measured frames.
	}

	SECTION("record, load and close a capture")
	{
		const json started = RemoteControl::ExecuteForTest("profiler.record_start", { {"frames", 4}, {"wait", true} }, 50, []() { RunFrame(1.0); });
		REQUIRE(started.contains("result"));
		const std::string path = started["result"]["path"].get<std::string>();
		CHECK(started["result"]["exists"] == true);
		CHECK(started["result"]["frames"] == 4);

		const json loaded = RemoteControl::ExecuteForTest("profiler.load", { {"path", path} })["result"];
		CHECK(loaded["frames"] == 4);
		const json viewStats = RemoteControl::ExecuteForTest("profiler.frames", { {"source", "view"}, {"frames", 0} })["result"];
		CHECK(viewStats["frames"] == 4);
		CHECK(RemoteControl::ExecuteForTest("profiler.status")["result"]["viewingFile"] == true);

		CHECK(RemoteControl::ExecuteForTest("profiler.close_file")["result"]["closed"] == true);
		CHECK(RemoteControl::ExecuteForTest("profiler.status")["result"]["viewingFile"] == false);
		std::filesystem::remove(path);
	}

	SECTION("save waits for the file")
	{
		const json saved = RemoteControl::ExecuteForTest("profiler.save", { {"frames", 10} }, 1000, []() { std::this_thread::sleep_for(std::chrono::milliseconds(1)); });
		REQUIRE(saved.contains("result"));
		CHECK(saved["result"]["exists"] == true);
		CHECK(saved["result"]["bytes"].get<uint64>() > 0);
		std::filesystem::remove(saved["result"]["path"].get<std::string>());
	}

	SECTION("freeze, configure and reset")
	{
		CHECK(RemoteControl::ExecuteForTest("profiler.freeze", { {"frozen", true} })["result"]["frozen"] == true);
		CHECK(IsFrozen());
		CHECK(RemoteControl::ExecuteForTest("profiler.freeze", { {"frozen", false} })["result"]["frozen"] == false);
		CHECK(RemoteControl::ExecuteForTest("profiler.freeze").contains("error"));	// frozen is required.

		const json configured = RemoteControl::ExecuteForTest("profiler.configure", { {"statsWindow", 30} })["result"];
		CHECK(configured["statsWindow"] == 30);
		CHECK(RemoteControl::ExecuteForTest("profiler.reset", { {"target", "Remote/Work"} })["result"]["reset"] == "timer");
		CHECK(RemoteControl::ExecuteForTest("profiler.reset", { {"target", "Remote"} })["result"]["reset"] == "group");
		CHECK(RemoteControl::ExecuteForTest("profiler.reset", { {"target", "No/Such"} }).contains("error"));
	}
}

TEST_CASE("Remote profiler commands without a profiler", "[remote][profiler]")
{
	RegisterRemoteCommands();
	REQUIRE_FALSE(IsInitialized());
	CHECK(RemoteControl::ExecuteForTest("profiler.status")["result"]["initialized"] == false);
	const json r = RemoteControl::ExecuteForTest("profiler.stats");
	REQUIRE(r.contains("error"));
	CHECK(r["error"]["message"].get<std::string>().find("not initialized") != std::string::npos);
}

#endif // RS_PROFILER_ENABLED

#endif // RS_REMOTE_CONTROL_ENABLED
