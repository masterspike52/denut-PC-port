#pragma once

#include "core/math.h"
#include "game/app.h"
#include "game/display.h"
#include "game/font_renderer.h"
#include "libraries/xui.h"

// XUI's drawing: the device context, brushes, figures and text. Results are HRESULTs, and a null dc is 0x80070057.
constexpr int32_t kXuiErrorFail = static_cast<int32_t>(0x80004005u);
constexpr int32_t kXuiErrorUnexpected = static_cast<int32_t>(0x8000FFFFu);
constexpr int32_t kXuiErrorArgument = static_cast<int32_t>(0x80070057u);
constexpr int32_t kXuiErrorMemory = static_cast<int32_t>(0x8007000Eu);

// A dc is the void* of XuiRenderCreateDC and of XuiRenderData::deviceContext. Colours are 0xAARRGGBB, rects are left, top,
// right and bottom, and matrices are rows for row vectors.

// The transform of what's drawn is this one, then the view's: ComObject_CallVf23 sets that and ComObject_CallVf24
// gets it, which libraries/xui.h declares.
int32_t ComObject_CallVf21(void* dc, const Matrix44* matrix); // 0x8223FA80, sets the element's transform
int32_t XuiElement_util_82A52CC0(void* dc, Matrix44* matrix); // 0x82A52CC0, gets it

int32_t ComObject_CallVf31(void* dc, uint32_t colour);     // 0x8222AFD0, the colour every pixel is multiplied by
int32_t ComObject_CallVf32(void* dc, int32_t blendMode);   // 0x8222B0B8, 1 normal
int32_t ComObject_CallVf33(void* dc, uint32_t writeFlags); // 0x8222B090, 0 every channel; 8 alpha
void XuiElement_util_82A53550(void* dc, int32_t* blendMode, uint32_t* colour, uint32_t* writeFlags); // 0x82A53550

// Four planes of four floats in clip space, or null for no clipping. The getter's mask is 0 without planes.
int32_t XuiElement_shared_82A535E8(void* dc, const float* planes);               // 0x82A535E8
int32_t XuiElement_util_helper_82A53610(void* dc, float* planes, uint32_t* mask); // 0x82A53610

int32_t CXuiModule_Render_helper_82A52E38(void* dc);               // 0x82A52E38, presents: nothing on a shared device
int32_t CXuiModule_RenderWithoutPresent_helper_82A52DA8(void* dc, uint32_t clearColour); // 0x82A52DA8, begins the dc
int32_t XuiElement_util_82A52FA0(void* dc);                        // 0x82A52FA0, puts back XUI's states after other drawing
int32_t XuiRenderGetBackBufferSize(void* dc, uint32_t* width, uint32_t* height); // 0x82A52DF8
int32_t XuiRender_Frame();                                         // 0x82A52960
int32_t XuiElement_util_helper_82A53540(void* dc, D3DViewport* viewport); // 0x82A53540, gets the viewport
int32_t XuiRenderer_IsReady();                                     // 0x82A535B8

// Brushes; XuiBrush_Delete frees each. The flags one is selected with are a texture's: bits 0-1 for x and 2-3 for y are
// 0 wrap, 1 mirror, 2 clamp and 3 mirror once, and 0x10 and 0x20 take the nearest texel when shrunk and enlarged.
int32_t Class820683B0_Create(uint32_t colour, void** brush);                              // 0x82A54AA8, solid
int32_t XuiTexture_Create(const char16_t* path, void** brush);                            // 0x82A54B48
int32_t Class820683CC_Create(const XuiGradientStop* stops, int32_t count, void** brush);  // 0x82A54CA8, linear
int32_t Class820683E8_Create(const XuiGradientStop* stops, int32_t count, void** brush);  // 0x82A54D60, radial
int32_t XuiFigure_util_822709B8(void* brush, const Matrix44* matrix);   // 0x822709B8, element to texture coordinates
int32_t XuiNineGrid_util(void* brush, uint32_t* width, uint32_t* height);                 // 0x821B7DA8, in pixels
int32_t ComObject_CallVf8(void* dc, void* brush, uint32_t flags); // 0x821DA688, with the brush's own matrix
// Selects it with another matrix, which the caller has transposed already as the Xbox's callers do.
int32_t ComObject_CallVf9(void* dc, void* brush, uint32_t flags, const Matrix44* matrix); // 0x821C0198
int32_t Common_util_82A54A80(void* dc, void* brush);                                      // 0x82A54A80, with no flags

// Filling. The rect's and the figure's own positions are the brush matrix's input.
int32_t ComObject_CallVf10(void* dc, const float* rect); // 0x821DA660

struct XuiTexturedVertex
{
    float x, y;
    float u, v;
};
// Vertices with their own texture coordinates, for the selected brush's texture. Types: 0 triangles, 1 strip, 2 fan,
// 3 lines, 4 line strip, 5 quads.
int32_t Common_util_82A534C8(void* dc, uint32_t type, uint32_t primitives, const XuiTexturedVertex* vertices,
                             uint32_t count);  // 0x82A534C8
float Common_util_82A53530(void* dc);          // 0x82A53530, 0.5: the pixel centre

struct XuiFigurePoint // a .xur figure's point: a cubic through its two controls to the next one, 28 bytes
{
    float x, y;
    float control1X, control1Y;
    float control2X, control2Y;
    int32_t unk18;
};
struct XuiFigureShape; // a tessellated figure
int32_t XuiFigure_ObjectProc_helper_82A55BE8(const XuiFigurePoint* points, int32_t count, const float* scale,
                                             XuiFigureShape** shape); // 0x82A55BE8
void XuiFigure_shared_82A54E18(XuiFigureShape* shape);                // 0x82A54E18, frees it
int32_t ComObject_CallVf11(void* dc, const XuiFigureShape* shape);    // 0x821C3AA0, fills it
int32_t XuiFigure_ObjectProc_helper_82A52CE8(void* dc, XuiFigureShape* shape, float width,
                                             int32_t closed);         // 0x82A52CE8, strokes it

// Text styles: 1 shadow, 0x10 cuts lines instead of wrapping, 0x20 one line, 0x100/0x200/0x400 left, right and centred,
// 0x1000 centred vertically, 0x2000 measures at the rect's width, 0x4000 ends cut lines with an ellipsis.

// Line spacing is added to the font's line height.
int32_t XuiSetFontRenderer(GameFontRenderer* renderer);                                           // 0x82A4C7C0
int32_t XuiCreateFont(const char16_t* typeface, float pointSize, uint32_t style, uint32_t unk, void** font); // 0x82A4EA98
void XuiReleaseFont(void* font);                                                                  // 0x82A4E1E0
int32_t XuiFont_GetLineHeight(void* font, int32_t* height);                                       // 0x82A4C520
int32_t XuiGetFontMetrics(void* font, XuiFontMetrics* metrics);                                   // 0x82A4C590
int32_t XuiFont_GetCharMetrics(void* font, char16_t character, XuiCharMetrics* metrics);          // 0x82A4E210
void XuiHtmlFlow_util_82A4C2D8(char16_t character, uint8_t* notAtStart, uint8_t* notAtEnd);       // 0x82A4C2D8
int32_t XuiHtmlElement_util_82A530F8(void* dc, void* font);        // 0x82A530F8, the font that text is drawn with
int32_t XuiHtmlElement_util_82A53168(void* dc, uint32_t colour);   // 0x82A53168, the shadow's
// Draws up to count characters, or all with -1, in ComObject_CallVf31's colour. Lines start scroll above y = 0: the
// rect's top only clips them.
int32_t XuiHtmlElement_util_82A4FE30(void* dc, const char16_t* text, int32_t count, uint32_t style, int32_t spacing,
                                     const float* rect, float scroll); // 0x82A4FE30
// Measures within the rect and leaves the text's own extent in it.
int32_t XuiEdit_util_82A50220(void* font, const char16_t* text, int32_t count, uint32_t style, int32_t spacing,
                              float* rect); // 0x82A50220
// The index of each line's first character, freed with XuiFree. With ignoresHeight 0 only the lines that fit are given.
int32_t XuiEdit_util_82A503A0(void* font, const char16_t* text, int32_t count, uint32_t style, int32_t spacing,
                              int32_t ignoresHeight, const float* rect, int32_t* lineCount,
                              int32_t** lineStarts); // 0x82A503A0
int32_t XuiText_ReleaseFontCache();                 // 0x82A4E960, for XuiFreeResources
int32_t XuiText_Uninit();                           // 0x82A4E958

struct XuiTextStyle // what 0x82A32400 reads of a text element, whose Xbox offsets these are
{
    uint32_t colour;       // 0x00
    uint32_t shadowColour; // 0x04
    void* font;            // 0x10
    int32_t spacing;       // 0x18
};
struct XuiTextRun // characters in a colour of their own, 16 bytes on the Xbox
{
    int32_t start;
    int32_t end;       // 0x04, the last one
    void* background;  // 0x08, a brush, or null
    uint32_t colour;   // 0x0C
};
// Draws an element's text in its bounds, with its transform, times the render data's colour.
int32_t XuiText_util_82A32400(const XuiTextStyle* style, void* element, const char16_t* text, uint32_t flags,
                              float scroll, int32_t runCount, const XuiTextRun* runs,
                              XuiRenderData* data); // 0x82A32400

int32_t XuiFreeResources_helper_82A532E0(uint32_t force); // 0x82A532E0, the unused textures

// An element with EnableEffects draws into a texture of its own first.
struct XuiEffectRenderData;
int32_t XuiElement_OnMessage1_helper_82A5A5C8(void* dc, XuiEffectRenderData** data, int32_t width,
                                              int32_t height);                                     // 0x82A5A5C8
int32_t XuiElement_shared_82A58088(void* dc, XuiEffectRenderData* data, int32_t width, int32_t height); // 0x82A58088
void XuiElementData_FreeEffectRenderData(XuiEffectRenderData* data);                               // 0x82A57FE0
int32_t XuiElement_OnMessage1_helper_82A58248(void* dc, XuiEffectRenderData* data); // 0x82A58248, draws into it
int32_t XuiElement_OnMessage1_helper_82A583A8(void* dc, XuiEffectRenderData* data); // 0x82A583A8, and stops
int32_t XuiElement_Render_helper_82A584A8(void* dc, XuiEffectRenderData* data);     // 0x82A584A8, draws the texture
