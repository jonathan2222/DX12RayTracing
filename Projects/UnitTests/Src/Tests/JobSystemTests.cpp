#include "TestEnvironment.h"
#include "Catch2/catch_amalgamated.hpp"

#include "Core/JobSystem.h"
#include "Scene/Components.h"
#include "Scene/Level.h"

#include <atomic>
#include <numeric>
#include <set>
#include <thread>

/*
	Tests for the JobSystem (Core/JobSystem.h) and the work that uses it: ParallelFor ranges, Submit and Wait, nested
	jobs, no workers, and the parallel transform update.
	Run them with: UnitTests.exe [jobs]
*/
using namespace RS;

namespace
{
	// Starts the workers for one test (EngineLoop does it in the applications).
	struct ScopedJobSystem
	{
		explicit ScopedJobSystem(uint32 workers) { JobSystem::Get()->Init(workers); }
		~ScopedJobSystem() { JobSystem::Get()->Release(); }
	};
}

TEST_CASE("Job system ParallelFor covers every index once", "[jobs]")
{
	for (uint32 workers : { 0u, 1u, 3u })
	{
		INFO("Workers: " << workers);
		std::unique_ptr<ScopedJobSystem> pJobs = workers > 0 ? std::make_unique<ScopedJobSystem>(workers) : nullptr;
		CHECK(JobSystem::Get()->GetWorkerCount() == workers);

		for (uint32 count : { 0u, 1u, 7u, 1000u, 100003u })
		{
			std::vector<std::atomic<uint32>> hits(count);
			std::atomic<uint32> calls = 0;
			JobSystem::Get()->ParallelFor(count, 64, [&](uint32 begin, uint32 end)
				{
					CHECK(begin < end);
					calls.fetch_add(1);
					for (uint32 i = begin; i < end; ++i)
						hits[i].fetch_add(1);
				});
			bool allOnce = true;
			for (const std::atomic<uint32>& hit : hits)
				allOnce &= hit.load() == 1;
			CHECK(allOnce);
			if (count > 0 && count <= 64)
				CHECK(calls.load() == 1); // Smaller than one range: run directly.
		}
	}
}

TEST_CASE("Job system runs jobs on its workers and waits for them", "[jobs]")
{
	ScopedJobSystem jobs(3);

	SECTION("Submit and Wait")
	{
		JobSystem::Counter counter;
		std::atomic<uint32> sum = 0;
		std::mutex mutex;
		std::set<std::thread::id> threads;
		for (uint32 i = 1; i <= 200; ++i)
		{
			JobSystem::Get()->Submit([&, i]()
				{
					sum.fetch_add(i);
					std::this_thread::sleep_for(std::chrono::microseconds(50));
					std::lock_guard lock(mutex);
					threads.insert(std::this_thread::get_id());
				}, counter);
		}
		JobSystem::Get()->Wait(counter);
		CHECK(counter.IsDone());
		CHECK(sum.load() == 200 * 201 / 2);
		CHECK(threads.size() > 1); // Not everything on one thread.
	}

	SECTION("Nested ParallelFor does not deadlock")
	{
		// More outer ranges than threads, each waiting for inner ranges: waiting threads must run queued jobs.
		std::atomic<uint64> total = 0;
		JobSystem::Get()->ParallelFor(64, 1, [&](uint32 begin, uint32 end)
			{
				for (uint32 outer = begin; outer < end; ++outer)
				{
					JobSystem::Get()->ParallelFor(1000, 10, [&](uint32 b, uint32 e)
						{
							uint64 local = 0;
							for (uint32 i = b; i < e; ++i)
								local += i;
							total.fetch_add(local);
						});
				}
			});
		CHECK(total.load() == 64ull * (999ull * 1000ull / 2));
	}
}

TEST_CASE("Transforms are updated in parallel", "[jobs][Scene]")
{
	ScopedJobSystem jobs(3);
	Level level("Parallel");
	const LayerId layer = level.CreateLayer("Layer");
	ECS::Registry& registry = level.GetRegistry();

	// Many roots (updated in parallel ranges), each with a child.
	std::vector<ECS::Entity> children;
	for (uint32 i = 0; i < 2000; ++i)
	{
		const ECS::Entity root = level.CreateEntity("Root", layer);
		registry.Get<TransformComponent>(root).position = glm::vec3((float)i, 0.f, 0.f);
		const ECS::Entity child = level.CreateEntity("Child", layer, root);
		registry.Get<TransformComponent>(child).position = glm::vec3(0.f, 1.f, 0.f);
		children.push_back(child);
	}
	level.Update(0.f, false);
	bool correct = true;
	for (uint32 i = 0; i < 2000; ++i)
		correct &= registry.Get<WorldTransformComponent>(children[i]).matrix[3] == glm::vec4((float)i, 1.f, 0.f, 1.f);
	CHECK(correct);

	// A new entity has no world transform yet: its subtree is updated again on the calling thread.
	const ECS::Entity late = level.CreateEntity("Late", layer, children[5]);
	registry.Get<TransformComponent>(late).position = glm::vec3(0.f, 0.f, 2.f);
	registry.Remove<WorldTransformComponent>(late);
	level.Update(0.f, false);
	REQUIRE(registry.TryGet<WorldTransformComponent>(late));
	CHECK(registry.Get<WorldTransformComponent>(late).matrix[3] == glm::vec4(5.f, 1.f, 2.f, 1.f));
}
