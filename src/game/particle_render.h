#pragma once

#include <cstdint>

#include "core/math.h"

struct D3DDevice;
struct Particle;
struct ParticleEmitter;
struct ParticleEmitterTable;
struct GameWorld;

// A particle and its squared distance from the eye, as SortParticlesByDistance lists them.
struct ParticleDistance
{
    Particle* particle; // 0x00
    float distanceSq;   // 0x04
};

extern ParticleDistance g_sortedParticles[512];
extern int32_t g_drawingParticleArrows; // set while state 6 emitters draw; nothing reads it

// A sprite corner: its corner and texture coordinate, three 10:10:10 axes, its centre in view space and a colour.
struct ParticleSpriteVertex
{
    uint32_t corner[2]; // 0x00, halves
    uint32_t axes[3];   // 0x08
    uint32_t centre[2]; // 0x14, halves
    uint32_t colour;    // 0x1C
};
static_assert(sizeof(ParticleSpriteVertex) == 32);

int Sort_CompareFloatKeyDescending(const void* a, const void* b);  // 0x82325260
int ParticleEmitter_CompareDistance(const void* a, const void* b); // 0x823297E8
// Draws the table's emitters furthest first and returns the particles drawn.
int32_t Game_shared_82248010(ParticleEmitterTable* table, GameWorld* world, int32_t viewport); // 0x82248010
int32_t ParticleEmitter_Render(ParticleEmitter* emitter, GameWorld* world, int32_t viewport); // 0x82325058
void Game_shared_helper_82324F58(ParticleEmitter* emitter, int32_t viewport); // 0x82324F58
void Game_shared_helper_82259630(int32_t additive, int32_t viewport);               // 0x82259630
int32_t ParticleEmitter_SortParticlesByDistance(ParticleEmitter* emitter, int32_t viewport); // 0x82329820
void ParticleEmitter_RenderSprites(ParticleEmitter* emitter, bool dual, int32_t viewport);  // 0x82327EB0
void ParticleEmitter_RenderDualTextureSprites(ParticleEmitter* emitter, bool dual,
                                              int32_t viewport);                           // 0x82328438
void Game_shared_helper_823295C0(const ParticleEmitter* emitter, D3DDevice* device, const Matrix44* view); // 0x823295C0
void Game_shared_helper_823535D0(const Vec4* normal, const Particle* particle, const Vec4* in, Vec4* out,
                                 float wrap); // 0x823535D0
void Game_shared_822DDE98(ParticleSpriteVertex** cursor, const Vec4* position, float width, float height, float angle,
                          uint32_t color, float spatial, int32_t viewport); // 0x822DDE98
void Game_shared_822DEC78(ParticleSpriteVertex** cursor, const Vec4* position, float width, float height,
                          const float* angles, uint32_t color, int32_t viewport); // 0x822DEC78
void Game_shared_helper_82328C48(Particle* particle);                                          // 0x82328C48
void Game_shared_helper_82328D78(Particle* particle, GameWorld* world, int32_t viewport); // 0x82328D78
void Game_shared_helper_822DF4C0(const Vec4* position, const float* scale, const float* angles, uint32_t color,
                                 uint32_t color2); // 0x822DF4C0
void Game_shared_helper_822DF3A8(uint32_t color, uint32_t color2, Matrix44 matrix); // 0x822DF3A8
void Game_shared_helper_822DFB58(const Matrix44* matrix);                        // 0x822DFB58
