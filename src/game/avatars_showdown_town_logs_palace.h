#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/world_effects.h"
#include "game/worlds.h"

struct D3DTexture;
struct Entity;

// The world object vtable 0x82001928 starts, 0x1F0 bytes on the Xbox: LOG, drawn each frame into the texture on his
// palace's model, seen as his dialog actor's camera sees him.
class PalaceLogPortrait final : public LinkedWorldObject
{
public:
    PalaceLogPortrait(GameWorld* world, Entity* entity, D3DTexture* texture); // 0x823040F0
    ~PalaceLogPortrait() override; // 0x82304448
    int32_t Update(float frameTime, int32_t index) override;               // 0x821C2658
    void PrepareDraw(const RenderFrameMessage* message, int32_t slot) override; // 0x823044A0
    void BeginDraw(const RenderFrameMessage*) override {}
    void Draw(const RenderFrameMessage*, int32_t) override {}
    void HandleMessage(void* message) override; // 0x82304578

    // What Update last saw for a viewport slot, 0x80 bytes on the Xbox.
    struct Values
    {
        ModelDrawEntry modelEntry; // 0x00
        Vec4 centre;               // 0x60, the middle of what's drawn
        float radius;              // 0x70, its radius
        int32_t entryCount;        // 0x74, how many entries, 0 or 1
        uint8_t unk78[8];
    };

    Entity* palace;      // 0x50, the palace, null once it's removed
    D3DTexture* texture; // 0x54
    int32_t actorType;   // 0x58, the object tag it draws
    uint8_t unk5C[4];
    Matrix44 view;       // 0x60, the view
    Matrix44 projection; // 0xA0, the projection
    int32_t isDone;      // 0xE0, set once it's done
    uint8_t unkE4[0xC];
    Values slotValues[2];    // 0xF0, per viewport slot
};
