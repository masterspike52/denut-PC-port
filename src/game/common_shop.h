#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "game/app.h"
#include "game/camera.h"
#include "game/localization.h"
#include "game/xui_list.h"

struct Profile;

// The records of a shop asset, each {type, size} and its fields; type 0 ends the chain.
constexpr int32_t kCommonShopRecordEnd = 0;
constexpr int32_t kCommonShopRecordHeader = 1;
constexpr int32_t kCommonShopRecordMenu = 2;
constexpr int32_t kCommonShopRecordMenuEnd = 3;  // ends a menu's items
constexpr int32_t kCommonShopItemSubmenu = 4;
constexpr int32_t kCommonShopItemCounter = 5;
constexpr int32_t kCommonShopItemFlag = 6;
constexpr int32_t kCommonShopItemOnce = 7;
constexpr int32_t kCommonShopItemBribe = 8;
constexpr int32_t kCommonShopItemTime = 9;
constexpr int32_t kCommonShopRecordTimeDialogs = 10;
constexpr int32_t kCommonShopItemLevel = 11;
constexpr int32_t kCommonShopRecordCounterNeeded = 12;
constexpr int32_t kCommonShopRecordFlagNeeded = 13;
constexpr int32_t kCommonShopItemScript = 14;

struct CommonShopRecord
{
    int32_t type; // 0x00, the type
    int32_t size; // 0x04, the size, to the next record
};

// Type 1, the shop's settings.
struct CommonShopHeader
{
    int32_t unk00;
    int32_t unk04;
    int32_t shopkeeper;         // 0x08, the shopkeeper, as DialogCharacter_IndexFromName gives it
    AssetId tooFewNotesDialog;  // 0x0C, the dialog for too few notes
    AssetId timeBoughtDialog;   // 0x10, the dialog once time is bought
    AssetId timeDeclinedDialog; // 0x14, the dialog once time is turned down
    AssetId locText;            // 0x18, the loctext asset
    char locTextSection[44];    // 0x1C, its section
    int32_t showsNotes;         // 0x48, set to show the notes display
    uint8_t unk4C[4];
    AssetId greetingDialog;   // 0x50, the greeting dialog, or 0 to open at the menu
    AssetId bribeDialog;      // 0x54, the bribe dialog
    int32_t picksRandomMenus; // 0x58, set for menus picked at random, without going back
};
static_assert(offsetof(CommonShopHeader, picksRandomMenus) == 0x58);

// Type 2, a menu; its items follow it until a type 3.
struct CommonShopMenu
{
    int32_t type; // 0x00
    int32_t unk04;
    char name[41];         // 0x08, its name
    char titleKey[41];     // 0x31, its title key
    char subtitleKey[42];  // 0x5A, its subtitle key, empty for none
    AssetId openingDialog; // 0x84, a dialog played as it opens, or 0
};
static_assert(offsetof(CommonShopMenu, openingDialog) == 0x84);

// Type 4, opens another menu.
struct CommonShopSubmenu
{
    int32_t unk00;
    int32_t unk04;
    char menuName[41];       // 0x08, the menu's name
    char textKey[41];        // 0x31, the item's text key
    char neededFlag[66];     // 0x5A, a flag it needs, with neededProgress
    uint32_t neededProgress; // 0x9C, the presence counter it needs
};
static_assert(offsetof(CommonShopSubmenu, neededProgress) == 0x9C);

// Type 5, sets a flag that shows a counter.
struct CommonShopCounterItem
{
    int32_t unk00;
    int32_t unk04;
    char textKey[41];        // 0x08, the text key
    char counterName[64];    // 0x31, the counter shown
    char boughtFlag[64];     // 0x71, the flag bought
    char neededFlag[67];     // 0xB1, a flag it needs, with neededProgress
    uint32_t neededProgress; // 0xF4, the presence counter it needs
    uint32_t price;          // 0xF8, the price
    AssetId dialog;          // 0xFC, the dialog once bought or viewed
};
static_assert(offsetof(CommonShopCounterItem, dialog) == 0xFC);

// Type 6, sets a flag once paid for.
struct CommonShopFlagItem
{
    int32_t unk00;
    int32_t unk04;
    char textKey[41];        // 0x08, the text key
    char boughtFlag[64];     // 0x31, the flag bought
    char neededFlag[67];     // 0x71, a flag it needs, with neededProgress
    uint32_t neededProgress; // 0xB4, the presence counter it needs
    uint32_t price;          // 0xB8, the price, 0 for free
    AssetId dialog;          // 0xBC, the dialog once bought or picked
};
static_assert(offsetof(CommonShopFlagItem, dialog) == 0xBC);

// Type 7, bought once and taken off the menu.
struct CommonShopOnceItem
{
    int32_t unk00;
    int32_t unk04;
    char textKey[41];            // 0x08, the text key
    char boughtFlag[67];         // 0x31, the flag bought, which hides it
    uint32_t neededProgress;     // 0x74, the presence counter it needs
    uint32_t price;              // 0x78, the price
    AssetId focusDialog;         // 0x7C, the dialog as it's focused
    char firstPurchaseFlag[64];  // 0x80, a flag set after the first purchase
    AssetId firstPurchaseDialog; // 0xC0, the dialog of that first purchase
};
static_assert(offsetof(CommonShopOnceItem, firstPurchaseDialog) == 0xC0);

// Type 8, the bribe.
struct CommonShopBribeItem
{
    int32_t unk00;
    int32_t unk04;
    char textKey[44];    // 0x08, the text key
    uint32_t price;      // 0x34, the price
    int32_t bribe;       // 0x38, what the PikeletBribed message carries
    AssetId paidDialog;  // 0x3C, the dialog once paid
    AssetId focusDialog; // 0x40, the dialog as it's focused
};

// Types 9, 11 and 14: more time, a level to load, a script to run.
struct CommonShopValueItem
{
    int32_t unk00;
    int32_t unk04;
    char textKey[44]; // 0x08, the text key
    uint32_t actionArgument;   // 0x34, type 9's set to buy time; type 11's level, type 14's script
    uint8_t unk38[0x2C];
    uint32_t addedSeconds;  // 0x64, type 9's seconds added
};
static_assert(offsetof(CommonShopValueItem, addedSeconds) == 0x64);

// Type 10, the dialog for each time bought.
struct CommonShopTimeDialogs
{
    int32_t unk00;
    int32_t unk04;
    AssetId dialogs[5]; // 0x08
};

// Types 12 and 13, what the shop needs to open.
struct CommonShopRequirement
{
    int32_t unk00;
    int32_t unk04;
    char name[64];        // 0x08, the counter or flag
    uint32_t neededValue; // 0x48, the counter's least value; type 13 compares its high byte with the flag
    int32_t canBribe;     // 0x4C, set when a bribe gets past it
};
static_assert(offsetof(CommonShopRequirement, canBribe) == 0x4C);

constexpr int kCommonShopMaxItems = 64;
constexpr int kCommonShopMaxDepth = 4;

// A menu shown, one per depth.
struct CommonShopMenuState
{
    int32_t selectedItem;       // 0x00, the selected item
    int32_t topItem;            // 0x04, the top item
    int32_t itemCount;          // 0x08, how many items it lists
    const CommonShopMenu* menu; // 0x0C
};

// CommonShop_MenuList (vtable 0x8215F8E8), 1428 bytes on the Xbox: a shop menu's items. Offsets are the Xbox's.
struct CommonShop_MenuList : XuiClassList
{
    CommonShop_MenuList();
    ~CommonShop_MenuList() override;                     // 0x825CECC0, its deleting form
    int32_t HandleMessage(XuiMessage* message) override; // XuiClassList_HandleMessageAndCount
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x825CF340
    int32_t GetItemCount() override;                                       // 0x825CF688

    LocTextReader locText{};                        // 0x1C, the header's loctext
    const CommonShopRecord* items[kCommonShopMaxItems]; // 0x40, the items listed
    char16_t title[256];    // 0x140, the menu's title
    char16_t subtitle[256]; // 0x340, its subtitle
    CommonShopMenuState menuStates[kCommonShopMaxDepth]{}; // 0x540
    int32_t depth = -1;                          // 0x580, the depth, -1 before any menu
    const CommonShopRecord* shopAsset = nullptr; // 0x584, the shop asset
    const CommonShopMenu* firstMenu = nullptr;   // 0x588, its first menu
    const CommonShopHeader* header;              // 0x58C, its header
};

// The CommonShop scene (scene 75, vtable 0x8215F948), 592 bytes on the Xbox: a shop asset's menus, run by a
// shopkeeper's dialogs. Offsets in comments are the Xbox's.
struct CommonShop : UIScene
{
    CommonShop();                                                   // 0x825CD270
    int32_t ProcessMessage(XuiMessage* message) override;           // 0x825CD170
    int32_t OnInit(const void* data) override;                      // 0x825CD478, data is the shop asset's id
    void OnDestroy() override;                                            // 0x825CD318
    void Update(float frameTime) override;                             // 0x825CD770
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x825CDA48

    uint8_t unkB1[0xF];
    void* shopMenuList = nullptr;    // 0xC0, "shopMenuList"
    void* backButton = nullptr;      // 0xC4, "backButton"
    void* titleText = nullptr;       // 0xC8, "titleText"
    void* subtitleText = nullptr;    // 0xCC, "subtitleText"
    void* currentTimeText = nullptr; // 0xD0, "currentTime", in timeElement
    void* timeElement = nullptr;     // 0xD4, "time"
    void* background = nullptr;      // 0xD8, "backgroundCommonShop"
    void* cogs = nullptr;            // 0xDC, "cogs"
    LocTextReader locText{};         // 0xE0, the header's loctext
    uint8_t unk104[0xC];
    Camera camera;          // 0x110, "CommonShopCamera"
    uint8_t unk1DC[4];
    CommonShop_MenuList* menuList;           // 0x1E0, the shopMenuList's instance
    const CommonShopRecord* shopAsset = nullptr; // 0x1E4, the shop asset
    const CommonShopHeader* header;        // 0x1E8, its header
    int32_t needsFraming = 0;        // 0x1EC, set while CommonShop_FrameShopkeeper has yet to frame the shopkeeper
    int32_t closesAfterPurchase = 0; // 0x1F0, set once a purchase closes the shop
    int32_t requirementsMet;         // 0x1F4, set while every requirement is met
    AssetId shopkeeperDialogActor;   // 0x1F8, the shopkeeper's dialog actor asset
    int32_t shopkeeperType;          // 0x1FC, the shopkeeper's object type, the world entry framed
    Profile* player;                 // 0x200, the player
    int32_t state = 0;               // 0x204, 0 greeting, 1 bribe, 2 menu, 3 dialog, 4 time dialog, 5 closing, 6 closed
    int32_t itemDialog = -1;         // 0x208, the dialog the item queued
    uint32_t secondsBought = 0;      // 0x20C, the seconds bought
    int32_t timePurchaseCount = 0;   // 0x210, how many times time was bought; objective kind 39 takes as much off
    int32_t randomMenuCount;         // 0x214, how many random menus were shown
    int32_t randomMenusShown[4] = {-1, -1, -1, -1}; // 0x218, the random menus shown
    int32_t greetingDialog = -1;   // 0x228, the greeting dialog
    int32_t focusDialog = -1;      // 0x22C, the focused item's dialog; the Xbox's ctor leaves it unset
    int32_t bribeDialog = -1;      // 0x230, the bribe dialog; the Xbox's ctor leaves it unset
    int32_t canBribe;              // 0x234, the unmet requirement's, or 1 while all are met
    int32_t hasShownMenu;          // 0x238, set once the first menu is shown
    int32_t holdsNotesDisplay = 0; // 0x23C, set while it holds the notes display
    void* xButton = nullptr;       // 0x240, "xButton"
    AssetId levelToLoad = 0;       // 0x244, a level to load as it goes
    AssetId scriptToRun = 0;       // 0x248, a script to run as it goes
};

extern void* g_commonShopMenuListBaseClass; // XuiList, with g_commonShopMenuListClass
extern void* g_commonShopMenuListClass;     // the CommonShop_MenuList class
extern void* g_commonShopBaseClass;         // XuiScene, with g_commonShopClass
extern void* g_commonShopClass;             // the CommonShop class

int32_t CommonShop_CreateInstance(void* object, void** instance);          // 0x825CD0F0
int32_t CommonShop_MenuList_CreateInstance(void* object, void** instance); // 0x825CD198
void CommonShop_SetState(CommonShop* scene, int32_t state);               // 0x825CDBD0
// Queues the dialog into itemDialog.
void CommonShop_QueueItemDialog(CommonShop* scene, const AssetId* dialog); // 0x825CDF78
// Buys the selected item.
void CommonShop_BuySelectedItem(CommonShop* scene);                          // 0x825CDFF8
void CommonShop_SetTimeText(CommonShop* scene, uint32_t seconds);          // 0x825CE5A0
// Plays the type 10 dialog for the times bought and closes the shop.
void CommonShop_CloseWithTimeDialog(CommonShop* scene);                          // 0x825CE648
// The A button's label for the item.
const char* CommonShop_GetItemButtonLabel(CommonShop* scene, int32_t index);  // 0x825CE708
void CommonShop_ShowRandomMenu(CommonShop* scene);                         // 0x825CE8B8
void CommonShop_OpenMenu(CommonShop* scene, const char* menu);                   // 0x825CE990, null for the first
// The list's focus notify: labels the item and plays its focus dialog.
int32_t CommonShop_OnItemFocused(CommonShop* scene, const int32_t* data);  // 0x825CEB60
int32_t CommonShop_CheckRequirements(CommonShop* scene, const CommonShopRecord* asset); // 0x825CED38
void CommonShop_QueueDialogHidingBackground(CommonShop* scene, const AssetId* dialog, int32_t* id); // 0x825CEEB0
// Shows a menu not in used[0..count), at random, and adds it to used.
void CommonShop_MenuList_PushUnusedRandomMenu(CommonShop_MenuList* list, const int32_t* count, int32_t* used); // 0x825CEF50
void CommonShop_MenuList_PushMenuByName(CommonShop_MenuList* list, const char* name); // 0x825CF0D8
void CommonShop_MenuList_ShowMenu(CommonShop_MenuList* list, const CommonShopMenu* menu); // 0x825CF210
void CommonShop_MenuList_RemoveItem(CommonShop_MenuList* list, int32_t index); // 0x825CF5C0
// Whether the item is listed.
int32_t CommonShop_IsItemListed(const CommonShopRecord* item);  // 0x825CF6B0
void CommonShop_RegisterClasses();                                         // 0x825CF898
