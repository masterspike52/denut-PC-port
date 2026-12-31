#pragma once

#include <cstdint>
#include <string>

#include "game/app.h"
#include "game/ui.h"

struct MultiPlayerMenu_GameInfo_c;

// The MultiPlayerMenu_MatchStarting_c scene (scene 94, vtable 0x8214E268), 356 bytes on the Xbox, made from a
// MatchStartingParams: the host is starting the match; A and B answer it and a countdown's end takes the third choice.
struct MultiPlayerMenu_MatchStarting_c : UIScene
{
    MultiPlayerMenu_MatchStarting_c();           // 0x82569790
    ~MultiPlayerMenu_MatchStarting_c() override; // 0x82569890, its deleting form 0x82569840
    int32_t OnInit(const void* data) override;   // 0x82569908
    void OnDestroy() override;                         // 0x82569BD0
    void Update(float frameTime) override;          // 0x82569C80
    int32_t OnPress(void* source, int32_t key, uint8_t user) override; // 0x82569F38
    void OnWorldReturned(uintptr_t world) override; // 0x8256A058

    uint8_t unkB1[0xF];
    int32_t boxType = 0;   // 0xC0, the box's type: 5 the host starting the match
    std::u16string title;  // 0xC4, the title
    std::u16string aLabel; // 0xE0, A's label
    std::u16string bLabel; // 0xFC, B's label
    struct
    {
        MessageBoxCallback callback = nullptr; // 0x00
        void* context = nullptr;               // 0x04
    } callbacks[3];                            // 0x118, A's, B's, and the countdown's or closing's
    void* mainText = nullptr;           // 0x130, "mainText"
    void* countdownLabelText = nullptr; // 0x134, "countdownLabelText"
    void* countdownText = nullptr;      // 0x138, "countdownText"
    void* aButtonLabel = nullptr;       // 0x13C, "aButtonLabel"
    void* bButtonLabel = nullptr;       // 0x140, "bButtonLabel"
    MultiPlayerMenu_GameInfo_c* gameInfo = nullptr; // 0x144, the game info child
    uint32_t gameInfoScene = kNoScene; // 0x148, its scene id
    uint64_t openTime = 0xFFFFFFFF00000000ull;         // 0x150, SystemClock milliseconds when it opened
    uint64_t countdownEndTime = 0xFFFFFFFF00000000ull; // 0x158, and when the countdown ends, 15 seconds on
    uint8_t isAnswered = 0; // 0x160, set once answered
};

int32_t MultiPlayerMenu_MatchStarting_c_CreateInstance(void* object, void** instance); // 0x82569710
