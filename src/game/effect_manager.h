#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "core/memory.h"

struct Effect;
struct EffectManager;
struct GameWorld;

constexpr uint32_t kEffectSpawnMarker = 0x0FEEB1E0;

// The block the effect manager spawns from: an Effect's position up to its name, 256 bytes on the Xbox.
struct EffectSpawnBlock
{
    Vec4 position;             // 0x00, its position
    Vec4 axis;                 // 0x10, z turned by its rotation
    Vec4 xAxis;                // 0x20, x turned
    Vec4 yAxis;                // 0x30, y turned
    Vec4 extents;              // 0x40
    uint8_t transform[0x40];   // 0x50
    Vec4 placedPosition;       // 0x90, position again
    Vec4 placedAxis;           // 0xA0, axis again
    Vec4 placedXAxis;          // 0xB0, xAxis again
    Vec4 placedYAxis;          // 0xC0, yAxis again
    uint8_t placementFlags[4]; // 0xD0
    const Matrix44* followedFrame; // 0xD4, a frame to follow, or null
    uint32_t boltIndex;  // 0xD8, which of a model's electric bolts an end belongs to
    uint32_t boltColour; // 0xDC, an electric bolt's colour
    uint32_t ringCount;  // 0xE0
    float bulge;         // 0xE4
    uint32_t boneIndex;  // 0xE8
    void* const* boneBuffers; // 0xEC, the instance's bone buffers, or null
    uint32_t marker; // 0xF0, kEffectSpawnMarker
    uint8_t unkF4[0xC];
};

// The block with the Xbox's layout, which replays keep. Their events clear the two pointers before spawning.
struct EffectSpawnBlockXbox
{
    uint8_t sharedPart[0xD4]; // 0x00, the same as the block's
    uint32_t unkD4;
    uint32_t boltIndex;  // 0xD8
    uint32_t boltColour; // 0xDC
    uint32_t ringCount;  // 0xE0
    float bulge;         // 0xE4
    uint32_t boneIndex;  // 0xE8
    uint32_t unkEC;
    uint32_t marker; // 0xF0
    uint8_t unkF4[0xC];
};
static_assert(sizeof(EffectSpawnBlockXbox) == 0x100);
static_assert(offsetof(EffectSpawnBlock, placementFlags) == 0xD0);
// Both leave the pointers null.
void EffectSpawnBlock_ToXbox(const EffectSpawnBlock* block, EffectSpawnBlockXbox* out);
void EffectSpawnBlock_FromXbox(const EffectSpawnBlockXbox* block, EffectSpawnBlock* out);

void EffectParams_Init(EffectSpawnBlock* block); // 0x823199F0, zeroed with the marker set

class EffectSystem;
struct ParticleManager;
struct ParticleEmitter;

// What an effect runs, Mem_Alloc'd; SetParameter sets one to a word, a float's bits or a pointer to a block
// (cutscene events pass 5 with 0, 0 with 0, 20 with a float; replay events 68 to 71 others).
class EffectInstance
{
public:
    static void* operator new(size_t size) noexcept { return Mem_Alloc(static_cast<uint32_t>(size)); }
    static void operator delete(void* block) { Mem_Free(block); }

    virtual void Draw(float time, uint32_t viewport) {} // draws it, for the kinds that draw their own
    // 0 sets the effect's isActive (and returns 1), 1 its strength, 18 and 19 set and clear shownInViewport[value].
    virtual int32_t SetParameter(int32_t param, uintptr_t value); // 0x82317638
    virtual ~EffectInstance() = default;

    Effect* ownerEffect; // 0x04, the effect it belongs to
};

using EffectRemoveCallback = void (*)(Effect* effect, void* context);

// An effect on one of the manager's lists, at least 472 bytes on the Xbox. Offsets in comments are the Xbox's.
struct Effect
{
    uint32_t id;    // 0x00, what the lists match on
    uint32_t flags; // 0x04, the flags EffectList_DestroyMatchingFlags matches
    uint8_t unk08[8];
    Vec4 position; // 0x10, objective kind 24 sets it with placedPosition
    Vec4 axis;     // 0x20, and this with placedAxis
    Vec4 xAxis;    // 0x30
    Vec4 yAxis;    // 0x40
    float extentX; // 0x50, FxFuel's x radius
    float extentY; // 0x54, FxFuel's half height
    float extentZ; // 0x58, FxFuel's z radius
    uint8_t unk5C[4];
    Matrix44 transform;  // 0x60, the transform ModelLights_SetTransform copies in
    Vec4 placedPosition; // 0xA0, a locator's origin: position carried through the frames EffectInstance_UpdatePlacement applies
    Vec4 placedAxis;     // 0xB0, its axis (axis carried through), scaled by Dialog_GetSideOnCamLocatorPos
    Vec4 placedXAxis;    // 0xC0, xAxis carried through
    Vec4 placedYAxis;    // 0xD0, and yAxis
    uint8_t skipsPlacement; // 0xE0
    uint8_t unkE1;
    uint8_t wasPlaced;        // 0xE2, cleared each update, set when EffectInstance_UpdatePlacement places it
    uint8_t transformChanged; // 0xE3, set when transform changes
    const Matrix44* followedFrame; // 0xE4, a frame to follow in place of transform, or null
    uint32_t segmentCount; // 0xE8, FxFuel's segment count
    uint32_t colour;       // 0xEC, FxFuel's, 0xRRGGBB
    uint32_t ringCount; // 0xF0, FxFuel's ring count
    float bulge;        // 0xF4, FxFuel's bulge
    int32_t boneIndex;            // 0xF8, the bone it follows, or -1 for none
    void* const* boneBuffers;        // 0xFC, a model instance's bone slots, picked by the world's frameIndex
    uint8_t unk100[0x10];
    char name[0x80]; // 0x110, its name, which the LocatorList finds match
    int32_t isActive;          // 0x190, set by Effect_Activate and cleared by Effect_Deactivate
    float strength;            // 0x194
    float firstViewportAlpha;  // 0x198, 1 at first
    float secondViewportAlpha; // 0x19C, 1 at first
    uint8_t heldByModel;       // 0x1A0
    uint8_t heldBySpawner;     // 0x1A1
    uint8_t isFinished;         // 0x1A2, set to end it once its owner lets it go
    uint8_t assetIsHeapBlock;   // 0x1A3, asset is a heap block rather than an asset
    uint8_t skipsAssetRelease;  // 0x1A4, asset isn't the effect's to free
    uint8_t shownInViewport[3]; // 0x1A5, flags parameters 18 and 19 set; the first two start set
    EffectSystem* system;       // 0x1A8, the system that draws it
    class EffectInstance* instance; // 0x1AC
    void* asset;            // 0x1B0
    struct Entity* vehicle; // 0x1B4, the vehicle its block is on; FxFuel skips drawing while its hiddenCount is set
    EffectManager* manager; // 0x1B8, the manager whose lists hold it, or null for the world's
    uint8_t unk1BC[4];
    void* instanceBlock;  // 0x1C0, freed with the effect unless system is set; its ownerEffect is the effect
    float timeLeft;       // 0x1C4, time left, or -1 for none
    float lastUpdateTime; // 0x1C8, the time of the last update
    EffectRemoveCallback removeCallback; // 0x1CC
    void* removeContext;  // 0x1D0, removeCallback's context
    Effect* next; // 0x1D4, the next on its list
    uint8_t unk1D8[8];
};

struct EffectList
{
    Effect* head;
    Effect* tail;
};

// A system the effect manager updates, Mem_Alloc'd; the virtuals are in the Xbox's vtable order, base 0x82113678.
class EffectSystem
{
public:
    static void* operator new(size_t size) noexcept { return Mem_Alloc(static_cast<uint32_t>(size)); }
    static void operator delete(void* block) { Mem_Free(block); }

    explicit EffectSystem(EffectManager* manager) : manager(manager) {}
    virtual ~EffectSystem() = default;
    // Makes the effect's instance from its asset; id and extra are EffectManager_CreateEffect's colour and
    // followedParticle.
    virtual EffectInstance* CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void* extra) = 0;
    virtual bool RemoveInstance(Effect* effect) = 0; // removes the effect's instance
    virtual void Update(GameWorld* world, float time) = 0; // each frame
    virtual void StepAfterPhysics(float time, float step, GameWorld* world) {}
    virtual int32_t HasAnythingToDraw(uint32_t viewport) { return 0; } // whether it has anything to draw for the viewport
    virtual void DrawEarly(float time, uint32_t viewport) = 0; // draw passes
    virtual void DrawMiddle(float time, uint32_t viewport) = 0;
    virtual void DrawLate(float time, uint32_t viewport) = 0;
    virtual void ReleaseUnused(float time) {} // every 10 time units

    EffectManager* manager; // 0x04
};

// A system whose instances sit on a list of nodes, newest first.
class EffectRenderer : public EffectSystem
{
public:
    struct Node
    {
        EffectInstance* instance; // 0x00
        Node* next;               // 0x04, the next
    };

    explicit EffectRenderer(EffectManager* manager) : EffectSystem(manager), firstNode(nullptr) {}
    bool RemoveInstance(Effect* effect) override; // 0x8232BE50, shared by eight systems

    Node* firstNode; // 0x08
};

// The manager's system 16 (0x6C): it draws effect groups, each an emitter from a particle script. 12 bytes on the
// Xbox.
class EffectGroupSystem final : public EffectRenderer // 0x82114D1C
{
public:
    using EffectRenderer::EffectRenderer;
    ~EffectGroupSystem() override; // 0x8232BDD8, its deleting form 0x8232BD80
    EffectInstance* CreateInstance(void*, Effect*, float, const AssetId*, void*) override { return nullptr; }
    void Update(GameWorld* world, float time) override; // 0x8232BF00
    void DrawEarly(float, uint32_t) override {}
    void DrawMiddle(float, uint32_t) override {}
    void DrawLate(float, uint32_t) override {}
};

// An effect group's instance; parameter 5 makes its emitter. 28 bytes on the Xbox.
class EffectGroupInstance final : public EffectInstance // 0x82114D44
{
public:
    EffectGroupInstance(Effect* effect, ParticleManager* emitters, AssetId id, float time);
    ~EffectGroupInstance() override;                      // 0x8232BFA0, its deleting form 0x8232BF48
    int32_t SetParameter(int32_t param, uintptr_t value) override; // 0x8232C368
    void Update();                                        // 0x8232C078

    float creationTime;               // 0x08, the time it was made
    AssetId scriptId;                 // 0x0C, the particle script
    int32_t emitterIndex;             // 0x10, its emitter's index, -2 before the first and -1 once it's gone
    ParticleManager* particleManager; // 0x14, the world's emitters
    ParticleEmitter* emitter;         // 0x18
};

// A world's effect manager (world+0xC30).
struct EffectManager
{
    GameWorld* world; // 0x00, its world
    uint32_t blobColour; // 0x04, script command 158 sets it, its low byte 0x7F when the rest is nonzero
    uint8_t blocksSpawning; // 0x08, set while its world is left: the particle buffers' vertices are released
    uint8_t unk09[3];
    EffectList nullEffects;       // 0x0C
    EffectList firstPassEffects;  // 0x14
    EffectList secondPassEffects; // 0x1C
    EffectList particleEffects;   // 0x24
    EffectSystem* systems[0x15];  // 0x2C to 0x7C
    uint32_t nextEffectId;        // 0x80, the next effect's id
    float lastCleanupTime; // 0x84, when the systems last released what's unused
};
constexpr size_t kEffectGroupSystem = 16; // systems' EffectGroupSystem, at 0x6C

void EffectManager_Update(EffectManager* manager, GameWorld* world, float time); // 0x82220A30
// The manager's draws for world passes 0, 1 and 2.
void EffectManager_DrawFirstPass(EffectManager* manager, GameWorld* world, float time,
                                      int32_t viewport);                                         // 0x822117F8
void EffectManager_DrawSecondPass(EffectManager* manager, float time, int32_t viewport);    // 0x82234D90
void EffectManager_DrawSceneParticles(EffectManager* manager, float time, int32_t viewport);    // 0x821D4E48
void EffectManager_DrawOverSceneCopy(EffectManager* manager, float time, int32_t viewport);    // 0x8223C178
void EffectManager_DrawThirdPass(EffectManager* manager, float time, int32_t viewport);    // 0x821F50C8
void EffectInstance_UpdatePlacement(EffectInstance* handle, GameWorld* world, bool evenIfInactive); // 0x82220E40, places it
void EffectManager_DestroyEffectArray(EffectManager* manager, Effect** effects, uint32_t count);     // 0x823184D0
bool EffectManager_RemoveEffect(EffectManager* manager, Effect* effect);                                   // 0x821ED860
bool EffectList_RemoveEffect(Effect* effect, EffectList* list);                                     // 0x82318B68
void EffectManager_Destroy(EffectManager* manager); // 0x823176F8, deletes its systems and frees its effects
void EffectList_DestroyMatchingFlags(uint32_t flags, EffectList* list);                             // 0x82319570
// Destroys the effects with any of the flags on the world manager's firstPassEffects, secondPassEffects and
// particleEffects lists.
void World_DestroyEffectsWithFlags(GameWorld* world, uint32_t flags); // 0x823ACDD0
// Spawns the effect, or effect group, the id names; the Xbox's r8 and r10 are unused.
Effect* Effect_Spawn(EffectManager* manager, const AssetId* id, void* params, bool heldBySpawner, int32_t flags,
                     const AssetId* colour, float time, float duration, EffectRemoveCallback callback,
                     void* context); // 0x82244C00
// An effect at a position, along the axis or up without one; the Xbox's r6 is unused.
Effect* World_SpawnEffect(GameWorld* world, const AssetId* id, const Vec4* position, float duration,
                          const Vec4* axis, const AssetId* colour, EffectRemoveCallback callback,
                          void* context); // 0x823A9100
// A new effect from the 256-byte spawn block, on no list yet; the Xbox's r5 and r6 are unused.
Effect* Effect_Alloc(const void* params, uint32_t flags, float time, float duration, EffectRemoveCallback callback,
                     void* context); // 0x82319660
// An effect of the asset's kind (its first word, 0 to 4), made by the manager's system for it; null past kind 4 or
// when the system makes no instance. skipsAssetRelease set means the asset isn't the effect's to free.
Effect* EffectManager_CreateEffect(EffectManager* manager, void* asset, int32_t skipsAssetRelease, void* params, bool heldByModel, bool heldBySpawner,
                                   int32_t flags, float time, void* followedParticle, const AssetId* colour, float duration,
                                   EffectRemoveCallback callback, void* context); // 0x82318588
struct ModelEffectDesc;
// An effect of one of the 18 named types ("null" to "electricbolt"), made by its system; null past type 17 or without
// an instance. Only "cao" takes the asset; "electricbolt" pairs its ends by modelInstance and reads modelEntry.
Effect* EffectManager_CreateEffectOfType(EffectManager* manager, uint32_t type, void* asset, void* params, bool heldByModel,
                                         bool heldBySpawner, int32_t flags, float time, void* modelInstance,
                                         const ModelEffectDesc* modelEntry); // 0x82318C88
// An effect group from the id's particle script, last on the manager's particleEffects; the Xbox's r9 and r10 are
// unused.
Effect* EffectManager_CreateGroup(EffectManager* manager, const AssetId* id, const void* params, bool heldByModel, bool heldBySpawner,
                                  uint32_t flags, float time, float duration, EffectRemoveCallback callback,
                                  void* context); // 0x823189E0
