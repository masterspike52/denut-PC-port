#pragma once

#include <cstdint>

#include "core/io/file_streamer.h"

// One entry of the sound effect priority table, 8 bytes on the Xbox.
struct SoundEffectPriority
{
    uint16_t elementType; // 0x00, the sound effect; World_RunElementLists runs level element types in this order
    uint16_t unk02;
    int32_t priority; // 0x04, its priority; SoundEffects_Init sorts the highest first
};

constexpr int kSoundEffectCount = 52;
extern SoundEffectPriority g_soundEffectPriorities[kSoundEffectCount];
extern uint32_t g_ingameCues[kSoundEffectCount]; // the in-game sound cues, from the "ingamesfx" asset

// What SoundEffects_Init sets for demo builds.
struct DemoBuildSettings // 0x82E0B3B8
{
    int32_t unk00;
    int32_t unk04;
    int32_t unk08;
    int32_t unk0C;
    int32_t unk10;
    float unk14;
    float unk18;
    float unk1C; // 45 for demo builds
    float unk20;
    float unk24;
    uint8_t unk28[0x19C];
    float unk1C4; // 0x1C4, 2 for demo builds
};
extern DemoBuildSettings g_demoBuildSettings;

// Inlined by both sound setups: the asset's (index, cue) pairs written into the table.
inline void LoadSoundTable(void* data, uint32_t* table)
{
    const uint32_t count = Asset_GetSize(data) / 8;
    const auto* pairs = static_cast<const uint32_t*>(data);
    for (uint32_t i = 0; i < count; ++i)
        table[pairs[i * 2]] = pairs[i * 2 + 1];
}

int32_t SoundEffects_CompareByPriority(const void* a, const void* b); // 0x82393798
void SoundEffects_Init();                                             // 0x823913B8
