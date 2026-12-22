#pragma once

#include "Maths/GLMDefines.h"
#include "Scene/Components.h"
#include "Scene/Level.h"

#include <glm/glm.hpp>

#include <array>
#include <vector>

namespace RS
{
	struct ComponentInfo;

	/*
		The light in a level: its LightComponents and its LightingSettings, in the form the MeshRenderer uses. Colors here are
		linear and multiplied with their intensity; those of the components and settings are sRGB, as they were picked.
	*/
	struct SceneLight
	{
		LightType	type = LightType::Directional;
		glm::vec3	position = glm::vec3(0.f);
		glm::vec3	direction = glm::vec3(0.f, -1.f, 0.f);	// Where it shines. Normalized.
		glm::vec3	color = glm::vec3(1.f);
		float		range = 0.f;
		float		cosInner = 1.f;		// Spot: full brightness inside, none outside of the outer one.
		float		cosOuter = 0.f;
		bool		castShadows = true;
	};

	struct SceneLighting
	{
		std::vector<SceneLight>	lights;
		glm::vec3				ambientSky = glm::vec3(0.f);	// On what faces up,
		glm::vec3				ambientGround = glm::vec3(0.f);	// and on what faces down.
	};

	// The lights that are on, in visible layers. A level without any LightComponent gets GetDefaultSun.
	SceneLighting CollectLighting(const Level& level);
	SceneLight GetDefaultSun();

	// Those of 'lights' that can reach something the view shows: the directional ones, then the nearest. At most 'maxCount'.
	std::vector<SceneLight> SelectLights(const std::vector<SceneLight>& lights, const glm::mat4& viewProjection, size_t maxCount);

	// Where a view is seen from: a position with w = 1, or for an orthographic view the direction towards it with w = 0.
	glm::vec4 GetEye(const glm::mat4& viewProjection);

	// The six planes of the frustum of 'viewProjection' (D3D clip space, 0 <= z <= w), pointing inwards and normalized: left,
	// right, bottom, top, z = 0 and z = w (near and far, swapped with reversed depth).
	std::array<glm::vec4, 6> GetFrustumPlanes(const glm::mat4& viewProjection);

	glm::vec3 SRGBToLinear(const glm::vec3& color);

	// The fields of LightingSettings, for files, remote commands and widgets.
	const ComponentInfo& GetLightingSettingsInfo();
}
