// av_clock.h - pure audio-master clock (no XDK headers).
#ifndef XENONFIN_PLAYER_AV_CLOCK_H
#define XENONFIN_PLAYER_AV_CLOCK_H

namespace player
{
    // Converts samples actually played by XAudio2 into media milliseconds.
    // Start and offset are integer milliseconds so unit tests are exact.
    class AudioClock
    {
    public:
        AudioClock();

        void Reset(long long samplesPlayed, int sampleRate, int offsetMs);
        void Update(long long samplesPlayed);
        long long NowMs() const;
        void SetOffsetMs(int offsetMs);
        int OffsetMs() const { return m_offsetMs; }
        long long StartSamples() const { return m_startSamples; }
        int SampleRate() const { return m_sampleRate; }

    private:
        long long m_startSamples;
        long long m_samplesPlayed;
        int m_sampleRate;
        int m_offsetMs;
    };

    // Positive = video is ahead of audio; negative = video is behind.
    long long DriftMs(long long videoPtsMs, long long audioMs);
}

#endif // XENONFIN_PLAYER_AV_CLOCK_H
