#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/worlds.h"

struct Array;
struct ModelInstance;

// A garage block's asset; only the fields the block set code reads.
struct GarageBlockAsset
{
    uint8_t unk00[0x88];
    AssetId ownId;  // 0x88, the asset's own id, set when the block is added
    uint32_t unk8C; // 0x8C, cleared then
    uint8_t unk90[8];
    int32_t kind; // 0x98, 3 for the seat blocks entityMindPlayer_util_824FAF08 counts together
    uint8_t unk9C[4];
    char textKey[0x40]; // 0xA0, the block's "vehicleblock_loctext" key
    char unkE0[0x40];   // 0xE0
    uint32_t hintDialog; // 0x120, what an unlocked block set entry copies to its hint
    AssetId modelAsset;  // 0x124, the model Jinjo Bingo shows for a row's prize
    uint8_t unk128[4];
    AssetId cellsAsset;         // 0x12C, the asset whose section 1 gives the block's size, or none
    char paintColourName[0x20]; // 0x130, a "paint_colours" entry's name, or empty
    char unlockFlagName[0x40];  // 0x150, the flag GarageBlockSets_AddBlocksFromAsset can set
    float mass;                 // 0x190, as in VehicleBlockParams, like the two after it
    float health;               // 0x194
    float fuel;                 // 0x198
    int32_t propertyLevels[9];  // 0x19C, each "property_" level from 1 (very low) to 5 (very high), or 0 for none
    uint8_t unk1C0[0x68];
    char className[0x40]; // 0x228, a "class_groupings" entry's name
    char sub1Name[0x40];  // 0x268, an entry's name in that entry's subGroupings asset
    char sub2Name[0x40];  // 0x2A8, and in that one's
    uint8_t unk2E8[0x3AC - 0x2E8];
    int32_t firstButton;  // 0x3AC, with secondButton, shows the previewer's assignIcon
    int32_t secondButton; // 0x3B0
};

struct GarageBlockCounts
{
    int32_t total;          // 0x00
    int32_t remaining;      // 0x04, what entityMindPlayer_util_helper_824FB688 counts without forCheck
    int32_t checkRemaining; // 0x08, and with it
};

// An entry of the block list at 0x82E19E4C, 64 bytes on the Xbox.
struct GarageBlock
{
    AssetId id;              // 0x00, the block's asset id
    GarageBlockAsset* asset; // 0x04, the loaded asset
    ModelInstance* model;    // 0x08, GarageBlockSets_Unload frees it
    float modelRadius;       // 0x0C, the model's radius in the previewer
    Vec4 modelCentre;        // 0x10, its centre there
    uint32_t colour;             // 0x20, a colour: 0xC0C0C0FF unless the asset names a paint colour
    GarageBlockCounts counts[2]; // 0x24, both pairs count up by each list's amount
    uint8_t unk3C[4];
};

// An entry of the "class_groupings" asset, and of the assets its entries name, 204 bytes.
struct GarageClassGrouping
{
    char name[0x40];      // 0x00, its name
    char textKey[0x40];   // 0x40, its g_blockText text key
    AssetId subGroupings; // 0x80, the asset of its own groupings
    LevelDialogHint hint; // 0x84, the hint moving onto it shows
};

// An entry of the list at 0x82E19E60, and of 0x82E19E74 and 0x82E19E88: a grouping and how many of its blocks are
// still locked.
struct GarageBlockGroup
{
    int32_t grouping;    // 0x00, the "class_groupings" index, or -1
    int32_t lockedCount; // 0x04
};

// An entry of the "unlockable_blocksets" asset, 0x90 bytes: the block list and the flag that unlocks it.
struct UnlockableBlockSet
{
    AssetId blockList;   // 0x00, a list of {count, block asset id} pairs
    char flagName[0x8C]; // 0x04
};

// A setting ComponentInfoDisplay lists, 36 bytes: its in-game text key and value.
struct ComponentInfoSetting
{
    char textKey[32]; // 0x00
    int32_t setting;  // 0x20
};

// An unlocked block set entry, 100 bytes on the Xbox; ComponentInfoDisplay lists these.
struct ComponentInfoEntry
{
    AssetId block;                        // 0x00, the block
    int32_t setting;                      // 0x04, its current setting
    const ComponentInfoSetting* settings; // 0x08, the settings to pick from
    int32_t settingCount;                 // 0x0C, how many
    int32_t count;                        // 0x10, the count; -1 hides it
    uint32_t price;                       // 0x14, the price in notes
    uint32_t gameFlag;                    // 0x18, the game flag
    LevelDialogHint hint;                 // 0x1C, its dialog id starts as the block asset's hintDialog
};

extern int32_t g_garageBlockSetsLoaded; // set while the block sets are loaded; GarageBlockSets_Unload clears it
extern int32_t g_garageCount;           // the garages made; the last one destroyed frees the blocks' models
extern void* g_garageClassGroupings;    // the "class_groupings" asset, GarageClassGrouping entries
extern void* g_garageSub1Groupings;     // the open class's groupings, from its subGroupings
extern void* g_garageSub2Groupings;     // and the open grouping's
extern InlineArray g_garageBlocks;      // GarageBlock entries
extern InlineArray g_garageClassGroups; // GarageBlockGroup entries
extern InlineArray g_garageSub1Groups;  // the open class's g_garageSub1Groupings groupings, as GarageBlockGroup
extern InlineArray g_garageSub2Groups;  // the parts display picks blocks through g_garageSub1Blocks while it has any
extern InlineArray g_garageClassBlocks; // the open class's g_garageBlocks indices
extern InlineArray g_garageSub1Blocks;  // entries starting with a g_garageBlocks index

void GarageBlockSets_Unload(); // 0x824FA518
void GarageBlockSets_Load();   // 0x824FA3D8
void GarageBlockSets_AddUnlockedSets(const AssetId* sets); // 0x824FB5D8

// The 40-byte entry of the asset table named name, or null.
const void* AssetTable_FindEntry40ByName(const void* table, const char* name); // 0x823EA958
// The first of four 80-byte {AssetId, float weight, .., name at 16} entries whose named flag the
// first player lacks, else a weighted random one; a zero AssetId if none is drawn.
const AssetId* Class82158240_util_helper(const void* entries); // 0x823EA9F0
int32_t GarageBlockSets_FindBlockIndex(const AssetId* block);                  // 0x824FB180, -1 if absent
struct Profile;
// Adds one (giveBack set) or takes one from the player's count of the block: -1 when absent, 0 if it would go below 0.
int32_t entityMindPlayer_util_helper_824FB688(const AssetId* block, Profile* player, int32_t giveBack,
                                              int32_t forCheck); // 0x824FB688
// 0x824FAF08. Whether the player has the block, taking it; a seat block is one of four that share their counts.
bool entityMindPlayer_util_824FAF08(const AssetId* block, Profile* player, int32_t giveBack, int32_t forCheck);
// Resets each block's checkRemaining count of the player's to total (reset set) or remaining.
void UsesStr_Create_New_helper_824FACA0(Profile* player, int32_t reset); // 0x824FACA0
// Whether the player has every block of the blueprint; true when it doesn't load.
bool UsesStr_Create_New_helper(const AssetId* blueprint, Profile* player); // 0x824FB520
bool GarageBlockSets_IsFlagUnlocked(uint32_t flag);                            // 0x824FB740
void GarageBlockSets_AddBlocksFromAsset(const AssetId* list, int32_t setFlags); // 0x824FA620
// Adds an entry for each listed block of the block's class, with the player's count of it.
void UsesStr_componentinfo_contentstitle_helper(const AssetId* block, Array** entries,
                                                Profile* player); // 0x824FB330
void UsesStr_unlockable_blocksets_helper_82554288(Array** sets, const UnlockableBlockSet* entry,
                                                 int32_t addSets, int32_t setFlags, int32_t addBlocks); // 0x82554288
void Unlockables_UnlockBlockSet(Array** sets, uint32_t flag, int32_t addSets); // 0x82554410
// Gives the first player the flag and adds the "unlockable_blueprints" asset it unlocks to the list of AssetIds.
void Unlockables_UnlockBlueprint(InlineArray* blueprints, uint32_t flag); // 0x82559C28
// The first block of the block set the flag unlocks, and its count when asked; both left alone without one.
void UsesStr_unlockable_blocksets_825546E8(uint32_t flag, AssetId* block, int32_t* count); // 0x825546E8
const GarageClassGrouping* GaragePartsDisplay_shared(int32_t index);               // 0x824FA8F8
const GarageClassGrouping* GaragePartsDisplay_util_helper_824FAAC8(int32_t index); // 0x824FAAC8
void GaragePartsDisplay_util_helper_824FB1E8(Profile* player, int32_t classIndex, int32_t sub1,
                                             int32_t sub2); // 0x824FB1E8
int32_t GaragePartsDisplay_ListEntries_c_vf10_helper(Profile* player, const char* className, const char* sub1,
                                                     const char* sub2); // 0x824FB040
