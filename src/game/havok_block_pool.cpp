#include "game/havok_block_pool.h"

#include <cstring>

#include "core/memory.h"
#include "platform/low_heap.h"

HavokBlockPool* g_havokBlockPool; // 0x82DF1D24

namespace
{
constexpr uint32_t kRangeSize = 0x900000;
constexpr uint32_t kBinRangeSize = 0x180000;
constexpr uint32_t kPageSize = 0x10000;
constexpr uint32_t kCommitFlags = 0x20001000; // MEM_COMMIT | MEM_LARGE_PAGES
constexpr int kBinCount = 6;
constexpr uint32_t kMaxBlockSize = 0x80;

void DoNothing(void*, uint32_t) // 0x824E3AD0
{
}

void PushBlock(HavokBlockPoolBin* bin, uint8_t* block)
{
    std::lock_guard<std::mutex> lock(bin->listLock);
    std::memcpy(block, &bin->freeBlocks, sizeof(uint32_t));
    bin->freeBlocks = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(block));
}

void* PopBlock(HavokBlockPoolBin* bin)
{
    std::lock_guard<std::mutex> lock(bin->listLock);
    if (!bin->freeBlocks)
        return nullptr;
    auto* const block = reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(bin->freeBlocks));
    std::memcpy(&bin->freeBlocks, block, sizeof(uint32_t));
    return block;
}
} // namespace

// 0x8228A560. Each bin gets 1.5 MB of the range; sizes up to 4 use bin 0, then one bin per power of two.
HavokBlockPool::HavokBlockPool()
    : pageCallback(DoNothing)
{
    // The Xbox reserves the range with VirtualAlloc and commits each page as a bin takes it.
    uint8_t* range = static_cast<uint8_t*>(platform::low_heap::Alloc(kRangeSize, kPageSize));
    rangeStart = range;
    rangeEnd = range + kRangeSize;
    uint32_t blockSize = 4;
    for (HavokBlockPoolBin& bin : bins)
    {
        bin.nextPage = range;
        bin.rangeStart = range;
        bin.blockSize = blockSize;
        bin.rangeEnd = range + kBinRangeSize;
        bin.commitFlags = kCommitFlags;
        bin.pageSize = kPageSize;
        bin.blocksPerPage = kPageSize / blockSize;
        blockSize *= 2;
        range += kBinRangeSize;
    }
    for (uint32_t size = 0; size <= kMaxBlockSize; ++size)
    {
        int32_t bin = 0;
        if (size > 4)
        {
            int32_t bits = 0;
            for (uint32_t rest = size - 1; rest; rest >>= 1)
                ++bits;
            bin = bits - 2;
        }
        binOfSize[size] = bin;
    }
}

// 0x8228A6B0
HavokBlockPool::~HavokBlockPool()
{
    platform::low_heap::Free(rangeStart);
}

void HavokBlockPool::operator delete(void* p)
{
    Mem_Free(p);
}

// 0x82348820. Commits the bin's next page, keeps its first block and frees the rest; null once the range is used.
void* HavokBlockPool_Refill(HavokBlockPoolBin* bin, HavokBlockPoolCallback callback)
{
    if (bin->nextPage == bin->rangeEnd)
    {
        callback(nullptr, 0);
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(bin->mutex);
    void* block = PopBlock(bin);
    if (!block && bin->nextPage != bin->rangeEnd)
    {
        uint8_t* const page = bin->nextPage;
        callback(page, bin->pageSize);
        for (uint32_t i = 0; i < bin->blocksPerPage; ++i)
        {
            uint8_t* const p = page + bin->blockSize * i;
            if (i)
                PushBlock(bin, p);
            else
                block = p;
        }
        bin->nextPage += bin->pageSize;
    }
    return block;
}

// 0x82348420. Small blocks come from the pool while it exists; alignment is capped at 16.
void* HavokSystem_Alloc(uint32_t size, int32_t alignment)
{
    const uint32_t align = static_cast<uint32_t>(alignment >= 16 ? 16 : alignment);
    HavokBlockPool* const pool = g_havokBlockPool;
    if (pool && size <= kMaxBlockSize)
    {
        HavokBlockPoolBin* const bin = &pool->bins[pool->binOfSize[size]];
        void* block = PopBlock(bin);
        if (!block)
            block = HavokBlockPool_Refill(bin, pool->pageCallback);
        if (block)
            return block; // port only: a full bin goes on in the heap, where the Xbox gives null
    }
    if (align)
        return Mem_AllocAligned(size, align);
    return Mem_Alloc(size);
}

// 0x82348500. A block in the pool's range goes back to its bin, found by its sixth of the range.
void HavokSystem_Free(void* block)
{
    HavokBlockPool* const pool = g_havokBlockPool;
    auto* const p = static_cast<uint8_t*>(block);
    if (!pool || p < pool->rangeStart || p >= pool->rangeEnd)
    {
        Mem_Free(block);
        return;
    }
    const auto bin = static_cast<uint32_t>(kBinCount * static_cast<uint64_t>(p - pool->rangeStart) /
                                           static_cast<uint64_t>(pool->rangeEnd - pool->rangeStart));
    PushBlock(&pool->bins[bin], p);
}
