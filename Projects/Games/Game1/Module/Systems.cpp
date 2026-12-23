#include "PreCompiled.h"
#include "Systems.h"

#include "Audio/SoundSystem.h"
#include "Components.h"
#include "Core/Config.h"
#include "Core/Input.h"
#include "Core/InputActions.h"
#include "Scene/Camera.h"
#include "Scene/Level.h"
#include "Scene/SceneManager.h"
#include "Scene/UISystem.h"
#include "Utils/Utils.h"

namespace Game1
{
	using namespace RS;

	namespace
	{
		const glm::vec4 HighlightColor(1.f, 1.f, 0.f, 1.f);

		constexpr float BitSpread = 108.f;		// The speed of bits away from the enemy that left them.
		constexpr float BitFriction = 1.25f;
		constexpr float StopSpeed = 4.f;		// Slower than this, friction stops it.
		constexpr float ChargeAlpha = 0.3f;		// The player's after an attack. It is 1 at the next one.
		constexpr float WoundedScale = 0.8f;	// An enemy shrinks by it with every hit it survives.

		// The nearest point that the player of the game can see.
		glm::vec2 KeepInPicture(const Level& level, const glm::vec2& position)
		{
			const std::optional<SceneView> view = GetPlayerView(level);
			const std::optional<glm::vec3> topLeft = view ? ViewPointToPlane(*view, glm::vec2(0.f)) : std::nullopt;
			const std::optional<glm::vec3> bottomRight = view ? ViewPointToPlane(*view, glm::vec2(1.f)) : std::nullopt;
			if (!topLeft || !bottomRight)
				return position;
			return glm::clamp(position, glm::vec2(topLeft->x, bottomRight->y), glm::vec2(bottomRight->x, topLeft->y));
		}

		glm::vec2 RandomDirection()
		{
			const float angle = Utils::RandRad();
			return glm::vec2(std::cos(angle), std::sin(angle));
		}

		Score& GetScore() { return SceneManager::Get()->GetGameState().Get<Score>(); }

		bool IsDead(const ECS::Registry& registry, ECS::Entity entity)
		{
			const HealthComponent* pHealth = registry.TryGet<HealthComponent>(entity);
			return pHealth && pHealth->health <= 0.f;
		}

		// A sprite's rectangle in the level. Its rotation does not count.
		struct Box
		{
			glm::vec2 center;
			glm::vec2 halfSize;

			Box(const SpriteComponent& sprite, const WorldTransformComponent& world)
				: center(world.matrix[3])
				, halfSize(sprite.size * 0.5f * glm::vec2(glm::length(glm::vec3(world.matrix[0])), glm::length(glm::vec3(world.matrix[1])))) {}

			bool Overlaps(const Box& other) const
			{
				const glm::vec2 distance = glm::abs(center - other.center);
				const glm::vec2 reach = halfSize + other.halfSize;
				return distance.x < reach.x && distance.y < reach.y;
			}
		};

		void SpawnEnemy(Level& level, LayerId layer, const glm::vec2& center, const glm::vec2& flyPast, const EnemySpawnerComponent& spawner)
		{
			if (spawner.enemies.empty())
				return;
			const size_t index = std::min((size_t)(Utils::Rand01() * (float)spawner.enemies.size()), spawner.enemies.size() - 1);
			const glm::vec2 start = center + RandomDirection() * spawner.distance;
			const glm::vec2 path = flyPast + RandomDirection() * spawner.aimRadius - start;

			LevelCommands& commands = level.GetCommands();
			const ECS::Entity entity = commands.SpawnPrefab(spawner.enemies[index], layer, glm::vec3(start, 0.f));
			commands.Add<VelocityComponent>(entity, { .velocity = path / std::max(glm::length(path), 0.001f) * spawner.speed });
		}

		void SpawnBit(Level& level, LayerId layer, const std::string& prefab, const glm::vec2& position, const glm::vec2& velocity)
		{
			LevelCommands& commands = level.GetCommands();
			const ECS::Entity entity = commands.SpawnPrefab(prefab, layer, glm::vec3(position, 0.f));
			commands.Add<VelocityComponent>(entity, { .velocity = velocity + RandomDirection() * BitSpread, .friction = BitFriction });
		}

		void SetText(const ECS::SystemContext& context, EntityRef ref, const std::string& text)
		{
			if (TextComponent* pText = context.registry.TryGet<TextComponent>(context.pLevel->Resolve(ref)))
				pText->text = text;
		}

		// Empty for a player without a kill.
		std::string GetBestText()
		{
			const uint32 kills = Saved::GetBestKills();
			return kills == 0 ? "" : std::format("Best: {} {}", kills, kills == 1 ? "kill" : "kills");
		}

		void ApplyVolumes()
		{
			AudioSystem::Get()->SetGroupVolume(SoundGroup::Music, Saved::IsMusicOn() ? 1.f : 0.f);
			AudioSystem::Get()->SetGroupVolume(SoundGroup::Effects, Saved::AreSoundsOn() ? 1.f : 0.f);
			AudioSystem::Get()->SetGroupVolume(SoundGroup::Interface, Saved::AreSoundsOn() ? 1.f : 0.f);
		}

		template<typename T>
		void Save(const char* pKey, T value)
		{
			Config::Map[pKey] = value;
			Config::Get()->Save(); // Now: a program that is stopped by force does not save it at the end.
		}
		constexpr const char* BestKillsKey = "Game1/BestKills";
		constexpr const char* MusicKey = "Game1/Music";
		constexpr const char* SoundsKey = "Game1/Sounds";
	}

	uint32 Saved::GetBestKills() { return Config::Map.Fetch(BestKillsKey, 0u); }
	void Saved::SetBestKills(uint32 kills) { Save(BestKillsKey, kills); }
	bool Saved::IsMusicOn() { return Config::Map.Fetch(MusicKey, true); }
	void Saved::SetMusicOn(bool on) { Save(MusicKey, on); }
	bool Saved::AreSoundsOn() { return Config::Map.Fetch(SoundsKey, true); }
	void Saved::SetSoundsOn(bool on) { Save(SoundsKey, on); }

	void PlayerSystem::Update(const ECS::SystemContext& context)
	{
		if (SceneManager::Get()->IsTimeStopped())
			return; // The mouse is used for the menu.
		const std::optional<glm::vec3> mouse = GetMousePosInLevel(*context.pLevel);
		const glm::vec2 mouseInPicture = Input::Get()->GetMousePosInView();
		const glm::vec2 move = InputActions::GetAxis2D("Move");
		context.registry.Each<PlayerComponent, TransformComponent, SpriteComponent>(
			[&](ECS::Entity entity, PlayerComponent& player, TransformComponent& transform, SpriteComponent& sprite)
			{
				const bool isActive = !player.isAttacking && !IsDead(context.registry, entity);
				sprite.visible = isActive;
				if (!isActive)
					return;
				// It gets brighter until the attack.
				sprite.color.a = glm::mix(ChargeAlpha, 1.f, glm::clamp(player.timer / std::max(player.attackInterval, 0.001f), 0.f, 1.f));
				if (mouse && Input::Get()->IsPointerInUse() && player.mouse != mouseInPicture)
				{
					player.mouse = mouseInPicture;
					transform.position = glm::vec3(glm::vec2(*mouse), transform.position.z);
				}
				if (move != glm::vec2(0.f))
				{
					const glm::vec2 position = glm::vec2(transform.position) + move * player.moveSpeed * context.deltaTime;
					transform.position = glm::vec3(KeepInPicture(*context.pLevel, position), transform.position.z);
				}
			});
	}

	void MovementSystem::Update(const ECS::SystemContext& context)
	{
		context.registry.Each<VelocityComponent, TransformComponent>([&](ECS::Entity, VelocityComponent& velocity, TransformComponent& transform)
			{
				transform.position += glm::vec3(velocity.velocity * context.deltaTime, 0.f);
				if (velocity.friction > 0.f)
				{
					velocity.velocity *= std::exp(-velocity.friction * context.deltaTime);
					if (glm::length(velocity.velocity) < StopSpeed)
						velocity.velocity = glm::vec2(0.f);
				}
			});

		// Bits are larger while they are fast.
		context.registry.Each<BitComponent, VelocityComponent, TransformComponent>([](ECS::Entity, BitComponent&, VelocityComponent& velocity, TransformComponent& transform)
			{
				const float speed = glm::length(velocity.velocity) / 54.f;
				transform.scale = glm::vec3(glm::mix(1.f, 1.5f, glm::smoothstep(0.005f, 5.f, speed * speed)));
			});
	}

	void SpawnerSystem::FixedUpdate(const ECS::SystemContext& context)
	{
		Level& level = *context.pLevel;
		context.registry.Each<EnemySpawnerComponent, WorldTransformComponent>(
			[&](ECS::Entity spawnerEntity, EnemySpawnerComponent& spawner, WorldTransformComponent& spawnerWorld)
			{
				const glm::vec2 center(spawnerWorld.matrix[3]);
				context.registry.Each<VelocityComponent, WorldTransformComponent>(
					[&](ECS::Entity entity, VelocityComponent& velocity, WorldTransformComponent& world)
					{
						const glm::vec2 offset = glm::vec2(world.matrix[3]) - center;
						if (glm::length(offset) > spawner.distance && glm::dot(offset, velocity.velocity) > 0.f)
							level.GetCommands().DestroyEntity(entity);
					});

				spawner.age += context.deltaTime;
				if (spawner.interval <= 0.f || spawner.age < spawner.startAfter)
					return;
				spawner.timer += context.deltaTime;
				const float ramp = glm::clamp((spawner.age - spawner.startAfter) / std::max(spawner.rampTime, 0.001f), 0.f, 1.f);
				if (spawner.timer >= (spawner.finalInterval > 0.f ? glm::mix(spawner.interval, spawner.finalInterval, ramp) : spawner.interval))
				{
					spawner.timer = 0.f;
					const WorldTransformComponent* pTarget = context.registry.TryGet<WorldTransformComponent>(level.Resolve(spawner.flyPast));
					SpawnEnemy(level, level.GetLayerOf(spawnerEntity), center, pTarget ? glm::vec2(pTarget->matrix[3]) : center, spawner);
				}
			});
	}

	void CombatSystem::FixedUpdate(const ECS::SystemContext& context)
	{
		Level& level = *context.pLevel;
		LevelCommands& commands = level.GetCommands();
		ECS::Registry& registry = context.registry;

		ECS::Entity playerEntity;
		registry.Each<PlayerComponent, SpriteComponent>([&](ECS::Entity entity, PlayerComponent&, SpriteComponent&)
			{
				if (playerEntity.IsNull())
					playerEntity = entity;
			});
		if (playerEntity.IsNull())
			return;

		// The attack begins with one hit.
		PlayerComponent& player = registry.Get<PlayerComponent>(playerEntity);
		const bool isAlive = !IsDead(registry, playerEntity);
		bool hits = false;
		if (isAlive)
		{
			player.timer += context.deltaTime;
			if (player.timer >= (player.isAttacking ? player.attackDuration : player.attackInterval))
			{
				player.timer = 0.f;
				player.isAttacking = !player.isAttacking;
				hits = player.isAttacking;
			}
		}
		if (hits)
			SoundSystem::Play(context, playerEntity);

		const Box playerBox(registry.Get<SpriteComponent>(playerEntity), registry.Get<WorldTransformComponent>(playerEntity));
		// Only enemies and bits can be touched. Returns whether it is.
		const auto touch = [&](ECS::Entity entity, SpriteComponent& sprite, const WorldTransformComponent& world)
			{
				const bool isTouched = isAlive && Box(sprite, world).Overlaps(playerBox);
				const TouchedComponent* pTouched = registry.TryGet<TouchedComponent>(entity);
				if (isTouched && !pTouched)
				{
					commands.Add<TouchedComponent>(entity, { sprite.color });
					sprite.color = HighlightColor;
				}
				else if (!isTouched && pTouched)
				{
					sprite.color = pTouched->color;
					commands.Remove<TouchedComponent>(entity);
				}
				return isTouched;
			};

		float damage = 0.f;
		bool isKill = false;
		registry.Each<EnemyComponent, HealthComponent, SpriteComponent, WorldTransformComponent>(
			[&](ECS::Entity entity, EnemyComponent& enemy, HealthComponent& health, SpriteComponent& sprite, WorldTransformComponent& world)
			{
				if (!touch(entity, sprite, world) || !hits)
					return;
				health.health -= player.attackDamage;
				if (health.health > 0.f)
				{
					damage += enemy.attack;
					if (TransformComponent* pTransform = registry.TryGet<TransformComponent>(entity))
						pTransform->scale *= WoundedScale;
					return;
				}
				++GetScore().kills;
				isKill = true;
				const VelocityComponent* pVelocity = registry.TryGet<VelocityComponent>(entity);
				for (int32 i = 0; i < enemy.bits; ++i)
					SpawnBit(level, level.GetLayerOf(entity), enemy.bit, glm::vec2(world.matrix[3]), pVelocity ? pVelocity->velocity : glm::vec2(0.f));
				commands.DestroyEntity(entity);
			});

		float heal = 0.f;
		bool isPickup = false;
		registry.Each<BitComponent, SpriteComponent, WorldTransformComponent>(
			[&](ECS::Entity entity, BitComponent& bit, SpriteComponent& sprite, WorldTransformComponent& world)
			{
				const VelocityComponent* pVelocity = registry.TryGet<VelocityComponent>(entity);
				if (!touch(entity, sprite, world) || (pVelocity && glm::length(pVelocity->velocity) > bit.pickupSpeed))
					return;
				++GetScore().bits;
				heal += bit.heal;
				isPickup = true;
				commands.DestroyEntity(entity);
			});

		if (HealthComponent* pHealth = registry.TryGet<HealthComponent>(playerEntity); pHealth && isAlive)
			pHealth->health = std::min(pHealth->health + heal, std::max(pHealth->fullHealth, pHealth->health)) - damage;

		const auto play = [&](EntityRef sound)
			{
				if (const ECS::Entity entity = level.Resolve(sound); entity && registry.Has<SoundComponent>(entity))
					SoundSystem::Play(context, entity);
			};
		if (isKill)
			play(player.killSound);
		if (isPickup)
			play(player.pickupSound);
		if (isAlive && IsDead(registry, playerEntity))
			play(player.gameOverSound);
	}

	void HudSystem::Update(const ECS::SystemContext& context)
	{
		Score& score = GetScore();
		bool isGameOver = false;
		float health = 0.f;
		float fullHealth = 1.f;
		context.registry.Each<PlayerComponent, HealthComponent>([&](ECS::Entity, PlayerComponent&, HealthComponent& component)
			{
				health = std::max(component.health, 0.f);
				fullHealth = std::max(component.fullHealth, 1.f);
				isGameOver = component.health <= 0.f;
			});

		if (isGameOver && !score.isOver)
		{
			score.isOver = true;
			score.isBest = score.kills > Saved::GetBestKills();
			if (score.isBest)
				Saved::SetBestKills(score.kills);
		}

		context.registry.Each<HudComponent>([&](ECS::Entity, HudComponent& hud)
			{
				SetText(context, hud.kills, std::format("Kills: {}", score.kills));
				SetText(context, hud.health, std::format("{:.0f}", std::ceil(health))); // 0 only when dead.
				SetText(context, hud.bits, std::format("Bits: {}", score.bits));
				SetText(context, hud.result, std::format("{} {}, {} {}", score.kills, score.kills == 1 ? "kill" : "kills", score.bits, score.bits == 1 ? "bit" : "bits"));
				SetText(context, hud.best, score.isBest ? "A new best!" : GetBestText());
				if (UIProgressBarComponent* pBar = context.registry.TryGet<UIProgressBarComponent>(context.pLevel->Resolve(hud.healthBar)))
					pBar->value = health / fullHealth;
				if (UIElementComponent* pGameOver = context.registry.TryGet<UIElementComponent>(context.pLevel->Resolve(hud.gameOver)))
					pGameOver->visible = isGameOver;
			});
	}

	void MenuSystem::OnStart(const ECS::SystemContext&)
	{
		ApplyVolumes();
	}

	void MenuSystem::Update(const ECS::SystemContext& context)
	{
		SceneManager* pScenes = SceneManager::Get();
		if (UISystem::WasClicked(context, "Music"))
		{
			Saved::SetMusicOn(!Saved::IsMusicOn());
			ApplyVolumes();
		}
		if (UISystem::WasClicked(context, "Sounds"))
		{
			Saved::SetSoundsOn(!Saved::AreSoundsOn());
			ApplyVolumes();
		}
		const bool isPausePressed = InputActions::WasPressed("Pause");
		context.registry.Each<MenuComponent>([&](ECS::Entity entity, MenuComponent& menu)
			{
				if (menu.isPauseMenu)
				{
					if (pScenes->IsTimeStopped() ? isPausePressed || UISystem::WasClicked(context, "Resume") : isPausePressed && !GetScore().isOver)
						pScenes->SetTimeStopped(!pScenes->IsTimeStopped());
					if (UIElementComponent* pElement = context.registry.TryGet<UIElementComponent>(entity))
						pElement->visible = pScenes->IsTimeStopped();
				}
				SetText(context, menu.music, Saved::IsMusicOn() ? "Music: On" : "Music: Off");
				SetText(context, menu.sounds, Saved::AreSoundsOn() ? "Sounds: On" : "Sounds: Off");
				SetText(context, menu.best, GetBestText());

				if (UISystem::WasClicked(context, "Play"))
				{
					GetScore() = {}; // The game state is kept when a level is loaded.
					pScenes->RequestLevel(menu.playLevel.empty() ? pScenes->GetActiveLevelPath() : menu.playLevel);
				}
				else if (UISystem::WasClicked(context, "Menu"))
					pScenes->RequestLevel(menu.menuLevel);
			});
		if (UISystem::WasClicked(context, "Quit"))
			pScenes->RequestQuit();
	}
}
