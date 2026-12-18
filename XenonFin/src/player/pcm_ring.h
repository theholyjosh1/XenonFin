// pcm_ring.h - pure byte ring for decoded PCM (no XDK headers).
#ifndef XENONFIN_PLAYER_PCM_RING_H
#define XENONFIN_PLAYER_PCM_RING_H

namespace player
{
    // Single-producer / single-consumer byte ring. Callers serialise access
    // with a critical section on the console (S3 is single-threaded anyway).
    // No drops: Write returns false when full so the caller can decode later.
    class PcmRing
    {
    public:
        PcmRing();
        bool Init(unsigned char* storage, int capacity);
        bool Write(const unsigned char* data, int bytes);
        int  Read(unsigned char* out, int bytes);
        int  Queued() const { return m_queued; }
        int  Capacity() const { return m_capacity; }
        void Clear();

    private:
        unsigned char* m_storage;
        int m_capacity, m_read, m_write, m_queued;
    };
}

#endif // XENONFIN_PLAYER_PCM_RING_H
