// frame_queue.h - pure bounded ring of decoded frame slots (no XDK headers).
#ifndef XENONFIN_PLAYER_FRAME_QUEUE_H
#define XENONFIN_PLAYER_FRAME_QUEUE_H

namespace player
{
    const int kMaxFrameSlots = 5;

    struct FrameSlot
    {
        int        slot;       // index into the texture ring
        long long  ptsMs;      // presentation timestamp
        bool       occupied;
    };

    // The caller serialises access (critical section) because this class is
    // deliberately XDK-free: the decode worker pushes, the render thread pops.
    class FrameRing
    {
    public:
        FrameRing();

        void Configure(int capacity);   // clamped to [3, kMaxFrameSlots]
        bool Push(int slot, long long ptsMs);
        bool Pop(FrameSlot& out);
        bool Peek(FrameSlot& out) const;
        void DropOldest();
        int  Depth() const;
        void Clear();
        int  Capacity() const { return m_capacity; }

    private:
        FrameSlot m_slots[kMaxFrameSlots];
        int m_capacity, m_head, m_tail, m_count;
    };
}

#endif // XENONFIN_PLAYER_FRAME_QUEUE_H
