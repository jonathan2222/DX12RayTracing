#include "PreCompiled.h"
#include "Core/Remote/RemoteControl.h"
#include "Core/CorePlatform.h"

#if RS_REMOTE_CONTROL_ENABLED

#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "Ws2_32.lib")

#include <atomic>
#include <filesystem>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace RS::RemoteControl
{
	namespace
	{
		using json = nlohmann::json;

		constexpr uint32 TestConnection = 0;	// Requests from ExecuteForTest. Real connections start at 1.

		struct Command
		{
			CommandDesc desc;
			json schema;
			Handler handler;
		};

		using Clock = std::chrono::steady_clock;

		struct Request
		{
			uint32 connection = 0;
			json id;
			std::string method;
			json params;
			Clock::time_point received = Clock::now();
		};

		struct Connection
		{
			uint32 id = 0;
			SOCKET socket = INVALID_SOCKET;
			std::string input;
			std::string output;
			bool greeted = false;	// "hello" was accepted.
			bool close = false;
		};

		struct Server
		{
			std::atomic<bool> running = false;
			SOCKET listenSocket = INVALID_SOCKET;
			uint16 port = 0;
			std::thread thread;
			bool wsaStarted = false;

			// Guarded by 'mutex': shared between the network thread and the main thread.
			std::mutex mutex;
			std::vector<Request> inbox;
			std::unordered_map<uint32, std::string> outbox;	// Responses the network thread has not taken yet.
			std::unordered_set<uint32> liveConnections;
			std::unordered_map<uint32, json> testResponses;

			std::mutex commandMutex;
			std::map<std::string, Command> commands;

			// Main thread only.
			std::vector<std::function<bool()>> tasks;
			std::atomic<uint64> frames = 0;

			// Static description of the process, filled by Init.
			json info;
		};

		Server& GetServer()
		{
			static Server s_Server;
			return s_Server;
		}

		std::string GetConfigName()
		{
#if defined(RS_CONFIG_DEBUG)
			return "Debug";
#elif defined(RS_CONFIG_RELEASE)
			return "Release";
#else
			return "Unknown";
#endif
		}

		json MakeInfo()
		{
			const std::filesystem::path executable = std::filesystem::path(CorePlatform::GetExecutablePath()).make_preferred();
			std::error_code ec;
			const std::filesystem::path cwd = std::filesystem::current_path(ec);
			return json{
				{"app", executable.stem().string()},
				{"pid", (uint32)GetCurrentProcessId()},
				{"exe", executable.string()},
				{"cwd", cwd.string()},
				{"config", GetConfigName()},
				{"protocolVersion", Remote::Version},
			};
		}

		json MakeHelloResult()
		{
			Server& server = GetServer();
			json result = server.info;
			result["port"] = server.port;
			result["frame"] = server.frames.load();
			return result;
		}

		json MakeCommandList()
		{
			Server& server = GetServer();
			json list = json::array();
			std::lock_guard lock(server.commandMutex);
			for (const auto& [name, command] : server.commands)
				list.push_back({ {"name", name}, {"description", command.desc.description}, {"inputSchema", command.schema} });
			return json{ {"commands", list} };
		}

		// The request id as text: a number or a string from the client.
		std::string IdText(const json& id)
		{
			return id.is_string() ? id.get<std::string>() : id.dump();
		}

		std::string ConnectionText(uint32 connection)
		{
			return connection == TestConnection ? std::string("test") : std::format("connection {}", connection);
		}

		// Longest params/result text the log shows; longer ones are cut and their full size is noted.
		constexpr size_t LogPreviewLength = 160;

		// A one-line, shortened preview of a JSON value for the log, after 'prefix': ' {"frames":10}' or ' {"timers":[{"na... (12.3 KB)'.
		// Empty for null or an empty object/array, so calls without params or results log no extra text.
		std::string LogPreview(const json& value, std::string_view prefix)
		{
			if (value.is_null() || ((value.is_object() || value.is_array()) && value.empty()))
				return {};
			std::string text = value.dump(-1, ' ', false, json::error_handler_t::replace);
			if (text.size() <= LogPreviewLength)
				return std::format("{}{}", prefix, text);
			const size_t size = text.size();
			size_t cut = LogPreviewLength;
			while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80)
				--cut; // Do not split a UTF-8 character.
			text.resize(cut);
			const std::string sizeText = size >= 1024 ? std::format("{:.1f} KB", size / 1024.0) : std::format("{} B", size);
			return std::format("{}{}... ({})", prefix, text, sizeText);
		}

		// The request's id and source, put at the end of each log line: '[id: 3, source: connection 1]'.
		std::string RequestTag(const json& id, uint32 connection)
		{
			return std::format("[id: {}, source: {}]", IdText(id), ConnectionText(connection));
		}

		void LogReceived(const std::string& method, const json& id, uint32 connection, const json& params)
		{
			RS_LOG_INFO("[RemoteControl] Received '{}'{} {}", method, LogPreview(params, " "), RequestTag(id, connection));
		}

		void LogAnswered(const std::string& method, const json& id, uint32 connection, Clock::time_point received, uint64 frames, const std::string* pError, const json& result = json())
		{
			const double ms = std::chrono::duration<double, std::milli>(Clock::now() - received).count();
			const std::string waited = frames > 0 ? std::format("{:.2f} ms, {} frames", ms, frames) : std::format("{:.2f} ms", ms);
			if (pError)
				RS_LOG_WARNING("[RemoteControl] Answered '{}' with an error after {}: {} {}", method, waited, *pError, RequestTag(id, connection));
			else
				RS_LOG_INFO("[RemoteControl] Answered '{}' after {}{} {}", method, waited, LogPreview(result, " -> "), RequestTag(id, connection));
		}

		void Send(uint32 connection, const json& message)
		{
			Server& server = GetServer();
			std::lock_guard lock(server.mutex);
			if (connection == TestConnection)
			{
				server.testResponses[(uint32)message.value("id", 0)] = message;
				return;
			}
			if (!server.liveConnections.contains(connection))
				return;
			// Invalid UTF-8 in a string (a file name, a timer name) must not throw on the main thread.
			server.outbox[connection] += message.dump(-1, ' ', false, json::error_handler_t::replace);
			server.outbox[connection] += '\n';
		}

		json MakeError(const json& id, const std::string& message)
		{
			return json{ {"id", id}, {"error", { {"message", message} }} };
		}

		// Methods answered without the main thread, so discovery works while the application is busy (loading).
		bool TryBuiltin(const std::string& method, json& outResult)
		{
			if (method == "hello")
			{
				outResult = MakeHelloResult();
				return true;
			}
			if (method == "commands.list")
			{
				outResult = MakeCommandList();
				return true;
			}
			return false;
		}

		void Dispatch(const Request& request)
		{
			Server& server = GetServer();
			json builtin;
			if (TryBuiltin(request.method, builtin))
			{
				Send(request.connection, json{ {"id", request.id}, {"result", builtin} });
				LogAnswered(request.method, request.id, request.connection, request.received, 0, nullptr, builtin);
				return;
			}

			Handler handler;
			{
				std::lock_guard lock(server.commandMutex);
				auto it = server.commands.find(request.method);
				if (it != server.commands.end())
					handler = it->second.handler;
			}

			Reply reply(request.connection, request.id, request.method, request.received);
			if (!handler)
			{
				reply.Error(std::format("Unknown command '{}'. Call commands.list for the available commands.", request.method));
				return;
			}
			try
			{
				handler(request.params.is_object() ? request.params : json::object(), reply);
			}
			catch (const std::exception& e)
			{
				reply.Error(std::format("{} failed: {}", request.method, e.what()));
			}
		}

		// ------------------------------------------------------ Network thread ------------------------------------------------------
		void CloseSocket(SOCKET& s)
		{
			if (s != INVALID_SOCKET)
			{
				closesocket(s);
				s = INVALID_SOCKET;
			}
		}

		// Handles one complete line from a client. Returns false to close the connection.
		bool OnLine(Connection& connection, const std::string& line)
		{
			Server& server = GetServer();
			if (line.empty() || line == "\r")
				return true;

			json message = json::parse(line, nullptr, false);
			if (message.is_discarded() || !message.is_object() || !message.contains("method") || !message["method"].is_string())
			{
				if (!connection.greeted)
					return false; // Not a client of ours (for example HTTP).
				connection.output += MakeError(nullptr, "Invalid request: expected {\"id\", \"method\", \"params\"}.").dump() + "\n";
				return true;
			}

			const json id = message.contains("id") ? message["id"] : json(nullptr);
			const std::string method = message["method"].get<std::string>();
			const json params = message.contains("params") ? message["params"] : json::object();

			if (!connection.greeted)
			{
				const bool valid = method == "hello" && params.is_object()
					&& params.value("magic", std::string()) == Remote::Magic
					&& params.value("version", 0u) == Remote::Version;
				if (!valid)
				{
					connection.output += MakeError(id, std::format("Expected hello with magic '{}' and version {}.", Remote::Magic, Remote::Version)).dump() + "\n";
					connection.close = true;
					return true;
				}
				connection.greeted = true;
			}

			const Clock::time_point received = Clock::now();
			LogReceived(method, id, connection.id, params);

			json builtin;
			if (TryBuiltin(method, builtin))
			{
				connection.output += json{ {"id", id}, {"result", builtin} }.dump(-1, ' ', false, json::error_handler_t::replace) + "\n";
				LogAnswered(method, id, connection.id, received, 0, nullptr, builtin);
				return true;
			}

			std::lock_guard lock(server.mutex);
			server.inbox.push_back(Request{ connection.id, id, method, params, received });
			return true;
		}

		void NetworkThread()
		{
			Server& server = GetServer();
			std::vector<Connection> connections;
			uint32 nextId = 1;
			char buffer[64 * 1024];

			auto closeConnection = [&](Connection& c)
			{
				CloseSocket(c.socket);
				std::lock_guard lock(server.mutex);
				server.liveConnections.erase(c.id);
				server.outbox.erase(c.id);
			};

			while (server.running.load())
			{
				// Take the responses the main thread queued.
				{
					std::lock_guard lock(server.mutex);
					for (Connection& c : connections)
					{
						auto it = server.outbox.find(c.id);
						if (it != server.outbox.end() && !it->second.empty())
						{
							c.output += it->second;
							it->second.clear();
						}
					}
				}

				fd_set readSet;
				fd_set writeSet;
				FD_ZERO(&readSet);
				FD_ZERO(&writeSet);
				FD_SET(server.listenSocket, &readSet);
				for (const Connection& c : connections)
				{
					if (connections.size() < FD_SETSIZE)
						FD_SET(c.socket, &readSet);
					if (!c.output.empty())
						FD_SET(c.socket, &writeSet);
				}

				timeval timeout = { 0, 5000 }; // 5 ms: also the latency for responses queued by the main thread.
				const int ready = select(0, &readSet, &writeSet, nullptr, &timeout);
				if (ready == SOCKET_ERROR)
				{
					std::this_thread::sleep_for(std::chrono::milliseconds(5));
					continue;
				}

				if (FD_ISSET(server.listenSocket, &readSet))
				{
					SOCKET s = accept(server.listenSocket, nullptr, nullptr);
					if (s != INVALID_SOCKET)
					{
						u_long nonBlocking = 1;
						ioctlsocket(s, FIONBIO, &nonBlocking);
						BOOL noDelay = TRUE;
						setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&noDelay, sizeof(noDelay));
						Connection c;
						c.id = nextId++;
						c.socket = s;
						{
							std::lock_guard lock(server.mutex);
							server.liveConnections.insert(c.id);
						}
						connections.push_back(std::move(c));
					}
				}

				for (Connection& c : connections)
				{
					if (c.socket == INVALID_SOCKET)
						continue;

					if (FD_ISSET(c.socket, &readSet))
					{
						const int received = recv(c.socket, buffer, sizeof(buffer), 0);
						if (received <= 0)
						{
							if (received == 0 || WSAGetLastError() != WSAEWOULDBLOCK)
							{
								closeConnection(c);
								continue;
							}
						}
						else
						{
							c.input.append(buffer, (size_t)received);
							size_t start = 0;
							size_t end;
							bool keep = true;
							while (keep && (end = c.input.find('\n', start)) != std::string::npos)
							{
								keep = OnLine(c, c.input.substr(start, end - start));
								start = end + 1;
							}
							c.input.erase(0, start);
							if (!keep || c.input.size() > Remote::MaxLineBytes)
							{
								closeConnection(c);
								continue;
							}
						}
					}

					if (!c.output.empty())
					{
						const int sent = send(c.socket, c.output.data(), (int)std::min<size_t>(c.output.size(), 1u << 20), 0);
						if (sent > 0)
							c.output.erase(0, (size_t)sent);
						else if (sent == SOCKET_ERROR && WSAGetLastError() != WSAEWOULDBLOCK)
						{
							closeConnection(c);
							continue;
						}
					}

					if (c.close && c.output.empty())
						closeConnection(c);
				}

				std::erase_if(connections, [](const Connection& c) { return c.socket == INVALID_SOCKET; });
			}

			for (Connection& c : connections)
				closeConnection(c);
		}

		bool TryListen(uint16 port)
		{
			Server& server = GetServer();
			SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
			if (s == INVALID_SOCKET)
				return false;
			// No other socket may share the port, so two instances never answer on the same one.
			BOOL exclusive = TRUE;
			setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&exclusive, sizeof(exclusive));

			sockaddr_in address = {};
			address.sin_family = AF_INET;
			address.sin_port = htons(port);
			address.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // Never reachable from other machines.
			if (bind(s, (sockaddr*)&address, sizeof(address)) == SOCKET_ERROR || listen(s, 8) == SOCKET_ERROR)
			{
				closesocket(s);
				return false;
			}
			u_long nonBlocking = 1;
			ioctlsocket(s, FIONBIO, &nonBlocking);
			server.listenSocket = s;
			server.port = port;
			return true;
		}
	}

	// ========================================================== Reply ==========================================================
	struct Reply::State
	{
		uint32 connection = 0;
		json id;
		std::string method;
		Clock::time_point received;
		uint64 firstFrame = 0;		// Update count when the command started, to log how many frames it took.
		std::atomic<bool> done = false;
	};

	Reply::Reply(uint32 connection, nlohmann::json id, std::string method, std::chrono::steady_clock::time_point received) : m_pState(std::make_shared<State>())
	{
		m_pState->connection = connection;
		m_pState->id = std::move(id);
		m_pState->method = std::move(method);
		m_pState->received = received;
		m_pState->firstFrame = GetServer().frames.load();
	}

	void Reply::Ok(const nlohmann::json& result)
	{
		if (!m_pState || m_pState->done.exchange(true))
			return;
		Send(m_pState->connection, json{ {"id", m_pState->id}, {"result", result} });
		LogAnswered(m_pState->method, m_pState->id, m_pState->connection, m_pState->received, GetServer().frames.load() - m_pState->firstFrame, nullptr, result);
	}

	void Reply::Error(const std::string& message)
	{
		if (!m_pState || m_pState->done.exchange(true))
			return;
		Send(m_pState->connection, MakeError(m_pState->id, message));
		LogAnswered(m_pState->method, m_pState->id, m_pState->connection, m_pState->received, GetServer().frames.load() - m_pState->firstFrame, &message);
	}

	bool Reply::IsDone() const
	{
		return m_pState && m_pState->done.load();
	}

	// ========================================================== Server ==========================================================
	bool Init(uint16 port)
	{
		Server& server = GetServer();
		if (server.running.load())
			return true;

		server.info = MakeInfo();
		server.frames = 0;

		WSADATA wsaData;
		if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0)
		{
			RS_LOG_ERROR("[RemoteControl] WSAStartup failed.");
			return false;
		}
		server.wsaStarted = true;

		bool listening = false;
		if (port != 0)
			listening = TryListen(port);
		else
			for (uint16 i = 0; i < Remote::PortCount && !listening; ++i)
				listening = TryListen((uint16)(Remote::DefaultPortFirst + i));

		if (!listening)
		{
			if (port != 0)
				RS_LOG_WARNING("[RemoteControl] Could not listen on port {}. Remote control is off.", port);
			else
				RS_LOG_WARNING("[RemoteControl] Ports {}-{} are all in use. Remote control is off.", Remote::DefaultPortFirst, Remote::DefaultPortFirst + Remote::PortCount - 1);
			WSACleanup();
			server.wsaStarted = false;
			return false;
		}

		server.running = true;
		server.thread = std::thread([]()
			{
				SetThreadDescription(GetCurrentThread(), L"RemoteControl");
				NetworkThread();
			});
		RS_LOG_INFO("[RemoteControl] Listening on 127.0.0.1:{} (EngineMCP).", server.port);
		return true;
	}

	void Release()
	{
		Server& server = GetServer();
		if (server.running.load())
		{
			// Let the network thread send the last responses (engine.quit answers right before the application exits).
			for (int i = 0; i < 40; ++i)
			{
				bool pending = false;
				{
					std::lock_guard lock(server.mutex);
					for (const auto& [connection, text] : server.outbox)
						pending |= !text.empty();
				}
				if (!pending)
					break;
				std::this_thread::sleep_for(std::chrono::milliseconds(5));
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
		}
		if (server.running.exchange(false) && server.thread.joinable())
			server.thread.join();
		CloseSocket(server.listenSocket);
		if (server.wsaStarted)
		{
			WSACleanup();
			server.wsaStarted = false;
		}
		std::lock_guard lock(server.mutex);
		server.inbox.clear();
		server.outbox.clear();
		server.liveConnections.clear();
		server.tasks.clear();
		server.port = 0;
	}

	bool IsRunning()
	{
		return GetServer().running.load();
	}

	uint16 GetPort()
	{
		return GetServer().port;
	}

	void Update()
	{
		Server& server = GetServer();

		std::vector<Request> requests;
		{
			std::lock_guard lock(server.mutex);
			requests.swap(server.inbox);
		}
		for (const Request& request : requests)
			Dispatch(request);

		if (!server.tasks.empty())
		{
			// Tasks may add tasks.
			std::vector<std::function<bool()>> tasks;
			tasks.swap(server.tasks);
			for (auto& task : tasks)
			{
				bool done = true;
				try
				{
					done = task();
				}
				catch (const std::exception& e)
				{
					RS_LOG_ERROR("[RemoteControl] A frame task threw: {}", e.what());
				}
				if (!done)
					server.tasks.push_back(std::move(task));
			}
		}

		server.frames++;
	}

	void RegisterCommand(const CommandDesc& desc, Handler handler)
	{
		Server& server = GetServer();
		json schema = json::parse(desc.inputSchema, nullptr, false);
		RS_ASSERT(!schema.is_discarded() && schema.is_object(), "The input schema of remote command '{}' is not a JSON object.", desc.name);
		if (schema.is_discarded() || !schema.is_object())
			schema = json{ {"type", "object"} };
		std::lock_guard lock(server.commandMutex);
		server.commands[desc.name] = Command{ desc, std::move(schema), std::move(handler) };
	}

	void UnregisterCommand(const std::string& name)
	{
		Server& server = GetServer();
		std::lock_guard lock(server.commandMutex);
		server.commands.erase(name);
	}

	void AddFrameTask(std::function<bool()> task)
	{
		GetServer().tasks.push_back(std::move(task));
	}

	uint64 GetFrameCount()
	{
		return GetServer().frames.load();
	}

	nlohmann::json ExecuteForTest(const std::string& method, const nlohmann::json& params, uint32 maxFrames, const std::function<void()>& onFrame)
	{
		Server& server = GetServer();
		static uint32 s_NextId = 1;
		const uint32 id = s_NextId++;
		LogReceived(method, id, TestConnection, params);
		Dispatch(Request{ TestConnection, id, method, params });
		for (uint32 i = 0; i <= maxFrames; ++i)
		{
			{
				std::lock_guard lock(server.mutex);
				auto it = server.testResponses.find(id);
				if (it != server.testResponses.end())
				{
					json response = std::move(it->second);
					server.testResponses.erase(it);
					return response;
				}
			}
			if (i < maxFrames)
			{
				if (onFrame)
					onFrame();
				Update();
			}
		}
		return MakeError(id, "No response (timeout).");
	}
}

#else // RS_REMOTE_CONTROL_ENABLED

namespace RS::RemoteControl
{
	Reply::Reply(uint32, nlohmann::json, std::string, std::chrono::steady_clock::time_point) {}
	void Reply::Ok(const nlohmann::json&) {}
	void Reply::Error(const std::string&) {}
	bool Reply::IsDone() const { return true; }
	bool Init(uint16) { return false; }
	void Release() {}
	bool IsRunning() { return false; }
	uint16 GetPort() { return 0; }
	void Update() {}
	void RegisterCommand(const CommandDesc&, Handler) {}
	void UnregisterCommand(const std::string&) {}
	void AddFrameTask(std::function<bool()>) {}
	uint64 GetFrameCount() { return 0; }
	nlohmann::json ExecuteForTest(const std::string&, const nlohmann::json&, uint32, const std::function<void()>&) { return {}; }
}

#endif // RS_REMOTE_CONTROL_ENABLED
