#include "PreCompiled.h"
#include "Game1Module.h"

#include "Components.h"
#include "Scene/ComponentReflection.h"
#include "Scene/SystemRegistry.h"
#include "Systems.h"

namespace Game1
{
	namespace
	{
		class Module final : public RS::GameModule
		{
		public:
			const char* GetName() const override { return "Game1"; }

			void RegisterComponents() override
			{
				using RS::ComponentReflection;
				using RS::FieldHint;
				ComponentReflection::Register<PlayerComponent>("Player")
					.Field("Attack Interval", &PlayerComponent::attackInterval, FieldHint::None, 0.01f)
					.Field("Attack Duration", &PlayerComponent::attackDuration, FieldHint::None, 0.01f)
					.Field("Attack Damage", &PlayerComponent::attackDamage, FieldHint::None, 1.f);
				ComponentReflection::Register<HealthComponent>("Health")
					.Field("Health", &HealthComponent::health, FieldHint::None, 1.f);
				ComponentReflection::Register<EnemyComponent>("Enemy")
					.Field("Attack", &EnemyComponent::attack, FieldHint::None, 1.f)
					.Field("Bits", &EnemyComponent::bits);
				ComponentReflection::Register<BitComponent>("Bit")
					.Field("Pickup Speed", &BitComponent::pickupSpeed, FieldHint::None, 1.f);
				ComponentReflection::Register<VelocityComponent>("Velocity")
					.Field("Velocity", &VelocityComponent::velocity, FieldHint::None, 1.f)
					.Field("Friction", &VelocityComponent::friction, FieldHint::None, 0.01f);
				ComponentReflection::Register<EnemySpawnerComponent>("Enemy Spawner")
					.Field("Interval", &EnemySpawnerComponent::interval, FieldHint::None, 0.01f)
					.Field("Distance", &EnemySpawnerComponent::distance, FieldHint::None, 1.f)
					.Field("Aim Radius", &EnemySpawnerComponent::aimRadius, FieldHint::None, 1.f)
					.Field("Speed", &EnemySpawnerComponent::speed, FieldHint::None, 1.f)
					.Field("Circle Chance", &EnemySpawnerComponent::circleChance, FieldHint::None, 0.01f);
			}

			void RegisterSystems() override
			{
				RS::SystemRegistry::Register<PlayerSystem>();
				RS::SystemRegistry::Register<MovementSystem>();
				RS::SystemRegistry::Register<SpawnerSystem>();
				RS::SystemRegistry::Register<CombatSystem>();
				RS::SystemRegistry::Register<HudSystem>();
				RS::SystemRegistry::Register<MusicSystem>();
			}
		};
	}

	RS::GameModule& GetModule()
	{
		static Module s_Module;
		return s_Module;
	}
}
