#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/app.h"
#include "game/camera.h"
#include "game/localization.h"

// The "showdowntownsettings_boggysgym" asset: each upgrade's prices, then Boggy's dialogs.
struct BoggysGymSettings
{
    float speedPrices[3];    // 0x00, speed's price at each level
    float strengthPrices[3]; // 0x0C, strength's
    float staminaPrices[3];  // 0x18, stamina's
    uint8_t unk24[8];
    AssetId leaveDialog;           // 0x2C, on leaving
    AssetId notEnoughNotesDialog;  // 0x30, when the notes fall short
    AssetId speedDialog;           // 0x34, the greeting, and speed's while it can be bought
    AssetId strengthDialog;        // 0x38, strength's while it can be bought
    AssetId staminaDialog;         // 0x3C, stamina's
    AssetId speedBoughtDialog;     // 0x40, once speed is bought
    AssetId strengthBoughtDialog;  // 0x44, strength
    AssetId staminaBoughtDialog;   // 0x48, stamina
    AssetId speedSoldOutDialog;    // 0x4C, once speed is sold out
    AssetId strengthSoldOutDialog; // 0x50, strength
    AssetId staminaSoldOutDialog;  // 0x54, stamina
};

// One upgrade's elements, 40 bytes on the Xbox; ids start "speed", "stamina" or "strength".
struct BoggysGymUpgrade
{
    void* cursor = nullptr;      // 0x00, "Cursor"
    void* indicatorsOff[3] = {}; // 0x04, "Indicator1Off" to "Indicator3Off"
    void* indicatorsOn[3] = {};  // 0x10, "Indicator1On" to "Indicator3On"
    void* soldOut = nullptr;     // 0x1C, "SoldOut"
    void* price = nullptr;       // 0x20, "Price"
    void* button = nullptr;      // 0x24, "Button"
};

// The BoggysGym_c scene (scene 33), 608 bytes on the Xbox: Boggy sells speed, stamina and strength.
// WorldLevel_OnUpdateEnd frames Boggy through it; offsets in comments are the Xbox's.
struct BoggysGym : UIScene
{
    BoggysGym();                                                   // 0x825CBEE0
    ~BoggysGym() override;                                         // 0x825CC018
    int32_t ProcessMessage(XuiMessage* message) override;          // 0x825CBEB8
    int32_t OnInit(const void* data) override;                     // 0x825CC0F8
    void Update(float frameTime) override;                            // 0x825CC780
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x825CC5A0

    uint8_t unkB1[0xF];
    void* titleText = nullptr;     // 0xC0, "titleText"
    void* strengthLabel = nullptr; // 0xC4, "strengthLabel"
    void* staminaLabel = nullptr;  // 0xC8, "staminaLabel"
    void* speedLabel = nullptr;    // 0xCC, "speedLabel"
    BoggysGymUpgrade upgrades[3];  // 0xD0, speed, stamina and strength
    void* backButton = nullptr;    // 0x148, "backButton"
    const BoggysGymSettings* settings; // 0x14C
    int32_t state;                 // 0x150, 0 idle, 1 waiting on a dialog, 2 leaving
    uint8_t unk154[0xC];
    Camera camera;         // 0x160, "BoggysGymCamera"
    int32_t needsFraming;  // 0x230, set while BoggysGym_FrameBoggy has yet to frame him
    LocTextReader texts{}; // 0x234, "showdowntown_loctext"'s "showdowntown" section
    int32_t buttonMenus;   // 0x258, the button menus it shows
    int32_t isLeaving = 0; // 0x25C, set once it's leaving: no more dialogs
};

extern int32_t g_minigameButtonMenus; // the button menus Boggy's gym and Trophy Thomas show, 64

int32_t BoggysGym_c_CreateInstance(void* object, void** instance);               // 0x825CBE38
int32_t BoggysGym_c_OnFocusMoved(BoggysGym* scene, void* source);                // 0x825CC618
void BoggysGym_c_PurchaseUpgrade(BoggysGym* scene, uint32_t kind);               // 0x825CC9D0
int32_t BoggysGym_c_QueueDialog(BoggysGym* scene, const AssetId* dialog);           // 0x825CCC40
void BoggysGym_c_SetState(BoggysGym* scene, int32_t mode);         // 0x825CCD28
void BoggysGym_c_UpdateUpgradeDisplay(BoggysGym* scene, uint32_t kind, int32_t level); // 0x825CCE18
void BoggysGym_c_SetLocalizedText(BoggysGym* scene);                             // 0x825CCF88
