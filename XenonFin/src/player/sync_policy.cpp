// sync_policy.cpp - see sync_policy.h. Pure C++03, unit-tested on desktop.
#include "sync_policy.h"

namespace player
{
    PresentationClock::PresentationClock()
        : m_baseWall(0), m_baseMedia(0), m_pauseStart(0),
          m_pausedTotal(0), m_paused(false)
    {
    }

    void PresentationClock::Reset(long long wallMs, long long mediaMs)
    {
        m_baseWall = wallMs;
        m_baseMedia = mediaMs;
        m_pauseStart = 0;
        m_pausedTotal = 0;
        m_paused = false;
    }

    long long PresentationClock::NowMs(long long wallMs) const
    {
        const long long effective = m_paused ? m_pauseStart : wallMs;
        return m_baseMedia + (effective - m_baseWall - m_pausedTotal);
    }

    void PresentationClock::Pause(long long wallMs)
    {
        if (m_paused) return;
        m_pauseStart = wallMs;
        m_paused = true;
    }

    void PresentationClock::Resume(long long wallMs)
    {
        if (!m_paused) return;
        if (wallMs > m_pauseStart) m_pausedTotal += wallMs - m_pauseStart;
        m_paused = false;
    }

    Decision Decide(long long nowMedia, long long pts,
                    int earlyMs, int lateMs)
    {
        const long long delta = pts - nowMedia;
        if (delta > earlyMs) return kWait;
        if (delta < -lateMs) return kDrop;
        return kPresent;
    }
}
