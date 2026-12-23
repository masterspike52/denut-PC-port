#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "core/asset_id.h"
#include "game/anim_clip.h"
#include "game/anim_layers.h"
#include "game/anim_player.h"

struct Entity;

// An animation asset id and the asset it names, 8 bytes on the Xbox.
struct AnimRef
{
    const AssetId* id; // 0x00, the id
    void* asset;       // 0x04, the asset
};

// How a slot mixes in an animation; 0x34 bytes on the Xbox, where it starts with 'MixP'.
struct AnimMixParams
{
    uint32_t unk00 = 0x4D697850;
    float speed = 0.0f;     // 0x04, its speed; 0 plays it at 1
    uint32_t blendType = 0; // 0x08, the blend: 32, 33 or 34
    float layerFade = 0.0f; // 0x0C, the fade time
    float startTime = 0.0f; // 0x10, where it starts; -1 keeps the slot's time, -2 picks one at random
    int32_t wrapMode = 0;   // 0x14
    uint32_t endMode = 0;   // 0x18, 65 marks the slot 3
    float playFade = 0.0f;  // 0x1C, the slot's
    AssetId eventsId = 0;   // 0x20, the events asset, when events is null
    uint32_t unk24 = 0;
    void* events = nullptr;     // 0x28, the events asset: AnimMixEvents
    uint32_t animEntry = 0;     // 0x2C
    uint32_t rootLockFlags = 0; // 0x30, flags 1 and 2 set bits on the slot's last blend
};

// Event 4 as the Xbox records it: 0x40 bytes, with the mix params in their 32-bit layout.
struct LevelScriptEvent4
{
    uint32_t id;   // the entity's handle id
    int32_t slot;  // 0x04
    AssetId anim;  // 0x08
    uint32_t params[13]; // 0x0C
};
static_assert(sizeof(LevelScriptEvent4) == 0x40);

// The params in their 32-bit layout; the Xbox records the asset pointer, which doesn't fit, so it's 0 here.
inline void AnimMixParams_Pack(const AnimMixParams* params, uint32_t* out)
{
    std::memcpy(out, params, offsetof(AnimMixParams, events));
    out[10] = 0;
    out[11] = params->animEntry;
    out[12] = params->rootLockFlags;
}

// Folded getters on an animation's playhead; the Xbox shares them with unrelated classes.
float GetF32_8(const AnimPlayhead* playhead);                   // 0x822759D0
float AnimPlayhead_GetTime(const AnimPlayhead* playhead);       // 0x8220FCF0
float GetF32_8_wrapper(const AnimClip* clip);                   // 0x822084C0
float AnimPlayhead_GetTime_thisadj(const AnimClip* clip);       // 0x822086C0
bool Animation_shared(const AnimClip* clip);                    // 0x8223DB08, it runs backwards
int32_t XuiAssetProtocol_GetTotalSize_thunk(const AnimClip* clip); // 0x822302C0, its play state
float entityStateDizzy_util(const AnimClip* clip);              // 0x8224D330, its asset's length

// Playhead moves; each wraps, stops or turns back at the ends by the playhead's wrapMode.
void AnimPlayhead_SetLength(AnimPlayhead* playhead, float rate, float length); // 0x821E69C8
void AnimPlayhead_SetLength_thunk(AnimClip* clip, float rate);                 // 0x821DDA18
void AnimPlayhead_SetLength_thunk_82C68758(AnimEventCursor* cursor, float rate, float length); // 0x82C68758
void entityStateDriveVehicle_util_helper_8223B790(AnimPlayhead* playhead, float speed, float length); // 0x8223B790
void entityStateDriveVehicle_util_helper(AnimClip* clip, float speed);      // 0x8223C6E0
void AnimPlayhead_SetReverse(AnimPlayhead* playhead, int32_t reverse);      // 0x82234C50
void AnimClip_SetReverse(AnimClip* clip, int32_t reverse);                  // 0x8223C788
void AnimPlayhead_SetPosition(AnimClip* clip, float time);                  // 0x82207950
void AnimPlayhead_Advance(AnimClip* clip, float dt);                        // 0x82214918
void AnimClip_SetPosition(AnimEventCursor* cursor, float time);             // 0x82C68740
void AnimClipNode_SetTime(AnimClipNode* node, float time, bool rootMotion); // 0x82207958
void AnimClipNode_SetSpeed(AnimClipNode* node, float speed);                // 0x8223C790
void AnimClipNode_SetSignedSpeed(AnimClipNode* node, float speed);          // 0x8223C6F0
void NetMessage_vf18_thisadj(AnimClip* clip, int32_t value);                // 0x821D37A8, sets its wrapMode
void ModelAttachments_util(AnimClip* clip, float time);                     // 0x82205A08, sets its previousTime
void Common_util_822084C8(Entity* entity, int32_t slot, float time);        // 0x822084C8, seeks the slot

bool Animation_IsFinished(const Animation* animation); // 0x82230210
AnimRef* AnimRef_Init(AnimRef* ref, const AssetId* id); // 0x82257360
int32_t avatar_PlayAnimInSlot(Entity* entity, int32_t slot, const AnimMixParams* params,
                              const AssetId* animation); // 0x8224B1C8, returns 1

// The inverse of AnimMixParams_Pack; the recorded asset pointer is dropped.
inline void AnimMixParams_Unpack(const uint32_t* in, AnimMixParams* params)
{
    std::memcpy(params, in, offsetof(AnimMixParams, events));
    params->events = nullptr;
    params->animEntry = in[11];
    params->rootLockFlags = in[12];
}

// An entity's animation layers; each records its event while the current level script records.
void Avatar_ClearAnimLayer(Entity* entity, int32_t layer);                           // 0x8229B078, event 5
void Avatar_SetAnimLayerSpeed(Entity* entity, int32_t layer, float speed);           // 0x8229B380, event 6
void Common_util_8229B1C8(Entity* entity, int32_t layer, int32_t value);             // 0x8229B1C8, event 7
void Avatar_SetAnimLayerDirection(Entity* entity, int32_t layer, int32_t backwards); // 0x8229B288, event 8
void Actor_SetAnimSlotSpeed(Entity* entity, int32_t layer, float speed);             // 0x8223AB78, event 10
void entityStateKnockDown_util_8229B440(Entity* entity, int32_t layer, float value, int32_t unk); // 0x8229B440, 11
void Avatar_FadeOutAnimLayer(Entity* entity, int32_t layer, float fade, int32_t clearsSlot); // 0x8229B4F0, event 12
void Common_util_8229B5A8(Entity* entity, int32_t layer);                            // 0x8229B5A8, event 13
void Common_util_8229B650(Entity* entity, int32_t layer);                            // 0x8229B650, event 14

struct GameWorld;
void avatar_util_8221AB58(Entity* entity, GameWorld* world); // 0x8221AB58, poses its model
