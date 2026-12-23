#pragma once

#include <cstdint>

#include "core/math.h"

struct LevelScript;
struct ReplayObject;
struct ReplayObjectCursor;
struct ReplayObjectKindCursor;
struct ReplayKey;

// 0x82D9F0C0. The turn about y WorldHook4_helper_82267F80 spins each frame; DataRef_8214ADB4 applies it.
extern Vec4 g_replaySpinRotation;

ReplayObject* ReplayObjects_First(LevelScript* script, ReplayObjectCursor* cursor); // 0x82519898
ReplayObject* ReplayObjects_Next(LevelScript* script, ReplayObjectCursor* cursor);  // 0x82519928
ReplayObject* ReplayObjects_FirstOfType(LevelScript* script, ReplayObjectKindCursor* cursor,
                                        int32_t kind);                                   // 0x82519760
ReplayObject* ReplayObjects_NextOfType(LevelScript* script, ReplayObjectKindCursor* cursor); // 0x825197F0

Vec4 DataRef_helper_82526BD8(const ReplayKey* keys, float time); // 0x82526BD8, four keys from keys[0]
bool DataRef_helper_82526550(const ReplayObject* object, float time, Vec4* position,
                             Vec4* rotation); // 0x82526550, takes the object's 0x18 on the Xbox

// The kinds' vf10, vf12, vf21 and vf22, from the vtable at their ScriptHandleKind::kindId.
void ScriptHandleKind_vf10(const uint32_t* kind, LevelScript* script, ReplayObject* object);
void ScriptHandleKind_vf12(const uint32_t* kind, LevelScript* script, ReplayObject* object);
bool ScriptHandleKind_vf21(const uint32_t* kind, LevelScript* script, ReplayObject* object, const Vec4* position,
                           const Vec4* rotation, Vec4* unk, Vec4* unk2, int32_t unk3);
void SlaveNetParty_vf40_helper(const uint32_t* kind, LevelScript* script, ReplayObject* object); // 0x8251B640
void SlaveNetParty_vf40(const uint32_t* kind, LevelScript* script, ReplayObject* object);        // 0x8251A790
void DataRef_8214AD5C(LevelScript* script, ReplayObject* object);                               // 0x8251B320
bool DataRef_82004B78(const uint32_t* kind, LevelScript* script, ReplayObject* object);         // 0x8251B708

// The kinds' vf21: hand on the sampled position and rotation; true keeps them as the last ones.
#define REPLAY_VF21_ARGS                                                                                             \
    const uint32_t *kind, LevelScript *script, ReplayObject *object, const Vec4 *position, const Vec4 *rotation,     \
        Vec4 *unk, Vec4 *unk2, int32_t unk3
bool DataRef_82004B74(REPLAY_VF21_ARGS);      // 0x8251A730
bool SlaveNetParty_vf49(REPLAY_VF21_ARGS);    // 0x8251A228
bool Class82004438_vf45(REPLAY_VF21_ARGS);    // 0x8251A820
bool Unreferenced_8251BEA0(REPLAY_VF21_ARGS); // 0x8251BEA0
bool DataRef_8214AC8C(REPLAY_VF21_ARGS);      // 0x8251AED0
bool Unreferenced_8251B4E8(REPLAY_VF21_ARGS); // 0x8251B4E8
bool DataRef_8214ADB4(REPLAY_VF21_ARGS);      // 0x8251B518
bool DataRef_8214AADC(REPLAY_VF21_ARGS);      // 0x8251BB38
bool DataRef_8214AD24(REPLAY_VF21_ARGS);      // 0x8251B408
bool Class820042B8_vf45(REPLAY_VF21_ARGS);    // 0x8251A208
bool Class82004438_vf69(REPLAY_VF21_ARGS);    // 0x8251B898
bool DataRef_8214AE84(REPLAY_VF21_ARGS);      // 0x8251BA10
#undef REPLAY_VF21_ARGS

void WorldHook4_helper_82523330(LevelScript* script); // 0x82523330
void WorldHook4_helper_82267F80(LevelScript* script); // 0x82267F80, a null script means Level_CurrentScript's
void WorldHook7_helper_821BE2B8(LevelScript* script); // 0x821BE2B8, likewise; plays the replay's records
void WorldHook7_helper_82519CE0(LevelScript* script); // 0x82519CE0, opens the replay's end
