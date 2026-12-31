#pragma once

#include <cstdint>
#include <deque>

#include "core/asset_id.h"
#include "core/inline_array.h"
#include "game/ingame_view.h"
#include "game/xui_list.h"

struct Array;
struct AssetIdList;
struct BundleRequest;
struct Profile;
struct GameWorld;

// The DLC vehicles the sns2 category offers, one per flag from 1261.
extern AssetId g_sns2Blueprints[7]; // 0x82CF22B8's

// A category of the load-vehicle display, 84 bytes on the Xbox.
struct LoadVehicleCategory
{
    AssetIdList* blueprints;    // 0x00, its vehicles' blueprints
    char nameKey[32];           // 0x04, its name's text key
    Array* prices;              // 0x24, each vehicle's price, int32 each
    Array* hints;               // 0x28, each vehicle's LevelDialogHint
    int32_t checksParts;        // 0x2C
    int32_t needsBlocks;        // 0x30
    int32_t needsConnected;     // 0x34, online without the UI manager's isInLobby
    int32_t isOnline;           // 0x38, online
    int32_t checksRestrictions; // 0x3C, offline in a multiplayer game
    int32_t needsSeat;          // 0x40
    int32_t reportsCorrupt;     // 0x44
    int32_t showsPrices;        // 0x48, shows the display's notesHeader
    int32_t givesOnlineAdvice;  // 0x4C
    int32_t showsHints;         // 0x50, set to hand the level the picked vehicle's dialog hint
};

// LoadVehicleDisplay_ListCategories_c (vtable 0x8215E1F8), 60 bytes on the Xbox; offsets in comments are the Xbox's.
struct LoadVehicleDisplay_ListCategories : XuiClassList
{
    LoadVehicleDisplay_ListCategories();                      // inline in its CreateInstance
    ~LoadVehicleDisplay_ListCategories() override;            // 0x825C6538, its deleting form 0x825C64E8
    int32_t HandleMessage(XuiMessage* message) override;      // XuiClassList_HandleMessageAndCount
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x825C65E8
    int32_t GetItemCount() override;                                  // 0x82CC58A8

    int32_t itemCount = 0;  // 0x1C, how many categories it lists
    InlineArray categories; // 0x20, LoadVehicleCategory entries
    Profile* player = nullptr; // 0x34, the player
    AssetId firstVehicle = 0;     // 0x38, the vehicle to pick first
};

// A vehicle of the vehicles list, 4152 bytes on the Xbox.
struct LoadVehicleDisplay_Vehicle
{
    int32_t needsSetup;        // 0x00, set while its item waits for its load to be filled in
    BundleRequest* request;    // 0x04, its blueprint's load
    int32_t canPick;           // 0x08, set while it may be picked
    char16_t name[0x800];      // 0x0C, its name
    float dialValues[5];       // 0x100C, the status dials' values
    int32_t blockCount;        // 0x1020, its blocks, the fifth dial's
    uint32_t blockBits;        // 0x1024, its blueprint's, for the multiplayer advice
    uint32_t warnings;         // 0x1028, problems it loads with anyway, as ShowVehicleProblemsDialog's bits
    uint32_t blockingProblems; // 0x102C, problems that stop it loading
    int32_t givesOnlineAdvice; // 0x1030, its category's: picking it online shows the multiplayer advice
    int32_t isCreateNew;       // 0x1034, set for the "create new" entry
};

// LoadVehicleDisplay_ListVehicles_c (vtable 0x8215E138), 160 bytes on the Xbox; offsets in comments are the Xbox's.
struct LoadVehicleDisplay_ListVehicles : XuiClassList
{
    LoadVehicleDisplay_ListVehicles();                        // inline in its CreateInstance
    ~LoadVehicleDisplay_ListVehicles() override;              // 0x825C54A8, its deleting form 0x825C5458
    int32_t HandleMessage(XuiMessage* message) override;      // XuiClassList_HandleMessageAndCount
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x825C56B0
    int32_t GetItemCount() override;                                  // 0x82CC58A8

    int32_t itemCount = 0;                          // 0x1C, how many vehicles it lists
    Profile* player = nullptr;                      // 0x20, the player
    LoadVehicleCategory category{};                 // 0x24, a copy of the open category
    LoadVehicleDisplay_Vehicle* vehicles = nullptr; // 0x78, one per vehicle
    AssetId firstVehicle = 0;                       // 0x7C, the vehicle to pick first
    std::deque<LoadVehicleDisplay_Vehicle*> queuedVehicles; // 0x80, the vehicles whose loads were queued, oldest first
};

// A block type of the components list, 12 bytes on the Xbox.
struct LoadVehicleComponent
{
    AssetId block; // 0x00, the block's asset
    int32_t count; // 0x04, how many the vehicle has
    int32_t order; // 0x08, its place in "vehicleBlockOrder", or -1
};

// LoadVehicleDisplay_ListComponents_c (vtable 0x8215E198), 56 bytes on the Xbox; offsets in comments are the Xbox's.
struct LoadVehicleDisplay_ListComponents : XuiClassList
{
    LoadVehicleDisplay_ListComponents();                      // inline in its CreateInstance
    ~LoadVehicleDisplay_ListComponents() override;            // 0x825C60D8, its deleting form 0x825C6088
    int32_t HandleMessage(XuiMessage* message) override;      // XuiClassList_HandleMessageAndCount
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x825C6128
    int32_t GetItemCount() override;                                  // 0x82CC58A8

    int32_t itemCount = 0;     // 0x1C, how many block types it lists
    InlineArray components;    // 0x20, LoadVehicleComponent entries
    Profile* player = nullptr; // 0x34, the player
};

// FrontendLoadVehicleDisplay_c (vtable 0x8215E0D8): the ingame display, scene 32.
struct FrontendLoadVehicleDisplay : IngameLoadVehicleDisplay
{
    FrontendLoadVehicleDisplay();           // inline in its CreateInstance
    ~FrontendLoadVehicleDisplay() override; // 0x825C3108, its deleting form 0x825C30B8
};

extern void* g_frontendLoadVehicleDisplayBaseClass; // 0x82E1075C, XuiScene, with g_frontendLoadVehicleDisplayClass
extern void* g_frontendLoadVehicleDisplayClass;     // 0x82E10760, FrontendLoadVehicleDisplay_c, in mp_menu.cpp
extern void* g_ingameLoadVehicleDisplayBaseClass;   // the cached XuiScene class
extern void* g_ingameLoadVehicleDisplayClass;       // IngameLoadVehicleDisplay_c
extern void* g_loadVehicleListCategoriesBaseClass;  // XuiList
extern void* g_loadVehicleListCategoriesClass;      // LoadVehicleDisplay_ListCategories_c
extern void* g_loadVehicleListComponentsBaseClass;  // XuiList
extern void* g_loadVehicleListComponentsClass;      // LoadVehicleDisplay_ListComponents_c
extern void* g_loadVehicleListVehiclesBaseClass;    // XuiList
extern void* g_loadVehicleListVehiclesClass;        // LoadVehicleDisplay_ListVehicles_c

int32_t LoadVehicleDisplay_ListVehicles_c_CreateInstance(void* object, void** instance);   // 0x825C2BE8
int32_t LoadVehicleDisplay_ListComponents_c_CreateInstance(void* object, void** instance); // 0x825C2D20
int32_t LoadVehicleDisplay_ListCategories_c_CreateInstance(void* object, void** instance); // 0x825C2E30
int32_t IngameLoadVehicleDisplay_c_CreateInstance(void* object, void** instance);          // 0x825C2F38
int32_t FrontendLoadVehicleDisplay_c_CreateInstance(void* object, void** instance);        // 0x825C2FC8
void LoadVehicleDisplay_ListVehicles_c_RegisterClasses();                                    // 0x825C7E20
LoadVehicleDisplay_ListVehicles* LoadVehicleDisplay_ListVehicles_c_FromHandle(void* object);     // 0x825C2B70
LoadVehicleDisplay_ListComponents* LoadVehicleDisplay_ListComponents_c_FromHandle(void* object); // 0x825C2CA8
LoadVehicleDisplay_ListCategories* LoadVehicleDisplay_ListCategories_c_FromHandle(void* object); // 0x825C2DB8
IngameLoadVehicleDisplay* IngameLoadVehicleDisplay_c_FromHandle(void* object);                   // 0x825C2EC0

// The slot after the player's highest saved blueprint's, or the first gap once that's past 1000; 0 without one.
uint32_t Profile_FindFreeBlueprintSlot(Profile* player); // 0x8254C3D0
int LoadVehicleComponent_CompareOrder(const void* a, const void* b); // 0x8254FA90, by order

// Shows the vehicle's name, number, dials, components and preview; a corrupt one gets the corrupt text.
void LoadVehicleDisplay_ShowVehicle(IngameLoadVehicleDisplay* display, uint32_t index); // 0x825C3FC0
void LoadVehicleDisplay_SetupFaceButtons(IngameLoadVehicleDisplay* display, Profile* player); // 0x825C42B8
// Back from the vehicles goes to the categories when there's more than one; otherwise the display closes.
void LoadVehicleDisplay_HandleBack(IngameLoadVehicleDisplay* display, Profile* player); // 0x825C3C30
// Refills the categories, reopening the open one when they're unchanged; whether there are any.
bool LoadVehicleDisplay_RefillCategories(IngameLoadVehicleDisplay* display, Profile* player); // 0x825C4828
// Swaps each dial title's text, a key, for its "editordisplay_" ingame text.
void IngameLoadVehicleDisplay_c_SetLocalizedLabels(IngameLoadVehicleDisplay* display); // 0x825C4C08
void IngameLoadVehicleDisplay_c_ReturnToCategories(IngameLoadVehicleDisplay* display); // 0x825C4F78
// Swaps the components list and the dials while the vehicles or components are focused, or when force is set.
void IngameLoadVehicleDisplay_c_ToggleComponentList(IngameLoadVehicleDisplay* display, int32_t force); // 0x825C5040
// Queues the dialog listing the vehicle's problems: those it loads with when loads is set, else those that stop it.
void IngameLoadVehicleDisplay_c_ShowVehicleProblemsDialog(IngameLoadVehicleDisplay* display,
                                                          const LoadVehicleDisplay_Vehicle* vehicle,
                                                          bool loads); // 0x825C5140
// The component info scene's callback: the face buttons come back.
int32_t LoadVehicleDisplay_OnComponentInfoClosed(void* display, int32_t setting, ComponentInfoEntry* component,
                            int32_t closed); // 0x825C7DC8
// Offline or without the UI manager's isInLobby, queues the advice on the kinds of vehicle the multiplayer game wants
// that the blueprint's bits don't show.
void LoadVehicleDisplay_ShowMultiplayerAdvice(GameWorld* world, Profile* player,
                                             uint32_t vehicleBits); // 0x824E8018
// The vehicle's blueprint id, and while prices show its price.
void LoadVehicleDisplay_ListVehicles_c_GetEntry(const LoadVehicleDisplay_ListVehicles* list, uint32_t index,
                                                AssetId* blueprint, int32_t* price); // 0x825C5628
// Fills a loaded vehicle's item: its name, dials, problems and icon, and while prices show its price.
void LoadVehicleDisplay_ListVehicles_c_SetupItem(LoadVehicleDisplay_ListVehicles* list, uint32_t index,
                                                 GameListItem* item); // 0x825C5958
// Starts the vehicle's load, letting the oldest of more than ten queued go first.
void LoadVehicleDisplay_ListVehicles_c_QueueEntryLoad(LoadVehicleDisplay_ListVehicles* list,
                                                      LoadVehicleDisplay_Vehicle* vehicle); // 0x825C5F00
// The lists' notify: tracks the focused list, and on the vehicles list shows the current vehicle once it's loaded.
int32_t LoadVehicleDisplay_OnSelectionMoved(IngameLoadVehicleDisplay* display, void* source, int32_t unk,
                                int32_t* handled); // 0x825C4480
// Refills the display for its mode; false, letting go of the preview, when the focused vehicles list is empty, else
// whether there are categories.
bool LoadVehicleDisplay_RefillAfterDelete(IngameLoadVehicleDisplay* display); // 0x825C4750
// Titles the display for the mode (0 load to 6 send) and fills its categories.
void IngameLoadVehicleDisplay_c_SetMenuMode(IngameLoadVehicleDisplay* display, uint32_t mode, const uint32_t* selectedBlueprint,
                                            int32_t saveSize); // 0x825C48D0
// The Xbox passes the five floats before the int.
void IngameLoadVehicleDisplay_c_SetStatusDials(IngameLoadVehicleDisplay* display, float power, float fuel, float ammo,
                                               float weight, float strength, int32_t blockCount); // 0x825C4AA8
void IngameLoadVehicleDisplay_c_OpenCategory(IngameLoadVehicleDisplay* display, int32_t index); // 0x825C4DF8
// Lights the preview's blocks of the current component type.
void LoadVehicleDisplay_HighlightComponent(IngameLoadVehicleDisplay* display); // 0x825C5338
void LoadVehicleDisplay_ListVehicles_c_FreeEntries(LoadVehicleDisplay_ListVehicles* list); // 0x825C5548
// Lists the category's vehicles; the index of the one to pick, or -1.
int32_t LoadVehicleDisplay_ListVehicles_c_SetCategory(LoadVehicleDisplay_ListVehicles* list,
                                                      const LoadVehicleCategory* category, Profile* player,
                                                      const AssetId* select); // 0x825C5D98
// Lists the blueprint's block types by "vehicleBlockOrder", with how many of each.
void LoadVehicleDisplay_ListComponents_c_BuildFromVehicle(LoadVehicleDisplay_ListComponents* list,
                                                          const AssetId* blueprint, Profile* player); // 0x825C6270
// Fills the categories for the mode and drops the empty ones; how many are left.
int32_t LoadVehicleDisplay_ListCategories_c_Populate(LoadVehicleDisplay_ListCategories* list, uint32_t mode,
                                                     Profile* player, const AssetId* select); // 0x825C66A0
void LoadVehicleDisplay_ListCategories_c_AddBuyCategory(LoadVehicleDisplay_ListCategories* list); // 0x825C6908
void LoadVehicleDisplay_ListCategories_c_AddLoadCategories(LoadVehicleDisplay_ListCategories* list); // 0x825C6B60
void LoadVehicleDisplay_ListCategories_c_AddTemplatesCategory(LoadVehicleDisplay_ListCategories* list); // 0x825C75F8
void LoadVehicleDisplay_ListCategories_c_AddE3Category(LoadVehicleDisplay_ListCategories* list); // 0x825C77F0
void LoadVehicleDisplay_ListCategories_c_AddSaveCategory(LoadVehicleDisplay_ListCategories* list); // 0x825C78D8
void LoadVehicleDisplay_ListCategories_c_AddDeleteCategory(LoadVehicleDisplay_ListCategories* list); // 0x825C7AF0
void LoadVehicleDisplay_ListCategories_c_AddSendCategory(LoadVehicleDisplay_ListCategories* list); // 0x825C7BE8
void LoadVehicleDisplay_ListCategories_c_AddAwardedCategory(LoadVehicleDisplay_ListCategories* list); // 0x825C7CE8
