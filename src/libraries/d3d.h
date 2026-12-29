#pragma once

#include <cstddef>
#include <cstdint>

#include "assets/d3d_buffer.h"
#include "assets/d3d_texture.h"
#include "core/math.h"
#include "game/display.h"
#include "render/ray_effects.h"
#include "render/ray_instance.h"

// Direct3D, D3DX and XGraphics as the Xbox has them: what the game calls of them, not decompiled code.

class D3DXBuffer;
struct D3DDevice;
struct D3DPixelShader;
struct D3DSurface;
struct D3DVertexDeclaration;
struct D3DVertexShader;
struct D3DXVector2;
struct ModelAsset_10_54;
struct RenderCommandBuffer;

// The device. Its fields are its register shadows, with Xbox offsets.
struct D3DDevice
{
    uint64_t dirtyVertexConstants; // 0x00, dirty flags; bit 61 covers vertexConstant8
    uint64_t dirtyPixelConstants;  // 0x08, dirty flags
    uint64_t dirtyStates;          // 0x10, dirty flags
    uint64_t dirtyFetchConstants;  // 0x18, dirty flags, one bit per fetch constant from bit 31 down
    uint64_t dirtyMiscStates;      // 0x20, dirty flags
    uint8_t unk28[8];
    uintptr_t commandPosition;    // 0x30, set from verticesEnd after BeginVertices
    uint8_t unk38[0x448];
    uint32_t fetchConstants[32][6]; // 0x480, the fetch constants
    float vertexConstant0[4];        // 0x780, vertex constant 0; dirtyVertexConstants bit 63 covers constants 0 to 3
    float vertexConstants1To3[3][4]; // 0x790, vertex shader constants 1 to 3
    float vertexConstant4[4];        // 0x7C0, vertex constant 4; dirtyVertexConstants bit 62 covers constants 4 to 7
    float vertexConstant5[4];        // 0x7D0, vertex shader constant 5
    float vertexConstant6[4];        // 0x7E0, vertex shader constant 6
    float vertexConstant7[4];        // 0x7F0, vertex shader constant 7
    float vertexConstant8[4];   // 0x800, a shader constant Game_util_callback_helper_822E9190 writes
    float unk810[15][4];
    float vertexConstant24[4]; // 0x900, vertex shader constant 24; dirtyVertexConstants bit 57 covers 24 to 27
    float vertexConstant25[4]; // 0x910, vertex shader constant 25
    float unk920[3][4];
    float vertexConstants29To31[3][4]; // 0x950, vertex shader constants 29 to 31; dirtyVertexConstants bit 56
    float vertexConstant32[4];         // 0x980, vertex shader constant 32; dirtyVertexConstants bit 55
    float vertexConstant33[4];         // 0x990, vertex shader constant 33
    float unk9A0[4];
    float vertexConstant35[4];    // 0x9B0, vertex shader constant 35
    float unk9C0[82][4];
    float vertexConstant118[4]; // 0xEE0, vertex shader constant 118; dirtyVertexConstants bit 34 covers 116 to 119
    float vertexConstant119[4]; // 0xEF0, vertex shader constant 119
    float unkF00[8][4];
    uint32_t vertexConstants128To131[4][4]; // 0xF80, as memory export streams; dirtyVertexConstants bit 31
    float unkFC0[60][4];
    uint32_t vertexConstants192To193[2][4]; // 0x1380, as memory export streams; dirtyVertexConstants bit 15
    uint32_t vertexConstant194[4]; // 0x13A0, as a memory export stream; dirtyVertexConstants bit 15
    float unk13B0[4];
    uint32_t vertexConstant196[4]; // 0x13C0, as a memory export stream; dirtyVertexConstants bit 14
    float vertexConstant197[4];    // 0x13D0, vertex shader constant 197; dirtyVertexConstants bit 14
    float unk13E0[5][4];
    uint32_t vertexConstants203To204[8]; // 0x1430, as memory export streams; dirtyVertexConstants bits 13 and 12
    float unk1450[49][4];
    uint32_t vertexConstants254To255[2][4]; // 0x1760, as memory export streams; dirtyVertexConstants bit 0
    float pixelConstant0[4];  // 0x1780, pixel constant 0; Game_util_82257990 writes (0, 0, 0, g_transitionFade) here
    float pixelConstant1[4];  // 0x1790, pixel shader constant 1; dirtyPixelConstants bit 63 covers constants 0 to 3
    float pixelConstant2[4];  // 0x17A0, pixel shader constant 2
    float pixelConstant3[4];  // 0x17B0, pixel shader constant 3
    float pixelConstant4[4];  // 0x17C0, pixel shader constant 4
    float pixelConstant5[4];  // 0x17D0, pixel shader constant 5; dirtyPixelConstants bit 62 covers constants 4 to 7
    float pixelConstant6[4];  // 0x17E0, pixel shader constant 6
    float pixelConstant7[4];  // 0x17F0, pixel shader constant 7
    float pixelConstant8[4];  // 0x1800, pixel shader constant 8; dirtyPixelConstants bit 61 covers 8 to 11
    float pixelConstant9[4];  // 0x1810, pixel shader constant 9
    float pixelConstant10[4]; // 0x1820, pixel shader constant 10
    float pixelConstant11[4]; // 0x1830, pixel shader constant 11
    float unk1840[17][4];
    float pixelConstants29To31[3][4]; // 0x1950, pixel shader constants 29 to 31; dirtyPixelConstants bit 56
    float pixelConstant32[4];         // 0x1980, pixel shader constant 32; dirtyPixelConstants bit 55
    float unk1990[13][4];
    float pixelConstants46To47[2][4]; // 0x1A60, pixel shader constants 46 and 47; dirtyPixelConstants bit 52
    float pixelConstant48[4];         // 0x1A80, pixel shader constant 48; dirtyPixelConstants bit 51 covers 48 to 51
    float unk1A90[2][4];
    float pixelConstant51[4]; // 0x1AB0, pixel shader constant 51
    float pixelConstant52[4]; // 0x1AC0, pixel shader constant 52; dirtyPixelConstants bit 50
    float unk1AD0[17][4];
    float pixelConstant70[4]; // 0x1BE0, pixel shader constant 70; dirtyPixelConstants bit 46 covers 68 to 71
    float pixelConstant71[4]; // 0x1BF0, pixel shader constant 71
    float unk1C00[2][4];
    float pixelConstant74[4];    // 0x1C20, pixel shader constant 74; dirtyPixelConstants bit 45
    float unk1C30[6][4];
    float pixelConstants81To82[2][4]; // 0x1C90, pixel shader constants 81 and 82; dirtyPixelConstants bit 43
    float unk1CB0[109][4];
    float pixelConstant192[4]; // 0x2380, pixel shader constant 192; dirtyPixelConstants bit 15 covers 192 to 195
    float pixelConstant193[4]; // 0x2390, pixel shader constant 193
    float pixelConstant194[4]; // 0x23A0, pixel shader constant 194
    float pixelConstant195[4]; // 0x23B0, pixel shader constant 195
    float pixelConstant196[4]; // 0x23C0, pixel shader constant 196; dirtyPixelConstants bit 14 covers 196 to 199
    float pixelConstant197[4]; // 0x23D0, pixel shader constant 197
    float unk23E0[4];
    float pixelConstant199[4]; // 0x23F0, pixel shader constant 199
    float pixelConstant200[4]; // 0x2400, pixel shader constant 200; dirtyPixelConstants bit 13 covers 200 to 203
    float pixelConstant201[4]; // 0x2410, pixel shader constant 201
    float unk2420[4][4];
    float pixelConstant206[4];    // 0x2460, pixel shader constant 206; dirtyPixelConstants bit 12 covers 204 to 207
    float unk2470[17][4];
    float pixelConstant224[4]; // 0x2580, pixel shader constant 224; dirtyPixelConstants bit 7 covers 224 to 227
    float pixelConstant225[4]; // 0x2590, pixel shader constant 225
    float pixelConstant226[4]; // 0x25A0, pixel shader constant 226
    float pixelConstant227[4]; // 0x25B0, pixel shader constant 227
    float pixelConstant228[4]; // 0x25C0, pixel shader constant 228; dirtyPixelConstants bit 6 covers 228 to 231
    float pixelConstant229[4]; // 0x25D0, pixel shader constant 229
    float unk25E0[19][4];
    float pixelConstants249To253[5][4]; // 0x2710; dirtyPixelConstants bit 1 covers 248 to 251
    float pixelConstant254[4];          // 0x2760; dirtyPixelConstants bit 0 covers 252 to 255
    float unk2770[4];
    uint8_t unk2780[0xA0];
    float clipPlanes[6][4]; // 0x2820, the user clip planes
    uint8_t unk2880[0x34];
    uint32_t unk28B4;   // 0x28B4
    uint8_t unk28B8[0x24];
    uint32_t colourWriteMasks; // 0x28DC
    float blendFactor[4];      // 0x28E0, a colour (r, g, b, a) Class82114D90_vf8_helper_826355E8 packs
    uint8_t unk28F0[0x10];
    uint32_t stencilMasks; // 0x2900; the Xbox writes its low three bytes one at a time, each with dirtyStates bit 28
    float alphaReference;  // 0x2904
    uint8_t unk2908[0x2C];
    uint32_t depthStencil;   // 0x2934
    uint32_t unk2938;
    uint32_t alphaTest;         // 0x293C
    uint32_t hiStencil;         // 0x2940; dirtyStates bit 8
    uint32_t clipping;          // 0x2944
    uint32_t rasterMode;        // 0x2948
    uint32_t viewportTransform; // 0x294C
    uint8_t unk2950[0x28];
    uint32_t tessellationMode;  // 0x2978; dirtyFetchConstants bit 49
    float maxTessellationLevel; // 0x297C; dirtyFetchConstants bit 48
    uint8_t unk2980[0x40];
    uint32_t halfPixelOffset;   // 0x29C0
    uint32_t unk29C4;
    float pointScaleY;      // 0x29C8; dirtyMiscStates bit 33
    uint32_t unk29CC;
    float pointScaleX;      // 0x29D0; dirtyMiscStates bit 31
    uint8_t unk29D4[0x7C];
    float slopeDepthBias;     // 0x2A50; nonzero, it keeps rasterMode bit 11 on through Game_util
    float depthBias;          // 0x2A54, Game_util's value; dirtyMiscStates bit 44
    float backSlopeDepthBias; // 0x2A58; likewise for rasterMode bit 12
    float backDepthBias;      // 0x2A5C, Game_util's value again; dirtyMiscStates bit 42
    uint8_t unk2A60[0x28];
    uint32_t ownerThreadId;   // 0x2A88; IntroMovie_Start clears it
    uint8_t unk2A8C[0x10];
    uint32_t currentFence;   // 0x2A9C
    uint8_t unk2AA0[0x10];
    uint32_t frameFence;   // 0x2AB0
    uint8_t unk2AB4[0x37C];
    D3DVertexDeclaration* vertexDeclaration; // 0x2E30, the vertex declaration
    uint8_t unk2E38[0x18];
    uint32_t blendModes;  // 0x2E50; the HUD draws save bits 0 to 4 and 8 to 12 to put back with SetStateBits0 and 8
    uint32_t blendEnable;      // 0x2E54
    uint32_t scissorTest;      // 0x2E58, the scissor test; setting the rect again applies a change
    uint32_t colourWriteMask;  // 0x2E5C
    uint32_t colourWriteMask1; // 0x2E60, like colourWriteMask for render target 1, in colourWriteMasks bits 4 to 7
    uint32_t colourWriteMask2; // 0x2E64, and for render target 2, in bits 8 to 11
    uint32_t colourWriteMask3; // 0x2E68, and for render target 3, in bits 12 to 15
    uint32_t depthEnabled;     // 0x2E6C
    uint32_t stencilEnabled;   // 0x2E70; from here on the fields are where 64-bit pointers put them
    void* indexBuffer;     // 0x309C, the index buffer
    D3DSurface* renderTarget;  // 0x30A0, render target 0; Game_util_821D7858 reads its size
    D3DSurface* renderTarget1; // 0x30A4, render target 1
    D3DSurface* renderTarget2; // 0x30A8, render target 2
    void* depthStencilSurface;     // 0x30B0, the depth stencil surface
    void* streamSources[16];       // 0x30B4, the stream sources
    void* boundTextures[26];       // 0x3108, the textures
    float viewport[6];             // 0x3170, the viewport: x, y, width, height, minZ, maxZ
    D3DRect scissorRect;           // 0x318C, the scissor rect D3DDevice_SetScissorRect last set
    void* pixelShader;             // 0x319C, the pixel shader
    void* vertexShader;            // 0x31A0, the vertex shader
    uintptr_t verticesEnd;         // 0x3484
    uint32_t presentationInterval; // 0x351C
    D3DTexture* frontBuffer; // 0x39F0, the front buffer
};
static_assert(offsetof(D3DDevice, fetchConstants) == 0x480 && offsetof(D3DDevice, vertexConstant0) == 0x780);
static_assert(offsetof(D3DDevice, vertexConstants192To193) == 0x1380 && offsetof(D3DDevice, pixelConstant0) == 0x1780);
static_assert(offsetof(D3DDevice, pixelConstant192) == 0x2380 && offsetof(D3DDevice, pixelConstant254) == 0x2760);
static_assert(offsetof(D3DDevice, depthStencil) == 0x2934 && offsetof(D3DDevice, vertexDeclaration) == 0x2E30);
static_assert(offsetof(D3DDevice, stencilEnabled) == 0x2E70);
struct D3DPresentParameters // D3DPRESENT_PARAMETERS, 124 bytes on the Xbox
{
    uint32_t backBufferWidth;
    uint32_t backBufferHeight;
    uint32_t backBufferFormat;
    uint32_t backBufferCount;
    uint32_t multiSampleType;
    uint32_t multiSampleQuality;
    uint32_t swapEffect;
    void* deviceWindow;
    uint32_t windowed;
    uint32_t enableAutoDepthStencil;
    uint32_t autoDepthStencilFormat;
    uint32_t flags;
    uint32_t fullScreenRefreshRateInHz;
    uint32_t presentationInterval;
    uint32_t disableAutoBackBuffer;
    uint32_t disableAutoFrontBuffer;
    uint8_t unk40[0x3C];
};
int32_t Direct3D_CreateDevice(uint32_t adapter, uint32_t deviceType, void* window, uint32_t behaviorFlags,
                              D3DPresentParameters* parameters, D3DDevice** device); // 0x82634990
void D3DDevice_Release(D3DDevice* device);                                           // 0x82634AE8
void D3DDevice_BlockUntilIdle(D3DDevice* device);                                    // 0x82640010
// Inlined on the Xbox after the intro movies: blocks until the GPU is idle and hands unk2A88 back.
void D3DDevice_ReleaseThread(D3DDevice* device);
// Inlined on the Xbox when the intro ends: takes the device back for the calling thread.
void D3DDevice_AcquireThread(D3DDevice* device);
void D3DDevice_SetGammaRamp(D3DDevice* device, const GammaRamp* ramp); // 0x82636F48

// Targets, clears and resolves.
void D3DDevice_SetRenderTarget(D3DDevice* device, uint32_t index, D3DSurface* surface); // 0x82248BD0
void D3DDevice_SetDepthStencilSurface(D3DDevice* device, D3DSurface* surface);          // 0x82248FB0
void D3DDevice_GetViewport(D3DDevice* device, D3DViewport* viewport);                   // 0x82244B18
void D3DDevice_SetViewport(D3DDevice* device, const D3DViewport* viewport);             // 0x821F2090
void D3DDevice_SetScissorRect(D3DDevice* device, const D3DRect* rect);                  // 0x821F2368
void D3DDevice_Clear(D3DDevice* device, uint32_t count, const D3DRect* rects, uint32_t flags, uint32_t color,
                     float z, uint32_t stencil, bool edramClear);                       // 0x8224F238
void D3DDevice_ClearF(D3DDevice* device, uint32_t flags, const D3DRect* rect, const Vec4* color, float z,
                      uint32_t stencil); // 0x8224F110
// Port-only: what the targets of D3DDevice_Clear's flags have won't be read anymore, as the next draws cover it.
void D3DDevice_DiscardTargets(D3DDevice* device, uint32_t flags);
// Port-only, for D3DDevice_Resolve's flags: once anything else is drawn to the depth, the texture is only read as depth
// and not as the colours of its words.
constexpr uint32_t kResolveBriefWords = 0x80000000;
// Port-only too: few frames have effects that read the colours. When one appears it may see what was drawn since.
constexpr uint32_t kResolveRare = 0x40000000;
void D3DDevice_Resolve(D3DDevice* device, uint32_t flags, const void* sourceRect, void* destTexture,
                       const void* destPoint, uint32_t destLevel, uint32_t destSliceOrFace,
                       const float* clearColor, float clearZ, uint32_t clearStencil,
                       const void* parameters); // 0x821FC7A0
void D3DDevice_Swap_822554F8(D3DDevice* device, void* frontBuffer, const void* parameters); // 0x822554F8
void Common_util_82258778(D3DDevice* device, int32_t unk);                                // 0x82258778
// BeginTiling (reNut's renut_gpu_funcs.toml): stores the tiles, clears them unless asked not to, starts tiling.
void Game_util_helper_82246798(D3DDevice* device, uint32_t tileCount, const D3DRect* tiles,
                               const Vec4* clearColor); // 0x82246798
// EndTiling (reNut's renut_gpu_funcs.toml): resolves the tiles into the texture and ends tiling.
void LoadingScreen_util_helper(D3DDevice* device, D3DTexture* texture, const Vec4* clearColor); // 0x821E17C0
void D3DDevice_SetPredication(D3DDevice* device, uint32_t mask); // 0x821F9A48
// Given two mask bits per screen tile before each tile's draws, then 0 once they're done.
void ParticleEmitterObject_util(D3DDevice* device, uint32_t tileMask, uint32_t unk); // 0x826411C0

// Command buffers and fences: the start and end of one; the end gives a negative result when it fails.
void Game_util_82640818(D3DDevice* device, RenderCommandBuffer* commands, uint32_t flags, const uint64_t* tags,
                        const D3DRect* tiles, uint32_t tileCount);                       // 0x82640818
int32_t Game_util_82640DE8(D3DDevice* device);                                           // 0x82640DE8
void Game_util_821EFD38(D3DDevice* device, uint32_t flags, uint32_t unk, uint32_t unk2); // 0x821EFD38
void Game_shared_821F1A78(D3DDevice* device, const void* commands);                      // 0x821F1A78
void Game_util_821DFFF0(D3DDevice* device);                                              // 0x821DFFF0
void Game_RenderFrame_helper_82634B90(D3DDevice* device); // 0x82634B90, four command words
void D3D_BlockOnFence(uint32_t fence);                    // 0x8225D1D0
bool D3DDevice_IsFencePending(uint32_t fence);            // 0x8225D468
// 0x8225D370; the Xbox passes VdGlobalDevice's device, or VdGlobalXamDevice's in a system process.
void D3DDevice_BlockOnFence(uint32_t fence, uint32_t unk, uint32_t unk2);

// Shaders and their constants.
void D3DDevice_SetVertexShader(D3DDevice* device, D3DVertexShader* shader); // 0x821F90D8
void D3DDevice_SetPixelShader(D3DDevice* device, D3DPixelShader* shader);   // 0x821F58A8
void D3DDevice_SetVertexShaderConstantF(D3DDevice* device, uint32_t startRegister, const float* data,
                                        uint32_t vector4fCount, uint64_t pendingMask); // 0x821FE108
void D3DDevice_SetPixelShaderConstantF(D3DDevice* device, uint32_t startRegister, const float* data,
                                       uint32_t vector4fCount, uint64_t pendingMask); // 0x821FE230
void D3DDevice_SetShaderConstantB(D3DDevice* device, uint32_t startRegister, const int32_t* data,
                                  uint32_t count); // 0x821F0B40
void D3DDevice_SetBoolConstants(D3DDevice* device, uint32_t startRegister, const int32_t* data,
                                uint32_t count); // 0x82237208
D3DVertexShader* D3DDevice_CreateVertexShader(const void* microcode); // 0x826377C0
D3DPixelShader* D3DDevice_CreatePixelShader(const void* microcode);   // 0x826375D8
// The D3DShaderCode in the shader object, at +0x28 or +0x368, leads to the shader; the microcode after the literals is
// zeros.
void D3DPixelShader_Init(void* shader, const void* literals);  // 0x826375A0
void D3DVertexShader_Init(void* shader, const void* literals); // 0x826376C8
void D3DVertexShader_Bind(D3DVertexShader* shader, D3DVertexDeclaration* declaration,
                          const uint32_t* strides); // 0x8263FBD0
D3DVertexDeclaration* D3DDevice_CreateVertexDeclaration(const void* elements); // 0x826379A0

// Render and sampler states, by the bits they set.
void D3DDevice_SetStateBits0(D3DDevice* device, uint32_t value);     // 0x821FF1D0
void D3DDevice_SetStateBits5(D3DDevice* device, uint32_t value);     // 0x821F54F0
void D3DDevice_SetStateBits8(D3DDevice* device, uint32_t value);     // 0x821FF8D8
void D3DDevice_SetStateBits16(D3DDevice* device, uint32_t value);    // 0x82235CD8
void D3DDevice_SetStateBits21(D3DDevice* device, uint32_t value);    // 0x821EE830
void D3DDevice_SetStateBits24(D3DDevice* device, uint32_t value);    // 0x821EFB00
void D3DDevice_SetStateBit30(D3DDevice* device, uint32_t value);     // 0x821F96C0
void D3DDevice_SetStateBit31(D3DDevice* device, uint32_t value);     // 0x821F9748
void Common_util_8223D118(D3DDevice* device, uint32_t argb);         // 0x8223D118, the blend factor colour
void Common_util_8225D188(D3DDevice* device, uint32_t value);        // 0x8225D188, a render state's low 6 bits
void Class8206BFB0_util_821DE438(D3DDevice* device, void* unk);      // 0x821DE438
// The plane into the clip plane at 0x2820 + 16 * index, setting dirtyMiscStates bit 54 - index.
void XuiDevice_util_826370E8(D3DDevice* device, uint32_t index, const float* plane); // 0x826370E8
// Keeps the size at 0x2E84 and it times 16 as a 16-bit value at 0x2968, setting dirtyFetchConstants bit 21.
void Common_util_helper_822371C0(D3DDevice* device, float size); // 0x822371C0
void D3DDevice_SetTexture(D3DDevice* device, uint32_t sampler, D3DTexture* texture,
                          uint64_t pendingMask); // 0x821FE558
void D3DDevice_SetSamplerMinFilter(D3DDevice* device, uint32_t sampler, uint32_t filter); // 0x821FE3D0
void D3DDevice_SetSamplerMagFilter(D3DDevice* device, uint32_t sampler, uint32_t filter); // 0x821FE308
void Device_util(D3DDevice* device, uint32_t sampler, uint32_t value);                    // 0x821FE6D8
void GameFontRenderer_util_82636938(D3DDevice* device, uint32_t sampler, uint32_t value); // 0x82636938
void Common_util_helper_826367D8(D3DDevice* device, uint32_t sampler, uint32_t value);    // 0x826367D8
void Common_util_helper_826366F8(D3DDevice* device, uint32_t sampler, uint32_t value);    // 0x826366F8
void Common_util_helper_82636B10(D3DDevice* device, uint32_t sampler, uint32_t value);    // 0x82636B10
// Inlined on the Xbox: flags the first count sampler fetch constants dirty.
void D3DDevice_DirtySamplerStates(D3DDevice* device, uint32_t count);
// Port-only: what a place in clip space, times the matrix, changes by back to where the next draws had it a frame ago.
// Null for draws that stay where they are.
void D3DDevice_SetMotion(D3DDevice* device, const Matrix44* motion);
// Port-only: the draws while it's set only show once all of them can be drawn, for those that later ones have to cover.
void D3DDevice_SetDrawsTogether(D3DDevice* device, bool together);
// Port-only, for command buffers: whether the models drawn from here on are there for rays, and to which: a kRayMask.
void D3DDevice_NoteForRays(D3DDevice* device, render::RayNotes notes, uint8_t mask);
// Port-only: darkens the corners of what the targets have in the viewport: its x, y, width and height. The projection is
// the depth's scale and offset, and one over the scales of x and y.
void D3DDevice_DrawOcclusion(D3DDevice* device, const float (&viewport)[4], const float (&projection)[4],
                             uint32_t samples, bool isHalfSize);
// Port-only: mirrors what the targets have in the shiny surfaces that were drawn to them since BeginReflections, or only
// in the glass. A ray for each pixel of those goes over the picture in that many steps, or through the scene.
void D3DDevice_BeginReflections(D3DDevice* device, bool isOfGlass);
void D3DDevice_DrawReflections(D3DDevice* device, const float (&viewport)[4], const float (&projection)[4],
                               uint32_t steps, bool isHalfSize, bool tracesRays);
// Port-only: the command buffers run between these two are of the scene that the targets get next. They only give the rays
// depths to start from and models to hit, and then the light that those find is there for the rest of the frame.
void D3DDevice_BeginRayDepths(D3DDevice* device, const float (&viewport)[4], const float (&projection)[4],
                              const render::RaySettings& settings);
void D3DDevice_TraceRays(D3DDevice* device);
// Port-only: after that, has rays draw what still water at a height mirrors, to a target and from there into a texture.
void D3DDevice_MirrorInWater(D3DDevice* device, D3DSurface* target, const D3DTexture& texture, float height);
// Port-only: adds what the sun lights up in the air to the first target, if the frame has traced rays for the overhaul.
void D3DDevice_AddSunbeams(D3DDevice* device);
// Port-only: draws the debug view that BeginRayDepths was told of over the first target, if the frame has traced rays.
void D3DDevice_ShowRays(D3DDevice* device);
// Port-only: smooths the edges in the first target, which can't be multisampled, with SMAA or else FXAA.
void D3DDevice_SmoothEdges(D3DDevice* device, bool isThorough);
// Port-only: from here on the frame may be drawn several times, up to how things were at that time.
void D3DDevice_BeginPicture(D3DDevice* device, int64_t time);
// Port-only: ends the frame like the swap, but it's shown at that time and for that many of the display's blanks.
void D3DDevice_SwapAhead(D3DDevice* device, void* frontBuffer, uint32_t blanks, int64_t showAt);

// Draws.
void* D3DDevice_BeginVertices(D3DDevice* device, uint32_t primitiveType, uint32_t vertexCount,
                              uint32_t stride); // 0x821FBD30
void D3DDevice_DrawVertices(D3DDevice* device, uint32_t primitiveType, uint32_t startVertex,
                            uint32_t vertexCount); // 0x821FB880
void D3DDevice_DrawVerticesUP(D3DDevice* device, uint32_t primitiveType, uint32_t vertexCount, const void* data,
                              uint32_t stride); // 0x821FD698
void D3DDevice_DrawIndexedVertices(D3DDevice* device, uint32_t primitiveType, int32_t baseVertex, uint32_t startIndex,
                                   uint32_t indexCount); // 0x8263F358
// The tessellated form of DrawIndexedVertices.
void Game_RenderFrame_helper_821FF958(D3DDevice* device, uint32_t primitiveType, int32_t baseVertex,
                                      uint32_t startIndex, uint32_t indexCount); // 0x821FF958
void D3DDevice_SetStreamSource(D3DDevice* device, uint32_t stream, void* buffer, uint32_t offset, uint32_t stride,
                               uint64_t pendingMask); // 0x821F9438
void Group821DFFF0_82637138(D3DDevice* device, uint32_t index, void* buffer, uint32_t unk);    // 0x82637138
void D3DDevice_BeginExport(D3DDevice* device, uint32_t index, void* resource, uint32_t flags); // 0x82237FE8
void D3DDevice_EndExport(D3DDevice* device, uint32_t index, void* resource, uint32_t flags);   // 0x82237D80
// Port-only: asks for what was exported to be copied to the CPU's memory, for a later lock to read.
void D3DDevice_ReadBackExport(D3DDevice* device, void* resource);
uint32_t D3D_GpuAddress(const void* address); // port-only: the XDK's inline CPU-to-GPU physical address

// Resources and buffers.
void D3DResource_AddRef(void* resource);                                 // 0x821D7DB0
void D3DResource_Release(void* resource);                                // 0x821D7C20
void D3DResource_Release_wrapper_wrapper(const ModelAsset_10_54* graph); // 0x82BC33F0, releases its resources
void* D3DResource_Lock(void* resource, uint32_t unk, uint32_t unk2, uint32_t unk3, uint32_t unk4, uint32_t unk5,
                       uint32_t unk6, uint32_t unk7, uint32_t unk8); // 0x8263D060
void D3DResource_Unlock(void* resource, uint32_t unk, uint32_t unk2); // 0x8263D360
D3DVertexBuffer* D3DDevice_CreateVertexBuffer(uint32_t length, uint32_t usage, uint32_t pool); // 0x8263D520
D3DIndexBuffer* D3DDevice_CreateIndexBuffer(uint32_t length, uint32_t usage, uint32_t format,
                                            uint32_t pool); // 0x8263D648

// Surfaces.
struct D3DSurfaceParameters // D3DSURFACE_PARAMETERS
{
    uint32_t base; // the EDRAM tile the surface starts at
    uint32_t hierarchicalZBase;
    int32_t colorExpBias;
};
struct D3DSurfaceDesc // D3DSURFACE_DESC
{
    uint32_t format;
    uint32_t type;
    uint32_t usage;
    uint32_t pool;
    uint32_t multiSampleType;
    uint32_t multiSampleQuality;
    uint32_t width;
    uint32_t height;
};
D3DSurface* D3DDevice_CreateSurface(uint32_t width, uint32_t height, uint32_t format, uint32_t multiSample,
                                    const D3DSurfaceParameters* parameters); // 0x8263EB88
void D3DSurface_GetDesc(D3DSurface* surface, D3DSurfaceDesc* desc);          // 0x821D77C0

// Textures.
struct D3DLockedRect // D3DLOCKED_RECT
{
    int32_t pitch;
    void* bits;
};
D3DTexture* D3DDevice_CreateTexture(uint32_t width, uint32_t height, uint32_t depth, uint32_t levels,
                                    uint32_t usage, uint32_t format, uint32_t pool, uint32_t type); // 0x8263EA68
uint32_t D3DTexture_GetLevelCount(const D3DTexture* texture); // inlined on the Xbox, from the fetch constant
void D3DTexture_GetLevelDesc(D3DTexture* texture, uint32_t level, D3DSurfaceDesc* desc); // 0x821D76C0
D3DSurface* D3DTexture_GetSurfaceLevel(D3DTexture* texture, uint32_t level); // 0x821D7E28, adds a reference
void D3DTexture_LockRect(D3DTexture* texture, uint32_t level, D3DLockedRect* locked, const D3DRect* rect,
                         uint32_t flags); // 0x8263EA50
void Common_util_8263E888(D3DTexture* texture, uint32_t level); // 0x8263E888, unlocks it
void TextureResource_util(D3DTexture* texture, uint32_t face, uint32_t level, D3DLockedRect* locked,
                          const D3DRect* rect, uint32_t flags); // 0x8263E958, locks a cube texture's face
// Locks a slice's mip level and gives its data through unk.
void* World_util_8263E420(D3DTexture* texture, uint32_t slice, uint32_t level, uint32_t flags, void** unk,
                          uint32_t* unk2, uint32_t* unk3, uint32_t* unk4); // 0x8263E420

// XGraphics: texture headers and layouts, tiling and copies.
struct XGTextureDesc // XGTEXTURE_DESC
{
    uint32_t resourceType;
    uint32_t width;
    uint32_t height;
    uint32_t depth;
    uint32_t format;
    uint32_t rowPitch;
    uint32_t slicePitch;
    uint32_t bitsPerPixel;
    uint32_t widthInBlocks;
    uint32_t heightInBlocks;
    uint32_t depthInBlocks;
    uint32_t bytesPerBlock;
    int32_t expBias;
    uint32_t flags;
    uint32_t multiSampleType;
};
void D3DTexture_WriteLevel(D3DTexture* texture, uint32_t level, XGTextureDesc* desc); // 0x827E3558, XGGetTextureDesc
void TextureResource_util_827E3560(D3DTexture* texture, XGTextureDesc* desc); // 0x827E3560, the packed mip tail's
uint32_t TextureResource_util_827E3D28(uint32_t width, uint32_t height, uint32_t depth, uint32_t level, uint32_t format,
                                       bool tiled, uint32_t border); // 0x827E3D28, a level's offset in the tail
uint32_t RenderGraphInstance_MipTailBaseLevel(uint32_t width, uint32_t height,
                                              uint32_t border); // 0x827E3868, the packed mip tail's first level
void XGGetTextureLayout(D3DTexture* texture, uint32_t* baseData, uint32_t* baseSize, void* baseRegions,
                        uint32_t* baseRegionCount, uint32_t baseRegionAlignment, uint32_t* mipData,
                        uint32_t* mipSize, void* mipRegions, uint32_t* mipRegionCount,
                        uint32_t mipRegionAlignment); // 0x827E3DB0
void XGSetTextureHeader(uint32_t width, uint32_t height, uint32_t levels, uint32_t usage, uint32_t format,
                        uint32_t pool, uint32_t baseOffset, uint32_t mipOffset, uint32_t pitch, D3DTexture* texture,
                        uint32_t* baseSize, uint32_t* mipSize); // 0x8225C600
void XGSetTextureHeaderEx(uint32_t width, uint32_t height, uint32_t levels, uint32_t usage, uint32_t format,
                          int32_t expBias, uint32_t flags, uint32_t baseOffset, uint32_t mipOffset, uint32_t pitch,
                          D3DTexture* texture, uint32_t* baseSize, uint32_t* mipSize); // 0x827E2D00
void TextureResource_util_827E2D78(uint32_t edge, uint32_t levels, uint32_t usage, uint32_t format, uint32_t pool,
                                   uint32_t baseOffset, uint32_t mipOffset, D3DTexture* texture, uint32_t* baseSize,
                                   uint32_t* mipSize); // 0x827E2D78, a cube texture header (pool unread)
void XGSetTextureHeaderInternal_wrapper_827E2E48(uint32_t width, uint32_t height, uint32_t depth, uint32_t levels,
                                                 uint32_t usage, uint32_t format, uint32_t pool, uint32_t baseOffset,
                                                 uint32_t mipOffset, D3DTexture* texture, uint32_t* baseSize,
                                                 uint32_t* mipSize); // 0x827E2E48, a volume texture header
void XGSetTextureHeaderInternal_wrapper(uint32_t width, uint32_t height, uint32_t slices, uint32_t levels,
                                        uint32_t usage, uint32_t format, uint32_t pool, uint32_t baseOffset,
                                        uint32_t mipOffset, uint32_t pitch, D3DTexture* texture, uint32_t* baseSize,
                                        uint32_t* mipSize); // 0x827E2DE8, an array texture header
void XGOffsetBaseTextureAddress(D3DTexture* texture, uint32_t baseAddress, uint32_t mipAddress); // 0x821BF510
void XGOffsetResourceAddress(void* resource, void* baseAddress); // 0x821B8048, for buffers in assets/d3d_buffer.h
uint32_t XGAddress2DTiledOffset(uint32_t x, uint32_t y, uint32_t width, uint32_t texelPitch); // 0x822DC370
void TextureResource_util_827E5428(void* dest, uint32_t rowPitch, const void* point, const void* source,
                                   uint32_t width, uint32_t height, const D3DRect* rect,
                                   uint32_t texelPitch); // 0x827E5428, XGUntileSurface
void TextureResource_util_827E51C8(void* dest, uint32_t width, uint32_t height, const void* point, const void* source,
                                   uint32_t rowPitch, const D3DRect* rect,
                                   uint32_t texelPitch); // 0x827E51C8, XGTileSurface
int32_t Class82156DB0_util_827E7260(void* dest, uint32_t rowPitch, uint32_t width, uint32_t height, uint32_t format,
                                    const void* point, const void* source, uint32_t sourcePitch, uint32_t sourceFormat,
                                    const D3DRect* sourceRect, uint32_t flags,
                                    float alphaThreshold); // 0x827E7260, XGCopySurface

// D3DX's ID3DXBuffer; slots 0 and 1 aren't called.
class D3DXBuffer
{
public:
    virtual void vf0() = 0;
    virtual void vf1() = 0;
    virtual uint32_t Release() = 0;
    virtual void* GetBufferPointer() = 0;
    virtual uint32_t GetBufferSize() = 0;
};
int32_t D3DXCreateBuffer(uint32_t size, D3DXBuffer** out); // 0x82703258
// D3DXCompileShader: source and length, defines, include, entry point, profile, flags, then the outputs.
int32_t ShaderCompiler_CompileFromMemory(const char* source, uint32_t length, const void* defines, void* include,
                                         const char* entry, const char* profile, uint32_t flags, D3DXBuffer** shader,
                                         D3DXBuffer** errors, void** constants); // 0x82702E90

// D3DX's maths.
Matrix44* Common_util_826FE018(Matrix44* out, float x, float y, float z);        // 0x826FE018, D3DXMatrixScaling
Matrix44* Class82121B88_util_826FE130(Matrix44* out, float x, float y, float z); // 0x826FE130, D3DXMatrixTranslation
Matrix44* Class82121B88_util_826FE200(Matrix44* out, float angle);               // 0x826FE200, D3DXMatrixRotationZ
D3DXVector2* Class82121B88_util_826FDF70(D3DXVector2* out, const D3DXVector2* v,
                                         const Matrix44* m); // 0x826FDF70, D3DXVec2TransformCoord
uint16_t* Common_util_826FDEC0(uint16_t* out, const float* in, uint32_t count); // 0x826FDEC0, floats to halves
// D3DXSHEvalHemisphereLight (order, direction, top, bottom, then the red, green and blue coefficients).
int32_t WorldEnvironment_util(uint32_t order, const Vec4* direction, Vec4 top, Vec4 bottom, float* red, float* green,
                              float* blue); // 0x8226ABE0
// D3DXSHEvalDirectionalLight: the coefficients of a light from the direction, of the order squared each.
void Vehicle_util_helper_82701F28(uint32_t order, const Vec4* direction, float red, float green, float blue,
                                  float* redOut, float* greenOut, float* blueOut); // 0x82701F28

// D3DX's textures.
int32_t Group82700178(D3DDevice* device, uint32_t width, uint32_t height, uint32_t levels, uint32_t usage,
                      uint32_t format, uint32_t pool, D3DTexture** out); // 0x82700178, D3DXCreateTexture
struct D3DXImageInfo // D3DXIMAGE_INFO
{
    uint32_t width;
    uint32_t height;
    uint32_t depth;
    uint32_t mipLevels;
    uint32_t format;
    uint32_t resourceType;
    uint32_t imageFileFormat;
};
int32_t Class82156DB0_util_826FE628(const void* data, uint32_t size,
                                    D3DXImageInfo* info); // 0x826FE628, D3DXGetImageInfoFromFileInMemory
// D3DXCreateTextureFromFileInMemoryEx.
int32_t Class82156DB0_util_82701740(D3DDevice* device, const void* data, uint32_t size, uint32_t width, uint32_t height,
                                    uint32_t mipLevels, uint32_t usage, uint32_t format, uint32_t pool, uint32_t filter,
                                    uint32_t mipFilter, uint32_t colorKey, D3DXImageInfo* info, void* palette,
                                    D3DTexture** out); // 0x82701740
int32_t Class82157F48_util_827018E0(D3DDevice* device, const void* data, uint32_t size,
                                    D3DTexture** out); // 0x827018E0, D3DXCreateTextureFromFileInMemory
int32_t ScriptCommand_shared_82701950(D3DDevice* device, const void* data, uint32_t size,
                                      D3DTexture** out); // 0x82701950, a texture from a file image in memory
// D3DXCreateVolumeTextureFromFileInMemoryEx, a volume texture from file data.
int32_t UsesStr_fxFogPixelShader_helper(D3DDevice* device, const void* data, uint32_t size, uint32_t width,
                                        uint32_t height, uint32_t depth, uint32_t mipLevels, uint32_t usage,
                                        uint32_t format, uint32_t pool, uint32_t filter, uint32_t mipFilter,
                                        uint32_t colorKey, void* info, void* palette, void** out); // 0x827017B0
// D3DXSaveTextureToFileInMemory, in a file format: 1 JPEG, 3 PNG.
int32_t Class82156DB0_util_82700B38(D3DXBuffer** out, uint32_t format, D3DTexture* texture,
                                    const void* palette); // 0x82700B38
