#pragma once

#include "Physics/JoltCommon.h"

#include "Core/JobSystem.h"

#include <Jolt/Core/JobSystemWithBarrier.h>
#include <Jolt/Physics/PhysicsSettings.h>

namespace RS
{
	// Runs Jolt's jobs on the engine's JobSystem. The thread that waits for them runs them too, so without workers it runs
	// them all.
	class JoltJobSystem final : public JPH::JobSystemWithBarrier
	{
	public:
		JoltJobSystem() : JPH::JobSystemWithBarrier(JPH::cMaxPhysicsBarriers) {}
		virtual ~JoltJobSystem() override;

		virtual int GetMaxConcurrency() const override { return (int)RS::JobSystem::Get()->GetWorkerCount() + 1; }
		virtual JobHandle CreateJob(const char* name, JPH::ColorArg color, const JobFunction& function, JPH::uint32 dependencyCount = 0) override;
		virtual void CreateJobs(const char* name, JPH::ColorArg color, const JobFunction& function, JobHandle* pOutJobs, JPH::uint32 count,
			JPH::uint32 dependencyCount = 0) override;

	protected:
		virtual void QueueJob(Job* pJob) override;
		virtual void QueueJobs(Job** ppJobs, JPH::uint count) override;
		virtual void FreeJob(Job* pJob) override { delete pJob; }

	private:
		// The jobs in the engine's queue. One can still be there after Jolt is done with it, when another thread ran it.
		RS::JobSystem::Counter m_Queued;
	};
}
