#pragma once

#include <cstdint>

// A g_physicsSounds entry.
struct PhysicsSound
{
    char name[0x40];               // 0x00, its name
    uint32_t impactCue;            // 0x40, the impact cue
    uint32_t scrapeCue;            // 0x44, the scrape cue
    uint32_t rollCue;              // 0x48, the roll cue
    uint32_t usesVehicleSounds;                // 0x4C
    int32_t soundsFlaggedContacts; // 0x50, set: contacts flagged 8 sound too
    uint32_t surfaceType;          // 0x54
    int32_t hasSurfaceSharpness;   // 0x58, set when it has an surfaceSharpness
    float surfaceSharpness;        // 0x5C, the "impact_surface_sharpness" of what hits it
    uint32_t loopCue;              // 0x60, a cue played all along
    uint32_t hasBoxSound;          // 0x64, set when boxSoundName names a second entry
    float boxMin[3];               // 0x68, the box in the body's space where that entry goes, its low corner
    float boxMax[3];               // 0x74, and its high one
    char boxSoundName[0x40];       // 0x80
    uint32_t surfaceFlags;                // 0xC0
};
static_assert(sizeof(PhysicsSound) == 196);

// A row of the "surface_sfx" asset.
struct SurfaceSound
{
    float sharpness;       // 0x00, its "impact_surface_sharpness"
    uint32_t impactCue;    // 0x04, the impact cue
    uint32_t scrapeCue;    // 0x08, the scrape cue
    uint32_t wheelRollCue; // 0x0C, the cue of a vehicle's wheels rolling on it
    uint32_t wheelSkidCue; // 0x10, and skidding
};
static_assert(sizeof(SurfaceSound) == 20);

extern uint8_t* g_physicsSounds;      // 0x82DF1E5C, every havokphysics_sfx table joined; 196-byte entries
extern uint32_t g_physicsSoundCount;  // their count
extern uint8_t* g_interactSounds;     // the interactphysics_sfx asset; 72-byte entries
extern uint32_t g_interactSoundCount; // their count
extern void* g_waterCues;             // the havokwater_sfx asset: wake, splash and spray cues, then a small object's

void PhysicsSounds_Load(); // 0x823507E8
