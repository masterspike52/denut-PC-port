#pragma once

#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

#include "render/backend.h"
#include "render/free_ranges.h"

namespace render
{
// Puts data that never changes together in big buffers, since each buffer of its own takes 64 KB of the graphics card's
// memory at least, and some of the processor's too.
class SharedBuffers
{
public:
    explicit SharedBuffers(Backend& backend) : m_backend(backend) {}

    BufferSlice Add(const void* data, uint32_t size); // None when there's no memory
    void Free(const BufferSlice& slice);
    void EndFrame(); // at most 30 times a second

private:
    static constexpr uint32_t kBlockSize = 8u << 20;
    static constexpr uint32_t kGreatestSize = kBlockSize / 4; // anything bigger gets a buffer of its own
    static constexpr uint32_t kAlignment = 256;
    static constexpr uint64_t kFreeAfter = 30; // frames, by when the GPU has long been done with it

    struct Block
    {
        BufferId buffer;
        FreeRanges free{kBlockSize};
    };

    struct Freed
    {
        Block* block;
        uint64_t frame;
        uint32_t offset;
        uint32_t size;
    };

    Backend& m_backend;
    std::vector<std::unique_ptr<Block>> m_blocks;
    std::deque<Freed> m_freed;
    uint64_t m_frame = 0;
};
} // namespace render
