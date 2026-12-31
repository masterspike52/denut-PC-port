#pragma once

#include <cstdint>
#include <string>

#include "core/asset_id.h"
#include "game/app.h"

class AnimPlayer;
class Animation;
struct DrawContext;
struct Leaderboard;
struct ModelInstance;
struct Profile;
struct GameWorld;
struct Vec4;

// The ChallengeCountdown_c scene (scene 54, vtable 0x82159308), 608 bytes on the Xbox: the challenge's countdown,
// then its results with their awards, leaderboard and replay saving. Offsets in comments are the Xbox's.
struct ChallengeCountdown : UIScene
{
    ChallengeCountdown();                                           // inlined in CreateInstance
    ~ChallengeCountdown() override;                                 // 0x825A5CF0, its deleting form 0x825A5CA0
    int32_t ProcessMessage(XuiMessage* message) override;           // 0x825A5AB0
    int32_t OnInit(const void* data) override;                      // 0x825A5D68, data is a ChallengeCountdownParams
    void OnDestroy() override;                                            // 0x825A6BC0
    void Update(float frameTime) override;                             // 0x825A75C8
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x825A6DB0

    uint8_t unkB1[0xF];
    void* elements[49] = {};   // 0xC0-0x180, its elements, named in OnInit by their Xbox offsets
    Leaderboard* leaderboard = nullptr; // 0x184, the 0x180 element's list, in state 4
    void* leaderboardErrorText = nullptr; // 0x188, "leaderboardErrorText"
    int32_t state;      // 0x18C, the state, 0 to 10
    float stepTimer;    // 0x190, the countdown's step timer
    int32_t unk194;     // 0x194, the params' rating, never read
    float resultsDelay; // 0x198
    uint8_t holdsAvatar = 0; // 0x19C, set while it holds the avatar's noInputCount up
    uint8_t resultsShowLeaderboard; // 0x19D, set while the results show the leaderboard
    uint8_t couldSaveReplay;        // 0x19E, whether saving a replay was last allowed
    uint8_t logIsEntering;          // 0x19F, set while the log comes in
    uint8_t logIsLeaving;           // 0x1A0, set while it goes out
    uint8_t logIsGone;              // 0x1A1, set once it's out
    uint8_t unk1A2[2];
    ModelInstance* logModel;          // 0x1A4, "transition_logmodel"
    AnimPlayer* logAnimPlayer;        // 0x1A8, its player
    Animation* logAnimation;          // 0x1AC, the playing animation
    AssetId logAppearAnim;            // 0x1B0, "transition_log_appear"
    AssetId logDisappearAnim;         // 0x1B4, "transition_log_disappear"
    int32_t leaderboardIsShown = 0;   // 0x1B8, set while the leaderboard shows
    int32_t leaderboardWasPicked = 0; // 0x1BC, set once the leaderboard was picked
    uint32_t resultsPage;    // 0x1C0, 0 the score, 1 to 3 the leaderboard's top, friends and own rows
    int32_t awardStep;       // 0x1C4, the award's step, 0 to 16
    float awardStepDelay;    // 0x1C8, the time till its next step
    int32_t skipsAwardWaits; // 0x1CC, set to skip the award's waits and sounds
    int32_t resultIsScore;   // 0x1D0, the params' isScore: clear for a time
    float result;            // 0x1D4, the params', the score or time
    int32_t bestResult;      // 0x1D8, the best, from the player's game counter
    int32_t bestRating;      // 0x1DC, the best's rating: 3 notes, 2 jiggy, 0 the time trophy, 4 none
    int32_t unk1E0;
    int32_t gameCounter;         // 0x1E4, the game counter named at the record's 0x218
    int32_t rewardCount;         // 0x1E8, the record's jiggyCount
    int32_t timeTrophiesAwarded; // 0x1EC, Player_AwardTimeTrophies's result
    float timeLimit;             // 0x1F0, the record's; when set, times show as what's left of it
    int32_t lowerIsBetter;       // 0x1F4, the record's
    int32_t awardDialog;         // 0x1F8, the award dialog it queued, or -1
    uint32_t notesFlag;          // 0x1FC, the record's normal flag
    uint32_t jiggyFlag;          // 0x200, its WorldChallenges_FindJiggyFlag flag
    uint32_t timeTrophyFlag;     // 0x204, its WorldChallenges_FindTrophyFlag flag
    float ratingIconWidth;       // 0x208, a best rating icon's width
    float ratingIconHeight;      // 0x20C, and height
    Profile* player;             // 0x210, the params'
    void (*endCallback)(GameWorld* world, Profile* player); // 0x214, the params' onDone
    GameWorld* world; // 0x218, the params' context
    int32_t showsMedals;           // 0x21C, the params' showsMedals
    int32_t endsByItself;     // 0x220, the params': set, it ends by itself once the timer runs out
    int32_t rating;           // 0x224, the params'
    int32_t awardsAreRunning; // 0x228, set while the awards run
    int32_t replaySaveState;  // 0x22C, the replay save: 1 saving, 2 failed, 3 saved
    float replaySaveTime;     // 0x230, Time_SinceStartup when the save started
    uint32_t savingBoxScene = kNoScene; // 0x234, the saving box's scene
    int32_t uploadStep;        // 0x238, the leaderboard upload's step, 0 to 5
    uint8_t uploadsReplay;     // 0x23C, set when the upload takes the replay
    uint8_t replayWasSent;     // 0x23D, set once the replay went
    uint8_t uploadStarted;     // 0x23E, set once step 5 started the upload
    uint8_t attachesBlueprint; // 0x23F, set to attach the player's blueprint
    uint8_t attachWasAnswered; // 0x240, set once the attach box was answered
    uint8_t unk241[3];
    void* replay;           // 0x244, the replay ReplaySave_BuildUploadBuffer built
    uint32_t replaySize;    // 0x248, its size
    void* blueprint;        // 0x24C, the blueprint to attach
    uint32_t blueprintSize; // 0x250, its size
    uint32_t albumScene = kNoScene; // 0x254, the replay album scene
    int32_t pickedAlbumEntry = -1; // 0x258, the album entry picked
    int32_t stateBeforeAlbum;  // 0x25C, the state to go back to from the album

    static constexpr uint32_t kNoScene = 0xFFFFFFFFu;
};

int32_t ChallengeCountdown_c_CreateInstance(void* object, void** instance); // 0x825A5A30
// Draws the log model over the viewport, putting back the device state it changed; the message stays unhandled.
int32_t ChallengeCountdown_c_RenderLogTransition(ChallengeCountdown* scene, int32_t* handled); // 0x825A7B58
// Clears depth and draws the model in passes 4 and 8 from eye toward target, 55 degrees across the viewport.
void ChallengeCountdown_c_DrawLogModel(ModelInstance* model, DrawContext* context, const Vec4& eye,
                                       const Vec4& target); // 0x825A8010
// Steps the log; once its animation is done it finishes coming in or going out. True while it moves.
bool ChallengeCountdown_c_UpdateLogTransition(ChallengeCountdown* scene, float dt); // 0x825A8340
bool ChallengeCountdown_c_PlayLogTransitionAnim(ChallengeCountdown* scene, const AssetId* anim); // 0x825A86F0
void ChallengeCountdown_c_LocalizeTexts(ChallengeCountdown* scene);                 // 0x825A87B0
void ChallengeCountdown_c_SetState(ChallengeCountdown* scene, int32_t state);       // 0x825A8AF0
bool ChallengeCountdown_c_AcceptAttachBlueprint(void* scene, Profile* owner); // 0x825A8E88
bool ChallengeCountdown_c_DeclineAttachBlueprint(void* scene, Profile* owner); // 0x825A8EA0
void Leaderboard_FormatUploadReplayText(void* data, std::u16string* text);          // 0x825A8EC0
void ChallengeCountdown_c_UpdateLeaderboardUpload(ChallengeCountdown* scene);       // 0x825A8F90
void ChallengeCountdown_c_HideResults(ChallengeCountdown* scene);                               // 0x825A9A78, hides the results
void ChallengeCountdown_c_StepAwards(ChallengeCountdown* scene, float dt);                   // 0x825A9C00
// Shows the save replay and storage prompts with enable, and hides the view replay one; remember keeps enable.
void ChallengeCountdown_c_EnableSaveReplay(ChallengeCountdown* scene, bool enable, bool remember); // 0x825AA5B0
void ChallengeCountdown_c_ShowScoresAndAwards(ChallengeCountdown* scene, bool show);          // 0x825AA6A8, the results
void ChallengeCountdown_c_ShowReplayPrompts(ChallengeCountdown* scene, bool show);                       // 0x825AA760, the replay prompts
void ChallengeCountdown_c_SetWinScreenState(ChallengeCountdown* scene, uint32_t state); // 0x825AA830
void ChallengeCountdown_c_OnReplayAlbumClosed(void* scene);                                               // 0x825AADB0
void ChallengeCountdown_c_OnReplaySaved(bool succeeded, void* scene);                   // 0x825AB020
// "<world> <act> - <challenge>", or without the act when the game's asset isn't in the world challenges.
void Challenge_FormatReplayTitle(char16_t* out); // 0x825AB060, 260 characters
