#pragma once

#include <cstdint>

#include "platform/platform.h"

// The font cache's memory and file access (fontcache_resource_interface.cpp), which XtlFontCache calls.

extern uint32_t g_fontSectorSize; // the files' sector size
extern uint32_t g_fontReadStart;  // the last read's offset, which the read's callback uses

// The pools the small blocks come from once GameFontRenderer_Precache made them.
constexpr uint32_t kFontCacheSmallBlock = 12;
constexpr uint32_t kFontCacheLargeBlock = 52;
void FontCache_CreatePools(uint32_t blockCount); // inlined in 0x822F51F8

void* FontCache_Alloc(uint32_t size); // 0x822F31D8
void FontCache_Free(void* block);     // 0x822F3270

void FontCacheFiles_Load();  // 0x822F30A0, opens every font file
void FontCacheFiles_Close(); // inlined in 0x822F40A8
// Starts a sector-aligned read of the file; done runs in an alertable sleep and frees the FileOp.
bool FontCache_ReadResourceAsync(const char* path, void* buffer, int32_t unk, uint32_t offset,
                                 platform::FileReadDone done); // 0x822F32C0
