#pragma once

#include "Maths/GLMDefines.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace RS
{
	// A place and a direction, without scale.
	struct Pose
	{
		glm::vec3 position = glm::vec3(0.f);
		glm::quat rotation = glm::quat(1.f, 0.f, 0.f, 0.f);

		glm::mat4 GetMatrix() const;
		// Where 'child', which is relative to this pose, is in the space this pose is in.
		Pose operator*(const Pose& child) const { return { position + rotation * child.position, rotation * child.rotation }; }
		Pose GetInverse() const;

		// 't' 0 is 'a' and 1 is 'b'. It turns the short way.
		static Pose Interpolate(const Pose& a, const Pose& b, float t);
	};

	// The parts of a transform. Shear, which a turned child of an unevenly scaled parent has, is left out. A mirrored
	// transform has a negative X scale.
	struct TransformParts
	{
		Pose		pose;
		glm::vec3	scale = glm::vec3(1.f);
	};
	TransformParts DecomposeTransform(const glm::mat4& matrix);

	// The Euler angles (degrees) of TransformComponent's rotation order, R = Rz * Ry * Rx, that are closest to 'previous'.
	// 'rotation' must not have scale.
	glm::vec3 GetEulerAngles(const glm::mat3& rotation, const glm::vec3& previous);
}
