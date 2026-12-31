#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/app.h"
#include "game/xui_list.h"

struct PitStopGarage;
struct Profile;

constexpr int kGaragePaintsFrameCount = 13;

// The GaragePaintsDisplay_c scene (scene 62, vtable 0x8215C130), 304 bytes on the Xbox; offsets in comments are the
// Xbox's. It opens with a GarageDisplayParams.
struct GaragePaintsDisplay : UIScene
{
    GaragePaintsDisplay() : UIScene(62) {}
    ~GaragePaintsDisplay() override = default;                      // 0x825B9D78, its deleting form
    int32_t ProcessMessage(XuiMessage* message) override;           // 0x825B9C88
    int32_t OnInit(const void* data) override;                      // 0x825B9DD0
    void Update(float frameTime) override;                             // 0x825B9ED0
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x825B9FB8

    uint8_t unkB1[0xC0 - 0xB1];
    void* coloursListTitle = nullptr; // 0xC0, "PaintsColoursListTitle"
    void* coloursList = nullptr;      // 0xC4, "PaintsColoursList", a GaragePaintsDisplay_ListColours
    void* backButton = nullptr;       // 0xC8, "backButton"
    int32_t displayState;             // 0xCC, the display's state: 0 hidden, 1 coming in, 2 shown, 3 going out
    int32_t nextStartFrame;           // 0xD0, the named frame to play from next, 13 for none
    int32_t nextEndFrame;             // 0xD4, and to
    int32_t nextGoesOut;              // 0xD8, set when those frames take the display out
    int32_t pickState;                // 0xDC, the colour pick's state: 1 hiding, 2 hidden, 3 showing again
    float buttonDelay;                // 0xE0, counts down from 0.5 once it's in; the buttons wait for it
    PitStopGarage* garage;               // 0xE4, the garage
    Profile* player;                  // 0xE8, the player
    uint32_t focusedColour;           // 0xEC, the colour of the paint last moved onto
    int32_t foundFrames = 0;          // 0xF0, set once every named frame was found
    int32_t frames[kGaragePaintsFrameCount]; // 0xF4, the named frames
    uint8_t unk128[8];
};

// The GaragePaintsDisplay_ListColours_c list (vtable 0x8215C190), 36 bytes on the Xbox; offsets in comments are the
// Xbox's.
struct GaragePaintsDisplay_ListColours : XuiClassList
{
    ~GaragePaintsDisplay_ListColours() override;              // 0x825BA6A0, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;      // XuiClassList_HandleMessageAndCount
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x825BA700
    int32_t GetItemCount() override;                                  // the shared 0x82CC58B0: itemCount

    PitStopGarage* garage = nullptr; // 0x1C, the garage
    int32_t itemCount = 0;        // 0x20, the item count
};

// One of the garage's paintSets paints; only the fields read here.
struct GaragePaint
{
    char textKey[0x20];  // 0x00, its text key
    AssetId swatchImage; // 0x20, its swatch image
    uint32_t colour;     // 0x24, its colour
};

int32_t GaragePaintsDisplay_c_CreateInstance(void* object, void** instance);             // 0x825B9BC0
int32_t GaragePaintsDisplay_ListColours_c_CreateInstance(void* object, void** instance); // 0x825B9CB8
// Takes a focus move; moving onto a paint shows it in the previewer.
int32_t GaragePaintsDisplay_c_OnFocusMoved(GaragePaintsDisplay* scene, void* source, const int32_t* handled); // 0x825BA1D0
void GaragePaintsDisplay_c_FillColourList(GaragePaintsDisplay* scene);                    // 0x825BA328
void GaragePaintsDisplay_c_UpdateTransitions(GaragePaintsDisplay* scene, const char16_t* frame); // 0x825BA4C8
void GaragePaintsDisplay_c_RegisterClasses();                                             // 0x825BA7C0
