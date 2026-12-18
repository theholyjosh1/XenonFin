// demux_policy.h - pure byte-bounded VOD demux/backpressure model (no XDK).
#ifndef XENONFIN_PLAYER_DEMUX_POLICY_H
#define XENONFIN_PLAYER_DEMUX_POLICY_H

namespace player
{
    const int kDemuxStreams = 2;      // 0 = video, 1 = audio
    const int kDemuxMaxPackets = 4096;

    enum DemuxStatus
    {
        kDemuxAccepted = 0,
        kDemuxWaitConsumer = 1,   // queue at its cap; demux must stop reading
        kDemuxRejected = 2        // invalid input
    };

    // ffplay rule for file/VOD playback: read while ANY stream is below its
    // target, stop reading only when ALL streams are satisfied or a hard byte
    // cap is hit. NEVER drop packets or PCM. The consumer (decoder/voice)
    // frees space; a separate late-frame drop is allowed after decoding.
    class DemuxPolicy
    {
    public:
        DemuxPolicy();

        void Configure(int videoCapBytes, int audioCapBytes,
                       int audioTargetBytes, int videoTargetBytes,
                       int hardCapBytes);
        void Reset();

        DemuxStatus Offer(int stream, int bytes);
        bool Consume(int stream, int& bytes);
        bool ReadyToWait() const;    // all stream targets satisfied
        bool AtHardCap() const;

        int  Bytes(int stream) const { return m_bytes[stream]; }
        int  Packets(int stream) const { return m_count[stream]; }
        int  Dropped(int stream) const { return m_dropped[stream]; }
        int  TotalBytes() const { return m_bytes[0] + m_bytes[1]; }
        bool GateOpen(bool haveVideoFrame) const;
        void AdvanceMs(int ms) { m_elapsedMs += ms; }
        int  ElapsedMs() const { return m_elapsedMs; }

    private:
        int m_cap[kDemuxStreams];
        int m_bytes[kDemuxStreams];
        int m_head[kDemuxStreams];
        int m_count[kDemuxStreams];
        int m_sizes[kDemuxStreams][kDemuxMaxPackets];
        int m_target[kDemuxStreams];
        int m_hardCap;
        int m_dropped[kDemuxStreams];
        int m_elapsedMs;
    };
}

#endif // XENONFIN_PLAYER_DEMUX_POLICY_H
