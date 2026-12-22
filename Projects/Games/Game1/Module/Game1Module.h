#pragma once

#include "Project/GameModule.h"

// Game1's code for levels made in the editor. Everything is in the namespace Game1, so names cannot collide with the
// current game's (Src/).
namespace Game1
{
	RS::GameModule& GetModule();
}
