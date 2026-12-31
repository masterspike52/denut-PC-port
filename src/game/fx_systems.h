#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/effect_manager.h"
#include "game/worlds.h"

struct D3DDevice;
struct D3DPixelShader;
struct D3DSurface;
struct D3DTexture;
struct D3DVertexBuffer;
struct D3DVertexShader;
struct ModelEffectDesc;
struct TextureAsset;
struct TextureRecord;

// The "null" type's instance: nothing to draw, and freed with its effect, which has no system. 8 bytes on the Xbox,
// whose deleting destructor (0x824E3AD0) frees nothing.
class NullEffectInstance final : public EffectInstance // 0x821136E4
{
};

// A heat haze effect's instance: a shimmer along the effect's axis. 64 bytes on the Xbox.
class FxHeatHazeInstance final : public EffectInstance
{
public:
    void Draw(float time, uint32_t viewport) override;     // 0x821B2790, FloatHistory_Push: keeps the last two times
    int32_t SetParameter(int32_t param, uintptr_t value) override; // 0x82321760, 2 and 3 set halfWidth and length
    ~FxHeatHazeInstance() override = default;             // its deleting form 0x82321240

    float halfWidth;                    // 0x08, the half width, 0.75 at first
    float length;                       // 0x0C, the length along the axis, 2 at first
    Vec4 lastPosition;                  // 0x10, where the effect was when last drawn
    D3DVertexShader* spineVertexShader; // 0x20, the system's spine shader
    D3DVertexShader* finVertexShader;   // 0x24, its fin shader
    float previousDrawTime;             // 0x28, the time before lastDrawTime
    float stretch;                      // 0x2C, the stretch its speed gives, at least 1
    float lastDrawTime;                 // 0x30, the time of the last Draw
    uint8_t isOnScreen;                 // 0x34, set while it's on screen
};

// The manager's system 5 (0x40): heat haze, drawn as an intensity pass that then offsets the frame. 48 bytes on the
// Xbox.
class FxHeatHaze final : public EffectRenderer
{
public:
    explicit FxHeatHaze(EffectManager* manager); // 0x823217C0
    ~FxHeatHaze() override;                      // 0x82321A68, its deleting form 0x82321A10
    EffectInstance* CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void* extra) override; // 0x82321B70
    void Update(GameWorld*, float time) override { lastUpdateTime = time; } // 0x82274AC8
    int32_t HasAnythingToDraw(uint32_t viewport) override;     // 0x821B16D0
    void DrawEarly(float, uint32_t) override {}
    void DrawMiddle(float, uint32_t) override {}
    void DrawLate(float time, uint32_t viewport) override; // 0x821B1958

    D3DVertexShader* spineVertexShader;   // 0x0C, fxHeatHazeSpineVertexShader
    D3DVertexShader* finVertexShader;     // 0x10, fxHeatHazeFinVertexShader
    D3DPixelShader* intensityPixelShader; // 0x14, fxHeatHazeIntensityPixelShader
    D3DVertexShader* passVertexShader;    // 0x18, fxHeatHazePassVertexShader
    D3DPixelShader* passPixelShader;      // 0x1C, fxHeatHazePassPixelShader
    TextureAsset* perturbationAsset;      // 0x20, fxHeatHazePerturbationTexture
    D3DTexture* perturbationTexture;      // 0x24, its texture
    D3DSurface* intensityTarget;          // 0x28, a screen-sized target for the intensity
    float lastUpdateTime;                 // 0x2C, the time of the last Update
};

// A laser's pulse, running up its beam. 28 bytes on the Xbox.
struct FxLaserPulse
{
    float distance;     // 0x00, how far up the beam it is
    float length;       // 0x04, its length
    float width;        // 0x08, its width
    float speed;        // 0x0C, its speed
    float fullAlpha;    // 0x10, its full alpha
    float alpha;        // 0x14, its alpha, fading over the beam's last two lengths
    FxLaserPulse* next; // 0x18, the next
};

// A laser effect's instance: a glow at the muzzle, a beam along the effect's axis and pulses up it. 60 bytes on the
// Xbox.
class FxLaserInstance final : public EffectInstance
{
public:
    int32_t SetParameter(int32_t param, uintptr_t value) override; // 0x82323C90, 4 sets the length and 7 the time it lasts
    ~FxLaserInstance() override;                          // 0x823232A0, its deleting form 0x82323248

    D3DVertexShader* glowVertexShader;    // 0x08, the system's glow shaders
    D3DPixelShader* glowPixelShader;      // 0x0C
    D3DVertexShader* glowCapVertexShader; // 0x10, its glow cap shaders
    D3DPixelShader* glowCapPixelShader;   // 0x14
    D3DVertexShader* beamVertexShader;    // 0x18, its beam shaders
    D3DPixelShader* beamPixelShader;      // 0x1C
    D3DVertexShader* muzzleVertexShader;  // 0x20, its beam muzzle shaders
    D3DPixelShader* muzzlePixelShader;    // 0x24
    float lastUpdateTime;                 // 0x28, the time of the last update
    float lastPulseTime;                  // 0x2C, the time the last pulse started
    float beamLength;                     // 0x30, the beam's length, 100 at first
    float endTime;                        // 0x34, the time it ends, 999999 at first
    FxLaserPulse* firstPulse;             // 0x38, the pulses, newest first
};

// The manager's system 6 (0x44): lasers. 60 bytes on the Xbox.
class FxLaser final : public EffectRenderer
{
public:
    explicit FxLaser(EffectManager* manager); // 0x82321DD0
    ~FxLaser() override;                      // 0x823220F0, its deleting form 0x82322098
    EffectInstance* CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void* extra) override; // 0x82322258
    void Update(GameWorld*, float time) override;        // 0x82322340
    int32_t HasAnythingToDraw(uint32_t viewport) override;          // 0x82322390
    void DrawEarly(float time, uint32_t viewport) override; // 0x82322418, the beams and pulses
    void DrawMiddle(float, uint32_t) override {}
    void DrawLate(float time, uint32_t viewport) override; // 0x82322A98, the glows, beams and pulses

    D3DVertexShader* glowVertexShader;    // 0x0C, fxLaserGlowVertexShader
    D3DPixelShader* glowPixelShader;      // 0x10, fxLaserGlowPixelShader
    D3DVertexShader* glowCapVertexShader; // 0x14, fxLaserGlowCapVertexShader
    D3DPixelShader* glowCapPixelShader;   // 0x18, fxLaserGlowCapPixelShader
    D3DVertexShader* beamVertexShader;    // 0x1C, fxLaserBeamVertexShader
    D3DPixelShader* beamPixelShader;      // 0x20, fxLaserBeamPixelShader
    D3DVertexShader* muzzleVertexShader;  // 0x24, fxLaserBeamMuzzleVertexShader
    D3DPixelShader* muzzlePixelShader;    // 0x28, fxLaserBeamMuzzlePixelShader
    D3DPixelShader* pulsePixelShader;     // 0x2C, fxLaserPulsePixelShader
    TextureAsset* pulseTexture;           // 0x30, fxLaserPulseTexture
    TextureAsset* beamTexture;            // 0x34, fxLaserBeamTexture
    TextureAsset* muzzleTexture;          // 0x38, fxLaserBeamMuzzleTexture
};

// Moves the pulses up the beam, fading them near its end, starts new ones at random and ends the effect on time.
void FxLaserInstance_Update(FxLaserInstance* instance, float time); // 0x82323308
void FxLaserInstance_RenderGlow(FxLaserInstance* instance);         // 0x82323558
void FxLaserInstance_RenderBeam(FxLaserInstance* instance);         // 0x823238C8
void FxLaserInstance_RenderPulses(FxLaserInstance* instance);       // 0x82323A88

// A propeller blur effect's instance: a quad across the effect's axis, drawn from the frame. 20 bytes on the Xbox.
class FxPropellerBlurInstance final : public EffectInstance
{
public:
    // 9 sets the blur, made positive and at most 0.95; 10 the radius, at least 0.
    int32_t SetParameter(int32_t param, uintptr_t value) override; // 0x822009A8
    ~FxPropellerBlurInstance() override = default;        // its deleting form 0x8232D640

    float blurAmount;   // 0x08, the blur, 0 at first
    float radius;       // 0x0C, the radius, 0 at first
    uint8_t isReversed; // 0x10, set for effect type 4 rather than 3, giving the pixel shader -1 in place of 1
};

// The manager's system 7 (0x48): propeller blurs. 20 bytes on the Xbox.
class FxPropellerBlur final : public EffectRenderer
{
public:
    explicit FxPropellerBlur(EffectManager* manager); // 0x8232D3D8
    ~FxPropellerBlur() override;                      // 0x8232D510, its deleting form 0x8232D4B8
    // The "asset" is blurPixelShader's flag, not an asset.
    EffectInstance* CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void* extra) override; // 0x8232D5B0
    void Update(GameWorld*, float) override {}
    int32_t HasAnythingToDraw(uint32_t viewport) override; // 0x82272648
    void DrawEarly(float, uint32_t) override {}
    void DrawMiddle(float, uint32_t) override {}
    void DrawLate(float time, uint32_t viewport) override; // 0x821ED138

    D3DVertexShader* blurVertexShader; // 0x0C, fxPropellerBlurVertexShader
    D3DPixelShader* blurPixelShader;   // 0x10, fxPropellerBlurPixelShader
};

// The quad's axes to the vertex shader, their clip-space columns and blur weights to the pixel shader; nothing for an
// instance that isn't shown or has no blur.
void FxPropellerBlurInstance_Render(FxPropellerBlurInstance* instance, const Matrix44* view,
                              const Matrix44* viewProjection); // 0x821F0568

// A fuel effect's instance: a bulging cylinder of the effect's sizes, filled up to a level. 32 bytes on the Xbox.
class FxFuelInstance final : public EffectInstance
{
public:
    FxFuelInstance(Effect* effect, float time); // 0x8231E5C8, builds the cylinder's triangles
    int32_t SetParameter(int32_t param, uintptr_t value) override; // 0x822345D0, 11 sets the fill level
    ~FxFuelInstance() override;                           // 0x8231EBB8, its deleting form 0x8231EB60

    uint8_t skipsNextDraw[2];      // 0x08, per viewport: skip the next draw there; both set at first
    float lastDrawTime;            // 0x0C, the time of the last draw
    float fillLevel;               // 0x10, the fill level, 1 at first
    uint32_t triangleCount;        // 0x14, the triangle count
    D3DVertexBuffer* vertexBuffer; // 0x18, the triangles, 12 bytes a vertex
    float* vertices;               // 0x1C, vertexBuffer's data, as locked
};

// The manager's system 8 (0x4C): fuel. 20 bytes on the Xbox.
class FxFuel final : public EffectRenderer
{
public:
    explicit FxFuel(EffectManager* manager); // 0x8231E360
    ~FxFuel() override;                      // 0x8231E498, its deleting form 0x8231E440
    EffectInstance* CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void* extra) override; // 0x8231E538
    void Update(GameWorld*, float) override {}
    int32_t HasAnythingToDraw(uint32_t) override { return 0; }
    void DrawEarly(float, uint32_t) override {}
    void DrawMiddle(float, uint32_t) override {}
    void DrawLate(float time, uint32_t viewport) override; // 0x821EF768

    D3DVertexShader* fuelVertexShader; // 0x0C, fxFuelVertexShader
    D3DPixelShader* fuelPixelShader;   // 0x10, fxFuelPixelShader
};

// Draws the instance twice, darker then full, with the effect's frame and the fill height to the shaders.
void FxFuelInstance_Render(FxFuelInstance* instance, uint32_t viewport); // 0x821F5570
// The lowest and highest of (x, y, z, 1) dotted with the vector, over every 2nd vertex, or every 6th past 150.
void FxFuel_ProjectVerticesMinMax(const Vec4& vector, const float* vertices, uint32_t count, float* min,
                                  float* max); // 0x8231EC08

// An EMP effect's instance: a pulse of electricity over the frame around the effect's origin. 40 bytes on the Xbox.
class FxEMPInstance final : public EffectInstance
{
public:
    FxEMPInstance(Effect* effect, float time); // 0x8231B0A8
    // 7 starts a pulse lasting the value and 10 sets the size, each only while no pulse runs.
    int32_t SetParameter(int32_t param, uintptr_t value) override; // 0x8231B508
    ~FxEMPInstance() override = default;                  // its deleting form 0x8231B1B0

    float lastDrawTime;   // 0x08, the time of the last draw
    float backRandomA;    // 0x0C, four randoms of 0 to 1, drawn again each frame that time moves
    float backRandomB;    // 0x10
    float frontRandomA;   // 0x14
    float frontRandomB;   // 0x18
    float size;           // 0x1C, the size, 30 at first
    float pulseStartTime; // 0x20, the time the pulse started
    float pulseDuration;  // 0x24, how long it lasts
};

// The manager's system 9 (0x50): EMPs. 28 bytes on the Xbox.
class FxEMP final : public EffectRenderer
{
public:
    explicit FxEMP(EffectManager* manager); // 0x8231A8D0
    ~FxEMP() override;                      // 0x8231AA58, its deleting form 0x8231AA00
    EffectInstance* CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void* extra) override; // 0x8231AB20
    void Update(GameWorld*, float) override {}
    int32_t HasAnythingToDraw(uint32_t viewport) override; // 0x8231ABB0
    void DrawEarly(float, uint32_t) override {}
    void DrawMiddle(float, uint32_t) override {}
    void DrawLate(float time, uint32_t viewport) override; // 0x8231AC00

    D3DVertexShader* empVertexShader; // 0x0C, fxEMPVertexShader
    D3DPixelShader* frontPixelShader; // 0x10, fxEMPPixelShader
    D3DPixelShader* backPixelShader;  // 0x14, fxEMPBackPixelShader
    TextureAsset* electricityTexture; // 0x18, fxEMPElectricityTexture
};

// Draws the pulse's quad with the back shader, then the front one; clears the effect's isActive once the pulse is over.
void FxEMPInstance_Render(FxEMPInstance* instance, float time, const Matrix44* view, D3DPixelShader* back,
                          D3DPixelShader* front); // 0x8231B1F8

// A gravity gun effect's instance (types 7 and 8): a ribbon along the trail of the effect's origin and, for type 8,
// a light and three textured strips. 4064 bytes on the Xbox.
class FxGravityGunInstance final : public EffectInstance
{
public:
    // The Xbox leaves isFading and lastUpdateTime as Mem_Alloc gives them; they start at 0 here.
    FxGravityGunInstance(Effect* effect, int32_t lit);    // 0x8232E890, loading the strips' textures when lit
    int32_t SetParameter(int32_t param, uintptr_t value) override; // 0x8232F2F8, 7 shows it and 13 lets it fade
    ~FxGravityGunInstance() override;                     // 0x8232E9C8, its deleting form 0x8232E970

    Vec4 originTrail[50]; // 0x10, the effect's origin at each update, newest first
    Vec4 backTrail[50];   // 0x330, 1.5 back along its axis from there
    uint8_t unk650[0x960];
    uint8_t isFading = 0;        // 0xFB0, set by parameter 13: fading
    int32_t ribbonPointCount;    // 0xFB4, the ribbon's points, at most 8
    int32_t stripPointCount;     // 0xFB8, the strips' points, at most 50
    int32_t stripPointLimit;     // 0xFBC, 50 while shown, counting down while fading
    int32_t fadeUpdateCount;     // 0xFC0, the updates since it began fading
    float lastUpdateTime = 0.0f; // 0xFC4, the time of the last update
    int32_t isElectric;          // 0xFC8, set for type 8
    float stripScroll;           // 0xFCC, the strips' texture scroll
    int32_t lightHandle;         // 0xFD0, the light's handle in the world's environment, or -1
    TextureRecord* glowTexture;  // 0xFD4, gravityGunTexture
    TextureRecord* boltTexture;  // 0xFD8, electricbolt
};

// The manager's system 10 (0x54): gravity guns. 16 bytes on the Xbox, built inline by EffectManager_CreateEffectOfType.
class FxGravityGun final : public EffectRenderer // 0x820031F0
{
public:
    using EffectRenderer::EffectRenderer;
    ~FxGravityGun() override; // 0x8232E758, its deleting form 0x8232E700
    // An unlit instance, built inline; EffectManager_CreateEffectOfType makes its own instead.
    EffectInstance* CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void* extra) override; // 0x8232E7D0
    void Update(GameWorld* world, float time) override; // 0x82267990
    int32_t HasAnythingToDraw(uint32_t) override { return 0; }
    void DrawEarly(float, uint32_t) override {}
    void DrawMiddle(float, uint32_t) override {}
    void DrawLate(float time, uint32_t viewport) override; // 0x8226B9C0

    uint8_t hasActiveInstance = 0; // 0x0C, set when Update found a shown instance; the Xbox leaves it unset at first
};

// Once per new time: pushes the origin onto the trails, or fades them; places the light for type 8.
void FxGravityGunInstance_Update(FxGravityGunInstance* instance, GameWorld* world, float time); // 0x8232EA58
void FxGravityGunInstance_Render(FxGravityGunInstance* instance); // 0x8232ED98
// The ribbon's colour at point index of count: white, its alpha 0 at the newest point, full from a tenth to 0.375 of
// the way back, then fading to 0 at the oldest.
uint32_t FxGravityGun_GetRibbonColour(int32_t count, int32_t index); // 0x8232F6C0
// Writes one 28-byte ribbon vertex: the position, the direction as texture coordinates and the colour.
void* FxGravityGun_PutRibbonVertex(void* vertex, const Vec4* position, const Vec4* direction,
                                        uint32_t color); // 0x8232F778
// One camera-facing strip along the origin trail, width wide and offset across it by offset widths.
void FxGravityGunInstance_RenderStrip(FxGravityGunInstance* instance, uint32_t rgb, float width,
                                       float offset); // 0x8232F360

// A waterpump effect's instance; nothing draws it. 16 bytes on the Xbox, with FxCAOInstance's vtable.
class FxWaterpumpInstance final : public EffectInstance
{
public:
    ~FxWaterpumpInstance() override = default; // its deleting form 0x822FF690

    float creationTime; // 0x08, the time it was made
    uint8_t addsWater;  // 0x0C, set when CreateInstance's asset was not null
};

// The manager's system 11 (0x58): waterpumps, which keep their instances but draw nothing. 28 bytes on the Xbox.
class FxWaterpump final : public EffectRenderer
{
public:
    explicit FxWaterpump(EffectManager* manager); // 0x823319F8
    ~FxWaterpump() override;                      // 0x82331B48, its deleting form 0x82331AF0
    // The "asset" only sets the instance's flag.
    EffectInstance* CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void* extra) override; // 0x82331BF8
    void Update(GameWorld*, float) override {}
    void DrawEarly(float, uint32_t) override {}
    void DrawMiddle(float, uint32_t) override {}
    void DrawLate(float, uint32_t) override {}

    Node* waterBodies;                 // 0x0C, the LevelWaterBody pointers LevelWater_BuildBody adds
    D3DVertexShader* pumpVertexShader; // 0x10, fxWaterpumpVertexShader
    D3DPixelShader* pumpPixelShader;   // 0x14, fxWaterpumpPixelShader
    D3DSurface* pumpTarget;            // 0x18, a 512 by 512 target
};

// A CAO effect's instance: a textured quad at the effect's origin, across its placedXAxis and placedAxis. 12 bytes on
// the Xbox.
class FxCAOInstance final : public EffectInstance // 0x82113904
{
public:
    ~FxCAOInstance() override = default; // its deleting form 0x822FF690

    TextureAsset* texture; // 0x08, the asset CreateInstance was given, or the system's default
};

// The manager's system 15 (0x68): CAO quads. 24 bytes on the Xbox.
class FxCAO final : public EffectRenderer // 0x821138DC
{
public:
    explicit FxCAO(EffectManager* manager); // 0x822FF020
    ~FxCAO() override;                      // 0x822FF178, its deleting form 0x822FF120
    // The asset is the instance's texture, which the system releases with it.
    EffectInstance* CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void* extra) override; // 0x822FF260
    bool RemoveInstance(Effect* effect) override;      // 0x822FF2E8
    void Update(GameWorld*, float) override {} // 0x822FF3C8 walks the list and does nothing
    void DrawEarly(float, uint32_t) override {}
    void DrawMiddle(float, uint32_t) override {}
    void DrawLate(float time, uint32_t viewport) override; // 0x822FF3E0

    D3DVertexShader* quadVertexShader; // 0x0C, fxCAOVertexShader
    D3DPixelShader* quadPixelShader;   // 0x10, fxCAOPixelShader
    TextureAsset* defaultTexture;      // 0x14, fxCAODefaultTexture
};

// Draws the quad for a placed, shown effect, with its texture on sampler 0 when it has one.
void FxCAOInstance_Draw(FxCAOInstance* instance); // 0x822FF6D8
// Sets the device's depthBias and backDepthBias to value; rasterMode bits 11 and 12 then show whether value, or
// slopeDepthBias and backSlopeDepthBias in turn, are nonzero.
void D3DDevice_SetDepthBias(D3DDevice* device, float value); // 0x821CAFA8

// A node of the lists that FxOrb and FxEnergyShield sort by depth before drawing. 12 bytes on the Xbox.
struct EffectSortedNode
{
    EffectInstance* instance; // 0x00
    float viewDepth;          // 0x04, the instance's effect's view-space z at the last sort
    EffectSortedNode* next;   // 0x08, the next
};

// Unlinks and deletes the instance whose effect matches the effect's id.
bool EffectRenderer_RemoveSortedInstance(EffectSortedNode*& head, Effect* effect); // 0x8232C850
// Whether any instance's effect is shown (isActive set).
int32_t EffectRenderer_HasActiveSortedInstance(const EffectSortedNode* head); // 0x8232C900
// Gives each node its effect's view-space z in the viewport, then sorts the list lowest z first unless it already is.
void EffectRenderer_SortInstancesByDepth(EffectSortedNode*& head, uint32_t viewport); // 0x8232CE28
// Quicksorts the list by viewDepth, lowest first, returning its head and putting its last node in *tail when given.
EffectSortedNode* EffectRenderer_QuickSortInstances(EffectSortedNode* head, EffectSortedNode** tail); // 0x8231BDA0

// An orb effect's instance: a pulsing sphere drawn over the frame. 40 bytes on the Xbox.
class FxOrbInstance final : public EffectInstance
{
public:
    // 7 starts a pulse lasting the value when none runs, 10 sets the size and 14 copies in the colour.
    int32_t SetParameter(int32_t param, uintptr_t value) override; // 0x8232D120
    ~FxOrbInstance() override = default;                  // its deleting form 0x8232CF30

    float lastDrawTime;   // 0x08, the time of the last draw
    float size;           // 0x0C, the size, 1 at first
    float pulseStartTime; // 0x10, the time the pulse started, 0 at first
    float pulseDuration;  // 0x14, how long it lasts, 0 at first
    float colour[4];      // 0x18, the colour, (1, 1, 1, 0.5) at first
};

// The manager's system 12 (0x5C): orbs, drawn in view-space z order. 24 bytes on the Xbox.
class FxOrb final : public EffectSystem
{
public:
    explicit FxOrb(EffectManager* manager); // 0x8232C560
    ~FxOrb() override;                      // 0x8232C6C8, its deleting form 0x8232C670
    EffectInstance* CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void* extra) override; // 0x8232C780
    bool RemoveInstance(Effect* effect) override { return EffectRenderer_RemoveSortedInstance(firstNode, effect); } // 0x8232C850
    void Update(GameWorld*, float) override {}
    int32_t HasAnythingToDraw(uint32_t) override { return EffectRenderer_HasActiveSortedInstance(firstNode); } // 0x8232C900
    void DrawEarly(float, uint32_t) override {}
    void DrawMiddle(float, uint32_t) override {}
    void DrawLate(float time, uint32_t viewport) override; // 0x8232C950

    EffectSortedNode* firstNode;      // 0x08
    D3DVertexShader* orbVertexShader; // 0x0C, fxOrbVertexShader
    D3DPixelShader* frontPixelShader; // 0x10, fxOrbPixelShader
    D3DPixelShader* backPixelShader;  // 0x14, fxOrbBackPixelShader
};

// Draws the orb's quad with the back shader, then the front one, when its effect is shown in the viewport.
void FxOrbInstance_Render(FxOrbInstance* instance, const Matrix44* view, uint32_t viewport, D3DPixelShader* back,
                          D3DPixelShader* front); // 0x8232CF78
// The device's blendFactor colour as ARGB bytes, rounded.
uint32_t D3DDevice_GetBlendFactor(const D3DDevice* device); // 0x826355E8

// A spark effect's instance: at random times a lit, camera-facing spark flashes from the effect's origin along its
// axis. 28 bytes on the Xbox.
class FxElectricSparkInstance final : public EffectInstance // 0x82113EF8
{
public:
    ~FxElectricSparkInstance() override; // 0x8231A1F8, its deleting form 0x8231A1A0

    GameWorld* ownerWorld; // 0x08, the manager's world
    float creationTime;    // 0x0C, the time it was made
    float flashDelay;      // 0x10, the time to the next flash, under 0.3 at first
    float flashTimeLeft;   // 0x14, the time the flash has left
    int32_t lightHandle;   // 0x18, the flash's light handle in the world's environment, or -1 between flashes
};

// The manager's system 13 (0x60): sparks. 24 bytes on the Xbox, built inline by EffectManager_CreateEffectOfType.
class FxElectricSpark final : public EffectRenderer // 0x82113ED0
{
public:
    explicit FxElectricSpark(EffectManager* manager); // inline in EffectManager_CreateEffectOfType
    ~FxElectricSpark() override;                      // 0x82319DC8, its deleting form 0x82319D70
    EffectInstance* CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void* extra) override; // 0x82319E58
    void Update(GameWorld* world, float time) override; // 0x82319F60
    void DrawEarly(float, uint32_t) override {}
    void DrawMiddle(float, uint32_t) override {}
    void DrawLate(float time, uint32_t viewport) override; // 0x8231A008

    // The Xbox leaves lastUpdateTime and anyFlashing as Mem_Alloc gives them; they start at 0 here.
    float lastUpdateTime = 0.0f; // 0x0C, the time of the last Update
    TextureRecord* sparkTexture; // 0x10, electricsparktexture
    uint8_t anyFlashing = 0;     // 0x14, set when the last Update left an instance flashing
};

// Counts down to the next flash and starts it with a light, or keeps the light on the origin with a random brightness
// until the flash ends; returns whether it is flashing.
int32_t FxElectricSpark_UpdateInstance(FxElectricSparkInstance* instance, float step); // 0x8231A250
// The flashing spark's quad: a random length and jitter on the effect's axis, a random tint, a random flip.
void FxElectricSpark_RenderInstance(FxElectricSparkInstance* instance, uint32_t viewport); // 0x8231A498

// An energy shield effect's instance: a flickering sphere over the frame that charges up while hit. 52 bytes on the
// Xbox.
class FxEnergyShieldInstance final : public EffectInstance
{
public:
    FxEnergyShieldInstance(Effect* effect, float time); // 0x8231BEE8
    // 5 switches it off, 10 sets the size, 16 adds a quarter of the value to the charge (up to 3), 17 starts the
    // flicker.
    int32_t SetParameter(int32_t param, uintptr_t value) override; // 0x8231C488
    ~FxEnergyShieldInstance() override = default;         // its deleting form 0x8231C018

    float lastDrawTime;   // 0x08, the time of the last draw
    float size;           // 0x0C, the size, 6 at first
    float unk10;          // 0x10
    float unk14;          // 0x14
    float randoms[4];     // 0x18, random values, new each draw after time has passed
    float shieldCharge;   // 0x28, the charge, running down by 2 a time unit
    float shownAmount;    // 0x2C, how far it is shown, 0 to 1
    uint8_t isFlickering; // 0x30, set to flicker
    uint8_t flickerOn;    // 0x31, the flicker's state, on at first
};

// Brings shownAmount up or down with the charge and shows the effect by it, flickering when asked.
void FxEnergyShieldInstance_Update(FxEnergyShieldInstance* instance, float time); // 0x8231C060
// Draws the sphere's quad with the back shader, then the front one, when its effect is placed and showing.
void FxEnergyShieldInstance_Render(FxEnergyShieldInstance* instance, float time, const Matrix44* view,
                                   D3DPixelShader* back, D3DPixelShader* front); // 0x8231C1B0

// The manager's system 17 (0x70): energy shields, drawn in view-space z order with the EMP's shaders. 28 bytes on the
// Xbox.
class FxEnergyShield final : public EffectSystem
{
public:
    explicit FxEnergyShield(EffectManager* manager); // 0x8231B5A8
    ~FxEnergyShield() override;                      // 0x8231B730, its deleting form 0x8231B6D8
    EffectInstance* CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void* extra) override; // 0x8231B7F8
    bool RemoveInstance(Effect* effect) override { return EffectRenderer_RemoveSortedInstance(firstNode, effect); } // 0x8232C850
    void Update(GameWorld* world, float time) override; // 0x8231B888
    int32_t HasAnythingToDraw(uint32_t) override { return EffectRenderer_HasActiveSortedInstance(firstNode); } // 0x8232C900
    void DrawEarly(float, uint32_t) override {}
    void DrawMiddle(float, uint32_t) override {}
    void DrawLate(float time, uint32_t viewport) override; // 0x8231B8C0

    EffectSortedNode* firstNode;         // 0x08
    D3DVertexShader* shieldVertexShader; // 0x0C, fxEMPVertexShader
    D3DPixelShader* frontPixelShader;    // 0x10, fxEMPPixelShader
    D3DPixelShader* backPixelShader;     // 0x14, fxEMPBackPixelShader
    TextureAsset* shieldTexture;         // 0x18, fxEnergyShieldTexture
};

// A puff of a smoke sphere's trail, 32 bytes on the Xbox.
struct FxSmokeSpherePuff
{
    Vec4 position;      // 0x00, where its effect was
    float radius;       // 0x10, its radius, growing by 2 a time unit from 1
    float density;      // 0x14, its density, 0.45 falling by 0.045 a time unit
    float creationTime; // 0x18, the time it was made
    FxSmokeSpherePuff* next; // 0x1C, the next, older
};

// A smoke sphere effect's instance: parameter 5 shows it for 20 time units, leaving puffs as it moves. 16 bytes on
// the Xbox.
class FxSmokeSphereInstance final : public EffectInstance
{
public:
    int32_t SetParameter(int32_t param, uintptr_t value) override; // 0x8232E430
    ~FxSmokeSphereInstance() override;                    // 0x8232E1D0, its deleting form 0x8232E178

    float startTime;              // 0x08, the time it was made, then parameter 5's time
    FxSmokeSpherePuff* firstPuff; // 0x0C, the puffs, newest first
};

// Drops a puff each time unit or 2 units moved while shown, then ages the puffs, freeing those over 10 units old.
void FxSmokeSphereInstance_Update(FxSmokeSphereInstance* instance, float time); // 0x8232E238

// The manager's system 18 (0x74): smoke spheres, which fog the screen by how far the camera is inside their puffs.
// 20 bytes on the Xbox.
class FxSmokeSphere final : public EffectRenderer
{
public:
    explicit FxSmokeSphere(EffectManager* manager); // 0x8232DA68
    ~FxSmokeSphere() override;                      // 0x8232DBA0, its deleting form 0x8232DB48
    EffectInstance* CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void* extra) override; // 0x8232DC40
    void Update(GameWorld* world, float time) override; // 0x8232DCE0
    void DrawEarly(float, uint32_t) override {}
    void DrawMiddle(float, uint32_t) override {}
    void DrawLate(float time, uint32_t viewport) override; // 0x8232DD38

    D3DVertexShader* smokeVertexShader; // 0x0C, fxSmokeSphereVertexShader
    D3DPixelShader* smokePixelShader;   // 0x10, fxSmokeSpherePixelShader
};

// A footprint effect's instance: parameter 21 has the next StepAfterPhysics lay a footprint under its effect.
// 16 bytes on the Xbox.
class FxFootPrintInstance final : public EffectInstance
{
public:
    int32_t SetParameter(int32_t param, uintptr_t value) override; // 0x8231E340
    ~FxFootPrintInstance() override = default;            // its deleting form 0x8231E2F0

    struct QuadList* quadList; // 0x08, the system's
    uint8_t isPrintDue;        // 0x0C, set by parameter 21, cleared once StepAfterPhysics has looked
};

// The manager's system 14 (0x64): footprints, laid into the world's kind 9 quad list. 16 bytes on the Xbox.
class FxFootPrint final : public EffectRenderer
{
public:
    FxFootPrint(EffectManager* manager, GameWorld* world); // 0x8231E098
    ~FxFootPrint() override;                               // 0x8231E1D8, its deleting form 0x8231E180
    EffectInstance* CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void* extra) override; // 0x8231E258
    void Update(GameWorld*, float) override {} // 0x822FF3C8 walks the list and does nothing
    void StepAfterPhysics(float time, float step, GameWorld* world) override; // 0x821BF4B0
    void DrawEarly(float, uint32_t) override {}
    void DrawMiddle(float, uint32_t) override {}
    void DrawLate(float, uint32_t) override {}

    struct QuadList* quadList; // 0x0C, the world's kind 9 list, made with 24 slots when it has none
};

// When asked: casts down through the effect's origin and lays a footprint on a hit of one of ten materials.
void FxFootPrintInstance_PlaceDuePrint(FxFootPrintInstance* instance, GameWorld* world); // 0x821BF260

// One end of an electric bolt: an older instance with the same modelInstance and boltIndex arcs to the newer one. 136
// bytes on the Xbox.
class FxElectricBoltInstance final : public EffectInstance // 0x82000EC4
{
public:
    FxElectricBoltInstance(Effect* effect, GameWorld* world); // inline in FxElectricBolt_AddInstance
    int32_t SetParameter(int32_t param, uintptr_t value) override;     // 0x82319D48, 0 shows or hides it
    ~FxElectricBoltInstance() override;                       // 0x82319CF0, its deleting form 0x82319C98

    const void* modelInstance;        // 0x08, the model instance that made it, matched with boltIndex to pair the ends
    int32_t boltIndex;                // 0x0C, the spawn block's
    uint32_t colour;                  // 0x10, the colour
    int32_t arcsInBursts;             // 0x14, set to arc in bursts, with pauses and a sound
    GameWorld* ownerWorld;            // 0x18, the manager's world
    uint8_t isArcing = 0;             // 0x1C, set while arcing; the Xbox's is unset until an update with otherEnd set
    uint8_t isShown;                  // 0x1D, shown, set at first
    FxElectricBoltInstance* otherEnd; // 0x20, the instance at the bolt's other end, or null
    float textureOffset;              // 0x24, the bolts' texture offset, random each update
    float brightness;                 // 0x28, the brightness
    float firstBoltWidths[8];         // 0x2C, the first bolt's widths, random from -1 to 1 each update
    float secondBoltWidths[8];        // 0x4C, the second's
    float burstTimeLeft;              // 0x6C, the burst's time left
    float pauseTimeLeft;              // 0x70, the pause's time left
    float burstTime;                  // 0x74, the burst's time so far
    float glowScroll;                 // 0x78, the glow's texture scroll, 0 to 1
    AudioEmitterHandle sound;         // 0x7C, the burst's sound
};

// The manager's system 20 (0x7C): electric bolts between paired effects. 28 bytes on the Xbox, built inline by
// EffectManager_CreateEffectOfType.
class FxElectricBolt final : public EffectRenderer // 0x820032B8
{
public:
    explicit FxElectricBolt(EffectManager* manager); // inline in EffectManager_CreateEffectOfType
    ~FxElectricBolt() override;                      // 0x82319A88, its deleting form 0x82319A30
    // EffectManager_CreateEffectOfType makes the instances itself.
    EffectInstance* CreateInstance(void*, Effect*, float, const AssetId*, void*) override { return nullptr; }
    void Update(GameWorld* world, float time) override; // 0x821B7D08
    void DrawEarly(float, uint32_t) override {}
    void DrawMiddle(float, uint32_t) override {}
    void DrawLate(float time, uint32_t viewport) override; // 0x8223BF50

    float lastUpdateTime = 0.0f; // 0x0C, the time of the last Update
    TextureRecord* boltTexture;  // 0x10, electricbolt
    TextureRecord* glowTexture;  // 0x14, gravityGunTexture
    uint8_t anyArcing = 0;       // 0x18, set when the last Update left an end arcing; the Xbox leaves it unset at first
};

// Makes an end of a bolt and links the first older end with the same a and b to it.
FxElectricBoltInstance* FxElectricBolt_AddInstance(FxElectricBolt* system, Effect* effect, const void* a, int32_t b,
                                                   uint32_t color, int32_t bursts); // 0x82319B28
// Rolls the bolts' widths and brightness while arcing; in bursts mode, counts the pause down and starts the next burst
// with its sound. Returns whether it is arcing.
uint8_t FxElectricBoltInstance_Update(FxElectricBoltInstance* instance, float step); // 0x821B79E8
// 0x8223BBA0. Two glow bands either side of the line between the ends, then two jagged bolts along it.
void FxElectricBoltInstance_Render(FxElectricBoltInstance* instance, TextureRecord* glow, TextureRecord* bolt);
// One glow band from the line between a and b out to side.
void FxElectricBoltInstance_RenderGlow(FxElectricBoltInstance* instance, const Vec4& a, const Vec4& b,
                                       const Vec4& side); // 0x8223C390

// Marks which instances are on screen; none in split screen.
bool FxHeatHaze_CullInstances(FxHeatHaze* system, uint32_t viewport); // 0x821B1888
// On screen: placed, shown, within 80 of the camera, not 10 behind it, and within 1.5 of the screen's middle.
bool FxHeatHazeInstance_Cull(FxHeatHazeInstance* instance, const Matrix44* view,
                                 const Matrix44* projection); // 0x821B1710
void FxHeatHazeInstance_Render(FxHeatHazeInstance* instance);  // 0x82321288
// The view, projection and their product to vertex constants 192, 196 and 200; the Xbox's r3 is unused.
void FxHeatHaze_SetShaderConstants(uint32_t viewport, float time); // 0x82321C90
