#pragma once

#include "ECS/System.h"

#include <functional>
#include <memory>
#include <typeindex>

namespace RS
{
	/*
		The systems every level gets: the engine's, then the game module's (GameModule::RegisterSystems). Each Level makes
		its own, so a system's members start over when a level is loaded.

			SystemRegistry::Register<EnemySystem>();

		Levels that already exist do not get a system that is registered later.
	*/
	class SystemRegistry
	{
	public:
		using Factory = std::function<std::unique_ptr<ECS::System>()>;

		// Systems of the same phase run in the order they were registered. Registering a type again does nothing.
		template<typename T>
		static void Register()
		{
			Register(typeid(T), []() -> std::unique_ptr<ECS::System> { return std::make_unique<T>(); });
		}

		// Adds one of each to 'scheduler'.
		static void AddSystems(ECS::SystemScheduler& scheduler);
		// Forgets every system but the engine's.
		static void Reset();

	private:
		static void Register(std::type_index type, Factory factory);
	};
}
