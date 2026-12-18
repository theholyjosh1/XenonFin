// feed_policy.h - pure XAudio2 top-up / underrun logic (no XDK headers).
#ifndef XENONFIN_PLAYER_FEED_POLICY_H
#define XENONFIN_PLAYER_FEED_POLICY_H

namespace player
{
    // Decides how many buffers to submit this iteration. Caller owns the
    // buffers and submits them; this class only does arithmetic, so it is
    // fully unit-testable on the desktop.
    class FeedPolicy
    {
    public:
        FeedPolicy();

        void Configure(int bufferBytes, int targetBytes, int maxBuffers);
        void Reset();

        // queuedBuffers is GetState().BuffersQueued; returns how many buffers
        // may be submitted now, capped by free slots (maxBuffers-1 rule).
        int BuffersToSubmit(int queuedBuffers);

        // Records the current queue state. An underrun is a transition from
        // >0 to 0 while playing (not the initial empty queue).
        void Observe(int queuedBuffers, bool playing);
        void Started() { m_started = true; }
        void Stopped() { m_started = false; }

        int  Underruns() const { return m_underruns; }
        bool WasEmpty() const { return m_wasEmpty; }
        int  TargetBuffers() const { return m_targetBuffers; }

    private:
        int m_bufferBytes;
        int m_targetBytes;
        int m_maxBuffers;
        int m_targetBuffers;
        bool m_started;
        bool m_wasEmpty;
        int m_underruns;
    };
}

#endif // XENONFIN_PLAYER_FEED_POLICY_H
