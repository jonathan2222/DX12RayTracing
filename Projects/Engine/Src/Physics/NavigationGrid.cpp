#include "PreCompiled.h"
#include "NavigationGrid.h"

#include "Core/JobSystem.h"
#include "Profiler/Profiler.h"

#include <queue>

namespace RS
{
	namespace
	{
		// The opposite of a neighbour is 4 further.
		constexpr glm::ivec2 Neighbours[8] = { { 1, 0 }, { 1, 1 }, { 0, 1 }, { -1, 1 }, { -1, 0 }, { -1, -1 }, { 0, -1 }, { 1, -1 } };
		constexpr float NarrowCost = 1.6f;	// The way keeps some distance to walls, where there is room.
	}

	void NavigationGrid::Build(const PhysicsWorld& world, const NavigationGridDesc& desc)
	{
		RS_PROFILE_SCOPE_G("Physics", "Build Navigation Grid", 0);

		m_CellSize = std::max(desc.cellSize, 0.05f);
		m_Count = glm::max(glm::ivec2(glm::ceil(glm::vec2(desc.size.x, desc.size.z) / m_CellSize)), glm::ivec2(1));
		m_Origin = glm::vec2(desc.center.x, desc.center.z) - glm::vec2(m_Count) * m_CellSize * 0.5f;
		m_Cells.assign((size_t)m_Count.x * m_Count.y, {});

		// The ground, and whether there is room to stand on it.
		const PhysicsFilter filter{ .layers = desc.layers, .staticOnly = true };
		const float minNormal = std::cos(glm::radians(desc.shape.maxSlope));
		const float radius = desc.shape.radius;
		const auto measure = [&](uint32 begin, uint32 end)
			{
				for (uint32 i = begin; i < end; ++i)
				{
					glm::vec3 position = GetPosition((int32)i);
					position.y = desc.center.y + desc.size.y * 0.5f;
					const std::optional<RaycastHit> hit = world.Raycast(position, { 0.f, -1.f, 0.f }, desc.size.y, filter);
					if (!hit || hit->normal.y < minNormal)
						continue;
					position.y = hit->point.y + desc.shape.stepHeight + radius + 0.02f;
					if (!world.OverlapSphere(position, radius, filter).empty())
						continue;
					position.y = std::max(hit->point.y + desc.shape.height - radius, position.y);
					if (!world.OverlapSphere(position, radius, filter).empty())
						continue;
					m_Cells[i].height = hit->point.y;
					m_Cells[i].region = 0;
				}
			};
		if (JobSystem* pJobs = JobSystem::Get())
			pJobs->ParallelFor((uint32)m_Cells.size(), 256, measure);
		else
			measure(0, (uint32)m_Cells.size());

		// Between which cells it can walk.
		const auto isIn = [&](const glm::ivec2& p) { return p.x >= 0 && p.y >= 0 && p.x < m_Count.x && p.y < m_Count.y; };
		const float steepness = std::tan(glm::radians(desc.shape.maxSlope));
		const auto canStep = [&](const glm::ivec2& a, const glm::ivec2& b)
			{
				if (!isIn(b))
					return false;
				const Cell& from = m_Cells[a.y * m_Count.x + a.x];
				const Cell& to = m_Cells[b.y * m_Count.x + b.x];
				return from.region >= 0 && to.region >= 0 &&
					std::abs(from.height - to.height) <= std::max(desc.shape.stepHeight, glm::length(glm::vec2(b - a)) * m_CellSize * steepness);
			};
		for (int32 z = 0; z < m_Count.y; ++z)
		{
			for (int32 x = 0; x < m_Count.x; ++x)
			{
				Cell& cell = m_Cells[z * m_Count.x + x];
				if (cell.region < 0)
					continue;
				const glm::ivec2 here(x, z);
				for (int32 i = 0; i < 8; ++i)
				{
					const glm::ivec2 d = Neighbours[i];
					bool canGo = canStep(here, here + d);
					// Not across a corner.
					if (canGo && d.x != 0 && d.y != 0)
						canGo = canStep(here, here + glm::ivec2(d.x, 0)) && canStep(here, here + glm::ivec2(0, d.y)) &&
							canStep(here + glm::ivec2(d.x, 0), here + d) && canStep(here + glm::ivec2(0, d.y), here + d);
					if (canGo)
						cell.links |= 1 << i;
				}
				cell.isNarrow = cell.links != 0xff;
			}
		}

		// Which cells can reach each other.
		for (Cell& cell : m_Cells)
			cell.region = cell.region < 0 ? -1 : -2;
		int32 region = 0;
		std::vector<int32> found;
		for (int32 start = 0; start < (int32)m_Cells.size(); ++start)
		{
			if (m_Cells[start].region != -2)
				continue;
			found.assign(1, start);
			m_Cells[start].region = region;
			for (size_t i = 0; i < found.size(); ++i)
			{
				for (int32 n = 0; n < 8; ++n)
				{
					if (!(m_Cells[found[i]].links & (1 << n)))
						continue;
					const int32 next = found[i] + Neighbours[n].y * m_Count.x + Neighbours[n].x;
					if (m_Cells[next].region == -2)
					{
						m_Cells[next].region = region;
						found.push_back(next);
					}
				}
			}
			if (found.size() >= desc.minCells)
				++region;
			else
			{
				for (const int32 cell : found)
					m_Cells[cell].region = -1;
			}
		}
	}

	int32 NavigationGrid::FindCell(const glm::vec3& position) const
	{
		const glm::ivec2 p(glm::floor((glm::vec2(position.x, position.z) - m_Origin) / m_CellSize));
		return p.x < 0 || p.y < 0 || p.x >= m_Count.x || p.y >= m_Count.y ? -1 : p.y * m_Count.x + p.x;
	}

	glm::vec3 NavigationGrid::GetPosition(int32 cell) const
	{
		return { m_Origin.x + (cell % m_Count.x + 0.5f) * m_CellSize, m_Cells[cell].height, m_Origin.y + (cell / m_Count.x + 0.5f) * m_CellSize };
	}

	int32 NavigationGrid::FindNearestCell(const glm::vec3& position, float maxDistance, int32 region) const
	{
		if (m_Cells.empty())
			return -1;
		const auto isGood = [&](int32 cell) { return m_Cells[cell].region >= 0 && (region < 0 || m_Cells[cell].region == region); };
		const int32 here = FindCell(position);
		if (here >= 0 && isGood(here))
			return here;
		const glm::ivec2 low = glm::max(glm::ivec2(glm::floor((glm::vec2(position.x, position.z) - maxDistance - m_Origin) / m_CellSize)), glm::ivec2(0));
		const glm::ivec2 high = glm::min(glm::ivec2(glm::floor((glm::vec2(position.x, position.z) + maxDistance - m_Origin) / m_CellSize)), m_Count - 1);
		int32 best = -1;
		float nearest = maxDistance * maxDistance;
		for (int32 z = low.y; z <= high.y; ++z)
		{
			for (int32 x = low.x; x <= high.x; ++x)
			{
				const int32 cell = z * m_Count.x + x;
				if (!isGood(cell))
					continue;
				const glm::vec3 to = GetPosition(cell) - position;
				const float distance = to.x * to.x + to.z * to.z;
				if (distance <= nearest)
				{
					nearest = distance;
					best = cell;
				}
			}
		}
		return best;
	}

	bool NavigationGrid::IsWalkable(const glm::vec3& position) const
	{
		const int32 cell = FindCell(position);
		return cell >= 0 && m_Cells[cell].region >= 0;
	}

	std::optional<glm::vec3> NavigationGrid::FindNearest(const glm::vec3& position, float maxDistance, const glm::vec3* pFrom) const
	{
		int32 region = -1;
		if (pFrom)
		{
			const int32 from = FindNearestCell(*pFrom, maxDistance, -1);
			if (from < 0)
				return std::nullopt;
			region = m_Cells[from].region;
		}
		const int32 cell = FindNearestCell(position, maxDistance, region);
		return cell < 0 ? std::nullopt : std::optional(GetPosition(cell));
	}

	bool NavigationGrid::CanWalkStraight(int32 from, int32 to) const
	{
		// From cell to cell, through the links.
		glm::ivec2 here(from % m_Count.x, from / m_Count.x);
		const glm::ivec2 end(to % m_Count.x, to / m_Count.x);
		const glm::vec2 start(here);
		const glm::vec2 way = glm::vec2(end) - start;
		const int32 steps = std::max(std::abs(end.x - here.x), std::abs(end.y - here.y));
		for (int32 i = 1; i <= steps; ++i)
		{
			const glm::ivec2 next(glm::round(start + way * ((float)i / steps)));
			const glm::ivec2 d = next - here;
			const int32 link = (int32)(std::find(std::begin(Neighbours), std::end(Neighbours), d) - std::begin(Neighbours));
			if (link == 8 || !(m_Cells[here.y * m_Count.x + here.x].links & (1 << link)))
				return false;
			here = next;
		}
		return m_Cells[to].region >= 0;
	}

	bool NavigationGrid::CanWalkStraight(const glm::vec3& from, const glm::vec3& to) const
	{
		const int32 a = FindCell(from);
		const int32 b = FindCell(to);
		return a >= 0 && b >= 0 && m_Cells[a].region >= 0 && CanWalkStraight(a, b);
	}

	std::vector<glm::vec3> NavigationGrid::FindPath(const glm::vec3& from, const glm::vec3& to, float maxDistance) const
	{
		const int32 start = FindNearestCell(from, maxDistance, -1);
		const int32 end = start < 0 ? -1 : FindNearestCell(to, maxDistance, m_Cells[start].region);
		if (end < 0)
			return {};
		// Exactly there, if that is a place to stand.
		const glm::vec3 last = FindCell(to) == end ? glm::vec3(to.x, m_Cells[end].height, to.z) : GetPosition(end);
		if (CanWalkStraight(start, end))
			return { last };

		// A*, with the distance between the two as the guess.
		struct Node
		{
			float	guess;
			int32	cell;
			bool operator<(const Node& other) const { return guess != other.guess ? guess > other.guess : cell > other.cell; }
		};
		const auto distance = [&](int32 a, int32 b)
			{
				const glm::vec2 d(glm::abs(glm::ivec2(a % m_Count.x, a / m_Count.x) - glm::ivec2(b % m_Count.x, b / m_Count.x)));
				return std::max(d.x, d.y) + 0.41421f * std::min(d.x, d.y);
			};
		std::vector<float> costs(m_Cells.size(), std::numeric_limits<float>::max());
		std::vector<int32> before(m_Cells.size(), -1);
		std::priority_queue<Node> open;
		costs[start] = 0.f;
		open.push({ distance(start, end), start });
		while (!open.empty())
		{
			const Node node = open.top();
			open.pop();
			if (node.cell == end)
				break;
			if (node.guess > costs[node.cell] + distance(node.cell, end) + 0.001f)
				continue; // A better way there was found since.
			for (int32 n = 0; n < 8; ++n)
			{
				if (!(m_Cells[node.cell].links & (1 << n)))
					continue;
				const int32 next = node.cell + Neighbours[n].y * m_Count.x + Neighbours[n].x;
				const float cost = costs[node.cell] + distance(node.cell, next) * (m_Cells[next].isNarrow ? NarrowCost : 1.f);
				if (cost < costs[next])
				{
					costs[next] = cost;
					before[next] = node.cell;
					open.push({ cost + distance(next, end), next });
				}
			}
		}
		if (before[end] < 0)
			return {};

		std::vector<int32> cells;
		for (int32 cell = end; cell >= 0; cell = before[cell])
			cells.push_back(cell);
		std::reverse(cells.begin(), cells.end());

		// Only the corners. It looks a limited way ahead, so that a long path stays cheap.
		constexpr size_t MaxStraight = 24;
		std::vector<glm::vec3> path;
		size_t here = 0;
		while (here + 1 < cells.size())
		{
			size_t next = std::min(here + MaxStraight, cells.size() - 1);
			while (next > here + 1 && !CanWalkStraight(cells[here], cells[next]))
				--next;
			path.push_back(GetPosition(cells[next]));
			here = next;
		}
		path.back() = last;
		return path;
	}
}
