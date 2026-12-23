#pragma once

#include "ECS/System.h"
#include "Maths/GLMDefines.h"

#include <glm/glm.hpp>

namespace RS
{
	// Where the entity is drawn: its world transform, or where physics interpolates it to. For renderers, cameras and what
	// follows a body on the screen. Game rules use WorldTransformComponent.
	glm::mat4 GetRenderMatrix(const ECS::Registry& registry, ECS::Entity entity);

	// Computes WorldTransformComponent from TransformComponent, the parent chain (HierarchyComponent) and the joints that
	// entities are attached to (JointAttachmentComponent).
	// Runs while editing too, so the editor always sees current world transforms, and in fixed updates, so each one sees
	// what the one before it moved.
	class TransformSystem : public ECS::System
	{
	public:
		const char* GetName() const override { return "Transform"; }
		ECS::SystemPhase GetPhase() const override { return ECS::SystemPhase::Transform; }
		bool RunsWhileEditing() const override { return true; }
		void FixedUpdate(const ECS::SystemContext& context) override { Update(context); }
		void Update(const ECS::SystemContext& context) override;

		// Recomputes the world transform of one entity and its descendants right away, for code that moves an entity
		// and needs the result in the same frame.
		static void UpdateSubtree(ECS::Registry& registry, ECS::Entity entity);

		// What the entity's TransformComponent is relative to, in the world: its parent, or the joint of the parent that it is
		// attached to (JointAttachmentComponent). Identity without a parent.
		static glm::mat4 GetParentMatrix(const ECS::Registry& registry, ECS::Entity entity);

		// Changes the TransformComponent so that the entity is there in the world, and updates its subtree. The position
		// always changes. Shear is left out, and an axis that was mirrored stays so.
		static void SetWorldMatrix(ECS::Registry& registry, ECS::Entity entity, const glm::mat4& world, bool setRotation = true, bool setScale = true);
	};
}
