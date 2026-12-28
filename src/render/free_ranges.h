#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <map>

namespace render
{
// What's free of a block that's handed out in parts.
class FreeRanges
{
public:
    static constexpr uint64_t kNowhere = UINT64_MAX;

    explicit FreeRanges(uint64_t size) : m_ranges{{0, size}}, m_size(size), m_room(size), m_tooMuch(size + 1) {}

    uint64_t Room() const { return m_room; }
    bool IsAllFree() const { return m_room == m_size; }

    // The offset it got, or kNowhere.
    uint64_t Take(uint64_t size, uint64_t alignment)
    {
        if (m_room < size || size >= m_tooMuch)
            return kNowhere;
        for (auto it = m_ranges.begin(); it != m_ranges.end(); ++it)
        {
            const auto [start, length] = *it;
            const uint64_t offset = (start + alignment - 1) / alignment * alignment;
            if (offset + size > start + length)
                continue;
            m_ranges.erase(it);
            if (offset > start)
                m_ranges[start] = offset - start;
            if (offset + size < start + length)
                m_ranges[offset + size] = start + length - offset - size;
            m_room -= size;
            return offset;
        }
        m_tooMuch = size;
        return kNowhere;
    }

    void Give(uint64_t offset, uint64_t size)
    {
        auto added = m_ranges.emplace(offset, size).first;
        m_room += size;
        m_tooMuch = m_size + 1;
        if (const auto next = std::next(added); next != m_ranges.end() && added->first + added->second == next->first)
        {
            added->second += next->second;
            m_ranges.erase(next);
        }
        if (added == m_ranges.begin())
            return;
        const auto before = std::prev(added);
        if (before->first + before->second != added->first)
            return;
        before->second += added->second;
        m_ranges.erase(added);
    }

private:
    std::map<uint64_t, uint64_t> m_ranges; // sizes by offset; neighbours are always one
    uint64_t m_size;
    uint64_t m_room;
    uint64_t m_tooMuch; // the least that there was no place for since any was given back
};
} // namespace render
