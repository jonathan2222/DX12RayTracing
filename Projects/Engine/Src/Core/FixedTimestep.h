#pragma once

#include "Types.h"

namespace RS
{
	/*
		Turns frame times of any length into steps of a fixed length. Has no clock of its own.

			timestep.AddTime(frameTime);
			for (uint32 i = timestep.TakeSteps(1.f / 60.f, 3); i > 0; --i)
				FixedUpdate(1.f / 60.f);
	*/
	class FixedTimestep
	{
	public:
		void AddTime(float seconds) { m_Accumulator += seconds; }

		// The number of steps to run now, at most 'maxSteps'. Time that does not fill a step is kept for the next call.
		// When there is more than 'maxSteps' of it, the rest is dropped: the game slows down for a moment instead of
		// running too fast until it has caught up.
		uint32 TakeSteps(float stepSeconds, uint32 maxSteps)
		{
			if (stepSeconds <= 0.f)
				return 0;
			uint32 steps = 0;
			while (m_Accumulator >= stepSeconds && steps < maxSteps)
			{
				m_Accumulator -= stepSeconds;
				++steps;
			}
			if (m_Accumulator >= stepSeconds)
				m_Accumulator = 0.f;
			return steps;
		}

	private:
		float m_Accumulator = 0.f;	// Seconds.
	};
}
