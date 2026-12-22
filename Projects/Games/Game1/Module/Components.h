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

		bool isAttacking = false;
		float timer = 0.f;				// Since the last attack began or ended.
		std::optional<glm::vec2> mouse;	// Where it was in the picture. The player goes there only when it moves.
	};

	// Dead at 0.
	struct HealthComponent
	{
		float health = 100.f;
	};

	struct EnemyComponent
	{
		float attack = 10.f;			// What it costs the player to hit it.
		int32 bits = 5;					// How many it leaves when it dies.
	};

	// Something to pick up.
	struct BitComponent
	{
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
		float interval = 1.f;			// Seconds.
		float distance = 1200.f;		// The circle's radius. It should be outside the picture.
		RS::EntityRef flyPast;			// What they fly past. None: the spawner.
		float aimRadius = 270.f;		// They fly towards a point this far from it.
		float speed = 216.f;
		std::vector<std::string> enemies;	// Prefabs. Each time one of them, at random.

		float timer = 0.f;
	};

	// What the HudSystem fills in. None of it has to exist.
	struct HudComponent
	{
		RS::EntityRef kills;			// Texts.
		RS::EntityRef health;
		RS::EntityRef bits;
		RS::EntityRef healthBar;
		float fullHealth = 100.f;
		RS::EntityRef gameOver;			// Shown when the player is dead.
		RS::EntityRef result;			// The text there with the score.
	};

	// Where the buttons with the actions "Play" and "Menu" go. "Quit" ends the game.
	struct MenuComponent
	{
		std::string playLevel;			// None: this level, from its beginning.
		std::string menuLevel;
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
	};
}
