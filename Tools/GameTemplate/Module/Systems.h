#pragma once

#include "ECS/System.h"

namespace GAME_NAME
{
	class PlayerSystem final : public RS::ECS::System
	{
	public:
		const char* GetName() const override { return "GAME_NAME Player"; }
		void Update(const RS::ECS::SystemContext& context) override;
	};
}
