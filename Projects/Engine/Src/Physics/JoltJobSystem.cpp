#include "PreCompiled.h"
#include "Physics/JoltJobSystem.h"

#include "Profiler/Profiler.h"

namespace RS
{
	JoltJobSystem::~JoltJobSystem()
	{
		RS::JobSystem::Get()->Wait(m_Queued);
	}

	JPH::JobHandle JoltJobSystem::CreateJob(const char* name, JPH::ColorArg color, const JobFunction& function, JPH::uint32 dependencyCount)
	{
		Job* pJob = new Job(name, color, this, function, dependencyCount);
		JobHandle handle(pJob); // First: the job can be done before QueueJob returns.
		if (dependencyCount == 0)
			QueueJob(pJob);
		return handle;
	}

	void JoltJobSystem::CreateJobs(const char* name, JPH::ColorArg color, const JobFunction& function, JobHandle* pOutJobs, JPH::uint32 count, JPH::uint32 dependencyCount)
	{
		for (JPH::uint32 i = 0; i < count; ++i)
			pOutJobs[i] = CreateJob(name, color, function, dependencyCount);
	}

	void JoltJobSystem::QueueJob(Job* pJob)
	{
		if (RS::JobSystem::Get()->GetWorkerCount() == 0)
			return;
		pJob->AddRef();
		RS::JobSystem::Get()->Submit([pJob]()
			{
				{
					RS_PROFILE_SCOPE_G("Physics", "Job", 0);
					pJob->Execute(); // Does nothing if another thread has.
				}
				pJob->Release();
			}, m_Queued);
	}

	void JoltJobSystem::QueueJobs(Job** ppJobs, JPH::uint count)
	{
		for (JPH::uint i = 0; i < count; ++i)
			QueueJob(ppJobs[i]);
	}
}
