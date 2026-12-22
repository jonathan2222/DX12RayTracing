#pragma once

#include "ECS/Entity.h"
#include "Maths/GLMDefines.h"
#include "Scene/Components.h"
#include "Scene/Level.h"

#include <glm/glm.hpp>

#include <optional>

namespace RS
{
	/*
		How a level is seen: what SceneRenderer needs to draw it. Made from a CameraComponent (MakeCameraView) or by a tool
		with its own camera, such as the editor's Canvas.
	*/
	struct SceneView
	{
		glm::mat4	view = glm::mat4(1.f);
		glm::mat4	projection = glm::mat4(1.f);		// Reversed depth: near = 1, far = 0.
		glm::vec3	position = glm::vec3(0.f);
		glm::vec3	forward = glm::vec3(0.f, 0.f, -1.f);
		glm::vec3	clearColor = glm::vec3(0.f);
		// True: sprites are sorted far to near and everything is depth tested. False: sprites in the level's draw order,
		// without depth, as a 2D game is drawn.
		bool		depthSorted = true;

		glm::mat4 GetViewProjection() const { return projection * view; }
	};

	// The camera the player sees the level through: the active CameraComponent with the highest priority, and of those with
	// the same priority the first in draw order. Null if there is none. Layers do not matter, not even hidden ones.
	ECS::Entity FindActiveCamera(const Level& level);

	// What 'camera' sees in a picture of 'aspect' (width / height). Nothing if the entity has no CameraComponent. Uses the
	// entity's world transform without its scale.
	std::optional<SceneView> MakeCameraView(const Level& level, ECS::Entity camera, float aspect);

	// A new camera for a level of this kind: orthographic for 2D, perspective for 3D.
	CameraComponent MakeDefaultCamera(LevelDimension dimension);
}
