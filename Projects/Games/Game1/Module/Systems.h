#pragma once

#include "ECS/System.h"

namespace Game1
{
	// Moves the player with the "Move" input action or to the mouse, except while it attacks or is dead.
	class PlayerSystem final : public RS::ECS::System
	{
	public:
		const char* GetName() const override { return "Game1 Player"; }
		RS::ECS::SystemPhase GetPhase() const override { return RS::ECS::SystemPhase::Early; }
		void Update(const RS::ECS::SystemContext& context) override;
	};

	// Moves what has a velocity. Per frame, so it is smooth at any frame rate.
	class MovementSystem final : public RS::ECS::System
	{
	public:
		const char* GetName() const override { return "Game1 Movement"; }
		void Update(const RS::ECS::SystemContext& context) override;
	};

	// Makes enemies, and removes what has left the spawner's circle.
	class SpawnerSystem final : public RS::ECS::System
	{
	public:
		const char* GetName() const override { return "Game1 Spawner"; }
		void FixedUpdate(const RS::ECS::SystemContext& context) override;
	};

	// What the player touches, its attacks, and picking up bits.
	class CombatSystem final : public RS::ECS::System
	{
	public:
		const char* GetName() const override { return "Game1 Combat"; }
		void FixedUpdate(const RS::ECS::SystemContext& context) override;
	};

	// The score, game over, and starting again.
	class HudSystem final : public RS::ECS::System
	{
	public:
		const char* GetName() const override { return "Game1 HUD"; }
		RS::ECS::SystemPhase GetPhase() const override { return RS::ECS::SystemPhase::Late; }
		void Update(const RS::ECS::SystemContext& context) override;
	};

	// Plays the music while the game runs.
	class MusicSystem final : public RS::ECS::System
	{
	public:
		const char* GetName() const override { return "Game1 Music"; }
		void OnStart(const RS::ECS::SystemContext& context) override;
		void OnStop(const RS::ECS::SystemContext& context) override;
		void Update(const RS::ECS::SystemContext& context) override;
		// The only way to notice that the game is paused.
		bool RunsWhileEditing() const override { return true; }

	private:
		bool m_IsStarted = false;
		bool m_IsPlaying = false;
	};
}
