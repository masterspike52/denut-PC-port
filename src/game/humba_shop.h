#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/app.h"
#include "game/localization.h"
#include "game/worlds.h"

struct Array;
struct Profile;
struct ComponentInfoEntry;

// An entry of a Humba shop tier's list, 0x90 bytes: what's sold and the flag buying it sets.
struct HumbaShopItem
{
    AssetId asset;         // 0x00, the blueprint, or the component's block
    char gameFlagName[64]; // 0x04, the game flag's name
    float price;          // 0x44, the price in notes
    LevelDialogHint hint; // 0x48, a component's entry copies it
};

// A tier of the Humba shop, 68 bytes: its list of HumbaShopItem and the game flag that opens it.
struct HumbaShopTier
{
    AssetId itemsAsset;      // 0x00, the list
    char unlockFlagName[64]; // 0x04
};

// The "showdowntownsettings_humbashop" asset: Humba's dialogs, then the component and blueprint tiers.
struct HumbaShopSettings
{
    AssetId greetingDialog;        // 0x00, the greeting
    AssetId leaveDialog;           // 0x04, on leaving
    AssetId notEnoughNotesDialog;  // 0x08, when the notes fall short
    AssetId noBlueprintsDialog;    // 0x0C, with no blueprints for sale
    AssetId noComponentsDialog;    // 0x10, with no components for sale
    AssetId blueprintBoughtDialog; // 0x14, once a blueprint is bought
    AssetId unk18;
    HumbaShopTier componentTiers[10]; // 0x1C, the components
    HumbaShopTier blueprintTiers[10]; // 0x2C4, the blueprints
};

// The HumbaShop_c scene (scene 36, vtable 0x8215FA38), 272 bytes on the Xbox: Humba sells blueprints and
// components. Offsets in comments are the Xbox's.
struct HumbaShop : UIScene
{
    HumbaShop();
    ~HumbaShop() override;                                         // 0x825CFAD8, its deleting form 0x825CFA88
    int32_t OnInit(const void* data) override;                     // 0x825CFB30
    void OnDestroy() override;                                           // 0x825CFCC8
    void Update(float frameTime) override;                            // 0x825CFD60
    void OnTransitionIn() override;                                // UIScene_PauseWorldOnTransitionIn
    void OnTransitionedOut() override;                                           // 0x825CFE80
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x825CFF28
    void* OnNavigate(void* target, void* from) override;                 // 0x825D0100

    uint8_t unkB1[0xF];
    void* optionsTitle = nullptr;       // 0xC0, "OptionsTitle"
    void* backButton = nullptr;         // 0xC4, "backButton"
    void* buyBlueprintButton = nullptr; // 0xC8, "BuyBlueprintBtn"
    void* buyComponentButton = nullptr; // 0xCC, "BuyComponentBtn"
    float inputDelay;                   // 0xD0, the time left before the buttons take presses
    int32_t restoresButtonMenus;        // 0xD4, set when a pick list closes: the button menus come back
    AssetId pickedBlueprint = 0;        // 0xD8, the blueprint picked
    uint32_t blueprintPrice;            // 0xDC, its price
    ComponentInfoEntry* pickedComponent; // 0xE0, the component picked
    LocTextReader texts{};     // 0xE4, "showdowntown_loctext"'s "showdowntown" section
    const HumbaShopSettings* settings = nullptr; // 0x108
    int32_t buttonMenus = 4094;     // 0x10C, the button menus it shows
};

int32_t HumbaShop_c_CreateInstance(void* object, void** instance); // 0x825CF9C8
void HumbaShop_c_ShowBuyBlueprintConfirm(HumbaShop* scene);          // 0x825D0148
void HumbaShop_c_ShowBuyComponentConfirm(HumbaShop* scene);          // 0x825D0238
void HumbaShop_c_PurchaseBlueprint(HumbaShop* scene, Profile* player); // 0x825D0320
void HumbaShop_c_SetLocalizedText(HumbaShop* scene);                 // 0x825D05D0
// Queues Humba's dialog when its asset is there; nonzero once queued.
int32_t HumbaShop_QueueDialog(HumbaShop* scene, const AssetId* dialog);     // 0x825D06F0
bool HumbaShop_c_HasBlueprintsForSale(HumbaShop* scene);             // 0x825D07E0
int32_t HumbaShop_c_CollectComponentsForSale(HumbaShop* scene, Array** components); // 0x825D0940
int32_t HumbaShop_c_OnBlueprintChosen(void* data, const uint32_t* blueprint, uint32_t price,
                                      int32_t closed); // 0x825D0B50
bool HumbaShop_c_OnBuyBlueprintConfirmed(void* data, Profile* player);  // 0x825D0BF0
bool HumbaShop_c_OnBuyBlueprintCancelled(void* data, Profile* player);  // 0x825D0C48
bool HumbaShop_c_OnBuyComponentConfirmed(void* data, Profile* player);  // 0x825D0C98
bool HumbaShop_c_OnBuyComponentCancelled(void* data, Profile* player);  // 0x825D0DA8
int32_t HumbaShop_c_OnComponentChosen(void* data, int32_t setting, ComponentInfoEntry* component,
                                      int32_t closed); // 0x825D0DF8
