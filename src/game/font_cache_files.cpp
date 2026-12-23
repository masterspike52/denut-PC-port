#include "game/font_cache_files.h"

#include <map>

#include "core/memory.h"
#include "libraries/font_cache.h"

uint32_t g_fontSectorSize = 2048; // 0x82D9E498
uint32_t g_fontReadStart;         // 0x82DE67F8

namespace
{
struct BlockPool // blocks are taken in order and never given back
{
    uint8_t* begin;
    uint8_t* next;
    uint8_t* end;
};
BlockPool s_smallPool; // 0x82E187E0, 0x82E187E4 and 0x82E187F0
BlockPool s_largePool; // 0x82E187E8, 0x82E187EC and 0x82E187F4
bool s_hasPools;       // 0x82E187DC

// 0x82E1B928. The open files, by FontCacheFile's path pointer.
std::map<const char*, void*> s_files;

struct WarmUpRead
{
    platform::FileOp op; // first, so the callback can find the rest
    bool done;           // the OVERLAPPED's hEvent on the Xbox
};

// 0x822F3090
void FontCacheFiles_OnReadComplete(uint32_t, uint32_t, platform::FileOp* op)
{
    reinterpret_cast<WarmUpRead*>(op)->done = true;
}

void* Take(BlockPool& pool, uint32_t size)
{
    if (pool.next >= pool.end)
        return nullptr;
    void* const block = pool.next;
    pool.next += size;
    return block;
}

bool Owns(const BlockPool& pool, const void* block)
{
    return block >= pool.begin && block < pool.end;
}

BlockPool MakePool(uint32_t bytes)
{
    auto* const begin = static_cast<uint8_t*>(Mem_Alloc(bytes));
    return {begin, begin, begin + bytes};
}
} // namespace

void FontCache_CreatePools(uint32_t blockCount)
{
    s_smallPool = MakePool(blockCount * kFontCacheSmallBlock);
    s_largePool = MakePool(blockCount * kFontCacheLargeBlock);
    s_hasPools = true;
}

// 0x822F31D8
void* FontCache_Alloc(uint32_t size)
{
    void* block = nullptr;
    if (s_hasPools && size == kFontCacheSmallBlock)
        block = Take(s_smallPool, size);
    else if (s_hasPools && size == kFontCacheLargeBlock)
        block = Take(s_largePool, size);
    return block ? block : Mem_Alloc(size);
}

// 0x822F3270
void FontCache_Free(void* block)
{
    if (s_hasPools && (Owns(s_smallPool, block) || Owns(s_largePool, block)))
        return;
    Mem_Free(block);
}

// 0x822F30A0. Reads the end of each file once it's open and throws the data away.
void FontCacheFiles_Load()
{
    constexpr uint32_t kReadSize = 2048;
    s_files.clear();
    uint8_t index = 0;
    while (const FontCacheFile* const font = FontCache_util_82BEB3C0(index))
    {
        if (void* const file = platform::FileOpen(font->path, platform::FileMode::Read))
        {
            const uint32_t size = platform::FileSize(file);
            void* const buffer = FontCache_Alloc(kReadSize);
            WarmUpRead read{};
            if (platform::FileReadAlertable(file, buffer, kReadSize, (size - 1) & ~(kReadSize - 1), &read.op,
                                            FontCacheFiles_OnReadComplete))
            {
                while (!read.done)
                    platform::SleepAlertable(1000);
            }
            FontCache_Free(buffer);
            s_files.insert({font->path, file});
        }
        ++index;
    }
}

void FontCacheFiles_Close()
{
    for (const auto& [path, file] : s_files)
        platform::FileClose(file);
    s_files.clear();
}

// 0x822F32C0
bool FontCache_ReadResourceAsync(const char* path, void* buffer, int32_t, uint32_t offset,
                                 platform::FileReadDone done)
{
    constexpr uint32_t kReadSize = 0x20000;
    const uint32_t size =
        g_fontSectorSize > kReadSize ? g_fontSectorSize : kReadSize / g_fontSectorSize * g_fontSectorSize;
    const auto found = s_files.find(path);
    void* const file = found != s_files.end() ? found->second : nullptr;

    auto* const op = static_cast<platform::FileOp*>(FontCache_Alloc(sizeof(platform::FileOp)));
    const uint32_t start = offset / g_fontSectorSize * g_fontSectorSize;
    g_fontReadStart = start;
    return platform::FileReadAlertable(file, buffer, size, start, op, done);
}
