#pragma once

#include "Types.h"

namespace Game1
{
	struct PlayerComponent
	{
		float speed = 10.f;		// World units per second.
		int32 maxHealth = 100;
	};
}
