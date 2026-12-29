#include "game/billboards.h"

#include <cmath>

#include "core/sort.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/engine.h"
#include "game/global_shaders.h"
#include "game/hud_draw.h"
#include "game/level_shapes.h"
#include "game/render_frame.h"
#include "libraries/d3d.h"

Billboard g_billboards[256];        // 0x82DEB860
Billboard* g_sortedBillboards[256]; // 0x82DEF860

namespace
{
constexpr uint32_t kQuadList = 13;
constexpr uint64_t kSampler0 = 1ull << 31;
constexpr uint64_t kSampler1 = 1ull << 30;

// Sets the 3-bit fields at bits 10 and 13 of the sampler's fetch word 0, dirtying the sampler after each.
void SetFetchBits10And13(D3DDevice* device, uint32_t sampler, uint32_t first, uint32_t second)
{
    const uint64_t dirty = (1ull << 63) >> (sampler + 32);
    uint32_t& fetch = device->fetchConstants[sampler][0];
    fetch = (fetch & ~0x1C00u) | ((first & 7) << 10);
    device->dirtyFetchConstants |= dirty;
    fetch = (fetch & ~0xE000u) | ((second & 7) << 13);
    device->dirtyFetchConstants |= dirty;
}

// Sets bits 23-24 of the sampler's fetch word 3 to 1.
void SetFetchWord3Bit23(D3DDevice* device, uint32_t sampler)
{
    device->fetchConstants[sampler][3] = (device->fetchConstants[sampler][3] & ~0x01800000u) | 0x00800000u;
    device->dirtyFetchConstants |= (1ull << 63) >> (sampler + 32);
}

// XMLoadColor's (r, g, b, a) of the word as ARGB, turned one lane right: its bytes from the top, over 255.
Vec4 LoadColorTurned(uint32_t color)
{
    return {static_cast<float>(color >> 24) / 255.0f, static_cast<float>((color >> 16) & 0xFF) / 255.0f,
            static_cast<float>((color >> 8) & 0xFF) / 255.0f, static_cast<float>(color & 0xFF) / 255.0f};
}
} // namespace

// 0x822DE350
int Game_RenderFrame_callback(const void* a, const void* b)
{
    const Billboard* const first = *static_cast<Billboard* const*>(a);
    const Billboard* const second = *static_cast<Billboard* const*>(b);
    return first->distanceSquared < second->distanceSquared ? 1 : -1;
}

// 0x822DDBC0
void Game_RenderFrame_helper_822DDBC0(const Matrix44* view, const Vec4* position, float angle)
{
    float s;
    float c;
    Math_SinCos(angle, &s, &c);
    const Matrix44& m = *view;
    const Vec4& p = *position;
    const float constants[4][4] = {
        {c, -s, 0.0f, m.r[0].x * p.x + (m.r[1].x * p.y + m.r[2].x * p.z) + m.r[3].x},
        {s, c, 0.0f, m.r[2].y * p.z + (m.r[0].y * p.x + m.r[1].y * p.y) + m.r[3].y},
        {0.0f, 0.0f, 1.0f, m.r[2].z * p.z + (m.r[0].z * p.x + m.r[1].z * p.y) + m.r[3].z},
        {0.0f, 0.0f, 0.0f, 1.0f},
    };
    D3DDevice_SetVertexShaderConstantF(g_device, 0, &constants[0][0], 4, 1ull << 63);
}

// 0x822DDCE8
void Game_RenderFrame_helper_822DDCE8(const TextureRecord* texture, uint32_t frame, uint32_t color, float* u, float* v)
{
    Game_util_82266CC0(texture, 0, frame);
    const Vec4 constant = LoadColorTurned(color);
    *u = 1.0f;
    *v = 1.0f;
    D3DDevice* const device = g_device;
    device->pixelConstant0[0] = constant.x;
    device->pixelConstant0[1] = constant.y;
    device->pixelConstant0[2] = constant.z;
    device->pixelConstant0[3] = constant.w;
    device->dirtyPixelConstants |= 1ull << 63;
}

// 0x822DDDB8
void Render_DrawCenteredQuad(float u, float v, const float* size)
{
    struct Vertex
    {
        float x, y, z, u, v;
    };
    const float x = size[0];
    const float y = size[1];
    D3DDevice* const device = g_device;
    if (auto* const vertices = static_cast<Vertex*>(D3DDevice_BeginVertices(device, kQuadList, 4, sizeof(Vertex))))
    {
        vertices[0] = Vertex{-x, -y, 0.0f, 0.0f, v};
        vertices[1] = Vertex{x, -y, 0.0f, u, v};
        vertices[2] = Vertex{x, y, 0.0f, u, 0.0f};
        vertices[3] = Vertex{-x, y, 0.0f, 0.0f, 0.0f};
        device->commandPosition = device->verticesEnd;
    }
}

// 0x822598E0
void Game_RenderFrame_helper_822598E0(const TextureRecord* texture, const Vec4* position, const float* size,
                                      float angle, uint32_t color, int32_t frame, int32_t viewport)
{
    const ViewportView& slot = g_viewportViews[viewport];
    Game_RenderFrame_helper_822DDBC0(slot.isActive ? &slot.view : &g_viewMatrix, position, angle);
    float u;
    float v;
    Game_RenderFrame_helper_822DDCE8(texture, static_cast<uint32_t>(frame), color, &u, &v);
    Render_DrawCenteredQuad(u, v, size);
}

// 0x82248370
void Game_shared_82248370(int32_t additive, int32_t useParticleShader, int32_t useSpatialTexture, int32_t viewport)
{
    Game_util_82248170(1, g_device);
    D3DDevice* device = g_device;
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    D3DDevice_SetStateBit31(g_device, 1);
    device = g_device;
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    D3DDevice_SetStateBits5(g_device, 0);
    D3DDevice_SetStateBits0(g_device, 6);
    D3DDevice_SetStateBits8(g_device, 7);
    device = g_device;
    device->alphaReference = 0.0039215689f; // flt_82109874, 1 / 255
    device->dirtyStates |= 0x8000000;
    SetFetchBits10And13(g_device, 0, 2, 2);
    D3DDevice_SetSamplerMinFilter(g_device, 0, 1);
    D3DDevice_SetSamplerMagFilter(g_device, 0, 1);
    SetFetchWord3Bit23(g_device, 0);
    if (additive)
        D3DDevice_SetStateBits8(g_device, 1);

    if (useParticleShader)
    {
        device = g_device;
        device->vertexDeclaration = g_halfPackedPositionColourDecl;
        device->dirtyStates |= 0x80000;
        if (useSpatialTexture)
        {
            D3DDevice_SetVertexShader(g_device, g_sprite3dSpatialVertexShader);
            D3DDevice_SetPixelShader(g_device, g_sprite3dSpatialPixelShader);
            SetFetchBits10And13(g_device, 1, 6, 6);
            device = g_device;
            device->fetchConstants[1][5] = (device->fetchConstants[1][5] & ~3u) | 1;
            device->dirtyFetchConstants |= kSampler1;
            D3DDevice_SetSamplerMinFilter(g_device, 1, 1);
            D3DDevice_SetSamplerMagFilter(g_device, 1, 1);
            SetFetchWord3Bit23(g_device, 1);
        }
        else
        {
            D3DDevice_SetVertexShader(g_device, g_particle3dVertexShader);
            D3DDevice_SetPixelShader(g_device, g_sprite3dPixelShader);
        }
    }
    else
    {
        D3DDevice_SetVertexShader(g_device, g_texture25dVertexShader);
        device = g_device;
        device->vertexDeclaration = g_positionTextureDecl;
        device->dirtyStates |= 0x80000;
        D3DDevice_SetPixelShader(g_device, g_textureConstantPixelShader);
    }

    const ViewportView& slot = g_viewportViews[viewport];
    const Matrix44 constants = Matrix44_Transpose(slot.isActive ? slot.projection : g_projectionMatrix);
    D3DDevice_SetVertexShaderConstantF(g_device, 4, &constants.r[0].x, 4, 1ull << 62);
}

// 0x821D66F8. Trap: without g_currentCamera the Xbox measures from an uninitialised vector register; zero here. An
// entry with raisesByHeight keeps the height it was raised by, so a second viewport raises it again.
void Game_RenderFrame_helper_821D66F8(int32_t viewport)
{
    if (g_billboardCount <= 0)
        return;

    const Vec4 eye = g_currentCamera ? g_currentCamera->position : Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    for (int32_t i = 0; i < g_billboardCount; ++i)
    {
        Billboard& entry = g_billboards[i];
        const float dx = eye.x - entry.position.x;
        const float dy = eye.y - entry.position.y;
        const float dz = eye.z - entry.position.z;
        entry.distanceSquared = dx * dx + dy * dy + dz * dz;
        g_sortedBillboards[i] = &entry;
    }
    Sort_Elements(g_sortedBillboards, static_cast<size_t>(g_billboardCount), sizeof(g_sortedBillboards[0]), Game_RenderFrame_callback);
    Game_shared_82248370(0, 0, 0, viewport);
    Game_util_82248170(2, g_device);

    for (int32_t i = 0; i < g_billboardCount; ++i)
    {
        Billboard* const entry = g_sortedBillboards[i];
        if (entry->viewport != viewport && entry->viewport != -1)
            continue;
        if (entry->isAdditive)
            D3DDevice_SetStateBits8(g_device, 1);

        float grown[2];
        const float* size = entry->halfSize;
        if (entry->growDistance != 0.0f)
        {
            const Vec4& camera = g_viewportCameras[viewport]->position;
            const float dx = entry->position.x - camera.x;
            const float dy = entry->position.y - camera.y;
            const float dz = entry->position.z - camera.z;
            const float ratio = std::sqrt(dx * dx + dy * dy + dz * dz) / entry->growDistance;
            const float scale = ratio - 1.0f >= 0.0f ? ratio : 1.0f;
            grown[0] = entry->halfSize[0] * scale;
            grown[1] = entry->halfSize[1] * scale;
            if (entry->raisesByHeight)
                entry->position.y += grown[1];
            size = grown;
        }
        Game_RenderFrame_helper_822598E0(entry->texture, &entry->position, size, entry->angle, entry->colour, entry->frame,
                                         viewport);
        if (entry->isAdditive)
            D3DDevice_SetStateBits8(g_device, 7);
    }
    D3DDevice_SetStateBits8(g_device, 7);
    Game_util_82248170(1, g_device);
}
