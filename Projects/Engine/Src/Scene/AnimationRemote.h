#pragma once

// The animation.* remote commands (see Core/Remote/RemoteControl.h): what entities with an Animator play.
namespace RS::AnimationRemote
{
	void RegisterCommands();
	void UnregisterCommands();
}
