#pragma once

#include "ECS/Registry.h"

#include <memory>
#include <string>
#include <vector>

namespace RS
{
	class Level;
}

namespace RS::ECS
{
	// When in an update a system runs. Changes made with LevelCommands are applied after each phase.
	enum class SystemPhase : uint8
	{
		Early,		// Before the game logic: reading input, timers.
		Default,	// Game logic and physics.
		Transform,	// World transforms are computed (TransformSystem).
		Late,		// What needs final world transforms, such as a camera that follows the player. A system that moves an
					// entity here calls TransformSystem::UpdateSubtree itself.
		Count
	};

	struct SystemContext
	{
		Registry&	registry;
		float		deltaTime = 0.f;	// Seconds.
		bool		isPlaying = false;	// False while editing a level in the editor, and while paused.
		Level*		pLevel = nullptr;	// The level being updated. Null only for a scheduler used without one.
		float		fixedFraction = 1.f;	// In Update: how far this frame is between the last fixed update (0) and the next (1).
		float		frameTime = 0.f;	// In Update: as deltaTime, but it goes on while the game's time is stopped
										// (SceneManager::SetTimeStopped). For menus.
	};

	/*
		Logic that runs over the components of a registry. Systems hold no entity data themselves. Register them in
		GameModule::RegisterSystems (Scene/SystemRegistry.h) to have them in every level.

			class GravitySystem : public ECS::System
			{
			public:
				const char* GetName() const override { return "Gravity"; }
				void FixedUpdate(const ECS::SystemContext& ctx) override
				{
					ctx.registry.Each<Velocity>([&](ECS::Entity, Velocity& v) { v.y -= 9.82f * ctx.deltaTime; });
				}
			};

		Create and destroy entities, and add and remove components, through context.pLevel->GetCommands().
	*/
	class System
	{
	public:
		virtual ~System() = default;

		virtual const char* GetName() const = 0;
		virtual SystemPhase GetPhase() const { return SystemPhase::Default; }

		// Play starts, or the level is entered while playing. Before the first update.
		virtual void OnStart(const SystemContext& context) { RS_UNUSED(context); }
		// Play stops, or the level is left while playing. Systems are stopped in reverse order.
		virtual void OnStop(const SystemContext& context) { RS_UNUSED(context); }

		// Game rules and physics. Called at a fixed rate, so zero or more times per frame, and only while playing.
		virtual void FixedUpdate(const SystemContext& context) { RS_UNUSED(context); }
		// Input, cameras and visuals. Called once per frame.
		virtual void Update(const SystemContext& context) { RS_UNUSED(context); }

		// Systems that keep derived data in step with what is edited (transforms, bounds) also have their Update run while editing.
		// Game logic should not.
		virtual bool RunsWhileEditing() const { return false; }

		bool IsEnabled() const { return m_Enabled; }
		void SetEnabled(bool enabled) { m_Enabled = enabled; }

	private:
		bool m_Enabled = true;
	};

	// Runs systems by phase, and in the order they were added within a phase.
	class SystemScheduler
	{
	public:
		template<typename T, typename... Args>
		T& Add(Args&&... args)
		{
			auto pSystem = std::make_unique<T>(std::forward<Args>(args)...);
			T& system = *pSystem;
			Add(std::unique_ptr<System>(std::move(pSystem)));
			return system;
		}

		void Add(std::unique_ptr<System> pSystem)
		{
			auto it = m_Systems.begin();
			while (it != m_Systems.end() && (*it)->GetPhase() <= pSystem->GetPhase())
				++it;
			m_Systems.insert(it, std::move(pSystem));
		}

		template<typename T>
		T* Get()
		{
			for (std::unique_ptr<System>& pSystem : m_Systems)
			{
				if (T* pTyped = dynamic_cast<T*>(pSystem.get()))
					return pTyped;
			}
			return nullptr;
		}

		void Start(const SystemContext& context)
		{
			for (std::unique_ptr<System>& pSystem : m_Systems)
				pSystem->OnStart(context);
		}

		void Stop(const SystemContext& context)
		{
			for (size_t i = m_Systems.size(); i-- > 0;)
				m_Systems[i]->OnStop(context);
		}

		// Runs one phase. Does nothing while editing.
		void FixedUpdate(const SystemContext& context, SystemPhase phase)
		{
			for (std::unique_ptr<System>& pSystem : m_Systems)
			{
				if (pSystem->GetPhase() == phase && pSystem->IsEnabled() && context.isPlaying)
					pSystem->FixedUpdate(context);
			}
		}

		// Runs one phase.
		void Update(const SystemContext& context, SystemPhase phase)
		{
			for (std::unique_ptr<System>& pSystem : m_Systems)
			{
				if (pSystem->GetPhase() == phase && pSystem->IsEnabled() && (context.isPlaying || pSystem->RunsWhileEditing()))
					pSystem->Update(context);
			}
		}

		// Runs every phase.
		void Update(const SystemContext& context)
		{
			for (uint8 phase = 0; phase < (uint8)SystemPhase::Count; ++phase)
				Update(context, (SystemPhase)phase);
		}

		// In the order they run.
		const std::vector<std::unique_ptr<System>>& GetSystems() const { return m_Systems; }

	private:
		std::vector<std::unique_ptr<System>> m_Systems;
	};
}
