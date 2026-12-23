#include "PreCompiled.h"
#include "Systems.h"

#include "Components.h"
#include "Core/InputActions.h"
#include "Scene/Components.h"

namespace GAME_NAME
{
	using namespace RS;

	void PlayerSystem::Update(const ECS::SystemContext& context)
	{
		const glm::vec2 move = InputActions::GetAxis2D("Move");
		context.registry.Each<PlayerComponent, TransformComponent>([&](ECS::Entity, PlayerComponent& player, TransformComponent& transform)
			{
				transform.position += glm::vec3(move * player.speed * context.deltaTime, 0.f);
			});
	}
}
