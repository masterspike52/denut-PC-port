#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/app.h"
#include "game/localization.h"

struct Entity;
struct Profile;

// The MultiPlayerDuringChallenge scene (scene 85, vtable 0x8214DEF0), 288 bytes on the Xbox: the multiplayer pause
// screen, with the challenge, the component selection and the way out. Offsets are the Xbox's.
struct MultiPlayerDuringChallenge : UIScene
{
    MultiPlayerDuringChallenge(); // 0x82567708's construction
    int32_t ProcessMessage(XuiMessage* message) override; // 0x825660F8
    int32_t OnInit(const void* data) override;            // 0x82567878
    void OnDestroy() override;                                  // 0x825677D8
    void Update(float frameTime) override;                   // 0x82567A70
    void OnTransitionIn() override;                       // 0x82567B10
    void OnTransitionedOut() override;                                  // 0x82567C00
    int32_t OnPress(void* source, int32_t unk, uint8_t user) override; // 0x82567C68

    uint8_t unkB1[0xF];
    void* quitToLobbyButton = nullptr;         // 0xC0, "navButton_QuitToLobby"
    void* componentSelectionButton = nullptr;  // 0xC4, "navButton_ComponentSelection"
    void* backButton = nullptr;                // 0xC8, "backButton"
    void* currentChallengeText = nullptr;      // 0xCC, "currentChallengeText"
    void* currentVehicleText = nullptr;        // 0xD0, "currentVehicleText"
    void* currentChallengeTitleText = nullptr; // 0xD4, "currentChallengeTitleText"
    void* currentVehicleTitleText = nullptr;   // 0xD8, "currentVehicleTitleText"
    void* titleText = nullptr;                 // 0xDC, "duringChallengeTitleText"
    AssetId challenge;                         // 0xE0, the challenge, from its data
    uint8_t unkE4[4];
    void* gameRecords;                // 0xE8, the challenge's game records
    LocTextReader locText{};          // 0xEC, "frontend_loctext"'s "frontend" section
    uint32_t componentSelectionScene; // 0x110, the ComponentSelection scene it opened
    int32_t musicCueId;               // 0x114, the music cue it pushed on the frontend world, or -1
    uint8_t holdsTimer = 0;           // 0x118, set while it holds the multiplayer timer
    uint8_t isLeaving = 0;            // 0x119, set by a leave box's yes: the next frame closes the pause menu
    uint8_t unk11A[6];
};

int32_t MultiPlayerDuringChallenge_CreateInstance(void* object, void** instance); // 0x82567708
// The leave box's yes in a plain game, and in a series.
bool MultiPlayerDuringChallenge_OnLeaveGame(void* data, Profile* owner);          // 0x82567EC8
bool MultiPlayerDuringChallenge_OnLeaveSeries(void* data, Profile* owner); // 0x82567EE0
void MultiPlayerDuringChallenge_LocalizeTexts(MultiPlayerDuringChallenge* scene);   // 0x82567F40
void MultiPlayerDuringChallenge_OpenComponentSelection(MultiPlayerDuringChallenge* scene); // 0x82568130
// Whether the avatar's ride has a block the face buttons can work, unless its seat forbids it.
bool Entity_CanAssignComponents(Entity* avatar); // 0x8253C4D0
