#pragma once

#include <map>

namespace RS
{
	/*
		Hands out ranges [offset, offset + count) of a fixed capacity, for suballocating a big GPU buffer. First fit;
		freed ranges merge with free neighbours. Counts are in whatever unit the caller uses (vertices, indices).
		Not thread safe.
	*/
	class RangeAllocator
	{
	public:
		static constexpr uint64 Invalid = ~0ull;

		explicit RangeAllocator(uint64 capacity = 0) { Reset(capacity); }

		void Reset(uint64 capacity);
		// The offset of a free range of 'count', or Invalid when no free range is large enough. A count of 0 fails.
		uint64 Allocate(uint64 count);
		// 'offset' and 'count' must be a range Allocate returned.
		void Free(uint64 offset, uint64 count);

		uint64 GetCapacity() const { return m_Capacity; }
		uint64 GetUsed() const { return m_Used; }
		uint64 GetLargestFreeRange() const;
		uint32 GetFreeRangeCount() const { return (uint32)m_Free.size(); }

	private:
		std::map<uint64, uint64> m_Free;	// Offset -> count, ordered by offset.
		uint64 m_Capacity = 0;
		uint64 m_Used = 0;
	};
}
