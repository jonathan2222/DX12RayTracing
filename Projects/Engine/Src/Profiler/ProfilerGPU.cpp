#include "PreCompiled.h"
#include "Profiler/ProfilerGPU.h"

#if RS_PROFILER_ENABLED

#include "Profiler/Profiler.h"
#include "Graphics/RHI/RHI.h"

#include <algorithm>
#include <mutex>

namespace RS::Profiler::GPU
{
	namespace
	{
		constexpr uint32 InvalidToken = ~0u;
		constexpr uint32 FrameQueries = 2;	// Frame begin/end at the start of each heap (only used on the graphics queue).
		constexpr uint64 CalibrationIntervalSeconds = 1;

		struct QueueSlot
		{
			RHI::Ref<RHI::QueryHeap> pHeap;
			RHI::Ref<RHI::Buffer> pReadback;
			std::unique_ptr<TimerId[]> timers;
			std::atomic<uint32> scopeCount = 0;
			uint32 usedScopes = 0;
			uint64 fence = 0;
			bool submitted = false;
			uint64 calibrationGpu = 0;
			uint64 calibrationCpu = 0;
		};

		struct FrameSlot
		{
			QueueSlot queues[GpuQueueCount];
			uint64 frameIndex = 0;
			bool pending = false;
			uint32 overflow = 0;
		};

		struct GpuData
		{
			bool enabled = false;
			uint32 capacity = 0;
			uint32 maxScopes = 0;
			uint32 slotCount = 0;
			std::unique_ptr<FrameSlot[]> slots;
			std::atomic<FrameSlot*> pCurrent = nullptr;
			uint32 currentIndex = 0;

			uint64 gpuFrequency[GpuQueueCount] = {};
			uint64 calibrationGpu[GpuQueueCount] = {};
			uint64 calibrationCpu[GpuQueueCount] = {};
			bool calibrationValid[GpuQueueCount] = {};
			bool queueEnabled[GpuQueueCount] = {};	// The copy queue needs Capabilities::supportsCopyQueueTimestamps.
			uint64 lastCalibration = 0;

			std::vector<CompletedFrame> completed;

			// BeginFrame/EndFrame run on the render thread, TakeCompletedFrames on the game thread.
			std::mutex frameMutex;
		};
		GpuData s_Data;

		int QueueIndex(RHI::QueueType type)
		{
			switch (type)
			{
			case RHI::QueueType::Graphics:	return (int)GpuQueue::Graphics;
			case RHI::QueueType::Compute:	return (int)GpuQueue::Compute;
			case RHI::QueueType::Copy:		return (int)GpuQueue::Copy;
			default:						return -1;
			}
		}

		RHI::QueueType ToRHIQueue(uint32 queue)
		{
			switch ((GpuQueue)queue)
			{
			case GpuQueue::Compute:	return RHI::QueueType::Compute;
			case GpuQueue::Copy:	return RHI::QueueType::Copy;
			default:				return RHI::QueueType::Graphics;
			}
		}

		void Calibrate(bool force)
		{
			const uint64 now = GetTicks();
			if (!force && now - s_Data.lastCalibration < CalibrationIntervalSeconds * GetTicksPerSecond())
				return;
			s_Data.lastCalibration = now;
			for (uint32 q = 0; q < GpuQueueCount; ++q)
			{
				if (!s_Data.queueEnabled[q])
					continue;
				uint64 gpu = 0, cpu = 0;
				if (RHI::GetDevice()->GetClockCalibration(ToRHIQueue(q), gpu, cpu))
				{
					s_Data.calibrationGpu[q] = gpu;
					s_Data.calibrationCpu[q] = cpu;
					s_Data.calibrationValid[q] = true;
				}
			}
		}

		uint64 ToCpuTicks(uint64 gpuTicks, const QueueSlot& slot, uint32 queue)
		{
			const double ratio = (double)GetTicksPerSecond() / (double)std::max<uint64>(1, s_Data.gpuFrequency[queue]);
			const int64 delta = (int64)(gpuTicks - slot.calibrationGpu);
			return (uint64)((int64)slot.calibrationCpu + (int64)((double)delta * ratio));
		}

		bool IsSlotComplete(FrameSlot& slot)
		{
			for (QueueSlot& queue : slot.queues)
				if (queue.submitted && !RHI::GetDevice()->IsFenceComplete(queue.fence))
					return false;
			return true;
		}

		void ProcessSlot(FrameSlot& slot, bool wait)
		{
			if (!slot.pending)
				return;
			if (wait)
			{
				for (QueueSlot& queue : slot.queues)
					if (queue.submitted)
						RHI::GetDevice()->WaitForFence(queue.fence);
			}

			CompletedFrame result;
			result.frameIndex = slot.frameIndex;
			result.data.overflow = slot.overflow;

			for (uint32 q = 0; q < GpuQueueCount; ++q)
			{
				QueueSlot& queue = slot.queues[q];
				if (!queue.submitted)
					continue;
				const uint64* pValues = (const uint64*)queue.pReadback->Map();
				if (!pValues)
					continue;

				if (q == (uint32)GpuQueue::Graphics)
				{
					const uint64 begin = pValues[0];
					const uint64 end = pValues[1];
					if (begin != 0 && end >= begin)
					{
						result.data.begin = ToCpuTicks(begin, queue, q);
						result.data.end = ToCpuTicks(end, queue, q);
						result.data.valid = true;
					}
				}

				std::vector<ScopeRecord>& scopes = result.data.queues[q];
				scopes.reserve(queue.usedScopes);
				for (uint32 k = 0; k < queue.usedScopes; ++k)
				{
					const uint64 start = pValues[FrameQueries + 2 * k];
					const uint64 end = pValues[FrameQueries + 2 * k + 1];
					if (start == 0 || end < start)
						continue; // Not written (for example a context that was never submitted).
					ScopeRecord scope;
					scope.start = ToCpuTicks(start, queue, q);
					scope.end = ToCpuTicks(end, queue, q);
					scope.timer = queue.timers[k];
					scopes.push_back(scope);
				}
				queue.pReadback->Unmap();
				BuildHierarchy(scopes);
				queue.submitted = false;
			}

			slot.pending = false;
			s_Data.completed.push_back(std::move(result));
		}
	}

	void BuildHierarchy(std::vector<ScopeRecord>& scopes)
	{
		std::sort(scopes.begin(), scopes.end(), [](const ScopeRecord& a, const ScopeRecord& b)
			{
				return a.start != b.start ? a.start < b.start : a.end > b.end;
			});

		std::vector<uint64> childTicks(scopes.size(), 0);
		std::vector<size_t> stack;
		for (size_t i = 0; i < scopes.size(); ++i)
		{
			ScopeRecord& scope = scopes[i];
			// Pop the scopes that do not contain this one.
			while (!stack.empty() && (scopes[stack.back()].end <= scope.start || scopes[stack.back()].end < scope.end))
				stack.pop_back();
			scope.depth = (uint16)std::min<size_t>(stack.size(), 0xFFFF);
			if (!stack.empty())
				childTicks[stack.back()] += scope.end - scope.start;
			stack.push_back(i);
		}
		for (size_t i = 0; i < scopes.size(); ++i)
		{
			const uint64 duration = scopes[i].end - scopes[i].start;
			scopes[i].exclusive = (uint32)std::min<uint64>(duration - std::min(duration, childTicks[i]), UINT32_MAX);
		}
	}

	bool Init(uint32 queryCapacity)
	{
		Release();
		if (!RHI::Device::IsCreated())
		{
			RS_LOG_INFO("[Profiler] No graphics device. GPU timing is off.");
			return false;
		}
		RHI::Device* pDevice = RHI::GetDevice();
		if (!pDevice->GetCapabilities().supportsTimestampQueries)
		{
			RS_LOG_WARNING("[Profiler] The device does not support timestamp queries. GPU timing is off.");
			return false;
		}

		s_Data.capacity = std::max(16u, queryCapacity & ~1u);
		s_Data.maxScopes = (s_Data.capacity - FrameQueries) / 2;
		const uint32 bufferCount = pDevice->GetSwapChain() ? pDevice->GetSwapChain()->GetBufferCount() : 3;
		s_Data.slotCount = std::clamp(bufferCount + 1, 2u, 255u);
		s_Data.slots = std::make_unique<FrameSlot[]>(s_Data.slotCount);

		for (uint32 q = 0; q < GpuQueueCount; ++q)
		{
			s_Data.queueEnabled[q] = q != (uint32)GpuQueue::Copy || pDevice->GetCapabilities().supportsCopyQueueTimestamps;
			if (s_Data.queueEnabled[q])
				s_Data.gpuFrequency[q] = pDevice->GetTimestampFrequency(ToRHIQueue(q));
		}
		if (!s_Data.queueEnabled[(uint32)GpuQueue::Copy])
			RS_LOG_INFO("[Profiler] The device has no copy queue timestamps: copy passes are not timed.");

		for (uint32 i = 0; i < s_Data.slotCount; ++i)
		{
			for (uint32 q = 0; q < GpuQueueCount; ++q)
			{
				if (!s_Data.queueEnabled[q])
					continue;
				QueueSlot& queue = s_Data.slots[i].queues[q];
				RHI::QueryHeapDesc heapDesc;
				heapDesc.name = std::format("Profiler {} Timestamps {}", ToString((GpuQueue)q), i);
				heapDesc.type = q == (uint32)GpuQueue::Copy ? RHI::QueryType::CopyQueueTimestamp : RHI::QueryType::Timestamp;
				heapDesc.count = s_Data.capacity;
				queue.pHeap = pDevice->CreateQueryHeap(heapDesc);
				queue.pReadback = pDevice->CreateBuffer(RHI::BufferDesc::ReadbackBuffer(std::format("Profiler {} Readback {}", ToString((GpuQueue)q), i), (uint64)s_Data.capacity * sizeof(uint64)));
				queue.timers = std::make_unique<TimerId[]>(s_Data.maxScopes);
				if (!queue.pHeap || !queue.pReadback)
				{
					RS_LOG_ERROR("[Profiler] Failed to create the GPU query heaps. GPU timing is off.");
					Release();
					return false;
				}
			}
		}

		Calibrate(true);
		s_Data.enabled = true;
		RS_LOG_INFO("[Profiler] GPU timing on: {} frames in flight, {} scopes per queue and frame.", s_Data.slotCount, s_Data.maxScopes);
		return true;
	}

	void Release()
	{
		if (s_Data.slots)
		{
			// Wait for the GPU so no readback buffer is still written, then drop the results.
			for (uint32 i = 0; i < s_Data.slotCount; ++i)
				ProcessSlot(s_Data.slots[i], true);
		}
		s_Data.pCurrent.store(nullptr);
		s_Data.enabled = false;
		s_Data.slots.reset();
		s_Data.slotCount = 0;
		s_Data.completed.clear();
	}

	bool IsEnabled()
	{
		return s_Data.enabled;
	}

	void BeginFrame(uint64 frameIndex)
	{
		if (!s_Data.enabled)
			return;
		std::lock_guard<std::mutex> lock(s_Data.frameMutex);

		s_Data.currentIndex = (uint32)(frameIndex % s_Data.slotCount);
		FrameSlot& slot = s_Data.slots[s_Data.currentIndex];
		if (slot.pending)
			ProcessSlot(slot, true); // Rare: the GPU is more than slotCount frames behind.

		Calibrate(false);
		slot.frameIndex = frameIndex;
		slot.overflow = 0;
		for (uint32 q = 0; q < GpuQueueCount; ++q)
		{
			QueueSlot& queue = slot.queues[q];
			queue.scopeCount.store(0, std::memory_order_relaxed);
			queue.usedScopes = 0;
			queue.submitted = false;
			queue.calibrationGpu = s_Data.calibrationGpu[q];
			queue.calibrationCpu = s_Data.calibrationCpu[q];
		}

		auto pContext = RHI::GetDevice()->BeginCommandContext("Profiler Frame Begin");
		pContext->WriteTimestamp(*slot.queues[(uint32)GpuQueue::Graphics].pHeap, 0);
		pContext->Finish();

		s_Data.pCurrent.store(&slot, std::memory_order_release);
	}

	void EndFrame()
	{
		std::lock_guard<std::mutex> lock(s_Data.frameMutex);
		FrameSlot* pSlot = s_Data.pCurrent.exchange(nullptr, std::memory_order_acq_rel);
		if (!s_Data.enabled || !pSlot)
			return;

		for (uint32 q = 0; q < GpuQueueCount; ++q)
		{
			QueueSlot& queue = pSlot->queues[q];
			const uint32 allocated = queue.scopeCount.load(std::memory_order_acquire);
			queue.usedScopes = std::min(allocated, s_Data.maxScopes);
			pSlot->overflow += allocated - queue.usedScopes;

			if (q == (uint32)GpuQueue::Graphics)
			{
				auto pContext = RHI::GetDevice()->BeginCommandContext("Profiler Frame End");
				pContext->WriteTimestamp(*queue.pHeap, 1);
				pContext->ResolveQueries(*queue.pHeap, 0, FrameQueries + 2 * queue.usedScopes, *queue.pReadback, 0);
				queue.fence = pContext->Finish();
				queue.submitted = true;
			}
			else if (queue.usedScopes > 0)
			{
				auto pContext = RHI::GetDevice()->BeginCommandContext("Profiler Resolve", ToRHIQueue(q));
				pContext->ResolveQueries(*queue.pHeap, FrameQueries, 2 * queue.usedScopes, *queue.pReadback, FrameQueries * sizeof(uint64));
				queue.fence = pContext->Finish();
				queue.submitted = true;
			}
		}
		pSlot->pending = true;
	}

	std::vector<CompletedFrame> TakeCompletedFrames(bool wait, uint64 endFrameIndex)
	{
		std::lock_guard<std::mutex> lock(s_Data.frameMutex);
		if (s_Data.slots)
		{
			// Oldest first, and stop at the first frame that is not done so the order is kept.
			std::vector<FrameSlot*> pending;
			for (uint32 i = 0; i < s_Data.slotCount; ++i)
				if (s_Data.slots[i].pending && s_Data.slots[i].frameIndex < endFrameIndex)
					pending.push_back(&s_Data.slots[i]);
			std::sort(pending.begin(), pending.end(), [](FrameSlot* a, FrameSlot* b) { return a->frameIndex < b->frameIndex; });
			for (FrameSlot* pSlot : pending)
			{
				if (!wait && !IsSlotComplete(*pSlot))
					break;
				ProcessSlot(*pSlot, wait);
			}
		}
		std::vector<CompletedFrame> result = std::move(s_Data.completed);
		s_Data.completed.clear();
		return result;
	}

	uint32 BeginScope(RHI::CommandContext& context, TimerId timer)
	{
		if (!s_Data.enabled || timer == InvalidTimerId)
			return InvalidToken;
		const int q = QueueIndex(context.GetQueueType());
		FrameSlot* pSlot = s_Data.pCurrent.load(std::memory_order_acquire);
		if (q < 0 || !pSlot || !s_Data.queueEnabled[q])
			return InvalidToken; // A queue without timestamps, or outside of BeginFrame/EndFrame.

		QueueSlot& queue = pSlot->queues[q];
		const uint32 k = queue.scopeCount.fetch_add(1, std::memory_order_relaxed);
		if (k >= s_Data.maxScopes)
			return InvalidToken; // Counted as overflow in EndFrame.

		queue.timers[k] = timer;
		context.WriteTimestamp(*queue.pHeap, FrameQueries + 2 * k);
		const uint32 slotIndex = (uint32)(pSlot - s_Data.slots.get());
		return (slotIndex << 24) | ((uint32)q << 22) | k;
	}

	void EndScope(RHI::CommandContext& context, uint32 token)
	{
		if (token == InvalidToken || !s_Data.slots)
			return;
		const uint32 slotIndex = token >> 24;
		const uint32 q = (token >> 22) & 3;
		const uint32 k = token & ((1u << 22) - 1);
		if (slotIndex >= s_Data.slotCount || q >= GpuQueueCount)
			return;
		context.WriteTimestamp(*s_Data.slots[slotIndex].queues[q].pHeap, FrameQueries + 2 * k + 1);
	}
}

namespace RS::Profiler::Internal
{
	uint32 GpuBeginScope(RHI::CommandContext& context, TimerId timer)
	{
		return GPU::BeginScope(context, timer);
	}

	void GpuEndScope(RHI::CommandContext& context, uint32 token)
	{
		GPU::EndScope(context, token);
	}

	void GpuBeginEvent(RHI::CommandContext& context, const char* pName)
	{
		context.BeginEvent(pName ? pName : "");
	}

	void GpuEndEvent(RHI::CommandContext& context)
	{
		context.EndEvent();
	}
}

#endif // RS_PROFILER_ENABLED
