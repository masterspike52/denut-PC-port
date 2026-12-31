#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/caff.h"
#include "core/math.h"

struct Entity;
struct ModelNode;
struct InlineArray;
struct ParticleSpawnParams;
struct Effect;

// One of an entity's callouts, in blocks of records; offsets are the Xbox's.
struct AvatarCallout
{
    uint16_t size;                 // 0x00, the record's size, to the next one in its block
    uint16_t continuesToNextBlock; // 0x02, while set the search goes on to the next block after running it
    uint16_t kind;                 // 0x04, its kind, 1 to 12; 0 on the block's last record
    uint8_t unk06[2];
    char name[0x40]; // 0x08, its "avatarCalloutId_" name
    uint8_t unk48[4];
    CaffPtr<AvatarCallout> nextBlock; // 0x4C, on the block's last record: the next block
};
static_assert(sizeof(AvatarCallout) == 0x50);

extern const char* const kCalloutNames[268]; // the callout names, sorted

int32_t AvatarCallout_FindId(const char* name); // 0x82223760, the name's id: its index plus 1, 0 when unknown
bool Entity_RunCallouts(Entity* entity, int32_t id, ParticleSpawnParams* params); // 0x82223698

// A particle effect in an entity's attachedEffects, 96 bytes on the Xbox. Kind 0 follows a bone, 1 a model
// node, 2 the entity with attachKinds as its attach kinds; flags 8 without 1 or 2 spawn it once and drop it.
struct AvatarAttachedFx
{
    Vec4 position;       // 0x00, a position, used while hasPosition is set
    uint8_t hasPosition; // 0x10
    uint8_t hasAngles;   // 0x11, set to use angles
    uint8_t unk12[2];
    float angles[3]; // 0x14, angles
    float scale;     // 0x20, the emitter's scale
    uint8_t unk24[0xC];
    int32_t needsSpawn;    // 0x30, 1 when added
    int32_t emitterHandle; // 0x34, the emitter's handle, or -1
    int32_t kind;          // 0x38, its kind
    int32_t id;            // 0x3C, its id
    uint32_t flags;        // 0x40, flags: 4 turned with it, 0x10 scaled with the entity
    AssetId particles;     // 0x44, the particles
    int16_t bone;          // 0x48, kind 0's bone, or -1
    uint8_t unk4A[2];
    const ModelNode* modelNode; // 0x4C, kind 1's model node
    int32_t attachKinds;   // 0x50, kind 2's attach kinds
    uint8_t unk54[0xC];
};

// Runs the callout on the entity, at params' position when it has one; the Xbox's r6 is unused.
void AvatarCallout_Run(AvatarCallout* callout, ParticleSpawnParams* params, Entity* entity); // 0x82275780
// Kind 1: the cue, then the particles; their handle, also through out.
int32_t AvatarCallout_PlayCueAndParticles(const AvatarCallout* callout, ParticleSpawnParams* params, Entity* entity,
                      int32_t* out); // 0x822755D0
// The shared spawn params set to the entity's position, angles and facing, the facing over modelScale times scaleZ.
ParticleSpawnParams* avatar_FillFxSpawnParams(Entity* entity); // 0x823A5F08
AvatarAttachedFx* avatar_AddAttachedFxEntry(Entity* entity, InlineArray* array, const AssetId* asset, int32_t kind,
                                            uint32_t flags); // 0x8229DBF8
AvatarAttachedFx* avatar_AddBoneAttachedFxEntry(Entity* entity, InlineArray* array, const AssetId* asset,
                                                int16_t bone, uint32_t flags,
                                                const ParticleSpawnParams* params); // 0x8229DCC0
// These three return the entry's id, or 0 when none was added or it was spawned once and dropped.
int32_t avatar_PlayAttachedFx(Entity* entity, const AssetId* asset, int16_t bone, uint32_t flags,
                              const ParticleSpawnParams* params); // 0x8229DAF8
int32_t avatar_AttachFxToModelNode(const AvatarCallout* callout, const ParticleSpawnParams* params,
                                   Entity* entity); // 0x8229C910
int32_t avatar_AttachFxToEntity(const AvatarCallout* callout, const ParticleSpawnParams* params,
                               Entity* entity); // 0x8229C9F0
// Spawns the entry's particles where it sits; true when they keep going.
bool avatar_SpawnAttachedFx(Entity* entity, AvatarAttachedFx* fx); // 0x8229DDC8
void avatar_GetAttachedFxPlacement(Entity* entity, const AvatarAttachedFx* fx, Vec4* position,
                                   float* angles); // 0x8229DF98
// Kind 7: rumbles a pad with the callout's asset while group 1's count and time in the world's holds are clear.
void AvatarCallout_RumblePad(const AvatarCallout* callout, const ParticleSpawnParams* params,
                            Entity* entity); // 0x8229CBD0
// Kind 10: a cue and an effect, at a model node or bone; always -1, also through result.
int32_t AvatarCallout_PlayCueAndEffect(const AvatarCallout* callout, ParticleSpawnParams* params, Entity* entity,
                               int32_t* result, Effect** effect, const ModelNode** node); // 0x8229CCC8
int32_t avatar_SpawnCalloutEffect(Entity* entity, const AssetId* asset, const ParticleSpawnParams* params,
                               Effect** out, const Vec4* position); // 0x8229CF18, always -1
// Kind 11: one CalloutSpriteEffect sprite at the entity.
void AvatarCallout_SpawnSprite(const AvatarCallout* callout, Entity* entity); // 0x8229CAC8
