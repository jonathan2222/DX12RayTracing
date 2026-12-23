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
						.Tooltip("World units per second, with the keyboard or a gamepad.")
					.Group("Sounds")
					.Field("Kill Sound", &PlayerComponent::killSound).Tooltip("An entity with a Sound.")
					.Field("Pickup Sound", &PlayerComponent::pickupSound).Tooltip("An entity with a Sound.")
					.Field("Game Over Sound", &PlayerComponent::gameOverSound).Tooltip("An entity with a Sound.");
				ComponentReflection::Register<HealthComponent>("Health")
					.Field("Health", &HealthComponent::health, FieldHint::None, 1.f)
					.Field("Full Health", &HealthComponent::fullHealth, FieldHint::None, 1.f).Range(1.f).Tooltip("Bits do not heal above it.");
				ComponentReflection::Register<EnemyComponent>("Enemy")
					.Field("Attack", &EnemyComponent::attack, FieldHint::None, 1.f).Tooltip("What it costs the player to hit it without killing it.")
					.Field("Bits", &EnemyComponent::bits).Range(0, 1000).Tooltip("How many it leaves when it dies.")
					.Asset("Bit", &EnemyComponent::bit, RS::AssetKind::Prefab).Tooltip("What each of them is.");
				ComponentReflection::Register<BitComponent>("Bit")
					.Field("Heal", &BitComponent::heal, FieldHint::None, 0.1f).Tooltip("The health the player gets for it.")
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

					.Field("Game Over", &HudComponent::gameOver).Tooltip("A UI Element that is shown when the player is dead.")
					.Field("Result", &HudComponent::result).Tooltip("A Text for the score when the game is over.")
					.Field("Best", &HudComponent::best).Tooltip("A Text for the best score when the game is over.");
				ComponentReflection::Register<MenuComponent>("Menu")
					.Asset("Play Level", &MenuComponent::playLevel, RS::AssetKind::Level)
						.Tooltip("Where the buttons with the action \"Play\" go, with a new score. None: this level, from its beginning.")
					.Asset("Menu Level", &MenuComponent::menuLevel, RS::AssetKind::Level).Tooltip("Where the buttons with the action \"Menu\" go.")
					.Field("Pause Menu", &MenuComponent::isPauseMenu)
						.Tooltip("Its UI Element is shown while the game is paused, with the input action \"Pause\".")
					.Group("Texts")
					.Field("Music", &MenuComponent::music).Tooltip("A Text that says whether the music is on. The button's action is \"Music\".")
					.Field("Sounds", &MenuComponent::sounds).Tooltip("A Text that says whether the sounds are on. The button's action is \"Sounds\".")
					.Field("Best", &MenuComponent::best).Tooltip("A Text for the best score.");
				ComponentReflection::Register<EnemySpawnerComponent>("Enemy Spawner")
					.Field("Interval", &EnemySpawnerComponent::interval, FieldHint::None, 0.01f).Range(0.f)
						.Tooltip("Seconds between enemies. 0: none.")
					.Field("Final Interval", &EnemySpawnerComponent::finalInterval, FieldHint::None, 0.01f).Range(0.f)
						.Tooltip("What the interval slowly becomes. 0: it stays.")
					.Field("Ramp Time", &EnemySpawnerComponent::rampTime, FieldHint::None, 1.f).Range(0.f)
						.Tooltip("Seconds until the final interval is reached.")
					.Field("Start After", &EnemySpawnerComponent::startAfter, FieldHint::None, 1.f).Range(0.f)
						.Tooltip("Seconds without enemies when the level starts.")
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
