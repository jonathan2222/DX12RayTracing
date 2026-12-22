#include "PreCompiled.h"
#include "Physics/PhysicsSystem.h"

#include "Profiler/Profiler.h"
#include "Scene/Level.h"
#include "Scene/Systems.h"

namespace RS
{
	void PhysicsSystem::OnStart(const ECS::SystemContext& context)
	{
		m_pWorld = std::make_unique<PhysicsWorld>(*context.pLevel);
		m_pWorld->Sync(0.f);
		m_IsFirstUpdate = true;
	}

	void PhysicsSystem::OnStop(const ECS::SystemContext& context)
	{
		m_pWorld.reset();
		PhysicsWorld::ClearInterpolation(*context.pLevel);
	}

	void PhysicsSystem::FixedUpdate(const ECS::SystemContext& context)
	{
		RS_PROFILE_SCOPE_G("Physics", "Step", 0);
		if (m_IsFirstUpdate) // What the game's systems moved in OnStart.
			TransformSystem().Update(context);
		m_IsFirstUpdate = false;
		if (m_pWorld)
			m_pWorld->Step(context.deltaTime);
	}

	PhysicsWorld& PhysicsSystem::GetWorld(Level& level)
	{
		PhysicsSystem* pSystem = level.GetSystems().Get<PhysicsSystem>();
		if (!pSystem)
			throw std::runtime_error("The level has no PhysicsSystem.");
		if (!pSystem->m_pWorld)
			pSystem->m_pWorld = std::make_unique<PhysicsWorld>(level);
		return *pSystem->m_pWorld;
	}

	void PhysicsInterpolationSystem::Update(const ECS::SystemContext& context)
	{
		if (!context.pLevel)
			return;
		if (context.isPlaying)
			PhysicsSystem::GetWorld(context).Interpolate(context.fixedFraction);
		else
			PhysicsWorld::ClearInterpolation(*context.pLevel);
	}
}
