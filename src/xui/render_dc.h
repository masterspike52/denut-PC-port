#pragma once

#include <atomic>
#include <cstdint>

#include "core/math.h"
#include "game/app.h"
#include "game/display.h"
#include "libraries/d3d.h"
#include "libraries/xui.h"

// What render.h's functions share. Offsets in comments are the Xbox's.
namespace xui
{
constexpr int32_t kErrorNotReady = static_cast<int32_t>(0x80300030u);

struct Renderer // 0x82DAADE0's object
{
    std::atomic<int32_t> references = 1;
    D3DDevice* device = nullptr;
    XuiTextureLoader loader = nullptr; // 0x0C
    D3DPresentParameters parameters = {};
};

constexpr int32_t kNoVertexShader = 0;
constexpr int32_t kFillVertexShader = 1;     // the texture coordinates are the position through the brush's matrix
constexpr int32_t kTexturedVertexShader = 2; // XuiTexturedVertex
constexpr int32_t kNoPixelShader = -1;
constexpr int32_t kSolidPixelShader = 0;
constexpr int32_t kTexturePixelShader = 1;
constexpr int32_t kRadialPixelShader = 2;

struct DeviceContext // 0x1D0 bytes, vtable 0x82068400
{
    Matrix44 world;
    Matrix44 view;                          // 0x48
    std::atomic<int32_t> references = 1;    // 0x04
    uint32_t samplerFlags = 0;              // 0x88
    int32_t vertexShader = kNoVertexShader; // 0x8C
    int32_t pixelShader = kNoPixelShader;   // 0x90
    void* font = nullptr;                   // 0x98
    int32_t begun = 0;                      // 0x9C
    uint32_t clearColour = 0;               // 0xA0, vf17's second argument
    uint32_t colour = 0xFFFFFFFF;           // 0xA4
    uint32_t shadowColour = 0x80000000;     // 0xA8
    int32_t blendMode = 1;                  // 0xAC
    uint32_t writeFlags = 0;                // 0xB0
    uint32_t clipMask = 0;                  // 0x18C
    float clipPlanes[4][4] = {};            // 0x190
    Matrix44 canvasView{};                  // the port's: XuiRender_SetCanvas's, for canvasWidth and canvasLeft
    float canvasWidth = 0.0f;               // in pixels, 0 for no canvas in the middle of a wider picture
    float canvasLeft = 0.0f;
    Renderer* renderer = nullptr;           // 0x148
    D3DDevice* device = nullptr;            // 0x14C
};

DeviceContext* SharedContext(); // 0x82DAADE8, the first one made, which brushes and fonts use, or null
// The dc of an XuiRenderData, or null.
inline DeviceContext* ContextOf(void* dc)
{
    return static_cast<DeviceContext*>(dc);
}

void SetVertexShader(DeviceContext& dc, int32_t mode);  // vf5
void SetPixelShader(DeviceContext& dc, int32_t index);  // vf6
void UpdateProjection(DeviceContext& dc);               // vf7, for the viewport there is now
void SetSamplerFlags(DeviceContext& dc, uint32_t flags); // vf12
void SetTexture(DeviceContext& dc, D3DTexture* texture); // vf15
// vf26. The old target, which is given with a reference, can be left out.
void SetRenderTarget(DeviceContext& dc, D3DSurface* surface, D3DSurface** old);
Matrix44 WorldViewProjection(const DeviceContext& dc);  // of vf43
// vf49. The game's loader makes the texture, and info gets its size; the texture comes with a reference.
int32_t LoadTexture(DeviceContext& dc, const char16_t* name, XuiTextureInfo* info, XuiD3DTexture** texture);
// vf52 and vf53. The stride tells which: positions alone, or XuiTexturedVertex.
int32_t Draw(DeviceContext& dc, uint32_t type, uint32_t primitives, const void* vertices, uint32_t stride);

// A texture object with its first reference, or null when there's no memory.
XuiD3DTexture* WrapTexture(D3DTexture* texture);
void ColourOf(uint32_t argb, float (&out)[4]); // red, green, blue and alpha from 0 to 1
} // namespace xui
