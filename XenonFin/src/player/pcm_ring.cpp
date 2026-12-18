// pcm_ring.cpp - see pcm_ring.h. Pure C++03, desktop-tested.
#include "pcm_ring.h"

#include <string.h>

namespace player
{
    PcmRing::PcmRing()
        : m_storage(NULL), m_capacity(0), m_read(0), m_write(0), m_queued(0)
    {
    }

    bool PcmRing::Init(unsigned char* storage, int capacity)
    {
        if (storage == NULL || capacity <= 0) return false;
        m_storage = storage;
        m_capacity = capacity;
        Clear();
        return true;
    }

    void PcmRing::Clear()
    {
        m_read = 0;
        m_write = 0;
        m_queued = 0;
    }

    bool PcmRing::Write(const unsigned char* data, int bytes)
    {
        if (m_storage == NULL || data == NULL || bytes <= 0) return false;
        if (m_queued + bytes > m_capacity) return false;  // no drops
        const int first = m_capacity - m_write;
        const int n = bytes < first ? bytes : first;
        memcpy(m_storage + m_write, data, (size_t)n);
        if (bytes > n) memcpy(m_storage, data + n, (size_t)(bytes - n));
        m_write = (m_write + bytes) % m_capacity;
        m_queued += bytes;
        return true;
    }

    int PcmRing::Read(unsigned char* out, int bytes)
    {
        if (m_storage == NULL || out == NULL || bytes <= 0) return 0;
        const int n = bytes < m_queued ? bytes : m_queued;
        const int first = m_capacity - m_read;
        const int part = n < first ? n : first;
        memcpy(out, m_storage + m_read, (size_t)part);
        if (n > part) memcpy(out + part, m_storage, (size_t)(n - part));
        m_read = (m_read + n) % m_capacity;
        m_queued -= n;
        return n;
    }
}
