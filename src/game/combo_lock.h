#pragma once

#include <cstdint>

#include "game/app.h"
#include "game/entity.h"

// The scene of class ComboLock_c (scene 50, vtable 0x82159F60), 224 bytes on the Xbox: four reels whose digits the
// left stick turns. Offsets are the Xbox's.
struct ComboLock : UIScene
{
    ComboLock() : UIScene(50) {}
    int32_t ProcessMessage(XuiMessage* message) override; // 0x825B0130
    int32_t OnInit(const void* data) override;            // 0x825B02D0, data is the ComboLockState
    void OnDestroy() override;                                  // 0x825B0398
    void Update(float frameTime) override;                   // 0x825B03B0

    uint8_t unkB1[0xF];
    void* reels[kComboLockReels]; // 0xC0, "Reel0" to "Reel3"
    void* titleText;              // 0xD0, the "title"
    ComboLockState* state;        // 0xD4
    uint8_t focusedReel;          // 0xD8, the focused reel
    uint8_t unkD9[7];
};

int32_t ComboLock_c_CreateInstance(void* object, void** instance); // 0x825B00A0
// Shows the reel's digit, or every reel's for kComboLockReels.
void ComboLock_UpdateDigitTexts(ComboLock* scene, uint8_t reel); // 0x825B0418
