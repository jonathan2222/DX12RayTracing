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
					.Field("Attack Interval", &PlayerComponent::attackInterval, FieldHint::None, 0.01f).Range(0.f)
						.Tooltip("Seconds from the end of an attack to the next one.")
					.Field("Attack Duration", &PlayerComponent::attackDuration, FieldHint::None, 0.01f).Range(0.f)
						.Tooltip("Seconds. The player stands still and is not drawn.")
					.Field("Attack Damage", &PlayerComponent::attackDamage, FieldHint::None, 1.f).Range(0.f)
					.Field("Move Speed", &PlayerComponent::moveSpeed, FieldHint::None, 1.f).Range(0.f)
						.Tooltip("World units per second, with the keyboard or a gamepad.");
				ComponentReflection::Register<HealthComponent>("Health")
					.Field("Health", &HealthComponent::health, FieldHint::None, 1.f);
				ComponentReflection::Register<EnemyComponent>("Enemy")
					.Field("Attack", &EnemyComponent::attack, FieldHint::None, 1.f).Tooltip("What it costs the player to hit it.")
					.Field("Bits", &EnemyComponent::bits).Range(0, 1000).Tooltip("How many it leaves when it dies.");
				ComponentReflection::Register<BitComponent>("Bit")
					.Field("Pickup Speed", &BitComponent::pickupSpeed, FieldHint::None, 1.f).Range(0.f)
						.Tooltip("It cannot be picked up while it is faster.");
				ComponentReflection::Register<VelocityComponent>("Velocity")
					.Field("Velocity", &VelocityComponent::velocity, FieldHint::None, 1.f).Tooltip("World units per second.")
					.Field("Friction", &VelocityComponent::friction, FieldHint::None, 0.01f).Range(0.f)
						.Tooltip("The part of the velocity that is lost per second.");
				ComponentReflection::Register<HudComponent>("Hud")
					.Field("Kills", &HudComponent::kills).Tooltip("A Text.")
					.Field("Health", &HudComponent::health).Tooltip("A Text.")
					.Field("Bits", &HudComponent::bits).Tooltip("A Text.")
					.Field("Health Bar", &HudComponent::healthBar).Tooltip("A UI Progress Bar.")
					.Field("Full Health", &HudComponent::fullHealth, FieldHint::None, 1.f).Range(1.f).Tooltip("What the bar shows as full.")
					.Field("Game Over", &HudComponent::gameOver).Tooltip("A UI Element that is shown when the player is dead.")
					.Field("Result", &HudComponent::result).Tooltip("A Text for the score when the game is over.");
				ComponentReflection::Register<MenuComponent>("Menu")
					.Asset("Play Level", &MenuComponent::playLevel, RS::AssetKind::Level)
						.Tooltip("Where the buttons with the action \"Play\" go, with a new score. None: this level, from its beginning.")
					.Asset("Menu Level", &MenuComponent::menuLevel, RS::AssetKind::Level).Tooltip("Where the buttons with the action \"Menu\" go.");
				ComponentReflection::Register<EnemySpawnerComponent>("Enemy Spawner")
					.Field("Interval", &EnemySpawnerComponent::interval, FieldHint::None, 0.01f).Range(0.f)
						.Tooltip("Seconds between enemies. 0: none.")
					.Field("Distance", &EnemySpawnerComponent::distance, FieldHint::None, 1.f).Range(0.f)
						.Tooltip("They come from a circle this large around the spawner. It should be outside the picture.")
					.Asset("Enemies", &EnemySpawnerComponent::enemies, RS::AssetKind::Prefab)
						.Tooltip("Each time one of these is picked at random. List one twice to get it twice as often.")
					.Group("Path")
					.Field("Fly Past", &EnemySpawnerComponent::flyPast).Tooltip("What they fly past. None: the spawner.")
					.Field("Aim Radius", &EnemySpawnerComponent::aimRadius, FieldHint::None, 1.f).Range(0.f)
						.Tooltip("They fly towards a random point this far from it.")
					.Field("Speed", &EnemySpawnerComponent::speed, FieldHint::None, 1.f).Range(0.f);
			}

			void RegisterSystems() override
			{
				RS::SystemRegistry::Register<PlayerSystem>();
				RS::SystemRegistry::Register<MovementSystem>();
				RS::SystemRegistry::Register<SpawnerSystem>();
				RS::SystemRegistry::Register<CombatSystem>();
				RS::SystemRegistry::Register<HudSystem>();
				RS::SystemRegistry::Register<MenuSystem>();
			}
		};
	}

	RS::GameModule& GetModule()
	{
		static Module s_Module;
		return s_Module;
	}
}
