#include "core/texture_pools.h"

#include <bit>

#include "core/bit_array.h"
#include "core/memory.h"
#include "platform/platform.h"

TexturePool* g_mainTexturePool;   // 0x82E198D4
TexturePool* g_secondTexturePool; // 0x82E198D8
uint32_t g_texturePoolSize;       // 0x82E198DC
uint32_t g_texturePoolBlockCount; // 0x82E198E0
RecursiveLock g_texturePoolLock;  // 0x82E198E4

namespace
{
constexpr uint32_t kMinBlockSize = 0x1000;
constexpr uint32_t kDefaultPoolSize = 0x100000;
constexpr uint32_t kSecondPoolBlocks = 1024; // in 4 KB units: one 4 MB block
constexpr uint32_t kSecondPoolLimit = 0x400000;
constexpr uint32_t kProtectReadWrite = 4;            // PAGE_READWRITE
constexpr uint32_t kProtect64KbPages = 0x20000000;   // MEM_LARGE_PAGES
constexpr uint32_t kProtect16MbPages = 0x80000000;   // MEM_16MB_PAGES

uint32_t BlockSize(uint32_t level)
{
    return kMinBlockSize << level;
}

// The block's index among blocks of the given size, from the pool's base.
uint32_t BlockIndex(const TexturePool* pool, const void* block, uint32_t blockSize)
{
    return static_cast<uint32_t>(static_cast<const uint8_t*>(block) - pool->base) / blockSize;
}

// Inlined into TexturePools_Create, once per pool.
void DestroyPool(TexturePool*& pool)
{
    if (!pool)
        return;
    for (uint32_t i = 0; i < pool->levelCount; ++i)
        Mem_Free(pool->levels[i].bitmap);
    Mem_Free(pool->levels);
    platform::PhysicalFree(pool->base);
    pool->base = nullptr;
    Mem_Free(pool);
    pool = nullptr;
}

TexturePool* NewPool(uint32_t levelCount, uint32_t blockCount, uint32_t protect)
{
    auto* pool = static_cast<TexturePool*>(Mem_Alloc(sizeof(TexturePool)));
    return pool ? TexturePool_ctor(pool, levelCount, blockCount, protect) : nullptr;
}

bool InPool(const TexturePool* pool, const void* block)
{
    const auto* address = static_cast<const uint8_t*>(block);
    return address >= pool->base && address < pool->base + pool->size;
}
} // namespace

// 0x829FBCB0. A binary search for the lowest set bit.
int32_t TexturePool_LowestSetBit(uint32_t value)
{
    if (!value)
        return -1;
    uint32_t width = 16;
    uint32_t mask = 0xFFFF;
    int32_t bit = 0;
    do
    {
        if (!((mask << bit) & value))
            bit += width;
        width >>= 1;
        mask >>= width;
    } while (width);
    return bit;
}

// 0x823330E8. blockCount blocks of the largest size, all free.
TexturePool* TexturePool_ctor(TexturePool* pool, uint32_t levelCount, uint32_t blockCount, uint32_t protect)
{
    pool->levelCount = levelCount;
    pool->protect = protect;
    pool->bytesInUse = 0;
    pool->freeCalls = 0;
    pool->size = BlockSize(levelCount - 1) * blockCount;
    pool->allocCalls = 0;
    pool->base = static_cast<uint8_t*>(XMem_AllocPhysical(pool->size, kMinBlockSize, protect));
    // Port only: with too little room left, a smaller pool with blurrier textures beats none.
    while (!pool->base && blockCount > 1)
    {
        blockCount /= 2;
        pool->size = BlockSize(levelCount - 1) * blockCount;
        pool->base = static_cast<uint8_t*>(XMem_AllocPhysical(pool->size, kMinBlockSize, protect));
    }
    pool->levels = static_cast<TexturePoolLevel*>(Mem_AllocZeroed(sizeof(TexturePoolLevel) * levelCount));

    // One bit per block of each size; the Xbox rounds blocks / 8 up through floats.
    uint32_t blocks = pool->size >> 12;
    for (uint32_t i = 0; i < levelCount; ++i, blocks >>= 1)
    {
        TexturePoolLevel& level = pool->levels[i];
        level.freeCount = 0;
        level.free = nullptr;
        level.bitmap = static_cast<uint8_t*>(Mem_AllocZeroed((blocks + 7) / 8));
    }

    const uint32_t largest = BlockSize(pool->levelCount - 1);
    for (uint8_t* block = pool->base; block < pool->base + pool->size; block += largest)
        TexturePool_PushFree(&pool->levels[levelCount - 1], block);
    return pool;
}

// 0x82333038
void TexturePool_PushFree(TexturePoolLevel* level, void* block)
{
    auto* node = static_cast<TexturePoolBlock*>(block);
    node->previous = nullptr;
    node->next = nullptr;

    TexturePoolBlock* head = level->free;
    if (head && node > head)
    {
        TexturePoolBlock* previous = head;
        while (previous->next && previous->next < node)
            previous = previous->next;
        node->previous = previous;
        node->next = previous->next;
        previous->next = node;
        if (node->next)
            node->next->previous = node;
    }
    else
    {
        node->next = head;
        if (level->free)
            level->free->previous = node;
        level->free = node;
    }
    ++level->freeCount;
}

// 0x8225B118. Splits the smallest free block that fits, leaving the halves it doesn't use free.
void* TexturePool_Alloc(TexturePool* pool, uint32_t size)
{
    ++pool->allocCalls;
    uint32_t blockSize = RoundUpToPowerOfTwo(size);
    if (blockSize < kMinBlockSize)
        blockSize = kMinBlockSize;
    const uint32_t wanted = static_cast<uint32_t>(std::bit_width(blockSize >> 12)) - 1;

    uint32_t level = wanted;
    while (level < pool->levelCount && !pool->levels[level].free)
        ++level;
    if (level >= pool->levelCount)
        return nullptr;

    TexturePoolLevel& from = pool->levels[level];
    TexturePoolBlock* block = from.free;
    from.free = block->next;
    if (from.free)
        from.free->previous = nullptr;
    --from.freeCount;

    uint32_t size2 = BlockSize(level);
    uint32_t index = BlockIndex(pool, block, size2);
    for (; level > wanted; --level)
    {
        Presence_Set(pool->levels[level].bitmap, index);
        size2 >>= 1;
        index *= 2;
        TexturePool_PushFree(&pool->levels[level - 1], reinterpret_cast<uint8_t*>(block) + size2);
    }
    Presence_Set(pool->levels[wanted].bitmap, index);
    pool->bytesInUse += blockSize;
    return block;
}

// 0x82333240. Finds the block's size from the lowest bitmap that marks it, then merges it with free buddies.
void TexturePool_Free(TexturePool* pool, void* block)
{
    auto* address = static_cast<uint8_t*>(block);
    uint32_t level;
    uint32_t blockSize;
    for (;;)
    {
        blockSize = kMinBlockSize;
        level = 0;
        uint32_t index = static_cast<uint32_t>(address - pool->base) >> 12;
        while (level < pool->levelCount && !Presence_Test(pool->levels[level].bitmap, index))
        {
            ++level;
            blockSize *= 2;
            index >>= 1;
        }
        TexturePoolLevel& current = pool->levels[level];
        Presence_Clear(current.bitmap, index);

        uint32_t buddyIndex;
        uint8_t* buddy;
        uint8_t* merged;
        if (index & 1)
        {
            buddyIndex = index - 1;
            buddy = address - blockSize;
            merged = address - blockSize;
        }
        else
        {
            buddyIndex = index + 1;
            buddy = address + blockSize;
            merged = address;
        }
        if (level == pool->levelCount - 1 || Presence_Test(current.bitmap, buddyIndex))
            break;

        // The buddy is free: take it off its list and free the pair as one block.
        auto* node = reinterpret_cast<TexturePoolBlock*>(buddy);
        if (node->previous)
            node->previous->next = node->next;
        else
            current.free = node->next;
        if (node->next)
            node->next->previous = node->previous;
        address = merged;
        --current.freeCount;
        pool->bytesInUse += blockSize;
    }
    TexturePool_PushFree(&pool->levels[level], address);
    pool->bytesInUse -= blockSize;
}

// 0x82333388
TexturePool* TexturePools_Get(bool second)
{
    if (!g_mainTexturePool)
        TexturePools_Create(kDefaultPoolSize, 1);
    return second ? g_secondTexturePool : g_mainTexturePool;
}

// 0x823333F0. A size or count of 0 only frees the pools. Big pools ask for large pages, as the Xbox did.
void TexturePools_Create(uint32_t size, uint32_t blockCount)
{
    ScopedRecursiveLock lock(&g_texturePoolLock);
    DestroyPool(g_mainTexturePool);
    DestroyPool(g_secondTexturePool);
    if (!size || !blockCount)
        return;

    const int32_t largestLevel = TexturePool_LowestSetBit(size >> 12);
    const uint32_t total = BlockSize(static_cast<uint32_t>(largestLevel)) * blockCount;
    uint32_t protect = kProtectReadWrite;
    if (!(total & 0xFFFFFF))
        protect |= kProtect16MbPages;
    else if (!(total & 0xFFFF))
        protect |= kProtect64KbPages;

    g_mainTexturePool = NewPool(static_cast<uint32_t>(largestLevel) + 1, blockCount, protect);
    g_secondTexturePool = NewPool(static_cast<uint32_t>(TexturePool_LowestSetBit(kSecondPoolBlocks)) + 1, 1,
                             kProtectReadWrite);
    g_texturePoolSize = size;
    g_texturePoolBlockCount = blockCount;
}

// 0x823335D0. With trySecondPool set, blocks up to 4 MB try the second pool first.
void* TexturePools_Alloc(uint32_t size, bool trySecondPool)
{
    ScopedRecursiveLock lock(&g_texturePoolLock);
    void* block = nullptr;
    if (trySecondPool && size <= kSecondPoolLimit)
        block = TexturePool_Alloc(TexturePools_Get(true), size);
    if (!block)
        block = TexturePool_Alloc(TexturePools_Get(false), size);
    return block;
}

// 0x82333668. Anything outside the main pool goes back to the second.
void TexturePools_Free(void* block)
{
    ScopedRecursiveLock lock(&g_texturePoolLock);
    TexturePool* pool = TexturePools_Get(!InPool(TexturePools_Get(false), block));
    ++pool->freeCalls;
    TexturePool_Free(pool, block);
}
