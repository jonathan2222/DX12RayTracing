#pragma once

#include "ColliderOverlay.h"

namespace RSE
{
	// Lines between the joints of an animated entity, as it is posed now. Does nothing without a pose.
	void DrawBones(const WorldOverlay& overlay, const RS::Level& level, RS::ECS::Entity entity);
}
