#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/app.h"
#include "game/localization.h"
#include "game/xui_list.h"

struct DialogSceneView;
struct Entity;
struct ModelInstance;
struct Profile;
struct VehicleBlock;

// An entry of the component list, 112 bytes on the Xbox: one of a block's buttonEntries on the player's ride.
struct ComponentEntry
{
    VehicleBlock* block = nullptr; // 0x00, the block
    uint32_t blockEntry = 0;       // 0x04, its buttonEntries entry
    int32_t itemIndex = 0;         // 0x08, its list item, once sorted
    uint32_t assignedButtons = 0;  // 0x0C, the buttons it's assigned to: 0x1000, 0x2000 and 0x4000
    float modelAngles[3] = {};     // 0x10, the preview model's turn; the second spins
    uint8_t unk1C[0x14] = {};
    void* itemButtons[3] = {};                   // 0x30, its item's a, b and x button instances
    uint8_t unk3C[4] = {};
    ModelInstance* model = nullptr; // 0x40, the preview model
    float modelRadius = 0.0f;       // 0x44, its bounds' radius
    uint8_t unk48[8] = {};
    Vec4 modelCentre{};                   // 0x50, its bounds' centre
    DialogSceneView* modelView = nullptr; // 0x60, the camera on its item's "blockPreview", Mem_Alloc'd
    uint8_t unk64[0xC] = {};
};

// The "ComponentSelection_ListComponents" list (vtable 0x8214C678), 64 bytes on the Xbox: the blocks of the
// player's ride that the face buttons can work. Offsets are the Xbox's.
struct ComponentSelection_ListComponents : XuiClassList
{
    ComponentSelection_ListComponents(); // 0x8255EF90's construction
    ~ComponentSelection_ListComponents() override; // 0x8255F868, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x8255FBD0
    int32_t GetItemCount() override;                                         // 0x82CC58A8

    ComponentEntry* Entry(int32_t index) const;

    int32_t itemCount = 0;            // 0x1C, the entry count
    Array* entries = nullptr;         // 0x20, the ComponentEntry entries
    AssetId assignedIcons[3] = {};    // 0x24, per button 0x1000, 0x2000 and 0x4000: the assigned block's icon
    uint32_t assignedEntries[3] = {}; // 0x30, and its entry
    int32_t shownTopItem = -1;        // 0x3C, the top item the items' visuals were set up for
};

// The ComponentSelection scene (scene 29, vtable 0x8214C6D8), 288 bytes on the Xbox: assigns the ride's blocks to
// the face buttons. Offsets are the Xbox's.
struct ComponentSelection : UIScene
{
    ComponentSelection(); // 0x8255EE18's construction
    ~ComponentSelection() override; // 0x8255F038, its deleting form
    int32_t ProcessMessage(XuiMessage* message) override; // 0x8255EEE8
    int32_t OnInit(const void* data) override;            // 0x8255F0B8
    void OnDestroy() override;                                  // 0x8255F468
    void Update(float frameTime) override;                   // 0x8255F4F0
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x8255F4F8

    uint8_t unkB1[0xF];
    void* titleText = nullptr;     // 0xC0, "titleText"
    void* titleIcon = nullptr;     // 0xC4, "titleIcon"
    void* iconAsset = nullptr;     // 0xC8, the selected block's icon asset
    void* backButton = nullptr;    // 0xCC, "backButton"
    void* aButton = nullptr;       // 0xD0, "aButton"
    void* bButton = nullptr;       // 0xD4, "bButton"
    void* xButton = nullptr;       // 0xD8, "xButton"
    void* componentList = nullptr; // 0xDC, "componentList"
    LocTextReader locText{};       // 0xE0, "frontend_loctext"'s "frontend" section
    void* iconTexture = nullptr;   // 0x104, iconAsset's XUI texture
    int32_t canAssign = 0;         // 0x108, set while the avatar's seat lets it assign buttons
    uint32_t buttonBar = 0;        // 0x10C, the button bar scene it opened
    uint32_t hiddenButtonBar = 0;  // 0x110, the button bar its data named, hidden while it's up
    ComponentSelection_ListComponents* listInstance = nullptr; // 0x114
    uint8_t unk118 = 0;      // 0x118
    uint8_t unk119[3];
    int32_t unk11C = 0;      // 0x11C
};

extern void* g_componentSelectionClass;         // the ComponentSelection class
extern void* g_componentSelectionBaseClass;     // the XuiScene class, with it
extern void* g_componentSelectionListClass;     // the ComponentSelection_ListComponents class
extern void* g_componentSelectionListBaseClass; // the XuiList class, with it

int32_t ComponentSelection_CreateInstance(void* object, void** instance);                   // 0x8255EE18
int32_t ComponentSelection_ListComponents_CreateInstance(void* object, void** instance);    // 0x8255EF90
void ComponentSelection_RefreshSelectedInfo(ComponentSelection* scene);                     // 0x8255F650
void ComponentSelection_UpdateAssignPrompts(ComponentSelection* scene);                     // 0x8255F790
int32_t ComponentSelection_PopulateList(ComponentSelection_ListComponents* list, Profile* owner); // 0x8255F910
// Adds an entry per buttonEntries entry of the block that the list doesn't have yet.
void ComponentSelection_AddComponentEntries(ComponentSelection_ListComponents* list, VehicleBlock* block,
                                            Entity* ride); // 0x8255FA80
// Takes the button off the entry, or gives it the button after taking it off whichever entry had it.
void ComponentSelection_ToggleAssignment(ComponentSelection_ListComponents* list, int32_t index,
                                         uint32_t button); // 0x8255FC70
void ComponentSelection_SetupItemVisual(ComponentSelection_ListComponents* list, ComponentEntry* entry); // 0x8255FE70
void ComponentSelection_UpdateVisibleItems(ComponentSelection_ListComponents* list, float frameTime); // 0x82560040
bool ComponentEntry_Equals(const ComponentEntry* entry, const ComponentEntry* key); // 0x825602E0
int ComponentEntry_CompareByName(const void* a, const void* b);                    // 0x82560338
void ComponentSelection_RegisterClasses();                                         // 0x82560378
