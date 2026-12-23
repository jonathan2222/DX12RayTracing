#pragma once

/*
	The built-in components of a level's entities. Components are plain data: the systems (Scene/Systems.h) and the
	renderers read and write them.

	Every entity made with Level::CreateEntity has a NameComponent, a TransformComponent, a WorldTransformComponent and
	a HierarchyComponent. The rest are added as needed.

	To make a component visible to the editor's Properties panel, the remote commands and (later) level files, describe
	its fields in Scene/ComponentReflection.cpp.
*/

#include "Audio/AudioSystem.h"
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

	// Where the entity is drawn instead of at its WorldTransformComponent: physics moves it in fixed updates, and this frame is
	// between two of them. Use GetRenderMatrix (Scene/Systems.h). Written by the PhysicsInterpolationSystem; do not edit it.
	struct RenderTransformComponent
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
		std::vector<std::string> materials;			// One per material slot of the mesh (Render/Material.h). A slot after the
													// last one uses that. Empty, all or one: 'texture' and 'color' alone.
		std::string	texture;						// File in the Textures folder, or an application texture ("@Name").
													// Empty: plain color. Not used with a material.
		glm::vec4	color = glm::vec4(1.f);			// Multiplied with the material or the texture. Meshes are opaque.
		bool		castShadows = true;				// Ray traced shadows (MeshRenderer).
		bool		visible = true;
	};

	// Plays the animations of the entity's skinned mesh (Scene/AnimationSystem.h). Without one the mesh is in its bind pose.
	struct AnimatorComponent
	{
		std::string	animation;						// By its name in the file. It is played first. Empty: the bind pose.
		std::vector<std::string> animationFiles;	// More FBX files with animations, for the same joint names. The mesh's
													// file is searched first.
		float		speed = 1.f;					// Of all its animations. Below 0: backwards.
		bool		loop = true;					// Of 'animation'.
		bool		playOnStart = true;				// Else it waits in the first pose of 'animation'.
		std::vector<std::string> layers;			// Joints. Each adds a layer, for an animation of that joint and all below it
													// over what the rest of the body does (AnimationParams::layer).
	};

	// The entity follows a joint of its parent, which has an Animator. Its own transform is relative to the joint. If there is no
	// such joint it follows the parent itself. For the picture: a collider of the parent's body does not move with the joint.
	struct JointAttachmentComponent
	{
		std::string	joint;							// By name.
	};

	enum class LightType : uint8 { Directional, Point, Spot };

	// Lights the meshes of the level (Scene/Lighting.h). It shines along the entity's -Z axis, as a camera looks. Only in
	// visible layers. A level without any has a default sun.
	struct LightComponent
	{
		LightType	type = LightType::Point;
		glm::vec3	color = glm::vec3(1.f);
		float		intensity = 1.f;				// 1 lights a white surface fully.
		float		range = 10.f;					// Point and spot: its light has faded to nothing there. World units.
		float		innerAngle = 30.f;				// Spot, in degrees from side to side: full brightness inside,
		float		outerAngle = 45.f;				// none outside.
		bool		castShadows = true;
		bool		enabled = true;
	};

	// Plays a sound file while the level plays (Audio/SoundSystem.h).
	struct SoundComponent
	{
		std::string	file;							// In the Audio folder.
		float		volume = 1.f;					// 1: as in the file.
		float		pitch = 1.f;					// 2: twice as fast, and an octave higher.
		bool		loop = false;
		bool		playOnStart = true;				// Else only when the game asks for it.
		SoundGroup	group = SoundGroup::Effects;
		float		lowPass = 0.f;					// Hz. What is higher is made softer. 0: off.
		bool		is3D = false;					// It comes from where the entity is.
		float		minDistance = 1.f;				// 3D: full volume up to here,
		float		maxDistance = 50.f;				// and silent from here on. World units.
	};

	// Where 3D sounds are heard from. Without an active one that is the active camera.
	struct ListenerComponent
	{
		bool		active = true;
	};

	enum class TextAlign : uint8 { Left, Center, Right };
	enum class TextVerticalAlign : uint8 { Top, Middle, Bottom };

	// Text. On an entity with a UIElementComponent it is in that rectangle, and lengths are its. On any other it is in the
	// world, flat in the entity's local XY plane like a sprite, and lengths are world units.
	struct TextComponent
	{
		std::string	text = "Text";					// UTF-8, with '\n' between lines.
		std::string	font;							// File in the Fonts asset folder. Empty: the default font.
		float		size = 48.f;					// The height of the font.
		glm::vec4	color = glm::vec4(1.f);
		// In the world: where the entity is in the text.
		TextAlign	align = TextAlign::Center;
		TextVerticalAlign verticalAlign = TextVerticalAlign::Middle;
		bool		wrap = false;					// Breaks lines to fit in the element, or in wrapWidth.
		float		wrapWidth = 600.f;				// Only in the world.
		float		lineSpacing = 1.f;
		bool		visible = true;
	};

	// Makes the entity a part of the game's UI: a rectangle in that of its parent, or in the picture if the parent is no UI
	// (Scene/UI.h). Y goes down. The entity's transform is not used.
	struct UIElementComponent
	{
		glm::vec2	anchorMin = glm::vec2(0.5f);	// The part of the parent that it follows: (0, 0) is the parent's top left
		glm::vec2	anchorMax = glm::vec2(0.5f);	// corner and (1, 1) its bottom right one.
		glm::vec2	pivot = glm::vec2(0.5f);		// The point of the element that 'position' places.
		glm::vec2	position = glm::vec2(0.f);		// From the same point of the anchors' rectangle.
		glm::vec2	size = glm::vec2(200.f, 60.f);	// How much larger than the anchors' rectangle.
		bool		visible = true;					// So are its descendants.
		bool		blocksInput = false;			// What is behind it cannot be clicked, nor chosen with keys or a gamepad.
	};

	struct UIImageComponent
	{
		std::string	texture;						// File in the Textures asset folder. Empty: plain color.
		glm::vec4	color = glm::vec4(1.f);			// Multiplied with the texture.
	};

	enum class UIFillDirection : uint8 { Right, Left, Up, Down };

	// Fills a part of the element. Its background is a UIImageComponent.
	struct UIProgressBarComponent
	{
		float		value = 1.f;					// 0: empty. 1: full.
		glm::vec4	color = glm::vec4(0.25f, 0.65f, 0.35f, 1.f);
		std::string	texture;						// It is uncovered, not stretched.
		UIFillDirection direction = UIFillDirection::Right;
	};

	// Can be clicked (Scene/UISystem.h). The colors replace that of the UIImageComponent.
	struct UIButtonComponent
	{
		std::string	action;							// For UISystem::WasClicked. Buttons can share one.
		bool		enabled = true;
		glm::vec4	focusColor = glm::vec4(0.30f, 0.45f, 0.75f, 1.f);	// The mouse is over it, or the keys went to it.
		glm::vec4	pressedColor = glm::vec4(0.20f, 0.30f, 0.55f, 1.f);
		glm::vec4	disabledColor = glm::vec4(0.15f, 0.15f, 0.15f, 0.6f);
	};

	// Written by the UISystem while the level plays.
	struct UIButtonStateComponent
	{
		bool hasFocus = false;
		bool isPressed = false;
		bool wasClicked = false;	// In this frame.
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

	// Draws the picture of the level's meshes with a shader of the game (Scene/PostProcess.h). The first enabled one of the level
	// is used, in every view with depth.
	struct PostProcessComponent
	{
		std::string	effect;							// PostProcesses::Register. If there is no such effect, it does nothing.
		std::string	texture;						// For the shader: 'picture'. As that of a sprite.
		glm::vec4	parametersA = glm::vec4(0.f);	// What they mean is up to the shader.
		glm::vec4	parametersB = glm::vec4(0.f);
		glm::vec4	parametersC = glm::vec4(0.f);
		glm::vec4	parametersD = glm::vec4(0.f);
		bool		enabled = true;
	};

	enum class ColliderShape : uint8
	{
		Box,
		Sphere,
		Capsule,		// Along the entity's Y axis, as the cylinder.
		Cylinder,
		ConvexHull,		// Around a mesh.
		Mesh,			// The triangles of a mesh. Only for what does not move: a moving body gets the hull.
	};

	// A shape that others collide with (Physics/PhysicsWorld.h). It does not move by itself: that takes a RigidBodyComponent, on
	// the entity or on an ancestor, whose colliders are then one body. The entity's scale applies to it.
	struct ColliderComponent
	{
		ColliderShape shape = ColliderShape::Box;
		glm::vec3	offset = glm::vec3(0.f);		// Of its center from the entity.
		glm::vec3	size = glm::vec3(1.f);			// Box.
		float		radius = 0.5f;					// Sphere, capsule and cylinder.
		float		height = 2.f;					// Capsule and cylinder, from end to end.
		std::string	mesh;							// Convex hull and mesh: as in MeshComponent. Empty: the entity's mesh.
		float		friction = 0.5f;
		float		bounciness = 0.f;				// 0: does not bounce. 1: bounces without losing speed.
		bool		isTrigger = false;				// Only reports what is inside.
		std::string	layer = "Default";				// Of the project's collision layers (Physics/CollisionLayers.h).

		bool operator==(const ColliderComponent&) const = default;
	};

	enum class RigidBodyMotion : uint8
	{
		Dynamic,	// Physics moves it. It writes the entity's transform.
		Kinematic,	// The game moves the entity, and it pushes what is in the way.
	};

	// Makes the colliders of the entity and its descendants one moving body.
	struct RigidBodyComponent
	{
		RigidBodyMotion	motion = RigidBodyMotion::Dynamic;
		float		mass = 1.f;						// Kilograms.
		float		gravityScale = 1.f;
		float		linearDamping = 0.05f;			// How fast it slows down by itself.
		float		angularDamping = 0.05f;
		bool		continuous = false;				// Does not pass through thin things at high speed. Costs more.
		bool		interpolate = true;				// Drawn between two fixed updates. Not for a body moved in every frame.
		glm::vec3	linearVelocity = glm::vec3(0.f);	// Units per second. Of a dynamic body: read it or change it any time.
		glm::vec3	angularVelocity = glm::vec3(0.f);	// Radians per second, around the world's axes.
		bool		lockPositionX = false;			// Does not move along this axis of the world.
		bool		lockPositionY = false;
		bool		lockPositionZ = false;
		bool		lockRotationX = false;
		bool		lockRotationY = false;
		bool		lockRotationZ = false;

		bool operator==(const RigidBodyComponent&) const = default;
	};
}
