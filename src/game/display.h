#pragma once

#include <cstdint>

struct D3DDevice;
struct D3DSurface;
struct D3DTexture;
struct D3DVertexDeclaration;
struct D3DVertexShader;
struct D3DPixelShader;
struct Matrix44;

// 0x82E0BD48, 60 bytes; Display_CreateRenderTargets and Display_ComputeSafeAreas read it.
struct DisplaySettings
{
    int32_t videoMode; // 1 and 0 are 640x480, 2 to 4 are 1280x720
    uint32_t width;
    uint32_t height;
    uint32_t unk0C;
    int32_t hiDef; // 0x10
    uint32_t unk14;
    uint32_t unk18;
    uint32_t unk1C;
    uint32_t unk20;
    uint32_t unk24;
    uint32_t unk28;
    uint32_t unk2C;           // 0x2C, clear makes the present parameters' Flags 1
    uint32_t widensSafeArea;  // 0x30, widens one safe area from 85% to 93% of the width
    uint32_t multisampleMode; // 0x34, the multisample mode: 1 and 2 split the screen into tiles
    uint32_t unk38;
};
static_assert(sizeof(DisplaySettings) == 0x3C);

// D3DGAMMARAMP: one 16-bit curve per channel.
struct GammaRamp
{
    uint16_t red[256];
    uint16_t green[256];
    uint16_t blue[256];
};

struct D3DRect // D3DRECT
{
    int32_t x1;
    int32_t y1;
    int32_t x2;
    int32_t y2;
};

struct D3DViewport // D3DVIEWPORT9
{
    uint32_t x;
    uint32_t y;
    uint32_t width;
    uint32_t height;
    float minZ;
    float maxZ;
};

// 0x82E0BDB0, what Display_ComputeSafeAreas derives from the picture's size in layout units.
struct SafeAreas
{
    float height90; // 90% of the height
    float width90;
    float height85;
    float width85;      // 93% instead while g_displaySettings.widensSafeArea is set
    float height90Copy; // 0x10, height90 again
    float width90Copy;  // 0x14, width90 again
    float left90;       // 0x18, the centred 90% rectangle
    float top90;
    float right90;
    float bottom90;
    float centerX90; // 0x28
    float centerY90;
    float height90Inset; // 0x30, height90 less 25
    float width90Inset;
    float left90Inset; // 0x38, the 90% rectangle moved 12.5 inwards
    float top90Inset;
    float right90Inset;
    float bottom90Inset;
    float centerX90Copy; // 0x48, centerX90 again
    float centerY90Copy; // 0x4C, centerY90 again
    float height80; // 0x50
    float width80;
    float left80; // 0x58, the centred 80% rectangle
    float top80;
    float right80;
    float bottom80;
    float centerX80; // 0x68
    float centerY80;
};
static_assert(sizeof(SafeAreas) == 0x70);

extern D3DDevice* g_device;              // the device
extern D3DDevice* g_commandBufferDevice; // a command buffer device
extern D3DTexture* g_frontBuffers[2];    // front buffers, indexed by g_frontBufferIndex
extern D3DSurface* g_tileColourTarget;   // tile-sized colour target
extern D3DSurface* dword_82E0BC9C;
extern D3DSurface* g_screenColourTarget;     // screen-sized colour target
extern D3DSurface* g_halfScreenColourTarget; // half the screen, multisample type 2
extern D3DSurface* g_tileDepthTarget;        // tile-sized depth target
extern D3DSurface* g_screenDepthTarget;      // screen-sized depth target
extern uint32_t g_frontBufferIndex;
extern D3DRect g_screenTiles[4]; // the screen's tiles, top to bottom
extern uint32_t g_tileWidth;  // the tile width, rounded up to 32 when tiled
extern uint32_t g_tileHeight; // the tallest tile's height, rounded up to 32 when tiled
// A draw Viewport_DrawLayers calls for a viewport, given its edges in screen space.
struct RenderCallbackSlot
{
    void (*draw)(void* arg, int32_t viewport, float left, float right, float top, float bottom); // 0x00
    void* drawArg;                                                                               // 0x04, its arg
};
extern RenderCallbackSlot g_viewportCallbacks[2][2]; // [layer][viewport]
extern int32_t g_changesScreenSaver; // set around the screen-saver call
extern int32_t g_drawsBloom;
extern uint32_t g_clearColour; // the clear colour, 0xRRGGBBAA
extern DisplaySettings g_displaySettings; // 0x82E0BD48
extern int32_t g_displayModePending;
extern int32_t g_usesReversedDepth; // set by Display_BeginFrame
extern int32_t g_splitIsStacked;
extern int32_t g_wantsStackedSplit;
extern int32_t g_clearsBeforePresent;
extern int32_t g_presentFence;
extern uint32_t g_frameTileCount; // the tile count the frame was set up with
extern SafeAreas g_safeAreas;
extern GammaRamp g_gammaRamp; // 0x82DEFDC8, built from g_redGamma to g_displayContrast

// g_displaySettings has the picture's size in pixels. Menus, text and markers are placed in units instead: the picture
// is always 720 of them high, and 1280 wide at 16:9.
constexpr uint32_t kLayoutHeight = 720;
constexpr uint32_t kMenuCanvasWidth = 1280; // the menus' own, in the middle of a wider picture
float Layout_Width();
float Layout_PixelsPerUnit();
float Layout_MenuCanvasLeft(); // 0 at 16:9
float Layout_CoveringScale();  // pixels per unit for a canvas that covers a wider picture, losing its top and bottom

// The picture has the lines asked for and the shape of the window's inside, from 16:9 to 21:9, so that it fills it.
void Display_SetWantedLines(uint32_t lines);
void Display_SetWantedShape(bool isUltrawide); // the window's; an ultrawide one is like the monitor if that's one too
void Display_GetWindowSize(uint32_t* width, uint32_t* height); // the wanted size of its inside
bool Display_IsUltrawide(); // the picture as it is now
void Display_FollowWindow(); // between two frames, makes the picture and its targets as the options want them by now
constexpr uint32_t kMostDisplayWidth = 5184; // 2.4 times as wide as high, which is the widest of the 21:9 displays
constexpr uint32_t kMostDisplayHeight = 2160;
// Makes a screen-sized colour target again if the picture has another size than it by now.
void Display_FitTarget(D3DSurface** target, uint32_t format, uint32_t edramTile);

void Display_Init();     // 0x823BB0B8
uint32_t EdramTiles(uint32_t width, uint32_t height, uint32_t format, int32_t multiSample); // 0x822E9C80
void GammaRamp_Update(); // 0x822E1FF8
void Display_QueryVideoMode(int32_t source, int32_t* videoMode, uint32_t* width, uint32_t* height,
                            int32_t* hiDef);                         // 0x823BB7C0
void Display_CreateRenderTargets(DisplaySettings* settings);        // 0x823BB220
struct D3DPresentParameters;
void Display_BuildPresentParameters(const DisplaySettings* settings,
                                    D3DPresentParameters* parameters); // 0x823BB980
void Display_ComputeSafeAreas();                                     // 0x823BBF50, in layout units
void Display_SetPresentPreset(int32_t preset);                     // 0x823BBE58
uint32_t Display_GetTileCount();                                     // 0x821F99C0
int32_t Display_GetMultisampleType();                                 // 0x823BB1D8, the multisample type
void Display_BeginFrame(uint32_t clearFlags);                        // 0x82246AF0
void Display_ResolveSceneTextures();                                           // 0x82248A68
void Render_RestoreSceneColourAndDepth();                                  // 0x823BBA30
void D3DDevice_SetViewportEnabled(D3DDevice* device, int32_t enablesViewport); // 0x821D53E8
void Display_PresentFrame();                                         // 0x82249288
void Render_SetDepthMode(int32_t mode, D3DDevice* device);            // 0x82248170
void Device_UnbindTextures(D3DDevice* device);                       // 0x821FE498
bool D3DResource_IsSet(const void* resource, const D3DDevice* device); // the XDK's inline IDirect3DResource9::IsSet
void Resource_UnbindAndRelease(D3DTexture** texture);               // 0x822E0C38
void Resource_UnbindVertexShaderAndRelease(D3DVertexShader** shader); // 0x822E0D78
void Resource_UnbindVertexDeclAndRelease(D3DVertexDeclaration** declaration); // 0x822E0EB8
void Resource_UnbindPixelShaderAndRelease(D3DPixelShader** shader);   // 0x822E1010
void Render_ResetDeviceState();                                     // 0x821F9558
void Render_DrawFullscreenTriangle(uint32_t width, uint32_t height, const float* uvMin, const float* uvMax,
                                   D3DDevice* device);                              // 0x822E0430
void Render_DrawFullscreenTriangleUnitUV(uint32_t width, uint32_t height, D3DDevice* device); // 0x822E03E0
void Render_DrawFullscreenTexture(D3DTexture* texture);                                       // 0x822E0AF0
void Render_DrawLayoutQuad(float x0, float y0, float x1, float y1);                              // 0x822E8C10
void Render_DrawTextureAtDepth(const int32_t* rect, D3DTexture* texture, const Matrix44& projection,
                                        float distance); // 0x822E9190
