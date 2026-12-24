#include "platform/low_heap.h"

#include <windows.h>

#include <atomic>
#include <bit>
#include <cstdint>
#include <cstring>

namespace platform::low_heap
{
namespace
{
constexpr size_t kAlign = 16;
constexpr size_t kMinPayload = 16; // room for the free-list links
constexpr size_t kFreeFlag = 1;

// Two-level segregated free lists: 32 lists per power of two, exact 16-byte steps below kSmallSize.
constexpr int kSlLog2 = 5;
constexpr int kSlCount = 1 << kSlLog2;
constexpr int kFlShift = kSlLog2 + 4; // 4 = log2(kAlign)
constexpr size_t kSmallSize = size_t(1) << kFlShift;
constexpr int kFlCount = 32 - kFlShift + 1; // block sizes stay below 4 GB

constexpr uintptr_t kLowLimit = 0x100000000ull;
constexpr uintptr_t kLowStart = 0x10000;
constexpr size_t kGranularity = 0x10000;
constexpr size_t kMaxReserve = size_t(2) << 30;
constexpr size_t kCommitStep = size_t(8) << 20;

struct Block
{
    Block* prevPhys;  // the block just below this one; null for the arena's first block
    size_t sizeFlags; // payload bytes, with kFreeFlag in bit 0
    Block* nextFree;  // the free-list links overlay the payload while the block is free
    Block* prevFree;
};
constexpr size_t kHeaderSize = offsetof(Block, nextFree);

struct Arena
{
    SRWLOCK lock = SRWLOCK_INIT;
    uint8_t* base = nullptr;
    size_t reserved = 0;
    size_t committed = 0;
    Block* sentinel = nullptr; // a used, empty block closing the committed range
    uint32_t flBitmap = 0;
    uint32_t slBitmap[kFlCount] = {};
    Block* heads[kFlCount][kSlCount] = {};
};
Arena g_arena;
FreeObserver g_observer = nullptr; // called with the lock held
std::atomic<FullHandler> g_fullHandler{nullptr};

size_t SizeOf(const Block* block)
{
    return block->sizeFlags & ~kFreeFlag;
}

bool IsFree(const Block* block)
{
    return (block->sizeFlags & kFreeFlag) != 0;
}

uint8_t* PayloadOf(Block* block)
{
    return reinterpret_cast<uint8_t*>(block) + kHeaderSize;
}

Block* BlockOf(void* payload)
{
    return reinterpret_cast<Block*>(static_cast<uint8_t*>(payload) - kHeaderSize);
}

Block* NextPhys(Block* block)
{
    return reinterpret_cast<Block*>(PayloadOf(block) + SizeOf(block));
}

size_t RoundSize(size_t size)
{
    size = (size + kAlign - 1) & ~(kAlign - 1);
    return size < kMinPayload ? kMinPayload : size;
}

void Mapping(size_t size, int& fl, int& sl)
{
    if (size < kSmallSize)
    {
        fl = 0;
        sl = static_cast<int>(size / (kSmallSize / kSlCount));
        return;
    }
    const int msb = static_cast<int>(std::bit_width(size)) - 1;
    fl = msb - kFlShift + 1;
    sl = static_cast<int>(size >> (msb - kSlLog2)) ^ kSlCount;
}

void Insert(Block* block)
{
    int fl;
    int sl;
    Mapping(SizeOf(block), fl, sl);
    Block* const head = g_arena.heads[fl][sl];
    block->nextFree = head;
    block->prevFree = nullptr;
    if (head)
        head->prevFree = block;
    g_arena.heads[fl][sl] = block;
    g_arena.flBitmap |= 1u << fl;
    g_arena.slBitmap[fl] |= 1u << sl;
}

void Remove(Block* block)
{
    int fl;
    int sl;
    Mapping(SizeOf(block), fl, sl);
    if (block->prevFree)
        block->prevFree->nextFree = block->nextFree;
    else
        g_arena.heads[fl][sl] = block->nextFree;
    if (block->nextFree)
        block->nextFree->prevFree = block->prevFree;

    if (!g_arena.heads[fl][sl])
    {
        g_arena.slBitmap[fl] &= ~(1u << sl);
        if (!g_arena.slBitmap[fl])
            g_arena.flBitmap &= ~(1u << fl);
    }
}

// A free block of at least size bytes; the size is rounded up a list so any block found fits.
Block* FindFree(size_t size)
{
    if (size >= kSmallSize)
        size += (size_t(1) << (std::bit_width(size) - 1 - kSlLog2)) - 1;
    int fl;
    int sl;
    Mapping(size, fl, sl);
    if (fl >= kFlCount)
        return nullptr;

    uint32_t slMap = g_arena.slBitmap[fl] & (~0u << sl);
    if (!slMap)
    {
        const uint32_t flMap = g_arena.flBitmap & (~0u << (fl + 1));
        if (!flMap)
            return nullptr;
        fl = std::countr_zero(flMap);
        slMap = g_arena.slBitmap[fl];
    }
    return g_arena.heads[fl][std::countr_zero(slMap)];
}

// Marks the block free, merges it with free neighbours and lists it.
void FreeBlock(Block* block)
{
    block->sizeFlags |= kFreeFlag;
    Block* const next = NextPhys(block);
    if (IsFree(next))
    {
        Remove(next);
        block->sizeFlags += SizeOf(next) + kHeaderSize;
    }
    Block* const prev = block->prevPhys;
    if (prev && IsFree(prev))
    {
        Remove(prev);
        prev->sizeFlags += SizeOf(block) + kHeaderSize;
        block = prev;
    }
    NextPhys(block)->prevPhys = block;
    Insert(block);
}

// Cuts a used block down to size bytes; a remainder big enough for a block is freed.
void Trim(Block* block, size_t size)
{
    const size_t total = SizeOf(block);
    if (total < size + kHeaderSize + kMinPayload)
        return;
    Block* const rest = reinterpret_cast<Block*>(PayloadOf(block) + size);
    rest->prevPhys = block;
    rest->sizeFlags = total - size - kHeaderSize;
    block->sizeFlags = size;
    NextPhys(rest)->prevPhys = rest;
    FreeBlock(rest);
}

// Reserves the largest free range below 4 GB, up to kMaxReserve.
bool Reserve()
{
    for (int attempt = 0; attempt < 4; ++attempt)
    {
        uintptr_t bestBase = 0;
        size_t bestSize = 0;
        uintptr_t address = kLowStart;
        MEMORY_BASIC_INFORMATION info;
        while (address < kLowLimit && VirtualQuery(reinterpret_cast<void*>(address), &info, sizeof(info)))
        {
            const uintptr_t regionBase = reinterpret_cast<uintptr_t>(info.BaseAddress);
            const uintptr_t regionEnd = regionBase + info.RegionSize;
            if (info.State == MEM_FREE)
            {
                const uintptr_t start = (regionBase + kGranularity - 1) & ~(kGranularity - 1);
                const uintptr_t end = regionEnd < kLowLimit ? regionEnd : kLowLimit;
                if (end > start && end - start > bestSize)
                {
                    bestBase = start;
                    bestSize = end - start;
                }
            }
            address = regionEnd;
        }

        if (!bestSize)
            return false;
        if (bestSize > kMaxReserve)
            bestSize = kMaxReserve;
        // Another thread can take the range between the scan and this call, so scan again on failure.
        if (void* base = VirtualAlloc(reinterpret_cast<void*>(bestBase), bestSize, MEM_RESERVE, PAGE_READWRITE))
        {
            g_arena.base = static_cast<uint8_t*>(base);
            g_arena.reserved = bestSize;
            return true;
        }
    }
    return false;
}

// Commits more of the arena so a request of size bytes can be found; the new range joins the free lists.
bool Grow(size_t size)
{
    const size_t needed = size + (size >> kSlLog2) + kSmallSize + 2 * kHeaderSize;
    size_t step = (needed + kCommitStep - 1) / kCommitStep * kCommitStep;
    const size_t left = g_arena.reserved - g_arena.committed;
    if (step > left)
        step = left;
    if (step < needed)
        return false;
    if (!VirtualAlloc(g_arena.base + g_arena.committed, step, MEM_COMMIT, PAGE_READWRITE))
        return false;

    // The old sentinel, or the arena's first block, now spans the new range up to a new sentinel.
    Block* block = g_arena.sentinel;
    if (!block)
    {
        block = reinterpret_cast<Block*>(g_arena.base);
        block->prevPhys = nullptr;
    }
    g_arena.committed += step;
    Block* const sentinel = reinterpret_cast<Block*>(g_arena.base + g_arena.committed - kHeaderSize);
    block->sizeFlags = static_cast<size_t>(reinterpret_cast<uint8_t*>(sentinel) - PayloadOf(block));
    sentinel->prevPhys = block;
    sentinel->sizeFlags = 0;
    g_arena.sentinel = sentinel;
    FreeBlock(block);
    return true;
}

bool InArena(const void* payload)
{
    const auto* address = static_cast<const uint8_t*>(payload);
    return address > g_arena.base && address < g_arena.base + g_arena.committed;
}

void* AllocLocked(size_t size, size_t alignment)
{
    if (!g_arena.base && !Reserve())
        return nullptr;
    if (size > g_arena.reserved || alignment > g_arena.reserved)
        return nullptr;

    size = RoundSize(size);
    // Over-ask for wider alignment, so the gap in front can be split off as a block of its own.
    const size_t search = alignment > kAlign ? size + alignment + kHeaderSize + kMinPayload : size;
    Block* block = FindFree(search);
    if (!block)
    {
        if (!Grow(search))
            return nullptr;
        block = FindFree(search);
        if (!block)
            return nullptr;
    }
    Remove(block);
    block->sizeFlags &= ~kFreeFlag;

    if (alignment > kAlign)
    {
        const uintptr_t payload = reinterpret_cast<uintptr_t>(PayloadOf(block));
        uintptr_t aligned = (payload + alignment - 1) & ~(alignment - 1);
        if (aligned != payload && aligned - payload < kHeaderSize + kMinPayload)
            aligned += alignment;
        if (aligned != payload)
        {
            const size_t gap = aligned - payload;
            Block* const alignedBlock = reinterpret_cast<Block*>(aligned - kHeaderSize);
            alignedBlock->prevPhys = block;
            alignedBlock->sizeFlags = SizeOf(block) - gap;
            NextPhys(alignedBlock)->prevPhys = alignedBlock;
            block->sizeFlags = gap - kHeaderSize;
            FreeBlock(block);
            block = alignedBlock;
        }
    }

    Trim(block, size);
    return PayloadOf(block);
}

void ReleaseBlock(Block* block)
{
    if (!g_observer || !g_observer(PayloadOf(block), SizeOf(block)))
        FreeBlock(block);
}

void* ReallocLocked(void* payload, size_t size)
{
    if (size > g_arena.reserved)
        return nullptr;
    Block* const block = BlockOf(payload);
    const size_t wanted = RoundSize(size);
    const size_t current = SizeOf(block);
    if (wanted <= current)
    {
        Trim(block, wanted);
        return payload;
    }

    // Grow in place into a free block that follows.
    Block* const next = NextPhys(block);
    if (IsFree(next) && current + kHeaderSize + SizeOf(next) >= wanted)
    {
        Remove(next);
        block->sizeFlags += SizeOf(next) + kHeaderSize;
        NextPhys(block)->prevPhys = block;
        Trim(block, wanted);
        return payload;
    }

    void* const moved = AllocLocked(size, kAlign);
    if (!moved)
        return nullptr;
    std::memcpy(moved, payload, current);
    ReleaseBlock(block);
    return moved;
}

class LockGuard
{
public:
    LockGuard()
    {
        AcquireSRWLockExclusive(&g_arena.lock);
    }
    ~LockGuard()
    {
        ReleaseSRWLockExclusive(&g_arena.lock);
    }
    LockGuard(const LockGuard&) = delete;
    LockGuard& operator=(const LockGuard&) = delete;
};

bool MakeRoom()
{
    const FullHandler handler = g_fullHandler;
    return handler && handler();
}

void* TryAlloc(size_t size, size_t alignment)
{
    LockGuard guard;
    return AllocLocked(size, alignment);
}

void* TryRealloc(void* block, size_t size)
{
    LockGuard guard;
    return InArena(block) ? ReallocLocked(block, size) : nullptr;
}
} // namespace

void* Alloc(size_t size, size_t alignment)
{
    alignment = alignment < kAlign ? kAlign : alignment;
    void* const block = TryAlloc(size, alignment);
    return block || !MakeRoom() ? block : TryAlloc(size, alignment);
}

void* Realloc(void* block, size_t size)
{
    if (!block)
        return Alloc(size, kAlign);
    void* const moved = TryRealloc(block, size);
    return moved || !MakeRoom() ? moved : TryRealloc(block, size);
}

bool Free(void* block)
{
    if (!block)
        return false;
    LockGuard guard;
    if (!InArena(block))
        return false;
    ReleaseBlock(BlockOf(block));
    return true;
}

void FreeKept(void* block)
{
    LockGuard guard;
    FreeBlock(BlockOf(block));
}

void SetFullHandler(FullHandler handler)
{
    g_fullHandler = handler;
}

void SetFreeObserver(FreeObserver observer)
{
    LockGuard guard;
    g_observer = observer;
}

size_t Size(const void* block)
{
    if (!block)
        return 0;
    LockGuard guard;
    if (!InArena(block))
        return 0;
    return SizeOf(BlockOf(const_cast<void*>(block)));
}
}
