#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <memory>
#include <utility>
#include <vector>

namespace render
{
// For structs without padding.
template <typename T>
struct BytesHash
{
    size_t operator()(const T& value) const
    {
        static_assert(sizeof(T) % sizeof(uint32_t) == 0);
        std::array<uint32_t, sizeof(T) / sizeof(uint32_t)> words;
        std::memcpy(words.data(), &value, sizeof(T));

        uint64_t hash = 0xCBF29CE484222325ull;
        for (const uint32_t word : words)
        {
            hash = (hash ^ word) * 0x100000001B3ull;
            hash ^= hash >> 29;
        }
        return static_cast<size_t>(hash);
    }
};

template <typename T>
struct BytesEqual
{
    bool operator()(const T& left, const T& right) const { return std::memcmp(&left, &right, sizeof(T)) == 0; }
};

// Handles are a slot's index plus one, with the slot's generation above it so that stale ones find nothing.
template <typename Id, typename Item>
class SlotMap
{
public:
    Id Add(std::unique_ptr<Item> item)
    {
        uint32_t index;
        if (m_free.empty())
        {
            if (m_slots.size() >= kIndexMask)
                return Id::None;
            index = static_cast<uint32_t>(m_slots.size());
            m_slots.emplace_back();
        }
        else
        {
            index = m_free.front();
            m_free.pop_front();
        }
        m_slots[index].item = std::move(item);
        return static_cast<Id>((m_slots[index].generation << kIndexBits) | (index + 1));
    }

    Item* Find(Id id) const
    {
        const uint32_t index = IndexOf(id);
        return index < m_slots.size() ? m_slots[index].item.get() : nullptr;
    }

    std::unique_ptr<Item> Remove(Id id)
    {
        const uint32_t index = IndexOf(id);
        if (index >= m_slots.size() || !m_slots[index].item)
            return nullptr;
        m_slots[index].generation = (m_slots[index].generation + 1) & (UINT32_MAX >> kIndexBits);
        m_free.push_back(index);
        return std::move(m_slots[index].item);
    }

private:
    static constexpr uint32_t kIndexBits = 20;
    static constexpr uint32_t kIndexMask = (1u << kIndexBits) - 1;

    struct Slot
    {
        uint32_t generation = 0;
        std::unique_ptr<Item> item;
    };

    uint32_t IndexOf(Id id) const
    {
        const uint32_t value = static_cast<uint32_t>(id);
        const uint32_t index = (value & kIndexMask) - 1;
        return index < m_slots.size() && m_slots[index].generation == value >> kIndexBits ? index : UINT32_MAX;
    }

    std::vector<Slot> m_slots;
    std::deque<uint32_t> m_free;
};
} // namespace render
