#pragma once

#include <cstdint>

// What each draw tells the shaders besides the game's constants: b1 of src/render/shaders/vertex.hlsli and pixel.hlsli.
namespace render
{
constexpr uint32_t kShaderTextures = 32;
constexpr uint32_t kShaderElements = 16;

struct VertexDrawConstants
{
    uint32_t boolConstants[8];
    uint32_t stacks[kShaderTextures]; // the StackBits of those that are stacks of pictures
    float positionScale[2];
    float positionOffset[2];
    float depthScale;
    float depthOffset;
    float unused[2];
    float clipPlane[4]; // zeros for none
    int32_t baseVertex;
    float pixelScale[2]; // 2 / the viewport's size
    float greatestPointSize;
    uint32_t vertexElements[kShaderElements][4]; // the first vertex's offset, and the stride
    float motion[4][4]; // DrawState's; kept models have it in their place instead
};
static_assert(sizeof(VertexDrawConstants) == 544);

// How the RTX options' overhaul adds light up; shaders/natural_light.hlsli says what each of these is.
struct NaturalLight
{
    float sun[3];
    float lamps;
    float exposure;
    float whiter;
    float most;
    float rest;
    float bumps;
    float gleam;
    float relief;
    float contrast;
};

struct PixelDrawConstants
{
    uint32_t boolConstants[8];
    uint32_t stacks[kShaderTextures];
    float alphaReference;
    uint32_t alphaTest; // a D3DCMPFUNC
    uint32_t shadowSoftness; // a ShadowSoftness
    uint32_t smoothsCutOuts;
    uint32_t rayLight[4]; // the RayEffects in RayPasses' picture or 0, the scene's pixels per texel, a third's width, its height
    NaturalLight natural;
    float glowing; // how much brighter at most what shines gets, or 0. Above 0 only the opacity's share shines, below all
    float unused[3];
};
static_assert(sizeof(PixelDrawConstants) % 16 == 0);
} // namespace render
