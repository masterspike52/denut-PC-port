#pragma once

#include <cstdint>

#include "core/asset_id.h"

struct LevelScript;
struct ReplayRecord;

// A replay event's handler: plays the record's data; unk is 1 from Replay_PlayRecords.
using ReplayEventFn = int32_t (*)(LevelScript* script, const ReplayRecord* record, void* data, int32_t unk);

// 0x821007C8. The handlers by record type.
constexpr int32_t kReplayEventTypes = 122;
extern const ReplayEventFn kReplayEventHandlers[kReplayEventTypes];

// Record type 1's: a handle's transform as ScriptHandleKind_SendTransform sends it. The loader sets its order field.
struct KeyRecord
{
    float position[3];
    uint32_t rotation;            // 0x0C, packed as Quaternion_DecompressAxisAngle reads it
    uint32_t id;                  // 0x10
    uint32_t order;               // 0x14, its place in the list it was loaded into
    const ReplayRecord* next;     // 0x18, the object's next type 1 record; 32 bits on the Xbox
    const ReplayRecord* previous; // 0x1C, and its previous one
};

// Type 25's: a quad's four corners, its values, the entity's id and whether it was added.
struct QuadRecord
{
    float corners[4][3];
    float endDarkness[2];   // 0x30
    float stripStart; // 0x38, where along the strip it starts
    uint32_t id;      // 0x3C
    float lifetime;   // 0x40
    uint8_t wasAdded; // 0x44, set once added
};

struct Vec4;
void Replay_TrackPlayingCue(LevelScript* script, void* sound, const uint32_t* cue, int32_t id); // 0x8251DBE8
void Replay_ApplyPlayCueEvent(LevelScript* script, const uint32_t* cue, int32_t id, const Vec4* position,
                              const Vec4* direction, float volume); // 0x8251DDC8

struct AvatarParams;
struct Entity;
struct ReplayObject;
void Replay_BuildSpawnParams(AvatarParams* params, const AvatarParams* stored); // 0x8251C060
bool AvatarParams_HasAllAssets(const AvatarParams* params);                       // 0x82524160
void Entity_SetUsesRootMotion(Entity* entity, int32_t value);                  // 0x821EF490
Entity* Replay_SpawnAvatar(LevelScript* script, const AvatarParams* stored);        // 0x8251A650, words 2 and 17
Entity* Replay_SpawnScoreboard(LevelScript* script, const AvatarParams* stored);          // 0x8251A590, word 18
Entity* Replay_SpawnMrPatch(LevelScript* script, const AvatarParams* stored);          // 0x8251A4F8, word 22
ReplayObject* Replay_ShowOrSpawnAvatar(LevelScript* script, uint32_t id, const AvatarParams* stored,
                                     int32_t kind); // 0x8251C110

struct LevelScriptEventAnimPlayed;
void Replay_ApplyAvatarPlayAnim(LevelScript* script, const LevelScriptEventAnimPlayed* event); // 0x8251D0F0

struct ModelInstance;
struct ModelInstanceAttachment;
bool ModelInstance_FollowAttachmentPath(ModelInstance* model, const int32_t* path, ModelInstance** end,
                                     ModelInstanceAttachment** attachment); // 0x825272B0

struct VehicleBlock;
void ReplayObjects_DestroyForObject(LevelScript* script, VehicleBlock* block); // 0x825227A0
void Replay_StopFlames(LevelScript* script);                        // 0x82522FF8
void Replay_ApplyEventChain(LevelScript* script, const ReplayRecord* record);          // 0x8251F440
void Replay_ApplyBlockAnimState(VehicleBlock* block, const ReplayRecord* record,
                                     const void* data); // 0x8251EB70, events 35 and 36

struct Effect;
Effect* Replay_SpawnEventEffect(LevelScript* script, void* data); // 0x8251F678, a type 62 record
void Replay_AddModelEffect(LevelScript* script, uint32_t id, uint32_t ownerId, bool entity, int32_t index,
                                     const int32_t* path); // 0x8251F4F8, events 63 and 64
void Replay_ApplyEffectParam(LevelScript* script, uint32_t id, int32_t param,
                                     uintptr_t value); // 0x8251FA70, events 68 to 71
void Replay_PickShownRows(LevelScript* script); // 0x82523220, pairs the score rows
void Replay_PickShownCurves(LevelScript* script); // 0x82523110, pairs the score curves
int32_t Replay_SetUpScoreDisplay(LevelScript* script, const void* data); // 0x825218B8, sets up the scores
bool Asset_IsNoteModel(const AssetId* id);                 // 0x82524218
Entity* Replay_SpawnEventObject(LevelScript* script, const void* data); // 0x8251FFE8, a type 105 record

#define REPLAY_EVENT(name) int32_t name(LevelScript* script, const ReplayRecord* record, void* data, int32_t unk)
REPLAY_EVENT(ReplayEvent_AddKeys);                      // 0x8251BEB8
REPLAY_EVENT(ReplayEvent_AddMovingPart);                       // 0x82519E90
REPLAY_EVENT(ReplayEvent_AddMovingPartBone);                       // 0x8251A100
REPLAY_EVENT(ReplayEvent_SpawnVehicle);                      // 0x8251C528
REPLAY_EVENT(ReplayEvent_AddSkidQuad);                      // 0x8251CAD8
REPLAY_EVENT(ReplayEvent_SetVehicleDamageStage);                      // 0x8251CD38
REPLAY_EVENT(ReplayEvent_SetVehicleFlashTime);                      // 0x8251CCF0
REPLAY_EVENT(ReplayEvent_SetBlockDamageStage);                      // 0x8251CC68
REPLAY_EVENT(ReplayEvent_SetBlockFlashTime);                      // 0x8251CC20
REPLAY_EVENT(ReplayEvent_SpawnBlock);                      // 0x8251E3B8
REPLAY_EVENT(ReplayEvent_PlaceBlock);                      // 0x8251E8E8
REPLAY_EVENT(ReplayEvent_SplitBlock);                      // 0x8251E9C8
REPLAY_EVENT(ReplayEvent_DestroyBlock);                      // 0x8251E490
REPLAY_EVENT(ReplayEvent_SetBlockModelValue);                      // 0x825212C0
REPLAY_EVENT(ReplayEvent_SetBlockAnimState);                      // 0x8251ED48
REPLAY_EVENT(ReplayEvent_PlayBlockAnim);                      // 0x8251EDB8
REPLAY_EVENT(ReplayEvent_SetWorldBounds);                      // 0x8251E270
REPLAY_EVENT(ReplayEvent_NameCueSlider);                      // 0x8251DF28
REPLAY_EVENT(ReplayEvent_SetCueSlider);                      // 0x8251DFF0
REPLAY_EVENT(ReplayEvent_SetCueVolume);                      // 0x8251E130
REPLAY_EVENT(ReplayEvent_AddWaterSheet);                      // 0x8251EE28
REPLAY_EVENT(ReplayEvent_SetWaterLayerLevel);                      // 0x8251EF00
REPLAY_EVENT(ReplayEvent_SwitchLights);                      // 0x8251EE98
REPLAY_EVENT(ReplayEvent_SetFollowedEntity);                      // 0x8251EF80
REPLAY_EVENT(ReplayEvent_SetCameraTarget);                      // 0x8251F168
REPLAY_EVENT(ReplayEvent_SetRide);                      // 0x8251F028
REPLAY_EVENT(ReplayEvent_SpawnEffect);                 // 0x8251F7A8
REPLAY_EVENT(ReplayEvent_AddEntityEffect);                      // 0x8251F5F8
REPLAY_EVENT(ReplayEvent_AddBlockEffect);                      // 0x8251F638
REPLAY_EVENT(ReplayEvent_RemoveEffect);                // 0x8251F858
REPLAY_EVENT(ReplayEvent_ActivateEffect);                      // 0x8251F968
REPLAY_EVENT(ReplayEvent_DeactivateEffect);                      // 0x8251F9F0
REPLAY_EVENT(ReplayEvent_SetEffectParamToShortBlock);                      // 0x8251FB68
REPLAY_EVENT(ReplayEvent_SetEffectParamToLongBlock);                      // 0x8251FC58
REPLAY_EVENT(ReplayEvent_SetEffectParamToNull);                      // 0x8251FBC8
REPLAY_EVENT(ReplayEvent_SetEffectParamToWord);                      // 0x8251FC00
REPLAY_EVENT(ReplayEvent_AddEntityBone);                      // 0x8251F308
REPLAY_EVENT(ReplayEvent_AddBlockBone);                      // 0x8251F1E0
REPLAY_EVENT(ReplayEvent_SetEntityBoneScale);                      // 0x8251F280
REPLAY_EVENT(ReplayEvent_SetSkyModels);                      // 0x8251F3B8
REPLAY_EVENT(ReplayEvent_PushWorldScript);                      // 0x8251FCB8
REPLAY_EVENT(ReplayEvent_LoadAssetBundle);             // 0x8251FD30
REPLAY_EVENT(ReplayEvent_LoadAssetBundleStream);       // 0x8251FDE0
REPLAY_EVENT(ReplayEvent_CreateDecalSet);                      // 0x82520308
REPLAY_EVENT(ReplayEvent_AddDecal);                      // 0x82520368
REPLAY_EVENT(ReplayEvent_StartWorldEffect);                      // 0x82521000
REPLAY_EVENT(ReplayEvent_StopWorldEffect);                      // 0x82520E20
REPLAY_EVENT(ReplayEvent_SetFlameEmission);                      // 0x82521080
REPLAY_EVENT(ReplayEvent_SetRegionWalls);                      // 0x82521198
REPLAY_EVENT(ReplayEvent_SetScreenBlur);                      // 0x82520EB8
REPLAY_EVENT(ReplayEvent_SetEntityModelValue);                      // 0x82521230
REPLAY_EVENT(ReplayEvent_HideObject);                      // 0x825216A0
REPLAY_EVENT(ReplayEvent_ShowObject);                      // 0x82521600
REPLAY_EVENT(ReplayEvent_SpawnGate);                   // 0x82521430
REPLAY_EVENT(ReplayEvent_SetGateState);                      // 0x82521380
REPLAY_EVENT(ReplayEvent_AddRagdollBody);                      // 0x8251A050
REPLAY_EVENT(ReplayEvent_ShowScoreTimeAward);                      // 0x82522648
REPLAY_EVENT(ReplayEvent_SetUpScoresFromOldRecord);                      // 0x82521C10
REPLAY_EVENT(ReplayEvent_SetUpScores);                        // 0x82521D08
REPLAY_EVENT(ReplayEvent_SetShownTime);                      // 0x82521D28
REPLAY_EVENT(ReplayEvent_SetSideScore);                      // 0x82521DC0
REPLAY_EVENT(ReplayEvent_SetSidePlace);                      // 0x82521EF8
REPLAY_EVENT(ReplayEvent_SetPlayerMedalAndPlace);                     // 0x82521FB8
REPLAY_EVENT(ReplayEvent_SetResults);                     // 0x825225A8
REPLAY_EVENT(ReplayEvent_TransitionBegin);             // 0x82521740
REPLAY_EVENT(ReplayEvent_TransitionEnd);               // 0x825217E8
REPLAY_EVENT(ReplayEvent_SpawnObject);                 // 0x82520208
REPLAY_EVENT(ReplayEvent_DestroyObject);               // 0x82520280
REPLAY_EVENT(ReplayEvent_AvatarPlayAnim);              // 0x8251D200
REPLAY_EVENT(ReplayEvent_AvatarClearAnimLayer);        // 0x8251D280
REPLAY_EVENT(ReplayEvent_AvatarSetAnimLayerSpeed);     // 0x8251D360
REPLAY_EVENT(ReplayEvent_AvatarSetAnimLayerWrapMode);                       // 0x8251D2F0
REPLAY_EVENT(ReplayEvent_AvatarSetAnimLayerDirection); // 0x8251D450
REPLAY_EVENT(ReplayEvent_AvatarSetAnimLayerTime);                       // 0x8251D4F0
REPLAY_EVENT(ReplayEvent_AvatarSetAnimSlotDuration);      // 0x8251D560
REPLAY_EVENT(ReplayEvent_AvatarSetAnimLayerPlayFade);                      // 0x8251D660
REPLAY_EVENT(ReplayEvent_AvatarFadeOutAnimLayer);      // 0x8251D6D8
REPLAY_EVENT(ReplayEvent_AvatarHoldAnimLayer);                      // 0x8251D750
REPLAY_EVENT(ReplayEvent_AvatarReleaseAnimLayer);                      // 0x8251D7E8
REPLAY_EVENT(ReplayEvent_SkipUnrecorded);                      // 0x8251D858
REPLAY_EVENT(ReplayEvent_SetObjectTint);               // 0x8251D8E0
REPLAY_EVENT(ReplayEvent_SetObjectScale);                      // 0x8251D988
REPLAY_EVENT(ReplayEvent_SetObjectColour);                      // 0x8251DA60
REPLAY_EVENT(ReplayEvent_SetObjectGlow);                      // 0x8251DB00
REPLAY_EVENT(ReplayEvent_RemoveAvatar);                  // 0x8251FE20
REPLAY_EVENT(ReplayEvent_SpawnAvatar);  // 0x8251C240
REPLAY_EVENT(ReplayEvent_SpawnAvatarWithBody);  // 0x825215A8
REPLAY_EVENT(ReplayEvent_SpawnScoreboard);  // 0x8251C270
REPLAY_EVENT(ReplayEvent_AddBackground);  // 0x8251C368
REPLAY_EVENT(ReplayEvent_CopyBackgroundSettings);  // 0x8251C2A0
REPLAY_EVENT(ReplayEvent_AddStickyBallRope);  // 0x8251C440
REPLAY_EVENT(ReplayEvent_SpawnMrPatch);  // 0x82521578
REPLAY_EVENT(ReplayEvent_SkipObjectValue);  // 0x8251D8B8
REPLAY_EVENT(ReplayEvent_PlayCue); // 0x8251DE78
REPLAY_EVENT(ReplayEvent_PlayCueAt);  // 0x8251DEB8
REPLAY_EVENT(ReplayEvent_PlayCueWithDirection);  // 0x8251DEF0
REPLAY_EVENT(ReplayEvent_StopCue); // 0x8251DCC0
REPLAY_EVENT(ReplayEvent_EnterChallenges);  // 0x8251F0C8
REPLAY_EVENT(ReplayEvent_LeaveChallenges);  // 0x8251F0F0
REPLAY_EVENT(ReplayEvent_EnterCutscene);  // 0x8251F118
REPLAY_EVENT(ReplayEvent_LeaveCutscene);  // 0x8251F140
REPLAY_EVENT(ReplayEvent_AddCamera);  // 0x8251EFE0
REPLAY_EVENT(ReplayEvent_SetPlayerScore); // 0x82521F88
REPLAY_EVENT(ReplayEvent_EnableControls); // 0x82522730
REPLAY_EVENT(ReplayEvent_CreateDigitModels);    // 0x82519DC8, type 110
REPLAY_EVENT(ReplayEvent_ShowScoreScene);    // 0x82519E18, type 111
REPLAY_EVENT(ReplayEvent_SetResultSideScores);    // 0x82522070, type 113
REPLAY_EVENT(ReplayEvent_ShowHologram);    // 0x825220B0, type 114
REPLAY_EVENT(ReplayEvent_SetObjectOpacity);    // 0x825224D0, type 115
REPLAY_EVENT(ReplayEvent_SetVehicleChameleon);    // 0x825223A0, type 116
REPLAY_EVENT(ReplayEvent_SwitchBlockSpotlights);    // 0x825222E8, type 117
REPLAY_EVENT(ReplayEvent_SetObjectFaded);    // 0x82522210, type 118
REPLAY_EVENT(ReplayEvent_SetVehicleWrecked);    // 0x82522188, type 119
REPLAY_EVENT(ReplayEvent_OffsetMovingPartByBody);    // 0x82522150, type 120
#undef REPLAY_EVENT
