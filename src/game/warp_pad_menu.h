#pragma once

#include <cstdint>

#include "core/inline_array.h"
#include "game/app.h"
#include "game/localization.h"
#include "game/xui_list.h"

struct Entity;

// The WarpPadMenu_c scene (scene 35, vtable 0x821606B8), 224 bytes on the Xbox: the pads unlocked to warp to.
// It opens with its warp pad entity. Offsets in comments are the Xbox's.
struct WarpPadMenu : UIScene
{
    WarpPadMenu() : UIScene(35) {}
    ~WarpPadMenu() override = default;                              // 0x825D6D20, its deleting form
    int32_t ProcessMessage(XuiMessage* message) override;           // 0x825D6C08
    int32_t OnInit(const void* data) override;                      // 0x825D6D78
    void Update(float frameTime) override;                             // 0x825D6FD8
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x825D6F08

    uint8_t unkB1[0xC0 - 0xB1];
    void* warpPadList = nullptr; // 0xC0, "warpPadList"
    void* backButton = nullptr;  // 0xC4, "backButton"
    void* title = nullptr;       // 0xC8, "title"
    int32_t isLeaving = 0;       // 0xCC, set once back was pressed
    Entity* warpPad; // 0xD0, the warp pad entity
    uint8_t unkD4[0xC];
};

// The "WarpPadMenu_ListWarpPads" list (vtable 0x82160718), 92 bytes on the Xbox: the other pads unlocked.
struct WarpPadMenu_ListWarpPads : XuiClassList
{
    WarpPadMenu_ListWarpPads();                               // in 0x825D6C70
    ~WarpPadMenu_ListWarpPads() override;                     // 0x825D7038, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;      // 0x825CD220
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x825D70A0
    int32_t GetItemCount() override;                                  // 0x82CC58A8

    int32_t itemCount = 0; // 0x1C, the item count
    LocTextReader texts{}; // 0x20, "warppads_loctext"'s "warppad" section
    InlineArray pads;      // 0x44, the pads listed, as int32_t
    int32_t openedFromPad; // 0x58, the pad it was opened from, left out
};

extern void* g_warpPadMenuClass;      // the WarpPadMenu_c class
extern void* g_warpPadMenuSceneClass; // the XuiScene class, with it
extern void* g_warpPadListClass;      // the WarpPadMenu_ListWarpPads class, looked up on first use
extern void* g_warpPadXuiListClass;   // the XuiList class, looked up with it

int32_t WarpPadMenu_c_CreateInstance(void* object, void** instance);             // 0x825D6B80
int32_t WarpPadMenu_ListWarpPads_CreateInstance(void* object, void** instance); // 0x825D6C70
void WarpPadMenu_c_RegisterClasses();                                            // 0x825D7128
