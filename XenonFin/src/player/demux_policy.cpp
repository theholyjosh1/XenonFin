// demux_policy.cpp - see demux_policy.h. Pure C++03, unit-tested on desktop.
#include "demux_policy.h"

namespace player
{
    DemuxPolicy::DemuxPolicy()
    {
        Configure(16 * 1024 * 1024, 2 * 1024 * 1024,
                  500 * 192, 3 * 1000 * 30000, 20 * 1024 * 1024);
    }

    void DemuxPolicy::Configure(int videoCapBytes, int audioCapBytes,
                                int audioTargetBytes, int videoTargetBytes,
                                int hardCapBytes)
    {
        m_cap[0] = videoCapBytes;
        m_cap[1] = audioCapBytes;
        m_target[0] = videoTargetBytes;
        m_target[1] = audioTargetBytes;
        m_hardCap = hardCapBytes;
        Reset();
    }

    void DemuxPolicy::Reset()
    {
        for (int s = 0; s < kDemuxStreams; ++s)
        {
            m_bytes[s] = 0;
            m_head[s] = 0;
            m_count[s] = 0;
            m_dropped[s] = 0;
            for (int i = 0; i < kDemuxMaxPackets; ++i) m_sizes[s][i] = 0;
        }
        m_elapsedMs = 0;
    }

    bool DemuxPolicy::ReadyToWait() const
    {
        return m_bytes[0] >= m_target[0] && m_bytes[1] >= m_target[1];
    }

    bool DemuxPolicy::AtHardCap() const
    {
        return TotalBytes() >= m_hardCap;
    }

    DemuxStatus DemuxPolicy::Offer(int stream, int bytes)
    {
        if (stream < 0 || stream >= kDemuxStreams || bytes <= 0)
            return kDemuxRejected;

        // Read while ANY stream is below its target. Once all are satisfied,
        // stop reading. A hard cap always wins. No data is ever discarded.
        if (AtHardCap() ||
            (ReadyToWait() && m_bytes[stream] + bytes > m_cap[stream]))
            return kDemuxWaitConsumer;
        if (m_bytes[stream] + bytes > m_cap[stream])
            return kDemuxWaitConsumer;
        if (m_count[stream] >= kDemuxMaxPackets)
            return kDemuxWaitConsumer;

        const int tail = (m_head[stream] + m_count[stream]) % kDemuxMaxPackets;
        m_sizes[stream][tail] = bytes;
        ++m_count[stream];
        m_bytes[stream] += bytes;
        return kDemuxAccepted;
    }

    bool DemuxPolicy::Consume(int stream, int& bytes)
    {
        if (stream < 0 || stream >= kDemuxStreams || m_count[stream] == 0)
            return false;
        bytes = m_sizes[stream][m_head[stream]];
        m_head[stream] = (m_head[stream] + 1) % kDemuxMaxPackets;
        --m_count[stream];
        m_bytes[stream] -= bytes;
        return true;
    }

    bool DemuxPolicy::GateOpen(bool haveVideoFrame) const
    {
        return haveVideoFrame && m_bytes[1] >= m_target[1];
    }
}
