#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>
#include <vector>

namespace render
{
// A map of numbers other than 0 to small values, all in one block of memory, so that finding one mostly takes a single
// read. Adding or erasing moves the others. Its names are the standard maps' where SharedMap uses them.
template <typename Key, typename Value>
class FlatMap
{
public:
    static_assert(std::is_unsigned_v<Key>);
    using key_type = Key;
    using mapped_type = Value;
    using value_type = std::pair<Key, Value>;
    using iterator = value_type*;

    bool empty() const { return !m_count; }
    iterator end() { return nullptr; }

    iterator find(Key key)
    {
        if (!m_count)
            return nullptr;
        value_type& slot = m_slots[PlaceOf(key)];
        return slot.first ? &slot : nullptr;
    }

    std::pair<iterator, bool> insert_or_assign(Key key, Value value)
    {
        if (2 * (m_count + 1) > m_slots.size())
            Rebuild(m_slots.empty() ? kLeastSlots : 2 * m_slots.size());
        value_type& slot = m_slots[PlaceOf(key)];
        const bool isNew = !slot.first;
        m_count += isNew;
        slot = {key, std::move(value)};
        return {&slot, isNew};
    }

    // Leaves the other one empty.
    void merge(FlatMap& other)
    {
        for (value_type& slot : other.m_slots)
        {
            if (slot.first)
                insert_or_assign(slot.first, std::move(slot.second));
            slot = value_type{};
        }
        other.m_count = 0;
    }

    // Calls condition once for each entry, and erases those it's true for.
    template <typename Condition>
    void EraseIf(Condition condition)
    {
        const size_t before = m_count;
        for (value_type& slot : m_slots)
        {
            if (!slot.first || !condition(slot))
                continue;
            slot = value_type{};
            --m_count;
        }
        if (m_count != before) // what's behind an empty slot now wouldn't be found
            Rebuild(m_slots.size());
    }

private:
    static constexpr size_t kLeastSlots = 64;

    // The key's slot, or the empty one it would get.
    size_t PlaceOf(Key key) const
    {
        const size_t mask = m_slots.size() - 1;
        size_t place = (key * 0x9E3779B97F4A7C15ull) >> (64 - std::countr_zero(m_slots.size()));
        while (m_slots[place].first && m_slots[place].first != key)
            place = (place + 1) & mask;
        return place;
    }

    void Rebuild(size_t size)
    {
        std::vector<value_type> old(size);
        old.swap(m_slots);
        for (value_type& slot : old)
        {
            if (slot.first)
                m_slots[PlaceOf(slot.first)] = std::move(slot);
        }
    }

    std::vector<value_type> m_slots; // a power of two of them, at least half of them empty
    size_t m_count = 0;
};
} // namespace render
