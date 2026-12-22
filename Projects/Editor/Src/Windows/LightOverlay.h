#pragma once

#include "ColliderOverlay.h"

namespace RSE
{
	// Where a light shines: a sphere with its range, a cone, or arrows. Does nothing without a LightComponent.
	void DrawLight(const WorldOverlay& overlay, const RS::Level& level, RS::ECS::Entity entity, float thickness = 1.f);
	// The same for a 3D sound: where it begins to fade, and where it is silent.
	void DrawSound(const WorldOverlay& overlay, const RS::Level& level, RS::ECS::Entity entity, float thickness = 1.f);
}
