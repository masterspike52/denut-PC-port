#pragma once

#include <cstdint>

#include "game/app.h"

struct TextureRecord;

// The scene of class HealthIndicator_c (scene 19, vtable 0x8215CA30), 208 bytes on the Xbox. Offsets are the Xbox's.
struct HealthIndicator : UIScene
{
    HealthIndicator() : UIScene(19) {}
    int32_t ProcessMessage(XuiMessage* message) override; // 0x825BDEE8, message 0 is its draw
    int32_t OnInit(const void* data) override;            // 0x825BDF00
    void* SaveState() override;                                // UIScene_SaveSceneIndex

    uint8_t unkB1[0xF];
    void* healthIdIndicator = nullptr; // 0xC0, the "hudHealthIdIndicator"
    void* healthIndicator = nullptr;   // 0xC4, the "hudHealthIndicator"
    uint8_t unkC8[8];
};

constexpr int kBanjoHealthFrameCount = 7;

// The scene of class BanjoHealthIndicator_c (scene 20, vtable 0x82004018), 272 bytes on the Xbox: the round health
// gauge that shows while the health drops and hides once it's full. Offsets are the Xbox's.
struct BanjoHealthIndicator : UIScene
{
    BanjoHealthIndicator() : UIScene(20) {}
    int32_t ProcessMessage(XuiMessage* message) override; // 0x825A5898, message 0 is its draw
    int32_t OnInit(const void* data) override;            // 0x825A5948
    void OnDestroy() override;                                  // 0x825A58B0
    void Update(float frameTime) override;                   // 0x821C5288
    void* SaveState() override;                                // UIScene_SaveSceneIndex

    uint8_t unkB1[0xF];
    void* healthIndicator = nullptr;     // 0xC0, the "hudHealthIndicator"
    const TextureRecord* containerBack;  // 0xC4, "banjoHealthIndicatorContainerBack"
    const TextureRecord* containerFront; // 0xC8, "banjoHealthIndicatorContainerFront"
    const TextureRecord* fluidColour;    // 0xCC, "banjoHealthIndicatorFluidColour"
    const TextureRecord* fluidSurface;   // 0xD0, "banjoHealthIndicatorFluidSurface"
    const TextureRecord* bubble;         // 0xD4, "banjoHealthIndicatorBubble"
    int32_t framesFound = 0;             // 0xD8, set once every named frame is found
    int32_t frames[kBanjoHealthFrameCount]; // 0xDC, the frames, in kBanjoHealthFrames' order
    int32_t state = 2;           // 0xF8, 0 showing, 1 hiding, 2 hidden, 3 shown
    int32_t request = 4;         // 0xFC, the request: 0 show, 1 hide, 4 none
    float health = 0.0f;         // 0x100, the health
    float previousHealth = 0.0f; // 0x104, last frame's
    int32_t pulses;              // 0x108, the gauge pulses while set: at no health or while it rises
    uint8_t unk10C[4];
};

int32_t HealthIndicator_c_CreateInstance(void* object, void** instance);      // 0x825BDE68
int32_t BanjoHealthIndicator_c_CreateInstance(void* object, void** instance); // 0x825A57F8
int32_t HealthIndicator_c_Render(HealthIndicator* scene, int32_t* handled);   // 0x825BDF60
int32_t BanjoHealthIndicator_c_Render(BanjoHealthIndicator* scene, int32_t* handled); // 0x8225A7E8
// Reads the player's health, asking to show the gauge when it drops and to hide it once shown and full.
void BanjoHealthIndicator_c_UpdateHealth(BanjoHealthIndicator* scene); // 0x821C5388
