#pragma once

// The data of GAME_NAME's entities. What it does is in Systems.h.
namespace GAME_NAME
{
	// Moves with the input action "Move".
	struct PlayerComponent
	{
		float speed = 500.f;	// World units per second. The picture is 1080 high.
	};
}
