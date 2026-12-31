#pragma once

#include <cstdint>

#include "game/objects.h"
#include "game/world_effects.h"
#include "game/worlds.h"

struct Entity;

// The warp pad's params, the avatar's followed by its own; offsets in comments are the Xbox's.
struct WarpPadParams : AvatarParams
{
    int32_t padId;     // 0x1C0, the pad it is
    uint8_t unk1C4[4];
    float phantomHeight;    // 0x1C8
    float phantomHalfWidth; // 0x1CC
    uint32_t dialogs[3];    // 0x1D0, the dialogs after the first and the second pad unlocked, then another
};

// The warp's world object (vtable 0x82124D0C), 50880 bytes on the Xbox: the entities a pad warps squash and stretch
// over a second, the pad's blur follows it, and its end calls onEnd with the pad.
class WarpPadEffect final : public LinkedWorldObject
{
public:
    // Reverse runs the second backwards, as the entities come out at the pad warped to.
    WarpPadEffect(GameWorld* world, Entity* pad, Entity* const* entities, int32_t count,
                  int32_t reverse);                       // 0x8249EF08
    ~WarpPadEffect() override;                            // 0x8249F1E8, its deleting form
    int32_t Update(float frameTime, int32_t index) override; // 0x8249F260
    void BeginDraw(const RenderFrameMessage*) override {}
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x8249FD38
    void HandleMessage(void* message) override;                                   // 0x8249FDB8

    static constexpr int kEntries = 32;
    static constexpr int kModels = 256;

    // An entity warped, 48 bytes on the Xbox.
    struct Entry
    {
        Entity* entity;          // 0x00, the entity, null once removed
        int32_t isDrivenByActor; // 0x04, its answer to objMsgId_Banjo_Avatar_DrivenByActor; set draws it by its blocks
        Vec4 slotCentres[2];     // 0x10, per viewport slot: the middle of its box, as Update last saw it
    };
    // What Update hands its viewport slot's drawing.
    struct Values
    {
        ModelDrawEntry models[kModels]; // 0x0000
        int32_t modelCount;             // 0x6000, how many
    };

    Entry entries[kEntries]; // 0x50
    int32_t entryCount;      // 0x650, how many entries
    Entity* pad;             // 0x654, the pad, null once removed
    uint8_t unk658[8];
    Vec4 targetPoint;      // 0x660, the pad's "warptarget" point
    float duration;        // 0x670, how long it takes, 1
    float time;            // 0x674, the time so far
    float slotTimes[2];    // 0x678, per viewport slot: time as Update last saw it
    int32_t isReversed;    // 0x680, set to run backwards
    uint8_t pullsToTarget; // 0x684, set to pull the entities onto targetPoint; nothing sets it
    uint8_t isEndHandled;  // 0x685, set once its end has been handled
    uint8_t unk686[2];
    int32_t leadEntry;        // 0x688, the entry driven by an actor, which the others scale around
    void (*onEnd)(Entity* pad); // 0x68C
    ScreenBlurEffect* blur; // 0x690, its blur, which it drives
    uint8_t unk694[0xC];
    Values slotValues[2]{};    // 0x6A0, per viewport slot
};

// The warp pad entity's (objTag_BanjoX_ShowDownTown_WarpPad); the pad's fields are the entity's warpPad.
int32_t EntityAvatarShowDownTownWarpPad_Init(Entity* pad, const WarpPadParams* params); // 0x82426100
void EntityAvatarShowDownTownWarpPad_Destroy(Entity* pad);                          // 0x824261E8
bool EntityAvatarShowDownTownWarpPad_Unlock(Entity* pad, GameWorld* world);         // 0x82427F48
void EntityAvatarShowDownTownWarpPad_SetRamp1Enabled(Entity* pad, int32_t enable);  // 0x82428548
void EntityAvatarShowDownTownWarpPad_SetWarpTargetMode(Entity* pad, uint32_t mode); // 0x824286A8
void EntityAvatarShowDownTownWarpPad_SetState(Entity* pad, int32_t state);          // 0x82428800
// Moves each entity warped from this pad onto the pad warped to, keeping where it stands and faces from the pad.
void EntityAvatarShowDownTownWarpPad_MoveWarped(Entity* pad); // 0x82426B90
// WarpPadEffect's end: a warp out (mode 1) goes on to mode 2; a warp in ends with mode 0, freeing the pad.
void EntityAvatarShowDownTownWarpPad_OnWarpEnd(Entity* pad); // 0x82204C30
