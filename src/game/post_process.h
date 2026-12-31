#pragma once

#include <cstdint>

#include "game/display.h"

struct D3DSurface;
struct D3DTexture;

// The post-process textures and surfaces PostProcess_CreateBuffers sets up, for each size the picture gets.
extern D3DTexture g_screenTexture;         // screen size, at the start of g_screenBuffer
extern D3DTexture g_depthTexture;          // screen size, format 0x1A220197, at the start of g_depthBuffer
extern D3DTexture g_depthAsColourTexture;  // screen size, at the start of g_depthBuffer
extern D3DTexture g_viewportDepthTexture;  // a copy of g_depthTexture
extern D3DTexture g_viewportDepthAsColour; // a copy of g_depthAsColourTexture
extern D3DTexture g_fullScreenCopy;        // screen size, at the start of g_screenBuffer
extern D3DTexture g_halfWidthCopy;         // half as wide, at the end of g_screenBuffer
extern D3DTexture g_topHalfCopy;           // the upper 352 of 720 lines, at the end of g_screenBuffer
extern D3DTexture g_bottomHalfCopy;        // the lower 368 of 720 lines, at the end of g_screenBuffer
extern D3DSurface* g_postColourTarget;
extern D3DSurface* g_postDepthTarget;
extern D3DTexture g_downscaledTextures[5];   // 1/2 to 1/32 of the screen, packed into g_largeBuffer
extern D3DSurface* g_downscaledTargets[5]; // one surface per g_downscaledTextures texture
extern D3DSurface* g_savedRenderTarget;    // the render target Render_SaveTargetsAndClear kept
extern D3DSurface* g_savedDepthTarget;     // the depth target it kept
extern D3DRect g_clearedRect;              // the rectangle it cleared
extern D3DTexture g_photoTexture;          // always 1280x720, format 0x28280086, at the start of g_photoTextureBuffer
extern D3DTexture g_chameleonDepthView;    // PostProcess_GetViewportDepth's memory seen as format 0x18280186, set by ChameleonEffect_Init
extern D3DTexture g_depthColourView;       // g_depthTexture's memory seen as A8R8G8B8, set by WorldQuadLists_Create
extern D3DTexture g_ghostBlocksDepthView;  // PostProcess_GetViewportDepth's memory seen as format 0x18280186, set by FxGhostBlocks_Init

// The physical buffers behind them, each a size then its memory, which stays where it is. The screen and depth buffers'
// sizes are what the picture takes of them.
extern uint32_t g_largeBufferSize;
extern uint8_t* g_largeBuffer;
extern uint32_t g_screenBufferSize;
extern uint8_t* g_screenBuffer;
extern uint32_t g_photoBufferSize;
extern uint8_t* g_photoTextureBuffer;
extern uint32_t g_depthBufferSize;
extern uint8_t* g_depthBuffer;
extern uint32_t g_viewportDepthSize[2];       // the screen width and height
extern uint32_t g_viewportDepthColourSize[2]; // the screen width and height
extern int32_t g_postBuffersMade;             // set once the buffers exist

D3DTexture* PostProcess_LargeBufferTexture(D3DTexture* header, uint32_t width, uint32_t height, uint32_t format,
                                           uint32_t offset, uint32_t* baseSize); // 0x821B7FC0
void PostProcess_CreateBuffers(); // 0x822E8660
// Makes a world's quadLists and points g_depthColourView at g_depthTexture's memory, at its size with a 4-byte pitch.
struct WorldQuadLists* WorldQuadLists_Create(); // 0x82301128
void Render_SaveTargetsAndClear(const D3DRect* rect);         // 0x822E8F38
void Render_ResolveAndRestoreTargets(D3DTexture* texture);    // 0x822E90C0
// The full screen copy for a full screen viewport, else the half width one, or the bottom or top half for split heights.
D3DTexture* PostProcess_GetViewportCopy(const D3DViewport* viewport); // 0x822E8AE8
// The same pick for the aspect viewport, with lower in place of the viewport's y.
D3DTexture* PostProcess_GetCurrentViewportCopy(int32_t lower); // 0x821FFF38
// g_viewportDepthTexture, made the size of the aspect viewport on the main thread.
D3DTexture* PostProcess_GetViewportDepth(); // 0x82208B50
// g_viewportDepthAsColour the same way, as A8R8G8B8 over the same memory.
D3DTexture* PostProcess_GetViewportDepthAsColour(); // 0x821C2E08
// Pixel constants 0 to 7: a texel step to each of the 8 neighbours, then constant 8 the weights of a 3x3 box.
void PostProcess_SetBox3x3Constants(D3DDevice* device, float stepX, float stepY); // 0x822E9CF0
// Pixel constants 0 to 7 the eight tap offsets along x or y, 8 to 10 the nine normal-curve weights.
void PostProcess_SetGaussianBlurConstants(D3DDevice* device, float sigma, int32_t vertical, float size,
                                          int32_t wide); // 0x822E9DF8
void Render_DrawScreenTriangle(D3DDevice* device, uint32_t width, uint32_t height); // 0x822EB5E0
void PostProcess_GaussianBlur(D3DDevice* device, int32_t level, int32_t width, int32_t height, D3DTexture* source,
                              D3DTexture* dest, D3DSurface* target, float gain, float sigma); // 0x822EB2A0
void PostProcess_DrawFullTargetQuad(D3DDevice* device);                                             // 0x822EB6A8
struct RenderFrameMessage;
// The bloom: the floats are the frame buffer's bloomSettings[0..4] and bloomTint.
void PostProcess_DrawBloom(const RenderFrameMessage* message, D3DTexture* texture, float extract, float gain,
                             float bloom, float sigma, float antiWhiting, float tint); // 0x822EAA00

// The large buffer lent to D3DX while D3DTexture_CreateFromImage works: one large virtual block, and with g_mayLendPhysical one
// large physical write-combined block, taken from the cursor.
extern void* g_lentVirtualBlock;     // the virtual block, or null
extern void* g_lentPhysicalBlock;    // the physical block, or null
extern uint8_t* g_largeBufferCursor; // the cursor in g_largeBuffer
extern bool g_mayLendPhysical;       // set, the physical block may be lent too; D3DTexture_CreateFromImage clears it
bool ReservedRegion_AllocLarge(void** out, uint32_t size, uint32_t alignment, bool physical,
                               uint32_t protect); // 0x822E9B58
bool ReservedRegion_Free(void* block);             // 0x822E9C38
// Loads an image of at most 1280x800 as a one-level texture of the size, format 0x28280086.
int32_t D3DTexture_CreateFromImage(const void* data, uint32_t size, uint32_t width, uint32_t height,
                      D3DTexture** out); // 0x822E9860
// Loads an image of at most 1280x800 into the texture, at the texture's size and format.
int32_t D3DTexture_LoadImage(const void* data, uint32_t size, D3DTexture* texture); // 0x822E9970
