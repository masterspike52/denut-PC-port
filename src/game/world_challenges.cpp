#include "game/world_challenges.h"

#include "core/memory.h"
#include "core/string_util.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "game/achievements.h"
#include "game/frontend.h"
#include "game/game_state.h"
#include "game/level_elements.h"
#include "game/localization.h"
#include "game/named_assets.h"
#include "game/world_info.h"
#include "game/worlds.h"

namespace
{
// One record of a world's "acts_" asset, chained by size; type 0 ends them.
struct ActsRecord
{
    int32_t type;  // 1 starts an act, 2 is a challenge, 3 a type 3 entry
    int32_t size;  // 0x04
    uint32_t id;   // 0x08, the act's id, or the asset of a challenge or type 3 entry
    uint32_t id2;  // 0x0C, the asset id's second word
};

constexpr int32_t kActsAct = 1;
constexpr int32_t kActsChallenge = 2;
constexpr int32_t kActsExtra = 3;
constexpr int32_t kChallengeRecord = 1;
constexpr int32_t kDlcWorld = 8;

// What ChallengeId_Order returns for ids 0 to 200.
constexpr uint8_t kChallengeOrder[201] = {
    127, 129, 130, 132, 134, 136, 138, 14,  141, 143, 145, 147, 149, 150, 152, 154, 156, 158, 16,  161,
    163, 165, 167, 169, 170, 172, 174, 176, 178, 18,  10,  101, 103, 105, 107, 109, 110, 112, 114, 116,
    118, 12,  121, 123, 125, 54,  27,  29,  30,  32,  34,  36,  38,  4,   41,  43,  45,  47,  49,  50,
    52,  181, 183, 185, 187, 189, 190, 192, 194, 195, 197, 199, 20,  21,  23,  25,  128, 13,  131, 133,
    135, 137, 139, 140, 142, 144, 146, 148, 15,  151, 153, 155, 157, 159, 160, 162, 164, 166, 168, 17,
    171, 173, 175, 177, 179, 180, 100, 102, 104, 106, 108, 11,  111, 113, 115, 117, 119, 120, 122, 124,
    126, 55,  28,  3,   31,  33,  35,  37,  39,  40,  42,  44,  46,  48,  51,  5,   53,  182, 184, 186,
    188, 19,  191, 193, 201, 196, 198, 2,   200, 22,  24,  26,  1,   6,   7,   8,   9,   56,  57,  58,
    59,  60,  61,  62,  63,  64,  65,  66,  67,  68,  69,  70,  71,  72,  73,  74,  75,  76,  77,  78,
    79,  80,  81,  82,  83,  84,  85,  86,  87,  88,  89,  90,  91,  92,  93,  94,  95,  96,  97,  98,
    99,
};

// The inlined walk to an asset's first type 1 record; null without one.
const ChallengeGameRecord* ChallengeRecord(const void* asset)
{
    auto record = static_cast<const ChallengeGameRecord*>(asset);
    while (record && record->type && record->type != kChallengeRecord)
        record = reinterpret_cast<const ChallengeGameRecord*>(reinterpret_cast<const uint8_t*>(record) +
                                                                   record->size);
    return record && record->type == kChallengeRecord ? record : nullptr;
}

// The game flag's index plus 1, 0 when the name isn't one.
int32_t FindFlag(const char* name)
{
    const int32_t index = WorldChallenges_FindSortedName(static_cast<int32_t>(g_gameStateDefinition.flagCount) - 1,
                                                         g_gameStateDefinition.flagNames + 1, name);
    return index == -1 ? 0 : index + 1;
}

void ReleaseReader(LocTextReader& reader)
{
    if (reader.data)
    {
        Asset_Release(reader.data);
        reader.data = nullptr;
    }
}
} // namespace

// 0x824B3838. Where the challenge id sorts; ids past 200 give 0.
int32_t ChallengeId_Order(uint32_t id)
{
    return id > 200 ? 0 : kChallengeOrder[id];
}

// 0x823E9320. The flag named at the type 1 record's 0x158; the Xbox reads through null without that record.
int32_t WorldChallenges_FindNotesFlag(const ChallengeGameRecord* records)
{
    return FindFlag(ChallengeRecord(records)->notesFlagName);
}

// 0x823E93A0. Likewise for the name at 0x198.
int32_t WorldChallenges_FindJiggyFlag(const ChallengeGameRecord* records)
{
    return FindFlag(ChallengeRecord(records)->jiggyFlagName);
}

// 0x823E9420. Likewise for the name at 0x1D8.
int32_t WorldChallenges_FindTrophyFlag(const ChallengeGameRecord* records)
{
    return FindFlag(ChallengeRecord(records)->trophyFlagName);
}

// 0x823E94A0. Likewise for the name at 0xD8.
int32_t WorldChallenges_FindSkipIntroFlag(const ChallengeGameRecord* records)
{
    return FindFlag(ChallengeRecord(records)->skipIntroFlagName);
}

// 0x823E9520. Likewise for the name at 0x118.
int32_t WorldChallenges_FindVehicleDialogFlag(const ChallengeGameRecord* records)
{
    return FindFlag(ChallengeRecord(records)->vehicleDialogFlagName);
}

// 0x824A18C8. Reads the world's "acts_" asset into its acts, challenges and type 3 entries with their names.
// Without the asset only Showdown Town and Spiral Mountain get a name; the others keep whatever was there.
WorldChallenges* WorldChallenges_Create(int32_t index)
{
    bool named = false;
    bool hasActs = false;
    char name[64];
    String_Printf(name, sizeof(name), "acts_%s", g_worldInfo[index].name);
    AssetId actsId;
    if (NamedAssets_Find(name, &actsId))
        hasActs = actsId != 0;

    AssetId textId;
    AssetId dlcTextId;
    NamedAssets_Find("challenge_loctext", &textId);
    NamedAssets_Find("dlc_challenge_loctext", &dlcTextId);
    LocTextReader text;
    LocTextReader dlcText;
    LocTextReader_Open(&text, &textId, "challenge");
    LocTextReader_Open(&dlcText, &dlcTextId, "challenge");
    LocTextReader* const reader = index == kDlcWorld ? &dlcText : &text;

    WorldChallenges* world;
    if (hasActs)
    {
        const auto first = static_cast<const ActsRecord*>(Asset_Get(&actsId, 0));
        int32_t acts = 0;
        int32_t challenges = 0;
        int32_t extras = 0;
        for (const ActsRecord* r = first; r->type;
             r = reinterpret_cast<const ActsRecord*>(reinterpret_cast<const uint8_t*>(r) + r->size))
        {
            acts += r->type == kActsAct;
            challenges += r->type == kActsChallenge;
            extras += r->type == kActsExtra;
        }

        const size_t actsSize = acts * sizeof(WorldChallengesAct);
        const size_t challengesSize = challenges * sizeof(WorldChallenge);
        world = static_cast<WorldChallenges*>(Mem_Alloc(static_cast<uint32_t>(
            sizeof(WorldChallenges) + actsSize + challengesSize + extras * sizeof(WorldChallengeExtra))));
        uint8_t* const base = reinterpret_cast<uint8_t*>(world + 1);
        world->actCount = 0;
        world->challengeCount = 0;
        world->acts = reinterpret_cast<WorldChallengesAct*>(base);
        world->extraCount = 0;
        world->jiggyTotal = 0;

        // The Xbox writes into the header for a challenge or entry that comes before any act.
        WorldChallengesAct* act = world->acts - 1;
        auto challenge = reinterpret_cast<WorldChallenge*>(base + actsSize);
        auto extra = reinterpret_cast<WorldChallengeExtra*>(base + actsSize + challengesSize);
        for (const ActsRecord* r = first; r->type;
             r = reinterpret_cast<const ActsRecord*>(reinterpret_cast<const uint8_t*>(r) + r->size))
        {
            switch (r->type)
            {
            case kActsAct:
                ++world->actCount;
                ++act;
                act->actId = r->id;
                act->challenges = challenge;
                act->extras = extra;
                act->extraCount = 0;
                act->challengeCount = 0;
                act->jiggyTotal = 0;
                break;

            case kActsChallenge:
            {
                challenge->challengeAsset = r->id;
                challenge->levelAsset = r->id2;
                const auto asset = static_cast<const ChallengeGameRecord*>(Asset_Get(&challenge->challengeAsset, 1));
                const ChallengeGameRecord* const record = ChallengeRecord(asset);
                LocTextReader_Get(reader, record->nameKey, challenge->name, 80, 1);
                if (index == kDlcWorld)
                {
                    char16_t append[256] = {};
                    LocTextReader_Get(&dlcText, record->usesPlayersVehicle ? "append_playerschoice" : "append_logschoice",
                                      append, 256, 1);
                    WString_AppendS(challenge->name, 80, append);
                }
                if (!named)
                {
                    LocTextReader_Get(reader, record->worldNameKey, world->worldName, 80, 1);
                    named = true;
                }

                challenge->actId = act->actId;
                challenge->leaderboardOrder = ChallengeId_Order(static_cast<uint32_t>(record->challengeId));
                challenge->scoreKind = record->rankMode;
                challenge->lowerIsBetter = record->lowerIsBetter;
                challenge->noteFlag = WorldChallenges_FindNotesFlag(asset);
                challenge->jiggyFlag = WorldChallenges_FindJiggyFlag(asset);
                challenge->trophyFlag = WorldChallenges_FindTrophyFlag(asset);
                challenge->bestCounter = WorldChallenges_FindGameCounter(record->bestResultCounterName);
                challenge->jiggyCount = record->jiggyCount;
                world->jiggyTotal += challenge->jiggyCount;
                if (asset)
                    Asset_Release(const_cast<ChallengeGameRecord*>(asset));
                ++act->challengeCount;
                act->jiggyTotal += challenge->jiggyCount;
                ++challenge;
                ++world->challengeCount;
                break;
            }

            case kActsExtra:
            {
                extra->challengeAsset = r->id;
                extra->levelAsset = r->id2;
                const auto asset = static_cast<const ChallengeGameRecord*>(Asset_Get(&extra->challengeAsset, 1));
                const ChallengeGameRecord* const record = ChallengeRecord(asset);
                LocTextReader_Get(reader, record->nameKey, extra->name, 80, 1);
                extra->actId = act->actId;
                extra->wonFlag = WorldChallenges_FindJiggyFlag(asset);
                extra->scoreKind = record->rankMode;
                extra->jinjoCounter = WorldChallenges_FindGameCounter(record->winCounterName);
                if (asset)
                    Asset_Release(const_cast<ChallengeGameRecord*>(asset));
                ++extra;
                ++act->extraCount;
                ++world->extraCount;
                break;
            }
            }
        }
        Asset_Release(const_cast<ActsRecord*>(first));
        if (!named)
            world->worldName[0] = u'\0';
    }
    else
    {
        world = static_cast<WorldChallenges*>(Mem_Alloc(sizeof(WorldChallenges)));
        world->actCount = 0;
        world->challengeCount = 0;
        world->extraCount = 0;
        if (index == 1)
            LocTextReader_Get(&text, "worldshowdowntown", world->worldName, 80, 1);
        else if (index == 7)
            LocTextReader_Get(&text, "worldspiralmountain", world->worldName, 80, 1);
    }

    ReleaseReader(text);
    ReleaseReader(dlcText);
    return world;
}

// 0x824A2338. The world, act and challenge whose asset is id; any of the outs may be null.
bool WorldChallenges_FindChallenge(const AssetId* id, int32_t* world, int32_t* act, int32_t* challenge)
{
    for (int32_t w = 0; w < 9; ++w)
    {
        const WorldChallenges* const challenges = g_worldChallenges[w];
        if (!challenges || !challenges->actCount)
            continue;
        for (int32_t a = 0; a < challenges->actCount; ++a)
        {
            const WorldChallengesAct& entry = challenges->acts[a];
            for (int32_t c = 0; c < entry.challengeCount; ++c)
            {
                if (!Movie_SameAsset(&entry.challenges[c].challengeAsset, id))
                    continue;
                if (world)
                    *world = w;
                if (act)
                    *act = a;
                if (challenge)
                    *challenge = c;
                return true;
            }
        }
    }
    return false;
}
