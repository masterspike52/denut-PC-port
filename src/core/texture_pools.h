#pragma once

#include <cstdint>

#include "core/recursive_lock.h"

// Two buddy allocators over physical memory for small textures: blocks of 4 KB << level.
// Level n's bitmap marks the blocks of that size that are handed out or split.

// The first bytes of a free block, on its level's list in address order.
struct TexturePoolBlock
{
    TexturePoolBlock* previous;
    TexturePoolBlock* next;
};

// 12 bytes on the Xbox.
struct TexturePoolLevel
{
    uint32_t freeCount;
    TexturePoolBlock* free;
    uint8_t* bitmap;
};

// 32 bytes on the Xbox.
struct TexturePool
{
    uint32_t levelCount; // the largest block is 4 KB << (levelCount - 1)
    uint32_t size;
    uint32_t protect;
    uint8_t* base;
    uint32_t bytesInUse;
    uint32_t freeCalls;
    uint32_t allocCalls;
    TexturePoolLevel* levels;
};

extern TexturePool* g_mainTexturePool;   // the main pool, sized by TexturePools_Create
extern TexturePool* g_secondTexturePool; // a second, 4 MB pool, which TexturePools_Alloc tries first when unk is set
extern uint32_t g_texturePoolSize;       // TexturePools_Create's size
extern uint32_t g_texturePoolBlockCount; // TexturePools_Create's block count
extern RecursiveLock g_texturePoolLock;  // guards the pools; Memory_Init resets it

int32_t TexturePool_LowestSetBit(uint32_t value); // 0x829FBCB0, -1 for 0
TexturePool* TexturePool_ctor(TexturePool* pool, uint32_t levelCount, uint32_t blockCount,
                              uint32_t protect);                    // 0x823330E8
void TexturePool_PushFree(TexturePoolLevel* level, void* block);   // 0x82333038
void* TexturePool_Alloc(TexturePool* pool, uint32_t size);         // 0x8225B118
void TexturePool_Free(TexturePool* pool, void* block);             // 0x82333240

TexturePool* TexturePools_Get(bool second);                 // 0x82333388, makes the pools on first use
void TexturePools_Create(uint32_t size, uint32_t blockCount); // 0x823333F0, frees the old pools first
void* TexturePools_Alloc(uint32_t size, bool trySecondPool); // 0x823335D0
void TexturePools_Free(void* block);                         // 0x82333668
