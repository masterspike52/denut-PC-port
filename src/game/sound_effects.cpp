#include "game/sound_effects.h"

#include "core/io/file_requests.h"
#include "core/sort.h"
#include "game/named_assets.h"
#include "game/ui.h"
#include "game/worlds.h"

SoundEffectPriority g_soundEffectPriorities[kSoundEffectCount] = { // 0x82D99180
    {0x00, 0, 0}, {0x01, 0, 0}, {0x02, 0, 0}, {0x03, 0, 0}, {0x04, 0, 0}, {0x05, 0, 0}, {0x06, 0, 1},
    {0x07, 0, 0}, {0x08, 0, 2}, {0x09, 0, 0}, {0x0A, 0, 0}, {0x0B, 0, 0}, {0x0C, 0, 0}, {0x0D, 0, 2},
    {0x0E, 0, 0}, {0x0F, 0, 0}, {0x10, 0, 0}, {0x11, 0, 0}, {0x12, 0, 0}, {0x13, 0, 0}, {0x14, 0, 0},
    {0x15, 0, 0}, {0x16, 0, 0}, {0x17, 0, 0}, {0x18, 0, 0}, {0x19, 0, 0}, {0x1A, 0, 0}, {0x1B, 0, 0},
    {0x1C, 0, 0}, {0x1D, 0, 0}, {0x1E, 0, 0}, {0x1F, 0, 0}, {0x20, 0, 0}, {0x21, 0, 0}, {0x22, 0, 0},
    {0x23, 0, 0}, {0x24, 0, 0}, {0x25, 0, 0}, {0x26, 0, 0}, {0x27, 0, 0}, {0x28, 0, 0}, {0x29, 0, 2},
    {0x2A, 0, 0}, {0x2B, 0, 0}, {0x2C, 0, 0}, {0x2D, 0, 0}, {0x2E, 0, 0}, {0x2F, 0, 2}, {0x30, 0, 0},
    {0x31, 0, 0}, {0x32, 0, 0}, {0x33, 0, 0},
};
uint32_t g_ingameCues[kSoundEffectCount]; // 0x82E1025C
DemoBuildSettings g_demoBuildSettings;    // 0x82E0B3B8

// 0x82393798. Higher priorities first.
int32_t SoundEffects_CompareByPriority(const void* a, const void* b)
{
    return static_cast<const SoundEffectPriority*>(b)->priority - static_cast<const SoundEffectPriority*>(a)->priority;
}

// 0x823913B8. Sorts the priority table, loads the in-game sound cues and, for demo builds, resets g_demoBuildSettings.
// The order of types with the same priority matters: a level's elements are made in it.
void SoundEffects_Init()
{
    Sort_Elements(g_soundEffectPriorities, kSoundEffectCount, sizeof(SoundEffectPriority), SoundEffects_CompareByPriority);
    g_environmentConstants.lightBoxes = 0;
    g_environmentConstants.otherWaterFogColor = Vec4{1.0f, 0.0f, 0.0f, 1.0f};
    FrontendUi_Init();

    AssetId id = 0;
    NamedAssets_Find("ingamesfx", &id);
    if (id)
    {
        if (void* data = Asset_Get(&id, 1))
        {
            LoadSoundTable(data, g_ingameCues);
            Asset_Release(data);
        }
    }

    if (g_demoFlag[0])
    {
        DemoBuildSettings& demo = g_demoBuildSettings;
        demo.unk24 = 0.0f;
        demo.unk18 = 0.0f;
        demo.unk14 = 0.0f;
        demo.unk20 = 0.0f;
        demo.unk1C4 = 2.0f;
        demo.unk1C = 45.0f;
        demo.unk04 = 0;
        demo.unk08 = 0;
        demo.unk0C = 0;
        demo.unk10 = 0;
        demo.unk00 = 0;
    }
}
