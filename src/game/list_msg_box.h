#pragma once

#include <cstdint>

#include "game/app.h"
#include "game/ingame_view.h"
#include "game/xui_list.h"

struct Profile;

// The ListMsgBox_c (scene 7) and FrontendListMsgBox_c (scene 82) scenes, vtable 0x8215D560, 240 bytes on the Xbox;
// offsets in comments are the Xbox's. They open with a ListMsgBoxParams.
struct ListMsgBox : UIScene
{
    explicit ListMsgBox(int32_t sceneIndex) : UIScene(sceneIndex) {}
    ~ListMsgBox() override = default;                           // 0x825C2138, its deleting form
    int32_t ProcessMessage(XuiMessage* message) override;       // 0x825C1F70
    int32_t OnInit(const void* data) override;                  // 0x825C2190
    void Update(float frameTime) override;                         // 0x825C2358
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x825C2378
    void Close();                                               // 0x825C2508

    uint8_t unkB1[0xF];
    void* titleText = nullptr;    // 0xC0, "titleText"
    void* mainList = nullptr;     // 0xC4, "mainList", a ListMsgBox_List
    void* cancelButton = nullptr; // 0xC8, "buttonCancel"
    void* xButton = nullptr;      // 0xCC, "buttonX"
    void* yButton = nullptr;      // 0xD0, "buttonY"
    void* context;                // 0xD4, the callbacks' context
    ListMsgBoxCallback callback;  // 0xD8
    int32_t closesNextFrame = 0;  // 0xDC, set to close it on the next frame
    int32_t previousItem = -2;    // 0xE0, the list's current item when it last moved
    uint8_t unkE4[0xC];
};

// The ListMsgBox_List_c list (vtable 0x8215D5C0), 44 bytes on the Xbox; offsets in comments are the Xbox's.
struct ListMsgBox_List : XuiClassList
{
    ~ListMsgBox_List() override;                              // 0x825C2730, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;      // XuiClassList_HandleMessageAndCount
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x825C2790
    int32_t GetItemCount() override;                                  // the shared 0x82CC58B0: itemCount

    Profile* player = nullptr;             // 0x1C, the box's player
    int32_t itemCount = 0;                 // 0x20, the item count
    ListMsgBoxItemText itemText = nullptr; // 0x24
    void* context = nullptr;               // 0x28, itemText's context
};

int32_t ListMsgBox_c_CreateInstance(void* object, void** instance);         // 0x825C1F98
int32_t FrontendListMsgBox_c_CreateInstance(void* object, void** instance); // 0x825C2028
int32_t ListMsgBox_List_c_CreateInstance(void* object, void** instance);    // 0x825C20B8
void ListMsgBox_c_RegisterClasses();                                         // 0x825C2820
