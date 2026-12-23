#pragma once

#include <cstdint>
#include <mutex>

// What a bin calls with each page it commits, and with null when its range is used up.
using HavokBlockPoolCallback = void (*)(void* page, uint32_t size);

// One bin of HavokBlockPool: blocks of one size carved from 64 KB pages, 0x78 bytes on the Xbox.
struct HavokBlockPoolBin
{
    uint32_t blockSize;     // 0x00, the block size
    uint32_t blocksPerPage; // 0x04, blocks per page
    uint32_t pageSize;      // 0x08, the page size
    uint32_t commitFlags;   // 0x0C, the Xbox's commit flags
    uint8_t* rangeStart;    // 0x10, the bin's range
    uint8_t* nextPage;      // 0x14, the next page to commit
    uint8_t* rangeEnd;      // 0x18, the range's end
    int32_t unk1C[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
    uint32_t freeBlocks = 0; // 0x40, the free blocks; an SList on the Xbox, linked by 32-bit addresses here
    std::mutex listLock;     // port-only: guards freeBlocks in place of the SList's atomics
    std::mutex mutex;        // 0x48, a critical section on the Xbox
    int32_t unk64[4] = {-1, -1, -1, -1};
};

// 0x8228A560: six bins of 4 to 128 bytes in a 9 MB range, 1280 bytes on the Xbox.
class HavokBlockPool
{
public:
    HavokBlockPool();          // 0x8228A560
    virtual ~HavokBlockPool(); // 0x8228A6B0
    static void operator delete(void* p); // the dtor's Mem_Free

    uint8_t* rangeStart = nullptr; // 0x08, the range
    uint8_t* rangeEnd = nullptr;   // 0x0C, its end
    int32_t binOfSize[129];        // 0x10, the bin for each size up to 128
    int32_t unk214 = -1;
    int32_t unk218 = 0;
    int32_t unk21C[4] = {-1, -1, -1, -1};
    HavokBlockPoolCallback pageCallback; // 0x22C, DoNothing
    HavokBlockPoolBin bins[6];           // 0x230
};

extern HavokBlockPool* g_havokBlockPool; // Level_Create builds it with the first world

void* HavokBlockPool_Refill(HavokBlockPoolBin* bin, HavokBlockPoolCallback callback); // 0x82348820
void* HavokSystem_Alloc(uint32_t size, int32_t alignment); // 0x82348420, Game_Init's Havok system malloc
void HavokSystem_Free(void* block);                       // 0x82348500
