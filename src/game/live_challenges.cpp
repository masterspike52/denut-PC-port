#include "game/live_challenges.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <utility>

#include "core/io/file_requests.h"
#include "core/string_util.h"
#include "core/io/file_streamer.h"
#include "core/system_clock.h"
#include "game/audio_main.h"
#include "game/engine.h"
#include "game/garage_block_sets.h"
#include "game/level_elements.h"
#include "game/localization.h"
#include "game/mp_options.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/worlds.h"

// 0x824AC528, the constructor its entries get
LiveChallengeCategory g_liveChallengeCategories[6]; // 0x82E1C404
// 0x82CF05F8, the static initializer that builds all of these through 0x824AC5D8
LiveGameTypeListHeader g_liveGameTypes; // 0x82E1BED8
int32_t g_multiplayerMenuMusic = -1;    // 0x82E28818
// 0x824AC450, the constructor its entries get
LiveChallenge g_loadedLiveChallenges[100];                         // 0x82E1C6D4
std::unordered_map<uint32_t, LiveChallenge*> g_liveChallengesById; // 0x82E28270
uint32_t g_liveChallengeCount;                                     // 0x82E28254
std::vector<LiveChallenge*> g_liveChallengesWithoutDlc;            // 0x82E28258
uint32_t g_unfilledLiveCategoryCount;                              // 0x82E282B8
uint32_t g_liveChallengeIdBits;                                    // 0x82E282BC
LiveChallengeSkillGroup g_liveChallengeSkillGroups[9];             // 0x82E284A0
AssetId g_lobbyTeamZeroIcon;                                       // 0x82E28448
AssetId g_lobbyTeamOneIcon;                                        // 0x82E2844C
AssetId g_lobbyAnyTeamIcon;                                        // 0x82E28450
LocTextReader g_liveChallengesLocText;                             // 0x82E28454
LocTextReader g_dlcLiveChallengesLocText;                          // 0x82E28478
void* g_paintColours;                                              // 0x82E2849C
std::vector<std::u16string> g_liveLoadingTexts;                    // 0x82E28800

namespace
{
constexpr size_t kRecentPicks = 3;
constexpr int32_t kLiveCategory = 6;
constexpr int32_t kSpecificCategory = 3;
constexpr int32_t kSecondCategory = 2;
constexpr uint32_t kCategories = 6;
constexpr int32_t kUnusedCategory = 1;      // the game type list's records the loader passes over
constexpr int32_t kDlcSpecificCategory = 4; // a DLC record of category 3
constexpr int32_t kDlcSecondCategory = 5;   // a DLC record of category 2
constexpr int32_t kTextCapacity = 1024;
constexpr uint32_t kPaintColourWord = 0x20; // the words of a "paint_colours" entry the colours take
constexpr uint32_t kPaintColour = 0x24;

// Kinds a challenge is filed under, with the first of its two skillGroups values for each.
struct Filing
{
    uint32_t kind;
    uint32_t value;
};
constexpr Filing kFilings[4] = {{9, 4}, {5, 6}, {10, 0}, {6, 2}};

// A fixed-size text key; the Xbox takes them with strlen.
template <size_t N>
std::string Key(const char (&key)[N])
{
    return std::string(key, strnlen(key, N));
}

// The Xbox narrows with sprintf_s's "%S"; characters past Latin-1 become '?' here.
std::string Narrow(const std::u16string& text)
{
    std::string narrow;
    for (const char16_t c : text)
        narrow.push_back(c < 0x100 ? static_cast<char>(c) : '?');
    return narrow;
}

void File(int32_t value, uint32_t kind, const LiveChallenge* challenge)
{
    LiveChallengeSkillGroup& entry = g_liveChallengeSkillGroups[value];
    entry.kindsById[challenge->id].push_back(kind);
    if (!challenge->isDlc)
        entry.kindsByIdWithoutDlc[challenge->id].push_back(kind);
}

// One of the menu's list entries for a random pick: its id, its category and the challenge.
void FillEntry(MultiPlayerMenu_SpecificChallengeMenu_c_24& entry, const LiveChallenge* pick)
{
    LiveChallenge* const challenge = MultiPlayerMenu_util(pick->id);
    entry.challengeId = pick->id;
    entry.category = static_cast<uint32_t>(challenge->category);
    entry.isRandom = 1;
    entry.challenge = challenge;
}
} // namespace

// 0x824AD070. The music comes off the stack when it's on top, else it's paused where it is.
void Class82150178_shared(GameWorld* world)
{
    if (g_multiplayerMenuMusic == -1)
        return;
    WorldMusic* const block = world->music;
    if (block->musicDepth > 0 && g_multiplayerMenuMusic == block->musicStack[block->musicDepth - 1])
    {
        Common_util_823A0040(block, block->musicStack, &block->musicDepth);
        g_multiplayerMenuMusic = -1;
        return;
    }
    MusicTrack& entry = block->tracks[g_multiplayerMenuMusic];
    Audio_PauseSound(entry.sound, true);
    entry.isPaused = 1;
}

// 0x824AD1A0
LiveChallenge* MultiPlayerMenu_util(uint32_t id)
{
    return g_liveChallengesById.at(id);
}

// 0x824ACFC0. The Xbox traps on an empty list.
const char16_t* UsesStr_mpmenus_ComponentOptionsSummary_helper()
{
    std::srand(static_cast<unsigned>(SystemClock_GetInstance()->GetMicroseconds()));
    const auto count = static_cast<uint32_t>(g_liveLoadingTexts.size());
    const auto pick = static_cast<uint32_t>(std::rand());
    return g_liveLoadingTexts.at(count ? pick % count : 0).c_str();
}

// 0x824AD2D8. Each "%S" past the first character becomes "%s" for the printf, which takes up to four parts.
std::u16string MultiPlayerMenu_FormatVehicleAdvise(const LiveChallenge* challenge)
{
    constexpr int32_t kTextSize = 256;
    constexpr size_t kOutSize = 1024;
    constexpr const char* kKinds[] = {"mpmenus_GameEntryInfoVehicleAdviseLand", "mpmenus_GameEntryInfoVehicleAdviseAir",
                                      "mpmenus_GameEntryInfoVehicleAdviseWater",
                                      "mpmenus_GameEntryInfoVehicleAdviseCarrying"};
    std::vector<std::u16string> parts;
    char16_t text[kTextSize] = {};
    for (uint32_t i = 0; i < 4; ++i)
    {
        if (challenge->advisedVehicles & (1u << i))
        {
            LocTextReader_Get(&g_multiplayerText, kKinds[i], text, kTextSize, 1);
            parts.emplace_back(text);
        }
    }
    const std::string key = "mpmenus_GameEntryInfoVehicleAdvise" + std::to_string(parts.size());
    LocTextReader_Get(&g_multiplayerText, key.c_str(), text, kTextSize, 1);
    for (int32_t i = 1; i < kTextSize && text[i]; ++i)
    {
        if (text[i - 1] == u'%' && text[i] == u'S')
            text[i] = u's';
    }
    auto out = std::make_unique<char16_t[]>(kOutSize);
    out[0] = 0;
    const auto part = [&parts](size_t index) { return parts[index].c_str(); };
    switch (parts.size())
    {
    case 1:
        WString_Printf(out.get(), kOutSize, text, part(0));
        break;
    case 2:
        WString_Printf(out.get(), kOutSize, text, part(0), part(1));
        break;
    case 3:
        WString_Printf(out.get(), kOutSize, text, part(0), part(1), part(2));
        break;
    case 4:
        WString_Printf(out.get(), kOutSize, text, part(0), part(1), part(2), part(3));
        break;
    default:
        break;
    }
    return out.get();
}

// 0x824AD130
LiveChallenge* Group824AD130(int32_t category, bool first)
{
    const LiveChallengeCategory& entry = g_liveChallengeCategories[category];
    if (!entry.hasChallenges)
        return nullptr;
    const std::vector<LiveChallenge*>& list = first ? entry.challenges : entry.challengesWithoutDlc;
    return list.empty() ? nullptr : list.front();
}

// 0x824AD210
LiveChallenge* MultiplayerPrompts_util_824AD210(int32_t category, uint32_t index, bool first)
{
    if (category == kLiveCategory)
        return first ? MultiPlayerMenu_util(index) : (g_liveChallengesWithoutDlc.empty() ? nullptr : g_liveChallengesWithoutDlc.at(index));
    const LiveChallengeCategory& entry = g_liveChallengeCategories[category];
    if (!entry.hasChallenges)
        return nullptr;
    const std::vector<LiveChallenge*>& list = first ? entry.challenges : entry.challengesWithoutDlc;
    return list.empty() ? nullptr : list.at(index);
}

// 0x824AE4E0. Seeded from the clock's microseconds; the walk always follows the category's challenges and falls back
// to Group824AD130 at its end. The Xbox loops on with a null pick there.
LiveChallenge* Group824AD130_824AE4E0(uint32_t category, bool flagged, bool first)
{
    const int32_t index = category <= 1 ? kSpecificCategory : static_cast<int32_t>(category);
    const std::vector<LiveChallenge*>& list = first ? g_liveChallengeCategories[index].challenges : g_liveChallengeCategories[index].challengesWithoutDlc;
    std::srand(static_cast<unsigned>(SystemClock_GetInstance()->GetMicroseconds()));
    const size_t count = list.size();
    LiveChallenge* pick = list.at(static_cast<size_t>(std::rand() >> 2) % count);
    while (flagged && !pick->coopLevel)
    {
        const std::vector<LiveChallenge*>& walk = g_liveChallengeCategories[pick->category].challenges;
        const uint32_t next = pick->categoryIndex + 1;
        pick = next < walk.size() ? walk[next] : nullptr;
        if (!pick)
            pick = Group824AD130(index, first);
    }
    return pick;
}

// 0x824AE630. Counts a random number of challenges on from the first, wrapping round; on the first lap the recent
// picks don't count.
LiveChallenge* Group824AD130_824AE630(int32_t value, bool* teamGame, bool* vehicleType, bool all)
{
    std::srand(static_cast<unsigned>(SystemClock_GetInstance()->GetMicroseconds()));
    LiveChallengeSkillGroup& entry = g_liveChallengeSkillGroups[value];
    const std::map<uint32_t, std::vector<uint32_t>>& picks = all ? entry.kindsById : entry.kindsByIdWithoutDlc;
    if (picks.empty())
        return nullptr;
    size_t skip = static_cast<uint32_t>(std::rand()) % picks.size();
    bool firstLap = true;
    auto it = picks.begin();
    for (;; ++it)
    {
        if (it == picks.end())
        {
            it = picks.begin();
            firstLap = false;
        }
        const bool recent = std::find(entry.recentPicks.begin(), entry.recentPicks.end(), it->first) != entry.recentPicks.end();
        if (recent && firstLap)
            continue;
        if (!skip)
            break;
        --skip;
    }
    const uint32_t id = it->first;
    LiveChallenge* const challenge = MultiPlayerMenu_util(id);
    const std::vector<uint32_t>& kinds = it->second;
    const uint32_t kind = kinds.at(static_cast<uint32_t>(std::rand() >> 2) % kinds.size());
    *teamGame = !(kind & 1);
    *vehicleType = !(kind & 4);
    entry.recentPicks.push_front(id);
    if (entry.recentPicks.size() > kRecentPicks)
        entry.recentPicks.pop_back();
    return challenge;
}

// 0x8257FD90. Picks from each category's challenges while g_loadedDlcCount is above 0, else its challengesWithoutDlc.
void Common_util_8257FD90(MultiPlayerMenu_SpecificChallengeMenu_c* menu)
{
    const bool first = g_loadedDlcCount > 0;
    FillEntry(menu->raceChallenges.at(0), Group824AD130_824AE4E0(kSpecificCategory, false, first));
    FillEntry(menu->coopRaceChallenges.at(0), Group824AD130_824AE4E0(kSpecificCategory, true, first));
    FillEntry(menu->sportChallenges.at(0), Group824AD130_824AE4E0(kSecondCategory, false, first));
    FillEntry(menu->coopSportChallenges.at(0), Group824AD130_824AE4E0(kSecondCategory, true, first));
}

// 0x824AEA60
std::u16string LocText_LookupUIString(const std::string& key)
{
    char16_t text[kTextCapacity] = {};
    if (!LocTextReader_Get(&g_liveChallengesLocText, key.c_str(), text, kTextCapacity, 1))
        LocTextReader_Get(&g_dlcLiveChallengesLocText, key.c_str(), text, kTextCapacity, 1);
    return text;
}

// 0x824ACBC0. The game type list's records follow its header; a DLC record files its challenges in the category it
// stands for, rewriting the record. A missing paint colour or loadingTextKeys list traps on the Xbox.
void UsesStr_livechallenges_loctext()
{
    AssetId id;
    NamedAssets_Find("livechallenges_loctext", &id);
    LocTextReader_Open(&g_liveChallengesLocText, &id, "game");
    NamedAssets_Find("dlc_livechallenges_loctext", &id);
    LocTextReader_Open(&g_dlcLiveChallengesLocText, &id, "game");
    NamedAssets_Find(g_demoFlag[0] ? "live_demo_gametypelist" : "live_gametypelist", &id);
    AssetId paints;
    NamedAssets_Find("paint_colours", &paints);
    g_paintColours = Asset_Get(&paints, 0);
    if (void* const list = Asset_Get(&id, 0))
    {
        const uint32_t size = Asset_GetSize(list);
        std::memcpy(&g_liveGameTypes, list, sizeof(LiveGameTypeListHeader));
        auto* record = reinterpret_cast<LiveChallengeCategoryRecord*>(static_cast<uint8_t*>(list) + sizeof(LiveGameTypeListHeader));
        for (uint32_t i = (size - sizeof(LiveGameTypeListHeader)) / sizeof(LiveChallengeCategoryRecord); i; --i, ++record)
        {
            if (record->index == kUnusedCategory)
                continue;
            bool dlc = false;
            if (record->index == kDlcSpecificCategory)
            {
                record->index = kSpecificCategory;
                dlc = true;
            }
            else if (record->index == kDlcSecondCategory)
            {
                record->index = kSecondCategory;
                dlc = true;
            }
            if (!g_liveChallengeCategories[record->index].hasChallenges)
                ++g_unfilledLiveCategoryCount;
            UsesStr_livechallenges_loctext_helper(record, dlc);
        }
        Asset_Release(list);
    }
    UsesStr_livechallenges_loctext_helper_824ADC68();

    if (g_liveGameTypes.loadingTextKeys)
    {
        void* const keys = Asset_Get(&g_liveGameTypes.loadingTextKeys, 0);
        const auto* key = static_cast<const char(*)[0x20]>(keys);
        for (uint32_t i = Asset_GetSize(keys) >> 5; i; --i, ++key)
        {
            std::u16string text = LocText_LookupUIString(Key(*key));
            if (!text.empty())
                g_liveLoadingTexts.push_back(std::move(text));
        }
        Asset_Release(keys);
    }
    for (uint32_t side = 0; side < 2; ++side)
    {
        g_sideColours[side] = g_liveGameTypes.teams[side].colourPlayerValue;
        g_sideColourFlags[side] = WorldChallenges_FindSortedName_wrapper(g_liveGameTypes.teams[side].gameFlagName);
    }
    for (uint32_t i = 0; i < 8; ++i)
    {
        const LiveGameTypeColour& colour = g_liveGameTypes.colours[i];
        const auto* const paint =
            static_cast<const uint8_t*>(AssetTable_FindEntry40ByName(g_paintColours, colour.paintName));
        std::memcpy(&g_playerColours[i], paint + kPaintColour, sizeof(uint32_t));
        std::memcpy(&dword_82E282E0[i], paint + kPaintColourWord, sizeof(uint32_t));
        g_playerColourFlags[i] = WorldChallenges_FindSortedName_wrapper(colour.gameFlagName);
        g_playerColourNames[i] = Key(colour.fontTagName);
    }
    NamedAssets_Find("mplobbyteamzeroicon", &g_lobbyTeamZeroIcon);
    NamedAssets_Find("mplobbyteamoneicon", &g_lobbyTeamOneIcon);
    NamedAssets_Find("mplobbyanyteamicon", &g_lobbyAnyTeamIcon);
    uint32_t bits = 0;
    if (g_liveChallengeCount != 1)
    {
        uint32_t rest = g_liveChallengeCount - 1;
        do
        {
            rest >>= 1;
            ++bits;
        } while (rest);
    }
    g_liveChallengeIdBits = bits;
    g_banjosBearsName = LocText_LookupUIString("teambanjosbears");
    g_gruntysGangName = LocText_LookupUIString("teamgruntysgang");
}

// 0x824AD750. The challenges go into g_loadedLiveChallenges in load order, which the Xbox doesn't bound; their AI
// player lists stay loaded.
void UsesStr_livechallenges_loctext_helper(const LiveChallengeCategoryRecord* record, bool dlc)
{
    LiveChallengeCategory& category = g_liveChallengeCategories[record->index];
    if (!category.hasChallenges)
    {
        static_cast<LiveChallengeCategoryRecord&>(category) = *record;
        category.name = LocText_LookupUIString(Key(category.nameKey));
    }
    void* const data = Asset_Get(&record->challengeList, 0);
    if (!data)
        return;
    const uint32_t count = Asset_GetSize(data) / sizeof(LiveChallengeRecord);
    if (count)
    {
        category.hasChallenges = 1;
        const size_t first = category.challenges.size();
        const auto* const records = static_cast<const LiveChallengeRecord*>(data);
        for (uint32_t i = 0; i < count; ++i)
        {
            LiveChallenge* const challenge = &g_loadedLiveChallenges[g_liveChallengeCount];
            static_cast<LiveChallengeRecord&>(*challenge) = records[i];
            challenge->gameName = LocText_LookupUIString(Key(challenge->gameNameKey));
            challenge->worldName = LocText_LookupUIString(Key(challenge->worldNameKey));
            challenge->category = record->index;
            challenge->id = g_liveChallengeCount++;
            if (challenge->aiPlayerList)
            {
                if (void* const players = Asset_Get(&challenge->aiPlayerList, 0))
                {
                    const auto* key = static_cast<const char(*)[0x40]>(players);
                    for (uint32_t j = Asset_GetSize(players) >> 6; j; --j, ++key)
                    {
                        LiveChallengeAiPlayer player;
                        std::memcpy(player.textKey, *key, sizeof(player.textKey));
                        player.name = Narrow(LocText_LookupUIString(Key(player.textKey)));
                        challenge->aiPlayers.push_back(std::move(player));
                    }
                }
            }
            challenge->description = LocText_LookupUIString(Key(challenge->descriptionKey));
            challenge->coopLoadingText = LocText_LookupUIString(Key(challenge->coopLoadingTextKey));
            challenge->teamLoadingText = LocText_LookupUIString(Key(challenge->teamLoadingTextKey));
            challenge->noTeamsLoadingText = LocText_LookupUIString(Key(challenge->noTeamsLoadingTextKey));
            challenge->isDlc = dlc ? 1 : 0;
            category.challenges.push_back(challenge);
            if (!challenge->isDlc)
                category.challengesWithoutDlc.push_back(challenge);
        }
        for (size_t i = first; i < first + count; ++i)
            category.challenges.at(i)->categoryIndex = static_cast<uint32_t>(i);
    }
    Asset_Release(data);
}

// 0x824ADC68. The fullest categories go first in each round; the Xbox's std::sort is an insertion sort for so few,
// which keeps equal ones in order.
void UsesStr_livechallenges_loctext_helper_824ADC68()
{
    std::vector<std::pair<uint32_t, size_t>> order; // a category and its challenges
    for (uint32_t index = 0; index < kCategories; ++index)
    {
        if (const size_t count = g_liveChallengeCategories[index].challenges.size())
            order.emplace_back(index, count);
    }
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    std::array<size_t, kCategories> next{};
    uint32_t id = 0;
    bool more;
    do
    {
        more = false;
        for (const auto& entry : order)
        {
            const uint32_t index = entry.first;
            const std::vector<LiveChallenge*>& list = g_liveChallengeCategories[index].challenges;
            if (next[index] == list.size())
                continue;
            LiveChallenge* const challenge = list[next[index]++];
            challenge->id = id++;
            if (!challenge->isDlc)
                g_liveChallengesWithoutDlc.push_back(challenge);
            UsesStr_livechallenges_loctext_helper_824AE1C8(challenge);
            g_liveChallengesById[challenge->id] = challenge;
            more = true;
        }
    } while (more);
}

// 0x824AE1C8. Each kind's second value only counts while it's set.
void UsesStr_livechallenges_loctext_helper_824AE1C8(LiveChallenge* challenge)
{
    for (const Filing& filing : kFilings)
    {
        File(challenge->skillGroups[filing.value], filing.kind, challenge);
        if (const int32_t second = challenge->skillGroups[filing.value + 1])
            File(second, filing.kind, challenge);
    }
}
