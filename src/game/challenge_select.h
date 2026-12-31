#pragma once

#include <cstdint>

#include "game/app.h"
#include "game/localization.h"
#include "game/xui_list.h"

// The ChallengeSelect scene (scene 28, vtable 0x8214C448), 256 bytes on the Xbox: the autobegin list's challenges,
// one of which is started from here. It pauses the worlds while it's up. Offsets are the Xbox's.
struct ChallengeSelect : UIScene
{
    ChallengeSelect(); // 0x8255E5F8's construction
    int32_t ProcessMessage(XuiMessage* message) override; // 0x825660F8
    int32_t OnInit(const void* data) override;            // 0x8255E768
    void OnDestroy() override;                                  // 0x8255E728
    void OnTransitionIn() override;                       // 0x8255E8E0
    void OnTransitionedOut() override;                                  // 0x8255E910
    int32_t OnPressing(void* source, int32_t unk, uint8_t user) override; // 0x8255E938

    uint8_t unkB1[0xF];
    void* challengeList = nullptr; // 0xC0, "challengeList"
    void* backButton = nullptr;    // 0xC4, "backButton"
    void* yButton = nullptr;       // 0xC8, "yButton"
    void* titleText = nullptr;     // 0xCC, "challengeSelectTitleText"
    LocTextReader locText{};       // 0xD0, "frontend_loctext"'s "frontend" section
    uint8_t unkF4[0xC];
};

// The "ChallengeSelect_ListChallenges" list (vtable 0x8214C4A8), 36 bytes on the Xbox: the autobegin list's names.
struct ChallengeSelect_ListChallenges : XuiClassList
{
    ~ChallengeSelect_ListChallenges() override; // 0x8255EAD0, its deleting form
    int32_t HandleMessage(XuiMessage* message) override;           // 0x825CD220
    int32_t FillItem(int32_t index, GameListItem* item) override; // 0x8255EB30
    int32_t GetItemCount() override;                                         // 0x82CC58A8

    int32_t itemCount = 0;         // 0x1C, the item count
    void* autobeginList = nullptr; // 0x20, "challenge_autobegin_list", ChallengeAutobeginEntry records
};

extern void* g_challengeSelectClass;         // the ChallengeSelect class
extern void* g_challengeSelectBaseClass;     // the XuiScene class, with it
extern void* g_challengeSelectListClass;     // the ChallengeSelect_ListChallenges class
extern void* g_challengeSelectListBaseClass; // the XuiList class, with it

int32_t ChallengeSelect_CreateInstance(void* object, void** instance);                // 0x8255E5F8
int32_t ChallengeSelect_ListChallenges_CreateInstance(void* object, void** instance); // 0x8255E6A8
void ChallengeSelect_RegisterClasses();                                               // 0x8255EC70
// A scene's ProcessMessage that plays the move sound on notify 4, from the second on; MainMenu's too.
int32_t UIScene_ProcessMessageWithMoveSound(UIScene* scene, XuiMessage* message); // 0x825660F8
