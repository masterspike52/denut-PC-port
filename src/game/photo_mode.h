#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/camera.h"

struct Entity;
struct GameWorld;
struct WorldPad;

// A level's photo mode, its 0x40 to 0x1D0; offsets in comments are the Xbox's.
struct PhotoMode
{
    uint8_t hasCamera; // 0x00, set while camera is added to viewport 0
    uint8_t unk01[0x4F];
    Camera camera; // 0x50, the free camera
    uint8_t unk11C[4];
    WorldPad* pad;    // 0x120, the pad that flies it
    int32_t state;    // 0x124, its state, 1 while flying; GameCallback44 and GameCallback45 do nothing while set
    void (*onExit)(); // 0x128, called on leaving
    uint8_t unk12C[4];
    Vec4 startPosition;   // 0x130, where the camera started; it stays within 30 of it
    int32_t justEntered;     // 0x140, set on entering, cleared by the next update
    uint8_t showsButtonMenu; // 0x144, state 1 shows the button menu while set
    uint8_t unk145[3];
    GameWorld* world; // 0x148, the world
    float zoomTimer; // 0x14C, state 2's zoom time left, from 1.2
    class ScreenBlurEffect* screenEffect; // 0x82113BD0, 0x150, the zoom's and the flash's screen effect
    float focalLengthBefore; // 0x154, the camera's before the zoom
    float focusDistance;     // 0x158, the eased distance to what the camera looks at
    float flash;             // 0x15C, the flash, from 1.3 down by 0.15 a step
    class D3DXBuffer* photoBuffer;     // 0x160, cleared by PhotoMode_Init; PhotoMode_Shutdown releases it by slot 2
    class D3DXBuffer* thumbnailBuffer; // 0x164, likewise
    int32_t albumScene;  // 0x168, a scene id, -1 from PhotoMode_Init
    int32_t savingBox;   // 0x16C, state 7's saving box, or -1
    int32_t messageBox;  // 0x170, states 10 and 11's message box, or -1
    int32_t pickedEntry; // 0x174, the entry the album scene picked to save over, -1 for none
    struct ScreenTextureQuad* viewfinderQuad; // 0x178, the "photo_viewfinder" quad, at the screen's centre
    struct ScreenTextureQuad* polaroidQuad;   // 0x17C, the "photo_polaroid" quad, 68% of the screen wide
    float enterTime;     // 0x180, Time_SinceStartup on entering
    float saveStartTime; // 0x184, Time_SinceStartup on entering state 7
    uint8_t isShutDown; // 0x188, set by PhotoMode_Shutdown; the album scene's callbacks then do nothing
    uint8_t unk189[7];
};

// The photo's quad, Game_RenderFrame_helper_82268A30's: each corner's clip space x and y, then its u and v.
// PhotoMode_Init fits x and y to the polaroid.
extern Vec4 g_photoQuad[4];

// Sets up the level's photo mode for the world: its quads, pad and free camera.
void PhotoMode_Init(PhotoMode* mode, GameWorld* world); // 0x825157A0
void PhotoMode_Shutdown(PhotoMode* mode);                        // 0x82515B20

struct Profile;

int32_t PhotoMode_Enter(PhotoMode* mode, Profile* player, void (*onExit)(), const void* key); // 0x82515C30, 1
// Steps photo mode: 1 flies the camera, 2 zooms, 3 grabs the frame, 4 shows it to save, 7 to 9 save.
void UsesStr_ReplayPhotoHideShow(PhotoMode* mode); // 0x82269D20
int32_t PhotoMode_Exit(PhotoMode* mode);           // 0x82515E28, 1
struct D3DTexture;
class D3DXBuffer;
// The texture as a JPEG, and as a PNG 90 wide; true once the thumbnail is made.
bool Group822E9860_82515F40(D3DTexture* texture, D3DXBuffer** photo, D3DXBuffer** thumbnail); // 0x82515F40
bool UsesStr_ReplayPhotoHideShow_helper_82516250(PhotoMode* mode, D3DTexture* texture, bool photo,
                                                 bool thumbnail); // 0x82516250
// The album scene's callbacks: closed after picking a slot to save over, closed, and the save's result.
void UsesStr_ReplayPhotoHideShow_callback(PhotoMode* mode); // 0x82516E20
void PhotoMode_OnSceneClosed(PhotoMode* mode);              // 0x82516EF0
void MultiRef_callback_82516F10(int32_t error, void* mode); // 0x82516F10
extern int32_t g_isPhotoAlbumOpen; // set while the photo album scene (30) is up
void PhotoMode_SetState(PhotoMode* mode, int32_t state);                    // 0x825163C0
struct EnclosedArea* Group8221A350_82516A48(PhotoMode* mode, Profile* player,
                                                      const void* key); // 0x82516A48, the starting group
void Group8221A350_82516800(PhotoMode* mode); // 0x82516800, flags the camera under water or outside its group
bool PhotoMode_OnErrorDismissed(void* mode, Profile* owner);                 // 0x82516F40
void UsesStr_ReplayPhotoHideShow_callback_82516F68(uintptr_t mode, Profile* profile); // 0x82516F68
bool PhotoMode_OnNoStorageDismissed(void* mode, Profile* owner);             // 0x82516F70
void WorldHook7_helper_82268538(PhotoMode* mode); // 0x82268538, flies the camera
void WorldHook7_helper_82516C30(PhotoMode* mode); // 0x82516C30, moves the camera out of anything it starts in
void WorldHook7_helper_825162F0(const Camera* camera, const float* move, float step, float speed,
                                Vec4* out); // 0x825162F0
void WorldHook7_helper_822BF848(GameWorld* world, Vec4* out, const Vec4& from, const Vec4& to,
                                float limit); // 0x822BF848
int32_t WorldHook7_helper_822BFAC0(GameWorld* world, const Entity* self, int32_t* behind, const Vec4& point,
                                   const Vec4& target); // 0x822BFAC0
