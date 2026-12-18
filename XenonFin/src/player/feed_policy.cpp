// feed_policy.cpp - see feed_policy.h. Pure C++03, desktop-tested.
#include "feed_policy.h"

namespace player
{
    FeedPolicy::FeedPolicy()
    {
        Configure(3840, 500 * 192, 32);
    }

    void FeedPolicy::Configure(int bufferBytes, int targetBytes, int maxBuffers)
    {
        m_bufferBytes = bufferBytes > 0 ? bufferBytes : 3840;
        m_targetBytes = targetBytes > 0 ? targetBytes : 500 * 192;
        m_maxBuffers = maxBuffers > 2 ? maxBuffers : 3;
        if (m_maxBuffers > 63) m_maxBuffers = 63;   // XAUDIO2_MAX_QUEUED_BUFFERS
        Reset();
    }

    void FeedPolicy::Reset()
    {
        m_targetBuffers = (m_targetBytes + m_bufferBytes - 1) / m_bufferBytes;
        if (m_targetBuffers < 1) m_targetBuffers = 1;
        if (m_targetBuffers >= m_maxBuffers) m_targetBuffers = m_maxBuffers - 1;
        m_started = false;
        m_wasEmpty = true;
        m_underruns = 0;
    }

    int FeedPolicy::BuffersToSubmit(int queuedBuffers)
    {
        if (!m_started) return 0;
        if (queuedBuffers < 0) queuedBuffers = 0;
        int want = m_targetBuffers - queuedBuffers;
        if (want < 0) want = 0;
        // The XDK streaming sample keeps at least one slot free
        // (XAudio2BasicStream.cpp:192-206).
        const int freeSlots = m_maxBuffers - 1 - queuedBuffers;
        if (freeSlots < 0) return 0;
        if (want > freeSlots) want = freeSlots;
        return want;
    }

    void FeedPolicy::Observe(int queuedBuffers, bool playing)
    {
        if (!playing || !m_started)
        {
            m_wasEmpty = queuedBuffers <= 0;
            return;
        }
        if (queuedBuffers <= 0 && !m_wasEmpty)
            ++m_underruns;
        m_wasEmpty = queuedBuffers <= 0;
    }
}
