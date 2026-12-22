#pragma once

#include "ECS/Entity.h"
#include "Maths/GLMDefines.h"
#include "Render/ImGuiRenderer.h"

#include <glm/glm.hpp>

namespace RS { class Level; }

namespace RSE
{
	// Where a picture of the level is on the screen, for drawing over it.
	struct WorldOverlay
	{
		ImDrawList*	pDrawList = nullptr;
		glm::mat4	viewProjection = glm::mat4(1.f);
		ImVec2		min;
		ImVec2		size;

		// A line in world space, cut where it goes behind the camera.
		void DrawLine(const glm::vec3& a, const glm::vec3& b, ImU32 color, float thickness = 1.f) const;
	};

	// What the colors of the outlines mean.
	extern const char* ColliderColorsText;

	// The outlines of every collider of the level, colored by what physics does with it.
	void DrawColliders(const WorldOverlay& overlay, RS::Level& level);
	// Of one entity. Does nothing without a collider.
	void DrawCollider(const WorldOverlay& overlay, RS::Level& level, RS::ECS::Entity entity, float thickness = 1.f);
}
