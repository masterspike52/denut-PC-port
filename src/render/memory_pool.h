#pragma once

#include <cstdint>
#include <functional>
#include <future>
#include <iterator>
#include <map>
#include <memory>
#include <utility>
#include <vector>

// Gives a backend's resources places in big pieces of the graphics card's memory, since one with memory of its own can
// take milliseconds to make.
namespace render
{
// Heap frees itself when it goes, and is false when there's none.
template <typename Heap>
class MemoryPool
{
public:
    struct Block
    {
        Heap heap;
        std::map<uint64_t, uint64_t> free; // sizes by offset; neighbours are always one
        uint64_t room = kBlockSize;
    };

    struct Place
    {
        Block* block = nullptr; // null for nowhere
        uint64_t offset = 0;
        uint64_t size = 0;
    };

    static constexpr uint64_t kBlockSize = 64ull << 20;

    MemoryPool() = default;
    MemoryPool(const MemoryPool&) = delete;
    MemoryPool& operator=(const MemoryPool&) = delete;
    ~MemoryPool()
    {
        if (m_spare.valid())
            m_spare.wait();
    }

    // make allocates a block, on another thread.
    void Init(std::function<Heap()> make)
    {
        m_make = std::move(make);
        MakeSpare();
    }

    // Nowhere when that's too big for a block or there's no memory.
    Place Allocate(uint64_t size, uint64_t alignment);
    void Free(const Place& place);

private:
    static constexpr uint64_t kGreatestSize = kBlockSize / 4; // anything bigger gets memory of its own
    static constexpr uint64_t kSpareBelow = kBlockSize / 2;   // of room in the newest block, for the next to be made

    void MakeSpare() { m_spare = std::async(std::launch::async, m_make); }
    static Place AllocateIn(Block& block, uint64_t size, uint64_t alignment);

    std::function<Heap()> m_make;
    std::vector<std::unique_ptr<Block>> m_blocks;
    std::future<Heap> m_spare; // another thread makes the next block before it's needed
};

template <typename Heap>
typename MemoryPool<Heap>::Place MemoryPool<Heap>::AllocateIn(Block& block, uint64_t size, uint64_t alignment)
{
    if (block.room < size)
        return {};
    for (auto it = block.free.begin(); it != block.free.end(); ++it)
    {
        const auto [start, length] = *it;
        const uint64_t offset = (start + alignment - 1) / alignment * alignment;
        if (offset + size > start + length)
            continue;
        block.free.erase(it);
        if (offset > start)
            block.free[start] = offset - start;
        if (offset + size < start + length)
            block.free[offset + size] = start + length - offset - size;
        block.room -= size;
        return {&block, offset, size};
    }
    return {};
}

template <typename Heap>
typename MemoryPool<Heap>::Place MemoryPool<Heap>::Allocate(uint64_t size, uint64_t alignment)
{
    if (!m_make || !size || size > kGreatestSize)
        return {};
    Place place;
    for (const std::unique_ptr<Block>& block : m_blocks)
    {
        place = AllocateIn(*block, size, alignment);
        if (place.block)
            break;
    }
    if (!place.block)
    {
        if (!m_spare.valid())
            MakeSpare();
        Heap heap = m_spare.get();
        if (!heap)
            return {};
        auto block = std::make_unique<Block>();
        block->heap = std::move(heap);
        block->free[0] = kBlockSize;
        m_blocks.push_back(std::move(block));
        place = AllocateIn(*m_blocks.back(), size, alignment);
    }
    if (m_blocks.back()->room < kSpareBelow && !m_spare.valid())
        MakeSpare();
    return place;
}

template <typename Heap>
void MemoryPool<Heap>::Free(const Place& place)
{
    if (!place.block)
        return;
    std::map<uint64_t, uint64_t>& free = place.block->free;
    auto added = free.emplace(place.offset, place.size).first;
    place.block->room += place.size;
    if (const auto next = std::next(added); next != free.end() && added->first + added->second == next->first)
    {
        added->second += next->second;
        free.erase(next);
    }
    if (added != free.begin())
    {
        const auto before = std::prev(added);
        if (before->first + before->second == added->first)
        {
            before->second += added->second;
            free.erase(added);
        }
    }
}
} // namespace render
