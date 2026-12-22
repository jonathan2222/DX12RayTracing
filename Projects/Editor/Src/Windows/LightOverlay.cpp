#include "PreCompiled.h"
#include "LightOverlay.h"

#include "Scene/Level.h"
#include "Scene/Systems.h"

#include <glm/gtc/constants.hpp>

using namespace RS;

namespace
{
	void DrawCircle(const RSE::WorldOverlay& overlay, const glm::vec3& center, const glm::vec3& axisX, const glm::vec3& axisY, ImU32 color, float thickness)
	{
		constexpr int Count = 48;
		glm::vec3 last = center + axisX;
		for (int i = 1; i <= Count; ++i)
		{
			const float angle = glm::two_pi<float>() * (float)i / (float)Count;
			const glm::vec3 next = center + axisX * std::cos(angle) + axisY * std::sin(angle);
			overlay.DrawLine(last, next, color, thickness);
			last = next;
		}
	}

	// How many world units one pixel is, where 'position' is.
	float GetUnitsPerPixel(const RSE::WorldOverlay& overlay, const glm::vec3& position)
	{
		const glm::mat4& m = overlay.viewProjection;
		const float w = (m * glm::vec4(position, 1.f)).w;
		return std::abs(w) / glm::length(glm::vec3(m[0][0], m[1][0], m[2][0])) * 2.f / std::max(overlay.size.x, 1.f);
	}
}

void RSE::DrawLight(const WorldOverlay& overlay, const Level& level, ECS::Entity entity, float thickness)
{
	const LightComponent* pLight = level.GetRegistry().TryGet<LightComponent>(entity);
	if (!pLight)
		return;
	const glm::mat4 world = GetRenderMatrix(level.GetRegistry(), entity);
	const glm::vec3 position(world[3]);
	const auto axis = [&](int index)
		{
			const glm::vec3 v(world[index]);
			const float length = glm::length(v);
			return length > 0.f ? v / length : glm::vec3(index == 0, index == 1, index == 2);
		};
	const glm::vec3 right = axis(0), up = axis(1), forward = -axis(2);
	const ImU32 color = IM_COL32(255, 214, 110, pLight->enabled ? 230 : 110);
	const ImU32 dimColor = IM_COL32(255, 214, 110, pLight->enabled ? 110 : 60);

	switch (pLight->type)
	{
	case LightType::Directional:
	{
		// The same size on the screen wherever it is: it has no size in the level.
		const float unit = GetUnitsPerPixel(overlay, position);
		const float radius = 18.f * unit, length = 90.f * unit, head = 9.f * unit;
		DrawCircle(overlay, position, right * radius, up * radius, color, thickness);
		for (const glm::vec3& offset : { right, up, -right, -up })
		{
			const glm::vec3 start = position + offset * radius;
			const glm::vec3 end = start + forward * length;
			overlay.DrawLine(start, end, color, thickness);
			overlay.DrawLine(end, end - forward * head + offset * head * 0.5f, color, thickness);
			overlay.DrawLine(end, end - forward * head - offset * head * 0.5f, color, thickness);
		}
		break;
	}
	case LightType::Point:
	{
		const float range = pLight->range;
		DrawCircle(overlay, position, glm::vec3(range, 0.f, 0.f), glm::vec3(0.f, range, 0.f), color, thickness);
		DrawCircle(overlay, position, glm::vec3(range, 0.f, 0.f), glm::vec3(0.f, 0.f, range), color, thickness);
		DrawCircle(overlay, position, glm::vec3(0.f, range, 0.f), glm::vec3(0.f, 0.f, range), color, thickness);
		break;
	}
	case LightType::Spot:
	{
		const float outer = glm::radians(std::clamp(pLight->outerAngle, 0.1f, 179.f) * 0.5f);
		const float inner = std::min(glm::radians(std::max(pLight->innerAngle, 0.f) * 0.5f), outer);
		for (const auto& [angle, angleColor] : { std::pair{ outer, color }, std::pair{ inner, dimColor } })
		{
			const glm::vec3 center = position + forward * (pLight->range * std::cos(angle));
			const float radius = pLight->range * std::sin(angle);
			DrawCircle(overlay, center, right * radius, up * radius, angleColor, thickness);
			for (const glm::vec3& side : { right, up, -right, -up })
				overlay.DrawLine(position, center + side * radius, angleColor, thickness);
		}
		break;
	}
	}
}
