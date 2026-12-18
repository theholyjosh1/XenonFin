// sync_policy.h - pure wall-clock/PTS presentation logic (no XDK headers).
#ifndef XENONFIN_PLAYER_SYNC_POLICY_H
#define XENONFIN_PLAYER_SYNC_POLICY_H

namespace player
{
    enum Decision { kWait = 0, kPresent = 1, kDrop = 2 };

    // Maps wall time to media time and back, with pause/resume support.
    // P1 uses the wall clock as the master; P2 replaces NowMs() with the
    // audio-sample clock but keeps the same interface and decisions.
    class PresentationClock
    {
    public:
        PresentationClock();

        void Reset(long long wallMs, long long mediaMs);
        long long NowMs(long long wallMs) const;
        void Pause(long long wallMs);
        void Resume(long long wallMs);
        bool Paused() const { return m_paused; }
        long long PausedTotalMs() const { return m_pausedTotal; }

    private:
        long long m_baseWall;
        long long m_baseMedia;
        long long m_pauseStart;
        long long m_pausedTotal;
        bool m_paused;
    };

    // nowMedia and pts are in the same (media) time base, in milliseconds.
    Decision Decide(long long nowMedia, long long pts,
                    int earlyMs, int lateMs);
}

#endif // XENONFIN_PLAYER_SYNC_POLICY_H
