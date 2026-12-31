#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/app.h"
#include "game/camera.h"

struct Array;
struct DialogSceneView;
struct ModelInstance;
struct Profile;

// A player slot's info point view, 256 bytes apart on the Xbox.
struct InfoPointView
{
    Vec4 position;       // 0x00, the camera's position
    Vec4 rotation;       // 0x10, its rotation
    int32_t hasCamera;   // 0x20, set when the info point has a camera
    int32_t cameraAdded; // 0x24, set while InfoPointDisplay_Open has added it
    uint8_t unk28[8];
    Camera camera; // 0x30
};

struct Object;
struct GameWorld;
struct TextureRecord;
struct WorldPad;

// A badge over an object, 84 bytes on the Xbox.
struct ObjectHealthBadge
{
    Object* object;  // 0x00, the object it marks
    const TextureRecord* texture; // 0x04, its texture
    int32_t viewport;       // 0x08, the viewport whose camera sees it
    void* gaugeTextures[5]; // 0x0C, more assets it holds
    float gaugeSize;        // 0x20, its size, with isGauge set
    uint32_t pulses;        // 0x24, from the object's objMsgId_Object_GetHealth
    float distanceScale;    // 0x28, its scale by distance
    float alpha;            // 0x2C, its alpha
    float screenX;          // 0x30, its screen position
    float screenY;          // 0x34
    float health;           // 0x38, the object's health
    int32_t isOnScreen;     // 0x3C, set while it's on screen
    int32_t isGauge;        // 0x40, sizes it by gaugeSize in place of the texture
    float scale;            // 0x44
    float fade;             // 0x48, the fade, moving to targetFade
    float targetFade;       // 0x4C
    float fadeSpeed;        // 0x50, the fade's speed
};

// The badges, 28 bytes on the Xbox.
struct ObjectHealthBadges
{
    GameWorld* world;   // 0x00, the world
    InlineArray badges; // 0x04, ObjectHealthBadge
    int32_t isShown;    // 0x18
};

// A player's crosshair cursor, 24 bytes on the Xbox.
struct CrosshairCursor
{
    float x;         // 0x00, its screen position
    float y;         // 0x04
    float velocityX; // 0x08, its velocity
    float velocityY; // 0x0C
    int32_t isShown; // 0x10, set while it shows
    struct Entity* player; // 0x14, whose pad moves it
};

// What a level's display points to, made by LevelDisplay_Create; offsets are the Xbox's.
struct LevelDisplay
{
    GameWorld* world;                 // 0x00, the world
    ObjectHealthBadges* healthBadges; // 0x04
    Array* unlockedBlocks; // 0x08, ComponentInfoEntry entries Unlockables_UnlockBlockSet adds to
    InlineArray awardedVehicles;                   // 0x0C, 4-byte entries; non-empty, it opens the load-vehicle display
    InfoPointView infoPointViews[2]; // 0x20, one per player slot
    const TextureRecord* crosshairTexture; // 0x220, the crosshair texture
    float crosshairHalfWidth;  // 0x224, half its width, the cursors' margin
    float crosshairHalfHeight; // 0x228, half its height
    GameWorld* cursorWorld;             // 0x22C, the world
    CrosshairCursor cursors[2]; // 0x230, per player slot
};

LevelDisplay* LevelDisplay_Create(GameWorld* world); // 0x8255A340
// Steps the badges and cursors, and opens what the frame queued.
void LevelDisplay_Update(LevelDisplay* display, float frameTime); // 0x821CA708
// Moves each shown cursor by its pad's left stick within the screen less the margins.
void LevelDisplay_UpdateCursors(LevelDisplay* display, float frameTime); // 0x821CA838, given +0x220
// Fades the badge and places it on screen when its object is near enough to the viewport's camera.
void ObjectHealthBadge_Update(ObjectHealthBadges* badges, ObjectHealthBadge* badge,
                                float frameTime); // 0x825565D0

// Adds a badge over the object for the viewport, holding the assets.
void ObjectHealthBadges_Add(ObjectHealthBadges* badges, int32_t viewport, Object* object, int32_t sized,
                   const AssetId* texture, const AssetId* containerBack, const AssetId* containerFront, const AssetId* fluidColour, float size,
                   float fade, const AssetId* fluidSurface, const AssetId* bubble); // 0x825563A0
void ObjectHealthBadges_AddIconInAllViewports(ObjectHealthBadges* badges, Object* object, const AssetId* texture); // 0x82556318
void ObjectHealthBadges_Remove(ObjectHealthBadges* badges, Object* object);                         // 0x825564F8

void UIScene_PauseWorldOnTransitionIn(UIScene* scene); // 0x825CFE20, InfoPointDisplay's and HumbaShop's OnTransitionIn

// Moves the player's camera to the info point view when it has one, then opens the display and its button menu.
void InfoPointDisplay_Open(InfoPointView* views, Profile* player, int32_t infoPoint); // 0x82558270
// Hides the button menus, takes the info point camera away and closes the player's display.
void InfoPointDisplay_Close(InfoPointView* views, Profile* player); // 0x82558388

// An "infopoint_data" record, 76 bytes.
struct InfoPointRecord
{
    int32_t id;              // 0x00, the info point's id
    AssetId model;           // 0x04, the model the preview spins, or none
    AssetId locText;         // 0x08, its own loctext's section "dialog"; with none, "infopoint_loctext"'s "infopoint"
    char titleKey[32];       // 0x0C, the title's text key
    char descriptionKey[32]; // 0x2C, the description's
};

// The scene of class InfoPointDisplay_c (scene 60, vtable 0x8215CB60), 256 bytes on the Xbox: an info point's
// title, text, number and a spinning model. Offsets are the Xbox's.
struct InfoPointDisplay : UIScene
{
    InfoPointDisplay();
    ~InfoPointDisplay() override;                         // 0x825BE1D0, its deleting form 0x825BE180
    int32_t ProcessMessage(XuiMessage* message) override; // 0x825BE178, a jump to UIScene's
    int32_t OnInit(const void* data) override;            // 0x825BE240, data is the info point's id
    void Update(float frameTime) override;                   // 0x825BE5F8
    void OnTransitionIn() override;                       // UIScene_PauseWorldOnTransitionIn
    void OnTransitionedOut() override;                                  // 0x825BE5D8
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x825BE638

    uint8_t unkB1[0xF];
    void* titleText = nullptr;        // 0xC0, the "infoTitleText"
    void* descriptionText = nullptr;  // 0xC4, the "infoDescText"
    void* currentPointText = nullptr; // 0xC8, the "currentPointText"
    void* pointCountText = nullptr;   // 0xCC, the "numPointsText"
    void* slash = nullptr;            // 0xD0, the "slash"
    void* backButton = nullptr;       // 0xD4, the "backButton"
    void* continueButton = nullptr;   // 0xD8, the "continueButton"
    void* preview = nullptr;          // 0xDC, the "preview" the model shows in
    float modelAngles[3];             // 0xE0, the model's angles: a fixed tilt, then the spin
    ModelInstance* model = nullptr;       // 0xEC, the record's model
    DialogSceneView* modelView = nullptr; // 0xF0, its view in the preview
    int32_t infoPoint = 24;    // 0xF4, the info point's id
    uint8_t unkF8[8];
};

int32_t InfoPointDisplay_c_CreateInstance(void* object, void** instance); // 0x825BE0B8
