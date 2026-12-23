#include "PreCompiled.h"
#include "Scene/SystemRegistry.h"

#include "Audio/SoundSystem.h"
#include "Physics/PhysicsSystem.h"
#include "Scene/AnimationSystem.h"
#include "Scene/Systems.h"
#include "Scene/UISystem.h"

#include <vector>

namespace RS
{
	namespace
	{
		struct Entry
		{
			std::type_index			type;
			SystemRegistry::Factory	factory;
		};

		std::vector<Entry> MakeEngineEntries()
		{
			std::vector<Entry> entries;
			entries.push_back({ typeid(UISystem), []() -> std::unique_ptr<ECS::System> { return std::make_unique<UISystem>(); } });
			entries.push_back({ typeid(AnimationSystem), []() -> std::unique_ptr<ECS::System> { return std::make_unique<AnimationSystem>(); } });
			entries.push_back({ typeid(TransformSystem), []() -> std::unique_ptr<ECS::System> { return std::make_unique<TransformSystem>(); } });
			entries.push_back({ typeid(PhysicsSystem), []() -> std::unique_ptr<ECS::System> { return std::make_unique<PhysicsSystem>(); } });
			entries.push_back({ typeid(PhysicsInterpolationSystem), []() -> std::unique_ptr<ECS::System> { return std::make_unique<PhysicsInterpolationSystem>(); } });
			entries.push_back({ typeid(SoundSystem), []() -> std::unique_ptr<ECS::System> { return std::make_unique<SoundSystem>(); } });
			return entries;
		}

		std::vector<Entry>& GetEntries()
		{
			static std::vector<Entry> s_Entries = MakeEngineEntries();
			return s_Entries;
		}
	}

	void SystemRegistry::Register(std::type_index type, Factory factory)
	{
		std::vector<Entry>& entries = GetEntries();
		for (const Entry& entry : entries)
		{
			if (entry.type == type)
				return;
		}
		entries.push_back({ type, std::move(factory) });
	}

	void SystemRegistry::AddSystems(ECS::SystemScheduler& scheduler)
	{
		for (const Entry& entry : GetEntries())
			scheduler.Add(entry.factory());
	}

	void SystemRegistry::Reset()
	{
		GetEntries() = MakeEngineEntries();
	}
}
