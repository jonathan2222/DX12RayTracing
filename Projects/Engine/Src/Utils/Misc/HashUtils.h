#pragma once

#include <functional>
#include "Utils/Misc/BitUtils.h"

namespace RS::Utils
{
	inline uint64 Hash64(uint64 v)
	{
		// Murmur64 hash
		v ^= v >> 33;
		v *= 0xff51afd7ed558ccdL;
		v ^= v >> 33;
		v *= 0xc4ceb9fe1a85ec53L;
		v ^= v >> 33;
		return v;
	}

	inline uint64 CombineHash64(uint64 a, uint64 b)
	{
		// From: https://stackoverflow.com/questions/76076957/fastest-way-to-bring-a-range-from-to-of-64-bit-integers-into-pseudo-random-or
		auto x = a + b;
		x ^= x >> 12;
		x ^= x << 25;
		x ^= x >> 27;
		return x * 0x2545f4914f6cdd1dull;
	}

	// This requires SSE4.2 which is present on Intel Nehalem (Nov. 2008)
	// and AMD Bulldozer (Oct. 2011) processors.  I could put a runtime
	// check for this, but I'm just going to assume people playing with
	// DirectX 12 on Windows 10 have fairly recent machines.
	#ifdef _M_X64
	#define ENABLE_SSE_CRC32 1
	#else
	#define ENABLE_SSE_CRC32 0
	#endif

	#if ENABLE_SSE_CRC32
	#pragma intrinsic(_mm_crc32_u32)
	#pragma intrinsic(_mm_crc32_u64)
	#endif

	// Hashes the 32 bit words in [pStart, pEnd). pStart must be 4 byte aligned.
	inline uint64 Hash64(const uint32* const pStart, const uint32* const pEnd, uint64 hash)
	{
#if ENABLE_SSE_CRC32
		const uint32* pIter = pStart;
		// Hash one word if needed to get 8 byte alignment.
		if (pIter < pEnd && (((uintptr_t)pIter) & 7) != 0)
			hash = (uint64)_mm_crc32_u32((uint32)hash, *pIter++);
		// Hash 8 bytes at a time.
		while (pIter + 2 <= pEnd)
		{
			hash = (uint64)_mm_crc32_u64((uint64)hash, *(const uint64*)pIter);
			pIter += 2;
		}
		// Hash the last word, if any.
		if (pIter < pEnd)
			hash = (uint64)_mm_crc32_u32((uint32)hash, *pIter);
#else
		for (const uint32* pIter = pStart; pIter < pEnd; ++pIter)
			hash = 16777619U * hash ^ *pIter;
#endif
		return hash;
	}

	// Hashes 'count' objects of type T as raw memory. T must not contain pointers or padding with garbage.
	template <typename T>
	inline uint64 Hash64State(const T* pStateDesc, size_t count = 1, uint64 hash = 2166136261U)
	{
		static_assert((sizeof(T) & 3) == 0 && alignof(T) >= 4, "State object is not word-aligned");
		return Hash64((const uint32*)pStateDesc, (const uint32*)(pStateDesc + count), hash);
	}

	// Hashes raw bytes of any size.
	inline uint64 Hash64Bytes(const void* pData, size_t size, uint64 hash = 2166136261U)
	{
		const size_t wordCount = size / 4;
		if (((uintptr_t)pData & 3) == 0)
			hash = Hash64((const uint32*)pData, (const uint32*)pData + wordCount, hash);
		else
		{
			for (size_t i = 0; i < wordCount; ++i)
			{
				uint32 word;
				std::memcpy(&word, (const uint8*)pData + i * 4, 4);
				hash = Hash64(&word, &word + 1, hash);
			}
		}
		const size_t remaining = size - wordCount * 4;
		if (remaining > 0)
		{
			uint32 lastWord = 0;
			std::memcpy(&lastWord, (const uint8*)pData + wordCount * 4, remaining);
			hash = Hash64(&lastWord, &lastWord + 1, hash);
		}
		return hash;
	}

	inline uint64 Hash64(const std::string& str, uint64 hash = 2166136261U)
	{
		hash = Hash64Bytes(str.data(), str.size(), hash);
		const uint32 size = (uint32)str.size(); // Makes "ab" and "ab\0" different.
		return Hash64(&size, &size + 1, hash);
	}

	template <typename T>
	inline uint64 Hash64(const T& value, uint64 hash = 2166136261U)
	{
		uint64 finalValue = 0;
		std::memcpy((void*)&finalValue, (void*)&value, std::min(sizeof(value), sizeof(uint64)));
		return Hash64((uint32*)&finalValue, (uint32*)(&finalValue + 1), hash);
	}

	template<typename T>
	inline uint64 Hash(const T& v)
	{
		return (uint64)std::hash<T>{}(v);
	}

	template<typename T1, typename T2>
	inline uint64 Hash(const T1& a, const T2& b)
	{
		uint64 hashA = Hash<T1>(a);
		uint64 hashB = Hash<T2>(b);
		return CombineHash64(hashA, hashB);
	}
}