#include "PreCompiled.h"
#include "Scene/Components.h"

#include <glm/gtc/matrix_transform.hpp>

glm::mat4 RS::TransformComponent::GetLocalMatrix() const
{
	glm::mat4 matrix = glm::translate(glm::mat4(1.f), position);
	matrix = glm::rotate(matrix, glm::radians(rotation.z), glm::vec3(0.f, 0.f, 1.f));
	matrix = glm::rotate(matrix, glm::radians(rotation.y), glm::vec3(0.f, 1.f, 0.f));
	matrix = glm::rotate(matrix, glm::radians(rotation.x), glm::vec3(1.f, 0.f, 0.f));
	return glm::scale(matrix, scale);
}
