#pragma once

#include "ECS/System.h"
#include "Physics/PhysicsWorld.h"

namespace RS
{
	// Has the level's colliders and rigid bodies collide (Physics/PhysicsWorld.h). In a fixed update it comes before the systems
	// of the game, so they see where everything is now, and what they change is used in the next one.
	class PhysicsSystem : public ECS::System
	{
	public:
		const char* GetName() const override { return "Physics"; }
		void OnStart(const ECS::SystemContext& context) override;
		void OnStop(const ECS::SystemContext& context) override;
		void FixedUpdate(const ECS::SystemContext& context) override;

		// The physics of the level while it plays, from the OnStart of the game's systems on. Before and after, one without bodies.
		static PhysicsWorld& GetWorld(Level& level);
		static PhysicsWorld& GetWorld(const ECS::SystemContext& context) { return GetWorld(*context.pLevel); }

	private:
		std::unique_ptr<PhysicsWorld> m_pWorld;
		bool m_IsFirstUpdate = true;
	};

	// Has what physics moves drawn between two fixed updates (RenderTransformComponent), so it moves evenly at any frame rate.
	class PhysicsInterpolationSystem : public ECS::System
	{
	public:
		const char* GetName() const override { return "Physics Interpolation"; }
		ECS::SystemPhase GetPhase() const override { return ECS::SystemPhase::Late; }
		bool RunsWhileEditing() const override { return true; } // Also while paused: then everything is drawn where it is.
		void Update(const ECS::SystemContext& context) override;
	};
}
