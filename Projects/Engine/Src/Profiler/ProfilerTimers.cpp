#include "PreCompiled.h"
#include "Profiler/ProfilerTimers.h"

#include <mutex>
#include <unordered_map>
#include <atomic>
#include <cmath>

namespace RS::Profiler
{
	const char* ToString(GpuQueue queue)
	{
		switch (queue)
		{
		case GpuQueue::Graphics:	return "Graphics";
		case GpuQueue::Compute:		return "Compute";
		case GpuQueue::Copy:		return "Copy";
		default:					return "Unknown";
		}
	}

	const char* ToString(CounterUnit unit)
	{
		switch (unit)
		{
		case CounterUnit::Count:	return "Count";
		case CounterUnit::Bytes:	return "Bytes";
		case CounterUnit::Percent:	return "Percent";
		case CounterUnit::Ms:		return "Ms";
		default:					return "Unknown";
		}
	}

	uint32 ColorFromName(const std::string& name)
	{
		// FNV-1a, so the color is stable between runs.
		uint32 hash = 2166136261u;
		for (char c : name)
		{
			hash ^= (uint8)c;
			hash *= 16777619u;
		}

		// Muted colors: medium saturation and value, any hue.
		const float h = (float)(hash % 360u) / 60.f;
		const float s = 0.45f + (float)((hash >> 9) % 20u) / 100.f;
		const float v = 0.70f + (float)((hash >> 17) % 20u) / 100.f;
		const float c = v * s;
		const float x = c * (1.f - std::fabs(std::fmod(h, 2.f) - 1.f));
		const float m = v - c;
		float r = 0, g = 0, b = 0;
		switch ((int)h)
		{
		case 0: r = c; g = x; break;
		case 1: r = x; g = c; break;
		case 2: g = c; b = x; break;
		case 3: g = x; b = c; break;
		case 4: r = x; b = c; break;
		default: r = c; b = x; break;
		}
		auto toByte = [m](float f) { return (uint32)std::lround((f + m) * 255.f); };
		const uint32 color = (toByte(r) << 16) | (toByte(g) << 8) | toByte(b);
		return color == 0 ? 0x010101 : color;
	}
}

#if RS_PROFILER_ENABLED

namespace RS::Profiler::Timers
{
	namespace
	{
		struct Registry
		{
			std::mutex mutex;
			std::vector<TimerInfo> timers;
			std::unordered_map<std::string, TimerId> lookup; // "type|group|name"
			std::atomic<uint64> version = 0;
		};

		Registry& GetRegistry()
		{
			static Registry s_Registry; // Function static: safe from static initializers (RS_PROFILE_DEFINE).
			return s_Registry;
		}
	}

	TimerId Register(const char* pGroup, const char* pName, uint32 color, TimerType type)
	{
		const std::string group = (pGroup && *pGroup) ? pGroup : "Default";
		const std::string name = (pName && *pName) ? pName : "Unnamed";
		const std::string key = std::string(type == TimerType::GPU ? "G|" : "C|") + group + "|" + name;

		Registry& registry = GetRegistry();
		std::lock_guard<std::mutex> lock(registry.mutex);
		auto it = registry.lookup.find(key);
		if (it != registry.lookup.end())
			return it->second;

		if (registry.timers.size() >= MaxTimers - 1)
		{
			RS_LOG_WARNING("[Profiler] Too many timers ({}). '{}/{}' is not timed.", registry.timers.size(), group, name);
			return InvalidTimerId;
		}

		TimerInfo info;
		info.group = group;
		info.name = name;
		info.type = type;
		info.color = color != 0 ? (color & 0xFFFFFF) : ColorFromName(group + "/" + name);
		const TimerId id = (TimerId)registry.timers.size();
		registry.timers.push_back(info);
		registry.lookup.emplace(key, id);
		registry.version.fetch_add(1, std::memory_order_release);
		return id;
	}

	uint32 GetCount()
	{
		Registry& registry = GetRegistry();
		std::lock_guard<std::mutex> lock(registry.mutex);
		return (uint32)registry.timers.size();
	}

	uint64 GetVersion()
	{
		return GetRegistry().version.load(std::memory_order_acquire);
	}

	void FillMeta(Meta& meta)
	{
		Registry& registry = GetRegistry();
		{
			std::lock_guard<std::mutex> lock(registry.mutex);
			meta.timers = registry.timers;
		}
		meta.RebuildGroups();
	}

	void SetColor(TimerId timer, uint32 color)
	{
		Registry& registry = GetRegistry();
		std::lock_guard<std::mutex> lock(registry.mutex);
		if (timer < registry.timers.size())
		{
			registry.timers[timer].color = color & 0xFFFFFF;
			registry.version.fetch_add(1, std::memory_order_release);
		}
	}
}

namespace RS::Profiler
{
	TimerId RegisterTimer(const char* pGroup, const char* pName, uint32 color, TimerType type)
	{
		return Timers::Register(pGroup, pName, color, type);
	}
}

#endif // RS_PROFILER_ENABLED
