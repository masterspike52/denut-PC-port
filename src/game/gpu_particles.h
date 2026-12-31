#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/effect_manager.h"
#include "game/worlds.h"

struct D3DPixelShader;
struct D3DTexture;
struct D3DVertexBuffer;
struct D3DVertexShader;
struct TextureAsset;

class GpuParticleInstance; // 0x82000EAC
struct GpuParticleEmitterDef;
struct GpuParticleBuffer;

// The effect manager's system 0 (0x2C): kind 0 effects, emitted into GpuParticleBuffers that effects with matching
// emitters share. 228 bytes on the Xbox.
class ParticleSystem final : public EffectSystem
{
public:
    struct BufferNode;
    // An instance and its clock, 24 bytes on the Xbox.
    struct InstanceNode
    {
        GpuParticleInstance* instance; // 0x00
        BufferNode* bufferNode;        // 0x04, its buffer's entry
        float creationTime;            // 0x08, when it was made
        float emitDuration;            // 0x0C, how long it emits
        int32_t emitsInBursts;         // 0x10, the emitter's
        InstanceNode* next;            // 0x14, the next
    };
    // A GpuParticleBuffer and its users, 20 bytes on the Xbox.
    struct BufferNode
    {
        GpuParticleBuffer* buffer;  // 0x00
        int32_t userCount;          // 0x04, the instances using it
        uint32_t byteCount;         // 0x08, its vertices' bytes
        uint8_t drawsOverSceneCopy; // 0x0C, the emitter's was 1: drawn over the scene copy by 0x8223C178
        uint8_t drawsEarly;   // 0x0D, likewise: drawn in DrawEarly
        uint8_t drawsLate;          // 0x0E, likewise: drawn in DrawLate rather than DrawMiddle
        BufferNode* next;           // 0x10, the next
    };

    ParticleSystem(EffectManager* manager, GameWorld* world); // 0x8231EDF8
    ~ParticleSystem() override; // 0x8231EF00, its deleting form 0x8231EEA8
    // Null past 5 MB of vertices (4 MB in multiplayer or while the script's isReplay and replayWasOnline are set), or
    // while the emitter's texture isn't loaded.
    EffectInstance* CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void* extra) override; // 0x82244490
    bool RemoveInstance(Effect* effect) override;                        // 0x822390D8
    void Update(GameWorld* world, float time) override;  // 0x821F8770
    void DrawEarly(float time, uint32_t viewport) override; // 0x82257428
    void DrawMiddle(float time, uint32_t viewport) override; // 0x821F9D10
    void DrawLate(float time, uint32_t viewport) override; // 0x821CF788
    void ReleaseUnused(float time) override; // 0x822443E0, drops the unused buffers whose last particle has died

    D3DVertexShader* vertexShaders[31]; // 0x08, made on first use
    D3DPixelShader* pixelShaders[18];   // 0x84, likewise
    InstanceNode* firstInstance;        // 0xCC
    BufferNode* firstBuffer;            // 0xD0
    TextureAsset* noiseAsset;           // 0xD4, the noise texture
    D3DTexture* noiseTexture;           // 0xD8, its first frame
    uint32_t usedBytes;                 // 0xDC, the bytes of vertices in use
    GameWorld* ownerWorld;              // 0xE0, the world
};

// Each made on first use: 0 to 2 generate, 3 to 30 draw.
D3DVertexShader* ParticleSystem_GetVertexShader(ParticleSystem* system, uint32_t index); // 0x8231F030
D3DPixelShader* ParticleSystem_GetPixelShader(ParticleSystem* system, uint32_t index);   // 0x8231F2F0

// A batch's particle for the GPU to generate, copied with its own time and index for each of the batch.
struct GpuParticleRecord
{
    float position[3];  // 0x00, the first's position
    float stride[3];    // 0x0C, the step between them
    float axis[3];      // 0x18, the axis
    float sideAxis[3];  // 0x24, sideways of it
    float upAxis[3];    // 0x30, up from it
    float velocity[3];  // 0x3C, the velocity added
    float emitterIndex; // 0x48, its emitter's index in the buffer's queuedEmitters
    float strength;     // 0x4C, the effect's
    float time;         // 0x50, its time
    float batchIndex;   // 0x54, its index in the batch
};
static_assert(sizeof(GpuParticleRecord) == 88);

// A ring of point sprites the GPU moves; vertexKind picks the vertex: 0 position, velocity and acceleration (40 bytes),
// 1 theta (32), 2 coloured theta (32), 3 coloured theta round an axis (40). 352 bytes on the Xbox.
struct GpuParticleBuffer
{
    Vec4 lightColour;     // 0x00, pixel constant 195 unless ignoresLight is set without isShadowed; all 1 at first
    Vec4 secondLightColour;     // 0x10, pixel constant 196 likewise
    uint32_t vertexKind; // 0x20, the vertex kind
    int32_t shadingMode;  // 0x24, 1 lit, 2 and 3 perturbing; 3 also takes the second texture
    uint32_t vertexCount; // 0x28, the vertices, at most 250000
    uint32_t nextVertex; // 0x2C, the next to write
    uint32_t undrawnCount; // 0x30, the oldest left undrawn
    uint32_t firstRangeStart; // 0x34, the draw's first range: start and count
    uint32_t firstRangeCount; // 0x38
    uint32_t secondRangeStart; // 0x3C, and its second
    uint32_t secondRangeCount; // 0x40
    float halfPointSize;    // 0x44, half the point size
    float lastDeathTime;    // 0x48, when the last particle dies
    uint8_t drawnThisFrame; // 0x4C, set once drawn this frame
    int32_t isShareable;    // 0x50
    int32_t isSoftEdged;    // 0x54, picks the soft-edged shaders; the lit blend's second texture then goes to sampler 2
    float softEdgeDistance; // 0x58, pixel constant 193's z is its reciprocal
    float framesPerSecond; // 0x5C, vertex constant 197's w
    float unk60;            // 0x60, 1
    float unk64;            // 0x64, 2
    float unk68;            // 0x68, 1
    float unk6C;            // 0x6C, 2
    float unk70;            // 0x70, 3
    float unk74;            // 0x74, 5
    float unk78;            // 0x78, 1
    float endAlpha;         // 0x7C, vertex constant 208's w
    float fadeInEnd;        // 0x80, vertex constant 209 is made from it and fadeOutStart
    float fadeOutStart;     // 0x84
    uint32_t colour;          // 0x88, the colour, 0xAARRGGBB
    int32_t blendMode;        // 0x8C, the blend states: 1, 2 or any other
    float blendFactorAlpha;   // 0x90, above 0 the blend factor's alpha
    uint32_t highlightColour; // 0x94, a colour, 0xRRGGBBAA
    float highlightPower;              // 0x98, 1
    float perturbationScale;  // 0x9C, pixel constant 4's x and y in the perturbing blends
    int32_t isFourFrame;      // 0xA0, picks the four-frame shaders
    int32_t ignoresLight;     // 0xA4
    int32_t isShadowed;       // 0xA8, picks the shadowed shaders
    int32_t skipsAxisDrag;            // 0xAC, bool constant 0
    int32_t turnsAlongVelocity;            // 0xB0, bool constant 2
    int32_t wobbles;          // 0xB4, picks the wobbling shaders for kind 2
    float wobbleFirstA;       // 0xB8, vertex constants 211 to 212
    float wobbleFirstB;       // 0xBC
    float wobbleFirstC;       // 0xC0
    float wobbleFirstD;       // 0xC4
    float wobbleSecondA;      // 0xC8
    float wobbleSecondB;      // 0xCC
    float wobbleSecondC;      // 0xD0
    float wobbleSecondD;      // 0xD4
    float dragBase;           // 0xD8, the velocity drag's base, at most 0.999, as logs in vertex constant 208
    int32_t flickers;            // 0xDC, bool constant 1
    float flickersPerSecond;              // 0xE0, vertex constant 210's x
    int32_t hasRamp;          // 0xE4, bool constant 3; vertex constants 213 and 214 are set only with it
    int32_t rampsBeforeSplit; // 0xE8
    float rampSplit;          // 0xEC
    float gravity;            // 0xF0
    D3DVertexShader* vertexShader;    // 0xF4, draws
    D3DPixelShader* pixelShader;      // 0xF8
    AssetId textureId;                // 0xFC, the texture
    TextureAsset* textureAsset;       // 0x100
    D3DTexture* texture;              // 0x104, its middle frame
    AssetId secondTextureId;          // 0x108, the second texture
    TextureAsset* secondTextureAsset; // 0x10C
    D3DTexture* secondTexture;        // 0x110, its middle frame, or null for the first again
    D3DVertexBuffer* vertexBuffer; // 0x114
    uint8_t* vertices;        // 0x118, the vertices, locked once for good
    struct GpuParticleRecord* queuedRecords; // 0x11C, what the GPU is to generate, up to undrawnCount, for kinds 0 to 2
    uint32_t queuedCount;    // 0x120, how many are queued
    uint32_t maxQueuedCount; // 0x124, undrawnCount again
    const struct GpuParticleEmitterDef* queuedEmitters[10]; // 0x128, the emitters they came from, by emitterIndex
    uint32_t queuedEmitterCount;             // 0x150, how many
    D3DVertexShader* generationVertexShader; // 0x154, the generation shaders
    D3DPixelShader* generationPixelShader;   // 0x158
    uint8_t isStopped;                       // 0x15C, set to stop emitting and drawing
};

// Null when out of memory or for an unknown kind; the arguments are in the Xbox's order (the remaining fields' names).
GpuParticleBuffer* GpuParticleBuffer_Create(ParticleSystem* system, uint32_t kind, int32_t shadingMode, int32_t isSoftEdged,
                                            int32_t isFourFrame, int32_t isShareable, uint32_t count, uint32_t undrawnCount,
                                            float pointSize, int32_t ignoresLight, int32_t isShadowed, float dragBase, float endAlpha,
                                            float fadeInEnd, float fadeOutStart, int32_t unkAC, int32_t unkDC, float unkE0,
                                            float gravity, float softEdgeDistance, float framesPerSecond, int32_t unkB0, int32_t wobbles,
                                            float wobbleFirstA, float wobbleFirstB, float wobbleFirstC, float wobbleFirstD, float wobbleSecondA,
                                            float wobbleSecondB, float wobbleSecondC, float wobbleSecondD, int32_t hasRamp, int32_t rampsBeforeSplit,
                                            float rampSplit); // 0x8231FB38
void GpuParticleBuffer_Destroy(GpuParticleBuffer* buffer); // 0x823202C0
void GpuParticleBuffer_Restart(GpuParticleBuffer* buffer); // 0x823210C8
// The second texture is kept unless one is given.
void GpuParticleBuffer_SetTextures(GpuParticleBuffer* buffer, const AssetId* texture,
                                   const AssetId* texture2); // 0x823203C0
// Each returns the vertex written, or -1 when stopped or when prev is given and the vertex it would reuse is still
// within its life of it.
int32_t GpuParticleBuffer_EmitPosVelAccel(GpuParticleBuffer* buffer, const Vec4* position, const Vec4* velocity,
                                          const Vec4* acceleration, float sizeMin, float sizeMax, float lifeLow,
                                          float lifeHigh, float startAlpha, float endAlpha, float time,
                                          float prev); // 0x82320498
int32_t GpuParticleBuffer_EmitTheta(GpuParticleBuffer* buffer, const Vec4* position, const Vec4* velocity,
                                    uint8_t randomByte, float angle, float lowA, float highA, float lowB, float highB,
                                    float lifeLow, float lifeHigh, float startAlpha, float endAlpha, float time,
                                    float prev); // 0x82320688
int32_t GpuParticleBuffer_EmitThetaColoured(GpuParticleBuffer* buffer, const Vec4* position, const Vec4* velocity,
                                            uint8_t randomByte, float angle, float lowA, float highA, float lowB,
                                            float highB, float lifeLow, float lifeHigh, float alpha, uint32_t colour,
                                            float time, float prev); // 0x823209B0
int32_t GpuParticleBuffer_EmitThetaColouredRing(GpuParticleBuffer* buffer, const Vec4* position,
                                                const Vec4* velocity, uint8_t randomByte, float angle, float lowA,
                                                float highA, float lowB, float highB, float lifeLow, float lifeHigh,
                                                float alpha, uint32_t colour, const Vec4* axis, float axisSpeed,
                                                float axisAcceleration, float time, float prev); // 0x82320CF8
// Once a frame (drawnThisFrame), until the last particle dies; tiled splits the draws by the screen's tiles.
void GpuParticleBuffer_Draw(GpuParticleBuffer* buffer, float time, uint32_t viewport, bool tiled); // 0x821F9DC8

// An entry of a world's 0xBB8 list.
struct WorldParticleBuffer
{
    uint8_t unk00[4];
    GpuParticleBuffer* buffer; // 0x04
    WorldParticleBuffer* next; // 0x08, the next
};

// Up to 100 spinning quads the GPU moves, each born with its own clock. 52 bytes on the Xbox.
struct GpuParticleIndependent
{
    TextureAsset* textureAsset;       // 0x00, the texture
    TextureAsset* secondTextureAsset; // 0x04, the second
    D3DTexture* texture;              // 0x08
    D3DTexture* secondTexture;        // 0x0C
    uint32_t alphaReference;          // 0x10, the alpha reference, 127
    uint32_t writesDepth;                   // 0x14, 1
    uint32_t nextParticle;            // 0x18, the next to write
    uint32_t particleCount;           // 0x1C, how many
    uint8_t* vertices;                // 0x20, the vertices, four 56-byte ones each
    D3DVertexBuffer* vertexBuffer; // 0x24
    D3DVertexShader* vertexShader; // 0x28
    D3DPixelShader* pixelShader;   // 0x2C
    float lastDeathTime;           // 0x30, when the last dies
};

GpuParticleIndependent* GpuParticleIndependent_Create(const AssetId* texture, const AssetId* texture2); // 0x822F86F8
void GpuParticleIndependent_Destroy(GpuParticleIndependent* particles); // 0x822F8CC8
// A quad turned about a random axis, spinning about another; always 1.
int32_t GpuParticleIndependent_AddParticle(GpuParticleIndependent* particles, const Vec4* position,
                                           const Vec4* velocity, float spin, float width, float height,
                                           uint32_t colour, float time, float life); // 0x822F8E20
void GpuParticleIndependent_Draw(GpuParticleIndependent* particles, float time, uint32_t viewport); // 0x822FA068

// A kind 2 effect's asset: four emitters, each with a rate, a duration and a life, then the quads' textures.
struct ExplosionEffectAsset
{
    uint32_t unk00;
    float thetaRate;            // 0x04, the first emitter's particles per time unit
    float thetaDuration;        // 0x08, how long it emits
    float thetaLife;            // 0x0C, the life
    float thetaSpread;          // 0x10, the spread about the effect
    float thetaSizeMin;         // 0x14
    float thetaSizeMax;         // 0x18
    float thetaSpeedMin;        // 0x1C, the speed range
    float thetaSpeedMax;        // 0x20
    float thetaAngleSpread;     // 0x24, the angle's spread
    uint8_t thetaColour[4];     // 0x28, the colour's red, green and blue
    AssetId thetaTexture;       // 0x2C, the textures
    AssetId thetaSecondTexture; // 0x30
    float colouredRate;        // 0x34, the second emitter, coloured
    float colouredDuration;    // 0x38
    float colouredLife;        // 0x3C
    float colouredSpread;      // 0x40
    float colouredSizeMin;     // 0x44
    float colouredSizeMax;     // 0x48
    float colouredSpeedMin;    // 0x4C
    float colouredSpeedMax;    // 0x50
    float colouredAngleSpread; // 0x54
    uint8_t colouredColour[4]; // 0x58
    AssetId colouredTexture;   // 0x5C
    float fallingRate;         // 0x60, the third, falling
    float fallingDuration;     // 0x64
    float fallingLife;         // 0x68
    float fallingSpread;       // 0x6C
    float fallingSizeMin;      // 0x70
    float fallingSizeMax;      // 0x74
    float fallingSpeedMin;     // 0x78
    float fallingSpeedMax;     // 0x7C
    AssetId fallingTexture;    // 0x80
    float quadRate;            // 0x84, the quads
    float quadDuration;        // 0x88
    float quadLife;            // 0x8C
    float quadSpread;          // 0x90
    float quadSizeMin;         // 0x94, the size range
    float quadSizeMax;         // 0x98
    float quadSpeedMin;        // 0x9C, the speed range
    float quadSpeedMax;        // 0xA0
    float quadSpinMin;         // 0xA4, the spin range, either way
    float quadSpinMax;         // 0xA8
    uint8_t quadColour[4];     // 0xAC
    AssetId quadTexture;       // 0xB0
    AssetId quadSecondTexture; // 0xB4
};
static_assert(sizeof(ExplosionEffectAsset) == 0xB8);

// A kind 2 effect: three particle rings and the quads, emitted at the effect while it's placed. 68 bytes on the Xbox.
class ExplosionEffectInstance final : public EffectInstance // 0x82113FDC
{
public:
    ExplosionEffectInstance(Effect* effect, const ExplosionEffectAsset* asset, float time,
                  ParticleSystem* system); // 0x8231C578
    ~ExplosionEffectInstance() override;   // 0x8231C958, its deleting form 0x8231C900
    void Draw(float time, uint32_t viewport) override; // 0x8231D8D0
    // 5 restarts every clock.
    int32_t SetParameter(int32_t param, uintptr_t value) override; // 0x8231D9A8
    void Update(float time);                              // 0x8231C9E8

    const ExplosionEffectAsset* explosionAsset; // 0x08
    float startTime;        // 0x0C, the time it was made, or last restarted
    float lastUpdateTime;   // 0x10, the time of the last update
    float thetaClock;       // 0x14, each emitter's clock
    float colouredClock;    // 0x18
    float fallingClock;     // 0x1C
    float quadClock;        // 0x20
    float thetaInterval;    // 0x24, each emitter's time between particles
    float colouredInterval; // 0x28
    float fallingInterval;  // 0x2C
    float quadInterval;     // 0x30
    GpuParticleBuffer* thetaBuffer;    // 0x34, the first emitter's, theta
    GpuParticleBuffer* colouredBuffer; // 0x38, the second's, coloured
    GpuParticleBuffer* fallingBuffer;  // 0x3C, the third's, falling
    GpuParticleIndependent* quads;     // 0x40, the quads
};

// The effect manager's system 2, whose instances are ExplosionEffectInstances. 12 bytes on the Xbox.
class ExplosionEffectSystem final : public EffectRenderer // 0x82113FE8
{
public:
    using EffectRenderer::EffectRenderer;
    ~ExplosionEffectSystem() override; // 0x8231DA68, its deleting form 0x8231DA10
    // extra is the manager's ParticleSystem.
    EffectInstance* CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void* extra) override; // 0x8231DAE0
    void Update(GameWorld* world, float time) override; // 0x8231DB68
    void DrawEarly(float, uint32_t) override {}
    void DrawMiddle(float, uint32_t) override {}
    void DrawLate(float, uint32_t) override {}
};

// A kind 3 effect's asset: quads the GPU moves and spins, emitted in a cone or a disc about the effect's axis.
struct QuadParticleDef
{
    uint8_t unk00[4];
    uint32_t soundCue;         // 0x04, its sound cue
    uint32_t keptCount;        // 0x08, the particles kept, with undrawnCount at most 500
    uint32_t undrawnCount;     // 0x0C, the oldest left undrawn
    int32_t keepsOwnParticles; // 0x10, set to keep its own GpuParticleAsset
    AssetId textureId;         // 0x14, the textures
    AssetId secondTextureId;   // 0x18
    uint8_t colour[4];         // 0x1C, the colour's red, green and blue unless the effect gives one
    float colourScaleMin;      // 0x20, the range the colour is scaled by
    float colourScaleMax;      // 0x24
    float colourAddMin;        // 0x28, the range added to it
    float colourAddMax;        // 0x2C
    int32_t blendMode;         // 0x30, the blend: 1, 2 or any other
    float blendFactorAlpha;    // 0x34, above 0 the blend factor's alpha
    uint8_t pixelColour[4];    // 0x38, pixel constant 192's red, green and blue
    float pixelAlpha;          // 0x3C, and its alpha
    float offsetMin[3];        // 0x40, the least offset a particle spawns at
    float offsetMax[3];        // 0x4C, the most
    float alphaReference;      // 0x58, the alpha reference
    float startAlphaMin;       // 0x5C, a range scaled by the effect's strength
    float startAlphaMax;       // 0x60
    float fadeInEnd;           // 0x64, the fade in
    float endAlphaMin;         // 0x68, another range scaled by strength
    float endAlphaMax;         // 0x6C
    float fadeOutStart;        // 0x70, the fade out
    float widthMin;            // 0x74, the width range
    float widthMax;            // 0x78
    float heightMin;           // 0x7C, the height range
    float heightMax;           // 0x80
    float lean;                // 0x84, how far the corners lean
    float spread;              // 0x88, the spread about the axis
    float speedMin;            // 0x8C, the speed range
    float speedMax;            // 0x90
    float dragBase;            // 0x94, the velocity drag's base, taken at most 0.999
    float spinMin;             // 0x98, the spin range, either way
    float spinMax;             // 0x9C
    float gravity;             // 0xA0, vertex constant 196's x, negated
    float lifeMin;             // 0xA4, the life range
    float lifeMax;             // 0xA8
    float emitDuration;        // 0xAC, how long it emits, or 0 for ever
    float spawnRate;           // 0xB0, the particles per time unit, or per burst
    int32_t isBurst;           // 0xB4, set for one burst, which ends the effect
    int32_t emitsInCone;       // 0xB8, set to emit in a cone rather than a disc
    int32_t inheritsMotion;    // 0xBC, set when its particles take on the effect's motion
    uint8_t unkC0[4];
    int32_t tintsByScreen;     // 0xC4, set to tint by the screen's colour under the effect
    uint8_t unkC8[4];
    int32_t usesPfvShader; // 0xCC, picks the PFV vertex shader
    int32_t usesYfvShader; // 0xD0, picks the YFV one
    int32_t isUnlit;         // 0xD4, bool constant 0
};
static_assert(sizeof(QuadParticleDef) == 0xD8);

// A ring of quads, four 60-byte vertices each, that kind 3 effects with the same settings share. 144 bytes on the
// Xbox.
struct GpuParticleAsset
{
    TextureAsset* textureAsset;       // 0x00, the texture
    TextureAsset* secondTextureAsset; // 0x04, the second
    AssetId textureId;                // 0x08, their ids
    AssetId secondTextureId;          // 0x0C
    uint8_t drawnThisFrame;           // 0x10, cleared each frame before the instances draw
    uint32_t nextParticle;            // 0x14, the next to write
    uint32_t particleCount;           // 0x18, how many
    uint32_t undrawnCount;            // 0x1C, the oldest left undrawn
    uint32_t firstRangeStart;         // 0x20, the draw's first range: start and count
    uint32_t firstRangeCount;         // 0x24
    uint32_t secondRangeStart;        // 0x28, and its second
    uint32_t secondRangeCount;        // 0x2C
    uint8_t* vertices;                // 0x30, the vertices, locked once for good
    D3DVertexBuffer* vertexBuffer;    // 0x34
    int32_t blendMode;                // 0x38, the blend
    float blendFactorAlpha;           // 0x3C, the blend factor's alpha, at most 1
    Vec4 pixelColour;                 // 0x40, pixel constant 192
    float dragBase;                   // 0x50, the velocity drag's base
    float gravity;                    // 0x54
    float fadeInEnd;                  // 0x58, the fade in
    float fadeOutStart;               // 0x5C, the fade out
    float fadeInScale;                // 0x60, the reciprocals of the fades' lengths, or 999999
    float middleScale;                // 0x64
    float fadeOutScale;               // 0x68
    uint32_t alphaReference;          // 0x6C, the alpha reference, 0 to 255
    float lean;                       // 0x70, how far the corners lean
    D3DVertexShader* vertexShader;    // 0x74
    D3DPixelShader* pixelShader;      // 0x78
    float lastDeathTime;              // 0x7C, when the last particle dies
    int32_t isUnlit;                    // 0x80, bool constant 0
    int32_t isShareable;              // 0x84, set when others may share it
};

// Null when out of memory or when its vertex buffer fails.
GpuParticleAsset* GpuParticleAsset_Create(const QuadParticleDef* asset); // 0x822F88D8
void GpuParticleAsset_Destroy(GpuParticleAsset* particles);              // 0x822F8D78
// A quad turned about a random axis, spinning about another, fading between a and b; always 1.
int32_t GpuParticleAsset_AddParticle(GpuParticleAsset* particles, const Vec4* position, const Vec4* velocity,
                                     float spin, float width, float height, float life, float a, float b, float time,
                                     uint32_t colour); // 0x822F97D8
// Whether an effect with the asset can draw into the particles.
bool EffectHandlerKind3_CanShareAsset(const QuadParticleDef* asset, const GpuParticleAsset* particles); // 0x822F7108
void GpuParticleAsset_Draw(GpuParticleAsset* particles, float time, uint32_t viewport); // 0x8223E138

// A kind 3 effect's instance: it emits into a GpuParticleAsset while the effect is placed and on. 208 bytes on the
// Xbox.
class QuadParticleInstance final : public EffectInstance // 0x821136EC
{
public:
    // The Xbox's r8 is the colour, as bytes, that the effect's id argument carries for this kind.
    QuadParticleInstance(Effect* effect, GpuParticleAsset* particles, const QuadParticleDef* asset, float time,
                  const uint8_t* colour, GameWorld* world); // 0x822F7218
    ~QuadParticleInstance() override;                       // 0x822F76B8, its deleting form 0x822F7660
    // 5 places it at once, 7 sets how long it emits, 12 its wind and 22 restarts its clock.
    int32_t SetParameter(int32_t param, uintptr_t value) override; // 0x822F8618

    GpuParticleAsset* particleAsset;    // 0x08
    const QuadParticleDef* particleDef; // 0x0C, its asset
    float clock;                        // 0x10, its clock
    float spawnInterval;                // 0x14, the time between particles
    uint8_t unk18[8];
    Vec4 sideAxis;                       // 0x20, sideways of the effect's axis
    Vec4 upAxis;                         // 0x30, up from it
    Vec4 emitPosition;                   // 0x40, where the effect is
    Vec4 emitAxis;                       // 0x50, its axis
    Vec4 wind;                           // 0x60, the wind, added to each particle's velocity
    Vec4 tint;                           // 0x70, the colour
    uint32_t exportViewport;             // 0x80, the viewport the screen colour was exported in
    D3DVertexBuffer* exportBuffer;       // 0x84, the screen colour, exported
    float* exportedColour;               // 0x88, its data, locked
    D3DVertexShader* exportVertexShader; // 0x8C
    D3DPixelShader* exportPixelShader;   // 0x90
    uint8_t unk94[0xC];
    Vec4 lastEmitPosition;       // 0xA0, where the effect was last update
    float emitTimeLeft;          // 0xB0, how long it has left to emit
    AudioEmitterHandle sound;    // 0xB4
    GameWorld* ownerWorld;       // 0xC0, the world
    uint8_t needsColourExport;   // 0xC4, set while the screen colour is to be exported
    uint8_t needsColourReadback; // 0xC5, set while it is to be read back
    uint8_t needsPlacement;      // 0xC6, set until it has been placed
    uint8_t hasSound;            // 0xC7, set when its asset's cue exists
};

// Emits the particles due since the clock, spread along the effect's path, then keeps its sound with it.
void QuadParticleInstance_Update(QuadParticleInstance* instance, float time); // 0x822F7798
// Exports the screen's colour under the effect, then reads it back in the same viewport's next pass to tint by.
void QuadParticleInstance_SampleScreenColour(QuadParticleInstance* instance, uint32_t viewport); // 0x822F81D8

// The effect manager's system 3 (0x38): kind 3 effects, sharing GpuParticleAssets where they can. 24 bytes on the
// Xbox.
class QuadParticleSystem final : public EffectSystem // 0x82002DEC
{
public:
    struct AssetNode;
    // An instance and its clock, 24 bytes on the Xbox.
    struct Node
    {
        QuadParticleInstance* instance; // 0x00
        float creationTime;             // 0x04, when it was made
        float emitDuration;             // 0x08, how long it emits
        int32_t isBurst;                // 0x0C, the asset's
        AssetNode* assetNode;           // 0x10, its particles' entry
        Node* next;                     // 0x14, the next
    };
    // A GpuParticleAsset and its users, 12 bytes on the Xbox.
    struct AssetNode
    {
        GpuParticleAsset* particles; // 0x00
        int32_t userCount;           // 0x04, the instances using it
        AssetNode* next;             // 0x08, the next
    };

    explicit QuadParticleSystem(EffectManager* manager)
        : EffectSystem(manager), firstInstance(nullptr), firstAsset(nullptr), usedBytes(0), ownerWorld(manager->world)
    {
    }
    ~QuadParticleSystem() override; // 0x822F6D68, its deleting form 0x822F6D10
    // Null while the particles in use take more than 512 KB.
    EffectInstance* CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void* extra) override; // 0x822F6E18
    bool RemoveInstance(Effect* effect) override;                        // 0x822F6F80
    void Update(GameWorld* world, float time) override;  // 0x821B2B60
    void DrawEarly(float time, uint32_t viewport) override; // 0x82274B30
    void DrawMiddle(float time, uint32_t viewport) override; // 0x821B5798
    void DrawLate(float, uint32_t) override {}
    void ReleaseUnused(float time) override; // 0x822F7050, drops the unused particles whose last has died

    Node* firstInstance;   // 0x08
    AssetNode* firstAsset; // 0x0C
    uint32_t usedBytes;    // 0x10, the bytes of vertices in use
    GameWorld* ownerWorld; // 0x14, the world
};

// A kind 0 effect's emitter: the GpuParticleBuffer it needs, then how and when its particles spawn and move. The
// buffer's fields it fills have the same names unless a comment gives another.
struct GpuParticleEmitterDef
{
    uint8_t unk00[4];
    uint32_t soundCue;     // 0x04, its sound cue
    uint32_t vertexKind;   // 0x08, the buffer's kind
    int32_t shadingMode;   // 0x0C
    uint32_t vertexCount;  // 0x10, the vertices
    uint32_t undrawnCount; // 0x14
    int32_t isSoftEdged;   // 0x18
    uint8_t unk1C[4];
    int32_t drawsOverSceneCopy; // 0x20, 1 to draw over the scene copy, by 0x8223C178
    int32_t drawsEarly;   // 0x24, 1 to draw in DrawEarly
    int32_t drawsLate;          // 0x28, 1 to draw in DrawLate rather than DrawMiddle
    int32_t isFourFrame;        // 0x2C
    int32_t turnsAlongVelocity;              // 0x30
    AssetId textureId;          // 0x34, the textures
    AssetId secondTextureId;    // 0x38
    float colour[3];            // 0x3C, the colour unless the effect gives one
    float colourScaleMin;       // 0x48, the range the colour is scaled by
    float colourScaleMax;       // 0x4C
    float colourAddMin;         // 0x50, the range added to it
    float colourAddMax;         // 0x54
    int32_t blendMode;          // 0x58
    float blendFactorAlpha;     // 0x5C, before it's clamped
    uint32_t highlightColour;   // 0x60
    float highlightPower;                // 0x64
    float perturbationScale;    // 0x68
    float softEdgeDistance;     // 0x6C
    float framesPerSecond;     // 0x70
    float pointSize;            // 0x74, the point size
    float offsetMin[3];         // 0x78, the least offset a particle spawns at
    float offsetMax[3];         // 0x84, the most
    int32_t emitsAlongY;        // 0x90, set to emit along (0, 1, 0) rather than the effect's axis
    float axisOffset;           // 0x94, how far along the axis it emits from
    float startAlphaMin;        // 0x98, a range scaled by the effect's strength
    float startAlphaMax;        // 0x9C
    float fadeInEnd;            // 0xA0
    float endAlphaMin;          // 0xA4, the buffer's endAlpha; with endAlphaMax another range scaled by strength
    float endAlphaMax;          // 0xA8
    float fadeOutStart;         // 0xAC
    int32_t flickers;              // 0xB0
    float flickersPerSecond;                // 0xB4
    float startSizeMin;         // 0xB8, two ranges, both scaled by scale
    float startSizeMax;         // 0xBC
    float endSizeMin;           // 0xC0
    float endSizeMax;           // 0xC4
    float spread;               // 0xC8, the spread about the axis
    float speedMin;             // 0xCC, the speed range
    float speedMax;             // 0xD0
    float accelerationMin;      // 0xD4, kind 0's acceleration range
    float accelerationMax;      // 0xD8
    float dragBase;             // 0xDC
    int32_t wobbles;            // 0xE0
    float wobbleFirst[4];       // 0xE4, wobbleFirstA to wobbleFirstD
    float wobbleSecond[4];      // 0xF4, wobbleSecondA to wobbleSecondD
    int32_t randomByteMin;      // 0x104, the range of the byte kinds 1 to 3 carry
    int32_t randomByteMax;      // 0x108
    float angleMin;             // 0x10C, the angle range, either way
    float angleMax;             // 0x110
    int32_t hasRamp;            // 0x114
    int32_t rampsBeforeSplit;   // 0x118
    float rampSplit;            // 0x11C
    float gravity;              // 0x120, kind 0's fall, times scale
    float lifeMin;              // 0x124, the life range
    float lifeMax;              // 0x128
    float startDelay;           // 0x12C, how long it waits before its first particle
    float emitDuration;         // 0x130, how long it emits, or 0 for ever
    float pauseDuration;        // 0x134, how long it pauses between bursts
    float clockOffset;          // 0x138, taken off its clock at first
    float spawnRate;            // 0x13C, the particles per time unit, or per burst
    int32_t emitsByDistance;    // 0x140, set to emit by the distance moved too
    float distanceRate;         // 0x144, the particles per point size moved
    int32_t emitsInBursts;      // 0x148, set to emit in bursts
    int32_t emitsInCone;        // 0x14C, set to emit in a cone rather than a disc
    int32_t skipsAxisDrag;             // 0x150
    float axisSpeedMin;         // 0x154, the range of speed along the axis
    float axisSpeedMax;         // 0x158
    float axisAccelerationMin;  // 0x15C, the range of acceleration along it
    float axisAccelerationMax;  // 0x160
    float scale;                // 0x164, scales the sizes, offsets and speeds; parameter 20 sets it
    AssetId particleEffectId;   // 0x168, an effect spawned at each particle, which then follows it
    int32_t inheritsMotion;     // 0x16C, set when its particles take on the effect's motion
    uint8_t unk170[4];
    int32_t tintsByScreen;    // 0x174, set to tint by the screen's colour under the effect
    uint8_t unk178[4];
    int32_t ignoresLight; // 0x17C
    int32_t isShadowed;   // 0x180
};
static_assert(sizeof(GpuParticleEmitterDef) == 0x184);

// 0x8231F458. Whether an effect with the emitter can draw into the buffer.
bool GpuParticleBuffer_MatchesEmitterDef(const GpuParticleEmitterDef* def, const GpuParticleBuffer* buffer);

// A particle a spawned effect follows: its parent's locator buffer, the particle's record in it and its index.
struct FollowedParticle
{
    // What the locator export writes for each particle, 32 bytes.
    struct Record
    {
        float position[3];  // 0x00, its position
        int32_t isAlive;    // 0x0C, cleared once it's dead
        float direction[3]; // 0x10, its direction
        uint8_t unk1C[4];
    };

    D3DVertexBuffer* locatorBuffer; // 0x00, held while the child lives
    const Record* record;           // 0x04
    int32_t index;                  // 0x08
};

// A kind 0 effect's instance: it emits into a shared GpuParticleBuffer while the effect is on. 272 bytes on the Xbox.
class GpuParticleInstance final : public EffectInstance
{
public:
    // The IDB's ParticleLocator_LoadShaders. With a particleEffectId and no extra it also makes the locator export.
    GpuParticleInstance(Effect* effect, GpuParticleBuffer* buffer, const GpuParticleEmitterDef* def,
                  const FollowedParticle* extra, float time, const uint8_t* colour,
                  GameWorld* world); // 0x82245260
    ~GpuParticleInstance() override; // 0x821DD4D0, its deleting form 0x82246738
    void Draw(float time, uint32_t viewport) override; // 0x8231F828
    // 5 and 6 place it, 7 sets how long it emits, 8 its delay, 9 its speed, 12 its wind, 15 its offset box, 20 its
    // emitter's scale and 22 restarts its clock.
    int32_t SetParameter(int32_t param, uintptr_t value) override; // 0x8224A6B0

    GpuParticleBuffer* particleBuffer;       // 0x08
    const GpuParticleEmitterDef* emitterDef; // 0x0C, its emitter
    float clock;                             // 0x10, its clock
    float spawnInterval;                     // 0x14, the time between particles
    uint8_t unk18[8];
    Vec4 sideAxis;                        // 0x20, sideways of the axis
    Vec4 upAxis;                          // 0x30, up from it
    Vec4 emitPosition;                    // 0x40, where it emits from
    Vec4 emitAxis;                        // 0x50, the axis
    Vec4 wind;                            // 0x60, the wind, added to each particle's velocity
    Vec4 tint;                            // 0x70, the colour
    uint32_t exportViewport;              // 0x80, the viewport the screen colour was exported in
    D3DVertexBuffer* exportBuffer;        // 0x84, the screen colour, exported
    float* exportedColour;                // 0x88, its data, locked
    D3DVertexShader* exportVertexShader;  // 0x8C
    D3DPixelShader* exportPixelShader;    // 0x90
    void* particleEffectAsset;            // 0x94, the effect spawned at each particle
    D3DVertexBuffer* locatorBuffer;       // 0x98, the particles' locator records, exported
    uint8_t* locatorRecords;              // 0x9C, their data, locked
    uint32_t locatorCount;                // 0xA0, how many
    D3DVertexShader* locatorVertexShader; // 0xA4, the locator export's
    D3DPixelShader* locatorPixelShader;   // 0xA8
    uint8_t unkAC[4];
    Vec4 lastEmitPosition;             // 0xB0, where it emitted from last
    float emitTimeLeft;                // 0xC0, how long it has left to emit
    float pauseTimeLeft;               // 0xC4, how long its pause has left
    float waitedTime;                  // 0xC8, how long it has waited
    float activationDelay;             // 0xCC, how long until parameter 8 turns it on
    float offsetBoxMin[3];             // 0xD0, parameter 15's offset box
    float offsetBoxMax[3];             // 0xDC
    float overrideSpeed;               // 0xE8, parameter 9's speed
    FollowedParticle followedParticle; // 0xEC, the particle it follows, if spawned at one
    AudioEmitterHandle sound;          // 0xF8
    GameWorld* ownerWorld;             // 0x104, the world
    uint8_t needsColourExport;         // 0x108, set while the screen colour is to be exported
    uint8_t needsColourReadback;       // 0x109, set while it is to be read back
    uint8_t needsPlacement;            // 0x10A, set until it has been placed
    uint8_t isIdle;                    // 0x10B, set while it isn't emitting
    uint8_t usesOffsetBox;             // 0x10C, set while parameter 15's box replaces the emitter's
    uint8_t usesOverrideSpeed;         // 0x10D, set while parameter 9's speed replaces the emitter's
    uint8_t hasSound;                  // 0x10E, set when its emitter's cue exists
    uint8_t hasWaited;                 // 0x10F, set once it has waited its emitter's startDelay
};

// Emits the particles due since the clock: kinds 0 to 2 queue them for the GPU when they can, the rest are written.
void GpuParticleInstance_Update(GpuParticleInstance* instance, GameWorld* world, float time); // 0x821F5D48
// Queues count particles from start, stride apart, for the GPU to generate; 0 when stopped or full.
int32_t GpuParticleBuffer_QueueParticles(GpuParticleBuffer* buffer, const GpuParticleEmitterDef* def, float alpha,
                                           float time, float step, float count, const Vec4* start,
                                           const Vec4* stride, const Vec4* axis, const Vec4* side, const Vec4* up,
                                           const Vec4* velocity); // 0x821F5A68
// Generates the queued particles into the buffer's vertices by memory export.
void GpuParticleBuffer_GenerateQueued(GpuParticleBuffer* buffer); // 0x821F88B0
// Exports each particle's position and direction into the instance's locator records.
void GpuParticleInstance_ExportLocators(GpuParticleInstance* instance, float time); // 0x8231F898
// As QuadParticleInstance_SampleScreenColour, for a kind 0 instance.
void GpuParticleInstance_SampleScreenColour(GpuParticleInstance* instance, uint32_t viewport); // 0x822574F8
