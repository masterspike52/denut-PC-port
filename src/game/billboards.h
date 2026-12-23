#pragma once

#include <cstdint>

#include "core/math.h"

struct TextureRecord;

// A queued camera-facing sprite, 64 bytes on the Xbox; entityStrategyNPC_Slot5_helper_8226E628 fills them.
struct Billboard // 0x82DEB860
{
    Vec4 position;                // 0x00, the position
    const TextureRecord* texture; // 0x10
    float halfSize[2];            // 0x14, the half size
    float angle;                  // 0x1C, the angle about the view axis
    uint32_t colour;              // 0x20, the colour
    int16_t frame;                // 0x24, the frame
    int16_t viewport;             // 0x26, the viewport, or -1 for both
    float distanceSquared;        // 0x28, the squared distance from the camera, the sort key
    int32_t isAdditive;           // 0x2C, set: drawn with state bits 8 at 1
    float growDistance;           // 0x30, past this distance the size grows with it; 0 keeps it
    int32_t raisesByHeight;       // 0x34, set: the grown height is added to the position's y
    uint8_t unk38[8];
};

extern Billboard g_billboards[256];        // g_billboardCount of them are in use
extern Billboard* g_sortedBillboards[256]; // the entries in use, farthest first once sorted

// Farther entries sort first.
int Game_RenderFrame_callback(const void* a, const void* b); // 0x822DE350
// Vertex constants 0 to 3: a turn by angle about z, placed at the position through view.
void Game_RenderFrame_helper_822DDBC0(const Matrix44* view, const Vec4* position, float angle); // 0x822DDBC0
// Binds the texture's frame to sampler 0 and puts the colour in pixel constant 0; u and v are both 1.
void Game_RenderFrame_helper_822DDCE8(const TextureRecord* texture, uint32_t frame, uint32_t color, float* u,
                                      float* v); // 0x822DDCE8
// Four vertices of a quad list, size either way of the origin, with UVs from 0 to (u, v).
void Render_DrawCenteredQuad(float u, float v, const float* size); // 0x822DDDB8
void Game_RenderFrame_helper_822598E0(const TextureRecord* texture, const Vec4* position, const float* size,
                                      float angle, uint32_t color, int32_t frame, int32_t viewport); // 0x822598E0
// Sprite drawing states and shaders, then vertex constants 4 to 7 from the viewport's projection.
void Game_shared_82248370(int32_t additive, int32_t useParticleShader, int32_t useSpatialTexture, int32_t viewport); // 0x82248370
// Sorts the queued sprites back to front and draws those for the viewport.
void Game_RenderFrame_helper_821D66F8(int32_t viewport); // 0x821D66F8
