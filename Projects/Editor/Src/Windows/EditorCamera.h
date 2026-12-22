#pragma once

#include "Maths/GLMDefines.h"
#include "Scene/Camera.h"

#include <glm/glm.hpp>

namespace RSE
{
	struct Ray
	{
		glm::vec3 origin = glm::vec3(0.f);
		glm::vec3 direction = glm::vec3(0.f, 0.f, -1.f);	// Normalized.
	};

	/*
		The camera of the editor's level view. The level is always 3D; the camera shows it one of two ways:

		- View2D: orthographic, looking down -Z with +Y up, as a 2D game sees its XY plane. 'center' is the world point
		  in the middle of the view and 'zoom' is pixels per world unit.
		- View3D: perspective, orbiting 'target' at 'distance', turned by 'yaw' (around +Y) and 'pitch' (up/down), in
		  degrees. Yaw 0 and pitch 0 look down -Z, like View2D.

		SetMode keeps what is on screen: switching from 2D to 3D looks at the same point of the XY plane at the same size,
		and back.

		Viewport coordinates are pixels from the top-left corner of the view. The render projection uses reversed depth
		(near = 1, far = 0; the far plane is infinite in 3D), like the rest of the engine. GetGizmoProjection gives an
		ordinary 0..1 depth projection with a finite far plane, for tools that expect one.
	*/
	class EditorCamera
	{
	public:
		enum class Mode { View2D, View3D };

		void SetViewportSize(float width, float height);
		glm::vec2 GetViewportSize() const { return m_ViewportSize; }

		Mode GetMode() const { return m_Mode; }
		bool Is2D() const { return m_Mode == Mode::View2D; }
		void SetMode(Mode mode);

		glm::mat4 GetView() const;
		glm::mat4 GetProjection() const;
		glm::mat4 GetGizmoProjection() const;
		glm::mat4 GetViewProjection() const { return GetProjection() * GetView(); }
		// For drawing the level: the 2D view in draw order, the 3D view sorted by depth.
		RS::SceneView GetSceneView(const glm::vec3& clearColor) const;

		glm::vec3 GetPosition() const;
		glm::vec3 GetForward() const;
		glm::vec3 GetRight() const;
		glm::vec3 GetUp() const;
		// The point the camera looks at and turns around. In 2D, the middle of the view on the plane Z = 0.
		glm::vec3 GetFocus() const;

		// The ray from the camera through a viewport pixel.
		Ray GetRay(const glm::vec2& pixel) const;
		// The viewport pixel of a world point. False if the point is behind the camera.
		bool WorldToViewport(const glm::vec3& world, glm::vec2& outPixel) const;
		// How many pixels one world unit covers at the focus.
		float GetPixelsPerUnit() const;
		// How many world units the view is high, at the focus.
		float GetVisibleHeight() const { return m_ViewportSize.y / GetPixelsPerUnit(); }

		// Moves the view so the scene follows the mouse by 'pixelDelta'.
		void Pan(const glm::vec2& pixelDelta);
		// Zooms by 'steps' mouse wheel steps, keeping the point under 'pixel' where it is.
		void Zoom(float steps, const glm::vec2& pixel);
		// Turns the 3D view around the target. Does nothing in 2D.
		void Orbit(const glm::vec2& pixelDelta);
		// Moves the 3D view along its own axes (right, up, forward), in world units.
		void Move(const glm::vec3& localDelta);
		// Centers the view on a sphere and zooms so it fills about half of the view.
		void Frame(const glm::vec3& center, float radius);
		// Centers the view on a world space box and zooms so it just fits, with a margin: 'fill' is the part of the
		// view's width or height the box may take (the tighter of the two). The 3D view keeps its angle and moves back
		// until all eight corners are inside the view; the 2D view fits the box's XY rectangle. A point (a box with no
		// size) is shown as a box 'pointSize' across.
		void FitBox(const glm::vec3& boxMin, const glm::vec3& boxMax, float fill = 0.85f, float pointSize = 100.f);
		// The angle the 3D view starts with when a level opens: from the front, a little above and to the side.
		void SetDefaultAngle();
		void Reset();

		// ---- State, for saving and the remote commands. ----
		glm::vec2	center = glm::vec2(0.f);	// View2D
		float		zoom = 1.f;					// View2D
		glm::vec3	target = glm::vec3(0.f);	// View3D
		float		yaw = 0.f;					// View3D, degrees
		float		pitch = 0.f;				// View3D, degrees
		float		distance = 500.f;			// View3D
		float		fovY = 60.f;				// View3D, degrees

		static constexpr float MinZoom = 0.02f;
		static constexpr float MaxZoom = 50.f;
		static constexpr float MinDistance = 1.f;
		static constexpr float MaxDistance = 1000000.f;
		// Clamps the state to the limits above.
		void Validate();

	private:
		float GetAspect() const { return m_ViewportSize.y > 0.f ? m_ViewportSize.x / m_ViewportSize.y : 1.f; }
		// The distance at which the 3D view shows the same size as the 2D view at 'zoom'.
		float ZoomToDistance(float zoomValue) const;
		float DistanceToZoom(float distanceValue) const;

	private:
		Mode		m_Mode = Mode::View2D;
		glm::vec2	m_ViewportSize = glm::vec2(1.f);
	};
}
