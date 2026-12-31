#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/xui_list.h"

class StatsReadTask; // 0x82166D00
struct Profile;

// The first of each world's act flags in the player's flag set 0, by world; 0 for none.
extern const int32_t kWorldFirstActFlags[9];

// An entry of LeaderboardSelectionList, 16 bytes: an act's header or one of its challenges.
struct LeaderboardSelectionEntry
{
    int32_t isHeader;  // 0x00, set for an act's header
    int32_t unk04;     // 0x04, cleared once a header is filled
    int32_t act;       // 0x08, the act
    int32_t challenge; // 0x0C, the challenge, -1 for a header
};

// The "LeaderboardSelectionList" list (vtable 0x8214D590), 1560 bytes on the Xbox: a world's acts and their
// challenges. Offsets in comments are the Xbox's.
struct LeaderboardSelectionList : XuiClassList
{
    LeaderboardSelectionList(); // 0x82563DC8
    ~LeaderboardSelectionList() override; // 0x82563EA8, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x82564080
    int32_t GetItemCount() override;                                         // 0x82564278

    int32_t world;                         // 0x1C, the world, 2 to 7, or to 8 with the DLC
    LeaderboardSelectionEntry entries[80]; // 0x20
    int32_t entryCount;                    // 0x520, the entry count
    uint8_t unk524[4];
    char16_t actNames[6][20];                // 0x528, "act1" to "act6"'s text
};

// A leaderboard row, 64 bytes.
struct LeaderboardRow
{
    uint32_t rank;     // 0x00, the rank; 0xFFFFFFFF for a row that loads the next or previous page
    char gamertag[16]; // 0x04, the gamertag
    uint8_t unk14[4];
    uint32_t score;         // 0x18, the score: the rating's high half without its top 4 bits
    int32_t invertedRating; // 0x1C, the rating's top 4 bits
    uint32_t timeMs;        // 0x20, the time in milliseconds: the rating's low half negated
    int32_t replaySize;     // 0x24, the replay's size
    uint8_t unk28[4];
    int32_t hasReplay; // 0x2C, set when it has a replay to show
    int32_t isOwnRow;  // 0x30, set on the player's own row
    uint8_t unk34[4];
    uint64_t xuid;      // 0x38, the XUID
};

// The "Leaderboard" list (vtable 0x8214D5F0), 13152 bytes on the Xbox: a challenge's leaderboard, a page at a
// time. Offsets in comments are the Xbox's.
struct Leaderboard : XuiClassList
{
    Leaderboard(); // 0x82564280
    ~Leaderboard() override; // 0x82564338, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x82564448
    int32_t GetItemCount() override;                                         // 0x82564938

    uint8_t unk1C[4];
    LeaderboardRow rows[102];  // 0x20, the shown rows
    LeaderboardRow readRows[101]; // 0x19A0, the rows read
    int32_t targetRank;   // 0x32E0, the rank to make current
    int32_t firstRank;    // 0x32E4, the first rank read
    int32_t readCount;    // 0x32E8, the rows asked for, then the rows read
    int32_t rowCount;     // 0x32EC, the shown row count
    uint32_t itemControlCount;     // 0x32F0, XuiList_CountItemControls's count, asked before the list has its object
    int32_t pad;          // 0x32F4, the pad, 255 for the first player's
    int32_t state;        // 0x32F8, 1 while reading, 2 while an error shows, 3 once it's closed
    uint32_t readMode;    // 0x32FC, what's read: 0 the top, 1 around a rank or the player, 2 the friends
    uint32_t rowSelect;   // 0x3300, the row to make current: 0 the last of the page, 1 the rank, 2 the player's
    uint8_t invertsScore; // 0x3304, set for a score that's stored inverted
    uint8_t unk3305[3];
    uint64_t playerXuid;   // 0x3308, the player's XUID
    void* noEntriesText;   // 0x3310, the "no entries" text element
    void* filterText;      // 0x3314, the filter text element
    int32_t isDownloading; // 0x3318, set while a replay downloads
    int32_t world;         // 0x331C, the world
    int32_t act;           // 0x3320, the act
    int32_t challenge;     // 0x3324, the challenge
    uint8_t unk3328[4];
    int32_t friendsReadId;      // 0x332C, the friends read's id
    int32_t aroundReadId;       // 0x3330, the read around a rank or the player
    int32_t topReadId;          // 0x3334, the top read's id
    int32_t friendsRowCount;    // 0x3338, the friends' rows read
    int32_t topReadRunning;     // 0x333C, set while the top read runs
    int32_t friendsReadRunning; // 0x3340, set while the friends read runs
    int32_t aroundReadRunning;  // 0x3344, set while the read around runs
    uint8_t unk3348[4];
    int32_t playerHasNoRow;    // 0x334C, set when the player has no row of their own
    int32_t allowsReplays;     // 0x3350, 1: the top ten may show their replays
    uint32_t buttonBarScene;   // 0x3354, the button bar scene
    uint32_t progressBoxScene; // 0x3358, the download's ProgressBox scene
    AssetId replayIcon;        // 0x335C, "leaderboards_replayicon"
};

extern Leaderboard* g_openLeaderboard; // the open leaderboard, which the reads report to

extern void* g_leaderboardSelectionListClass;     // the LeaderboardSelectionList class
extern void* g_leaderboardSelectionListBaseClass; // the XuiList class, with it
extern void* g_leaderboardClass;                  // the Leaderboard class
extern void* g_leaderboardBaseClass;              // the XuiList class, with it

int32_t LeaderboardSelectionList_CreateInstance(void* object, void** instance); // 0x82563CC8
void LeaderboardSelectionList_Rebuild(LeaderboardSelectionList* list);          // 0x82563F00
void LeaderboardSelectionList_BuildEntries(LeaderboardSelectionList* list);     // 0x82563F68
// Steps the world down or up by the step's sign and rebuilds; returns the world.
int32_t LeaderboardSelectionList_StepWorld(LeaderboardSelectionList* list, int32_t step); // 0x825641C8

int32_t Leaderboard_CreateInstance(void* object, void** instance); // 0x82563D48
// 0x825643B0. Empties the list for the act's challenge of the world and, when asked, reads it from rank 1 the way it
// reads now, making the player's row current.
void Leaderboard_SelectBoard(Leaderboard* board, int32_t world, int32_t act, int32_t challenge, bool read);
void Leaderboard_BeginRead(Leaderboard* board, uint32_t mode, int32_t start, uint32_t select); // 0x82564638
void Leaderboard_UpdateReplayDownload(Leaderboard* board);                       // 0x82564940
void Leaderboard_ApplyResults(Leaderboard* board, int32_t count, bool more);      // 0x82564B08
void Leaderboard_ProcessReadResults(StatsReadTask* task, int32_t id, bool success); // 0x82564D50
int Leaderboard_CompareRows(const void* a, const void* b);                       // 0x82565130
void Leaderboard_SelectRowOrLoadPage(Leaderboard* board, int32_t index);          // 0x825651A0
void Leaderboard_UpdatePrompts(Leaderboard* board);                               // 0x82565250
void Leaderboard_ShowSelectedGamerCard(Leaderboard* board, uint32_t user);        // 0x825653D0
void Leaderboard_DownloadSelectedReplay(Leaderboard* board);                      // 0x825654B0
bool Leaderboard_OnErrorBoxClosed(void* board, Profile* owner);                   // 0x82565680
void Leaderboard_ShowErrorMessage(Leaderboard* board, const char* key);           // 0x825656C0
bool Leaderboard_OnReplayDownloadCancel(void* board, Profile* owner);             // 0x82565778
void LeaderboardSelectionList_RegisterClasses();                                  // 0x825658D0
