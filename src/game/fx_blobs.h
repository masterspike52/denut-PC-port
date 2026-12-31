#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/effect_manager.h"
#include "game/worlds.h"

struct D3DPixelShader;
struct D3DSurface;
struct D3DVertexBuffer;
struct D3DVertexShader;

// A blob's four corners in FxBlobs' vertex buffer, 28 bytes each.
struct FxBlobCorner
{
    float position[3];  // 0x00, where it is
    float size;         // 0x0C, its size, 0 while hidden
    uint32_t corner[1]; // 0x10, the corner, as halves of +-2
    float spawnTime;    // 0x14, when it was spawned
    float endTime;      // 0x18, when it ends
};

// A blob, 80 bytes on the Xbox.
struct FxBlob
{
    float launchPosition[3]; // 0x00, where it was at launchTime
    float position[3];       // 0x0C, where it is
    float unk18[3];
    float velocity[3];    // 0x24, its velocity
    float gravity;        // 0x30, its gravity
    float bounce;         // 0x34, how much of its speed a bounce keeps; 0 stops it
    float minBounceSpeed; // 0x38, the speed under which a bounce stops it
    float unk3C;
    float size;     // 0x40, its size
    float unk44;
    float launchTime; // 0x48, the time launchPosition is for
    int32_t collides; // 0x4C, set when it collides with the world
};

// A set of blobs of one type, drawn as metaballs; 152 bytes on the Xbox.
struct FxBlobs
{
    uint8_t drawnInViewport[2];  // 0x00, set per viewport while it has blobs to draw
    uint8_t unk02[2];
    int32_t keepsLiveBlobs;   // 0x04, 1: a slot whose blob hasn't ended yet isn't reused
    uint32_t slotCount;       // 0x08, the slots, at most 100000
    uint32_t nextSlot;        // 0x0C, the next slot
    int32_t instanceCount;    // 0x10, the instances spawning into it
    float lastEndTime;        // 0x14, when its last blob ends
    float unk18;              // 0x18, 0.5
    float unk1C;              // 0x1C, 1
    float unk20;              // 0x20, 3
    float unk24;              // 0x24, 5
    float colour[4];          // 0x28, its colour, red first
    D3DSurface* screenTarget; // 0x38, a screen-sized target
    uint8_t screenTexture[0x34]; // 0x3C, a screen-sized D3DTexture header
    D3DVertexShader* ballVertexShader;    // 0x70, fxBlobsVertexShaderBall
    D3DPixelShader* ballPixelShader;      // 0x74, fxBlobsPixelShaderBall
    D3DVertexShader* restoreVertexShader; // 0x78, fxBlobsRestoreVertexShader
    D3DPixelShader* restorePixelShader;   // 0x7C, fxBlobsRestorePixelShader
    D3DVertexShader* combineVertexShader; // 0x80, fxBlobsCombineVertexShader
    D3DPixelShader* combinePixelShader;   // 0x84, fxBlobsCombinePixelShader
    D3DVertexBuffer* vertexBuffer;        // 0x88, four FxBlobCorner per slot
    FxBlobCorner* corners;                  // 0x8C, vertexBuffer's data, as locked
    FxBlob* blobs;                    // 0x90, a blob per slot
    uint8_t* isTrailHead;                 // 0x94, per slot: set for a trail's head, which moves itself
};

// A trail of blobs: a head that moves and six that follow it. 64 bytes on the Xbox.
struct FxBlobTrail
{
    Vec4 lastHeadPosition;    // 0x00, where the head was last update
    float spawnTime;          // 0x10, when it was spawned
    float duration;           // 0x14, how long it lasts
    float headSize;           // 0x18, the head's size
    int32_t slots[7];         // 0x1C, the slots of the head and its followers, -1 for none
    uint32_t updateCount;     // 0x38, how many updates it has followed
    FxBlobTrail* next; // 0x3C, the next
};

// An instance of a blob set, 8 bytes on the Xbox.
struct FxBlobsInstance
{
    FxBlobs* blobSet;               // 0x00
    FxBlobTrail* firstTrail; // 0x04, its trails, newest first
};

// A blob set and its type, 12 bytes on the Xbox.
struct FxBlobSetEntry
{
    FxBlobs* blobSet;        // 0x00
    uint32_t type;           // 0x04, the type
    FxBlobSetEntry* next; // 0x08, the next
};

// An entry of the instance list, 8 bytes on the Xbox.
struct FxBlobsInstanceEntry
{
    FxBlobsInstance* instance; // 0x00
    FxBlobsInstanceEntry* next;   // 0x04, the next
};

// A kind 1 effect's asset.
struct FxBlobsEffectAsset
{
    uint8_t unk00[4];
    uint32_t soundCue;  // 0x04, its sound cue
    uint32_t blobType;  // 0x08, the blob type, 0 to 2
    uint32_t slotCount; // 0x0C, the slots its blob set gets
    uint8_t unk10[8];
    int32_t blobsCollide;   // 0x18, set when its blobs collide with the world
    int32_t inheritsMotion; // 0x1C, set when its blobs take on the effect's motion
    int32_t isBurst;        // 0x20, set for one burst of spawnRate blobs, which ends the effect
    uint8_t unk24[0xC];
    float offsetMin[3];   // 0x30, the least offset a blob spawns at
    float offsetMax[3];   // 0x3C, the most
    float sizeMin;        // 0x48, the least size
    float sizeMax;        // 0x4C, the most
    float velocityMin[3]; // 0x50, the least velocity, along the effect's sideways, up and axis
    float velocityMax[3]; // 0x5C, the most
    float gravity;        // 0x68, the gravity
    float bounce;         // 0x6C, the bounce
    float minBounceSpeed; // 0x70, the speed under which a bounce stops a blob
    float durationMin;    // 0x74, the least time a blob lasts
    float durationMax;    // 0x78, the most
    float spawnRate;      // 0x7C, the blobs per time unit, or per burst
};

// A kind 1 effect's instance: it spawns trails of blobs. 144 bytes on the Xbox.
class FxBlobsEffectInstance final : public EffectInstance // 0x821137CC
{
public:
    // The Xbox's r8 is the colour, as bytes, that the effect's id argument carries for this kind.
    FxBlobsEffectInstance(Effect* effect, FxBlobsInstance* instance, const FxBlobsEffectAsset* asset, float time,
                  const uint8_t* colour, GameWorld* world); // 0x822FA468
    int32_t SetParameter(int32_t param, uintptr_t value) override { return EffectInstance::SetParameter(param, value); } // 0x8231A8C8
    ~FxBlobsEffectInstance() override; // 0x822FA738, its deleting form 0x822FA6E0
    void Update(float time);           // 0x822FA7B8

    FxBlobsInstance* blobsInstance;       // 0x08
    const FxBlobsEffectAsset* blobsAsset; // 0x0C, its asset
    float lastSpawnTime;                  // 0x10, when it last spawned
    float spawnInterval;                  // 0x14, the time between blobs
    uint8_t unk18[8];
    Vec4 sideAxis;          // 0x20, sideways of the effect's axis
    Vec4 upAxis;            // 0x30, up from it
    Vec4 axis;              // 0x40, the effect's axis
    Vec4 lastPosition;      // 0x50, where the effect was last update
    Vec4 currentPosition;   // 0x60, where it is
    uint8_t needsPlacement; // 0x70, set until it has been placed
    uint8_t hasSound;       // 0x71, set when its asset's cue exists
    uint8_t unk72[2];
    AudioEmitterHandle sound;       // 0x74
    GameWorld* ownerWorld;          // 0x80, the world
    float cameraDistanceSquared[2]; // 0x84, its squared distance from each viewport's camera
    uint32_t blobType;              // 0x8C, the blob type
};

// The effect manager's system 1 (0x30): blob effects, sharing a blob set per type. 28 bytes on the Xbox.
class FxBlobsSystem final : public EffectRenderer // 0x821137D8
{
public:
    explicit FxBlobsSystem(EffectManager* manager)
        : EffectRenderer(manager), typeInstances{nullptr, nullptr, nullptr}, ownerWorld(manager->world)
    {
    }
    ~FxBlobsSystem() override; // 0x822FD240, its deleting form 0x822FD1E8
    EffectInstance* CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void* extra) override; // 0x822FD2D0
    // Marks the blob sets in use, then updates each instance, removing the effects that are done and not held.
    void Update(GameWorld* world, float time) override; // 0x822FD3B8
    void StepAfterPhysics(float time, float step, GameWorld* world) override; // 0x822FD590
    void DrawEarly(float, uint32_t) override {}
    void DrawMiddle(float, uint32_t) override {}
    void DrawLate(float, uint32_t) override {}
    void ReleaseUnused(float time) override; // 0x822FD630, drops the blob sets nothing uses

    FxBlobsInstance* typeInstances[3]; // 0x0C, per blob type
    GameWorld* ownerWorld;             // 0x18, the world
};

// Makes a set of count blobs (at most 100000) in the colour, 0xRRGGBBAA; null when count is 0 or it fails.
FxBlobs* FxBlobs_Create(uint32_t colour, uint32_t count); // 0x822FD930
void FxBlobs_Destroy(FxBlobs* blobs);                       // 0x822FDE28
// Moves each live blob for the time, bouncing those that collide off the world.
void FxBlobs_MoveBlobs(FxBlobs* blobs, GameWorld* world, float time); // 0x822FE810
// Spawns a trail at the position, its head flagged to collide as asked.
void FxBlobs_SpawnBlob(FxBlobsInstance* instance, const Vec4* position, const Vec4* velocity, float gravity,
                       float bounce, float minSpeed, float size, float time, float duration,
                       int32_t collide); // 0x822FAF28
// Moves each trail's followers after its head and drops the trails that are done.
void FxBlobsInstance_UpdateBlobs(FxBlobsInstance* instance, float time, float step); // 0x822FC3B0
// A new instance of the type's blob set, made with the manager's colour (type 0) or the type's, and count slots.
FxBlobsInstance* FxBlobsManager_AddInstance(FxBlobsManager* manager, const EffectManager* effects, uint32_t type,
                                            uint32_t count); // 0x822FD6D0
void FxBlobsManager_RemoveInstance(FxBlobsManager* manager, FxBlobsInstance* instance); // 0x822FD828
Vec4* FxBlobs_FillVertexConstants(Vec4* out, float time, int32_t viewport);       // 0x822FECD0
void FxBlobs_Render(FxBlobs* blobs, float time, uint32_t viewport);                    // 0x822FDF48
