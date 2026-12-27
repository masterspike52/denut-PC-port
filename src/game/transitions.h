#pragma once

#include <cstdint>

#include "core/asset_id.h"

class AnimPlayer;
struct ModelInstance;
struct SpeechBubble;

// The jiggy wall and log transitions: their models, anim players and anims.
extern int32_t g_transitionHolds;         // holds on the transition; the last release restores it
extern int32_t g_previousTransitionHolds; // g_transitionHolds as Transitions_UpdateFade last took it
extern ModelInstance* g_jiggyWallModel;   // the jiggy wall
extern AnimPlayer* g_jiggyWallPlayer;     // its anim player
extern AssetId g_jiggyWallInAnim;         // "transition_jiggywall_into"
extern AssetId g_jiggyWallLoopAnim;       // "transition_jiggywall_loop"
extern AssetId g_jiggyWallOutAnim;        // "transition_jiggywall_outof"
extern AssetId g_logAppearAnim;           // "transition_log_appear"
extern AssetId g_logAppearSecondAnim;     // "transition_log_appear2"
extern AssetId g_logAppearThirdAnim;      // "transition_log_appear3"
extern AssetId g_logDisappearAnim;        // "transition_log_disappear"
extern void* g_jiggyWallInEvents;         // the jiggy wall into anim's events
extern void* g_jiggyWallOutEvents;        // the jiggy wall outof anim's events
extern void* g_jiggyWallLoopEvents;       // the jiggy wall loop anim's events
extern void* g_logAppearEvents;           // the log appear anim's events
extern void* g_logAppearSecondEvents;     // the log appear2 anim's events
extern void* g_logAppearThirdEvents;      // the log appear3 anim's events
extern void* g_logDisappearEvents;        // the log disappear anim's events
extern ModelInstance* g_logModel;         // the log
extern AnimPlayer* g_logPlayer;           // its anim player
extern ModelInstance* g_transitionModel;  // slot 0's model: the jiggy wall while it plays
class Animation;
extern AnimPlayer* g_transitionPlayer;         // slot 0's anim player
extern Animation* g_transitionAnim;            // slot 0's animation
extern void* g_transitionEvents;               // slot 0's events
extern Animation* g_logAnim;                   // slot 1's (the log's) animation
extern void* g_logEvents;                      // slot 1's events
extern int32_t g_transitionLogDone;            // set once the log has finished while the wall is in
extern int32_t g_loadingTipsShown;             // set once the LoadingTips scene is shown
extern void* g_transitionHoldCue;              // the hold cue's handle
extern uint8_t g_transitionFrameTexture[0x34]; // a D3D texture header over the large post-process buffer
extern int32_t g_transitionFrameCaptured;
void Game_util_helper_82559AA8(); // 0x82559AA8
struct DrawContext;
struct Vec4;
void Game_util_helper_82559790(ModelInstance* model, DrawContext* context, const Vec4& eye,
                               const Vec4& target); // 0x82559790
extern int32_t g_transitionIsLoading;
extern int32_t g_transitionIsColourFade; // picks Transitions_UpdateLog, and Game_util_82257990's colour fill
extern float g_transitionFade;
extern int32_t g_transitionCameIn;
extern int32_t g_transitionGoesOut;
extern int32_t g_transitionDone;
extern int32_t g_transitionShowsLog;
extern int32_t g_transitionHidesTips;   // Transitions_Begin's first argument
extern int32_t g_transitionScene;       // a scene id
extern float g_jiggyWallSpeed;          // Transitions_Begin sets it to 1
extern int32_t g_dropsNextTransition;   // drops the next Transitions_Begin hold at once
extern int32_t g_loadingTipsScene;      // the LoadingTips scene's id, or -1
extern uint8_t g_transitionAllowsLog;   // with g_transitionShowsLog, Game_util_82257990 draws g_logModel too
extern void* g_loadingTipsBaseClass;    // the XuiScene class, looked up with g_loadingTipsClass
extern void* g_loadingTipsClass;        // the LoadingTips class
extern uint8_t g_transitionDucksActive; // set while Music_ResolveCategories's five ducks are on
extern uint32_t g_limitedDuck;  // the duck ids: "Limited"
extern uint32_t g_ambienceDuck; // "ambience"
extern uint32_t g_cutsceneDuck; // "cutscene"
extern uint32_t g_taskDuck;     // "task"
extern uint32_t g_pickupsDuck;  // "pickups"

struct LoadingTips; // in loading_tips.h

extern int32_t g_usesMultiplayerTips; // set from the multiplayer front end's launch to the LoadingTips scene's end

void LoadingTips_NextTip(LoadingTips* tips); // 0x82565E50

void Transitions_Init();                  // 0x82558A80
void Transitions_FitFrameTexture(); // makes g_transitionFrameTexture as large as the picture
bool Game_IsLoading();                    // 0x82211508
bool Transitions_CoversPlay();            // port only: the loading screen shows over a game that goes on
bool Transitions_IsIdle();                // 0x821CA6B8
void Music_ResolveCategories();           // 0x8229AE20
void Transitions_RestoreAfterHold();      // 0x82558E88
void Transitions_Begin(int32_t hidesTips, int32_t isLoading); // 0x82558DC0
void Transitions_Update(float frameTime); // 0x821CA5B8
void Transitions_UpdateLog(float frameTime); // 0x82558F28
void Transitions_UpdateFade(float frameTime); // 0x82559010
struct AnimMixEvent;
void Transition_OnAnimEvent(const AnimMixEvent* event, int32_t index, float time, void* context,
                            int32_t phase);                                // 0x82559BE0
bool Transition_Step(float dt, int32_t index);                             // 0x825595F0
bool Transition_PlayAnimation(const AssetId* anim, void* events, int32_t mode, float fade,
                              int32_t index);                              // 0x825596B8
void Game_util_82257990();                // 0x82257990
