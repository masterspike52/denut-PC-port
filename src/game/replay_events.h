#pragma once

#include <cstdint>

#include "core/asset_id.h"

struct LevelScript;
struct ReplayRecord;

// A replay event's handler: plays the record's data; unk is 1 from WorldHook7_helper_821BE2B8.
using ReplayEventFn = int32_t (*)(LevelScript* script, const ReplayRecord* record, void* data, int32_t unk);

// 0x821007C8. The handlers by record type.
constexpr int32_t kReplayEventTypes = 122;
extern const ReplayEventFn kReplayEventHandlers[kReplayEventTypes];

// Record type 1's: a handle's transform as DataRef_82004B6C sends it. The loader sets its order field.
struct KeyRecord
{
    float position[3];
    uint32_t rotation;            // 0x0C, packed as Quaternion_Decompress32_825260C0 reads it
    uint32_t id;                  // 0x10
    uint32_t order;               // 0x14, its place in the list it was loaded into
    const ReplayRecord* next;     // 0x18, the object's next type 1 record; 32 bits on the Xbox
    const ReplayRecord* previous; // 0x1C, and its previous one
};

// Type 25's: a quad's four corners, its values, the entity's id and whether it was added.
struct QuadRecord
{
    float corners[4][3];
    float unk30[2];   // 0x30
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
void SlaveNetParty_util_8251C060(AvatarParams* params, const AvatarParams* stored); // 0x8251C060
bool SlaveNetParty_util_82524160(const AvatarParams* params);                       // 0x82524160
void FnTable821007C8_util_821EF490(Entity* entity, int32_t value);                  // 0x821EF490
Entity* SlaveNetParty_vf51(LevelScript* script, const AvatarParams* stored);        // 0x8251A650, words 3 and 17
Entity* DataRef_8214AB44(LevelScript* script, const AvatarParams* stored);          // 0x8251A590, word 18
Entity* DataRef_8214AE1C(LevelScript* script, const AvatarParams* stored);          // 0x8251A4F8, word 22
ReplayObject* FnTable821007C8_shared(LevelScript* script, uint32_t id, const AvatarParams* stored,
                                     int32_t kind); // 0x8251C110

struct LevelScriptEvent4;
void Replay_ApplyAvatarPlayAnim(LevelScript* script, const LevelScriptEvent4* event); // 0x8251D0F0

struct ModelInstance;
struct ModelInstanceAttachment;
bool FnTable821007C8_shared_825272B0(ModelInstance* model, const int32_t* path, ModelInstance** end,
                                     ModelInstanceAttachment** attachment); // 0x825272B0

struct VehicleBlock;
void ReplayObjects_DestroyForObject(LevelScript* script, VehicleBlock* block); // 0x825227A0
void WorldHook1_callback_helper_82522FF8(LevelScript* script);                        // 0x82522FF8
void Replay_ApplyEventChain(LevelScript* script, const ReplayRecord* record);          // 0x8251F440
void FnTable821007C8_shared_8251EB70(VehicleBlock* block, const ReplayRecord* record,
                                     const void* data); // 0x8251EB70, events 35 and 36

struct Effect;
Effect* Replay_SpawnEventEffect(LevelScript* script, void* data); // 0x8251F678, a type 62 record
void FnTable821007C8_shared_8251F4F8(LevelScript* script, uint32_t id, uint32_t ownerId, bool entity, int32_t index,
                                     const int32_t* path); // 0x8251F4F8, events 63 and 64
void FnTable821007C8_shared_8251FA70(LevelScript* script, uint32_t id, int32_t param,
                                     uintptr_t value); // 0x8251FA70, events 68 to 71
void FnTable821007C8_util_82523220(LevelScript* script); // 0x82523220, pairs the score rows
void FnTable821007C8_util_82523110(LevelScript* script); // 0x82523110, pairs the score curves
int32_t FnTable821007C8_util_825218B8(LevelScript* script, const void* data); // 0x825218B8, sets up the scores
bool Asset_IsNoteModel(const AssetId* id);                 // 0x82524218
Entity* Replay_SpawnEventObject(LevelScript* script, const void* data); // 0x8251FFE8, a type 105 record

#define REPLAY_EVENT(name) int32_t name(LevelScript* script, const ReplayRecord* record, void* data, int32_t unk)
REPLAY_EVENT(FnTable821007C8_1);                      // 0x8251BEB8
REPLAY_EVENT(FnTable821007C8_2);                       // 0x82519E90
REPLAY_EVENT(FnTable821007C8_3);                       // 0x8251A100
REPLAY_EVENT(FnTable821007C8_24);                      // 0x8251C528
REPLAY_EVENT(FnTable821007C8_25);                      // 0x8251CAD8
REPLAY_EVENT(FnTable821007C8_26);                      // 0x8251CD38
REPLAY_EVENT(FnTable821007C8_27);                      // 0x8251CCF0
REPLAY_EVENT(FnTable821007C8_28);                      // 0x8251CC68
REPLAY_EVENT(FnTable821007C8_29);                      // 0x8251CC20
REPLAY_EVENT(FnTable821007C8_30);                      // 0x8251E3B8
REPLAY_EVENT(FnTable821007C8_31);                      // 0x8251E8E8
REPLAY_EVENT(FnTable821007C8_32);                      // 0x8251E9C8
REPLAY_EVENT(FnTable821007C8_33);                      // 0x8251E490
REPLAY_EVENT(FnTable821007C8_34);                      // 0x825212C0
REPLAY_EVENT(FnTable821007C8_35);                      // 0x8251ED48
REPLAY_EVENT(FnTable821007C8_36);                      // 0x8251EDB8
REPLAY_EVENT(FnTable821007C8_38);                      // 0x8251E270
REPLAY_EVENT(FnTable821007C8_44);                      // 0x8251DF28
REPLAY_EVENT(FnTable821007C8_45);                      // 0x8251DFF0
REPLAY_EVENT(FnTable821007C8_46);                      // 0x8251E130
REPLAY_EVENT(FnTable821007C8_47);                      // 0x8251EE28
REPLAY_EVENT(FnTable821007C8_48);                      // 0x8251EF00
REPLAY_EVENT(FnTable821007C8_49);                      // 0x8251EE98
REPLAY_EVENT(FnTable821007C8_50);                      // 0x8251EF80
REPLAY_EVENT(FnTable821007C8_51);                      // 0x8251F168
REPLAY_EVENT(FnTable821007C8_52);                      // 0x8251F028
REPLAY_EVENT(ReplayEvent_SpawnEffect);                 // 0x8251F7A8
REPLAY_EVENT(FnTable821007C8_63);                      // 0x8251F5F8
REPLAY_EVENT(FnTable821007C8_64);                      // 0x8251F638
REPLAY_EVENT(ReplayEvent_RemoveEffect);                // 0x8251F858
REPLAY_EVENT(FnTable821007C8_66);                      // 0x8251F968
REPLAY_EVENT(FnTable821007C8_67);                      // 0x8251F9F0
REPLAY_EVENT(FnTable821007C8_68);                      // 0x8251FB68
REPLAY_EVENT(FnTable821007C8_69);                      // 0x8251FC58
REPLAY_EVENT(FnTable821007C8_70);                      // 0x8251FBC8
REPLAY_EVENT(FnTable821007C8_71);                      // 0x8251FC00
REPLAY_EVENT(FnTable821007C8_72);                      // 0x8251F308
REPLAY_EVENT(FnTable821007C8_73);                      // 0x8251F1E0
REPLAY_EVENT(FnTable821007C8_74);                      // 0x8251F280
REPLAY_EVENT(FnTable821007C8_75);                      // 0x8251F3B8
REPLAY_EVENT(FnTable821007C8_76);                      // 0x8251FCB8
REPLAY_EVENT(ReplayEvent_LoadAssetBundle);             // 0x8251FD30
REPLAY_EVENT(ReplayEvent_LoadAssetBundleStream);       // 0x8251FDE0
REPLAY_EVENT(FnTable821007C8_79);                      // 0x82520308
REPLAY_EVENT(FnTable821007C8_80);                      // 0x82520368
REPLAY_EVENT(FnTable821007C8_81);                      // 0x82521000
REPLAY_EVENT(FnTable821007C8_82);                      // 0x82520E20
REPLAY_EVENT(FnTable821007C8_83);                      // 0x82521080
REPLAY_EVENT(FnTable821007C8_84);                      // 0x82521198
REPLAY_EVENT(FnTable821007C8_85);                      // 0x82520EB8
REPLAY_EVENT(FnTable821007C8_86);                      // 0x82521230
REPLAY_EVENT(FnTable821007C8_87);                      // 0x825216A0
REPLAY_EVENT(FnTable821007C8_88);                      // 0x82521600
REPLAY_EVENT(ReplayEvent_SpawnGate);                   // 0x82521430
REPLAY_EVENT(FnTable821007C8_90);                      // 0x82521380
REPLAY_EVENT(FnTable821007C8_92);                      // 0x8251A050
REPLAY_EVENT(FnTable821007C8_93);                      // 0x82522648
REPLAY_EVENT(FnTable821007C8_96);                      // 0x82521C10
REPLAY_EVENT(DataRef_82100988);                        // 0x82521D08
REPLAY_EVENT(FnTable821007C8_97);                      // 0x82521D28
REPLAY_EVENT(FnTable821007C8_98);                      // 0x82521DC0
REPLAY_EVENT(FnTable821007C8_99);                      // 0x82521EF8
REPLAY_EVENT(FnTable821007C8_101);                     // 0x82521FB8
REPLAY_EVENT(FnTable821007C8_102);                     // 0x825225A8
REPLAY_EVENT(ReplayEvent_TransitionBegin);             // 0x82521740
REPLAY_EVENT(ReplayEvent_TransitionEnd);               // 0x825217E8
REPLAY_EVENT(ReplayEvent_SpawnObject);                 // 0x82520208
REPLAY_EVENT(ReplayEvent_DestroyObject);               // 0x82520280
REPLAY_EVENT(ReplayEvent_AvatarPlayAnim);              // 0x8251D200
REPLAY_EVENT(ReplayEvent_AvatarClearAnimLayer);        // 0x8251D280
REPLAY_EVENT(ReplayEvent_AvatarSetAnimLayerSpeed);     // 0x8251D360
REPLAY_EVENT(FnTable821007C8_7);                       // 0x8251D2F0
REPLAY_EVENT(ReplayEvent_AvatarSetAnimLayerDirection); // 0x8251D450
REPLAY_EVENT(FnTable821007C8_9);                       // 0x8251D4F0
REPLAY_EVENT(ReplayEvent_AvatarSetAnimSlotSpeed);      // 0x8251D560
REPLAY_EVENT(FnTable821007C8_11);                      // 0x8251D660
REPLAY_EVENT(ReplayEvent_AvatarFadeOutAnimLayer);      // 0x8251D6D8
REPLAY_EVENT(FnTable821007C8_13);                      // 0x8251D750
REPLAY_EVENT(FnTable821007C8_14);                      // 0x8251D7E8
REPLAY_EVENT(FnTable821007C8_15);                      // 0x8251D858
REPLAY_EVENT(ReplayEvent_SetObjectTint);               // 0x8251D8E0
REPLAY_EVENT(FnTable821007C8_18);                      // 0x8251D988
REPLAY_EVENT(FnTable821007C8_19);                      // 0x8251DA60
REPLAY_EVENT(FnTable821007C8_20);                      // 0x8251DB00
REPLAY_EVENT(ReplayEvent_HideAvatar);                  // 0x8251FE20
REPLAY_EVENT(FnTable821007C8_21);  // 0x8251C240
REPLAY_EVENT(FnTable821007C8_23);  // 0x825215A8
REPLAY_EVENT(FnTable821007C8_58);  // 0x8251C270
REPLAY_EVENT(FnTable821007C8_59);  // 0x8251C368
REPLAY_EVENT(FnTable821007C8_60);  // 0x8251C2A0
REPLAY_EVENT(FnTable821007C8_61);  // 0x8251C440
REPLAY_EVENT(FnTable821007C8_91);  // 0x82521578
REPLAY_EVENT(FnTable821007C8_16);  // 0x8251D8B8
REPLAY_EVENT(ReplayEvent_PlayCue); // 0x8251DE78
REPLAY_EVENT(FnTable821007C8_40);  // 0x8251DEB8
REPLAY_EVENT(FnTable821007C8_41);  // 0x8251DEF0
REPLAY_EVENT(ReplayEvent_StopCue); // 0x8251DCC0
REPLAY_EVENT(FnTable821007C8_53);  // 0x8251F0C8
REPLAY_EVENT(FnTable821007C8_54);  // 0x8251F0F0
REPLAY_EVENT(FnTable821007C8_55);  // 0x8251F118
REPLAY_EVENT(FnTable821007C8_56);  // 0x8251F140
REPLAY_EVENT(FnTable821007C8_57);  // 0x8251EFE0
REPLAY_EVENT(FnTable821007C8_100); // 0x82521F88
REPLAY_EVENT(FnTable821007C8_107); // 0x82522730
REPLAY_EVENT(DataRef_82100980);    // 0x82519DC8, type 110
REPLAY_EVENT(DataRef_82100984);    // 0x82519E18, type 111
REPLAY_EVENT(DataRef_8210098C);    // 0x82522070, type 113
REPLAY_EVENT(DataRef_82100990);    // 0x825220B0, type 114
REPLAY_EVENT(DataRef_82100994);    // 0x825224D0, type 115
REPLAY_EVENT(DataRef_82100998);    // 0x825223A0, type 116
REPLAY_EVENT(DataRef_8210099C);    // 0x825222E8, type 117
REPLAY_EVENT(DataRef_821009A0);    // 0x82522210, type 118
REPLAY_EVENT(DataRef_821009A4);    // 0x82522188, type 119
REPLAY_EVENT(DataRef_821009A8);    // 0x82522150, type 120
#undef REPLAY_EVENT
