#pragma once

#include <cstdint>

#include "core/inline_array.h"
#include "game/app.h"
#include "game/ingame_view.h"
#include "game/xui_list.h"

struct Array;
struct ComponentInfoSetting;
struct DialogSceneView;
struct ModelInstance;
struct Profile;
struct GarageBlockAsset;
struct ComponentInfoEntry;

// A block property the categories list shows, 68 bytes: the property and its two text keys.
struct ComponentInfoCategory
{
    int32_t property;     // 0x00, the property, 0 to 8
    char propertyKey[32]; // 0x04, its "property_" key
    char levelKey[32];    // 0x24, its level's "category_" key, or empty without "block_properties"
};

// ComponentInfoDisplay_ListCategories_c (vtable 0x8215A328), 52 bytes on the Xbox: the block's properties.
struct ComponentInfoDisplay_ListCategories : XuiClassList
{
    ComponentInfoDisplay_ListCategories();
    ~ComponentInfoDisplay_ListCategories() override;     // 0x825B1960, its deleting form 0x825B1910
    int32_t HandleMessage(XuiMessage* message) override; // XuiClassList_HandleMessageAndCount
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x825B19B0
    int32_t GetItemCount() override;                                       // 0x8291DFD8

    int32_t itemCount = 0;  // 0x1C, how many it lists
    InlineArray categories; // 0x20, ComponentInfoCategory entries
};

// ComponentInfoDisplay_ListSettings_c (vtable 0x8215A388), 36 bytes on the Xbox: the component's settings.
struct ComponentInfoDisplay_ListSettings : XuiClassList
{
    ~ComponentInfoDisplay_ListSettings() override;       // 0x825B1CA0, its deleting form
    int32_t HandleMessage(XuiMessage* message) override; // XuiClassList_HandleMessageAndCount
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x825B1D00
    int32_t GetItemCount() override;                                       // 0x8291DFD8

    int32_t itemCount = 0;                         // 0x1C, how many it lists
    const ComponentInfoSetting* settings = nullptr; // 0x20
};

// ComponentInfoDisplay_ListComponents_c (vtable 0x8215A3E8), 48 bytes on the Xbox: ComponentInfoEntry rows.
struct ComponentInfoDisplay_ListComponents : XuiClassList
{
    ~ComponentInfoDisplay_ListComponents() override;     // 0x825B1E50, its deleting form
    int32_t HandleMessage(XuiMessage* message) override; // XuiClassList_HandleMessageAndCount
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x825B1EC0
    int32_t GetItemCount() override;                                       // 0x8291DFD8

    int32_t itemCount = 0;        // 0x1C, how many it lists
    int32_t showsCountInName = 0; // 0x20, set to put a count over one after the name
    int32_t showsCountColumn = 0; // 0x24, set to show the count in column 1, else the price in column 2
    int32_t unk28 = 0;            // 0x28
    Array* components = nullptr;  // 0x2C, the entries, the scene's
};

// The ComponentInfoDisplay_c scene (scene 18, vtable 0x8215A2C8), 336 bytes on the Xbox: a block component's
// model, properties and settings, or a list to pick from. Offsets in comments are the Xbox's.
struct ComponentInfoDisplay : UIScene
{
    ComponentInfoDisplay();
    ~ComponentInfoDisplay() override;                               // 0x825B08F0, its deleting form 0x825B08A0
    int32_t ProcessMessage(XuiMessage* message) override;           // 0x825B05E8
    int32_t OnInit(const void* data) override;                      // 0x825B09F0
    void Update(float frameTime) override;                             // 0x825B0E38
    void OnTransitionIn() override;                                 // 0x825B0DA0
    void OnTransitionedOut() override;                                            // 0x825B0E08
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x825B0EE8

    uint8_t unkB1[0xF];
    void* numComponentsText = nullptr;       // 0xC0, "numComponentsText"
    void* blockNameText = nullptr;           // 0xC4, "blockNameText"
    void* contentsTitle = nullptr;           // 0xC8, "contentsTitle"
    void* currentSettingText = nullptr;      // 0xCC, "currentSettingText"
    void* currentSettingTitleText = nullptr; // 0xD0, "currentSettingTitleText"
    void* componentsOwnedText = nullptr;     // 0xD4, "componentsOwnedText"
    void* categoryList = nullptr;            // 0xD8, "categoryList"
    void* advancedSettingsList = nullptr;    // 0xDC, "advancedSettingsList"
    void* componentsList = nullptr;          // 0xE0, "componentsList"
    void* componentsList2 = nullptr;         // 0xE4, "componentsList2"
    void* backButton = nullptr;              // 0xE8, "backButton"
    void* toggleButton = nullptr;            // 0xEC, "toggleButton"
    void* blockPreview = nullptr;            // 0xF0, "blockPreview"
    void* notesHeader = nullptr;             // 0xF4, "notesHeader"
    ComponentInfoCallback callback;         // 0xF8, the params' onPicked
    ComponentColourCallback colourCallback; // 0xFC, the params' getColour
    ComponentFrameCallback frameCallback;   // 0x100, the params' onFrame
    int32_t currentSetting;                 // 0x104, the current setting
    void* callbackData;                     // 0x108, the callbacks' data
    int32_t showsBlockClass;                // 0x10C, set while the second components list shows the block's class
    int32_t listsSettings;                  // 0x110, this to components the params'
    int32_t canToggleClass;                 // 0x114
    int32_t canPick;                        // 0x118
    Array* components;                      // 0x11C
    Array* classComponents;                 // 0x120, the block's class
    int32_t selectedComponent;              // 0x124, the selected component
    float modelAngles[3];                   // 0x128, the model's angles
    ModelInstance* model = nullptr; // 0x134, the selected block's model
    DialogSceneView* modelView;   // 0x138, its view in "blockPreview"
    int32_t buttonMenus;          // 0x13C, the button menus it shows, or -1
    void* paintColours;           // 0x140, the "paint_colours" asset
    GarageBlockAsset* blockAsset; // 0x144, the selected block's asset
};

extern void* g_componentInfoListComponentsBaseClass; // XuiList, with g_componentInfoListComponentsClass
extern void* g_componentInfoListComponentsClass;     // the ComponentInfoDisplay_ListComponents_c class
extern void* g_componentInfoListSettingsBaseClass;   // XuiList, with g_componentInfoListSettingsClass
extern void* g_componentInfoListSettingsClass;       // the ComponentInfoDisplay_ListSettings_c class
extern void* g_componentInfoListCategoriesBaseClass; // XuiList, with g_componentInfoListCategoriesClass
extern void* g_componentInfoListCategoriesClass;     // the ComponentInfoDisplay_ListCategories_c class
extern void* g_componentInfoDisplayBaseClass;        // XuiScene, with g_componentInfoDisplayClass
extern void* g_componentInfoDisplayClass;            // the ComponentInfoDisplay_c class

ComponentInfoDisplay* ComponentInfoDisplay_c_FromHandle(void* object);                      // 0x825B04B8
int32_t ComponentInfoDisplay_c_CreateInstance(void* object, void** instance);                // 0x825B0530
int32_t ComponentInfoDisplay_ListCategories_c_CreateInstance(void* object, void** instance); // 0x825B0618
ComponentInfoDisplay_ListSettings* ComponentInfoDisplay_ListSettings_c_FromHandle(void* object); // 0x825B06A8
int32_t ComponentInfoDisplay_ListSettings_c_CreateInstance(void* object, void** instance);   // 0x825B0720
ComponentInfoDisplay_ListComponents* ComponentInfoDisplay_ListComponents_c_FromHandle(void* object); // 0x825B07A0
int32_t ComponentInfoDisplay_ListComponents_c_CreateInstance(void* object, void** instance); // 0x825B0818
// The lists' focus notify: a setting gives the model its colour, a component is shown.
int32_t ComponentInfoDisplay_c_OnItemFocused(ComponentInfoDisplay* scene, void* source); // 0x825B1118
// Drops the component and relists the rest; whether any are left.
int32_t ComponentInfoDisplay_RemoveComponentAndRefresh(ComponentInfoDisplay* scene,
                                                       ComponentInfoEntry* component); // 0x825B1228
void ComponentInfoDisplay_SetupFaceButtons(ComponentInfoDisplay* scene, Profile* player); // 0x825B1318
void ComponentInfoDisplay_c_ToggleDisplay(ComponentInfoDisplay* scene);                     // 0x825B1428
// Shows the selected component: 2 without canToggleClass, plus 1 when its settings list has more than one.
int32_t ComponentInfoDisplay_c_ShowSelectedComponent(ComponentInfoDisplay* scene); // 0x825B14D0
void ComponentInfoDisplay_ListCategories_c_FillFromComponent(ComponentInfoDisplay_ListCategories* list,
                                                             const GarageBlockAsset* block); // 0x825B1A78
// Whether it lists more than one.
int32_t ComponentInfoDisplay_ListSettings_c_SetItems(ComponentInfoDisplay_ListSettings* list,
                                                     const ComponentInfoSetting* settings,
                                                     int32_t count); // 0x825B1D70
int32_t ComponentInfoDisplay_ListComponents_c_SetItems(ComponentInfoDisplay_ListComponents* list,
                                                       Array* entries); // 0x825B2010
void ComponentInfoDisplay_ListCategories_c_RegisterClasses(); // 0x825B20F0
