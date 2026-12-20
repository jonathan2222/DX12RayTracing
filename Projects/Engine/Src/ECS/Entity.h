#pragma once

#include "Types.h"

#include <functional>

namespace RS::ECS
{
	/*
		A handle to an entity in a Registry. An entity is only an id: all data lives in components.

		The index is reused after the entity is destroyed; the generation tells the old handle apart from the new one,
		so a stale handle is never mistaken for a live entity (Registry::IsValid).
	*/
	struct Entity
	{
		static constexpr uint32 InvalidIndex = 0xFFFFFFFF;

		uint32 index = InvalidIndex;
		uint32 generation = 0;

		constexpr bool IsNull() const { return index == InvalidIndex; }
		constexpr explicit operator bool() const { return !IsNull(); }

		// One number for the handle, for tools and files. FromId(ToId()) gives the same handle back.
		constexpr uint64 ToId() const { return IsNull() ? 0 : ((uint64)generation << 32) | (uint64)(index + 1); }
		static constexpr Entity FromId(uint64 id)
		{
			if (id == 0)
				return Entity{};
			return Entity{ (uint32)(id & 0xFFFFFFFF) - 1, (uint32)(id >> 32) };
		}

		constexpr bool operator==(const Entity& other) const = default;
	};

	inline constexpr Entity NullEntity = Entity{};
}

template<>
struct std::hash<RS::ECS::Entity>
{
	size_t operator()(const RS::ECS::Entity& entity) const noexcept { return std::hash<uint64>()(((uint64)entity.generation << 32) | entity.index); }
};
