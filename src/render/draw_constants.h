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

struct PixelDrawConstants
{
    uint32_t boolConstants[8];
    uint32_t stacks[kShaderTextures];
    float alphaReference;
    uint32_t alphaTest; // a D3DCMPFUNC
    uint32_t shadowSoftness; // a ShadowSoftness
    uint32_t smoothsCutOuts;
};
static_assert(sizeof(PixelDrawConstants) % 16 == 0);
} // namespace render
