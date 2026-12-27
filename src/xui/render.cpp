#include "xui/render.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>

#include "game/global_shaders.h"
#include "render/d3dx_shader.h"
#include "render/device.h"
#include "xui/clip_constants.h"
#include "xui/render_dc.h"

using namespace xui;

namespace
{
constexpr uint32_t kTransformConstants = 0;  // of the vertex shaders: the world, view and perspective, transposed
constexpr uint32_t kProjectionConstants = 4; // to the viewport, transposed
constexpr uint32_t kColourConstant = 1;      // of the pixel shaders
constexpr uint32_t kUsageTexcoord = 5;
constexpr uint32_t kFloat2 = 0x2C23A5;

Renderer* s_renderer;            // 0x82DAADE0
bool s_ready;                    // 0x82DAADE4, set by the first renderer
DeviceContext* s_sharedContext;  // 0x82DAADE8

constexpr D3DVertexElement kFillElements[] = {
    {0, 0, kFloat2, 0, 0, 0, 0},
    {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0},
};
constexpr D3DVertexElement kTexturedElements[] = {
    {0, 0, kFloat2, 0, 0, 0, 0},
    {0, 8, kFloat2, 0, kUsageTexcoord, 0, 0},
    {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0},
};

struct Shaders
{
    D3DVertexDeclaration* declarations[3];
    D3DVertexShader* vertex[3];
    D3DPixelShader* pixel[3];
};

Shaders MakeShaders()
{
    Shaders shaders{};
    shaders.declarations[kFillVertexShader] = D3DDevice_CreateVertexDeclaration(kFillElements);
    shaders.declarations[kTexturedVertexShader] = D3DDevice_CreateVertexDeclaration(kTexturedElements);
    shaders.vertex[kFillVertexShader] = render::MakeVertexShader("interface_vertex.Shape");
    shaders.vertex[kTexturedVertexShader] = render::MakeVertexShader("interface_vertex.Textured");
    shaders.pixel[kSolidPixelShader] = render::MakePixelShader("interface_pixel.Solid");
    shaders.pixel[kTexturePixelShader] = render::MakePixelShader("interface_pixel.Picture");
    shaders.pixel[kRadialPixelShader] = render::MakePixelShader("interface_pixel.Radial");
    return shaders;
}

// The Xbox makes them for each dc; here all share those of the first, which are kept for good.
const Shaders& AllShaders()
{
    static const Shaders shaders = MakeShaders();
    return shaders;
}

void ReleaseRenderer(Renderer* renderer)
{
    if (!renderer || --renderer->references)
        return;
    XuiText_Uninit();
    D3DDevice_Release(renderer->device);
    delete renderer;
}

void ReleaseContext(DeviceContext* dc)
{
    if (!dc || --dc->references)
        return;
    ReleaseRenderer(dc->renderer);
    delete dc;
}

// vf43, with the planes the vertex shaders clip to. The device's own clipping has only the first of them.
void UpdateTransform(DeviceContext& dc)
{
    const Matrix44 matrix = Matrix44_Transpose(WorldViewProjection(dc));
    D3DDevice_SetVertexShaderConstantF(dc.device, kTransformConstants, &matrix.r[0].x, 4, 0);
    SetClipConstants(dc.device);
}

// vf30
void UpdateColour(DeviceContext& dc)
{
    float colour[4];
    ColourOf(dc.colour, colour);
    D3DDevice_SetPixelShaderConstantF(dc.device, kColourConstant, colour, 1, 0);
}

// vf41
void UpdateBlend(DeviceContext& dc)
{
    struct Blend
    {
        uint32_t operation;
        uint32_t source;
        uint32_t destination;
    };
    constexpr Blend kBlends[] = {{0, 6, 7}, {0, 0, 4}, {2, 1, 1}, {3, 1, 1}, {0, 6, 1}, {1, 6, 1}};
    if (dc.blendMode < 1 || dc.blendMode > static_cast<int32_t>(std::size(kBlends)))
        return;
    const Blend& blend = kBlends[dc.blendMode - 1];
    D3DDevice_SetStateBits5(dc.device, blend.operation);
    D3DDevice_SetStateBits0(dc.device, blend.source);
    D3DDevice_SetStateBits8(dc.device, blend.destination);
}

// vf42
void UpdateWriteFlags(DeviceContext& dc)
{
    const uint32_t channels = dc.writeFlags ? dc.writeFlags & 0xFu : 0xFu;
    D3DDevice* const device = dc.device;
    device->colourWriteMask = channels;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | (device->renderTarget ? channels : 0);
}

// vf39
void SetRenderStates(D3DDevice* device)
{
    device->rasterMode &= 0xFFFFF800u; // filled, and both sides
    D3DDevice_SetStateBit31(device, 1);
    device->depthStencil = (device->depthStencil & 0xFFFFFF8Fu) | 0x30u;
    Game_util_821D53E8(device, 1);
}

// vf38, once other drawing may have changed the device's states
void Reset(DeviceContext& dc)
{
    SetPixelShader(dc, kNoPixelShader);
    SetVertexShader(dc, kNoVertexShader);
    SetTexture(dc, nullptr);
    SetRenderStates(dc.device);
    dc.blendMode = 1;
    UpdateBlend(dc);
    dc.writeFlags = 0;
    UpdateWriteFlags(dc);
    SetSamplerFlags(dc, 0);
    UpdateProjection(dc);
}

// vf17. What it's cleared to is only used on a device of XUI's own.
int32_t Begin(DeviceContext& dc, uint32_t clearColour)
{
    if (dc.begun)
        return kXuiErrorUnexpected;
    dc.clearColour = clearColour;
    Reset(dc);
    ++dc.begun;
    SetVertexShader(dc, kFillVertexShader);
    return 0;
}

// Whether the shape goes from side to side of a canvas that's in the middle of a wider picture. The vertices begin with
// their x and y.
bool CrossesCanvas(const DeviceContext& dc, const uint8_t* vertices, uint32_t count, uint32_t stride)
{
    constexpr float kSlack = 0.002f; // of the canvas's width
    if (dc.canvasLeft <= 0.0f || std::memcmp(&dc.view, &dc.canvasView, sizeof(dc.view)) != 0)
        return false;
    const Matrix44 matrix = WorldViewProjection(dc);
    float least = std::numeric_limits<float>::max();
    float most = std::numeric_limits<float>::lowest();
    for (uint32_t i = 0; i < count; ++i)
    {
        float at[2];
        std::memcpy(at, vertices + size_t{i} * stride, sizeof(at));
        const float w = at[0] * matrix.r[0].w + at[1] * matrix.r[1].w + matrix.r[3].w;
        if (w <= 0.0f)
            return false;
        const float x = (at[0] * matrix.r[0].x + at[1] * matrix.r[1].x + matrix.r[3].x) / w;
        least = std::min(least, x);
        most = std::max(most, x);
    }
    const float slack = dc.canvasWidth * kSlack;
    return least <= dc.canvasLeft + slack && most >= dc.canvasLeft + dc.canvasWidth - slack;
}

float WideStretch(const DeviceContext& dc)
{
    return 1.0f + dc.canvasLeft * 2.0f / dc.canvasWidth;
}

// Stretches what's drawn next about the picture's middle, and moves the clipping at the canvas's sides out with it.
void BeginWide(DeviceContext& dc)
{
    constexpr float kSlack = 0.005f;
    const float stretch = WideStretch(dc);
    Matrix44 wide = Matrix44_Scaling(stretch, 1.0f, 1.0f);
    wide.r[3].x = (1.0f - stretch) * (dc.canvasLeft + dc.canvasWidth * 0.5f);
    const Matrix44 matrix = Matrix44_Transpose(Matrix44_Multiply(WorldViewProjection(dc), wide));
    D3DDevice_SetVertexShaderConstantF(dc.device, kTransformConstants, &matrix.r[0].x, 4, 0);
    if (!dc.clipMask)
        return;
    float planes[4][4];
    std::copy_n(dc.clipPlanes[0], 16, planes[0]);
    for (uint32_t i = 0; i < 4; ++i)
    {
        const bool isSide = std::fabs(planes[i][0]) > std::fabs(planes[i][1]) * 1000.0f;
        if (isSide && std::fabs(planes[i][3]) * stretch >= std::fabs(planes[i][0]) * (1.0f - kSlack))
            planes[i][0] /= stretch;
        XuiDevice_util_826370E8(dc.device, i, planes[i]);
    }
    SetClipConstants(dc.device);
}

void EndWide(DeviceContext& dc)
{
    for (uint32_t i = 0; dc.clipMask && i < 4; ++i)
        XuiDevice_util_826370E8(dc.device, i, dc.clipPlanes[i]);
    UpdateTransform(dc);
}
} // namespace

void XuiRender_SetCanvas(void* dc, const Matrix44& view, float width)
{
    if (!dc)
        return;
    DeviceContext& context = *ContextOf(dc);
    context.canvasView = view;
    context.canvasWidth = width;
    context.canvasLeft = width > 0.0f ? view.r[3].x : 0.0f;
}

namespace xui
{
DeviceContext* SharedContext()
{
    return s_sharedContext;
}

void SetVertexShader(DeviceContext& dc, int32_t mode)
{
    if (mode < kNoVertexShader || mode > kTexturedVertexShader)
        return;
    dc.vertexShader = mode;
    const Shaders& shaders = AllShaders();
    dc.device->vertexDeclaration = shaders.declarations[mode];
    dc.device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(dc.device, shaders.vertex[mode]);
}

void SetPixelShader(DeviceContext& dc, int32_t index)
{
    dc.pixelShader = index;
    if (index >= 0 && index <= kRadialPixelShader)
        D3DDevice_SetPixelShader(dc.device, AllShaders().pixel[index]);
}

void UpdateProjection(DeviceContext& dc)
{
    D3DViewport viewport;
    D3DDevice_GetViewport(dc.device, &viewport);
    const float projection[4][4] = {
        {2.0f / static_cast<float>(std::max(viewport.width, 1u)), 0.0f, 0.0f, -1.0f},
        {0.0f, -2.0f / static_cast<float>(std::max(viewport.height, 1u)), 0.0f, 1.0f},
        {0.0f, 0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 0.0f, 1.0f},
    };
    D3DDevice_SetVertexShaderConstantF(dc.device, kProjectionConstants, projection[0], 4, 0);
    UpdateTransform(dc);
    UpdateColour(dc);
}

void SetSamplerFlags(DeviceContext& dc, uint32_t flags)
{
    dc.samplerFlags = flags;
    D3DDevice_SetSamplerMinFilter(dc.device, 0, flags & 0x10 ? 0 : 1);
    D3DDevice_SetSamplerMagFilter(dc.device, 0, flags & 0x20 ? 0 : 1);
    uint32_t(&words)[6] = dc.device->fetchConstants[0];
    words[3] = (words[3] & 0xFE7FFFFFu) | (1u << 23); // linear between mip levels
    words[0] = (words[0] & 0xFFFF03FFu) | ((flags & 3u) << 10) | (((flags >> 2) & 3u) << 13);
}

void SetTexture(DeviceContext& dc, D3DTexture* texture)
{
    D3DDevice_SetTexture(dc.device, 0, texture, 0x80000000ull);
}

void SetRenderTarget(DeviceContext& dc, D3DSurface* surface, D3DSurface** old)
{
    if (old)
    {
        *old = dc.device->renderTarget;
        D3DResource_AddRef(*old);
    }
    D3DDevice_SetRenderTarget(dc.device, 0, surface);
    UpdateProjection(dc);
}

Matrix44 WorldViewProjection(const DeviceContext& dc)
{
    Matrix44 perspective = Matrix44_Scaling(1.0f, 1.0f, 1.0f);
    perspective.r[2].w = 0.001f;
    return Matrix44_Multiply(Matrix44_Multiply(dc.world, dc.view), perspective);
}

int32_t LoadTexture(DeviceContext& dc, const char16_t* name, XuiTextureInfo* info, XuiD3DTexture** texture)
{
    if (!dc.renderer->loader)
        return kXuiErrorFail;
    D3DTexture* loaded = nullptr;
    int32_t result = dc.renderer->loader(dc.device, name, info, &loaded);
    if (result >= 0)
    {
        *texture = WrapTexture(loaded);
        if (!*texture)
            result = kXuiErrorMemory;
    }
    D3DResource_Release(loaded);
    return result;
}

int32_t Draw(DeviceContext& dc, uint32_t type, uint32_t primitives, const void* vertices, uint32_t stride)
{
    struct Primitive
    {
        uint32_t type;
        uint32_t perPrimitive; // vertices
        uint32_t more;
    };
    constexpr Primitive kPrimitives[] = {{4, 3, 0}, {6, 1, 2}, {5, 1, 2}, {2, 2, 0}, {3, 1, 1}, {13, 4, 0}};
    if (type >= std::size(kPrimitives))
        return kXuiErrorArgument;
    const Primitive& primitive = kPrimitives[type];
    if (!primitives)
        return 0;
    const uint32_t count = primitives * primitive.perPrimitive + primitive.more;
    const bool isWide = CrossesCanvas(dc, static_cast<const uint8_t*>(vertices), count, stride);
    if (isWide)
        BeginWide(dc);
    D3DDevice_DrawVerticesUP(dc.device, primitive.type, count, vertices, stride);
    if (isWide)
        EndWide(dc);
    return 0;
}

void ColourOf(uint32_t argb, float (&out)[4])
{
    out[0] = static_cast<float>((argb >> 16) & 0xFF) / 255.0f;
    out[1] = static_cast<float>((argb >> 8) & 0xFF) / 255.0f;
    out[2] = static_cast<float>(argb & 0xFF) / 255.0f;
    out[3] = static_cast<float>(argb >> 24) / 255.0f;
}
} // namespace xui

// 0x82A549A8. XUI draws on the game's device and leaves presenting to it.
int32_t XuiRenderInitShared(D3DDevice* device, const D3DPresentParameters* parameters, XuiTextureLoader loader)
{
    if (!device || !parameters || !loader)
        return kXuiErrorArgument;
    auto* const renderer = new Renderer;
    ++render::ImplOf(device).references;
    renderer->device = device;
    renderer->loader = loader;
    renderer->parameters = *parameters;
    s_ready = true;
    ReleaseRenderer(s_renderer);
    s_renderer = renderer;
    return 0;
}

// 0x82A52D10
int32_t XuiRenderUninitShared()
{
    ReleaseRenderer(s_renderer);
    s_renderer = nullptr;
    return 0;
}

// 0x82A52E60
int32_t XuiRenderCreateDC(void** dc)
{
    if (!dc)
        return kXuiErrorArgument;
    *dc = nullptr;
    if (!s_renderer)
        return kXuiErrorUnexpected;
    auto* const made = new DeviceContext;
    made->world = Matrix44_Scaling(1.0f, 1.0f, 1.0f);
    made->view = made->world;
    made->renderer = s_renderer;
    made->device = s_renderer->device;
    ++s_renderer->references;
    if (!s_sharedContext)
    {
        s_sharedContext = made;
        ++made->references;
    }
    *dc = made;
    return 0;
}

// 0x82A52F10
void XuiRenderDestroyDC(void* dc)
{
    if (!dc)
        return;
    if (dc == s_sharedContext)
    {
        ReleaseContext(s_sharedContext);
        s_sharedContext = nullptr;
    }
    ReleaseContext(ContextOf(dc));
}

// 0x82A535B8
int32_t XuiRenderer_IsReady()
{
    return s_ready && s_renderer ? 1 : 0;
}

// 0x82A52960. Nothing in this build counts the frames.
int32_t XuiRender_Frame()
{
    return 0;
}

// 0x82A52FE8
int32_t XuiDC_GetD3DDevice(void* dc, D3DDevice** device)
{
    if (!dc || !device)
        return kXuiErrorArgument;
    *device = ContextOf(dc)->device;
    ++render::ImplOf(*device).references;
    return 0;
}

// 0x82A52DF8
int32_t XuiRenderGetBackBufferSize(void* dc, uint32_t* width, uint32_t* height)
{
    if (!dc)
        return kXuiErrorArgument;
    const D3DPresentParameters& parameters = ContextOf(dc)->renderer->parameters;
    if (width)
        *width = parameters.backBufferWidth;
    if (height)
        *height = parameters.backBufferHeight;
    return 0;
}

// 0x821CB380
int32_t Game_util_821CB380(void* object, uint32_t)
{
    return object ? Begin(*ContextOf(object), 0) : kXuiErrorArgument;
}

// 0x82A52DA8
int32_t CXuiModule_RenderWithoutPresent_helper_82A52DA8(void* dc, uint32_t)
{
    return dc ? Begin(*ContextOf(dc), 1) : kXuiErrorArgument;
}

// 0x82A52DD0
int32_t CXuiModule_util(void* object)
{
    if (!object)
        return kXuiErrorArgument;
    DeviceContext& dc = *ContextOf(object);
    const int32_t result = dc.begun == 1 ? 0 : kXuiErrorUnexpected;
    if (!result)
    {
        dc.begun = 0;
        dc.clearColour = 0;
    }
    for (uint32_t i = 0; i < 3; ++i)
        D3DDevice_SetTexture(dc.device, i, nullptr, 0x80000000ull >> i);
    D3DDevice_SetPixelShader(dc.device, nullptr);
    D3DDevice_SetVertexShader(dc.device, nullptr);
    dc.device->vertexDeclaration = nullptr;
    dc.device->dirtyStates |= 0x80000;
    dc.vertexShader = kNoVertexShader;
    dc.pixelShader = kNoPixelShader;
    return result;
}

// 0x82A52E38
int32_t CXuiModule_Render_helper_82A52E38(void* dc)
{
    return dc ? 0 : kXuiErrorArgument;
}

// 0x82A52FA0
int32_t XuiElement_util_82A52FA0(void* dc)
{
    if (!dc)
        return kXuiErrorArgument;
    Reset(*ContextOf(dc));
    return 0;
}

// 0x82A53540
int32_t XuiElement_util_helper_82A53540(void* dc, D3DViewport* viewport)
{
    if (!dc)
        return kXuiErrorArgument;
    D3DDevice_GetViewport(ContextOf(dc)->device, viewport);
    return 0;
}

// 0x8223FA80
int32_t ComObject_CallVf21(void* dc, const Matrix44* matrix)
{
    if (!dc)
        return kXuiErrorArgument;
    ContextOf(dc)->world = *matrix;
    if (ContextOf(dc)->begun)
        UpdateTransform(*ContextOf(dc));
    return 0;
}

// 0x82A52CC0
int32_t XuiElement_util_82A52CC0(void* dc, Matrix44* matrix)
{
    if (!dc)
        return kXuiErrorArgument;
    *matrix = ContextOf(dc)->world;
    return 0;
}

// 0x821D55E8
int32_t ComObject_CallVf23(void* object, const Matrix44* matrix)
{
    if (!object)
        return kXuiErrorArgument;
    ContextOf(object)->view = *matrix;
    if (ContextOf(object)->begun)
        UpdateTransform(*ContextOf(object));
    return 0;
}

// 0x8225CD60
int32_t ComObject_CallVf24(void* object, Matrix44* matrix)
{
    if (!object)
        return kXuiErrorArgument;
    *matrix = ContextOf(object)->view;
    return 0;
}

// 0x8222AFD0
int32_t ComObject_CallVf31(void* dc, uint32_t colour)
{
    if (!dc)
        return kXuiErrorArgument;
    ContextOf(dc)->colour = colour;
    if (ContextOf(dc)->begun)
        UpdateColour(*ContextOf(dc));
    return 0;
}

// 0x8222B0B8
int32_t ComObject_CallVf32(void* dc, int32_t blendMode)
{
    if (!dc)
        return kXuiErrorArgument;
    ContextOf(dc)->blendMode = blendMode;
    UpdateBlend(*ContextOf(dc));
    return 0;
}

// 0x8222B090
int32_t ComObject_CallVf33(void* dc, uint32_t writeFlags)
{
    if (!dc)
        return kXuiErrorArgument;
    ContextOf(dc)->writeFlags = writeFlags;
    UpdateWriteFlags(*ContextOf(dc));
    return 0;
}

// 0x82A53550
void XuiElement_util_82A53550(void* dc, int32_t* blendMode, uint32_t* colour, uint32_t* writeFlags)
{
    if (!dc)
        return;
    const DeviceContext& context = *ContextOf(dc);
    *blendMode = context.blendMode;
    *colour = context.colour;
    *writeFlags = context.writeFlags;
}

// 0x82A535E8
int32_t XuiElement_shared_82A535E8(void* dc, const float* planes)
{
    if (!dc)
        return kXuiErrorArgument;
    DeviceContext& context = *ContextOf(dc);
    context.clipMask = planes ? (1u << kClipPlanes) - 1 : 0;
    if (planes)
    {
        std::copy_n(planes, 4 * kClipPlanes, context.clipPlanes[0]);
        for (uint32_t i = 0; i < kClipPlanes; ++i)
            XuiDevice_util_826370E8(context.device, i, context.clipPlanes[i]);
    }
    Common_util_8225D188(context.device, context.clipMask);
    SetClipConstants(context.device);
    return 0;
}

// 0x82A53610
int32_t XuiElement_util_helper_82A53610(void* dc, float* planes, uint32_t* mask)
{
    if (!dc)
        return kXuiErrorArgument;
    const DeviceContext& context = *ContextOf(dc);
    std::copy_n(context.clipPlanes[0], 4 * kClipPlanes, planes);
    *mask = context.clipMask;
    return 0;
}

// 0x82A53168
int32_t XuiHtmlElement_util_82A53168(void* dc, uint32_t colour)
{
    if (!dc)
        return kXuiErrorArgument;
    ContextOf(dc)->shadowColour = colour;
    return 0;
}

// 0x82A530F8
int32_t XuiHtmlElement_util_82A530F8(void* dc, void* font)
{
    if (!dc || !font)
        return kXuiErrorArgument;
    ContextOf(dc)->font = font;
    SetSamplerFlags(*ContextOf(dc), 0);
    return 0;
}

// 0x82A53530
float Common_util_82A53530(void*)
{
    return 0.5f;
}

// 0x821DA660
int32_t ComObject_CallVf10(void* dc, const float* rect)
{
    if (!dc || !rect)
        return kXuiErrorArgument;
    SetVertexShader(*ContextOf(dc), kFillVertexShader);
    const float left = rect[0], top = rect[1], right = rect[2], bottom = rect[3];
    const float vertices[6][2] = {{left, top},  {right, top},    {right, bottom},
                                  {left, top},  {right, bottom}, {left, bottom}};
    return Draw(*ContextOf(dc), 0, 2, vertices, sizeof(vertices[0]));
}

// 0x82A534C8
int32_t Common_util_82A534C8(void* dc, uint32_t type, uint32_t primitives, const XuiTexturedVertex* vertices, uint32_t)
{
    if (!dc || !vertices)
        return kXuiErrorArgument;
    SetVertexShader(*ContextOf(dc), kTexturedVertexShader);
    return Draw(*ContextOf(dc), type, primitives, vertices, sizeof(XuiTexturedVertex));
}
