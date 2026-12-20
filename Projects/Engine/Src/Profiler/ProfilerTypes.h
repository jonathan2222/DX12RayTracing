#pragma once

/*
	Basic types of the RS profiler. See Profiler.h for the public API and Docs/Profiler.md for an overview.
*/

#include "Types.h"

#include <string>
#include <vector>

#ifndef RS_PROFILER_ENABLED
	// Set by premake: 1 in Debug and Release, 0 in Production.
	#define RS_PROFILER_ENABLED 0
#endif

#ifndef WIN32_LEAN_AND_MEAN
	#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

namespace RS::Profiler
{
	// Index into the timer table. Only 14 bits are stored in an event, so there are at most 16384 timers.
	using TimerId = uint16;
	constexpr TimerId InvalidTimerId = 0xFFFF;
	constexpr uint32 MaxTimers = 1u << 14;

	// Index into the thread table (in the order threads first used the profiler).
	using ThreadId = uint16;
	// Index into the counter table.
	using CounterId = uint16;
	constexpr CounterId InvalidCounterId = 0xFFFF;
	constexpr uint32 MaxCounters = 1024;

	enum class TimerType : uint8
	{
		CPU = 0,
		GPU = 1,
	};

	// GPU queues that are timed. Copy queue timestamps are not supported.
	enum class GpuQueue : uint8
	{
		Graphics = 0,
		Compute = 1,
		Copy = 2,		// Only when the device supports copy queue timestamps.
		Count
	};
	constexpr uint32 GpuQueueCount = (uint32)GpuQueue::Count;
	const char* ToString(GpuQueue queue);

	enum class CounterUnit : uint8
	{
		Count = 0,	// A plain number.
		Bytes,		// Shown as KB/MB/GB.
		Percent,	// 0-100.
		Ms,			// Milliseconds.
	};
	const char* ToString(CounterUnit unit);

	// ------------------------------------------------------- Ticks -------------------------------------------------------
	// All CPU times are QueryPerformanceCounter ticks. GPU times are converted to the same clock.
	inline uint64 GetTicks()
	{
		LARGE_INTEGER value;
		QueryPerformanceCounter(&value);
		return (uint64)value.QuadPart;
	}

	inline uint64 GetTicksPerSecond()
	{
		static const uint64 s_Frequency = []() { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return (uint64)f.QuadPart; }();
		return s_Frequency;
	}

	// ------------------------------------------------------- Events -------------------------------------------------------
	/*
		One CPU event is 8 bytes (the same idea as MicroProfile):
			bits 63..62  type   (Enter, Leave, Meta)
			bits 61..48  TimerId (14 bits)
			bits 47..0   ticks (the low 48 bits; ~3 days at 10 MHz). Unwrap() restores the full value.
	*/
	enum class EventType : uint8
	{
		Enter = 0,
		Leave = 1,
		Meta = 2,
	};

	namespace Event
	{
		constexpr uint64 TickBits = 48;
		constexpr uint64 TickMask = (1ull << TickBits) - 1;
		constexpr uint64 TimerMask = (1ull << 14) - 1;

		constexpr uint64 Pack(EventType type, TimerId timer, uint64 ticks)
		{
			return ((uint64)type << 62) | (((uint64)timer & TimerMask) << TickBits) | (ticks & TickMask);
		}
		constexpr EventType GetType(uint64 event) { return (EventType)(event >> 62); }
		constexpr TimerId GetTimer(uint64 event) { return (TimerId)((event >> TickBits) & TimerMask); }
		constexpr uint64 GetTicks(uint64 event) { return event & TickMask; }

		// Returns the full 64 bit tick value closest to 'reference' whose low 48 bits are 'lowTicks'.
		constexpr uint64 Unwrap(uint64 lowTicks, uint64 reference)
		{
			const uint64 period = 1ull << TickBits;
			uint64 value = (reference & ~TickMask) | (lowTicks & TickMask);
			if (value > reference && value - reference > period / 2 && value >= period)
				value -= period;
			else if (value < reference && reference - value > period / 2)
				value += period;
			return value;
		}
	}

	// ------------------------------------------------------- Colors -------------------------------------------------------
	// Colors are 0xRRGGBB. 0 means "pick a color from the name".
	uint32 ColorFromName(const std::string& name);
}
