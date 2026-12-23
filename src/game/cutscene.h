#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/asset_handlers.h"
#include "game/worlds.h"

// The header of an event in an events asset; its data follows, and kAnimEventSizes gives each type's size.
struct CutsceneEvent
{
    uint32_t unk00;
    float startTime; // 0x04, when it starts
    float endTime;   // 0x08, when it ends; 0 for an event with no length
    uint16_t type;   // 0x0C, its type, indexing g_animEventTypes; 0 ends the list
    uint16_t unk0E;
};

// What the event handlers share, 0xA0 in a cutscene.
struct CutsceneEventState
{
    void* cues[3];             // 0x00, cues the handlers started; Cutscene_End stops those still playing
    uint32_t unk0C;            // 0x0C
    uint32_t activeEventValue; // 0x10
};

// An actor of a playing cutscene, 48 bytes on the Xbox; the actors follow the cutscene in its allocation.
struct CutsceneActor
{
    uint8_t unk00[0x10];
    Entity* entity;        // 0x10, its entity
    CutsceneEvent* events; // 0x14, its events asset
    uint32_t unk18;         // 0x18
    int32_t skipsAnimation; // 0x1C, while set Cutscene_UpdateActors leaves its animation alone
    int32_t worldUpdates;   // 0x20, while set Cutscene_UpdateActors doesn't update the entity
    int32_t isSpawned;      // 0x24, set once spawned
    Entity* spawnedEntity;  // 0x28, what the spawn callback made
    uint8_t unk2C[4];
};

// A playing cutscene; offsets in comments are the Xbox's.
struct Cutscene
{
    Vec4 cameraOrigin;      // 0x00, where its camera path is placed
    Vec4 cameraScale;       // 0x10, (1, 1, 1, 1) at first; scales the camera path
    Vec4 blendFromPosition; // 0x20, the camera position blended from while blendTimeLeft runs down
    Vec4 blendFromRotation; // 0x30, (0, 0, 0, 1) at first; the camera rotation blended from
    float blendTimeLeft;    // 0x40, -1 at first; Cutscene_SeekNormalized zeroes it
    float blendTime;        // 0x44, likewise
    uint8_t unk48[8];
    CutscenePlayer* player; // 0x50, the player it plays in
    float cameraAngles[3];  // 0x54, the camera path's rotation as angles
    CutsceneEvent* events; // 0x60, its events asset
    int32_t cameraIndex;   // 0x64, its asset's cameraCount less one
    int32_t isCameraCut;   // 0x68
    WorldPad* pad;         // 0x6C, its pad, made with flag 0x40
    int32_t isSkipped;     // 0x70, while set World_util_8225F138 counts it as done
    int32_t showsSkipPrompt; // 0x74, set while the skip prompt shows
    float time;              // 0x78, the time
    float previousTime;      // 0x7C, the time before the last step
    float cameraCutTime;     // 0x80
    float length;            // 0x84, its length
    float timeStep;          // 0x88
    CutsceneAsset* asset;  // 0x8C, its asset
    int32_t actorCount;    // 0x90, how many actors
    CutsceneActor* actors; // 0x94, its actors
    Entity* avatar;        // 0x98, the world's avatar when it was made
    uint8_t unk9C[4];
    CutsceneEventState eventState; // 0xA0
    float lookAheadDistance; // 0xB4, 6 at first
    int32_t unkB8;           // 0xB8
    void (*valueCallback)(Cutscene* cutscene, void* context, uint32_t value); // 0xBC, gets type 17 events' value
    void* valueContext;                                                       // 0xC0, valueCallback's context
    AssetId assetId;          // 0xC4, its asset's id
    int32_t holdCount;        // 0xC8, how many holds pause it
    int32_t autoReleasesHold; // 0xCC, while set a step releases a hold unless s_keepsCutsceneHeld says otherwise
    void (*releaseCallback)(Cutscene* cutscene, void* context, int32_t unk); // 0xD0, once the last hold is released
    void* releaseContext;   // 0xD4, releaseCallback's context
    uint32_t flags;         // 0xD8, flags: 0x40 makes pad, 8 leaves the cues alone on a hold
    int32_t isHeldByDialog; // 0xDC, held by a dialog
    int32_t seeksToEnd;     // 0xE0, seek to the end once the dialog is done
    float seekTime;         // 0xE4, otherwise where to seek; -1 for nowhere
    int32_t dialogId;       // 0xE8, the dialog playing, or -1
    void (*stopDialog)(Cutscene* cutscene); // 0xEC, stops that dialog
    int32_t unkF0;                      // 0xF0
};

// An anim event type: what runs as its events start, end, run and finish, and what runs on each as it loads.
using AnimEventHandler = void (*)(Cutscene* cutscene, CutsceneEventState* state, CutsceneEvent* event, Entity* actor,
                                  int32_t phase);
struct AnimEventType
{
    AnimEventHandler handler;             // 0x00
    void (*onLoad)(CutsceneEvent* event); // 0x04
};
constexpr int kAnimEventTypeCount = 62;
extern AnimEventType g_animEventTypes[kAnimEventTypeCount]; // Engine_Init sets 15 and 16
extern const uint32_t kAnimEventSizes[kAnimEventTypeCount]; // each type's event size

// The phases Cutscene_DispatchEvents passes: started, ended, running, and finished early.
constexpr int32_t kAnimEventStart = 0;
constexpr int32_t kAnimEventEnd = 1;
constexpr int32_t kAnimEventRun = 2;
constexpr int32_t kAnimEventFinish = 3;

void Cutscene_DispatchEvents(Cutscene* cutscene, CutsceneEventState* state, CutsceneEvent* events, Entity* actor,
                             float time, float previous, int32_t finish, int32_t skip); // 0x822D2058
void Cutscene_FinishEvents(Cutscene* cutscene, CutsceneEventState* state, CutsceneEvent* events, Entity* actor,
                           float time, float previous); // 0x822D21C0
void Cutscene_PrecacheEventAssets(CutsceneEvent* events); // 0x822D2328
void Cutscene_LoadEvents(Cutscene* cutscene, const AssetId* id); // 0x822D5178
Cutscene* Cutscene_Create(CutscenePlayer* player, int32_t actors, CutsceneAsset* asset, float length,
                          uint32_t flags); // 0x822D4640
Cutscene* Cutscene_Begin(CutscenePlayer* player, const AssetId* id, uint32_t flags, Camera* camera); // 0x822D4788
void Cutscene_End(Cutscene* cutscene, CutscenePlayer* player); // 0x822D4920
void Cutscene_SpawnActors(Cutscene* cutscene, GameWorld* world, const CutsceneAsset* asset, int32_t unk,
                          int32_t cutsceneUpdates, CutsceneSpawnCallback spawn); // 0x822D4DB0
Entity* Cutscene_CreateActor(Cutscene* cutscene, const CutsceneAsset* asset, int32_t index, int32_t unk); // 0x822D4FD0
void Cutscene_StartActorAnim(const CutsceneAsset* asset, Entity* entity, GameWorld* world,
                             int32_t index); // 0x822D4B80
void Cutscene_UpdateActors(Cutscene* cutscene, GameWorld* world, float time); // 0x822D5980
void Cutscene_SeekNormalized(Cutscene* cutscene, float time, bool dispatchEvents); // 0x822D5B78
int32_t Cutscene_FindActorIndex(const Cutscene* cutscene, uint8_t id); // 0x822D5DB0
void Cutscene_DestroyActor(Cutscene* cutscene, int32_t index); // 0x822D5DF8
void EntityAvatarShowDownTownCraneSmall_util(Cutscene* cutscene, int32_t hold); // 0x822D5C80
int32_t WorldHook4_util_82264F38(Cutscene* cutscene, Camera* camera, float step); // 0x82264F38, 1 once done

void CutscenePlayer_StopAll(CutscenePlayer* player); // 0x822D5E90
Cutscene* CutscenePlayer_Play(CutscenePlayer* player, const AssetId* id, int32_t blendsCameraKeys, int32_t canSkip,
                              uint32_t endsWhenDone); // 0x822D5F80
void CutscenePlayer_Stop(CutscenePlayer* player, Cutscene* cutscene); // 0x822D60D8
void CutscenePlayer_Update(CutscenePlayer* player); // 0x822D6168

// A keyed channel of a camera path, 12 bytes in the asset.
struct CutsceneCameraChannel // 0x822D6408
{
    uint16_t keyCount; // 0x00, the key count
    uint8_t unk02[2];
    float length;  // 0x04, the length the keys span
    uint32_t keys; // 0x08, the keys, a Caff address
};
// A camera of a cutscene asset, 148 bytes: position x, y, z and rotation x, y, z, w, then the channel for the
// camera's focalLength and four for its depthOfField.
struct CutsceneCamera
{
    uint32_t unk00;
    CutsceneCameraChannel channels[12]; // 0x04
};
static_assert(sizeof(CutsceneCamera) == 148);
float CutsceneTrack_GetKeyPair(const CutsceneCameraChannel* channel, float time, float* first,
                               float* second); // 0x822D6408
float CutsceneTrack_SampleStep(const CutsceneCameraChannel* channel, float time); // 0x822D6518
// Path is three channels, x, y and z.
void WorldHook4_util_82265750(const void* path, float time, Vec4* out, int32_t blend); // 0x82265750
void WorldHook4_util_82265440(Cutscene* cutscene, Camera* camera); // 0x82265440
void WorldHook4_util_helper_822652B0(const CutsceneCameraChannel* x, const CutsceneCameraChannel* y, const CutsceneCameraChannel* z,
                                     const CutsceneCameraChannel* w, float time, Vec4* out); // 0x822652B0
int32_t WorldHook4_util_helper_822750A8(const CutsceneCameraChannel* channels, float length, float time, int32_t frames,
                                        float* cutTime); // 0x822750A8
void WorldHook4_util_helper_822D5268(const Cutscene* cutscene, Vec4* position, Vec4* rotation,
                                     float time); // 0x822D5268
void WorldHook4_util_helper_822D5830(const Cutscene* cutscene, float* a, float* b, float* c, float* d, float time,
                                     int32_t blend); // 0x822D5830
void WorldHook4_helper_8226EB00(CutscenePlayer* player); // 0x8226EB00

void ScriptCommand_Actors_helper(void* context, const AssetId* id); // 0x822D2268
ParticleSpawnParams* Group822D1F70(Entity* entity, const ParticleSpawnAttach* attach); // 0x822D1F70
extern ParticleSpawnAttach g_particleSpawnAttach; // how cutscene events 19 to 21 and avatar callouts attach particles

// The anim event handlers: cutscene, state, event, actor, phase.
void Unreferenced_822D2410(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);  // 0x822D2410
void Unreferenced_822D2450(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);  // 0x822D2450
void DataRef_82D9CB98(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D2470
void DataRef_82D9CBA0(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D24E0
void Unreferenced_822D2550(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);  // 0x822D2550
void Unreferenced_822D25D0(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);  // 0x822D25D0
void DataRef_82D9CC18(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D27F0
void DataRef_82D9CAC0(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D28E8
void Asset_Get_wrapper(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);      // 0x822D2908
void DataRef_82D9CB58(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D2948
void DataRef_82D9CB60(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D29A0
void DataRef_82D9CB68(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D2A08
void Unreferenced_822D2A60(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);  // 0x822D2A60
void DataRef_82D9CB90(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D2B08
void UsesStr_Music_822D2B78(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t); // 0x822D2B78
void DataRef_82D9CBD8(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D2C40
void DataRef_82D9CB70(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D2CA8
void DataRef_82D9CB78(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D2E00
void Unreferenced_822D2F20(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);  // 0x822D2F20
void DataRef_82D9CAE8(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D2F40
void DataRef_82D9CB20(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D3000
void DataRef_82D9CB40(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D3100
void DataRef_82D9CB28(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D3268
void Unreferenced_822D3338(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);  // 0x822D3338
void Unreferenced_822D3400(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);  // 0x822D3400
void DataRef_82D9CB38(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D34D0
void DataRef_82D9CB48(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D3568
void DataRef_82D9CBA8(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D35D8
void DataRef_82D9CBB0(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D3670
void DataRef_82D9CBB8(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D37E8
void CutsceneEvent_SetActorTint(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t); // 0x822D3908
void DataRef_82D9CBD0(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D39B8
void DataRef_82D9CBE0(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D3A48
void DataRef_82D9CBE8(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D3AD8
void DataRef_82D9CBF0(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D3B80
void DataRef_82D9CBF8(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D3BF8
void DataRef_82D9CC00(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D3C30
void DataRef_82D9CC10(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D3CE0
void DataRef_82D9CAD0(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D3CF0
void DataRef_82D9CAD8(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D3E60
void DataRef_82D9CAE0(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D3FD0
void CutsceneEvent_PlaySound(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t); // 0x822D4140
void DataRef_82D9CC08(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D4208
void DataRef_82D9CC20(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D4308
void CutsceneEvent_PlayActorSound(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t); // 0x822D4460
void CutsceneEvent_PlayCue(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);  // 0x822D44D8
void DataRef_82D9CB50(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D4578
void DataRef_82D9CB80(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D45B0
void DataRef_82D9CB88(Cutscene*, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t);       // 0x822D4610
