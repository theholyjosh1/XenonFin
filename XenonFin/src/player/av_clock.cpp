// av_clock.cpp - see av_clock.h. Pure C++03, unit-tested on desktop.
#include "av_clock.h"

namespace player
{
    AudioClock::AudioClock()
        : m_startSamples(0), m_samplesPlayed(0),
          m_sampleRate(48000), m_offsetMs(0)
    {
    }

    void AudioClock::Reset(long long samplesPlayed, int sampleRate,
                           int offsetMs)
    {
        m_startSamples = samplesPlayed;
        m_samplesPlayed = samplesPlayed;
        m_sampleRate = sampleRate > 0 ? sampleRate : 48000;
        m_offsetMs = offsetMs;
    }

    void AudioClock::Update(long long samplesPlayed)
    {
        m_samplesPlayed = samplesPlayed;
    }

    long long AudioClock::NowMs() const
    {
        const long long delta = m_samplesPlayed - m_startSamples;
        return delta * 1000LL / m_sampleRate + m_offsetMs;
    }

    void AudioClock::SetOffsetMs(int offsetMs)
    {
        m_offsetMs = offsetMs;
    }

    long long DriftMs(long long videoPtsMs, long long audioMs)
    {
        return videoPtsMs - audioMs;
    }
}
