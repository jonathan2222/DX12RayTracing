#include "PreCompiled.h"
#include "EditorCamera.h"

#include <glm/gtc/matrix_transform.hpp>

namespace
{
	// The 2D view looks down from this height, and sees everything between its near and far planes.
	const float s_2DEyeHeight = 50000.f;
	const float s_2DNear = 1.f;
	const float s_2DFar = 100000.f;
	const float s_3DNear = 0.1f;
	const float s_GizmoFar = 10000000.f;
	const float s_MaxPitch = 89.f;
	const float s_OrbitDegreesPerPixel = 0.3f;
	const float s_ZoomPerStep = 1.15f;
	const float s_PointExtent = 1e-4f;	// FitBox: a box no bigger than this is a point.
}

void RSE::EditorCamera::SetViewportSize(float width, float height)
{
	m_ViewportSize = glm::vec2(std::max(width, 1.f), std::max(height, 1.f));
}

void RSE::EditorCamera::SetMode(Mode mode)
{
	if (mode == m_Mode)
		return;

	// Keep the same point of the XY plane in the middle of the view, at the same size. The 3D view keeps the angle it
	// had last time.
	if (mode == Mode::View3D)
	{
		target = glm::vec3(center, 0.f);
		distance = ZoomToDistance(zoom);
	}
	else
	{
		center = glm::vec2(target);
		zoom = DistanceToZoom(distance);
	}
	m_Mode = mode;
	Validate();
}

glm::mat4 RSE::EditorCamera::GetView() const
{
	const glm::vec3 position = GetPosition();
	return glm::lookAt(position, position + GetForward(), GetUp());
}

glm::mat4 RSE::EditorCamera::GetProjection() const
{
	if (Is2D())
	{
		const glm::vec2 half = m_ViewportSize * 0.5f / zoom;
		// Near and far swapped: reversed depth.
		return glm::orthoRH_ZO(-half.x, half.x, -half.y, half.y, s_2DFar, s_2DNear);
	}

	// Reversed depth with an infinite far plane: depth = near / -viewZ.
	const float f = 1.f / std::tan(glm::radians(fovY) * 0.5f);
	glm::mat4 projection(0.f);
	projection[0][0] = f / GetAspect();
	projection[1][1] = f;
	projection[2][3] = -1.f;
	projection[3][2] = s_3DNear;
	return projection;
}

RS::SceneView RSE::EditorCamera::GetSceneView(const glm::vec3& clearColor) const
{
	RS::SceneView view;
	view.view = GetView();
	view.projection = GetProjection();
	view.position = GetPosition();
	view.forward = GetForward();
	view.clearColor = clearColor;
	view.depthSorted = !Is2D();
	return view;
}

glm::mat4 RSE::EditorCamera::GetGizmoProjection() const
{
	if (Is2D())
	{
		const glm::vec2 half = m_ViewportSize * 0.5f / zoom;
		return glm::orthoRH_ZO(-half.x, half.x, -half.y, half.y, s_2DNear, s_2DFar);
	}
	return glm::perspectiveRH_ZO(glm::radians(fovY), GetAspect(), s_3DNear, s_GizmoFar);
}

glm::vec3 RSE::EditorCamera::GetPosition() const
{
	if (Is2D())
		return glm::vec3(center, s_2DEyeHeight);
	return target - GetForward() * distance;
}

glm::vec3 RSE::EditorCamera::GetForward() const
{
	if (Is2D())
		return glm::vec3(0.f, 0.f, -1.f);
	const float yawRad = glm::radians(yaw);
	const float pitchRad = glm::radians(pitch);
	return -glm::vec3(std::cos(pitchRad) * std::sin(yawRad), std::sin(pitchRad), std::cos(pitchRad) * std::cos(yawRad));
}

glm::vec3 RSE::EditorCamera::GetRight() const
{
	if (Is2D())
		return glm::vec3(1.f, 0.f, 0.f);
	return glm::normalize(glm::cross(GetForward(), glm::vec3(0.f, 1.f, 0.f)));
}

glm::vec3 RSE::EditorCamera::GetUp() const
{
	if (Is2D())
		return glm::vec3(0.f, 1.f, 0.f);
	return glm::cross(GetRight(), GetForward());
}

glm::vec3 RSE::EditorCamera::GetFocus() const
{
	return Is2D() ? glm::vec3(center, 0.f) : target;
}

RSE::Ray RSE::EditorCamera::GetRay(const glm::vec2& pixel) const
{
	const glm::vec2 ndc(pixel.x / m_ViewportSize.x * 2.f - 1.f, 1.f - pixel.y / m_ViewportSize.y * 2.f);
	Ray ray;
	if (Is2D())
	{
		const glm::vec2 half = m_ViewportSize * 0.5f / zoom;
		ray.origin = glm::vec3(center + ndc * half, s_2DEyeHeight);
		ray.direction = glm::vec3(0.f, 0.f, -1.f);
		return ray;
	}

	const float tanHalf = std::tan(glm::radians(fovY) * 0.5f);
	ray.origin = GetPosition();
	ray.direction = glm::normalize(GetForward() + GetRight() * (ndc.x * tanHalf * GetAspect()) + GetUp() * (ndc.y * tanHalf));
	return ray;
}

bool RSE::EditorCamera::WorldToViewport(const glm::vec3& world, glm::vec2& outPixel) const
{
	const glm::vec4 clip = GetViewProjection() * glm::vec4(world, 1.f);
	if (clip.w <= 1e-5f)
		return false;
	const glm::vec2 ndc = glm::vec2(clip) / clip.w;
	outPixel = glm::vec2((ndc.x * 0.5f + 0.5f) * m_ViewportSize.x, (0.5f - ndc.y * 0.5f) * m_ViewportSize.y);
	return true;
}

float RSE::EditorCamera::GetPixelsPerUnit() const
{
	return Is2D() ? zoom : DistanceToZoom(distance);
}

void RSE::EditorCamera::Pan(const glm::vec2& pixelDelta)
{
	if (Is2D())
	{
		center.x -= pixelDelta.x / zoom;
		center.y += pixelDelta.y / zoom;
		return;
	}
	const float unitsPerPixel = 1.f / GetPixelsPerUnit();
	target -= GetRight() * (pixelDelta.x * unitsPerPixel);
	target += GetUp() * (pixelDelta.y * unitsPerPixel);
}

void RSE::EditorCamera::Zoom(float steps, const glm::vec2& pixel)
{
	if (Is2D())
	{
		const glm::vec3 before = GetRay(pixel).origin;
		zoom = std::clamp(zoom * std::pow(s_ZoomPerStep, steps), MinZoom, MaxZoom);
		const glm::vec3 after = GetRay(pixel).origin;
		center += glm::vec2(before - after);
		return;
	}

	// Scale the camera around the point under the cursor at the target's depth: that point stays where it is.
	const Ray ray = GetRay(pixel);
	const glm::vec3 pivot = ray.origin + ray.direction * (distance / std::max(glm::dot(ray.direction, GetForward()), 1e-3f));
	const float newDistance = std::clamp(distance * std::pow(s_ZoomPerStep, -steps), MinDistance, MaxDistance);
	const float scale = newDistance / distance;
	target = pivot + (target - pivot) * scale;
	distance = newDistance;
}

void RSE::EditorCamera::Orbit(const glm::vec2& pixelDelta)
{
	if (Is2D())
		return;
	yaw = std::fmod(yaw - pixelDelta.x * s_OrbitDegreesPerPixel, 360.f);
	pitch = std::clamp(pitch + pixelDelta.y * s_OrbitDegreesPerPixel, -s_MaxPitch, s_MaxPitch);
}

void RSE::EditorCamera::Move(const glm::vec3& localDelta)
{
	if (Is2D())
		return;
	target += GetRight() * localDelta.x + GetUp() * localDelta.y + GetForward() * localDelta.z;
}

void RSE::EditorCamera::Frame(const glm::vec3& frameCenter, float radius)
{
	radius = std::max(radius, 1.f);
	target = frameCenter;
	center = glm::vec2(frameCenter);
	// The sphere fills about half of the smaller side of the view.
	zoom = 0.5f * std::min(m_ViewportSize.x, m_ViewportSize.y) / (2.f * radius);
	distance = ZoomToDistance(zoom);
	Validate();
}

void RSE::EditorCamera::FitBox(const glm::vec3& boxMin, const glm::vec3& boxMax, float fill, float pointSize)
{
	glm::vec3 lo = glm::min(boxMin, boxMax);
	glm::vec3 hi = glm::max(boxMin, boxMax);
	const glm::vec3 boxCenter = (lo + hi) * 0.5f;
	fill = std::clamp(fill, 0.1f, 1.f);

	if (Is2D())
	{
		// Only the XY rectangle matters to the orthographic view. A line fits by its length; a point gets 'pointSize'.
		glm::vec2 size = glm::vec2(hi - lo);
		if (std::max(size.x, size.y) <= s_PointExtent)
			size = glm::vec2(pointSize);
		size = glm::max(size, glm::vec2(1e-3f));
		center = glm::vec2(boxCenter);
		zoom = std::min(m_ViewportSize.x * fill / size.x, m_ViewportSize.y * fill / size.y);
		target = glm::vec3(center, 0.f);
		distance = ZoomToDistance(zoom);
		Validate();
		return;
	}

	// A point (an entity with nothing to show) gets 'pointSize', so it is not zoomed into infinitely. A flat box (a
	// sprite, a ground plane) keeps its real shape: its other axes give it a size.
	const glm::vec3 extent = hi - lo;
	if (std::max({ extent.x, extent.y, extent.z }) <= s_PointExtent)
	{
		lo = boxCenter - glm::vec3(pointSize * 0.5f);
		hi = boxCenter + glm::vec3(pointSize * 0.5f);
	}

	// The camera sits at target - forward * distance. A corner at r = corner - target is at depth distance + dot(r, F)
	// and must satisfy |dot(r, R)| <= depth * tanX and |dot(r, U)| <= depth * tanY. The smallest distance that holds
	// for all eight corners fits the box.
	const glm::vec3 forward = GetForward();
	const glm::vec3 right = GetRight();
	const glm::vec3 up = GetUp();
	const float tanY = std::tan(glm::radians(fovY) * 0.5f) * fill;
	const float tanX = tanY * GetAspect();
	float needed = MinDistance;
	for (int i = 0; i < 8; ++i)
	{
		const glm::vec3 corner((i & 1) ? hi.x : lo.x, (i & 2) ? hi.y : lo.y, (i & 4) ? hi.z : lo.z);
		const glm::vec3 r = corner - boxCenter;
		const float x = std::abs(glm::dot(r, right));
		const float y = std::abs(glm::dot(r, up));
		const float z = glm::dot(r, forward);
		needed = std::max(needed, x / tanX - z);
		needed = std::max(needed, y / tanY - z);
		needed = std::max(needed, 1.f - z);	// The whole box in front of the camera.
	}

	target = boxCenter;
	distance = needed;
	center = glm::vec2(boxCenter);
	zoom = DistanceToZoom(distance);
	Validate();
}

void RSE::EditorCamera::SetDefaultAngle()
{
	yaw = 30.f;
	pitch = 25.f;	// Positive pitch looks down.
}

void RSE::EditorCamera::Reset()
{
	center = glm::vec2(0.f);
	zoom = 1.f;
	target = glm::vec3(0.f);
	yaw = 0.f;
	pitch = 0.f;
	distance = ZoomToDistance(1.f);
	Validate();
}

void RSE::EditorCamera::Validate()
{
	zoom = std::clamp(std::isfinite(zoom) ? zoom : 1.f, MinZoom, MaxZoom);
	distance = std::clamp(std::isfinite(distance) ? distance : 500.f, MinDistance, MaxDistance);
	pitch = std::clamp(std::isfinite(pitch) ? pitch : 0.f, -s_MaxPitch, s_MaxPitch);
	yaw = std::isfinite(yaw) ? std::fmod(yaw, 360.f) : 0.f;
	fovY = std::clamp(fovY, 10.f, 120.f);
}

float RSE::EditorCamera::ZoomToDistance(float zoomValue) const
{
	// Pixels per unit at the target = viewport height / (2 * distance * tan(fov / 2)).
	return m_ViewportSize.y / (2.f * std::max(zoomValue, 1e-6f) * std::tan(glm::radians(fovY) * 0.5f));
}

float RSE::EditorCamera::DistanceToZoom(float distanceValue) const
{
	return m_ViewportSize.y / (2.f * std::max(distanceValue, 1e-6f) * std::tan(glm::radians(fovY) * 0.5f));
}
