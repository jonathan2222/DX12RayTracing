#pragma once

#include "Types.h"

namespace RS
{
	// Names an entity of a level for good: it is saved with the level, and kept by undo and by Stop, while the handle
	// (ECS::Entity) changes every time the level is loaded. Unique in its level, never used again, and at most 2^53 - 1,
	// so that it fits a JSON number everywhere. The level gives it (Level::GetId).
	using EntityId = uint64;
	inline constexpr EntityId InvalidEntityId = 0;
	inline constexpr EntityId MaxEntityId = (1ull << 53) - 1;

	/*
		A component's reference to an entity of the same level. Describe it with ComponentReflection to save and edit it.

			ECS::Entity target = level.Resolve(turret.target);	// Null if there is none, or it was destroyed.
			turret.target = level.GetRef(target);

		Looking it up costs a hash lookup, so do it once per update rather than once per use.
	*/
	struct EntityRef
	{
		EntityId id = InvalidEntityId;

		constexpr bool IsNull() const { return id == InvalidEntityId; }
		constexpr bool operator==(const EntityRef& other) const = default;
	};
}
