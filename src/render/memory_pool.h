#pragma once

#include <algorithm>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <utility>
#include <vector>

#include "render/free_ranges.h"

// Gives a backend's resources places in big pieces of the graphics card's memory, since one with memory of its own can
// take milliseconds to make.
namespace render
{
// Heap frees itself when it goes, and is false when there's none.
template <typename Heap>
class MemoryPool
{
public:
    static constexpr uint64_t kBlockSize = 64ull << 20;

    struct Block
    {
        Heap heap;
        FreeRanges free{kBlockSize};
    };

    struct Place
    {
        Block* block = nullptr; // null for nowhere
        uint64_t offset = 0;
        uint64_t size = 0;
    };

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
    void Free(const Place& place); // once what was there is gone

private:
    static constexpr uint64_t kGreatestSize = kBlockSize / 4; // anything bigger gets memory of its own
    static constexpr uint64_t kSpareBelow = kBlockSize / 2;   // of room in the newest block, for the next to be made

    void MakeSpare() { m_spare = std::async(std::launch::async, m_make); }

    std::function<Heap()> m_make;
    std::vector<std::unique_ptr<Block>> m_blocks;
    std::future<Heap> m_spare; // another thread makes the next block before it's needed
};

template <typename Heap>
typename MemoryPool<Heap>::Place MemoryPool<Heap>::Allocate(uint64_t size, uint64_t alignment)
{
    if (!m_make || !size || size > kGreatestSize)
        return {};
    Place place;
    const auto allocateIn = [&](Block& block)
    {
        const uint64_t offset = block.free.Take(size, alignment);
        if (offset != FreeRanges::kNowhere)
            place = {&block, offset, size};
        return place.block != nullptr;
    };
    if (std::none_of(m_blocks.begin(), m_blocks.end(), [&](const auto& block) { return allocateIn(*block); }))
    {
        if (!m_spare.valid())
            MakeSpare();
        Heap heap = m_spare.get();
        if (!heap)
            return {};
        auto block = std::make_unique<Block>();
        block->heap = std::move(heap);
        m_blocks.push_back(std::move(block));
        allocateIn(*m_blocks.back());
    }
    if (m_blocks.back()->free.Room() < kSpareBelow && !m_spare.valid())
        MakeSpare();
    return place;
}

template <typename Heap>
void MemoryPool<Heap>::Free(const Place& place)
{
    if (!place.block)
        return;
    place.block->free.Give(place.offset, place.size);
    // One that's empty is kept for what comes next.
    if (place.block->free.IsAllFree() &&
        std::count_if(m_blocks.begin(), m_blocks.end(), [](const auto& block) { return block->free.IsAllFree(); }) > 1)
        std::erase_if(m_blocks, [&](const auto& block) { return block.get() == place.block; });
}
} // namespace render
