#pragma once

/*
	The built-in components of a level's entities. Components are plain data: the systems (Scene/Systems.h) and the
	renderers read and write them.

	Every entity made with Level::CreateEntity has a NameComponent, a TransformComponent, a WorldTransformComponent and
	a HierarchyComponent. The rest are added as needed.

	To make a component visible to the editor's Properties panel, the remote commands and (later) level files, describe
	its fields in Scene/ComponentReflection.cpp.
*/

#include "ECS/Entity.h"
#include "Maths/GLMDefines.h"

#include <glm/glm.hpp>

#include <string>
#include <vector>

namespace RS
{
	using LayerId = uint32;
	inline constexpr LayerId InvalidLayerId = 0;

	struct NameComponent
	{
		std::string name;
	};

	// Relative to the parent entity, or to the world for a root entity.
	struct TransformComponent
	{
		glm::vec3 position = glm::vec3(0.f);
		glm::vec3 rotation = glm::vec3(0.f);	// Euler angles in degrees, applied X, then Y, then Z.
		glm::vec3 scale = glm::vec3(1.f);

		glm::mat4 GetLocalMatrix() const;
	};

	// The entity's transform in world space. Written by the TransformSystem; do not edit it.
	struct WorldTransformComponent
	{
		glm::mat4 matrix = glm::mat4(1.f);
	};

	// Where the entity is in its level: its layer and its place in the parent/child tree. Changed only through Level
	// (SetParent, MoveToLayer, ...), which keeps the parent and children lists in step.
	struct HierarchyComponent
	{
		LayerId					layer = InvalidLayerId;
		ECS::Entity				parent;
		std::vector<ECS::Entity> children;	// In order; later children are drawn on top.
	};

	// A flat, colored and optionally textured rectangle centered on the entity, in the entity's local XY plane: a plane
	// in the 3D level that the entity's transform moves, turns and scales like anything else.
	struct SpriteComponent
	{
		glm::vec2	size = glm::vec2(100.f, 100.f);	// World units.
		glm::vec4	color = glm::vec4(1.f);			// Multiplied with the texture. Alpha blends.
		std::string	texture;						// File in the Textures asset folder. Empty: plain color.
		bool		visible = true;
	};

	// A 3D mesh drawn at the entity's world transform (Scene/MeshRenderer.h). Names, not handles, so the editor, the
	// remote commands and level files can set them; the renderer turns them into MeshRegistry handles.
	struct MeshComponent
	{
		std::string	mesh = "@Cube";					// "@Cube", "@Sphere", "@Plane", or an FBX file in the Models folder.
		std::string	texture;						// File in the Textures folder, or an application texture ("@Name").
													// Empty: plain color.
		glm::vec4	color = glm::vec4(1.f);			// Multiplied with the texture.
		bool		castShadows = true;				// Ray traced shadows (MeshRenderer).
		bool		visible = true;
	};

	// What the player can see the level through (Scene/Camera.h). It looks along the entity's -Z axis with +Y up; the
	// entity's scale does not matter.
	struct CameraComponent
	{
		bool		active = true;
		int32		priority = 0;					// The active camera with the highest one is used.
		bool		orthographic = false;
		float		fieldOfView = 60.f;				// Perspective: from bottom to top, in degrees.
		float		orthographicSize = 1080.f;		// Orthographic: world units from bottom to top.
		// What is nearer or farther is not drawn. Not used by an orthographic camera in a 2D level: it sees every depth.
		float		nearPlane = 0.1f;
		float		farPlane = 10000.f;
		glm::vec3	clearColor = glm::vec3(0.05f, 0.05f, 0.08f);	// Where nothing is drawn.
	};
}
