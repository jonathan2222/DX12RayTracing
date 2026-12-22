#include "PreCompiled.h"
#include "Scene/Camera.h"

#include "Core/Input.h"
#include "Scene/Systems.h"

#include <glm/gtc/matrix_transform.hpp>

namespace RS
{
	namespace
	{
		// How far an orthographic camera in a 2D level sees, in front of it and behind it.
		constexpr float Range2D = 50000.f;

		glm::mat4 MakeProjection(const CameraComponent& camera, float aspect, bool is2D)
		{
			// Fields can be edited to anything: keep the projection valid.
			aspect = std::max(aspect, 0.001f);
			if (camera.orthographic)
			{
				const float halfHeight = std::max(camera.orthographicSize, 0.001f) * 0.5f;
				const float halfWidth = halfHeight * aspect;
				const float nearPlane = is2D ? -Range2D : camera.nearPlane;
				const float farPlane = is2D ? Range2D : std::max(camera.farPlane, camera.nearPlane + 0.001f);
				// Near and far swapped: reversed depth.
				return glm::orthoRH_ZO(-halfWidth, halfWidth, -halfHeight, halfHeight, farPlane, nearPlane);
			}
			const float nearPlane = std::max(camera.nearPlane, 0.001f);
			const float farPlane = std::max(camera.farPlane, nearPlane + 0.001f);
			const float fieldOfView = glm::radians(std::clamp(camera.fieldOfView, 1.f, 179.f));
			return glm::perspectiveRH_ZO(fieldOfView, aspect, farPlane, nearPlane);
		}
	}

	ECS::Entity FindActiveCamera(const Level& level)
	{
		const ECS::Registry& registry = level.GetRegistry();
		ECS::Entity best;
		int32 bestPriority = 0;
		uint32 candidates = 0;
		for (ECS::Entity entity : registry.GetEntitiesWith<CameraComponent>())
		{
			const CameraComponent& camera = *registry.TryGet<CameraComponent>(entity);
			if (!camera.active || (candidates > 0 && camera.priority < bestPriority))
				continue;
			candidates = candidates > 0 && camera.priority == bestPriority ? candidates + 1 : 1;
			best = entity;
			bestPriority = camera.priority;
		}
		if (candidates < 2)
			return best;

		// Several: the order in the component pool changes as components come and go, the draw order does not.
		best = ECS::NullEntity;
		level.ForEachInDrawOrder([&](ECS::Entity entity, const Layer&, uint32)
			{
				if (!best.IsNull())
					return;
				const CameraComponent* pCamera = registry.TryGet<CameraComponent>(entity);
				if (pCamera && pCamera->active && pCamera->priority == bestPriority)
					best = entity;
			});
		return best;
	}

	std::optional<SceneView> MakeCameraView(const Level& level, ECS::Entity camera, float aspect)
	{
		const ECS::Registry& registry = level.GetRegistry();
		const CameraComponent* pCamera = registry.TryGet<CameraComponent>(camera);
		if (!pCamera)
			return std::nullopt;

		SceneView view;
		glm::vec3 up(0.f, 1.f, 0.f);
		if (registry.Has<WorldTransformComponent>(camera))
		{
			const glm::mat4 world = GetRenderMatrix(registry, camera);
			view.position = glm::vec3(world[3]);
			// The axes without their scale. A scale of 0 leaves no direction: look along the world's.
			const glm::vec3 axisY = glm::vec3(world[1]);
			const glm::vec3 axisZ = glm::vec3(world[2]);
			if (glm::length(axisY) > 1e-6f && glm::length(axisZ) > 1e-6f)
			{
				const glm::vec3 y = glm::normalize(axisY);
				const glm::vec3 z = glm::normalize(axisZ);
				if (glm::length(glm::cross(y, z)) > 1e-4f)
				{
					view.forward = -z;
					up = y;
				}
			}
		}
		view.view = glm::lookAtRH(view.position, view.position + view.forward, up);
		view.projection = MakeProjection(*pCamera, aspect, level.GetSettings().Is2D());
		view.clearColor = pCamera->clearColor;
		view.depthSorted = !level.GetSettings().Is2D();
		return view;
	}

	std::optional<glm::vec3> ViewPointToPlane(const SceneView& view, const glm::vec2& pointInView, float planeZ)
	{
		const glm::mat4 inverse = glm::inverse(view.GetViewProjection());
		const glm::vec2 ndc(pointInView.x * 2.f - 1.f, 1.f - pointInView.y * 2.f);
		const auto unproject = [&](float depth)
			{
				const glm::vec4 point = inverse * glm::vec4(ndc, depth, 1.f);
				return glm::vec3(point) / point.w;
			};
		const glm::vec3 nearPoint = unproject(1.f); // Reversed depth.
		const glm::vec3 farPoint = unproject(0.f);
		const float distance = farPoint.z - nearPoint.z;
		if (std::abs(distance) < 1e-6f)
			return std::nullopt; // Along the plane.
		const float t = (planeZ - nearPoint.z) / distance;
		if (!(t >= 0.f && t <= 1.f)) // Also not a number.
			return std::nullopt;
		glm::vec3 point = glm::mix(nearPoint, farPoint, t);
		point.z = planeZ;
		return point;
	}

	std::optional<SceneView> GetPlayerView(const Level& level)
	{
		const glm::vec2 size = Input::Get()->GetViewSize();
		return MakeCameraView(level, FindActiveCamera(level), size.x / size.y);
	}

	std::optional<glm::vec3> GetMousePosInLevel(const Level& level, float planeZ)
	{
		const std::optional<SceneView> view = GetPlayerView(level);
		return view ? ViewPointToPlane(*view, Input::Get()->GetMousePosInView(), planeZ) : std::nullopt;
	}

	CameraComponent MakeDefaultCamera(LevelDimension dimension)
	{
		CameraComponent camera;
		camera.orthographic = dimension == LevelDimension::TwoD;
		return camera;
	}
}
