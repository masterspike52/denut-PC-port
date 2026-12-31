#pragma once

#include <cstdint>

struct HavokArray;
struct GameWorld;
struct BreakOffPartsRegistry;

// The parts that break off bodies, in a world's 0x6E0 block; util is Havok's hkpBreakOffPartsUtil, the block's 0x6DC.

// Has the util stop watching the body.
void HavokBreakOffUtil_StopWatching(void* util, void* body); // 0x8233C740
// Adds to the body's entry a part per body, with the impulse that breaks it off and its shape keys (one array each).
// The indices, which say what each part holds up, stay the caller's.
void BreakOffPartsRegistry_AddParts(BreakOffPartsRegistry* parts, void* util, void* body, const HavokArray* bodies,
                                     const HavokArray* impulses, const HavokArray* keys, int32_t* indices,
                                     int32_t indexCount); // 0x8233C810
// Makes the body whole again: parts in the world leave it and can break off anew. 0 when it has none.
int32_t BreakOffPartsRegistry_RestoreBody(BreakOffPartsRegistry* parts, void* util, GameWorld* world,
                             void* body); // 0x8233D0A0
