#pragma once

/*
	Remote control: lets tools outside the process (the EngineMCP bridge, so AI agents) run engine commands.

	A background thread accepts connections on 127.0.0.1 and reads requests (see RemoteProtocol.h). Commands run on
	the main thread in RemoteControl::Update, which EngineLoop calls once per frame after the profiler's EndFrame, so a
	command may touch any engine state.

	Adding a command
		RemoteControl::RegisterCommand({
			"render.set_vsync",										// Name: "<feature>.<action>", lower case.
			"Turns vsync on or off.",								// Shown to the agent as the tool description.
			R"({"type":"object","properties":{"on":{"type":"boolean"}},"required":["on"]})"	// JSON Schema of the params.
		}, [](const nlohmann::json& params, RemoteControl::Reply reply)
		{
			SetVSync(params.at("on").get<bool>());
			reply.Ok({ {"vsync", params["on"]} });
		});

	The EngineMCP bridge lists the commands when it connects and offers each one as an MCP tool ("." becomes "_"), so a
	new command needs no change in the bridge.

	A command may answer later: keep the Reply (it is copyable) and call Ok/Error in a later frame, for example from a
	task added with AddFrameTask. Exceptions thrown by a handler (nlohmann::json type errors included) become an error
	reply.

	Every request is logged when it arrives and when its answer is sent (the command name, not the data).

	Compiled out in Production. Disabled at runtime with -noRemoteControl.
*/

#include "Core/Remote/RemoteProtocol.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <functional>
#include <string>

#if defined(RS_CONFIG_PRODUCTION)
	#define RS_REMOTE_CONTROL_ENABLED 0
#else
	#define RS_REMOTE_CONTROL_ENABLED 1
#endif

namespace RS::RemoteControl
{
	struct CommandDesc
	{
		std::string name;
		std::string description;
		std::string inputSchema = R"({"type":"object","properties":{}})";	// JSON Schema text.
	};

	// The answer to one request. Copyable; the first Ok or Error is sent, later calls are ignored. A reply whose
	// connection closed is dropped. Sending it logs the command name and how long it took since it was received.
	class Reply
	{
	public:
		Reply() = default;
		Reply(uint32 connection, nlohmann::json id, std::string method = {}, std::chrono::steady_clock::time_point received = std::chrono::steady_clock::now());

		void Ok(const nlohmann::json& result = nlohmann::json::object());
		void Error(const std::string& message);
		bool IsDone() const;

	private:
		struct State;
		std::shared_ptr<State> m_pState;
	};

	using Handler = std::function<void(const nlohmann::json& params, Reply reply)>;

	// Starts listening. 'port' 0 = the first free port of the default range. Returns false if no port could be opened.
	bool Init(uint16 port = 0);
	void Release();
	bool IsRunning();
	uint16 GetPort();

	// Runs the pending requests and frame tasks. Main thread, once per frame.
	void Update();

	// Registers a command. Replaces a command with the same name. Thread safe, may be called before Init.
	void RegisterCommand(const CommandDesc& desc, Handler handler);
	void UnregisterCommand(const std::string& name);

	// Runs 'task' at the end of every frame (in Update) until it returns true. Main thread only.
	void AddFrameTask(std::function<bool()> task);

	// Number of Update calls since Init.
	uint64 GetFrameCount();

	// Runs a request without a socket and returns the response object ({"id", "result"} or {"id", "error"}). Until the
	// command answers it calls 'onFrame' and then Update, at most 'maxFrames' times. For tests.
	nlohmann::json ExecuteForTest(const std::string& method, const nlohmann::json& params = nlohmann::json::object(), uint32 maxFrames = 1000, const std::function<void()>& onFrame = {});
}
