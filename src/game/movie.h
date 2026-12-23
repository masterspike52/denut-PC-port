#pragma once

#include <cstdint>

#include "core/asset_id.h"

using MovieCallback = void (*)(void* context);

// A movie playing through an XMV player; 68 bytes on the Xbox.
struct Movie
{
    int32_t isStarting;   // 0x00, Movie_Start sets it, Movie_Destroy clears it
    int32_t isPlaying;    // 0x04
    int32_t isDrawnByXui; // 0x08, Movie_Create's argument
    int32_t shouldStop;   // 0x0C, stops playback when set
    float length;         // 0x10, Movie_Start sets it
    uint8_t unk14[4];
    void* player;           // 0x18, the XMV player
    int32_t displayX;       // 0x1C, to displayHeight: 0, 0, the display's width and height, handed to Movie_shared
    int32_t displayY;       // 0x20
    uint32_t displayWidth;  // 0x24
    uint32_t displayHeight; // 0x28
    MovieCallback callback1; // 0x2C, with callback1Context its context
    void* callback1Context;  // 0x30
    MovieCallback callback2; // 0x34, with callback2Context its context
    void* callback2Context;  // 0x38
    uint8_t unk3C[8];
};

extern Movie* g_introMovie; // the movie the intro thread is playing
extern int32_t g_notDrawingMovie; // 1 at start; ScriptCommand_shared_82393940 clears it around a movie's first call

// A level intro movie and its length.
struct LevelIntro
{
    AssetId movieAsset; // 0x00
    float length;       // 0x04, the length Movie_Start gives it
};
constexpr int32_t kLevelIntroCount = 6;
extern LevelIntro g_levelIntros[kLevelIntroCount];

void UsesStr_aid_xmv_banjox_levelintros_banjoland();  // 0x82CEFDA0
Movie* Movie_Create(int32_t drawnByXui);               // 0x82369FE8
int32_t Movie_Destroy(Movie* movie);                   // 0x8236A078
void* Movie_Start(Movie* movie, const AssetId* intro); // 0x8236A1D8, the player
void* Movie_OpenAndStart(Movie* movie, const AssetId* id); // 0x8236A0E0, the player or null
bool Movie_RenderFrame(Movie* movie, int32_t flags);        // 0x8236A2E0
