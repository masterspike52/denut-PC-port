#pragma once

#include <cstdint>

// XMedia2, the Xbox's movie (XMV) player: what the game calls of it, not decompiled code.

struct D3DDevice;

int32_t XMedia2CreateXmvPlayerFromMemory(D3DDevice* device, void* data, uint32_t size, void** player); // 0x82A68998
int32_t XMedia2CreateXmvPlayerFromFile(D3DDevice* device, const char* path, void** player); // 0x82A68950, from a file
void XMedia2Player_Release(void* player);                                         // 0x82A67AE0
void XMedia2Player_Prepare(void* player); // port-only: waits for the first frame, so that playing starts at once
void XMedia2Player_SetDevice(void* player, D3DDevice* device); // port-only: for one made before there was a device

struct XMediaVideoDescriptor // four words from the player's video stream
{
    uint32_t width;  // 0x00
    uint32_t height; // 0x04
    float unk08;
    uint32_t duration; // 0x0C, Movie_Start scales it into the movie's length
};
int32_t XMedia2Player_GetVideoDescriptor(void* player, XMediaVideoDescriptor* descriptor); // 0x82A67BF8
struct XMediaPlayerStatus // what the player's vf28 gives
{
    int32_t state; // 0x00, the state; 3 and 5 are checked
    int32_t time;  // 0x04
};
int32_t XMedia2Player_GetStatus(void* player, XMediaPlayerStatus* status); // 0x82A67D58

int32_t XMedia2Player_RenderNextFrame(void* player, void* flags, void* timeUntilDue); // 0x82A67B00
int32_t XMedia2Player_Pause(void* player);                                       // 0x8269BD28, its vf22
int32_t XMedia2Player_Resume(void* player);                              // 0x8269BD38, its vf23
int32_t XMedia2Player_Stop(void* player, int32_t unk);            // 0x82A67D48, its vf24
int32_t XMedia2Player_GetAudioVoice(void* player, void** voice);                    // 0x82A6D190, its vf30: the audio voice
void XMedia2Player_SetCallback(void* player, int32_t slot, void (*callback)(void* context),
                          void* context); // 0x82A67DC0
