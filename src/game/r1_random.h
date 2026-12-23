#pragma once

#include <cstdint>

// An R250 shift-register generator seeded through an LCG; 0x3FC bytes on the Xbox.
struct R1RandomR250
{
    uint32_t isSeeded = 0;      // 0x00, 1 once seeded
    int32_t lcgState = 0;       // 0x04, the seeding LCG's state
    uint32_t writeIndex = 0;    // 0x08, the index written next
    uint32_t tapIndex = 0;      // 0x0C, the index XORed in, 103 ahead
    uint32_t history[250] = {}; // 0x10
    uint8_t usesLock = 0;       // 0x3F8, set: calls take the R250 lock
};

// A Marsaglia-Zaman (RANMAR) generator; 0x1AC bytes on the Xbox.
struct R1RandomRanmar
{
    uint32_t isSeeded = 0;       // 0x00, 1 once seeded
    uint32_t unk04 = 0;          // 0x04
    float history[97] = {};      // 0x08
    float carry = 0.0f;          // 0x18C, c
    float carryDecrement = 0.0f; // 0x190, cd
    float carryModulus = 0.0f;   // 0x194, cm
    int32_t firstIndex = 0;      // 0x198, i97
    int32_t secondIndex = 0;     // 0x19C, j97
    uint32_t unk1A0 = 0;         // 0x1A0
    uint32_t isInitialised = 0;  // 0x1A4, 1 once seeded
    uint8_t usesLock = 0;        // 0x1A8, set: calls take the RANMAR lock
};

extern R1RandomR250 g_r250Random;     // the shared R250 state
extern R1RandomRanmar g_ranmarRandom; // the shared RANMAR state

void R1_Audio_AudioSystem_c_Init_helper_82C4ECF8();                                // 0x82C4ECF8
void R1_Audio_AudioSystem_c_Init_helper_82C4F398();                                // 0x82C4F398
void R1_Audio_AudioSystem_c_Init_helper_82C4EBF0(int32_t seed, R1RandomR250* state); // 0x82C4EBF0
void R1_Audio_AudioSystem_c_Init_helper_82C4ED60(int32_t ij, int32_t kl, R1RandomRanmar* state); // 0x82C4ED60
int32_t Common_util_helper_82C4EA58(R1RandomR250* state);                          // 0x82C4EA58
int32_t Common_util_helper_82C4EB18(int32_t low, int32_t high, R1RandomR250* state); // 0x82C4EB18
int32_t Common_util_82C4EB90(int32_t low, int32_t high);                           // 0x82C4EB90
