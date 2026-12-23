#pragma once

#include <cstdint>

// Counts and name tables of the save-state counters and flags.
struct GameStateDefinition
{
    uint32_t counterCount;
    const char* const* counterNames;
    uint32_t clearsFlags; // 0x08, a new game clears the players' flag set 0 while it's set
    uint32_t unk0C;
    uint32_t clearsVolatileFlags; // 0x10, while set, a new game and Game_ResetVolatileState clear the players'
    uint32_t flagCount;
    const char* const* flagNames;
    uint32_t globalFlagCount;
    const char* const* globalFlagNames;
    uint32_t volatileFlagCount;
    const char* const* volatileFlagNames;
};

extern GameStateDefinition g_gameStateDefinition; // 0x82DF1CDC
