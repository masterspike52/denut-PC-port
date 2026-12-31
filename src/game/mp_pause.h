#pragma once

#include <cstdint>

#include "game/app.h"
#include "game/localization.h"

// The MultiPlayerPause scene (scene 84, vtable 0x82153FF0), 256 bytes on the Xbox: the pause screen after a
// challenge, with the way back to the lobby or the main menu. Offsets are the Xbox's.
struct MultiPlayerPause : UIScene
{
    MultiPlayerPause(); // 0x82584FF8's construction
    int32_t ProcessMessage(XuiMessage* message) override; // 0x825660F8
    int32_t OnInit(const void* data) override;            // 0x82585158
    void OnDestroy() override;                                  // 0x825850B0
    void OnTransitionIn() override;                       // 0x82585270
    void OnTransitionedOut() override;                                  // 0x82585320
    int32_t OnPress(void* source, int32_t unk, uint8_t user) override; // 0x82585388

    uint8_t unkB1[0xF];
    void* quitToLobbyButton = nullptr;        // 0xC0, "navButton_QuitToLobby"
    void* componentSelectionButton = nullptr; // 0xC4, "navButton_ComponentSelection"
    void* quitToMainMenuButton = nullptr;     // 0xC8, "navButton_QuitToMainMenu"
    void* backButton = nullptr;               // 0xCC, "backButton"
    void* titleText = nullptr;                // 0xD0, "afterChallengeTitleText"
    LocTextReader texts{};                    // 0xD4, "frontend_loctext"'s "frontend" section
    uint32_t componentSelectionScene;         // 0xF8, the ComponentSelection scene it opened
    int32_t musicCue;                         // 0xFC, the music cue it pushed on the frontend world, or -1
};

int32_t MultiPlayerPause_CreateInstance(void* object, void** instance); // 0x82584FF8
void MultiPlayerPause_LocalizeTexts(MultiPlayerPause* scene);           // 0x825854F0
void MultiPlayerPause_OpenComponentSelection(MultiPlayerPause* scene);             // 0x82585658
