#include "PreCompiled.h"
#include "Scene/TransformMath.h"

#include <glm/gtc/matrix_transform.hpp>

namespace RS
{
	namespace
	{
		// Brings an angle to within 180 degrees of 'reference'.
		float NearestAngle(float angle, float reference)
		{
			return angle + 360.f * std::round((reference - angle) / 360.f);
		}
	}

	glm::mat4 Pose::GetMatrix() const
	{
		glm::mat4 matrix = glm::mat4_cast(rotation);
		matrix[3] = glm::vec4(position, 1.f);
		return matrix;
	}

	Pose Pose::GetInverse() const
	{
		const glm::quat inverse = glm::conjugate(rotation);
		return { inverse * -position, inverse };
	}

	Pose Pose::Interpolate(const Pose& a, const Pose& b, float t)
	{
		return { glm::mix(a.position, b.position, t), glm::normalize(glm::slerp(a.rotation, b.rotation, t)) };
	}

	TransformParts DecomposeTransform(const glm::mat4& matrix)
	{
		TransformParts parts;
		parts.pose.position = glm::vec3(matrix[3]);
		glm::vec3 x(matrix[0]), y(matrix[1]), z(matrix[2]);
		parts.scale = glm::vec3(glm::length(x), glm::length(y), glm::length(z));
		if (glm::dot(glm::cross(x, y), z) < 0.f)
			parts.scale.x = -parts.scale.x;

		// An axis with a scale of 0 has no direction: the other two decide it.
		const float smallest = 1e-12f;
		const bool hasX = std::abs(parts.scale.x) > smallest, hasY = parts.scale.y > smallest, hasZ = parts.scale.z > smallest;
		if (hasX) x /= parts.scale.x;
		if (hasY) y /= parts.scale.y;
		if (hasZ) z /= parts.scale.z;
		if ((int)hasX + (int)hasY + (int)hasZ < 2)
			return parts;
		if (!hasX) x = glm::cross(y, z);
		else if (!hasY) y = glm::cross(z, x);
		// At right angles to each other, also if there was shear.
		x = glm::normalize(x);
		y -= x * glm::dot(x, y);
		if (glm::length(y) < 1e-6f)
			return parts;
		y = glm::normalize(y);
		parts.pose.rotation = glm::normalize(glm::quat_cast(glm::mat3(x, y, glm::cross(x, y))));
		return parts;
	}

	glm::vec3 GetEulerAngles(const glm::mat3& r, const glm::vec3& previous)
	{
		// r[col][row]. r(2,0) = -sin(y), r(2,1) = cos(y) sin(x), r(2,2) = cos(y) cos(x), r(1,0) = sin(z) cos(y),
		// r(0,0) = cos(z) cos(y).
		glm::vec3 a;
		const float sinY = -r[0][2];
		const float cosY = std::hypot(r[0][0], r[0][1]);
		a.y = std::atan2(sinY, cosY); // Exact near 90 degrees too, which asin is not.
		if (cosY > 1e-3f)
		{
			a.x = std::atan2(r[1][2], r[2][2]);
			a.z = std::atan2(r[0][1], r[0][0]);
		}
		else // Gimbal lock: only x - z (or x + z) is known. Keep z as it was.
		{
			a.z = glm::radians(previous.z);
			const float zx = std::atan2(-r[2][1], r[1][1]); // x - z * sign(sinY), with z = 0
			a.x = zx + (sinY > 0.f ? a.z : -a.z);
		}
		glm::vec3 first = glm::degrees(a);
		// The same rotation written the other way: (x + 180, 180 - y, z + 180).
		glm::vec3 second(first.x + 180.f, 180.f - first.y, first.z + 180.f);
		for (int i = 0; i < 3; ++i)
		{
			first[i] = NearestAngle(first[i], previous[i]);
			second[i] = NearestAngle(second[i], previous[i]);
		}
		const auto cost = [&](const glm::vec3& v) { const glm::vec3 d = glm::abs(v - previous); return d.x + d.y + d.z; };
		return cost(first) <= cost(second) ? first : second;
	}
}
