#include "render/shared_buffers.h"

#include <algorithm>
#include <utility>

namespace render
{
namespace
{
uint32_t RoomFor(uint32_t size, uint32_t alignment)
{
    return (size + alignment - 1) / alignment * alignment;
}
} // namespace

BufferSlice SharedBuffers::Add(const void* data, uint32_t size)
{
    if (!data || !size)
        return {};
    if (size > kGreatestSize)
    {
        const BufferId own = m_backend.CreateBuffer(size);
        if (own == BufferId::None)
            return {};
        m_backend.WriteBuffer(own, 0, data, size);
        return {own, 0, size};
    }

    const uint32_t room = RoomFor(size, kAlignment);
    Block* home = nullptr;
    uint64_t offset = FreeRanges::kNowhere;
    for (const std::unique_ptr<Block>& block : m_blocks)
    {
        offset = block->free.Take(room, kAlignment);
        home = block.get();
        if (offset != FreeRanges::kNowhere)
            break;
    }
    if (offset == FreeRanges::kNowhere)
    {
        const BufferId buffer = m_backend.CreateFixedBuffer(kBlockSize);
        if (buffer == BufferId::None)
            return {};
        home = m_blocks.emplace_back(std::make_unique<Block>(buffer)).get();
        offset = home->free.Take(room, kAlignment);
    }
    m_backend.FillBuffer(home->buffer, static_cast<uint32_t>(offset), data, size);
    return {home->buffer, static_cast<uint32_t>(offset), size};
}

void SharedBuffers::Free(const BufferSlice& slice)
{
    const auto home = std::find_if(m_blocks.begin(), m_blocks.end(),
                                   [&](const auto& block) { return block->buffer == slice.buffer; });
    if (home == m_blocks.end())
        m_backend.DestroyBuffer(slice.buffer);
    else
        m_freed.push_back({home->get(), m_frame, slice.offset, RoomFor(slice.size, kAlignment)});
}

void SharedBuffers::EndFrame()
{
    ++m_frame;
    bool anyEmpty = false;
    for (; !m_freed.empty() && m_frame - m_freed.front().frame >= kFreeAfter; m_freed.pop_front())
    {
        const Freed& freed = m_freed.front();
        freed.block->free.Give(freed.offset, freed.size);
        anyEmpty |= freed.block->free.IsAllFree();
    }
    if (!anyEmpty)
        return;
    bool isKept = false; // one of them, for what comes next
    std::erase_if(m_blocks,
                  [&](const auto& block)
                  {
                      if (!block->free.IsAllFree() || !std::exchange(isKept, true))
                          return false;
                      m_backend.DestroyBuffer(block->buffer);
                      return true;
                  });
}
} // namespace render
