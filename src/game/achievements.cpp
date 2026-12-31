#include "game/achievements.h"

#include <cstring>

#include "core/frame_timer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/engine.h"
#include "game/game_flag_names.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/online_services.h"
#include "game/profiles.h"
#include "game/world_info.h"
#include "libraries/xam.h"
#include "scripting/scripts.h"

namespace
{
constexpr int32_t kUserStatusSlots = 70;
constexpr uint32_t kAchievementQueueSlots = 60;
constexpr uint32_t kAchievementWhatsThatSmell = 41;
constexpr uint32_t kAchievementAchievedFlag = 0x20000;
constexpr int32_t kEnumerationDone = -2;
constexpr int32_t kEnumerationNotStarted = -1;
constexpr uint32_t kEnumerationItems = 50;
constexpr uint32_t kFlaggedAchievements = 50;

// The XDK's XACHIEVEMENT_DETAILS as the enumeration fills them in, 36 bytes.
struct AchievementDetails
{
    uint32_t id;
    uint8_t unk04[0x1C];
    uint32_t flags; // 0x20
};

// Inlined twice in UserStatusCache_Query: 4 when the services are in state 8, else the title file state,
// else the user file state.
uint32_t OnlineFileState()
{
    OnlineServices* const online = OnlineServices_Get();
    if (online->state == 8)
        return 4;
    const uint32_t state = OnlineServices_GetTitleFileState(online);
    return state ? state : OnlineServices_GetUserFileState(online);
}

// Inlined twice: true when the named file's 8-byte records hold the key.
bool FileListsKey(const char16_t* format, uint64_t key)
{
    char16_t name[261];
    WString_Printf(name, 261, format, 4);
    void* data = nullptr;
    uint32_t size = 0;
    if (!OnlineServices_GetFile(OnlineServices_Get(), name, &data, &size))
        return false;
    if (!size || (size & 7))
        return false;
    const uint64_t* const keys = static_cast<const uint64_t*>(data);
    for (uint32_t i = 0; i < size >> 3; ++i)
    {
        if (keys[i] == key)
            return true;
    }
    return false;
}

// Inlined at each end of Player_PollAchievements' enumeration.
void EndEnumeration(Profile* profile)
{
    profile->enumeratedAchievements = kEnumerationDone;
    Mem_Free(profile->enumerationBuffer);
    profile->enumerationBuffer = nullptr;
    CloseHandle(profile->enumerator);
}

// The Xbox indexes the 0x114 pointers by set.
ProfileVolatileData* ProgressSet(Profile* profile, int32_t set)
{
    ProfileVolatileData* const sets[] = {profile->flags, profile->globalFlags, profile->volatileFlags};
    return sets[set];
}

// True when each byte from first to last has every bit of mask.
bool AllHave(const uint8_t* data, int first, int last, uint8_t mask)
{
    for (int i = first; i <= last; ++i)
    {
        if ((data[i] & mask) != mask)
            return false;
    }
    return true;
}

constexpr uint32_t kAchievementHalfwayHome = 53;
constexpr uint32_t kAchievementPaintTheTownGold = 55;
constexpr uint32_t kAchievementSaveTheUniverse = 56;
constexpr uint32_t kFlagBeatenAllDlcToTT = 1259;
} // namespace

// 0x8226C258
UserStatusCache* UserStatusCache_Get()
{
    static UserStatusCache s_userStatusCache = {}; // 0x82E2B200
    return &s_userStatusCache;
}

// 0x8226C5F8. 3 while the online files can't be read; otherwise a cached or newly looked-up status: 2 when the
// "SuperUserList" file lists the key, else 1 when the "BannedUserList" one does, else 0, or 4 without the files.
int32_t UserStatusCache_Query(UserStatusCache* cache, uint64_t key)
{
    const uint32_t state = OnlineFileState();
    if (state >= 1 && state < 4)
        return 3;
    if (cache->answersUnavailable)
        return 4;
    if (cache->answersBanned)
        return 1;
    if (!key)
        return 0;

    const int32_t count = cache->storedCount > kUserStatusSlots ? kUserStatusSlots : cache->storedCount;
    for (int32_t i = 0; i < count; ++i)
    {
        if (cache->entries[i].key == key)
            return cache->entries[i].status;
    }

    const uint32_t fileState = OnlineFileState();
    int32_t status = 4;
    if (fileState >= 1 && fileState < 4)
        return 3;
    if (fileState == 0)
    {
        status = 0;
        if (FileListsKey(u"BannedUserListV%.3i.OSInfo", key))
            status = 1;
        if (FileListsKey(u"SuperUserListV%.3i.OSInfo", key))
            status = 2;
    }

    UserStatusEntry& entry = cache->entries[cache->storedCount % kUserStatusSlots];
    entry.key = key;
    entry.status = status;
    ++cache->storedCount;
    return status;
}

// 0x82278C80. Sets the achievement's flag and queues it for the profile's pad, unless the flag was already set.
void Player_AwardAchievement(Profile* profile, uint32_t achievement)
{
    if (!profile->isLocal || profile->isAI || profile->isGuest || profile->isSignedOut)
        return;
    const int32_t pad = profile->padIndex;
    if (profile->globalFlags->data[achievement >> 3] & (1 << (achievement & 7)))
        return;

    Player_SetFlag(profile, 1, achievement, true);
    AchievementQueue& queue = g_achievementQueues[pad];
    for (AchievementQueueEntry& entry : queue.entries)
    {
        if (entry.used)
            continue;
        entry.used = 1;
        entry.achievement = achievement;
        entry.xuid = profile->xuid;
        if (!queue.isWriting)
            Achievements_Write(static_cast<uint8_t>(pad));
        return;
    }
}

// 0x82278D78. Queues each of achievements 1 to 50 whose flag the profile has and that isn't queued yet, as
// Player_AwardAchievement does.
void Achievements_QueueFlagged(Profile* profile)
{
    for (uint32_t achievement = 1; achievement <= kFlaggedAchievements; ++achievement)
    {
        if (!(profile->globalFlags->data[achievement >> 3] & (1 << (achievement & 7))))
            continue;
        const int32_t pad = profile->padIndex;
        AchievementQueue& queue = g_achievementQueues[pad];
        bool queued = false;
        for (const AchievementQueueEntry& entry : queue.entries)
        {
            if (entry.used && entry.achievement == achievement)
            {
                queued = true;
                break;
            }
        }
        if (queued)
            continue;
        for (AchievementQueueEntry& entry : queue.entries)
        {
            if (entry.used)
                continue;
            entry.used = 1;
            entry.achievement = achievement;
            entry.xuid = profile->xuid;
            if (!queue.isWriting)
                Achievements_Write(static_cast<uint8_t>(pad));
            break;
        }
    }
}

// 0x82287CC8. Enumerates the profile's first 50 achievements over several calls; an achieved 41 sets hasDevAchievement
// and awards it here too.
void Player_PollAchievements(Profile* profile)
{
    if (!profile->isLocal || profile->isGuest || profile->isSignedOut || profile->isAI)
        return;
    const int32_t progress = profile->enumeratedAchievements;
    if (progress == kEnumerationDone)
        return;

    if (progress == kEnumerationNotStarted)
    {
        if (XUserCreateAchievementEnumerator(0, static_cast<uint32_t>(profile->padIndex), 0, 0xFFFFFFFFu, 0,
                                             kEnumerationItems, &profile->enumerationBufferSize, &profile->enumerator))
        {
            profile->enumeratedAchievements = kEnumerationDone;
            return;
        }
        profile->enumerationBuffer = Mem_Alloc(profile->enumerationBufferSize);
        std::memset(&profile->enumerationOverlapped, 0, sizeof(XOverlapped));
        if (XamEnumerate(profile->enumerator, profile->enumerationBuffer, profile->enumerationBufferSize, nullptr, &profile->enumerationOverlapped) ==
            kErrorIoPending)
        {
            profile->enumeratedAchievements = 0;
            return;
        }
        EndEnumeration(profile);
        return;
    }

    if (progress < 0 || profile->enumerationOverlapped.state == kErrorIoPending)
        return;

    uint32_t items = 0;
    XGetOverlappedResult(&profile->enumerationOverlapped, &items, false);
    if (!items)
    {
        EndEnumeration(profile);
        return;
    }

    const auto* const details = static_cast<const AchievementDetails*>(profile->enumerationBuffer);
    for (int32_t i = 0; i < static_cast<int32_t>(items); ++i)
    {
        if (details[i].id == kAchievementWhatsThatSmell && (details[i].flags & kAchievementAchievedFlag))
        {
            profile->hasDevAchievement = 1;
            Player_AwardAchievement(profile, kAchievementWhatsThatSmell);
        }
    }

    profile->enumeratedAchievements += static_cast<int32_t>(items);
    if (profile->enumeratedAchievements < static_cast<int32_t>(kEnumerationItems))
    {
        std::memset(&profile->enumerationOverlapped, 0, sizeof(XOverlapped));
        if (XamEnumerate(profile->enumerator, profile->enumerationBuffer, profile->enumerationBufferSize, nullptr, &profile->enumerationOverlapped) ==
            kErrorIoPending)
            return;
    }
    EndEnumeration(profile);
}

// 0x82278B80. Once a pad's write finishes, awards the gamer picture its achievement brings, then writes the
// pad's next achievement; while the picture is being awarded it waits.
void Achievements_FinishWrites()
{
    struct GamerTile
    {
        uint32_t achievement;
        uint32_t tile;
    };
    for (uint8_t pad = 0; pad < 4; ++pad)
    {
        AchievementQueue& queue = g_achievementQueues[pad];
        if (!queue.isWriting || queue.overlapped.state == kErrorIoPending)
            continue;
        const GamerTile tiles[] = {{38, 51}, {11, 52}};
        uint32_t tile = 0xFFFFFFFFu;
        for (const GamerTile& entry : tiles)
        {
            if (queue.writingAchievement == entry.achievement)
            {
                tile = entry.tile;
                break;
            }
        }
        queue.writingAchievement = 0xFFFFFFFFu;
        if (tile != 0xFFFFFFFFu)
        {
            std::memset(&queue.overlapped, 0, sizeof(XOverlapped));
            if (XamWriteGamerTile(pad, tile, 0, &queue.overlapped) == kErrorIoPending)
                continue;
        }
        Achievements_Write(pad);
    }
}

// 0x82278E78. Starts writing the pad's first queued achievement whose xuid's low half matches the pad's user;
// queued entries for other users are dropped. Clears the queue's busy flag when nothing is left.
void Achievements_Write(uint8_t pad)
{
    AchievementQueue& queue = g_achievementQueues[pad];
    uint64_t xuid = 0;
    XUserGetXUID(pad, &xuid);
    for (AchievementQueueEntry& entry : queue.entries)
    {
        if (!entry.used)
            continue;
        if (static_cast<uint32_t>(entry.xuid) != static_cast<uint32_t>(xuid))
        {
            entry.used = 0;
            continue;
        }
        queue.writingPad = pad;
        queue.writingAchievement = entry.achievement;
        std::memset(&queue.overlapped, 0, sizeof(XOverlapped));
        XUserWriteAchievements(1, &queue.writingPad, &queue.overlapped);
        entry.used = 0;
        queue.isWriting = 1;
        return;
    }
    queue.isWriting = 0;
}

// 0x82332728. Sets the bit, then awards 53, 56 and 55 as the set 0 bits they need are all set; awarding 55
// also sets set 0's bit 1259.
void Player_SetFlag(Profile* profile, int32_t set, uint32_t flag, bool notify)
{
    for (;;)
    {
        uint8_t& bits = ProgressSet(profile, set)->data[flag >> 3];
        const uint8_t bit = static_cast<uint8_t>(1 << (flag & 7));
        const uint8_t old = bits;
        bits = old | bit;
        if (!(old & bit) && notify)
            Player_NoteProgressTime(profile);
        if (!(old & bit))
            scripting::FlagChanged(profile, set, flag, true);

        if (g_loadedDlcCount <= 0)
            return;
        if (!AllHave(profile->flags->data, 108, 113, 0x10))
            return;
        Player_AwardAchievement(profile, kAchievementHalfwayHome);
        if (!AllHave(profile->flags->data, 109, 114, 0x01))
            return;
        Player_AwardAchievement(profile, kAchievementSaveTheUniverse);
        const uint8_t* const data = profile->flags->data;
        if ((data[157] & 8) || !(data[108] & 0x20) || !AllHave(data, 109, 113, 0x22) || !(data[114] & 2))
            return;
        Player_AwardAchievement(profile, kAchievementPaintTheTownGold);
        set = 0;
        flag = kFlagBeatenAllDlcToTT;
        notify = true;
    }
}

// 0x82332930
void Player_ClearProgressBit(Profile* profile, int32_t set, uint32_t flag)
{
    uint8_t& bits = ProgressSet(profile, set)->data[flag >> 3];
    const uint8_t bit = static_cast<uint8_t>(1 << (flag & 7));
    const uint8_t old = bits;
    bits = old & ~bit;
    if (!(old & bit))
        return;
    Player_NoteProgressTime(profile);
    scripting::FlagChanged(profile, set, flag, false);
}

// 0x824E8FA0
void Player_NoteProgressTime(Profile* profile)
{
    const float now = Time_SinceStartup();
    profile->lastProgressTime = now;
    if (!profile->hasUnsavedProgress)
        profile->firstUnsavedTime = now;
    profile->hasUnsavedProgress = 1;
}

namespace
{
constexpr int32_t kNotesCounter = 90; // counters index 90, offset 0x168
constexpr int32_t kGameCounterNames = 246;
// The notes display's floats (0x82D8ECB4 on), read-only: one set for notes and one for other counters.
constexpr float kNotesDisplay[3] = {1.0f, 1.0f, 0.2f};
constexpr float kCounterDisplay[3] = {1.0f, 1.0f, 0.2f};
constexpr float kTrophyDisplay[3] = {1.0f, 1.0f, 0.2f}; // 0x82D8ECCC
constexpr int32_t kTrophyCounter = 241;                 // counters index 241, offset 0x3C4
constexpr int32_t kTrophyShown = 0x61;
constexpr uint32_t kAchievementFirstTrophy = 14;
constexpr uint32_t kAchievementTenTrophies = 15;
constexpr uint32_t kAchievementThirtyTrophies = 16;
constexpr uint32_t kAchievementSixtyTrophies = 17;
} // namespace

// 0x824AC030. The game counter's index, 0 for none.
int32_t WorldChallenges_FindGameCounter(const char* name)
{
    const int32_t index = WorldChallenges_FindSortedName(kGameCounterNames, g_gameCounterNames + 1, name);
    return index == -1 ? 0 : index + 1;
}

// 0x824AC078. Adds the notes to the total and to the world's own counter, if it has one; shows them unless quiet.
void Player_AddNotes(Profile* profile, int32_t notes, int32_t world, int32_t quiet)
{
    const int32_t before = profile->counters[kNotesCounter];
    profile->counters[kNotesCounter] = before + notes;
    Player_NoteProgressTime(profile);
    if (const uint32_t counter = g_worldInfo[world].notesCounter)
    {
        profile->counters[counter] += notes;
        Player_NoteProgressTime(profile);
    }
    if (!quiet)
        IngameView_ShowNotesDisplay(profile, 0, 9, 1, -1, -1, -1, before, before + notes, kNotesDisplay[0],
                                    kNotesDisplay[1], kNotesDisplay[2], 1);
}

// 0x824AC140. Takes the notes off the total and shows it.
void Player_SpendNotes(Profile* profile, int32_t notes)
{
    const int32_t before = profile->counters[kNotesCounter];
    profile->counters[kNotesCounter] = before - notes;
    Player_NoteProgressTime(profile);
    IngameView_ShowNotesDisplay(profile, 0, 9, 1, -1, -1, -1, before, before - notes, kNotesDisplay[0],
                                kNotesDisplay[1], kNotesDisplay[2], 1);
}

// 0x824AC1C0. Adds to the game counter and shows it unless quiet; counters from 0x43 and 7 show in their own ways.
void Player_AddToGameCounter(Profile* profile, int32_t counter, int32_t amount, int32_t quiet)
{
    const int32_t before = profile->counters[counter];
    profile->counters[counter] = before + amount;
    Player_NoteProgressTime(profile);
    if (quiet)
        return;
    int32_t itemIcon = 1;
    int32_t worldIcon = 9;
    if (counter != 0)
    {
        if (counter >= 0x43)
            itemIcon = counter - 0x41;
        else
            worldIcon = counter == 7 ? 4 : counter - 0x3A;
    }
    IngameView_ShowNotesDisplay(profile, itemIcon, worldIcon, 1, -1, -1, -1, before, before + amount, kCounterDisplay[0],
                                kCounterDisplay[1], kCounterDisplay[2], 1);
}

// 0x82548320. Sets the flag and adds count trophies, showing them unless quiet; returns how many new totals are
// multiples of 4. Achievements 15 to 17 come at 10, 30 and 60.
int32_t Player_AwardTimeTrophies(Profile* player, uint32_t flag, int32_t count, int32_t quiet)
{
    if (flag)
        Player_SetFlag(player, 0, flag, true);
    int32_t fours = 0;
    for (int32_t i = 1; i <= count; ++i)
    {
        if (((player->counters[kTrophyCounter] + i) & 3) == 0)
            ++fours;
    }
    const int32_t before = player->counters[kTrophyCounter];
    player->counters[kTrophyCounter] = before + count;
    Player_NoteProgressTime(player);
    if (!quiet)
    {
        if (!count)
            return fours;
        IngameView_ShowNotesDisplay(player, (before & 3) + 8, 9, 0, before & 3, 4, kTrophyShown, before, before + count,
                                    kTrophyDisplay[0], kTrophyDisplay[1], kTrophyDisplay[2], 1);
    }
    if (!count)
        return fours;
    Player_AwardAchievement(player, kAchievementFirstTrophy);
    if (static_cast<uint32_t>(player->counters[kTrophyCounter]) >= 10)
        Player_AwardAchievement(player, kAchievementTenTrophies);
    if (static_cast<uint32_t>(player->counters[kTrophyCounter]) >= 30)
        Player_AwardAchievement(player, kAchievementThirtyTrophies);
    if (static_cast<uint32_t>(player->counters[kTrophyCounter]) >= 60)
        Player_AwardAchievement(player, kAchievementSixtyTrophies);
    return fours;
}

namespace
{
// The bit of the index in the profile's 0x130 bits, where the sets below it come first.
uint32_t ProgressBit(int32_t set, uint32_t index)
{
    for (int32_t i = 1; i < set; ++i)
        index += kProgressSetSizes[i];
    return index;
}
} // namespace

// 0x824AC280
bool Player_IsProgressFlagSet(const Profile* profile, int32_t set, uint32_t index)
{
    const uint32_t bit = ProgressBit(set, index);
    return (profile->progressFlags->data[bit >> 3] & (1 << (bit & 7))) != 0;
}

// 0x824AC2D8. Sets the bit once; a newly set bit notes the progress time when asked to.
void Player_SetProgressFlag(Profile* profile, int32_t set, uint32_t index, bool notify)
{
    if (Player_IsProgressFlagSet(profile, set, index))
        return;
    const uint32_t bit = ProgressBit(set, index);
    uint8_t& bits = profile->progressFlags->data[bit >> 3];
    const uint8_t mask = static_cast<uint8_t>(1 << (bit & 7));
    const uint8_t old = bits;
    bits = old | mask;
    if (!(old & mask) && notify)
        Player_NoteProgressTime(profile);
}
