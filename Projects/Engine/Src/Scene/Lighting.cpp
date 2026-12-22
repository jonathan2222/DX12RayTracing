#include "PreCompiled.h"
#include "Scene/Lighting.h"

#include "Scene/ComponentReflection.h"
#include "Scene/Systems.h"

#include <algorithm>

namespace RS
{
	SceneLight GetDefaultSun()
	{
		SceneLight sun;
		sun.direction = glm::normalize(glm::vec3(0.5f, -1.f, -0.2f));
		return sun;
	}

	SceneLighting CollectLighting(const Level& level)
	{
		SceneLighting lighting;
		const LightingSettings& settings = level.GetSettings().lighting;
		const float ambient = std::max(settings.ambientIntensity, 0.f);
		lighting.ambientSky = SRGBToLinear(settings.skyColor) * ambient;
		lighting.ambientGround = SRGBToLinear(settings.groundColor) * ambient;

		const ECS::Registry& registry = level.GetRegistry();
		const std::vector<ECS::Entity>& entities = registry.GetEntitiesWith<LightComponent>();
		if (entities.empty())
		{
			lighting.lights.push_back(GetDefaultSun());
			return lighting;
		}
		for (ECS::Entity entity : entities)
		{
			const LightComponent& component = *registry.TryGet<LightComponent>(entity);
			const HierarchyComponent* pHierarchy = registry.TryGet<HierarchyComponent>(entity);
			const Layer* pLayer = pHierarchy ? level.GetLayer(pHierarchy->layer) : nullptr;
			const bool isLocal = component.type != LightType::Directional;
			if (!component.enabled || !pLayer || !pLayer->visible || component.intensity <= 0.f || (isLocal && component.range <= 0.f))
				continue;

			SceneLight light;
			light.type = component.type;
			const glm::mat4 world = GetRenderMatrix(registry, entity);
			light.position = glm::vec3(world[3]);
			const glm::vec3 direction = -glm::vec3(world[2]);
			if (const float length = glm::length(direction); length > 0.f)
				light.direction = direction / length;
			light.color = SRGBToLinear(component.color) * component.intensity;
			light.range = component.range;
			const float outer = std::clamp(component.outerAngle, 0.1f, 179.f);
			const float inner = std::clamp(component.innerAngle, 0.f, outer);
			light.cosOuter = std::cos(glm::radians(outer * 0.5f));
			light.cosInner = std::cos(glm::radians(inner * 0.5f));
			light.castShadows = component.castShadows;
			lighting.lights.push_back(light);
		}
		return lighting;
	}

	std::vector<SceneLight> SelectLights(const std::vector<SceneLight>& lights, const glm::mat4& viewProjection, size_t maxCount)
	{
		const std::array<glm::vec4, 6> planes = GetFrustumPlanes(viewProjection);
		// An orthographic view is seen from the middle of its near plane.
		glm::vec4 eye = GetEye(viewProjection);
		if (eye.w == 0.f)
		{
			eye = glm::inverse(viewProjection) * glm::vec4(0.f, 0.f, 1.f, 1.f);
			eye /= eye.w;
		}

		struct Candidate { const SceneLight* pLight; float distance; };
		std::vector<Candidate> candidates;
		for (const SceneLight& light : lights)
		{
			if (light.type == LightType::Directional)
			{
				candidates.push_back({ &light, -FLT_MAX });
				continue;
			}
			const bool reaches = std::all_of(planes.begin(), planes.end(), [&](const glm::vec4& plane)
				{ return glm::dot(glm::vec3(plane), light.position) + plane.w >= -light.range; });
			if (reaches)
				candidates.push_back({ &light, glm::distance(light.position, glm::vec3(eye)) - light.range });
		}
		std::stable_sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) { return a.distance < b.distance; });

		std::vector<SceneLight> selected;
		for (size_t i = 0; i < std::min(candidates.size(), maxCount); ++i)
			selected.push_back(*candidates[i].pLight);
		return selected;
	}

	glm::vec4 GetEye(const glm::mat4& viewProjection)
	{
		// The one point that every ray of the view goes through has x = y = w = 0 in clip space.
		const glm::vec4 eye = glm::inverse(viewProjection) * glm::vec4(0.f, 0.f, 1.f, 0.f);
		const float length = glm::length(glm::vec3(eye));
		if (std::abs(eye.w) > length * 1e-8f)
			return eye / eye.w;
		return glm::vec4(length > 0.f ? glm::vec3(eye) / length : glm::vec3(0.f, 0.f, 1.f), 0.f);
	}

	std::array<glm::vec4, 6> GetFrustumPlanes(const glm::mat4& m)
	{
		auto row = [&](int i) { return glm::vec4(m[0][i], m[1][i], m[2][i], m[3][i]); };
		std::array<glm::vec4, 6> planes = { row(3) + row(0), row(3) - row(0), row(3) + row(1), row(3) - row(1), row(2), row(3) - row(2) };
		for (glm::vec4& plane : planes)
		{
			const float length = glm::length(glm::vec3(plane));
			if (length > 0.f)
				plane /= length;
		}
		return planes;
	}

	glm::vec3 SRGBToLinear(const glm::vec3& color)
	{
		const auto convert = [](float c) { return c <= 0.04045f ? std::max(c, 0.f) / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); };
		return { convert(color.r), convert(color.g), convert(color.b) };
	}

	const ComponentInfo& GetLightingSettingsInfo()
	{
		static const ComponentInfo s_Info = []()
			{
				ComponentInfo info;
				info.name = "Lighting";
				ComponentReflection::Builder<LightingSettings>(info)
					.Field("Sky Color", &LightingSettings::skyColor, FieldHint::Color).Tooltip("Of the ambient light on what faces up. Not drawn as a background.")
					.Field("Ground Color", &LightingSettings::groundColor, FieldHint::Color).Tooltip("Of the ambient light on what faces down.")
					.Field("Ambient Intensity", &LightingSettings::ambientIntensity, FieldHint::None, 0.01f).Range(0.f)
						.Tooltip("How bright it is where no light reaches.")
					.Field("Exposure", &LightingSettings::exposure, FieldHint::None, 0.05f).Range(-16.f, 16.f)
						.Tooltip("Makes all meshes brighter or darker. 1 more is twice as bright.");
				return info;
			}();
		return s_Info;
	}
}
