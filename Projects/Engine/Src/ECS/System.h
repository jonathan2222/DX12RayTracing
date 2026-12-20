#pragma once

#include "ECS/Registry.h"

#include <memory>
#include <string>
#include <vector>

namespace RS::ECS
{
	struct SystemContext
	{
		Registry&	registry;
		float		deltaTime = 0.f;	// Seconds.
		bool		isPlaying = false;	// False while editing a level in the editor.
	};

	/*
		Logic that runs over the components of a registry, once per update. Systems hold no entity data themselves.

			class GravitySystem : public ECS::System
			{
			public:
				const char* GetName() const override { return "Gravity"; }
				void Update(const ECS::SystemContext& ctx) override
				{
					ctx.registry.Each<Velocity>([&](ECS::Entity, Velocity& v) { v.y -= 9.82f * ctx.deltaTime; });
				}
			};
	*/
	class System
	{
	public:
		virtual ~System() = default;

		virtual const char* GetName() const = 0;
		virtual void Update(const SystemContext& context) = 0;

		// Systems that keep derived data in step with what is edited (transforms, bounds) also run while editing.
		// Game logic should not.
		virtual bool RunsWhileEditing() const { return false; }

		bool IsEnabled() const { return m_Enabled; }
		void SetEnabled(bool enabled) { m_Enabled = enabled; }

	private:
		bool m_Enabled = true;
	};

	// Runs systems in the order they were added.
	class SystemScheduler
	{
	public:
		template<typename T, typename... Args>
		T& Add(Args&&... args)
		{
			m_Systems.push_back(std::make_unique<T>(std::forward<Args>(args)...));
			return static_cast<T&>(*m_Systems.back());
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

		void Update(const SystemContext& context)
		{
			for (std::unique_ptr<System>& pSystem : m_Systems)
			{
				if (pSystem->IsEnabled() && (context.isPlaying || pSystem->RunsWhileEditing()))
					pSystem->Update(context);
			}
		}

		const std::vector<std::unique_ptr<System>>& GetSystems() const { return m_Systems; }

	private:
		std::vector<std::unique_ptr<System>> m_Systems;
	};
}
