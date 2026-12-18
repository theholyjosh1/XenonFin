// frame_queue.cpp - see frame_queue.h. Pure C++03, unit-tested on desktop.
#include "frame_queue.h"

namespace player
{
    FrameRing::FrameRing()
        : m_capacity(kMaxFrameSlots), m_head(0), m_tail(0), m_count(0)
    {
        Clear();
    }

    void FrameRing::Configure(int capacity)
    {
        if (capacity < 3) capacity = 3;
        if (capacity > kMaxFrameSlots) capacity = kMaxFrameSlots;
        m_capacity = capacity;
        Clear();
    }

    void FrameRing::Clear()
    {
        for (int i = 0; i < kMaxFrameSlots; ++i)
        {
            m_slots[i].slot = -1;
            m_slots[i].ptsMs = 0;
            m_slots[i].occupied = false;
        }
        m_head = 0;
        m_tail = 0;
        m_count = 0;
    }

    bool FrameRing::Push(int slot, long long ptsMs)
    {
        if (m_count >= m_capacity) return false;
        m_slots[m_tail].slot = slot;
        m_slots[m_tail].ptsMs = ptsMs;
        m_slots[m_tail].occupied = true;
        m_tail = (m_tail + 1) % m_capacity;
        ++m_count;
        return true;
    }

    bool FrameRing::Pop(FrameSlot& out)
    {
        if (m_count == 0) return false;
        out = m_slots[m_head];
        m_slots[m_head].occupied = false;
        m_head = (m_head + 1) % m_capacity;
        --m_count;
        return true;
    }

    bool FrameRing::Peek(FrameSlot& out) const
    {
        if (m_count == 0) return false;
        out = m_slots[m_head];
        return true;
    }

    void FrameRing::DropOldest()
    {
        FrameSlot ignored;
        Pop(ignored);
    }

    int FrameRing::Depth() const { return m_count; }
}
