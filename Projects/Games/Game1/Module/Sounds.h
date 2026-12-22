#pragma once

namespace RS { class Sound; }

// Game1's sounds. Loaded the first time they are used, and kept until the program ends (AudioSystem deletes them). Null
// without an audio system, as in the unit tests.
namespace Game1::Sounds
{
	RS::Sound* GetMusic();
	RS::Sound* GetAttack();
}
