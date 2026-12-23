#include <algorithm>
#include <cstring>
#include <mutex>
#include <vector>

#include "core/math.h"
#include "fontcache/font_cache_impl.h"
#include "game/display.h"
#include "game/font_renderer.h"
#include "game/global_shaders.h"
#include "libraries/d3d.h"
#include "render/d3dx_shader.h"
#include "xui/clip_constants.h"

using namespace fontcache;

namespace
{
constexpr uint32_t kFloat2 = 0x2C23A5;
constexpr uint32_t kFloat4 = 0x1A23A6;
constexpr uint8_t kUsagePosition = 0;
constexpr uint8_t kUsageTexcoord = 5;
constexpr uint32_t kQuads = 13;
constexpr uint32_t kFirstShadow = 1;       // GameFontChar::shadowFlags: below and right of the character
constexpr uint32_t kSecondShadow = 0x8000; // around it
constexpr char16_t kFirstEastAsian = 0x3000;

// The Xbox draws each layer's characters on their own; here a vertex has what the draws would set as constants.
struct FontVertex
{
    float x, y;
    float u, v;
    float layer[4]; // picks the texture's channel
    float colour[4];
    float shadowColour[4];
    float shadows[2]; // 1 for each kind it has
};

constexpr D3DVertexElement kFontElements[] = {
    {0, 0, kFloat2, 0, kUsagePosition, 0, 0},  {0, 8, kFloat2, 0, kUsageTexcoord, 0, 0},
    {0, 16, kFloat4, 0, kUsageTexcoord, 1, 0}, {0, 32, kFloat4, 0, kUsageTexcoord, 2, 0},
    {0, 48, kFloat4, 0, kUsageTexcoord, 3, 0}, {0, 64, kFloat2, 0, kUsageTexcoord, 4, 0},
    {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0},
};

struct FontShaders
{
    D3DVertexDeclaration* declaration;
    D3DVertexShader* vertex;
    D3DPixelShader* pixel;
};

// Made with the first text and kept for good.
const FontShaders& Shaders()
{
    static const FontShaders shaders{D3DDevice_CreateVertexDeclaration(kFontElements),
                                     render::MakeVertexShader("interface_vertex.Text"),
                                     render::MakePixelShader("interface_pixel.Text")};
    return shaders;
}

// What the draw changes and puts back.
struct SavedStates
{
    uint32_t blendEnable;    // 0x2E54
    uint32_t blendModes;     // 0x2E50
    uint32_t alphaTest;      // 0x293C
    float alphaReference;    // 0x2904
    uint32_t rasterMode;     // 0x2948
    uint32_t depthEnabled;   // 0x2E6C
    uint32_t stencilEnabled; // 0x2E70
    uint32_t sampler[6];
};

// 0x82BF2930
SavedStates SetStates(D3DDevice* device)
{
    SavedStates saved{device->blendEnable, device->blendModes, device->alphaTest, device->alphaReference,
                      device->rasterMode, device->depthEnabled, device->stencilEnabled, {}};
    std::memcpy(saved.sampler, device->fetchConstants[0], sizeof(saved.sampler));

    constexpr uint32_t kLinear = 1;
    Game_util_821D53E8(device, 1);
    D3DDevice_SetStateBit31(device, 1);
    D3DDevice_SetStateBits0(device, 6); // source alpha
    D3DDevice_SetStateBits8(device, 7); // one less it
    device->alphaTest = (device->alphaTest & ~7u) | 6u | 8u; // the alpha test, at or above
    device->alphaReference = 8.0f / 255.0f;
    device->rasterMode &= 0xFFFFF807u & ~7u;
    device->depthEnabled = 0;
    device->stencilEnabled = 0;
    device->depthStencil &= ~3u;
    D3DDevice_SetSamplerMinFilter(device, 0, kLinear);
    D3DDevice_SetSamplerMagFilter(device, 0, kLinear);
    uint32_t(&words)[6] = device->fetchConstants[0];
    words[0] = (words[0] & ~0xFC00u) | 0x1800u | 0xC000u; // the border's colour outside, in both directions
    words[5] &= ~3u;                                      // black
    return saved;
}

// 0x82BF2CC8
void RestoreStates(D3DDevice* device, const SavedStates& saved)
{
    D3DDevice_SetTexture(device, 0, nullptr, 0x80000000ull);
    D3DDevice_SetPixelShader(device, nullptr);
    device->blendEnable = saved.blendEnable;
    device->blendModes = saved.blendModes;
    device->alphaTest = saved.alphaTest;
    device->alphaReference = saved.alphaReference;
    device->rasterMode = saved.rasterMode;
    device->depthEnabled = saved.depthEnabled;
    device->stencilEnabled = saved.stencilEnabled;
    device->depthStencil &= ~3u;
    if (device->depthStencilSurface)
        device->depthStencil |= (saved.depthEnabled ? 2u : 0u) | (saved.stencilEnabled ? 1u : 0u);
    std::memcpy(device->fetchConstants[0], saved.sampler, sizeof(saved.sampler));
}

void ColourOf(uint32_t argb, float (&out)[4])
{
    out[0] = static_cast<float>((argb >> 16) & 0xFF) / 255.0f;
    out[1] = static_cast<float>((argb >> 8) & 0xFF) / 255.0f;
    out[2] = static_cast<float>(argb & 0xFF) / 255.0f;
    out[3] = static_cast<float>(argb >> 24) / 255.0f;
}

struct Quad
{
    float left, top, right, bottom;
    float u0, v0, u1, v1;
};

// Cuts the quad to the rect along with its texture coordinates. False when nothing's left.
bool ClipQuad(Quad* quad, const D3DRect& rect)
{
    const float left = static_cast<float>(rect.x1);
    const float top = static_cast<float>(rect.y1);
    const float right = static_cast<float>(rect.x2);
    const float bottom = static_cast<float>(rect.y2);
    if (quad->left > right || quad->right < left || quad->top > bottom || quad->bottom < top ||
        quad->right <= quad->left || quad->bottom <= quad->top)
        return false;
    const float uPerX = (quad->u1 - quad->u0) / (quad->right - quad->left);
    const float vPerY = (quad->v1 - quad->v0) / (quad->bottom - quad->top);
    if (quad->left < left)
    {
        quad->u0 += (left - quad->left) * uPerX;
        quad->left = left;
    }
    if (quad->right > right)
    {
        quad->u1 -= (quad->right - right) * uPerX;
        quad->right = right;
    }
    if (quad->top < top)
    {
        quad->v0 += (top - quad->top) * vPerY;
        quad->top = top;
    }
    if (quad->bottom > bottom)
    {
        quad->v1 -= (quad->bottom - bottom) * vPerY;
        quad->bottom = bottom;
    }
    return true;
}

void SetConstants(D3DDevice* device, const GlyphCache& cache, const Matrix44& matrix, float darkening, const float* filterWeights)
{
    // The Xbox takes the display mode's size, which is the viewport's when XUI draws.
    const float vertex[6][4] = {
        {2.0f / device->viewport[2], 2.0f / device->viewport[3], 0.0f, 0.0f},
        {matrix.r[0].x, matrix.r[0].y, matrix.r[0].z, matrix.r[0].w},
        {matrix.r[1].x, matrix.r[1].y, matrix.r[1].z, matrix.r[1].w},
        {matrix.r[2].x, matrix.r[2].y, matrix.r[2].z, matrix.r[2].w},
        {matrix.r[3].x, matrix.r[3].y, matrix.r[3].z, matrix.r[3].w},
        {1.0f / static_cast<float>(cache.width), 1.0f / static_cast<float>(cache.height), 0.0f, 0.0f},
    };
    D3DDevice_SetVertexShaderConstantF(device, 0, vertex[0], 6, 0);
    xui::SetClipConstants(device);

    const float texel = 2.0f * (0.5f / static_cast<float>(cache.width) - 0.00001f);
    const float pixel[4][4] = {
        {texel, darkening, 0.0f, 0.0f},
        {filterWeights[0], filterWeights[1], filterWeights[2], 0.0f},
        {filterWeights[3], filterWeights[4], filterWeights[5], 0.0f},
        {filterWeights[6], filterWeights[7], filterWeights[8], 0.0f},
    };
    D3DDevice_SetPixelShaderConstantF(device, 0, pixel[0], 4, 0);
}
} // namespace

// 0x82BF2EA8
int32_t GameFontRenderer_util_82BF2EA8(D3DDevice* device, void* cache, const FontCacheFont* font, float darkening,
                                       const float* filterWeights, float scaleX, float scaleY, float scaleX2, float scaleY2,
                                       const GameFontChar* characters, uint32_t count, const Matrix44* matrix,
                                       const D3DRect* rect, const uint32_t* colours, const uint32_t* shadowColours,
                                       uint32_t colourCount)
{
    if (!cache)
        return 1;
    if (!count)
        return 0;
    if (!device)
        return 1;

    const std::scoped_lock lock(Lock());
    auto& glyphs = *static_cast<GlyphCache*>(cache);
    const auto glyphOf = [&](char16_t character) {
        return Find(glyphs, FontCacheKey{character, GameFontRenderer_util_82BEB100(font, character)});
    };
    for (uint32_t i = 0; i < count; ++i)
    {
        const CachedGlyph* const glyph = glyphOf(characters[i].character);
        if (!glyph || glyph->state != kReady)
            return 1;
    }

    std::vector<FontVertex> vertices;
    vertices.reserve(size_t{count} * 4);
    for (uint32_t i = 0; i < count; ++i)
    {
        const GameFontChar& c = characters[i];
        const CachedGlyph& glyph = *glyphOf(c.character);
        const bool eastAsian = c.character >= kFirstEastAsian;
        const FontCacheKey key{c.character, GameFontRenderer_util_82BEB100(font, c.character)};
        const float size = static_cast<float>(GameFontRenderer_shared(&key));
        const float width = static_cast<float>(glyph.b + 1);
        const float scale = eastAsian ? font->eastAsianScale : font->scale;
        const float down = scale * (eastAsian ? scaleY2 : scaleY);
        const float lower = eastAsian ? static_cast<float>(font->eastAsianOffset) * down : 0.0f;
        Quad quad;
        quad.left = c.x;
        quad.top = c.y + lower;
        quad.right = c.x + width * scale * (eastAsian ? scaleX2 : scaleX);
        quad.bottom = quad.top + size * down;
        quad.u0 = static_cast<float>(glyph.x);
        quad.v0 = static_cast<float>(glyph.y);
        quad.u1 = quad.u0 + width;
        quad.v1 = quad.v0 + size;
        if (!ClipQuad(&quad, *rect))
            continue;

        FontVertex vertex{};
        constexpr uint32_t kChannels[kLayers] = {2, 1, 0, 3}; // the texel's bits from the lowest on
        vertex.layer[kChannels[glyph.layer]] = 1.0f;
        ColourOf(c.colour, vertex.colour);
        const uint32_t* const colour = std::find(colours, colours + colourCount, c.colour);
        ColourOf(shadowColours[colour != colours + colourCount ? colour - colours : 0], vertex.shadowColour);
        vertex.shadows[0] = c.shadowFlags & kFirstShadow ? 1.0f : 0.0f;
        vertex.shadows[1] = c.shadowFlags & kSecondShadow ? 1.0f : 0.0f;
        const float corners[4][4] = {{quad.left, quad.top, quad.u0, quad.v0},
                                     {quad.right, quad.top, quad.u1, quad.v0},
                                     {quad.right, quad.bottom, quad.u1, quad.v1},
                                     {quad.left, quad.bottom, quad.u0, quad.v1}};
        for (const float(&corner)[4] : corners)
        {
            vertex.x = corner[0];
            vertex.y = corner[1];
            vertex.u = corner[2];
            vertex.v = corner[3];
            vertices.push_back(vertex);
        }
    }
    if (vertices.empty())
        return 0;

    const FontShaders& shaders = Shaders();
    const SavedStates saved = SetStates(device);
    device->vertexDeclaration = shaders.declaration;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, shaders.vertex);
    D3DDevice_SetPixelShader(device, shaders.pixel);
    D3DDevice_SetTexture(device, 0, glyphs.texture, 0x80000000ull);
    SetConstants(device, glyphs, *matrix, darkening, filterWeights);
    D3DDevice_DrawVerticesUP(device, kQuads, static_cast<uint32_t>(vertices.size()), vertices.data(),
                             sizeof(FontVertex));
    RestoreStates(device, saved);
    return 0;
}
