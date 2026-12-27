#pragma once

#include <cstdint>
#include <functional>

struct App;

extern int32_t g_backgroundSkipsColourClear; // one of the conditions for Game_RenderFrame's 48 or 63
extern int32_t g_keepAliveBlockCount;
extern int32_t g_isKeepAliveRunning; // set while LoadingScreen_KeepAlive runs
extern int32_t g_loadingScreenReady; // 0x82E18114
extern volatile int32_t g_mainThreadOwnsDevice; // polled by the present-forever loop
extern uint8_t g_discReadFailed; // when set, the keep-alive only presents, forever
extern int32_t g_klungoPongScenes;
extern App* g_app;
extern uint8_t g_isUpdatingUi; // guards LoadingScreen_PumpUi against reentry
extern int32_t g_isStartingTransition;
extern uint8_t g_isUpdatingTransitions;

// 0x8220B5E8. Draws the loading screen's pictures that are due while the main thread loads.
void LoadingScreen_KeepAlive();
bool LoadingScreen_ShouldPump(); // 0x822846C8

// Port only: while the jiggy wall covers the screen, its pictures are drawn a while before they're shown, so that it
// moves on however long a step of loading takes. Only they move it on then.
bool LoadingScreen_RunsAhead();
bool LoadingScreen_HasTime(uint32_t milliseconds); // until its next picture has to be drawn, or as long as there can be
void LoadingScreen_FinishAhead(); // leaves out all but the next few, for the game's own frames to go on from there
void LoadingScreen_PlayCue(uint32_t cue, uint32_t workspace); // when the picture that's being drawn is shown

// Does work that takes longer than a frame. While a loading screen shows, another thread does it and the screen moves on.
void LoadingScreen_RunBeside(const std::function<void()>& work);
