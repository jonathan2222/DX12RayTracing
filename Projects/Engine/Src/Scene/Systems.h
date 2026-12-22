#pragma once

#include "ECS/System.h"

namespace RS
{
	// Computes WorldTransformComponent from TransformComponent and the parent chain (HierarchyComponent).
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
	};
}
