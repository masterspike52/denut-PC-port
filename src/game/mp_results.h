#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

#include "game/app.h"
#include "game/xui_list.h"

// One result MultiplayerResults_RecordPlayer records, 36 bytes on the Xbox.
struct PlayerMatchResult
{
    uint32_t playerId;        // 0x00, the player's profileKey
    int32_t side;             // 0x04
    int32_t colour;           // 0x08
    int32_t score;            // 0x0C
    uint32_t firstSideScore;  // 0x10
    uint32_t secondSideScore; // 0x14
    float time;               // 0x18
    int32_t place;            // 0x1C, the index of the vector it's in
    uint8_t finished;         // 0x20
    uint8_t stayed;           // 0x21
};

// A value of MatchResults's multimaps, 20 bytes on the Xbox.
struct SideScorer
{
    uint32_t playerId; // 0x00, the player's profileKey
    uint32_t score;    // 0x04, the key again
    int32_t side;      // 0x08
    float unk0C;       // 0x0C
    uint8_t unk10;     // 0x10
};

// The 0x13C-byte block MultiplayerResultsState owns; offsets in comments are the Xbox's.
struct MatchResults
{
    MatchResults(uint8_t hasSides, uint32_t scoreMode, uint32_t lowerIsBetter, uint32_t unk4, uint32_t sidePlaceRule,
                   uint8_t showsDnf); // 0x824DF6B0
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    uint8_t hasSides;         // 0x00
    uint32_t scoreMode;       // 0x04
    uint32_t lowerIsBetter;   // 0x08
    uint32_t sideScoreRule;           // 0x0C
    uint32_t sidePlaceRule;        // 0x10
    int32_t resultCount;      // 0x14, the results recorded
    uint8_t showsDnf;         // 0x18
    uint8_t playedAgainstDev; // 0x19, set once a result's player had its hasDevAchievement set
    struct
    {
        int32_t side;          // 0x00, the side
        int32_t score;         // 0x04
        int32_t place;         // 0x08, its place, 0 for the winner
        int32_t finishedCount; // 0x0C, its results with finished set
    } sides[2];                                           // 0x1C
    std::vector<PlayerMatchResult> resultsByPlace[8];     // 0x3C
    std::multimap<uint32_t, SideScorer> scorersBySide[2]; // 0xFC
};

// A player's running total over a series, 0x24 bytes on the Xbox.
struct SeriesPlayerTotal
{
    uint32_t playerId;     // 0x00, the player's profileKey
    int32_t side;          // 0x04, the side
    int32_t colour;        // 0x08, the player's colour, from g_playerColours
    int32_t points;        // 0x0C, the points so far
    int32_t lastPoints;    // 0x10, the last round's points
    int32_t place;         // 0x14, the place by points, shared by ties
    int32_t previousPlace; // 0x18, the place before
    int32_t lastRound;     // 0x1C, the round it was last recorded in
    uint8_t stayed;        // 0x20, the last result's
    uint8_t unk21[3];
};

// The 0x88-byte block MultiplayerSeries_Update makes; offsets in comments are the Xbox's.
struct SeriesResults
{
    SeriesResults(uint32_t rounds, uint8_t hasSides); // 0x824DF968
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    uint32_t roundCount; // 0x00, the rounds
    int32_t currentRound;   // 0x04, state 4 raises it online while the static's isSeries is set
    int32_t finishedRounds; // 0x08, the rounds finished
    uint8_t hasSides;       // 0x0C, set for sides
    std::map<uint32_t, SeriesPlayerTotal> players; // 0x10, by the player's profileKey; 56-byte nodes on the Xbox
    struct
    {
        uint32_t side;         // 0x00, its index
        int32_t points;        // 0x04, the side's points so far
        int32_t lastPoints;    // 0x08, the last round's
        int32_t place;         // 0x0C, its place
        int32_t previousPlace; // 0x10, the place before
    } sides[2];                            // 0x30
    std::vector<uint32_t> sidesByPoints;   // 0x58, the sides by points, 0 and 1 at the start
    std::vector<uint32_t> playersByPoints; // 0x70, players's keys, by points once a round ends
};

// The function-local static at 0x82E2AB80.
struct MultiplayerResultsState // 0x824DCC38
{
    ~MultiplayerResultsState(); // 0x82D010C8, the static's destructor

    MatchResults* gameResults = nullptr;    // 0x00, freed by MultiplayerResults_Clear
    SeriesResults* seriesResults = nullptr; // 0x04
    uint8_t isSeries = 0;                   // 0x08, Replay_SetMenuState clears it
    uint8_t unk09[3]{};
    uint32_t sceneId = 0xFFFFFFFFu;    // 0x0C, a scene id, -1 for none
};

// A row of the results lists, 108 bytes on the Xbox; MultiPlayerResultsEntry_Init (0x825882C0) is its constructor,
// which leaves firstSideScore, secondSideScore and trueSkill alone. Offsets in comments are the Xbox's.
struct MultiPlayerResultsEntry
{
    MultiPlayerResultsEntry(); // 0x825882C0

    char16_t name[32] = {};       // 0x00, its name
    int32_t side = -1;            // 0x40, the side
    uint32_t colour = 255;        // 0x44, the colour as 0xRRGGBBAA
    uint8_t place = 0;            // 0x48, the place, from 0
    int8_t placesRisen = 0;       // 0x49, how many places it rose
    int32_t score = 0;            // 0x4C, the score
    uint32_t firstSideScore = 0;  // 0x50, in a team game, the result's
    uint32_t secondSideScore = 0; // 0x54, likewise
    int32_t lastPoints = 0;       // 0x58, the last game's series points
    float time = 0.0f;            // 0x5C, the time
    uint32_t seriesPoints = 0;    // 0x60, the series points
    int32_t trueSkill = 0;        // 0x64, the player's skillGames[0], by "multiplayer_trueskillicon"
    uint8_t finished = 0;         // 0x68, set once it finished
    uint8_t stayed = 0;           // 0x69, clear once it quit
    uint8_t showsDnf = 0;         // 0x6A, the results': one that didn't finish shows DNF
    uint8_t isSide = 0;           // 0x6B, set for a side's row
};

// The results scene's lists' base (vtable 0x82155318), 160 bytes on the Xbox; each kind fills its rows its own way.
// Offsets in comments are the Xbox's.
struct MultiPlayerResults_List : XuiClassList
{
    MultiPlayerResults_List(); // 0x8258A4C8
    ~MultiPlayerResults_List() override; // 0x8258AFF0, its deleting form
    int32_t HandleMessage(XuiMessage* message) override; // 0x825CD220
    void OnUpdate() override;                                 // 0x8258AC58, the voice and party up icons
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x8258A6D0
    int32_t GetItemCount() override;                             // 0x82CC58A8
    virtual void FillEntry(int32_t index, MultiPlayerResultsEntry* entry) = 0; // fills the row

    int32_t itemCount = 0;         // 0x1C, the item count
    AssetId voiceIcon = 0;         // 0x20, "multiplayer_voiceicon"
    AssetId voiceSpeakingIcon = 0; // 0x24, "multiplayer_voicespeakingicon"
    AssetId muteIcon = 0;          // 0x28, "multiplayer_muteicon"
    AssetId trueSkillIcon = 0;     // 0x2C, "multiplayer_trueskillicon"
    AssetId finishedIcon = 0;      // 0x30, "multiplayer_finishedicon"
    AssetId quitIcon = 0;          // 0x34, "multiplayer_quiticon"
    AssetId placeSameIcon = 0;     // 0x38, "multiplayer_positionchangenoneicon"
    AssetId placeRiseIcon = 0;     // 0x3C, "multiplayer_positionchangeriseicon"
    AssetId placeFallIcon = 0;     // 0x40, "multiplayer_positionchangefallicon"
    AssetId teamZeroScoreIcon = 0; // 0x44, "multiplayer_teamzeroteamscoreicon"
    AssetId teamOneScoreIcon = 0;  // 0x48, "multiplayer_teamoneteamscoreicon"
    const MatchResults* gameResults = nullptr;    // 0x4C, the game's results
    const SeriesResults* seriesResults = nullptr; // 0x50, the series', read before them
    // 0x54: per column, whether it shows: the place, score, place change, last series points, name, time,
    // finished icon, series points, voice icon, showsName and the party up icon.
    int32_t showsPlace = 0;          // 0x54
    int32_t showsScore = 0;          // 0x58
    int32_t showsPlaceChange = 1;    // 0x5C
    int32_t showsLastPoints = 1;     // 0x60
    int32_t showsName = 0;           // 0x64
    int32_t showsTime = 0;           // 0x68
    int32_t showsFinished = 0;       // 0x6C
    int32_t showsSeriesPoints = 0;   // 0x70
    int32_t showsVoice = 1;          // 0x74
    int32_t showsTrueSkill = 0;      // 0x78
    int32_t showsPartyUp = 0;        // 0x7C
    int32_t shownVoiceIcons[8] = {}; // 0x80, each row's voice icon last shown
};

// "MultiPlayerTeamResults_List" (vtable 0x82155498): the game's two sides.
struct MultiPlayerTeamResults_List : MultiPlayerResults_List
{
    void FillEntry(int32_t index, MultiPlayerResultsEntry* entry) override; // 0x8258AF00
};

// "MultiPlayerPlayerResults_List" (vtable 0x82155438): the game's players by place.
struct MultiPlayerPlayerResults_List : MultiPlayerResults_List
{
    void FillEntry(int32_t index, MultiPlayerResultsEntry* entry) override; // 0x8258B048
};

// "MultiPlayerSeriesPlayerResults_List" (vtable 0x82155378): the series' players by points.
struct MultiPlayerSeriesPlayerResults_List : MultiPlayerResults_List
{
    void FillEntry(int32_t index, MultiPlayerResultsEntry* entry) override; // 0x8258B130
};

// "MultiPlayerSeriesTeamResults_List" (vtable 0x821553D8): the series' two sides by points.
struct MultiPlayerSeriesTeamResults_List : MultiPlayerResults_List
{
    void FillEntry(int32_t index, MultiPlayerResultsEntry* entry) override; // 0x8258B1F0
};

struct Profile;

// The MultiPlayerResults scene (scene 97, vtable 0x821554F8), 1216 bytes on the Xbox: the game's or the series'
// table, gamercards, party up, saving the replay and the countdown to the next game. Offsets are the Xbox's.
struct MultiPlayerResults : UIScene
{
    MultiPlayerResults();           // 0x82588340
    ~MultiPlayerResults() override; // 0x82588430, its deleting form
    int32_t ProcessMessage(XuiMessage* message) override; // 0x82587F90
    int32_t OnInit(const void* data) override; // 0x82588588, data is ResultsSceneParams
    void OnDestroy() override;                       // 0x82588498
    void Update(float frameTime) override;        // 0x82588AB0
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x82589928

    uint8_t unkB1[0xF];
    MultiPlayerResultsEntry unusedRows[8]; // 0xC0, unused rows
    void* unk420 = nullptr;
    void* titleText = nullptr;              // 0x424, "titleText"
    void* seriesListElement = nullptr;      // 0x428, "seriesResultsList"
    void* teamSeriesListElement = nullptr;  // 0x42C, "teamSeriesResultsList"
    void* resultsListElement = nullptr;     // 0x430, "resultsList"
    void* teamResultsListElement = nullptr; // 0x434, "teamResultsList"
    void* unk438 = nullptr;
    void* bButton = nullptr;             // 0x43C, "bButton", save replay
    void* xButton = nullptr;             // 0x440, "xButton", party up
    void* yButton = nullptr;             // 0x444, "yButton", the gamercard
    void* rightShoulderButton = nullptr; // 0x448, "rightShoulderButton", player review
    void* shownListElement = nullptr;    // 0x44C, the list element shown
    void* partyUpText = nullptr;         // 0x450, "partyUpText"
    void* partyUpBackdrop = nullptr;     // 0x454, "partyUpBackdrop"
    void* partyUpIcon = nullptr;         // 0x458, "partyUpIcon"
    void* nextGameGroup = nullptr;       // 0x45C, "timeToNextGameGroup"
    void* nextGameText = nullptr;        // 0x460, its "text"
    void* nextGameDial = nullptr;        // 0x464, its "clockDial"
    MultiPlayerSeriesPlayerResults_List* seriesList = nullptr;   // 0x468, seriesListElement's instance
    MultiPlayerSeriesTeamResults_List* teamSeriesList = nullptr; // 0x46C, teamSeriesListElement's
    MultiPlayerPlayerResults_List* playerList = nullptr;         // 0x470, resultsListElement's
    MultiPlayerTeamResults_List* teamList = nullptr;             // 0x474, teamResultsListElement's
    MultiPlayerResults_List* shownList = nullptr; // 0x478, the player list shown; the gamercard labels want one
    int32_t shownTable = 0; // 0x47C, the table: 1 the game's, 3 the series'
    const MatchResults* gameResults = nullptr;    // 0x480, the game's results
    const SeriesResults* seriesResults = nullptr; // 0x484, the series
    int32_t isLeaving = 0;       // 0x488, set once it's leaving
    int32_t wantsLeave = 0;      // 0x48C, set to leave on the next update
    int32_t continuesSeries = 0; // 0x490, set to go on to the series' next game
    int32_t hasContinued = 0;    // 0x494, set when it went on to it
    int32_t showsPartyUp = 0;    // 0x498, set while the party up prompt shows
    int32_t partyUpPrompt = 0;   // 0x49C, its text, 6 for none
    Profile* owner = nullptr; // 0x4A0, its owner
    uint64_t openTime = 0xFFFFFFFF00000000ull; // 0x4A8, SystemClock milliseconds when it opened
    // 0x4B0: set when the loading scene opens it, leaving out the button bar; Y is then the full gamercard label,
    // else the short one with player feedback.
    uint8_t fromLoading = 0;    // 0x4B0
    uint8_t offersContinue = 0; // 0x4B1, set once continue is offered
};

struct ButtonBarLabels;
// The gamercard labels for the current row's player, while it has one.
void MultiPlayerResults_AddGamercardButtonLabels(MultiPlayerResults* scene, ButtonBarLabels* labels); // 0x825891B0

extern MultiPlayerResults* g_multiplayerResults; // 0x82E1A85C, the open results scene
extern uint64_t g_nextGameTime;            // 0x82E1A860, SystemClock milliseconds when the series' next game starts
extern uint32_t g_resultsButtonBar;            // 0x82D8B80C, its button bar's scene id, -1 for none
extern uint32_t g_unusedResultsBox;            // never opened
extern uint32_t g_noSpaceBox;            // 0x82D8B814, the no space box's
extern int32_t g_pickedReplay;             // 0x82D8B818, the replay entry the album picked, -1 for none
extern uint32_t g_replayAlbumScene;            // 0x82D8B81C, the replay album's
extern void* g_teamResultsListClass;               // 0x82E1044C, the MultiPlayerTeamResults_List class
extern void* g_teamResultsListBaseClass;               // 0x82E10448, the XuiList class, with it
extern void* g_playerResultsListClass;               // 0x82E10444, the MultiPlayerPlayerResults_List class
extern void* g_playerResultsListBaseClass; // 0x82E10440
extern void* g_seriesPlayerResultsClass;               // 0x82E1043C, the MultiPlayerSeriesPlayerResults_List class
extern void* g_seriesPlayerResultsBaseClass; // 0x82E10438
extern void* g_seriesTeamResultsClass;               // 0x82E10434, the MultiPlayerSeriesTeamResults_List class
extern void* g_seriesTeamResultsBaseClass; // 0x82E10430

int32_t MultiPlayerResults_CreateInstance(void* object, void** instance);                  // 0x82587F10
int32_t MultiPlayerTeamResults_List_CreateInstance(void* object, void** instance);         // 0x82588000
int32_t MultiPlayerPlayerResults_List_CreateInstance(void* object, void** instance);       // 0x825880A0
int32_t MultiPlayerSeriesPlayerResults_List_CreateInstance(void* object, void** instance); // 0x82588170
int32_t MultiPlayerSeriesTeamResults_List_CreateInstance(void* object, void** instance);   // 0x82588218
void MultiPlayerResults_RegisterClasses();                                                  // 0x8258B308
// Shows the party up prompt for its state, or hides it, outside a series.
void MultiPlayerResults_UpdatePartyUpPrompt(MultiPlayerResults* scene);                   // 0x825892C0
void MultiPlayerResults_SetPartyUpText(MultiPlayerResults* scene, uint32_t index);        // 0x82589468
// Leaves once: back to the lobby, or on to the series' next game.
void MultiPlayerResults_LeaveOrContinue(MultiPlayerResults* scene);                                 // 0x82589528
void MultiPlayerResults_SetTableMode(MultiPlayerResults* scene, int32_t mode);            // 0x825896C0
void MultiPlayerResults_ShowResultsTable(MultiPlayerResults* scene);                      // 0x82589780
void MultiPlayerResults_ShowLeagueTable(MultiPlayerResults* scene);                       // 0x82589848
int32_t MultiPlayerResults_HandleResultsPress(MultiPlayerResults* scene, void* source, uint8_t user); // 0x82589A78
int32_t MultiPlayerResults_HandleLeaguePress(MultiPlayerResults* scene, void* source,
                                           uint8_t user);                                 // 0x82589EE8
bool MultiPlayerResults_CanSaveReplay(MultiPlayerResults* scene); // 0x8258A020, a replay can be saved now
bool MultiPlayerResults_OnNoSpaceBoxClosed(void* data, Profile* player); // 0x8258A1B0
void MultiPlayerResults_OnReplaySaved(bool succeeded, void* data);       // 0x8258A1D0
void MultiPlayerResults_OnReplayAlbumClosed(void* data);                            // 0x8258A290, once the album closes
void MultiPlayerResultsList_SetSource(MultiPlayerResults_List* list, const MatchResults* results,
                                      const SeriesResults* series, int32_t count); // 0x8258A5F8

// The results scene's create data, 16 bytes on the Xbox.
struct ResultsSceneParams
{
    uint8_t isSeries;                   // 0x00
    const MatchResults* gameResults;    // 0x04, the results
    const SeriesResults* seriesResults; // 0x08, the series, for the series' scene
    uint8_t fromLoading;                // 0x0C, set when the loading scene opens it
};

void SeriesResults_Destroy(SeriesResults* block); // 0x824DCCB0, destroys and frees it
MultiplayerResultsState* MultiplayerResults_Get();                   // 0x824DCC38
void MultiplayerResults_Clear(MultiplayerResultsState* prompts); // 0x824DCD68

// The results of a finished game: each player's is recorded, the game's achievements awarded, then the scene shown.
struct Profile;
struct WorldLevel;
void MultiplayerResults_RecordPlayer(MultiplayerResultsState* prompts, Profile* player, int32_t side, int32_t colour, int32_t place,
                              int32_t score, const uint32_t* sideScores, float time, uint8_t finished,
                              uint8_t stayed); // 0x824DCE18
void MultiplayerResults_RankAndAward(MultiplayerResultsState* prompts); // 0x824DD340
// The level's game is handed on the Xbox as its 0x1B60; null skips the cue and the results dialog.
void MultiplayerResults_ShowMatchResults(MultiplayerResultsState* prompts, WorldLevel* level); // 0x824DE310
bool MultiplayerResults_HasLocalPlayerWonMatch(const MultiplayerResultsState* prompts); // 0x824DE110, a local winner
const PlayerMatchResult& MatchResults_GetResult(const MatchResults* block,
                                                         uint32_t index); // 0x824DF8E0, by place then order
// The series' like MultiplayerResults_ShowMatchResults: once every round is in, the cue and the series win or
// draw dialog, then the results scene with the series.
void MultiplayerResults_ShowSeriesResults(MultiplayerResultsState* prompts, WorldLevel* level); // 0x824DEC90
bool MultiplayerResults_HasLocalPlayerWonSeries(const MultiplayerResultsState* prompts); // 0x824DE208, a local winner
// The player in the place: playersByPoints's key looked up in players, which must hold it.
const SeriesPlayerTotal& SeriesResults_GetPlayerByRank(const SeriesResults* series, uint32_t index); // 0x824DFB10
