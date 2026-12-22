#include "PreCompiled.h"
#include "Systems.h"

#include "Audio/Sound.h"
#include "Components.h"
#include "Core/Input.h"
#include "Core/InputActions.h"
#include "Scene/Camera.h"
#include "Scene/Level.h"
#include "Scene/SceneManager.h"
#include "Sounds.h"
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

		void SpawnBit(Level& level, LayerId layer, const glm::vec2& position, const glm::vec2& velocity)
		{
			LevelCommands& commands = level.GetCommands();
			const ECS::Entity entity = commands.CreateEntity("Bit", layer);
			commands.Add<TransformComponent>(entity, { .position = glm::vec3(position, 0.f) });
			commands.Add<SpriteComponent>(entity, { .size = glm::vec2(13.5f), .color = glm::vec4(0.5f, 0.1f, 0.1f, 1.f) });
			commands.Add<VelocityComponent>(entity, { .velocity = velocity + RandomDirection() * BitSpread, .friction = BitFriction });
			commands.Add<BitComponent>(entity);
		}
	}

	void PlayerSystem::Update(const ECS::SystemContext& context)
	{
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

				if (spawner.interval <= 0.f)
					return;
				spawner.timer += context.deltaTime;
				if (spawner.timer >= spawner.interval)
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
		{
			if (Sound* pSound = Sounds::GetAttack())
				pSound->Play();
		}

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
		registry.Each<EnemyComponent, HealthComponent, SpriteComponent, WorldTransformComponent>(
			[&](ECS::Entity entity, EnemyComponent& enemy, HealthComponent& health, SpriteComponent& sprite, WorldTransformComponent& world)
			{
				if (!touch(entity, sprite, world) || !hits)
					return;
				damage += enemy.attack;
				health.health -= player.attackDamage;
				if (health.health > 0.f)
					return;
				++GetScore().kills;
				const VelocityComponent* pVelocity = registry.TryGet<VelocityComponent>(entity);
				for (int32 i = 0; i < enemy.bits; ++i)
					SpawnBit(level, level.GetLayerOf(entity), glm::vec2(world.matrix[3]), pVelocity ? pVelocity->velocity : glm::vec2(0.f));
				commands.DestroyEntity(entity);
			});

		registry.Each<BitComponent, SpriteComponent, WorldTransformComponent>(
			[&](ECS::Entity entity, BitComponent& bit, SpriteComponent& sprite, WorldTransformComponent& world)
			{
				const VelocityComponent* pVelocity = registry.TryGet<VelocityComponent>(entity);
				if (!touch(entity, sprite, world) || (pVelocity && glm::length(pVelocity->velocity) > bit.pickupSpeed))
					return;
				++GetScore().bits;
				commands.DestroyEntity(entity);
			});

		if (HealthComponent* pHealth = registry.TryGet<HealthComponent>(playerEntity))
			pHealth->health -= damage;
	}

	void HudSystem::Update(const ECS::SystemContext& context)
	{
		SceneManager* pScenes = SceneManager::Get();
		const Score score = GetScore();
		bool isGameOver = false;
		float health = 0.f;
		context.registry.Each<PlayerComponent, HealthComponent>([&](ECS::Entity, PlayerComponent&, HealthComponent& component)
			{
				health = std::max(component.health, 0.f);
				isGameOver = component.health <= 0.f;
			});

		GameText& text = pScenes->GetText();
		const glm::vec3 color(0.35f, 0.55f, 1.f);
		text.Draw(std::format("Kills: {}", score.kills), { .position = { 0.026f, 0.1f }, .color = color });
		text.Draw(std::format("Health: {:.0f}", health), { .position = { 0.026f, 0.146f }, .color = color });
		text.Draw(std::format("Bits: {}", score.bits), { .position = { 0.026f, 0.193f }, .color = color });

		if (!isGameOver)
			return;
		text.Draw("Game Over", { .position = { 0.5f, 0.47f }, .size = 120.f, .align = GameText::Align::Center });
		text.Draw("Press " + InputActions::GetBindingText("Restart") + " to play again", { .position = { 0.5f, 0.55f }, .align = GameText::Align::Center });
		if (InputActions::WasPressed("Restart"))
		{
			pScenes->GetGameState().Get<Score>() = {}; // The game state is kept when a level is loaded.
			pScenes->RequestLevel(pScenes->GetActiveLevelPath());
		}
	}

	void MusicSystem::OnStart(const ECS::SystemContext&)
	{
		m_IsStarted = true;
		m_IsPlaying = true;
		Sounds::GetAttack(); // Loaded now, not in the first attack.
		if (Sound* pMusic = Sounds::GetMusic())
			pMusic->Play();
	}

	void MusicSystem::OnStop(const ECS::SystemContext&)
	{
		m_IsStarted = false;
		if (Sound* pMusic = Sounds::GetMusic())
			pMusic->Stop();
	}

	void MusicSystem::Update(const ECS::SystemContext& context)
	{
		if (!m_IsStarted || m_IsPlaying == context.isPlaying)
			return;
		m_IsPlaying = context.isPlaying;
		if (Sound* pMusic = Sounds::GetMusic())
			m_IsPlaying ? pMusic->Unpause() : pMusic->Pause();
	}
}
