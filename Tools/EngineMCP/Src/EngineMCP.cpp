/*
	EngineMCP: an MCP server (JSON-RPC over stdio) that lets AI agents control running engine applications.

	The engine side is Core/Remote/RemoteControl in the Engine project: every Debug and Release application listens on
	127.0.0.1 (ports 47600-47615). This program
		- finds running applications by probing those ports (engine_list_instances),
		- starts applications (engine_launch),
		- connects to one (engine_connect, or automatically when only one runs),
		- offers every command the engine registered as an MCP tool ("profiler.stats" -> "profiler_stats").

	The command list is cached next to the executable (EngineMCP.commands.json), so the tools exist before any
	application runs. When the connected application has other commands, the client is told with
	notifications/tools/list_changed.

	Usage (in .mcp.json):  EngineMCP.exe [--root <repository root>]
	stdout carries only MCP messages; diagnostics go to stderr. Docs/EngineMCP.md has the details.
*/

#ifndef WIN32_LEAN_AND_MEAN
	#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
	#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>
#include <Windows.h>

#include <fcntl.h>
#include <io.h>

#include "Core/Remote/RemoteProtocol.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace
{
	constexpr const char* ServerName = "engine-mcp";
	constexpr const char* ServerVersion = "1.0.0";
	constexpr const char* LatestProtocol = "2025-06-18";
	constexpr const char* SupportedProtocols[] = { "2025-06-18", "2025-03-26", "2024-11-05" };

	constexpr int ProbeTimeoutMs = 400;
	constexpr int CallTimeoutMs = 10 * 60 * 1000;	// profiler.measure and record_start with wait can take long.

	const char* Instructions =
		"Controls running RS engine applications (Sandbox, Game1, Editor) and their profiler.\n"
		"- engine_list_instances finds running applications; engine_launch starts one (Debug or Release build).\n"
		"- Engine commands (profiler_*, engine_info, ...) connect automatically when exactly one application runs; "
		"otherwise call engine_connect first.\n"
		"- Profiling: profiler_frames for frame time percentiles and hitches, profiler_stats for the most expensive "
		"timers, profiler_frame (pick slowest_cpu or slowest_gpu) to see what made a frame slow, profiler_measure to "
		"measure the next N frames after a change, profiler_counters for memory and VRAM.\n"
		"- Captures: profiler_record_start/profiler_record_stop or profiler_save write .rsprof files; profiler_load opens "
		"one and the stats commands read it with source \"view\"; profiler_export_trace writes a Chrome trace.\n"
		"- All times are milliseconds. Timers are named \"Group/Name\".";

	void Log(const std::string& text)
	{
		std::fprintf(stderr, "[EngineMCP] %s\n", text.c_str());
		std::fflush(stderr);
	}

	std::wstring Widen(const std::string& s)
	{
		if (s.empty())
			return {};
		const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
		std::wstring w((size_t)n, L'\0');
		MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
		return w;
	}

	std::string ToolName(const std::string& command)
	{
		std::string name = command;
		for (char& c : name)
			if (c == '.')
				c = '_';
		return name;
	}

	// ======================================================== Engine connection ========================================================
	class EngineConnection
	{
	public:
		~EngineConnection() { Close(); }

		bool IsOpen() const { return m_Socket != INVALID_SOCKET; }

		// False when the application closed the connection (it exited). Closes our end then.
		bool CheckAlive()
		{
			if (!IsOpen())
				return false;
			fd_set readSet;
			FD_ZERO(&readSet);
			FD_SET(m_Socket, &readSet);
			timeval timeout = { 0, 0 };
			if (select(0, &readSet, nullptr, nullptr, &timeout) > 0)
			{
				char byte;
				if (recv(m_Socket, &byte, 1, MSG_PEEK) <= 0)
				{
					Close();
					return false;
				}
			}
			return true;
		}
		const json& GetInfo() const { return m_Info; }
		uint16_t GetPort() const { return m_Port; }

		void Close()
		{
			if (m_Socket != INVALID_SOCKET)
				closesocket(m_Socket);
			m_Socket = INVALID_SOCKET;
			m_Buffer.clear();
			m_Info = json();
			m_Port = 0;
		}

		// Connects and does the handshake. On success GetInfo() describes the application.
		bool Open(uint16_t port, int timeoutMs, std::string& error)
		{
			Close();
			SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
			if (s == INVALID_SOCKET)
			{
				error = "socket() failed";
				return false;
			}
			sockaddr_in address = {};
			address.sin_family = AF_INET;
			address.sin_port = htons(port);
			address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

			u_long nonBlocking = 1;
			ioctlsocket(s, FIONBIO, &nonBlocking);
			connect(s, (sockaddr*)&address, sizeof(address));
			fd_set writeSet, errorSet;
			FD_ZERO(&writeSet);
			FD_ZERO(&errorSet);
			FD_SET(s, &writeSet);
			FD_SET(s, &errorSet);
			timeval timeout = { timeoutMs / 1000, (timeoutMs % 1000) * 1000 };
			if (select(0, nullptr, &writeSet, &errorSet, &timeout) <= 0 || FD_ISSET(s, &errorSet))
			{
				closesocket(s);
				error = "nothing listens on the port";
				return false;
			}
			nonBlocking = 0;
			ioctlsocket(s, FIONBIO, &nonBlocking);
			BOOL noDelay = TRUE;
			setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&noDelay, sizeof(noDelay));
			m_Socket = s;
			m_Port = port;

			json response;
			if (!Call("hello", { {"magic", RS::Remote::Magic}, {"version", RS::Remote::Version} }, timeoutMs, response, error))
			{
				Close();
				return false;
			}
			m_Info = response;
			return true;
		}

		// Sends a request and waits for its response. 'outResult' gets the result; an engine error becomes 'error'.
		bool Call(const std::string& method, const json& params, int timeoutMs, json& outResult, std::string& error)
		{
			if (!IsOpen())
			{
				error = "not connected";
				return false;
			}
			const uint64_t id = ++m_NextId;
			const std::string line = json{ {"id", id}, {"method", method}, {"params", params} }.dump() + "\n";
			size_t sent = 0;
			while (sent < line.size())
			{
				const int n = send(m_Socket, line.data() + sent, (int)(line.size() - sent), 0);
				if (n == SOCKET_ERROR)
				{
					Close();
					error = "the connection to the application was lost (it may have exited)";
					return false;
				}
				sent += (size_t)n;
			}

			const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
			char buffer[64 * 1024];
			for (;;)
			{
				size_t end;
				while ((end = m_Buffer.find('\n')) != std::string::npos)
				{
					const std::string message = m_Buffer.substr(0, end);
					m_Buffer.erase(0, end + 1);
					json response = json::parse(message, nullptr, false);
					if (response.is_discarded() || !response.is_object() || response.value("id", json()) != json(id))
						continue; // A late answer to an earlier request that timed out.
					if (response.contains("error"))
					{
						error = response["error"].value("message", std::string("unknown error"));
						return false;
					}
					outResult = response.value("result", json());
					return true;
				}

				const auto now = std::chrono::steady_clock::now();
				if (now >= deadline)
				{
					error = std::format("{} timed out after {} s", method, timeoutMs / 1000);
					return false;
				}
				const int waitMs = (int)std::min<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count(), 1000);
				fd_set readSet;
				FD_ZERO(&readSet);
				FD_SET(m_Socket, &readSet);
				timeval timeout = { waitMs / 1000, (waitMs % 1000) * 1000 };
				const int ready = select(0, &readSet, nullptr, nullptr, &timeout);
				if (ready == 0)
					continue;
				const int n = ready > 0 ? recv(m_Socket, buffer, sizeof(buffer), 0) : -1;
				if (n <= 0)
				{
					Close();
					error = "the connection to the application was lost (it may have exited)";
					return false;
				}
				m_Buffer.append(buffer, (size_t)n);
			}
		}

	private:
		SOCKET m_Socket = INVALID_SOCKET;
		std::string m_Buffer;
		json m_Info;
		uint16_t m_Port = 0;
		uint64_t m_NextId = 0;
	};

	// Every application that answers the handshake on the port range.
	// Every application that answers the handshake on the port range. Windows retries a refused connection for about
	// a second, so all ports are tried at once and only the ones that accept get the handshake.
	std::vector<json> ProbeInstances()
	{
		SOCKET sockets[RS::Remote::PortCount];
		for (uint16_t i = 0; i < RS::Remote::PortCount; ++i)
		{
			sockets[i] = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
			if (sockets[i] == INVALID_SOCKET)
				continue;
			// Fail at once on a refused connection instead of retrying.
			TCP_INITIAL_RTO_PARAMETERS rto = { TCP_INITIAL_RTO_UNSPECIFIED_RTT, TCP_INITIAL_RTO_NO_SYN_RETRANSMISSIONS };
			DWORD bytes = 0;
			WSAIoctl(sockets[i], SIO_TCP_INITIAL_RTO, &rto, sizeof(rto), nullptr, 0, &bytes, nullptr, nullptr);
			u_long nonBlocking = 1;
			ioctlsocket(sockets[i], FIONBIO, &nonBlocking);
			sockaddr_in address = {};
			address.sin_family = AF_INET;
			address.sin_port = htons((uint16_t)(RS::Remote::DefaultPortFirst + i));
			address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
			connect(sockets[i], (sockaddr*)&address, sizeof(address));
		}

		bool open[RS::Remote::PortCount] = {};
		bool pending[RS::Remote::PortCount] = {};
		for (uint16_t i = 0; i < RS::Remote::PortCount; ++i)
			pending[i] = sockets[i] != INVALID_SOCKET;
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ProbeTimeoutMs);
		while (std::chrono::steady_clock::now() < deadline)
		{
			fd_set writeSet, errorSet;
			FD_ZERO(&writeSet);
			FD_ZERO(&errorSet);
			int count = 0;
			for (uint16_t i = 0; i < RS::Remote::PortCount; ++i)
				if (pending[i])
				{
					FD_SET(sockets[i], &writeSet);
					FD_SET(sockets[i], &errorSet);
					count++;
				}
			if (count == 0)
				break;
			timeval timeout = { 0, 50 * 1000 };
			if (select(0, nullptr, &writeSet, &errorSet, &timeout) < 0)
				break;
			for (uint16_t i = 0; i < RS::Remote::PortCount; ++i)
			{
				if (!pending[i])
					continue;
				if (FD_ISSET(sockets[i], &errorSet))
					pending[i] = false;
				else if (FD_ISSET(sockets[i], &writeSet))
				{
					pending[i] = false;
					open[i] = true;
				}
			}
		}
		for (SOCKET s : sockets)
			if (s != INVALID_SOCKET)
				closesocket(s);

		std::vector<json> instances;
		for (uint16_t i = 0; i < RS::Remote::PortCount; ++i)
		{
			if (!open[i])
				continue;
			EngineConnection probe;
			std::string error;
			if (probe.Open((uint16_t)(RS::Remote::DefaultPortFirst + i), ProbeTimeoutMs, error))
			{
				json info = probe.GetInfo();
				info["port"] = RS::Remote::DefaultPortFirst + i;
				instances.push_back(std::move(info));
			}
		}
		return instances;
	}

	bool IsProcessAlive(HANDLE process)
	{
		return process && WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
	}

	// ============================================================ Server ============================================================
	class Server
	{
	public:
		explicit Server(fs::path root) : m_Root(std::move(root))
		{
			wchar_t exePath[MAX_PATH] = {};
			GetModuleFileNameW(nullptr, exePath, MAX_PATH);
			m_CachePath = fs::path(exePath).parent_path() / "EngineMCP.commands.json";
			LoadCache();
		}

		void Run()
		{
			std::string line;
			while (std::getline(std::cin, line))
			{
				if (!line.empty() && line.back() == '\r')
					line.pop_back();
				if (line.empty())
					continue;
				json message = json::parse(line, nullptr, false);
				if (message.is_discarded() || !message.is_object())
				{
					Write({ {"jsonrpc", "2.0"}, {"id", nullptr}, {"error", { {"code", -32700}, {"message", "Parse error"} }} });
					continue;
				}
				HandleMessage(message);
			}
		}

	private:
		// ---------------------------------------------------------- MCP ----------------------------------------------------------
		void Write(const json& message)
		{
			std::cout << message.dump(-1, ' ', false, json::error_handler_t::replace) << '\n';
			std::cout.flush();
		}

		void Respond(const json& id, const json& result)
		{
			Write({ {"jsonrpc", "2.0"}, {"id", id}, {"result", result} });
		}

		void RespondError(const json& id, int code, const std::string& message)
		{
			Write({ {"jsonrpc", "2.0"}, {"id", id}, {"error", { {"code", code}, {"message", message} }} });
		}

		void HandleMessage(const json& message)
		{
			const std::string method = message.value("method", std::string());
			const bool isRequest = message.contains("id") && !method.empty();
			const json id = message.value("id", json());
			const json params = message.value("params", json::object());

			if (!isRequest)
				return; // Notifications (initialized, cancelled) and responses need no answer.

			if (method == "initialize")
			{
				const std::string requested = params.value("protocolVersion", std::string(LatestProtocol));
				std::string version = LatestProtocol;
				for (const char* supported : SupportedProtocols)
					if (requested == supported)
						version = requested;
				m_Initialized = true;
				Respond(id, {
					{"protocolVersion", version},
					{"capabilities", { {"tools", { {"listChanged", true} }} }},
					{"serverInfo", { {"name", ServerName}, {"version", ServerVersion} }},
					{"instructions", Instructions},
				});
			}
			else if (method == "ping")
				Respond(id, json::object());
			else if (method == "tools/list")
				Respond(id, { {"tools", ListTools()} });
			else if (method == "tools/call")
			{
				const std::string name = params.value("name", std::string());
				json arguments = params.value("arguments", json::object());
				if (!arguments.is_object())
					arguments = json::object();
				Respond(id, CallTool(name, arguments));
			}
			else if (method == "resources/list")
				Respond(id, { {"resources", json::array()} });
			else if (method == "prompts/list")
				Respond(id, { {"prompts", json::array()} });
			else
				RespondError(id, -32601, "Method not found: " + method);
		}

		void NotifyToolsChanged()
		{
			if (m_Initialized)
				Write({ {"jsonrpc", "2.0"}, {"method", "notifications/tools/list_changed"} });
		}

		static json TextResult(const std::string& text, bool isError = false)
		{
			return { {"content", json::array({ { {"type", "text"}, {"text", text} } })}, {"isError", isError} };
		}

		static json JsonResult(const json& value)
		{
			return TextResult(value.dump(2, ' ', false, json::error_handler_t::replace));
		}

		// --------------------------------------------------------- Tools ---------------------------------------------------------
		json ListTools() const
		{
			json tools = json::array();
			tools.push_back({
				{"name", "engine_list_instances"},
				{"description", "Lists the running engine applications (Debug and Release builds of Sandbox, Game1, the Editor, ...): port, app, pid, build config, working directory, frame, and which one is connected."},
				{"inputSchema", { {"type", "object"}, {"properties", json::object()} }},
			});
			tools.push_back({
				{"name", "engine_connect"},
				{"description", "Connects to a running application, chosen by port, pid or app name (from engine_list_instances). Other engine tools then talk to it. Not needed when only one application runs."},
				{"inputSchema", json::parse(R"({"type":"object","properties":{
					"port":{"type":"integer"},
					"pid":{"type":"integer"},
					"app":{"type":"string","description":"Executable name, for example Sandbox."}
				}})")},
			});
			tools.push_back({
				{"name", "engine_launch"},
				{"description", "Starts an application from the build output (Build/bin/<config>-windows-x86_64-x64/<app>/<app>.exe) in its project folder (Projects/<app> or Projects/Games/<app>; for <game>Editor the game's folder), waits until it accepts commands and connects to it. The application must already be built. It opens a window on the user's desktop and keeps running until engine_quit or the user closes it. It gets -noErrorDialogs: after a crash or a failed assert it ends without a dialog, and failed asserts are in its log in Debug/Logs."},
				{"inputSchema", json::parse(R"({"type":"object","properties":{
					"app":{"type":"string","description":"Any built executable, for example Sandbox, Editor, Game1 or Game1Editor (the editor with Game1's components and project)."},
					"config":{"type":"string","enum":["Debug","Release"],"description":"Default Release (profiling numbers of Debug builds are not representative)."},
					"args":{"type":"array","items":{"type":"string"},"description":"Extra launch arguments, for example [\"-noSound\"], [\"-stablePowerState\"] or, for an editor, [\"-project\", \"<path to a .rsproject file>\"]."},
					"waitSeconds":{"type":"integer","minimum":1,"description":"How long to wait for the application to start. Default 120."}
				},"required":["app"]})")},
			});
			tools.push_back({
				{"name", "engine_call"},
				{"description", "Runs any engine command by its engine name (for example \"profiler.stats\") with a params object. Use it for commands that are not listed as tools yet; engine_commands lists them."},
				{"inputSchema", json::parse(R"({"type":"object","properties":{
					"command":{"type":"string"},
					"params":{"type":"object"}
				},"required":["command"]})")},
			});
			tools.push_back({
				{"name", "engine_commands"},
				{"description", "Lists the commands of the connected application with their descriptions and parameter schemas."},
				{"inputSchema", { {"type", "object"}, {"properties", json::object()} }},
			});

			for (const json& command : m_Commands)
			{
				const std::string name = command.value("name", std::string());
				if (name.empty())
					continue;
				json schema = command.value("inputSchema", json::object());
				if (!schema.is_object())
					schema = json::object();
				if (!schema.contains("type"))
					schema["type"] = "object";
				tools.push_back({ {"name", ToolName(name)}, {"description", command.value("description", std::string())}, {"inputSchema", schema} });
			}
			return tools;
		}

		json CallTool(const std::string& name, const json& args)
		{
			try
			{
				if (name == "engine_list_instances")
					return ListInstances();
				if (name == "engine_connect")
					return Connect(args);
				if (name == "engine_launch")
					return Launch(args);
				if (name == "engine_commands")
				{
					if (std::string error; !EnsureConnected(error))
						return TextResult(error, true);
					RefreshCommands();
					return JsonResult({ {"connectedTo", m_Connection.GetInfo()}, {"commands", m_Commands} });
				}
				if (name == "engine_call")
				{
					const std::string command = args.value("command", std::string());
					if (command.empty())
						return TextResult("command is required.", true);
					return Forward(command, args.value("params", json::object()));
				}

				const auto findCommand = [&]() -> std::string
				{
					for (const json& command : m_Commands)
						if (ToolName(command.value("name", std::string())) == name)
							return command["name"].get<std::string>();
					return {};
				};
				std::string command = findCommand();
				if (command.empty() || m_RefreshPending)
				{
					// The tool may be new in the connected application, or the list was read while it started.
					if (std::string error; EnsureConnected(error))
					{
						RefreshCommands();
						command = findCommand();
					}
				}
				if (!command.empty())
					return Forward(command, args);
				return TextResult("Unknown tool '" + name + "'. Call engine_commands for the commands of the connected application.", true);
			}
			catch (const std::exception& e)
			{
				return TextResult(std::string("EngineMCP error: ") + e.what(), true);
			}
		}

		json ListInstances()
		{
			json list = json::array();
			for (json& instance : ProbeInstances())
			{
				instance["connected"] = m_Connection.IsOpen() && m_Connection.GetPort() == instance.value("port", 0);
				list.push_back(std::move(instance));
			}
			// The connected application answers the probe on a second connection, so it is listed too.
			if (list.empty())
				return JsonResult({ {"instances", list}, {"hint", "No application is running. Start one with engine_launch (the remote control is compiled out of Production builds and turned off by -noRemoteControl)."} });
			return JsonResult({ {"instances", list} });
		}

		bool ConnectTo(uint16_t port, std::string& error)
		{
			if (!m_Connection.Open(port, 2000, error))
				return false;
			Log(std::format("Connected to {} (pid {}) on port {}.", m_Connection.GetInfo().value("app", std::string("?")), m_Connection.GetInfo().value("pid", 0), port));
			RefreshCommands();
			return true;
		}

		json Connect(const json& args)
		{
			const std::vector<json> instances = ProbeInstances();
			std::vector<json> matches;
			for (const json& instance : instances)
			{
				if (args.contains("port") && instance.value("port", 0) != args["port"].get<int>())
					continue;
				if (args.contains("pid") && instance.value("pid", 0u) != args["pid"].get<uint32_t>())
					continue;
				if (args.contains("app") && _stricmp(instance.value("app", std::string()).c_str(), args["app"].get<std::string>().c_str()) != 0)
					continue;
				matches.push_back(instance);
			}
			if (matches.empty())
				return TextResult(std::format("No running application matches. Running: {}", json(instances).dump()), true);
			if (matches.size() > 1)
				return TextResult(std::format("{} applications match; pass port or pid: {}", matches.size(), json(matches).dump()), true);

			std::string error;
			if (!ConnectTo((uint16_t)matches[0]["port"].get<int>(), error))
				return TextResult("Could not connect: " + error, true);
			return JsonResult({ {"connectedTo", m_Connection.GetInfo()}, {"commands", CommandNames()} });
		}

		// Connects automatically when exactly one application runs.
		bool EnsureConnected(std::string& error)
		{
			if (m_Connection.CheckAlive())
				return true;
			const std::vector<json> instances = ProbeInstances();
			if (instances.empty())
			{
				error = "No engine application is running. Start one with engine_launch (for example app \"Sandbox\"), or ask the user to start it.";
				return false;
			}
			if (instances.size() > 1)
			{
				error = std::format("{} applications are running; choose one with engine_connect: {}", instances.size(), json(instances).dump());
				return false;
			}
			return ConnectTo((uint16_t)instances[0]["port"].get<int>(), error);
		}

		json Forward(const std::string& command, const json& params)
		{
			std::string error;
			if (!EnsureConnected(error))
				return TextResult(error, true);
			const uint32_t pid = m_Connection.GetInfo().value("pid", 0u);
			json result;
			if (!m_Connection.Call(command, params.is_object() ? params : json::object(), CallTimeoutMs, result, error))
			{
				if (!m_Connection.IsOpen())
					error += ". Call engine_list_instances to see what runs now. If the application crashed, the end of its log in Debug/Logs may say why.";
				return TextResult(command + ": " + error, true);
			}
			if (command == "engine.quit")
			{
				// Answer when the process is gone, so a following engine_list_instances or engine_launch sees it.
				m_Connection.Close();
				if (HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid))
				{
					result["exited"] = WaitForSingleObject(process, 15000) == WAIT_OBJECT_0;
					CloseHandle(process);
				}
				else
					result["exited"] = true;
			}
			return JsonResult(result);
		}

		// The application's project folder. For "<game>Editor" the game's, and the repository root if there is none.
		fs::path FindWorkingDir(const std::string& app) const
		{
			std::vector<fs::path> candidates = { m_Root / "Projects" / app, m_Root / "Projects" / "Games" / app };
			const std::string suffix = "Editor";
			if (app.size() > suffix.size() && app.ends_with(suffix))
				candidates.push_back(m_Root / "Projects" / "Games" / app.substr(0, app.size() - suffix.size()));
			for (const fs::path& candidate : candidates)
				if (fs::is_directory(candidate))
					return candidate;
			return m_Root;
		}

		json Launch(const json& args)
		{
			const std::string app = args.value("app", std::string());
			const std::string config = args.value("config", std::string("Release"));
			const int waitSeconds = args.value("waitSeconds", 120);
			if (app.empty())
				return TextResult("app is required.", true);
			if (config != "Debug" && config != "Release")
				return TextResult("config must be Debug or Release.", true);
			if (m_Root.empty())
				return TextResult("The repository root is unknown. Start EngineMCP with --root <path>.", true);

			const fs::path exe = m_Root / "Build" / "bin" / (config + "-windows-x86_64-x64") / app / (app + ".exe");
			if (!fs::exists(exe))
				return TextResult(std::format("{} does not exist. Build {} ({}) first.", exe.string(), app, config), true);
			const fs::path workingDir = FindWorkingDir(app);

			// Nobody may be there to click a dialog away, and the application would hang behind it.
			std::wstring commandLine = L"\"" + exe.wstring() + L"\" -noErrorDialogs";
			for (const json& arg : args.value("args", json::array()))
			{
				if (!arg.is_string())
					continue;
				const std::wstring w = Widen(arg.get<std::string>());
				commandLine += w.find_first_of(L" \t\"") == std::wstring::npos ? L" " + w : L" \"" + w + L"\"";
			}

			STARTUPINFOW startup = { sizeof(startup) };
			PROCESS_INFORMATION process = {};
			// No inherited handles: our stdout is the MCP channel. The application gets its own console for its log.
			if (!CreateProcessW(exe.c_str(), commandLine.data(), nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE, nullptr, workingDir.c_str(), &startup, &process))
				return TextResult(std::format("CreateProcess failed (error {}).", GetLastError()), true);
			CloseHandle(process.hThread);
			const uint32_t pid = process.dwProcessId;
			Log(std::format("Started {} (pid {}).", exe.string(), pid));

			const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(waitSeconds);
			while (std::chrono::steady_clock::now() < deadline)
			{
				if (!IsProcessAlive(process.hProcess))
				{
					DWORD exitCode = 0;
					GetExitCodeProcess(process.hProcess, &exitCode);
					CloseHandle(process.hProcess);
					return TextResult(std::format("{} exited during startup with code {} (0x{:X}). Its log is in Debug/Logs.", app, exitCode, exitCode), true);
				}
				for (const json& instance : ProbeInstances())
				{
					if (instance.value("pid", 0u) != pid || instance.value("frame", 0ull) == 0)
						continue; // Not this one, or still in its startup (commands are registered then).
					CloseHandle(process.hProcess);
					std::string error;
					if (!ConnectTo((uint16_t)instance["port"].get<int>(), error))
						return TextResult("Started, but could not connect: " + error, true);
					return JsonResult({ {"launched", true}, {"connectedTo", m_Connection.GetInfo()}, {"commands", CommandNames()},
						{"note", "The application answers commands from now on; its first frames may still be loading."} });
				}
				std::this_thread::sleep_for(std::chrono::milliseconds(250));
			}
			CloseHandle(process.hProcess);
			return TextResult(std::format("{} (pid {}) did not accept a connection within {} s. It may still be starting (try engine_list_instances), or it runs with -noRemoteControl.", app, pid, waitSeconds), true);
		}

		// ------------------------------------------------------ Command list ------------------------------------------------------
		json CommandNames() const
		{
			json names = json::array();
			for (const json& command : m_Commands)
				names.push_back(ToolName(command.value("name", std::string())));
			return names;
		}

		// Reads the command list of the connected application. Commands are registered while the application starts,
		// so the list is only taken once its main loop runs (frame > 0); until then it is read again on the next call.
		void RefreshCommands()
		{
			json result;
			std::string error;
			if (!m_Connection.Call("hello", { {"magic", RS::Remote::Magic}, {"version", RS::Remote::Version} }, 5000, result, error))
				return;
			m_RefreshPending = result.value("frame", 0ull) == 0;
			if (m_RefreshPending)
				return;
			if (!m_Connection.Call("commands.list", json::object(), 5000, result, error))
			{
				Log("commands.list failed: " + error);
				return;
			}
			json commands = result.value("commands", json::array());
			if (commands == m_Commands)
				return;
			m_Commands = std::move(commands);
			SaveCache();
			NotifyToolsChanged();
		}

		void LoadCache()
		{
			std::ifstream file(m_CachePath);
			if (!file)
				return;
			json cache = json::parse(file, nullptr, false);
			if (!cache.is_discarded() && cache.is_object() && cache.value("commands", json()).is_array())
				m_Commands = cache["commands"];
		}

		void SaveCache()
		{
			std::ofstream file(m_CachePath, std::ios::trunc);
			if (file)
				file << json{ {"commands", m_Commands} }.dump(1, '\t');
		}

		fs::path m_Root;
		fs::path m_CachePath;
		EngineConnection m_Connection;
		json m_Commands = json::array();
		bool m_Initialized = false;
		bool m_RefreshPending = false;
	};

	// <root>/Build/bin/<config>/EngineMCP/EngineMCP.exe -> <root>, if that folder has premake5.lua.
	fs::path FindRoot(int argc, char* argv[])
	{
		for (int i = 1; i + 1 < argc; ++i)
			if (std::string(argv[i]) == "--root")
				return fs::path(Widen(argv[i + 1]));
		wchar_t exePath[MAX_PATH] = {};
		GetModuleFileNameW(nullptr, exePath, MAX_PATH);
		fs::path dir = fs::path(exePath).parent_path();
		for (int i = 0; i < 6 && dir.has_parent_path(); ++i)
		{
			if (fs::exists(dir / "premake5.lua") && fs::is_directory(dir / "Projects"))
				return dir;
			dir = dir.parent_path();
		}
		return {};
	}
}

int main(int argc, char* argv[])
{
	// MCP messages are '\n' terminated; text mode would write "\r\n".
	_setmode(_fileno(stdout), _O_BINARY);
	_setmode(_fileno(stdin), _O_BINARY);

	WSADATA wsaData;
	if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0)
	{
		Log("WSAStartup failed.");
		return 1;
	}

	const fs::path root = FindRoot(argc, argv);
	Log(root.empty() ? "Repository root not found; engine_launch is unavailable (pass --root)." : "Repository root: " + root.string());

	Server server(root);
	server.Run();

	WSACleanup();
	return 0;
}
