#pragma once

#include <cstdint>
#include <map>

#include "game/app.h"
#include "game/localization.h"

struct MatchResults;  // 0x824DF6B0
struct SeriesResults; // 0x824DF968
struct ResultsSceneParams;
struct PartyMove;
struct Profile;

// The MultiPlayerPostGameResults scene (scene 86, vtable 0x82154FB0), 592 bytes on the Xbox: a game's or a series'
// standings, with the way back to the lobby, the party up and the replay save. Offsets are the Xbox's.
struct MultiPlayerPostGameResults : UIScene
{
    MultiPlayerPostGameResults(); // 0x82585798
    ~MultiPlayerPostGameResults() override; // 0x825859C8 is the deleting form
    int32_t ProcessMessage(XuiMessage* message) override; // 0x825660F8
    int32_t OnInit(const void* data) override;            // 0x82585B10, the data a ResultsSceneParams
    void OnDestroy() override;                                  // 0x82585A80, MultiPlayerPostGameResults_CloseSubScenes
    void Update(float frameTime) override;                   // 0x825862E0
    int32_t OnPress(void* source, int32_t unk, uint8_t user) override; // 0x825869D0

    uint8_t unkB1[0xF];
    void* seriesCurrentMatchText = nullptr; // 0xC0, "seriesCurrentMatchText"
    void* seriesNumMatchesText = nullptr;   // 0xC4, "seriesNumMatchesText"
    void* teamScoreTexts[2] = {};           // 0xC8, "winningTeamScoreText" and "losingTeamScoreText"
    void* teamFigures[2] = {};              // 0xD0, "winningTeamFigure" and "losingTeamFigure"
    void* teamSeriesScoreTexts[2] = {};     // 0xD8, "winningTeamSeriesScoreText" and "losingTeamSeriesScoreText"
    void* positionTexts[8] = {};            // 0xE0, "firstPositionText" to "eighthPositionText"
    void* playerTeamFigures[8] = {};        // 0x100, "firstPlayerTeamFigure" to "eighthPlayerTeamFigure"
    void* nameTexts[8] = {};                // 0x120, "firstNameText" to "eighthNameText"
    void* scoreOrTimeTexts[8] = {};         // 0x140, "firstScoreOrTimeText" to "eighthScoreOrTimeText"
    void* seriesScoreTexts[8] = {};         // 0x160, "firstSeriesScoreText" to "eighthSeriesScoreText"
    void* teamScorersTexts[2] = {};         // 0x180, "winningTeamScorersText" and "losingTeamScorersText"
    void* teamScorersFigures[2] = {};       // 0x188, "winningTeamScorersFigure" and "losingTeamScorersFigure"
    void* scorerNameTexts[8] = {};          // 0x190, scorers' "...FirstNameText" to "...FourthNameText", winners first
    void* scorerScoreTexts[8] = {};         // 0x1B0, their "...FirstScoreText" to "...FourthScoreText" likewise
    LocTextReader texts{};                  // 0x1D0, "mpfrontend_loctext"'s "frontend" section
    uint8_t showsPartyUpCaption = 0;        // 0x1F4, set while the party up caption is shown
    int32_t partyUpStatus = 0;              // 0x1F8, the caption's text, an index into off_82D8B840; 6 for none
    void* partyUpCaption = nullptr;         // 0x1FC, "partyUpCaption"
    uint8_t showsBackButton = 0;            // 0x200, set while the back button is shown and enabled
    void* backButton = nullptr;             // 0x204, "navButton_BackToLobby"
    uint8_t showsPartyUpButton = 0;         // 0x208, likewise the party up button
    void* partyUpButton = nullptr;          // 0x20C, "PartyUp"
    void* saveReplayButton = nullptr;       // 0x210, "saveReplayButton"
    void* waitingText = nullptr;            // 0x214, "waitingForMatchEndText"
    std::map<void* const*, bool> elementsShown; // 0x218, by the field holding the element: whether each frame shows it
    uint64_t openTime = 0;       // 0x238, SystemClock milliseconds when it opened
    uint8_t showsSeries = 0;     // 0x240, set when it shows a series
    uint8_t wasBackPressed = 0;  // 0x241, set when the back button was pressed, till the next frame acts on it
    uint8_t hasLeft = 0;         // 0x242, set once it has
    uint8_t backShowsSeries = 0; // 0x243, set when the back button shows the series standings
};

extern uint32_t g_replaySavingBox; // the replay saving box's scene id, -1 while it's closed
extern uint32_t g_albumFullBox;    // the "album full" box's likewise

int32_t MultiPlayerPostGameResults_CreateInstance(void* object, void** instance); // 0x82585718
// The party up's state, buttons and caption, outside a series' standings.
void MultiPlayerPostGameResults_UpdatePartyUp(MultiPlayerPostGameResults* scene); // 0x82586760
// A series' standings: the match counts, each side's points and each player's.
void MultiPlayerPostGameResults_ShowSeriesResults(MultiPlayerPostGameResults* scene, const SeriesResults* series); // 0x82586D08
// A game's results: each side's score, then each player's place and score or time, or the side's top scorers.
void MultiPlayerPostGameResults_ShowGameResults(MultiPlayerPostGameResults* scene, const MatchResults* results); // 0x825870D8
void MultiPlayerPostGameResults_SetFigureColour(void* const* figure, uint32_t colour); // 0x82587978, fills it with the RGBA colour
void MultiPlayerPostGameResults_SetStatusText(MultiPlayerPostGameResults* scene, uint32_t index); // 0x825879D8
bool MultiPlayerPostGameResults_OnAlbumFullClosed(void* unk, Profile* owner); // 0x82587A78
void MultiPlayerPostGameResults_OnReplaySaved(bool succeeded, void* arg); // 0x82587A98, closes the saving box
// With a "+" before a nonzero value when plus is set.
void MultiPlayerPostGameResults_SetNumberText(void* const* element, uint32_t value, bool plus); // 0x82587DF0
void MultiPlayerPostGameResults_SetLongText(void* const* element, int32_t value);               // 0x82587E88
