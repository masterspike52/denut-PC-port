#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/worlds.h"

struct Entity;
struct TextureAsset;

// The world object vtable 0x82113B98 starts, 0x90C0 bytes on the Xbox: small coloured squares that rise from a point
// for two seconds, then sink back. EntityAvatarShowDownTownJigOVend_StartSquares makes it.
class FallingSquaresEffect final : public LinkedWorldObject
{
public:
    FallingSquaresEffect(GameWorld* world, const Vec4& position, uint32_t colour); // 0x8230F020
    int32_t Update(float frameTime, int32_t index) override;                          // 0x8230F190
    void BeginDraw(const RenderFrameMessage* message) override;                          // 0x8230F548
    void Draw(const RenderFrameMessage* message, int32_t slot) override;            // 0x8230F620

    static constexpr int32_t kSquares = 256;

    struct Square // 48 bytes
    {
        float height;      // 0x00, its height over basePosition, from startHeight down
        float orbitAngle;  // 0x04, its angle round the point, four radians a second
        float radiusShare; // 0x08, how far out it is, 0.3 to 1
        float halfWidth;   // 0x0C, its half width
        Vec4 turnAxis;     // 0x10, the axis it turns about
        float turnAngle;   // 0x20, its turn about the axis
        uint8_t unk24[0xC];
    };

    // What Update last saw for a viewport slot, which Draw draws with; 0x3010 bytes on the Xbox.
    struct Values
    {
        Square squares[kSquares]; // 0x0000
        int32_t oldestSquare;     // 0x3000
        int32_t nextSquare;       // 0x3004
        uint8_t unk3008[8];
    };

    Vec4 basePosition;      // 0x50, the point
    float bottomRadius;     // 0x60, the radius at the bottom
    float startHeight;      // 0x64, the height a square starts at
    float topRadius;        // 0x68, the radius at the top
    float maxHalfWidth;     // 0x6C, a square's largest half width before its random share
    float fallTime;         // 0x70, the seconds a square takes to come down
    float emissionTimeLeft; // 0x74, the seconds of new squares left
    float turnSpeed;        // 0x78, a square's turn in a second
    uint32_t squareColour;  // 0x7C, the colour, 0xRRGGBBAA
    float squaresPerSecond; // 0x80, the squares made in a second
    float owedSquares;      // 0x84, the squares owed
    int32_t isStopped;      // 0x88, set by its owner once it's done with
    int32_t oldestSquare;   // 0x8C, the oldest square in the ring
    int32_t nextSquare;     // 0x90, the next one to be made
    uint8_t unk94[0xC];
    Square squares[kSquares]; // 0xA0
    Values slotValues[2]{};   // 0x30A0, per viewport slot
};

// The world object vtable 0x82113BB4 starts, 0x13C0 bytes on the Xbox: an air gate's textured middle and the trails
// that run round its edge, a circle or a rectangle. EntityAvatarAirGate_Init makes it and moves the trails.
class AirGateEffect final : public LinkedWorldObject
{
public:
    // The assets are the picture, the plain middle's texture and the trails' two.
    AirGateEffect(GameWorld* world, int32_t trails, float radius, float halfWidth, Entity* entity,
                  const AssetId* picture, const AssetId* middle, const AssetId* trail0, const AssetId* trail1,
                  int32_t rectangle, const Vec4& position, const Vec4& axis); // 0x8230FA90
    ~AirGateEffect() override; // 0x8230FDC0, the deleting form of 0x8230FE18
    int32_t Update(float frameTime, int32_t index) override;               // 0x8230FEB8
    void BeginDraw(const RenderFrameMessage* message) override;               // 0x82310030
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x823100F8
    void HandleMessage(void* message) override;                                   // 0x823117F0

    static constexpr int32_t kMaxTrails = 16;

    struct Trail // 48 bytes
    {
        Vec4 lastPosition;       // 0x00, where its head was
        Vec4 position;           // 0x10, where it is
        uint8_t hasLastPosition; // 0x20, set once lastPosition has been
        uint8_t unk21[0xF];
    };

    // What Update last saw for a frame's slot, which Draw draws with; 0x660 bytes on the Xbox. The pairs are per
    // viewport, RenderFrameMessage's.
    struct Values
    {
        Trail trailHeads[kMaxTrails][2]; // 0x000
        Vec4 position;                   // 0x600
        float gateAngles[3];             // 0x610
        int32_t drawsInSlot[2];          // 0x61C
        int32_t showsPicture[2];         // 0x624
        int32_t drawsMiddle[2];          // 0x62C
        int32_t drawsTrails[2];          // 0x634
        uint32_t slotColours[2]; // 0x63C
        float middleScrolls[2]; // 0x644
        float trailScrollU;     // 0x64C
        float trailScrollV;     // 0x650
        uint8_t unk654[0xC];
    };

    Trail trailHeads[kMaxTrails][2];  // 0x50
    Entity* gateEntity;               // 0x650, the gate
    TextureAsset* pictureTexture;     // 0x654, the picture
    TextureAsset* middleTexture;      // 0x658, the plain middle's texture
    TextureAsset* trailTexture;       // 0x65C, the trails' first texture
    TextureAsset* secondTrailTexture; // 0x660, and second
    int32_t trailCount;               // 0x664, the trails
    int32_t drawsInSlot[2];           // 0x668, set to draw in the viewport
    uint32_t slotColours[2];          // 0x670, the colour, 0x00RRGGBB
    int32_t showsPicture[2];          // 0x678, set to show the picture instead of the plain middle
    int32_t drawsMiddle[2];           // 0x680, set to draw the middle
    int32_t drawsTrails[2];           // 0x688, set to draw the trails
    int32_t isRectangle;              // 0x690, set for a rectangle
    float trailHalfWidth;             // 0x694, a trail's half width before it's doubled
    float gateHalfWidth;              // 0x698, the rectangle's half width; the gate sets it
    float gateHalfHeight;             // 0x69C, and half height
    Matrix44 stepBackTransform;       // 0x6A0, a quarter of the way back to the next trail round the circle
    float gateAngles[3];              // 0x6E0, the gate's angles
    int32_t isStopped;                // 0x6EC, set once the gate has gone
    float middleScrolls[2];           // 0x6F0, the plain middle's scroll
    float trailScrollU;               // 0x6F8, the trails' second u scroll
    float trailScrollV;               // 0x6FC, and v
    Values slotValues[2]{};           // 0x700, per viewport slot
};
