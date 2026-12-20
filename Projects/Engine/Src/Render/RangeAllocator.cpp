#include "PreCompiled.h"
#include "Render/RangeAllocator.h"

namespace RS
{
	void RangeAllocator::Reset(uint64 capacity)
	{
		m_Free.clear();
		m_Capacity = capacity;
		m_Used = 0;
		if (capacity > 0)
			m_Free[0] = capacity;
	}

	uint64 RangeAllocator::Allocate(uint64 count)
	{
		if (count == 0)
			return Invalid;
		for (auto it = m_Free.begin(); it != m_Free.end(); ++it)
		{
			if (it->second < count)
				continue;
			const uint64 offset = it->first;
			const uint64 remaining = it->second - count;
			m_Free.erase(it);
			if (remaining > 0)
				m_Free[offset + count] = remaining;
			m_Used += count;
			return offset;
		}
		return Invalid;
	}

	void RangeAllocator::Free(uint64 offset, uint64 count)
	{
		RS_ASSERT(count > 0 && offset + count <= m_Capacity, "RangeAllocator::Free: the range is outside the capacity.");
		auto next = m_Free.lower_bound(offset);
		RS_ASSERT(next == m_Free.end() || next->first >= offset + count, "RangeAllocator::Free: the range overlaps a free range.");
		m_Used -= count;

		// Merge with the free range after it, then with the one before it.
		if (next != m_Free.end() && next->first == offset + count)
		{
			count += next->second;
			next = m_Free.erase(next);
		}
		if (next != m_Free.begin())
		{
			auto previous = std::prev(next);
			RS_ASSERT(previous->first + previous->second <= offset, "RangeAllocator::Free: the range overlaps a free range.");
			if (previous->first + previous->second == offset)
			{
				previous->second += count;
				return;
			}
		}
		m_Free[offset] = count;
	}

	uint64 RangeAllocator::GetLargestFreeRange() const
	{
		uint64 largest = 0;
		for (const auto& [offset, count] : m_Free)
			largest = std::max(largest, count);
		return largest;
	}
}
