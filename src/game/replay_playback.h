#pragma once

#include <cstdint>

#include "core/math.h"

struct LevelScript;
struct ReplayObject;
struct ReplayObjectCursor;
struct ReplayObjectKindCursor;
struct ReplayKey;

// 0x82D9F0C0. The turn about y Replay_UpdateObjects spins each frame; ReplayObject_PlaceSpawnedObject applies it.
extern Vec4 g_replaySpinRotation;

ReplayObject* ReplayObjects_First(LevelScript* script, ReplayObjectCursor* cursor); // 0x82519898
ReplayObject* ReplayObjects_Next(LevelScript* script, ReplayObjectCursor* cursor);  // 0x82519928
ReplayObject* ReplayObjects_FirstOfType(LevelScript* script, ReplayObjectKindCursor* cursor,
                                        int32_t kind);                                   // 0x82519760
ReplayObject* ReplayObjects_NextOfType(LevelScript* script, ReplayObjectKindCursor* cursor); // 0x825197F0

Vec4 ReplayKey_InterpolatePosition(const ReplayKey* keys, float time); // 0x82526BD8, four keys from keys[0]
bool ReplayObject_SampleKeys(const ReplayObject* object, float time, Vec4* position,
                             Vec4* rotation); // 0x82526550, takes the object's 0x18 on the Xbox

// The kinds' virtual functions, from the vtable at their ScriptHandleKind::kindId.
void ScriptHandleKind_UpdateReplayBody(const uint32_t* kind, LevelScript* script, ReplayObject* object);
void ScriptHandleKind_UpdateReplayObject(const uint32_t* kind, LevelScript* script, ReplayObject* object);
bool ScriptHandleKind_ApplyTransform(const uint32_t* kind, LevelScript* script, ReplayObject* object, const Vec4* position,
                           const Vec4* rotation, Vec4* unk, Vec4* unk2, int32_t unk3);
void ReplayObject_UpdateUnlessBody(const uint32_t* kind, LevelScript* script, ReplayObject* object); // 0x8251B640
void ReplayObject_UpdateEntity(const uint32_t* kind, LevelScript* script, ReplayObject* object);        // 0x8251A790
void ReplayObject_UpdateScreenBlur(LevelScript* script, ReplayObject* object);                               // 0x8251B320
bool ReplayObject_ApplyKeys(const uint32_t* kind, LevelScript* script, ReplayObject* object);         // 0x8251B708

// The kinds' ApplyTransform: hand on the sampled position and rotation; true keeps them as the last ones.
#define REPLAY_APPLY_TRANSFORM_ARGS                                                                                             \
    const uint32_t *kind, LevelScript *script, ReplayObject *object, const Vec4 *position, const Vec4 *rotation,     \
        Vec4 *unk, Vec4 *unk2, int32_t unk3
bool ReplayObject_PlaceEntity(REPLAY_APPLY_TRANSFORM_ARGS);      // 0x8251A730
bool ReplayObject_PlaceVehicle(REPLAY_APPLY_TRANSFORM_ARGS);    // 0x8251A228
bool ReplayObject_PoseBlockBone(REPLAY_APPLY_TRANSFORM_ARGS);    // 0x8251A820
bool ReplayObject_PlaceEffect(REPLAY_APPLY_TRANSFORM_ARGS); // 0x8251BEA0
bool ReplayObject_PoseEntityBone(REPLAY_APPLY_TRANSFORM_ARGS);      // 0x8251AED0
bool ReplayObject_PlaceCue(REPLAY_APPLY_TRANSFORM_ARGS); // 0x8251B4E8
bool ReplayObject_PlaceSpawnedObject(REPLAY_APPLY_TRANSFORM_ARGS);      // 0x8251B518
bool ReplayObject_PoseMovingPartBone(REPLAY_APPLY_TRANSFORM_ARGS);      // 0x8251BB38
bool ReplayObject_PlaceWindFunnel(REPLAY_APPLY_TRANSFORM_ARGS);      // 0x8251B408
bool ReplayObject_PlaceCamera(REPLAY_APPLY_TRANSFORM_ARGS);    // 0x8251A208
bool ReplayObject_PlaceMovingPart(REPLAY_APPLY_TRANSFORM_ARGS);    // 0x8251B898
bool ReplayObject_PlaceRagdollBody(REPLAY_APPLY_TRANSFORM_ARGS);      // 0x8251BA10
#undef REPLAY_APPLY_TRANSFORM_ARGS

void Replay_UpdateScoreDisplay(LevelScript* script); // 0x82523330
void Replay_UpdateObjects(LevelScript* script); // 0x82267F80, a null script means Level_CurrentScript's
void Replay_PlayRecords(LevelScript* script); // 0x821BE2B8, likewise; plays the replay's records
void Replay_OpenEndMenu(LevelScript* script); // 0x82519CE0, opens the replay's end
