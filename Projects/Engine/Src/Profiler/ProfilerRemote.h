#pragma once

/*
	profiler.* commands of the remote control (Core/Remote/RemoteControl.h), so agents can drive the profiler through
	the EngineMCP bridge. Registered by Profiler::Init (ProfilerDesc::registerRemoteCommands). Docs/EngineMCP.md lists
	the commands.
*/

#include "Profiler/Profiler.h"

#if RS_PROFILER_ENABLED

namespace RS::Profiler
{
	void RegisterRemoteCommands();
}

#endif // RS_PROFILER_ENABLED
