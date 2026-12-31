#pragma once

#include <cstdint>

#include "game/app.h"
#include "game/xui_list.h"

struct Profile;

// The MultiPlayerCoopResults scene (scene 88, vtable 0x8214DC00), 224 bytes on the Xbox: the co-op results table,
// left with A. Offsets are the Xbox's.
struct MultiPlayerCoopResults : UIScene
{
    MultiPlayerCoopResults(); // 0x82566FB8's construction
    ~MultiPlayerCoopResults() override; // 0x825670C8, its deleting form
    int32_t OnInit(const void* data) override; // 0x82567178
    void OnDestroy() override;                       // 0x82567120
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x825673A0

    uint8_t unkB1[0xF];
    uint8_t unkC0[4];
    void* titleText = nullptr;          // 0xC4, "titleText"
    void* resultsListElement = nullptr; // 0xC8, "coopResultsList"
    void* trophyTeam1 = nullptr;        // 0xCC, "trophyTeam1"
    void* trophyTeam2 = nullptr;        // 0xD0, "trophyTeam2"
    void* aButton = nullptr;            // 0xD4, "aButton"
    struct MultiPlayerCoopResults_List* resultsList; // 0xD8, resultsListElement's instance
    Profile* owner;           // 0xDC, its owner
};

// The "MultiPlayerCoopResults_List" list (vtable 0x8214DBA0), 48 bytes on the Xbox: two fixed team rows.
struct MultiPlayerCoopResults_List : XuiClassList
{
    ~MultiPlayerCoopResults_List() override; // 0x82567458, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x825674B0
    int32_t GetItemCount() override;                                         // 0x82CC58A8

    int32_t itemCount = 0; // 0x1C, the item count
    uint8_t unk20[0x10];
};

extern void* g_coopResultsClass;         // the MultiPlayerCoopResults class
extern void* g_coopResultsBaseClass;     // the XuiScene class, with it
extern void* g_coopResultsListClass;     // the MultiPlayerCoopResults_List class
extern void* g_coopResultsListBaseClass; // the XuiList class, with it
extern uint32_t g_coopResultsButtonBar;  // the continue bar's scene id while it's up, else -1

int32_t MultiPlayerCoopResults_CreateInstance(void* object, void** instance);      // 0x82566FB8
int32_t MultiPlayerCoopResults_List_CreateInstance(void* object, void** instance); // 0x82567048
void MultiPlayerCoopResults_RegisterClasses();                                     // 0x825675D8
