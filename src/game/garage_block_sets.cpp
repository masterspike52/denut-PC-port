#include "game/garage_block_sets.h"

#include <bit>
#include <cstring>

#include "core/array.h"
#include "core/memory.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/string_util.h"
#include "game/achievements.h"
#include "game/challenges.h"
#include "game/engine.h"
#include "game/game_state.h"
#include "game/graphics_quality.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/loading_screen.h"
#include "game/objects.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/vehicle_spawn.h"

int32_t g_garageBlockSetsLoaded; // 0x82E19E38
int32_t g_garageCount;           // 0x82E19E3C
void* g_garageClassGroupings;    // 0x82E19E40
void* g_garageSub1Groupings;     // 0x82E19E44
void* g_garageSub2Groupings;     // 0x82E19E48
InlineArray g_garageBlocks;      // 0x82E19E4C
InlineArray g_garageClassGroups; // 0x82E19E60
InlineArray g_garageSub1Groups;  // 0x82E19E74
InlineArray g_garageSub2Groups;  // 0x82E19E88
InlineArray g_garageClassBlocks; // 0x82E19E9C
InlineArray g_garageSub1Blocks;  // 0x82E19EB0

namespace
{
constexpr uint32_t kFlagAllBlockSets = 1696;  // unlocks nothing new and counts as always unlocked
constexpr uint32_t kFlagSetsOwnFlags = 1616;  // its blocks also set their own flags
constexpr uint32_t kBlockSetFlagFirst = 1462;  // set 0 flags 1462-1531 count towards achievement 18
constexpr uint32_t kBlockSetFlagCount = 70;
constexpr uint32_t kBlockSetFlagLast = 1663; // with g_isOnline, flags up to this one also check set 1
constexpr uint32_t kSet1FlagOffset = 1397;   // a set 0 flag's set 1 counterpart is this much lower
constexpr uint32_t kAchievementTwoBlockSets = 18;
constexpr uint32_t kAchievementBlockSetRange = 24; // for flags 0x679-0x67F
constexpr uint32_t kDefaultBlockColour = 0xC0C0C0FF;
constexpr uint32_t kClassGroupingSize = 0xCC;
constexpr uint32_t kPaintColourSize = 0x28;

// The 1-based index of the named flag, or 0.
uint32_t FlagIndex(const char* name)
{
    const int32_t index = WorldChallenges_FindSortedName(static_cast<int32_t>(g_gameStateDefinition.flagCount) - 1,
                                                         g_gameStateDefinition.flagNames + 1, name);
    return index == -1 ? 0 : static_cast<uint32_t>(index) + 1;
}

bool TestBit(const ProfileVolatileData* bits, uint32_t bit)
{
    return (bits->data[bit >> 3] & (1u << (bit & 7))) != 0;
}

// The {count, block asset id} pairs of a block list.
struct BlockListPair
{
    int32_t count;
    AssetId block;
};

// The index of the grouping named name in a GarageClassGrouping asset, or -1.
int32_t GroupingIndex(void* table, const char* name)
{
    const auto* grouping = static_cast<const GarageClassGrouping*>(table);
    const auto count = static_cast<int32_t>(Asset_GetSize(table) / kClassGroupingSize);
    for (int32_t i = 0; i < count; ++i, ++grouping)
    {
        if (String_CompareNoCase(name, grouping->name) == 0)
            return i;
    }
    return -1;
}

// Counts a block into the list's entry for the grouping, adding the entry when it's new.
void AddToGroup(InlineArray* groups, int32_t index, bool unlocked)
{
    for (auto* group = InlineArray_Begin<GarageBlockGroup>(*groups);
         group < InlineArray_End<GarageBlockGroup>(*groups); ++group)
    {
        if (group->grouping == index)
        {
            if (!unlocked)
                ++group->lockedCount;
            return;
        }
    }
    auto* const added = static_cast<GarageBlockGroup*>(InlineArray_Push(groups));
    added->grouping = index;
    added->lockedCount = unlocked ? 0 : 1;
}

void ClearInline(InlineArray* array)
{
    array->end = array->data;
    array->count = 0;
}

GarageBlock& Block(int32_t index)
{
    return InlineArray_Begin<GarageBlock>(g_garageBlocks)[index];
}
} // namespace

// 0x824FA8F8. Loads the class's groupings and lists its blocks in g_garageClassBlocks and their groupings in
// g_garageSub1Groups.
const GarageClassGrouping* GaragePartsDisplay_shared(int32_t index)
{
    const auto* const grouping = static_cast<const GarageClassGrouping*>(g_garageClassGroupings) +
                                 InlineArray_Begin<GarageBlockGroup>(g_garageClassGroups)[index].grouping;
    if (g_garageSub1Groupings)
    {
        Asset_Release(g_garageSub1Groupings);
        g_garageSub1Groupings = nullptr;
    }
    g_garageSub1Groupings = Asset_Get(&grouping->subGroupings, 1);
    ClearInline(&g_garageSub1Groups);
    ClearInline(&g_garageClassBlocks);
    int32_t blockIndex = 0;
    for (const GarageBlock* entry = InlineArray_Begin<GarageBlock>(g_garageBlocks);
         entry < InlineArray_End<GarageBlock>(g_garageBlocks); ++entry, ++blockIndex)
    {
        if (String_CompareNoCase(entry->asset->className, grouping->name) != 0)
            continue;
        const int32_t group = GroupingIndex(g_garageSub1Groupings, entry->asset->sub1Name);
        AddToGroup(&g_garageSub1Groups, group, GarageBlockSets_IsFlagUnlocked(FlagIndex(entry->asset->unlockFlagName)));
        *static_cast<int32_t*>(InlineArray_Push(&g_garageClassBlocks)) = blockIndex;
    }
    return grouping;
}

// 0x824FAAC8. Loads the g_garageSub1Groups grouping's own groupings and lists its blocks in g_garageSub1Blocks and
// their groupings in g_garageSub2Groups.
const GarageClassGrouping* GaragePartsDisplay_util_helper_824FAAC8(int32_t index)
{
    const auto* const grouping = static_cast<const GarageClassGrouping*>(g_garageSub1Groupings) +
                                 InlineArray_Begin<GarageBlockGroup>(g_garageSub1Groups)[index].grouping;
    if (g_garageSub2Groupings)
    {
        Asset_Release(g_garageSub2Groupings);
        g_garageSub2Groupings = nullptr;
    }
    ClearInline(&g_garageSub2Groups);
    ClearInline(&g_garageSub1Blocks);
    g_garageSub2Groupings = Asset_Get(&grouping->subGroupings, 1);
    for (const int32_t* block = InlineArray_Begin<int32_t>(g_garageClassBlocks);
         block < InlineArray_End<int32_t>(g_garageClassBlocks); ++block)
    {
        const GarageBlockAsset* const asset = Block(*block).asset;
        if (String_CompareNoCase(asset->sub1Name, grouping->name) != 0)
            continue;
        if (g_garageSub2Groupings)
        {
            const int32_t group = GroupingIndex(g_garageSub2Groupings, asset->sub2Name);
            AddToGroup(&g_garageSub2Groups, group, GarageBlockSets_IsFlagUnlocked(FlagIndex(asset->unlockFlagName)));
        }
        *static_cast<int32_t*>(InlineArray_Push(&g_garageSub1Blocks)) = *block;
    }
    return grouping;
}

// 0x824FB1E8. Gives the player the picked block's flag once, counting it off the groupings' locked blocks.
void GaragePartsDisplay_util_helper_824FB1E8(Profile* player, int32_t classIndex, int32_t sub1, int32_t sub2)
{
    const uint8_t* block = nullptr;
    if (sub2 != -1)
        block = g_garageSub1Blocks.data + g_garageSub1Blocks.elementSize * sub2;
    else if (sub1 != -1)
        block = g_garageSub1Blocks.data;
    // The Xbox reads through a null block when both are -1.
    if (!block)
        return;
    const uint32_t flag = FlagIndex(Block(*reinterpret_cast<const int32_t*>(block)).asset->unlockFlagName);
    if (flag)
    {
        if (TestBit(player->flags, flag))
            return;
        Player_SetFlag(player, 0, flag, true);
    }
    if (classIndex != -1)
        --InlineArray_Begin<GarageBlockGroup>(g_garageClassGroups)[classIndex].lockedCount;
    if (sub1 != -1)
        --InlineArray_Begin<GarageBlockGroup>(g_garageSub1Groups)[sub1].lockedCount;
    if (sub2 != -1)
        --InlineArray_Begin<GarageBlockGroup>(g_garageSub2Groups)[sub2].lockedCount;
}

// 0x824FB040. The player's count of the blocks in the class and, when given, the groupings.
int32_t GaragePartsDisplay_ListEntries_c_vf10_helper(Profile* player, const char* className, const char* sub1,
                                                     const char* sub2)
{
    int32_t count = 0;
    const uint32_t slot = Player_SlotFromController(player);
    for (const GarageBlock* entry = InlineArray_Begin<GarageBlock>(g_garageBlocks);
         entry < InlineArray_End<GarageBlock>(g_garageBlocks); ++entry)
    {
        const GarageBlockAsset* const asset = entry->asset;
        if (std::strcmp(className, asset->className) != 0)
            continue;
        if (sub1 && std::strcmp(sub1, asset->sub1Name) != 0)
            continue;
        if (sub2 && std::strcmp(sub2, asset->sub2Name) != 0)
            continue;
        count += entry->counts[slot].remaining;
    }
    return count;
}

// 0x825545B8. Shows the component info scene for the one block; its settings only list when there's a choice.
void IngameView_ShowComponentInfoForBlock(Profile* player, ComponentInfoCallback callback, void* data,
                                          const AssetId* block, int32_t listSettings, int32_t count,
                                          int32_t setting, const ComponentInfoSetting* settings,
                                          int32_t settingCount, ComponentColourCallback colour,
                                          ComponentFrameCallback frame)
{
    Array* components = Array_Create(sizeof(ComponentInfoEntry), 1); // 100 bytes on the Xbox
    auto* const added = static_cast<ComponentInfoEntry*>(Array_Push(&components));
    added->block = *block;
    added->setting = setting;
    added->settings = settings;
    added->settingCount = settingCount;
    added->count = count;
    added->price = 0;
    added->gameFlag = 0;
    added->hint.delay = 0.0f;
    added->hint.dialogId = 0;
    added->hint.flagName[0] = 0;
    const int32_t index = GarageBlockSets_FindBlockIndex(block);
    if (index != -1)
        added->hint.dialogId = Block(index).asset->hintDialog;
    ComponentInfoParams params{};
    params.components = components;
    params.listsSettings = settingCount > 1 ? listSettings : 0;
    params.onPicked = callback;
    params.getColour = colour;
    params.onFrame = frame;
    params.callbackData = data;
    IngameView_ShowComponentInfo(g_app->layoutStack, player, &params);
}

// 0x823EA958
const void* AssetTable_FindEntry40ByName(const void* table, const char* name)
{
    const auto* entry = static_cast<const char*>(table);
    const uint32_t count = Asset_GetSize(const_cast<void*>(table)) / kPaintColourSize;
    for (uint32_t i = 0; i < count; ++i, entry += kPaintColourSize)
    {
        if (std::strcmp(name, entry) == 0)
            return entry;
    }
    return nullptr;
}

// 0x823EA9F0
const AssetId* Class82158240_util_helper(const void* entries)
{
    struct Entry
    {
        AssetId asset; // 0x00
        float weight;  // 0x04, weight
        uint8_t unk08[8];
        char flagName[0x40]; // 0x10, flag name
    };
    static_assert(sizeof(Entry) == 0x50);
    static const AssetId kNoneDrawn{}; // 0x82108278
    const auto* list = static_cast<const Entry*>(entries);
    for (int32_t i = 0; i < 4; ++i)
    {
        const uint32_t flag = FlagIndex(list[i].flagName);
        if (flag && !TestBit(g_session.players[0]->flags, flag))
            return &list[i].asset;
    }
    // Port only: the graphics options' time, once the story has shown them all.
    if (const uint32_t wanted = g_graphicsQuality.timeOfDay; wanted && list[wanted - 1].asset)
        return &list[wanted - 1].asset;
    float total = 0.0f;
    for (int32_t i = 0; i < 4; ++i)
        total += list[i].weight;
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    const float pick = (std::bit_cast<float>((g_randomSeed & 0x7FFFFFu) | 0x3F800000u) - 1.0f) * total;
    float sum = 0.0f;
    for (int32_t i = 0; i < 4; ++i)
    {
        sum += list[i].weight;
        if (pick <= sum)
            return &list[i].asset;
    }
    return &kNoneDrawn;
}

// 0x824FB180
int32_t GarageBlockSets_FindBlockIndex(const AssetId* block)
{
    int32_t index = 0;
    for (const GarageBlock* entry = InlineArray_Begin<GarageBlock>(g_garageBlocks);
         entry < InlineArray_End<GarageBlock>(g_garageBlocks); ++entry, ++index)
    {
        if (Movie_SameAsset(block, &entry->id))
            return index;
    }
    return -1;
}

// 0x824FB330. A block missing from the list has its asset loaded for its class, which stamps the asset's own id.
void UsesStr_componentinfo_contentstitle_helper(const AssetId* block, Array** entries, Profile* player)
{
    int32_t blockClass = 0;
    const int32_t index = GarageBlockSets_FindBlockIndex(block);
    if (index == -1)
    {
        auto* const asset = static_cast<GarageBlockAsset*>(Asset_Get(block, 0));
        if (!asset)
            return;
        asset->unk8C = 0;
        blockClass = asset->kind;
        asset->ownId = *block;
        Asset_Release(asset);
    }
    else
    {
        blockClass = InlineArray_Begin<GarageBlock>(g_garageBlocks)[index].asset->kind;
    }
    for (const GarageBlock* entry = InlineArray_Begin<GarageBlock>(g_garageBlocks);
         entry < InlineArray_End<GarageBlock>(g_garageBlocks); ++entry)
    {
        if (entry->asset->kind != blockClass)
            continue;
        auto* const added = static_cast<ComponentInfoEntry*>(Array_Push(entries));
        added->block = entry->id;
        const int32_t found = GarageBlockSets_FindBlockIndex(&entry->id);
        added->count = found == -1
                           ? 0
                           : InlineArray_Begin<GarageBlock>(g_garageBlocks)[found]
                                 .counts[Player_SlotFromController(player)]
                                 .total;
        added->setting = 0;
        added->settings = nullptr;
        added->settingCount = 0;
        added->price = 0;
        added->gameFlag = 0;
        added->hint.delay = 0.0f;
        added->hint.dialogId = 0;
        added->hint.flagName[0] = 0;
    }
}

// 0x824FB688
int32_t entityMindPlayer_util_helper_824FB688(const AssetId* block, Profile* player, int32_t giveBack, int32_t forCheck)
{
    const int32_t index = GarageBlockSets_FindBlockIndex(block);
    if (index == -1)
        return -1;
    const int32_t delta = giveBack ? 1 : -1;
    GarageBlockCounts& counts =
        InlineArray_Begin<GarageBlock>(g_garageBlocks)[index].counts[Player_SlotFromController(player)];
    if (forCheck)
    {
        counts.checkRemaining += delta;
        return counts.checkRemaining < 0 ? 0 : 1;
    }
    const int32_t count = counts.remaining + delta;
    if (delta < 0 && count < 0)
        return 0;
    counts.remaining = count;
    return 1;
}

// 0x82CF1538 fills it at startup: the seat blocks, which share their counts.
const AssetId kSeatBlocks[4] = {AssetId_FromName("aid_objparams_banjox_vehicleblock_seats_airtight", 0), // 0x82E28CD4
                                   AssetId_FromName("aid_objparams_banjox_vehicleblock_seats_standard", 0),
                                   AssetId_FromName("aid_objparams_banjox_vehicleblock_seats_strong", 0),
                                   AssetId_FromName("aid_objparams_banjox_vehicleblock_seats_super", 0)};

// 0x824FAF08. A seat is only had when every seat count allows it; failing that the others are put back.
bool entityMindPlayer_util_824FAF08(const AssetId* block, Profile* player, int32_t giveBack, int32_t forCheck)
{
    constexpr int32_t kSeatBlock = 3;
    bool has = true;
    auto* const params = reinterpret_cast<GarageBlockAsset*>(Asset_AllocCopy(block));
    bool seat = false;
    if (params->kind == kSeatBlock)
    {
        for (const AssetId& id : kSeatBlocks)
            seat = seat || Movie_SameAsset(block, &id);
    }
    if (!seat)
    {
        has = entityMindPlayer_util_helper_824FB688(block, player, giveBack, forCheck) == 1;
    }
    else
    {
        for (const AssetId& id : kSeatBlocks)
        {
            const int32_t result = entityMindPlayer_util_helper_824FB688(&id, player, giveBack, forCheck);
            if (Movie_SameAsset(block, &id) && result != 1)
                has = false;
        }
        if (!has)
        {
            for (const AssetId& id : kSeatBlocks)
            {
                if (!Movie_SameAsset(block, &id))
                    entityMindPlayer_util_helper_824FB688(&id, player, giveBack == 0, forCheck);
            }
        }
    }
    Mem_Free(params);
    return has;
}

// 0x824FACA0
void UsesStr_Create_New_helper_824FACA0(Profile* player, int32_t reset)
{
    const uint32_t slot = Player_SlotFromController(player);
    for (auto* entry = InlineArray_Begin<GarageBlock>(g_garageBlocks);
         entry < InlineArray_End<GarageBlock>(g_garageBlocks); ++entry)
    {
        GarageBlockCounts& counts = entry->counts[slot];
        counts.checkRemaining = reset ? counts.total : counts.remaining;
    }
}

// 0x824FB520. The ids up to 1000 load from the player's storage; the counts are reset first.
bool UsesStr_Create_New_helper(const AssetId* blueprint, Profile* player)
{
    constexpr AssetId kLastStorageId = 1000;
    bool has = true;
    void* const data = *blueprint && *blueprint <= kLastStorageId ? Storage_LoadAssetSync(blueprint, player, 0, 0, 0)
                                                                    : Asset_Get(blueprint, 1);
    if (!data)
        return true;
    const auto* const vehicle = static_cast<const VehicleBlueprint*>(data);
    UsesStr_Create_New_helper_824FACA0(player, 1);
    for (int32_t i = 0; i < vehicle->blockCount; ++i)
    {
        if (!entityMindPlayer_util_824FAF08(&vehicle->blocks[i].asset, player, 0, 1))
        {
            has = false;
            break;
        }
    }
    Asset_Release(data);
    return has;
}

// 0x824FB740. Whether any local player has the flag, or with g_isOnline its set 1 counterpart.
bool GarageBlockSets_IsFlagUnlocked(uint32_t flag)
{
    if (flag == kFlagAllBlockSets)
        return true;
    const uint32_t players = static_cast<uint32_t>(g_session.playerCount);
    for (uint32_t slot = 0; slot < players; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (flag && TestBit(player->flags, flag))
            return true;
        if (g_isOnline && static_cast<int32_t>(flag) >= static_cast<int32_t>(kBlockSetFlagFirst) &&
            static_cast<int32_t>(flag) <= static_cast<int32_t>(kBlockSetFlagLast) &&
            TestBit(player->globalFlags, flag - kSet1FlagOffset))
            return true;
    }
    return false;
}

// 0x824FA620. Adds each listed block, or counts it again if it's there; setFlags also gives each new block's flag
// to the local players.
void GarageBlockSets_AddBlocksFromAsset(const AssetId* list, int32_t setFlags)
{
    AssetId paintId = 0;
    NamedAssets_Find("paint_colours", &paintId);
    void* const paints = Asset_Get(&paintId, 0);
    void* const pairs = Asset_Get(list, 1);
    if (!pairs)
        return;
    const auto* pair = static_cast<const BlockListPair*>(pairs);
    for (int32_t i = 0; i < static_cast<int32_t>(Asset_GetSize(pairs) >> 3); ++i, ++pair)
    {
        const int32_t count = pair->count;
        GarageBlock* found = nullptr;
        for (GarageBlock* entry = InlineArray_Begin<GarageBlock>(g_garageBlocks);
             entry < InlineArray_End<GarageBlock>(g_garageBlocks); ++entry)
        {
            if (Movie_SameAsset(&entry->id, &pair->block))
            {
                found = entry;
                break;
            }
        }
        if (found)
        {
            for (GarageBlockCounts& counts : found->counts)
            {
                counts.remaining += count;
                counts.total += count;
            }
            continue;
        }

        auto* const asset = static_cast<GarageBlockAsset*>(Asset_Get(&pair->block, 0));
        if (!asset)
            continue;
        asset->unk8C = 0;
        asset->ownId = pair->block;
        auto* const entry = static_cast<GarageBlock*>(InlineArray_Push(&g_garageBlocks));
        entry->model = nullptr;
        entry->asset = asset;
        entry->id = pair->block;

        int32_t classIndex = 0;
        const auto* grouping = static_cast<const char*>(g_garageClassGroupings);
        int32_t left = static_cast<int32_t>(Asset_GetSize(g_garageClassGroupings) / kClassGroupingSize);
        if (left <= 0)
            classIndex = -1;
        else
        {
            while (String_CompareNoCase(asset->className, grouping) != 0)
            {
                ++classIndex;
                grouping += kClassGroupingSize;
                if (--left <= 0)
                {
                    classIndex = -1;
                    break;
                }
            }
        }

        const uint32_t flag = FlagIndex(entry->asset->unlockFlagName);
        if (setFlags)
        {
            for (uint32_t slot = 0; slot < static_cast<uint32_t>(g_session.playerCount); ++slot)
            {
                if (flag)
                    Player_SetFlag(Session_GetLocalPlayerInSlot(slot, false), 0, flag, true);
            }
        }
        const bool unlocked = GarageBlockSets_IsFlagUnlocked(flag);
        GarageBlockGroup* group = InlineArray_Begin<GarageBlockGroup>(g_garageClassGroups);
        while (group < InlineArray_End<GarageBlockGroup>(g_garageClassGroups) && group->grouping != classIndex)
            ++group;
        if (group < InlineArray_End<GarageBlockGroup>(g_garageClassGroups))
        {
            if (!unlocked)
                ++group->lockedCount;
        }
        else
        {
            auto* const added = static_cast<GarageBlockGroup*>(InlineArray_Push(&g_garageClassGroups));
            added->grouping = classIndex;
            added->lockedCount = unlocked ? 0 : 1;
        }

        for (GarageBlockCounts& counts : entry->counts)
        {
            counts.total = count;
            counts.remaining = count;
        }
        entry->colour = kDefaultBlockColour;
        if (asset->paintColourName[0])
        {
            if (const auto* const paint = static_cast<const uint8_t*>(AssetTable_FindEntry40ByName(paints, asset->paintColourName)))
            {
                uint32_t colour;
                std::memcpy(&colour, paint + 0x24, sizeof(colour));
                entry->colour = colour;
            }
        }
    }
    if (paints)
        Asset_Release(paints);
    Asset_Release(pairs);
}

// 0x82554288. addBlocks adds the entry's blocks to the garage; addSets counts each into sets, adding the ones
// not there yet.
void UsesStr_unlockable_blocksets_helper_82554288(Array** sets, const UnlockableBlockSet* entry, int32_t addSets,
                                                 int32_t setFlags, int32_t addBlocks)
{
    if (addBlocks)
        GarageBlockSets_AddBlocksFromAsset(&entry->blockList, setFlags);
    if (!addSets)
        return;
    void* const pairs = Asset_Get(&entry->blockList, 1);
    if (!pairs)
        return;
    const auto* pair = static_cast<const BlockListPair*>(pairs);
    for (int32_t i = 0; i < static_cast<int32_t>(Asset_GetSize(pairs) >> 3); ++i, ++pair)
    {
        const int32_t count = pair->count;
        ComponentInfoEntry* found = nullptr;
        if (!*sets)
        {
            *sets = Array_Create(sizeof(ComponentInfoEntry), 5); // 100 bytes on the Xbox
        }
        else
        {
            for (auto* set = reinterpret_cast<ComponentInfoEntry*>((*sets)->begin);
                 set < reinterpret_cast<ComponentInfoEntry*>((*sets)->end); ++set)
            {
                if (Movie_SameAsset(&pair->block, set))
                {
                    found = set;
                    break;
                }
            }
        }
        if (found)
        {
            found->count += count;
            continue;
        }
        auto* const added = static_cast<ComponentInfoEntry*>(Array_Push(sets));
        added->count = count;
        added->block = pair->block;
        added->setting = 0;
        added->settings = nullptr;
        added->settingCount = 0;
        added->price = 0;
        added->gameFlag = 0;
        added->hint.delay = 0.0f;
        added->hint.dialogId = 0;
        added->hint.flagName[0] = 0;
        const int32_t index = GarageBlockSets_FindBlockIndex(&pair->block);
        if (index != -1)
            added->hint.dialogId = InlineArray_Begin<GarageBlock>(g_garageBlocks)[index].asset->hintDialog;
    }
    Asset_Release(pairs);
}

// 0x82554410. Gives the first player the flag and its set 1 counterpart, then adds the block set it names.
// Two set 0 block set flags award achievement 18, and flags 0x679-0x67F achievement 24.
void Unlockables_UnlockBlockSet(Array** sets, uint32_t flag, int32_t addSets)
{
    AssetId id = 0;
    NamedAssets_Find("unlockable_blocksets", &id);
    if (flag != kFlagAllBlockSets)
    {
        if (flag)
            Player_SetFlag(g_session.players[0], 0, flag, true);
        Player_SetFlag(g_session.players[0], 1, flag - kSet1FlagOffset, true);
    }
    if (Profile* const player = g_session.players[0])
    {
        int32_t unlocked = 0;
        for (uint32_t bit = kBlockSetFlagFirst; bit < kBlockSetFlagFirst + kBlockSetFlagCount; ++bit)
        {
            if (TestBit(player->flags, bit))
                ++unlocked;
        }
        if (unlocked > 1)
            Player_AwardAchievement(player, kAchievementTwoBlockSets);
        if (flag >= 0x679 && flag <= 0x67F)
            Player_AwardAchievement(player, kAchievementBlockSetRange);
    }
    void* const asset = Asset_Get(&id, 1);
    if (!asset)
        return;
    const auto* entry = static_cast<const UnlockableBlockSet*>(asset);
    for (int32_t i = 0; i < static_cast<int32_t>(Asset_GetSize(asset) / sizeof(UnlockableBlockSet)); ++i, ++entry)
    {
        if (flag == FlagIndex(entry->flagName))
        {
            UsesStr_unlockable_blocksets_helper_82554288(sets, entry, addSets, flag == kFlagSetsOwnFlags,
                                                        flag != kFlagAllBlockSets);
            break;
        }
    }
    Asset_Release(asset);
}

// 0x82559C28. A blueprint that's already listed isn't added again.
void Unlockables_UnlockBlueprint(InlineArray* blueprints, uint32_t flag)
{
    AssetId id = 0;
    NamedAssets_Find("unlockable_blueprints", &id);
    if (flag)
        Player_SetFlag(g_session.players[0], 0, flag, true);
    void* const asset = Asset_Get(&id, 1);
    if (!asset)
        return;
    const auto* entry = static_cast<const UnlockableBlockSet*>(asset);
    for (int32_t i = 0; i < static_cast<int32_t>(Asset_GetSize(asset) / sizeof(UnlockableBlockSet)); ++i, ++entry)
    {
        if (flag != FlagIndex(entry->flagName))
            continue;
        bool listed = false;
        for (const AssetId* it = InlineArray_Begin<AssetId>(*blueprints);
             it < InlineArray_End<AssetId>(*blueprints) && !listed; ++it)
            listed = Movie_SameAsset(&entry->blockList, it);
        if (!listed)
            *static_cast<AssetId*>(InlineArray_Push(blueprints)) = entry->blockList;
        break;
    }
    Asset_Release(asset);
}

// 0x825546E8
void UsesStr_unlockable_blocksets_825546E8(uint32_t flag, AssetId* block, int32_t* count)
{
    AssetId id = 0;
    NamedAssets_Find("unlockable_blocksets", &id);
    void* const asset = Asset_Get(&id, 1);
    if (!asset)
        return;
    const auto* entry = static_cast<const UnlockableBlockSet*>(asset);
    for (int32_t i = 0; i < static_cast<int32_t>(Asset_GetSize(asset) / sizeof(UnlockableBlockSet)); ++i, ++entry)
    {
        if (flag != FlagIndex(entry->flagName))
            continue;
        void* const pairs = Asset_Get(&entry->blockList, 1);
        if (!pairs)
            continue;
        if (Asset_GetSize(pairs) >> 3)
        {
            const auto* const first = static_cast<const BlockListPair*>(pairs);
            if (count)
                *count = first->count;
            *block = first->block;
            Asset_Release(pairs);
            break;
        }
        Asset_Release(pairs);
    }
    Asset_Release(asset);
}

// 0x824FB5D8. Adds the blocks of every set whose flag is unlocked.
void GarageBlockSets_AddUnlockedSets(const AssetId* sets)
{
    void* const asset = Asset_Get(sets, 1);
    if (!asset)
        return;
    const auto* entry = static_cast<const UnlockableBlockSet*>(asset);
    for (int32_t i = 0; i < static_cast<int32_t>(Asset_GetSize(asset) / sizeof(UnlockableBlockSet)); ++i, ++entry)
    {
        if (GarageBlockSets_IsFlagUnlocked(FlagIndex(entry->flagName)))
            GarageBlockSets_AddBlocksFromAsset(&entry->blockList, 0);
    }
    Asset_Release(asset);
}

// 0x824FA3D8. A demo build lists the demo blocks; the full game the unlocked block sets.
void GarageBlockSets_Load()
{
    AssetId sets = 0;
    AssetId id = 0;
    NamedAssets_Find("unlockable_blocksets", &sets);
    NamedAssets_Find("class_groupings", &id);
    g_garageClassGroupings = Asset_Get(&id, 0);
    if (!g_garageClassGroupings)
        return;
    g_garageSub1Groupings = nullptr;
    g_garageSub2Groupings = nullptr;
    InlineArray_Init(&g_garageBlocks, sizeof(GarageBlock), 3, 0);
    InlineArray_Init(&g_garageClassGroups, sizeof(GarageBlockGroup), 3, 0);
    InlineArray_Init(&g_garageSub1Groups, sizeof(GarageBlockGroup), 3, 0);
    InlineArray_Init(&g_garageSub2Groups, sizeof(GarageBlockGroup), 3, 0);
    InlineArray_Init(&g_garageClassBlocks, sizeof(int32_t), 3, 0);
    InlineArray_Init(&g_garageSub1Blocks, sizeof(int32_t), 3, 0);
    g_garageBlockSetsLoaded = 1;
    if (g_demoFlag[0])
    {
        NamedAssets_Find("garage_demoblocks", &id);
        GarageBlockSets_AddBlocksFromAsset(&id, 1);
    }
    else
    {
        GarageBlockSets_AddUnlockedSets(&sets);
    }
}

// 0x824FA518. Each block's model and asset go with the lists.
void GarageBlockSets_Unload()
{
    if (g_garageBlockSetsLoaded)
    {
        InlineArray_Free(&g_garageClassGroups);
        InlineArray_Free(&g_garageSub1Groups);
        InlineArray_Free(&g_garageSub2Groups);
        InlineArray_Free(&g_garageClassBlocks);
        InlineArray_Free(&g_garageSub1Blocks);
        for (auto* block = InlineArray_Begin<GarageBlock>(g_garageBlocks);
             block < InlineArray_End<GarageBlock>(g_garageBlocks); ++block)
        {
            if (block->model)
            {
                DelayedRelease_Free(block->model);
                block->model = nullptr;
            }
            if (block->asset)
            {
                Asset_Release(block->asset);
                block->asset = nullptr;
            }
        }
        InlineArray_Free(&g_garageBlocks);
        for (void** asset : {&g_garageClassGroupings, &g_garageSub1Groupings, &g_garageSub2Groupings})
        {
            if (*asset)
            {
                Asset_Release(*asset);
                *asset = nullptr;
            }
        }
    }
    g_garageBlockSetsLoaded = 0;
}
