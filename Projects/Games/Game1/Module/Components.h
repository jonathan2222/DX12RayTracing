#pragma once

#include "Types.h"
#include "Maths/GLMDefines.h"
#include "Scene/EntityRef.h"

#include <glm/glm.hpp>

#include <optional>
#include <string>
#include <vector>

/*
	Game1's components. Lengths are world units: the picture is 1080 high. What is not a field in Game1Module.cpp changes
	while the game runs and is not saved.
*/
namespace Game1
{
	// Follows the mouse or the "Move" input action, and attacks what it touches again and again.
	struct PlayerComponent
	{
		float attackInterval = 1.5f;	// Seconds from the end of an attack to the next one.
		float attackDuration = 0.4f;	// Seconds. The player stands still and is not drawn.
		float attackDamage = 50.f;
		float moveSpeed = 1400.f;		// World units per second. The mouse is not limited.
		RS::EntityRef killSound;		// Entities with a Sound. None of them has to exist. The player's own is for attacks.
		RS::EntityRef pickupSound;
		RS::EntityRef gameOverSound;

		bool isAttacking = false;
		float timer = 0.f;				// Since the last attack began or ended.
		std::optional<glm::vec2> mouse;	// Where it was in the picture. The player goes there only when it moves.
	};

	// Dead at 0.
	struct HealthComponent
	{
		float health = 100.f;
		float fullHealth = 100.f;		// Bits do not heal above it.
	};

	struct EnemyComponent
	{
		float attack = 10.f;			// What it costs the player to hit it without killing it.
		int32 bits = 5;					// How many it leaves when it dies.
		std::string bit = "Bit.prefab.json";
	};

	// Something to pick up.
	struct BitComponent
	{
		float heal = 1.f;
		float pickupSpeed = 60.f;		// It cannot be picked up while it is faster.
	};

	struct VelocityComponent
	{
		glm::vec2 velocity = glm::vec2(0.f);
		float friction = 0.f;			// The part of the velocity that is lost per second.
	};

	// Sends enemies past itself from a circle around it. What leaves the circle is removed.
	struct EnemySpawnerComponent
	{
		float startAfter = 0.f;			// Seconds.
		float interval = 1.f;			// Seconds.
		float finalInterval = 0.f;		// What the interval has become 'rampTime' seconds after the start. 0: it stays.
		float rampTime = 60.f;
		float distance = 1200.f;		// The circle's radius. It should be outside the picture.
		RS::EntityRef flyPast;			// What they fly past. None: the spawner.
		float aimRadius = 270.f;		// They fly towards a point this far from it.
		float speed = 216.f;
		std::vector<std::string> enemies;	// Prefabs. Each time one of them, at random.

		float age = 0.f;
		float timer = 0.f;
	};

	// What the HudSystem fills in. None of it has to exist.
	struct HudComponent
	{
		RS::EntityRef kills;			// Texts.
		RS::EntityRef health;
		RS::EntityRef bits;
		RS::EntityRef healthBar;
		RS::EntityRef gameOver;			// Shown when the player is dead.
		RS::EntityRef result;			// The texts there with the score and the best one.
		RS::EntityRef best;
	};

	// Where the buttons with the actions "Play" and "Menu" go. "Quit" ends the game, "Resume" goes on after a pause, and
	// "Music" and "Sounds" turn them on or off.
	struct MenuComponent
	{
		std::string playLevel;			// None: this level, from its beginning.
		std::string menuLevel;
		bool isPauseMenu = false;		// Its UI Element is shown while the game is paused, with the "Pause" input action.
		RS::EntityRef music;			// Texts. None of them has to exist.
		RS::EntityRef sounds;
		RS::EntityRef best;
	};

	// The player touches the entity, which is highlighted. Added and removed by the CombatSystem.
	struct TouchedComponent
	{
		glm::vec4 color = glm::vec4(1.f);	// The sprite's own.
	};

	// In the game state (RS::GameState).
	struct Score
	{
		uint32 kills = 0;
		uint32 bits = 0;
		bool isOver = false;			// The player is dead, and the best score is saved.
		bool isBest = false;			// Better than all before.
	};

	// What the player keeps, in the program's config.
	namespace Saved
	{
		uint32 GetBestKills();
		void SetBestKills(uint32 kills);
		bool IsMusicOn();
		void SetMusicOn(bool on);
		bool AreSoundsOn();
		void SetSoundsOn(bool on);
	}
}
