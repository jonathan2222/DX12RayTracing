#pragma once

// The physics.* remote commands (see Core/Remote/RemoteControl.h): what physics makes of the level that plays.
namespace RS::PhysicsRemote
{
	void RegisterCommands();
	void UnregisterCommands();
}
