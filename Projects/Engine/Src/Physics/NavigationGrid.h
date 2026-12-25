#pragma once

#include "Physics/PhysicsWorld.h"

#include <vector>

namespace RS
{
	struct NavigationGridDesc
	{
		glm::vec3		center = glm::vec3(0.f);	// Of the box that is searched for ground. Its upper side has to be above all of it.
		glm::vec3		size = glm::vec3(50.f, 20.f, 50.f);
		float			cellSize = 0.4f;
		CharacterShape	shape;						// Who walks there.
		uint32			layers = CollisionLayers::AllMask;
		uint32			minCells = 12;				// Places with fewer cells than this, such as the top of a crate, do not count.
	};

	/*
		Where characters can walk, so that they find a way around things:

			NavigationGrid grid;
			grid.Build(PhysicsSystem::GetWorld(context), { .center = middle, .size = { 40.f, 20.f, 80.f } });	// In OnStart.
			std::vector<glm::vec3> path = grid.FindPath(feet, goal);		// Empty: there is no way.

		Walk to each point in turn with PhysicsWorld::MoveCharacter. The grid knows the bodies that never move, as they were when
		it was built: build it again if they change. It does not know moving bodies and other characters, so a game keeps its
		characters apart itself. It has one height for each place, the highest: no floors above each other.
	*/
	class NavigationGrid
	{
	public:
		// Takes a while for a large grid (about 5 microseconds for each cell), so not in every frame.
		void Build(const PhysicsWorld& world, const NavigationGridDesc& desc);
		bool IsEmpty() const { return m_Cells.empty(); }

		bool IsWalkable(const glm::vec3& position) const;
		// The nearest place to stand, no further than 'maxDistance' along the ground. With 'from', only one that can be reached from there.
		std::optional<glm::vec3> FindNearest(const glm::vec3& position, float maxDistance, const glm::vec3* pFrom = nullptr) const;
		// Whether nothing is in the way of who walks straight from 'from' to 'to'.
		bool CanWalkStraight(const glm::vec3& from, const glm::vec3& to) const;
		// The corners of a short way, and its end. If 'from' or 'to' is not walkable, the nearest place within 'maxDistance' is
		// used instead.
		std::vector<glm::vec3> FindPath(const glm::vec3& from, const glm::vec3& to, float maxDistance = 2.f) const;

	private:
		struct Cell
		{
			float	height = 0.f;
			int32	region = -1;		// Those with the same number can reach each other. Below 0: not walkable.
			uint8	links = 0;			// A bit for each neighbour that can be walked to.
			uint8	isNarrow = false;	// Beside something.
		};

		int32 FindCell(const glm::vec3& position) const;	// -1: outside.
		int32 FindNearestCell(const glm::vec3& position, float maxDistance, int32 region) const;
		glm::vec3 GetPosition(int32 cell) const;
		bool CanWalkStraight(int32 from, int32 to) const;

		std::vector<Cell>	m_Cells;		// Rows of X, along Z.
		glm::vec2			m_Origin = glm::vec2(0.f);
		glm::ivec2			m_Count = glm::ivec2(0);
		float				m_CellSize = 0.4f;
	};
}
