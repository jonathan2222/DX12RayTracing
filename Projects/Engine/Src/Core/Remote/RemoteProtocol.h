#pragma once

/*
	Wire protocol of the engine remote control. Shared by the engine (RemoteControl.cpp) and the EngineMCP bridge
	(Tools/EngineMCP), so this header must not depend on anything in the engine.

	Transport
		TCP on 127.0.0.1 only. A running application listens on the first free port in
		[DefaultPortFirst, DefaultPortFirst + PortCount), or on the port given with -remoteControlPort.
		Clients find instances by probing that range.

	Messages
		One JSON object per line (UTF-8, '\n' terminated).
		Request:   {"id": <number>, "method": "<name>", "params": {...}}
		Response:  {"id": <number>, "result": <any>}
		       or  {"id": <number>, "error": {"message": "<text>"}}

	Handshake
		The first request of a connection must be "hello" with params {"magic": Magic, "version": Version}.
		Anything else closes the connection. This keeps stray clients (for example a browser sending HTTP to the
		port) out. The result describes the instance: app, pid, exe, cwd, config, protocolVersion, frame.

	Built-in methods
		hello				See above.
		commands.list		{"commands": [{"name", "description", "inputSchema"}]}. inputSchema is a JSON Schema object.
		Every other method is a command registered with RemoteControl::RegisterCommand.
*/

#include <cstdint>

namespace RS::Remote
{
	constexpr const char* Magic = "RSEngineRemote";
	constexpr uint32_t Version = 1;

	constexpr uint16_t DefaultPortFirst = 47600;
	constexpr uint16_t PortCount = 16;

	// Lines longer than this close the connection.
	constexpr uint32_t MaxLineBytes = 4u << 20;
}
