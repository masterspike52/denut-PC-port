#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/camera.h"
#include "game/klungo_ticks.h"
#include "game/scene_control.h"
#include "game/worlds.h"

struct EntitySceneControlBanjoXKlungosArcade;
struct KlungosDLC;
struct TextureAsset;

// Type 255: a game of pong drawn over the whole screen. 224 bytes on the Xbox.
struct EntitySceneControlBanjoXKlungoPong : SceneControlObj
{
    // One side's paddle, 44 bytes.
    struct Paddle
    {
        float x;            // 0x00, its x
        float y;            // 0x04, its y
        float scoreX;       // 0x08, the score's x
        float scoreY;       // 0x0C, the score's y
        float stickX;       // 0x10, the stick's x
        float stickY;       // 0x14, the stick's y
        float speed;        // 0x18, its speed
        float halfHeight;   // 0x1C, half its height
        int32_t blockCount; // 0x20, the blocks it's drawn with
        int32_t score;      // 0x24, its score
        int32_t isComputer; // 0x28, set while the computer plays it
        float yBefore;      // port-only, where it was a tick ago
    };

    Paddle paddles[2];         // 0x70
    float ballX;               // 0xC8, the ball's x
    float ballY;               // 0xCC, its y
    float ballDirectionX;      // 0xD0, its direction's x
    float ballDirectionY;      // 0xD4, its direction's y
    float ballSpeed;           // 0xD8, its speed
    int32_t movingPaddleCount; // 0xDC, how many paddles move
    // Port-only from here: the ticks, and where the ball was before the last one.
    KlungoTicks ticks;
    float ballXBefore;
    float ballYBefore;
};

void EntitySceneControlBanjoXKlungoPong_GetSize(ObjectSizes* sizes);                            // 0x82447980
int32_t EntitySceneControlBanjoXKlungoPong_Init(Object* object, const ObjCreateParams* params); // 0x82447A28
void EntitySceneControlBanjoXKlungoPong_Slot5(Object* object, GameWorld* world, float frameTime); // 0x82447AF0
void EntitySceneControlBanjoXKlungoPong_UpdateBall(EntitySceneControlBanjoXKlungoPong* self);   // 0x82447CA8
void EntitySceneControlBanjoXKlungoPong_ResetBall(EntitySceneControlBanjoXKlungoPong* self);    // 0x82447EF0
void EntitySceneControlBanjoXKlungoPong_Slot7(Object* object, const RenderFrameMessage* message); // 0x82447FE0
void EntitySceneControlBanjoXKlungoPong_HandleMessage(Object* object, void* message);           // 0x82447FE8
void EntitySceneControlBanjoXKlungoPong_Draw(EntitySceneControlBanjoXKlungoPong* self);         // 0x82448020
// Clears the screen and sets the device up for the blocks.
void EntitySceneControlBanjoXKlungoPong_BeginDraw(EntitySceneControlBanjoXKlungoPong* self);    // 0x824481E0
// Draws a white 32 by 32 block around a point.
void EntitySceneControlBanjoXKlungoPong_GetClass_callback_helper_824484E0(const float* centre); // 0x824484E0
const ObjectClass* EntitySceneControlBanjoXKlungoPong_GetClass();                               // 0x82447998

// Types 256 and 257: the Klungo's Arcade machine and the DLC's, each running its game. 336 bytes on the Xbox.
struct EntitySceneControlBanjoXKlungosArcadeObject : SceneControlObj
{
    TextureAsset* spriteSheet; // 0x70, the sprite sheet
    union
    {
        EntitySceneControlBanjoXKlungosArcade* arcade; // 0x74, type 256's game
        KlungosDLC* dlc;                               // 0x74, type 257's
    } game;                                            // 0x74
    Camera arcadeCamera; // 0x80, "KlungoArcadeCam"
};
struct EntitySceneControlBanjoXKlungosArcadeParams : SceneControlObjParams
{
    AssetId spriteSheet;     // 0xA4, the sprite sheet
    uint32_t levelWonDialog; // 0xA8, the dialog a won level queues
    uint32_t crashDialog;    // 0xAC, the dialog a crash queues
    int32_t crashOdds;       // 0xB0, one in this many ticks crashes
    float crashOddsScale;    // 0xB4, what that's multiplied by after a crash
    float crashDialogDelay;  // 0xB8, the time from a crash to its dialog
    int32_t levelNotes[5];   // 0xBC, the notes each level awards
    float minThrowSeconds;   // 0xD0, the last level's throws' shortest wait
    float maxThrowSeconds;   // 0xD4, and the longest
    float projectileSpeed;   // 0xD8, their speed
    uint32_t cues[13]; // 0xDC, the game's
};
static_assert(sizeof(EntitySceneControlBanjoXKlungosArcadeParams) == 0x110);
struct EntitySceneControlBanjoXKlungosDLCParams : SceneControlObjParams
{
    AssetId spriteSheet; // 0xA4, the sprite sheet
    AssetId levels[8];   // 0xA8, the levels
    uint32_t dialogs[4]; // 0xC8, the dialogs
    uint32_t cues[21];   // 0xD8, the cues
};
static_assert(sizeof(EntitySceneControlBanjoXKlungosDLCParams) == 0x12C);

void EntitySceneControlBanjoXKlungosArcade_GetSize(ObjectSizes* sizes);                            // 0x82448598
int32_t EntitySceneControlBanjoXKlungosArcade_Init(Object* object, const ObjCreateParams* params); // 0x82448640
void EntitySceneControlBanjoXKlungosArcade_Destroy(Object* object);                                // 0x82448758
void EntitySceneControlBanjoXKlungosArcade_Slot5(Object* object, GameWorld* world, float frameTime); // 0x824487B8
void EntitySceneControlBanjoXKlungosArcade_Slot7(Object* object, const RenderFrameMessage* message); // 0x82448880
// Both machines': the world's groups are held while one is played.
void EntitySceneControlBanjoXKlungosArcade_HandleMessage(Object* object, void* message);           // 0x8244DB28
const ObjectClass* EntitySceneControlBanjoXKlungosArcade_GetClass();                               // 0x824485B0

void EntitySceneControlBanjoXKlungosDLC_GetSize(ObjectSizes* sizes);                            // 0x8244D740
int32_t EntitySceneControlBanjoXKlungosDLC_Init(Object* object, const ObjCreateParams* params); // 0x8244D7E8
void EntitySceneControlBanjoXKlungosDLC_Destroy(Object* object);                                // 0x8244D968
void EntitySceneControlBanjoXKlungosDLC_Slot5(Object* object, GameWorld* world, float frameTime); // 0x8244D9C0
void EntitySceneControlBanjoXKlungosDLC_Slot7(Object* object, const RenderFrameMessage* message); // 0x8244DAA0
const ObjectClass* EntitySceneControlBanjoXKlungosDLC_GetClass();                               // 0x8244D758
