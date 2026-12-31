#pragma once

#include <cstdint>

#include "core/math.h"

// One frame of a pad, 40 bytes; PadState_Push copies it in.
struct PadSample
{
    uint32_t pressed;  // 0x00, buttons pressed since the last sample
    uint32_t released; // 0x04, buttons released since the last sample
    uint32_t held;     // 0x08, buttons held in both
    uint32_t buttons;  // 0x0C, the XInput buttons, with 0x10000 and 0x20000 for the triggers past 32
    float leftX;       // 0x10, the left stick, -1..1 past its dead zone
    float leftY;       // 0x14
    float rightX;       // 0x18, the right stick
    float rightY;       // 0x1C
    float leftTrigger;  // 0x20, the triggers, 0..1
    float rightTrigger; // 0x24
};

// 348 bytes; PadState_Reset zeroes all of it.
struct PadState
{
    uint32_t latestIndex; // 0x00, which of samples is the latest
    PadSample samples[2]; // 0x04
    float heldTimes[32];         // 0x54, how long each button bit has been held
    float previousHeldTimes[32]; // 0xD4, heldTimes before the latest sample
    uint32_t activityFlags;      // 0x154, PadState_Push's flags about the latest sample
    float idleTime;              // 0x158, how long those flags have all been clear, up to 999999.875
};
static_assert(sizeof(PadState) == 0x15C);

// One motor of an fxrumble asset, 0x6C bytes.
struct RumbleAssetChannel
{
    float levelCurve[10];   // 0x00, the level over the effect's life
    float falloffCurve[10]; // 0x28, the falloff from falloffNear to falloffFar past the wave's front
    float waveLow;     // 0x50, the wave's low
    float waveHigh;    // 0x54, and high
    float waveSpeed;   // 0x58, how fast the wave's phase turns, in degrees a second
    float startPhase;  // 0x5C, the wave's starting phase
    float falloffNear; // 0x60, the falloff's near distance; with falloffFar 0 there is none
    float falloffFar;  // 0x64, the falloff's far distance
    float frontSpeed;  // 0x68, how fast the wave's front moves out
};
static_assert(sizeof(RumbleAssetChannel) == 0x6C);

// An fxrumble asset's data.
struct RumbleAsset
{
    float duration;                 // 0x00, the effect's length
    RumbleAssetChannel channels[2]; // 0x04
};

// One motor of a playing rumble effect, 20 bytes.
struct RumbleChannel
{
    float level;         // 0x00, the level from the asset's curve
    float frontDistance; // 0x04, how far the wave's front has moved
    float wavePhase;     // 0x08, the wave's phase
    float waveAmplitude; // 0x0C, the wave's amplitude
    float waveOffset;    // 0x10, the wave's offset
};

// An element of g_rumbleEffects: a playing rumble effect, 80 bytes on the Xbox.
struct RumbleEffect
{
    RumbleChannel channels[2]; // 0x00
    RumbleAsset* asset;        // 0x28
    float elapsedTime;         // 0x2C, its time so far
    Vec4 position;             // 0x30, where it plays from
    float strength;            // 0x40, its strength
    uint32_t padIndex;         // 0x44, the pad it rumbles, 4 or more for all of them
};

struct ControllerPad;
namespace platform
{
struct PadInput;
}

void PadState_Reset(PadState* state); // 0x8236CF20
void Input_Update();                  // 0x8236C818
bool PadState_SameAsPrevious(const PadState* state); // 0x821CB510, true when the latest sample differs
bool PadState_Push(PadState* state, const PadSample* sample); // 0x821CB628
void Pad_UpdateStick(ControllerPad* pad, PadSample* sample, float x, float y, int32_t stick); // 0x8236CD10
bool Pad_ProcessState(ControllerPad* pad, const platform::PadInput* input); // 0x8236CB80
bool RumbleEffect_Advance(RumbleEffect* effect, float step); // 0x8236C930, true once both motors are done
void RumbleEffects_Play(const uint32_t* asset, const Vec4* position, float strength, uint32_t pad); // 0x821CB3B0
void RumbleEffect_Apply(RumbleEffect* effect, uint8_t pad);  // 0x8236CA08
void RumbleEffects_Update();                                 // 0x8226BC78
void Rumble_Update(int32_t pad);                             // 0x82252640

// World pads.
struct Profile;
struct WorldPad;
void WorldPad_ResetChain(WorldPad* pad, int32_t onlyFirst);              // 0x8226BC18
bool PadState_PushMerged(PadState* state, uint32_t mask);                // 0x8236D018
void PadState_GetDpadAxes(const WorldPad* pad, float* axes);             // 0x8236D220
void PadState_OrButtons(WorldPad* pad, uint32_t buttons);                // 0x8236D298
void WorldPad_CreateScene(WorldPad** out);                               // 0x8236D330
void WorldPad_CreateForActor(WorldPad** out);                         // 0x8236D438
bool WorldPad_UpdateActor(WorldPad* pad);                                 // 0x8236D540
void WorldPad_CreateForUser(WorldPad** out);                             // 0x8236D618
Profile* WorldPad_GetProfile(WorldPad* pad);                                       // 0x8236D728
void WorldPad_BindProfile(WorldPad* pad, Profile* user);                            // 0x8236D730
Profile* Pad_BoundUserReleasing(WorldPad* pad, uint32_t buttons);        // 0x8236D738
Profile* Pad_BoundUserPressing(WorldPad* pad, uint32_t buttons);         // 0x8236D768
void WorldPad_CreateMerged(WorldPad** out);                              // 0x8236D798
void Pad_Destroy(WorldPad* pad);                                         // 0x8236D8A8
void Pad_Reset(WorldPad* pad);                                           // 0x8236D8B8
bool WorldPad_UpdateMerged(WorldPad* pad);                               // 0x8236D8C0
void Pad_SetController(WorldPad* pad, uint32_t mask);                    // 0x8236D8D0
uint32_t Pad_Connected(WorldPad* pad);                                   // 0x8236D8D8
Profile* WorldPad_UserReleasing(WorldPad* pad, uint32_t buttons);        // 0x8236D8E8
Profile* WorldPad_UserPressing(WorldPad* pad, uint32_t buttons);         // 0x8236D950
bool WorldPad_UpdateEmpty(WorldPad* pad);                                // 0x82205A10
bool PadState_Push_g_connectedPads(WorldPad* pad);                       // 0x82272550
uint32_t WorldPad_IsUserConnected(WorldPad* pad);                           // 0x821B5018
