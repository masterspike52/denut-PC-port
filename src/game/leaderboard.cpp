#include "game/leaderboard.h"

#include <cstring>

#include "core/array.h"
#include "core/memory.h"
#include "core/sort.h"
#include "core/string_util.h"
#include "game/app.h"
#include "game/engine.h"
#include "game/frontend.h"
#include "game/level_load.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/progress_box.h"
#include "game/replay_controls.h"
#include "game/replay_download.h"
#include "game/session.h"
#include "game/stats_read.h"
#include "game/ui.h"
#include "game/world_challenges.h"
#include "game/worlds.h"
#include "libraries/xam.h"
#include "libraries/xnet.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kFirstWorld = 2;
constexpr int32_t kLastWorld = 7;
constexpr int32_t kLastDlcWorld = 8;
constexpr int32_t kActs = 6;
constexpr int32_t kActNameSize = 20;
constexpr int32_t kNoChallenge = -1;

constexpr uint32_t kMoreRows = 0xFFFFFFFFu;
constexpr int32_t kPageRows = 100;
constexpr int32_t kPageStep = 50;
constexpr uint32_t kTopTen = 10;
constexpr uint32_t kScoreMask = 0x0FFFFFFF;
constexpr uint32_t kInvertedScoreBase = 10000000;
constexpr int32_t kInvertedScore = 1;
constexpr int32_t kScoreTime = 0;
constexpr int32_t kScorePoints = 1;
constexpr uint8_t kInt32Data = 1;

// What's read, Leaderboard::readMode.
constexpr uint32_t kReadTop = 0;
constexpr uint32_t kReadAround = 1;
constexpr uint32_t kReadFriends = 2;

// The row made current, Leaderboard::rowSelect.
constexpr uint32_t kSelectRankAtBottom = 0;
constexpr uint32_t kSelectRankAtTop = 1;
constexpr uint32_t kSelectPlayer = 2;

constexpr int32_t kStateReading = 1;
constexpr int32_t kStateError = 2;
constexpr int32_t kStateErrorClosed = 3;

constexpr uint8_t kSharedPad = 255;
constexpr uint8_t kAnyUser = 255;
constexpr int32_t kProgressBoxScene = 99;
constexpr uint32_t kReplayMagic = 0xBEEF;
constexpr int32_t kTextSize = 256;
constexpr uint32_t kGamertagSize = 16;
constexpr int32_t kSelectSound = 0; // frontend sound 0
constexpr int32_t kCantSound = 5;      // frontend sound 5, when it can't

Profile* PadProfile(const Leaderboard* board)
{
    return board->pad == kSharedPad ? g_session.players[0] : Profile_FindLocal(board->pad);
}

const WorldChallenge& BoardChallenge(const Leaderboard* board)
{
    return g_worldChallenges[board->world]->acts[board->act].challenges[board->challenge];
}

void DeleteAllItems(XuiClassList* list)
{
    const int32_t count = static_cast<int32_t>(Array_Count(list->listItems));
    if (count > 0)
        XuiList_DeleteItems(list->object, 0, count);
}
} // namespace

const int32_t kWorldFirstActFlags[9] = {0, 0, 13, 7, 1, 31, 25, 19, 222}; // 0x821019B4

Leaderboard* g_openLeaderboard; // 0x82E1A0DC

void* g_leaderboardSelectionListClass;     // 0x82E102EC, the LeaderboardSelectionList class
void* g_leaderboardSelectionListBaseClass; // 0x82E102E8, the XuiList class, with it
void* g_leaderboardClass;                  // 0x82E102E4, the Leaderboard class
void* g_leaderboardBaseClass;              // 0x82E102E0, the XuiList class, with it

// 0x82563CC8
int32_t LeaderboardSelectionList_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new LeaderboardSelectionList();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x82563DC8. The entries are left as they are until BuildEntries.
LeaderboardSelectionList::LeaderboardSelectionList()
{
    static const char* const kActKeys[kActs] = {"act1", "act2", "act3", "act4", "act5", "act6"};
    entryCount = 0;
    world = kFirstWorld;
    for (int32_t i = 0; i < kActs; ++i)
        GameText_GetChallenge(kActKeys[i], actNames[i], kActNameSize, 1);
}

// 0x82563EA8 is the deleting form: the base's destructor, then Mem_Free.
LeaderboardSelectionList::~LeaderboardSelectionList() = default;

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t LeaderboardSelectionList::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x82564080. A header shows its act and is disabled; a challenge shows its name once its act's flag is set,
// else "???".
int32_t LeaderboardSelectionList::FillItem(int32_t index, GameListItem* item)
{
    LeaderboardSelectionEntry& entry = entries[index];
    const int32_t act = entry.act;
    if (entry.isHeader)
    {
        ListItem_SetText(item, 0, actNames[act]);
        ListItem_SetEnabled(item, 0);
        XuiList_SetItemEnabled(object, index, 0);
        entry.unk04 = 0;
        return 1;
    }

    const int32_t first = kWorldFirstActFlags[world];
    const uint32_t flag = static_cast<uint32_t>(first + act);
    const ProfileVolatileData* const flags = g_session.players[0]->flags;
    if (first && flag && (flags->data[flag >> 3] & (1u << (flag & 7))))
    {
        ListItem_SetText(item, 0, g_worldChallenges[world]->acts[act].challenges[entry.challenge].name);
        ListItem_SetText(item, 1, u"");
    }
    else
    {
        ListItem_SetText(item, 0, u"");
        ListItem_SetText(item, 1, u"???");
    }
    return 1;
}

// 0x82564278
int32_t LeaderboardSelectionList::GetItemCount()
{
    return entryCount;
}

// 0x82563F00. Empties the list, builds the world's entries and makes the first challenge current.
void LeaderboardSelectionList_Rebuild(LeaderboardSelectionList* list)
{
    DeleteAllItems(list);
    LeaderboardSelectionList_BuildEntries(list);
    XuiList_SetCurrentItem(list->object, 1);
}

// 0x82563F68. Each act's header, then its challenges; the Xbox doesn't check them against the 80 entries.
void LeaderboardSelectionList_BuildEntries(LeaderboardSelectionList* list)
{
    list->entryCount = 0;
    const int32_t acts = g_worldChallenges[list->world]->actCount;
    for (int32_t act = 0; act < acts; ++act)
    {
        LeaderboardSelectionEntry& header = list->entries[list->entryCount++];
        header.isHeader = 1;
        header.act = act;
        header.challenge = kNoChallenge;
        const int32_t challenges = g_worldChallenges[list->world]->acts[act].challengeCount;
        for (int32_t i = 0; i < challenges; ++i)
        {
            LeaderboardSelectionEntry& entry = list->entries[list->entryCount++];
            entry.isHeader = 0;
            entry.act = act;
            entry.challenge = i;
        }
    }
    XuiClassList_InsertItemsAtTop(list, list->entryCount);
}

// 0x825641C8
int32_t LeaderboardSelectionList_StepWorld(LeaderboardSelectionList* list, int32_t step)
{
    if (step < 0 && list->world > kFirstWorld)
    {
        --list->world;
        LeaderboardSelectionList_Rebuild(list);
    }
    if (step > 0)
    {
        const int32_t last = g_loadedDlcCount > 0 ? kLastDlcWorld : kLastWorld;
        if (list->world < last)
        {
            ++list->world;
            LeaderboardSelectionList_Rebuild(list);
        }
    }
    return list->world;
}

// 0x82563D48
int32_t Leaderboard_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const board = new Leaderboard();
    if (!board)
        return static_cast<int32_t>(0x8007000Eu);
    board->object = object;
    *instance = board;
    return 0;
}

// 0x82564280. Outside a party game it becomes the open leaderboard. The Xbox asks for itemControlCount before
// CreateInstance gives the list its object.
Leaderboard::Leaderboard()
{
    rowCount = 0;
    itemControlCount = 0;
    state = 0;
    readMode = kReadTop;
    noEntriesText = nullptr;
    filterText = nullptr;
    friendsReadId = -1;
    aroundReadId = -1;
    topReadId = -1;
    buttonBarScene = kNoScene;
    progressBoxScene = kNoScene;
    isDownloading = 0;
    allowsReplays = 1;
    if (!g_isOnline)
    {
        NamedAssets_Find("leaderboards_replayicon", &replayIcon);
        itemControlCount = XuiList_CountItemControls(object);
        g_openLeaderboard = this;
    }
}

// 0x82564338 is the deleting form: this, the base's destructor, then Mem_Free.
Leaderboard::~Leaderboard()
{
    if (g_openLeaderboard == this)
        g_openLeaderboard = nullptr;
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t Leaderboard::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x82564448. The rank, gamertag and score, and the replay icon on a row with one; a row that loads more says so.
// The Xbox lets the text run to 2048 characters in its 256.
int32_t Leaderboard::FillItem(int32_t index, GameListItem* item)
{
    const LeaderboardRow& row = rows[index];
    char16_t text[kTextSize] = {};
    if (row.rank == kMoreRows)
    {
        GameText_GetFrontEnd("leaderboards_loading", text, kTextSize, 1);
        ListItem_SetText(item, 0, text);
        ListItem_SetText(item, 1, u"");
        ListItem_SetText(item, 2, u"");
        return 1;
    }

    WString_Printf(text, kTextSize, u"%u", row.rank);
    ListItem_SetText(item, 0, text);
    String_AsciiToWide(text, row.gamertag, kGamertagSize);
    ListItem_SetText(item, 1, text);
    // Any other kind of score shows the gamertag again.
    const int32_t kind = BoardChallenge(this).scoreKind;
    if (kind == kScoreTime)
    {
        char time[2048] = {};
        String_AppendTimeMinSec(time, sizeof(time), static_cast<float>(row.timeMs) * 0.001f, 2);
        WString_Printf(text, kTextSize, u"%hs", time);
    }
    else if (kind == kScorePoints)
    {
        WString_Printf(text, kTextSize, u"%u", row.score);
    }
    ListItem_SetText(item, 2, text);

    if (row.hasReplay)
        ListItem_SetImageAsset(item, 3, &replayIcon);
    else
        ListItem_ClearImage(XuiList_GetItemControl(object, index), item, 3);
    return 1;
}

// 0x82564938
int32_t Leaderboard::GetItemCount()
{
    return rowCount;
}

// 0x825643B0
void Leaderboard_SelectBoard(Leaderboard* board, int32_t world, int32_t act, int32_t challenge, bool read)
{
    board->act = act;
    board->world = world;
    board->challenge = challenge;
    board->targetRank = 1;
    DeleteAllItems(board);
    board->rowCount = 0;
    if (read)
        Leaderboard_BeginRead(board, board->readMode, 1, kSelectPlayer);
}

// 0x82564638. Disables the list and queues the read: a page from the rank, a page around the player, or the
// friends' rows with the player's own. The Xbox never closes the friends enumerator once it's read.
void Leaderboard_BeginRead(Leaderboard* board, uint32_t mode, int32_t start, uint32_t select)
{
    const WorldChallenge& challenge = BoardChallenge(board);
    const uint32_t view = static_cast<uint32_t>(challenge.leaderboardOrder);
    board->firstRank = start;
    board->readCount = kPageRows;
    board->rowSelect = select;
    board->state = kStateReading;
    board->invertsScore = challenge.lowerIsBetter == kInvertedScore;
    XuiSend_XM_CONTROL_SET_ENABLE(board->object, 0);
    if (board->buttonBarScene != kNoScene)
    {
        ButtonBar_SetALabel(board->buttonBarScene, "");
        ButtonBar_SetBLabel(board->buttonBarScene, "cancel");
        ButtonBar_SetXLabel(board->buttonBarScene, "");
        ButtonBar_SetYLabel(board->buttonBarScene, "");
    }

    StatsReadQueue* const reads = StatsReadQueue_GetInstance();
    if (mode == kReadTop)
    {
        board->topReadId = StatsReadQueue_AddReadFromRank(reads, view, kPageRows, static_cast<uint32_t>(start),
                                                     Leaderboard_OnReadComplete);
        board->topReadRunning = 1;
        board->aroundReadRunning = 0;
        board->friendsReadRunning = 0;
        return;
    }
    if (mode == kReadAround)
    {
        if (select == kSelectPlayer)
            board->aroundReadId = StatsReadQueue_AddReadAroundXuid(reads, view, kPageRows, PadProfile(board)->xuid);
        else
            board->aroundReadId = StatsReadQueue_AddReadFromRank(reads, view, kPageRows, static_cast<uint32_t>(start),
                                                         Leaderboard_OnReadComplete);
        board->aroundReadRunning = 1;
        board->topReadRunning = 0;
        board->friendsReadRunning = 0;
        return;
    }
    if (mode != kReadFriends)
        return;

    Profile* const player = PadProfile(board);
    void* handle = reinterpret_cast<void*>(static_cast<intptr_t>(-1));
    uint32_t size = 0;
    if (XFriendsCreateEnumerator(static_cast<uint32_t>(board->pad), 0, kPageRows, &size, &handle) != 0)
    {
        if (board->progressBoxScene != kNoScene)
            App_CloseScene(g_app, &board->progressBoxScene, 1);
        Leaderboard_ApplyResults(board, 0, false);
        Leaderboard_ShowErrorMessage(board, "leaderboards_notconnected");
        CloseHandle(handle);
        return;
    }

    void* const buffer = Mem_Alloc(size);
    uint32_t found = 0;
    XamEnumerate(handle, buffer, size, &found, nullptr);
    uint64_t xuids[kPageRows] = {};
    const auto* const friends = static_cast<const XOnlineFriend*>(buffer);
    for (uint32_t i = 0; i < found; ++i)
        xuids[i] = friends[i].xuid;
    Mem_Free(buffer);

    if (found)
    {
        board->friendsReadId = StatsReadQueue_AddReadByXuids(reads, view, found, xuids);
        board->friendsReadRunning = 1;
    }
    else
    {
        board->friendsRowCount = 0;
        board->friendsReadRunning = 0;
    }
    board->aroundReadId = StatsReadQueue_AddReadAroundXuid(reads, view, 1, player->xuid);
    board->topReadRunning = 0;
    board->aroundReadRunning = 1;
}

// 0x82564940. Moves the progress slider, and once the download ends plays the replay or says why it can't. The
// replay starts with 0xBEEF, the extra data's size and the replay's, then the extra data.
void Leaderboard_UpdateReplayDownload(Leaderboard* board)
{
    ReplayDownloader* const download = ReplayDownloader_GetInstance();
    const bool done = download->transfer == nullptr;
    const auto* const replay = done ? static_cast<const uint32_t*>(download->buffer) : nullptr;
    const uint32_t size = done ? download->bufferSize : 0;
    const int32_t progress = download->transfer ? ReplayTransfer_GetProgress(download->transfer) : 0;

    if (board->progressBoxScene != kNoScene)
    {
        void* const object = App_FindScene(g_app, board->progressBoxScene);
        if (!g_progressBoxClass)
        {
            g_progressBoxClass = XuiFindClass(u"ProgressBox");
            g_progressBoxBaseClass = XuiFindClass(u"XuiScene");
        }
        void* instance = nullptr;
        XuiCpp_InstanceFromHandle(object, &instance);
        XuiSliderSetValue(static_cast<ProgressBox*>(instance)->progressSlider, progress);
    }
    if (!done)
        return;

    if (size)
    {
        const uint32_t extraSize = replay[1];
        const void* const extra = extraSize ? replay + 3 : nullptr;
        const auto* const data = reinterpret_cast<const uint8_t*>(replay + 3) + extraSize;
        if (board->progressBoxScene != kNoScene)
            App_CloseScene(g_app, &board->progressBoxScene, 1);
        bool played = false;
        if (replay[0] == kReplayMagic)
        {
            const GameWorld* const world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
            played = Replay_StartPlayback(world, data, replay[2], extra, extraSize,
                                          Level_ReturnToLeftLevel, nullptr, nullptr);
        }
        if (!played)
            Leaderboard_ShowErrorMessage(board, "replays_playreplayfailed");
    }
    else
    {
        if (board->progressBoxScene != kNoScene)
            App_CloseScene(g_app, &board->progressBoxScene, 1);
        Leaderboard_ShowErrorMessage(board, "replays_downloadfailed");
    }
    board->progressBoxScene = kNoScene;
    board->isDownloading = 0;
}

// 0x82564B08. Shows the rows read, with a row that loads the page before unless it starts at rank 1 and one that
// loads the page after when there are more, then makes a row current; with none, shows "no entries".
void Leaderboard_ApplyResults(Leaderboard* board, int32_t count, bool more)
{
    if (!count)
    {
        DeleteAllItems(board);
        char16_t text[kTextSize] = {};
        GameText_GetFrontEnd("leaderboards_noentries", text, kTextSize, 1);
        XuiTextElement_SetText(board->noEntriesText, text);
        XuiElementSetShow(board->noEntriesText, 1);
        board->rowCount = 0;
        Leaderboard_UpdatePrompts(board);
        board->state = 0;
        return;
    }

    board->readCount = count;
    board->rowCount = 0;
    if (count > 0 && board->readMode == kReadAround)
        board->firstRank = static_cast<int32_t>(board->readRows[0].rank);
    if (board->firstRank != 1)
    {
        board->rows[0].rank = kMoreRows;
        board->rowCount = 1;
    }
    std::memcpy(&board->rows[board->rowCount], board->readRows, static_cast<size_t>(count) * sizeof(LeaderboardRow));
    board->rowCount += count;
    if (more)
    {
        board->rows[board->rowCount].rank = kMoreRows;
        ++board->rowCount;
    }
    DeleteAllItems(board);
    XuiClassList_InsertItemsAtTop(board, board->rowCount);
    XuiElement_FocusForUser(board->object, kAnyUser);
    XuiSend_XM_CONTROL_SET_ENABLE(board->object, 1);

    // Row 1 has the page's second rank, or its first after a row that loads the page before.
    const int32_t rankRow = board->targetRank - static_cast<int32_t>(board->rows[1].rank) + 1;
    switch (board->rowSelect)
    {
    case kSelectRankAtBottom:
        XuiList_SetTopItem(board->object, rankRow - static_cast<int32_t>(XuiList_CountItemControls(board->object)) + 1);
        XuiList_SetCurrentItem(board->object, rankRow);
        break;
    case kSelectRankAtTop:
        XuiList_SetTopItem(board->object, rankRow);
        XuiList_SetCurrentItem(board->object, rankRow);
        break;
    case kSelectPlayer:
    {
        // The Xbox matches the XUIDs' low halves only.
        int32_t found = -1;
        if (board->readMode == kReadAround)
        {
            for (int32_t i = 0; i < board->rowCount && found == -1; ++i)
            {
                const LeaderboardRow& row = board->rows[i];
                if (row.rank != kMoreRows &&
                    static_cast<uint32_t>(row.xuid) == static_cast<uint32_t>(board->playerXuid))
                    found = i;
            }
        }
        if (found != -1)
        {
            XuiList_SetTopItem(board->object, found);
            XuiList_SetCurrentItem(board->object, found);
        }
        else
        {
            XuiList_SetCurrentItem(board->object, 0);
        }
        break;
    }
    default:
        break;
    }
    Leaderboard_UpdatePrompts(board);
    board->state = 0;
}

// 0x82564D50. Takes the rows of the read the leaderboard waits on. The friends' rows go after the player's own;
// once both reads are in, they're sorted by rank and gamertag and the rows without a score are dropped.
void Leaderboard_ProcessReadResults(StatsReadTask* task, int32_t id, bool success)
{
    Leaderboard* const board = g_openLeaderboard;
    const uint32_t viewId = success && task->specCount ? task->specList[0].viewId : 0;
    const XUserStatsView* const view = success ? StatsReadTask_FindView(task, viewId) : nullptr;
    const uint32_t count = view ? view->rowCount : 0;

    LeaderboardRow* rows = board->readRows;
    switch (board->readMode)
    {
    case kReadTop:
        if (!board->topReadRunning || id != board->topReadId)
            return;
        board->topReadRunning = 0;
        break;
    case kReadAround:
        if (!board->aroundReadRunning || id != board->aroundReadId)
            return;
        board->aroundReadRunning = 0;
        break;
    case kReadFriends:
        if (board->friendsReadRunning && id == board->friendsReadId)
        {
            board->friendsRowCount = static_cast<int32_t>(count);
            rows = &board->readRows[1];
            board->friendsReadRunning = 0;
            break;
        }
        if (!board->aroundReadRunning || id != board->aroundReadId)
            return;
        board->aroundReadRunning = 0;
        board->playerHasNoRow = count == 0;
        break;
    default:
        return;
    }

    // A row missing from the view keeps the last rating found.
    int64_t rating = 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        LeaderboardRow& row = rows[i];
        const XUserStatsView* const found = StatsReadTask_FindView(task, viewId);
        if (found && i < found->rowCount)
        {
            const XUserStatsRow& stats = found->rows[i];
            row.rank = stats.rank;
            std::memcpy(row.gamertag, stats.gamertag, sizeof(row.gamertag));
            row.xuid = stats.xuid;
            rating = stats.rating;
        }
        row.invertedRating = static_cast<int32_t>(rating >> 60);
        row.score = static_cast<uint32_t>(rating >> 32) & kScoreMask;
        if (board->invertsScore)
            row.score = kInvertedScoreBase - row.score;
        row.timeMs = 0u - static_cast<uint32_t>(rating);
        row.isOwnRow = row.xuid == board->playerXuid ? 1 : 0;
        const XUserData* const replaySize = StatsReadTask_FindColumnValue(task, viewId, i, kAttachmentSizeColumn);
        if (replaySize && replaySize->type == kInt32Data)
            row.replaySize = replaySize->payload.asInt32;
        row.hasReplay = row.replaySize > 0 && row.rank <= kTopTen && board->allowsReplays ? 1 : 0;
    }

    const uint32_t mode = board->readMode;
    bool more = false;
    if (mode != kReadFriends && count)
    {
        const uint32_t last = board->readRows[count - 1].rank;
        const XUserStatsView* const found = StatsReadTask_FindView(task, viewId);
        more = last < (found ? found->totalRows : 0);
    }
    if (mode != kReadFriends)
    {
        Leaderboard_ApplyResults(board, static_cast<int32_t>(count), more);
        return;
    }
    if (board->friendsReadRunning || board->aroundReadRunning)
        return;

    // Without a row of the player's own, the last friend's row fills slot 0.
    uint32_t total = count;
    if (board->playerHasNoRow)
    {
        if (board->friendsRowCount > 0)
        {
            board->readRows[0] = board->readRows[board->friendsRowCount];
            total = static_cast<uint32_t>(board->friendsRowCount);
        }
    }
    else
    {
        total = static_cast<uint32_t>(board->friendsRowCount) + 1;
    }
    if (total > 1)
        Sort_Elements(board->readRows, total, sizeof(LeaderboardRow), Leaderboard_CompareRows);
    uint32_t skip = 0;
    while (skip < total && board->readRows[skip].invertedRating == 0)
        ++skip;
    total -= skip;
    if (total)
        std::memmove(board->readRows, &board->readRows[skip], total * sizeof(LeaderboardRow));
    Leaderboard_ApplyResults(board, static_cast<int32_t>(total), more);
}

// 0x82565130. By rank, then gamertag.
int Leaderboard_CompareRows(const void* a, const void* b)
{
    const auto* const left = static_cast<const LeaderboardRow*>(a);
    const auto* const right = static_cast<const LeaderboardRow*>(b);
    if (left->rank < right->rank)
        return -1;
    if (left->rank > right->rank)
        return 1;
    return std::strcmp(left->gamertag, right->gamertag);
}

// 0x825651A0. A row that loads more reads the page before or after, keeping the rank next to it current.
void Leaderboard_SelectRowOrLoadPage(Leaderboard* board, int32_t index)
{
    const LeaderboardRow& row = board->rows[index];
    if (row.rank != kMoreRows)
    {
        board->targetRank = static_cast<int32_t>(row.rank);
        Leaderboard_UpdatePrompts(board);
        return;
    }
    const int32_t start = board->firstRank;
    if (index)
    {
        Leaderboard_BeginRead(board, board->readMode, start + kPageStep, kSelectRankAtBottom);
        board->targetRank = static_cast<int32_t>(board->rows[index - 1].rank) + 1;
    }
    else
    {
        Leaderboard_BeginRead(board, board->readMode, start - kPageStep < 1 ? 1 : start - kPageStep,
                              kSelectRankAtTop);
        board->targetRank = static_cast<int32_t>(board->rows[1].rank) - 1;
    }
}

// 0x82565250. Shows what's read, and labels X with the next filter, A with the gamercard while there are rows,
// B back and Y with the current row's replay.
void Leaderboard_UpdatePrompts(Leaderboard* board)
{
    char16_t text[kTextSize] = {};
    const int32_t current = XuiList_GetCurrentItem(board->object);
    const char* filter = nullptr;
    switch (board->readMode)
    {
    case kReadTop:
        GameText_GetFrontEnd("leaderboards_filtertop", text, kTextSize, 1);
        filter = "leaderboardfilter_player";
        break;
    case kReadAround:
        GameText_GetFrontEnd("leaderboards_filterplayer", text, kTextSize, 1);
        filter = "leaderboardfilter_friends";
        break;
    case kReadFriends:
        GameText_GetFrontEnd("leaderboards_filterfriends", text, kTextSize, 1);
        filter = "leaderboardfilter_top";
        break;
    default:
        break;
    }
    if (filter && board->buttonBarScene != kNoScene)
        ButtonBar_SetXLabel(board->buttonBarScene, filter);

    if (board->buttonBarScene != kNoScene)
    {
        ButtonBar_SetALabel(board->buttonBarScene, board->rowCount > 0 ? "mpfrontend_gamercard" : "");
        ButtonBar_SetBLabel(board->buttonBarScene, "back");
        const bool replay = current >= 0 && board->rows[current].hasReplay;
        ButtonBar_SetYLabel(board->buttonBarScene, replay ? "replay" : "");
    }
    if (board->filterText)
    {
        XuiTextElement_SetText(board->filterText, text);
        XuiElementSetShow(board->filterText, 1);
    }
}

// 0x825653D0. Shows the current row's gamercard to the user when both may; it says when the pad's player isn't
// online. The Xbox doesn't check for a current row.
void Leaderboard_ShowSelectedGamerCard(Leaderboard* board, uint32_t user)
{
    if (!board->rowCount)
        return;
    const int32_t current = XuiList_GetCurrentItem(board->object);
    Profile* const profile = Profile_FindLocal(static_cast<int32_t>(user));
    int32_t sound = kCantSound;
    if (profile && !g_isSignOutPending && !profile->profileViewingPrivilege)
    {
        Profile* const pad = PadProfile(board);
        if (pad && pad->multiplayerPrivilege && XamShowGamerCardUIForXUID(user, board->rows[current].xuid) == 0)
            sound = kSelectSound;
        else
            Leaderboard_ShowErrorMessage(board, "leaderboards_notconnected");
    }
    Audio_PlayCueFromTable(g_frontendSounds, sound);
}

// 0x825654B0. Starts downloading the current row's replay with a ProgressBox up, when the pad's player may.
// The Xbox doesn't check for a current row.
void Leaderboard_DownloadSelectedReplay(Leaderboard* board)
{
    const int32_t current = XuiList_GetCurrentItem(board->object);
    if (!board->rowCount)
        return;
    const LeaderboardRow& row = board->rows[current];
    if (row.rank == kMoreRows)
        return;
    const bool barred = PadProfile(board)->userContentPrivilege != 0;
    if (barred)
        Leaderboard_ShowErrorMessage(board, "replays_privilegeerror");
    if (!row.hasReplay || board->isDownloading || barred)
    {
        Audio_PlayCueFromTable(g_frontendSounds, kCantSound);
        return;
    }

    char16_t text[kTextSize] = {};
    GameText_GetFrontEnd("replays_downloading", text, kTextSize, 1);
    ReplayDownloader* const download = ReplayDownloader_GetInstance();
    download->requestedLeaderboardId = static_cast<uint32_t>(BoardChallenge(board).leaderboardOrder);
    download->requestedSize = static_cast<uint32_t>(row.replaySize);
    download->requestedXuid = row.xuid;
    if (!download->transfer)
        ReplayDownloader_StartRequested(download);

    const ProgressBoxParams params = {text, "cancel", Leaderboard_OnReplayDownloadCancel, board};
    board->progressBoxScene = App_OpenScene(g_app, kProgressBoxScene, &params,
                                   static_cast<uint32_t>(PadProfile(board)->padIndex), 0, 0, 0, 0, 0);
    board->isDownloading = 1;
}

// 0x82565680
bool Leaderboard_OnErrorBoxClosed(void* data, Profile*)
{
    auto* const board = static_cast<Leaderboard*>(data);
    board->state = kStateErrorClosed;
    if (board->buttonBarScene != kNoScene)
        ButtonBar_SetShown(board->buttonBarScene, 1);
    return true;
}

// 0x825656C0. Shows the text in a message box and hides the button bar until it's closed.
void Leaderboard_ShowErrorMessage(Leaderboard* board, const char* key)
{
    char16_t text[kTextSize] = {};
    Profile* const owner = PadProfile(board);
    GameText_GetFrontEnd(key, text, kTextSize, 1);
    MessageBox_ShowOneButton(owner, g_uiWorld, text, "ok", Leaderboard_OnErrorBoxClosed, board);
    if (board->buttonBarScene != kNoScene)
        ButtonBar_SetShown(board->buttonBarScene, 0);
    board->state = kStateError;
}

// 0x82565778. Cancels and frees the running download and its buffer.
bool Leaderboard_OnReplayDownloadCancel(void* data, Profile*)
{
    auto* const board = static_cast<Leaderboard*>(data);
    board->progressBoxScene = kNoScene;
    board->isDownloading = 0;
    ReplayDownloader* const download = ReplayDownloader_GetInstance();
    ReplayTransfer* const running = download->transfer;
    if (!running)
        return true;
    if (running->state == 1)
    {
        XCancelOverlapped(&running->overlapped);
        running->overlapped = XOverlapped{};
        running->state = 0;
    }
    Mem_Free(download->transfer);
    download->transfer = nullptr;
    if (download->buffer)
    {
        Mem_Free(download->buffer);
        download->buffer = nullptr;
        download->bufferSize = 0;
    }
    return true;
}

// 0x82565808. A failed read closes the download's box, empties the board and says so when it was waited on.
void Leaderboard_OnReadComplete(StatsReadTask* task, int32_t context, bool success)
{
    if (!g_openLeaderboard)
        return;
    if (success)
    {
        Leaderboard_ProcessReadResults(task, context, success);
        return;
    }
    if (g_openLeaderboard->progressBoxScene != kNoScene)
        App_CloseScene(g_app, &g_openLeaderboard->progressBoxScene, 1);
    Leaderboard_ApplyResults(g_openLeaderboard, 0, false);
    Leaderboard* const board = g_openLeaderboard;
    if (board->topReadRunning || board->friendsReadRunning || board->aroundReadRunning)
        Leaderboard_ShowErrorMessage(board, "leaderboards_notconnected");
    board->topReadRunning = 0;
    board->friendsReadRunning = 0;
    board->aroundReadRunning = 0;
}

// 0x825658D0
void LeaderboardSelectionList_RegisterClasses()
{
    XuiClassInfo info{};
    info.name = u"LeaderboardSelectionList";
    info.baseName = u"XuiList";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = LeaderboardSelectionList_CreateInstance;
    info.destroy = XuiCppList_DestroyInstance;
    void* handle = nullptr;
    XuiRegisterClass(&info, &handle);
    g_leaderboardSelectionListClass = XuiFindClass(u"LeaderboardSelectionList");
    g_leaderboardSelectionListBaseClass = XuiFindClass(u"XuiList");

    info = XuiClassInfo{};
    info.name = u"Leaderboard";
    info.baseName = u"XuiList";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = Leaderboard_CreateInstance;
    info.destroy = XuiCppList_DestroyInstance;
    XuiRegisterClass(&info, &handle);
    g_leaderboardClass = XuiFindClass(u"Leaderboard");
    g_leaderboardBaseClass = XuiFindClass(u"XuiList");
}
