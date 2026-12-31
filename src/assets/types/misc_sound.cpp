#include "assets/types/misc.h"

// The misc assets that name cues: the structs of game/physics_sounds.h and others, named by each visitor.
namespace assets
{
namespace
{
constexpr uint32_t kSoundName = 0x40;

// What LoadSoundTable of game/sound_effects.h reads: a cue and the index it goes to.
void VisitIndexedCue(Codec& c, uint32_t at)
{
    c.I32("index", at);
    c.U32("cue", at + 4);
}

// What FillTable of game/mp_level_game.cpp reads for a ChallengeCue.
void VisitChallengeSound(Codec& c, uint32_t at)
{
    c.U32("index", at);
    c.U32("unk04", at + 4);
    c.U32("unk08", at + 8);
    c.U32("cue", at + 0xC);
}

// The table VehicleEditorParams names, by index.
void VisitPlayerSound(Codec& c, uint32_t at)
{
    c.I32("index", at);
    c.I32("isPositional", at + 4);
    c.U32("cue", at + 8);
}

// PhysicsSound
void VisitPhysicsSound(Codec& c, uint32_t at)
{
    c.Text("name", at, kSoundName);
    c.U32("impactCue", at + 0x40);
    c.U32("scrapeCue", at + 0x44);
    c.U32("rollCue", at + 0x48);
    c.U32("usesVehicleSounds", at + 0x4C);
    c.I32("soundsFlaggedContacts", at + 0x50);
    c.U32("surfaceType", at + 0x54);
    c.I32("hasSurfaceSharpness", at + 0x58);
    c.F32("surfaceSharpness", at + 0x5C);
    c.U32("loopCue", at + 0x60);
    c.U32("hasBoxSound", at + 0x64);
    c.F32s("boxMin", at + 0x68, 3);
    c.F32s("boxMax", at + 0x74, 3);
    c.Text("boxSoundName", at + 0x80, kSoundName);
    c.U32("surfaceFlags", at + 0xC0);
}

// A row of "interactphysics_sfx" as game/avatar_physics.cpp looks one up by name.
void VisitInteractSound(Codec& c, uint32_t at)
{
    c.Text("name", at, kSoundName);
    c.U32("swingCue", at + 0x40);
    c.U32("hitCue", at + 0x44);
}

// SurfaceSound
void VisitSurfaceSound(Codec& c, uint32_t at)
{
    c.F32("sharpness", at);
    c.U32("impactCue", at + 4);
    c.U32("scrapeCue", at + 8);
    c.U32("wheelRollCue", at + 0xC);
    c.U32("wheelSkidCue", at + 0x10);
}

// VehicleBlockStereoTrack of game/vehicle_block_gadgets.h
void VisitStereoTrack(Codec& c, uint32_t at)
{
    c.U32("cue", at);
    c.I32("unk04", at + 4);
}
} // namespace

void VisitCueTable(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 8, VisitIndexedCue);
}

void VisitCues(Codec& c, uint32_t at)
{
    c.U32s("cues", at, c.Size() / 4);
}

void VisitChallengeSounds(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x10, VisitChallengeSound);
}

void VisitPlayerSounds(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0xC, VisitPlayerSound);
}

void VisitPhysicsSounds(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0xC4, VisitPhysicsSound);
}

void VisitInteractSounds(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x48, VisitInteractSound);
}

void VisitSurfaceSounds(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x14, VisitSurfaceSound);
}

void VisitStereoTracks(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 8, VisitStereoTrack);
}

// A volume per sound category.
void VisitMixTable(Codec& c, uint32_t at)
{
    c.F32s("unk00", at, 39);
}

// AudioSettingsAsset of game/frontend.h; the game reads only audioAsset, underwaterCue and playbackCue.
void VisitAudioSettings(Codec& c, uint32_t at)
{
    c.F32s("unk00", at, 4);
    c.U32("unk10", at + 0x10);
    c.F32s("unk14", at + 0x14, 8);
    c.I32("unk34", at + 0x34);
    c.I32("unk38", at + 0x38);
    c.F32s("unk3C", at + 0x3C, 2);
    c.Aid("audioAsset", at + 0x44);
    c.Aid("unk48", at + 0x48);
    c.F32s("unk4C", at + 0x4C, 13);
    c.U32("underwaterCue", at + 0x80);
    c.U32("playbackCue", at + 0x84);
}
} // namespace assets
