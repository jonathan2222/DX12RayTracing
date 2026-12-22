#pragma once
#pragma once

#include "Core/FixedTimestep.h"
#include "Core/FrameStats.h"
#include "Utils/Timer.h"

#include <functional>

namespace RS
{
    class FrameTimer
    {
    public:
        RS_DEFAULT_CONSTRUCTORS(FrameTimer);

        void Init(FrameStats* pFrameStats, float updateDelay);

        void Begin();
        void FixedTick(std::function<void(void)> fixedTickFunction);
        void End();

        // The length of one fixed tick, in seconds.
        float GetFixedDeltaTime() const { return m_FixedDT; }
        // How far this frame is between the last fixed tick and the next one, from 0 to 1.
        float GetFixedTickFraction() const { return m_FixedTimestep.GetFraction(m_FixedDT); }

    private:
        FrameStats* m_pFrameStats = nullptr;

        float       m_FixedDT = 0.f;  // In seconds
        float       m_UpdateFrameDataTime = 0.f;  // In seconds
        Timer       m_Timer;
        TimeStamp   m_FrameTime;

        FixedTimestep m_FixedTimestep;
        float   m_DebugTimer = 0.0f;
        uint32  m_DebugFrameCounter = 0;
        uint32  m_UpdateCalls = 0;
        uint32  m_AccUpdateCalls = 0;
    };
}