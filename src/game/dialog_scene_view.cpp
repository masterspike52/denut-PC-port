#include <cstdint>

#include "core/math.h"
#include "core/memory.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/engine.h"
#include "game/global_shaders.h"
#include "game/ingame_view.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/d3d.h"

namespace
{
constexpr float kDrawScale = 10.0f; // flt_821089C0

// The Xbox writes one byte of stencilMasks, counted from the high end, then dirties it.
void Set2900Byte(D3DDevice* device, uint32_t index, uint8_t value)
{
    const uint32_t shift = (3 - index) * 8;
    device->stencilMasks = (device->stencilMasks & ~(0xFFu << shift)) | (static_cast<uint32_t>(value) << shift);
    device->dirtyStates |= 0x10000000;
}

// XMLoadColor: an ARGB colour as (r, g, b, a) from 0 to 1.
Vec4 ColourToVec4(uint32_t colour)
{
    return Vec4{static_cast<float>((colour >> 16) & 0xFF) / 255.0f, static_cast<float>((colour >> 8) & 0xFF) / 255.0f,
                static_cast<float>(colour & 0xFF) / 255.0f, static_cast<float>(colour >> 24) / 255.0f};
}

Matrix44 Translation(float x, float y, float z)
{
    return Matrix44{{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {x, y, z, 1.0f}}};
}

RenderFrameMessage MakeMessage(DrawContext* context, int32_t mode, uint32_t frame, const Vec4& colour)
{
    RenderFrameMessage message{};
    message.drawContext = context;
    message.drawMode = mode;
    message.boneSlot = frame;
    message.viewport = 0;
    message.color = colour;
    message.skipsAttachments = 0;
    message.unk24 = 0.0f;
    message.drawFlags = 3;
    return message;
}
} // namespace

// 0x823B5600. Draws the view's model into its texture, turned by angles about its centre, in the 4 then 8 passes;
// with drawsSilhouette set it draws under a changed device state, then covers the screen with "solidconstant" black.
void Common_util_callback_823B5600(void*, void* data)
{
    auto* const view = static_cast<DialogSceneView*>(data);
    GameWorld* const world = g_uiWorld;
    DrawContext* const context = g_drawContexts[0];
    ModelInstance* const model = view->model;
    if (!model)
        return;
    Common_util_82200498(context, &view->view);
    Common_util_82239C18(context, &view->projection);
    Class82159308_util_824A0F50(context, &view->lightDirection);
    float s0, c0, s1, c1, s2, c2;
    Math_SinCos(view->angles[0], &s0, &c0);
    Math_SinCos(view->angles[1], &s1, &c1);
    Math_SinCos(view->angles[2], &s2, &c2);
    const Matrix44 rotation{{{s1 * s0 * s2 + c2 * c1, s2 * c0, s2 * c1 * s0 - c2 * s1, 0.0f},
                             {s1 * s0 * c2 - s2 * c1, c2 * c0, s2 * s1 + c2 * c1 * s0, 0.0f},
                             {s1 * c0, -s0, c1 * c0, 0.0f},
                             {0.0f, 0.0f, 0.0f, 1.0f}}};
    const Vec4& centre = view->centre;
    const Matrix44 placement =
        Matrix44_Multiply(Matrix44_Multiply(Translation(-centre.x, -centre.y, -centre.z), rotation),
                          Translation(centre.x, centre.y, centre.z));
    World_util_822E8338(&model->objectState, 0);
    Class82159308_util(&model->objectState, 0, Matrix4_GetIdentity(), Matrix4_GetIdentity(), kDrawScale, 0, 0);
    if (view->hasTint)
    {
        const Vec4 tint = ColourToVec4(view->tint);
        RenderGraphInstance_SetTint(model->renderGraph, 0, tint.x, tint.y, tint.z);
    }
    const Vec4 colour = ColourToVec4(view->colour);
    if (view->drawsSilhouette)
    {
        D3DDevice* const device = g_device;
        device->stencilEnabled = 1;
        device->depthStencil = (device->depthStencil & ~1u) | (device->depthStencilSurface ? 1u : 0u);
        device->dirtyStates |= 0x20800;
        device->depthStencil |= 0x700;
        device->dirtyStates |= 0x800;
        device->depthStencil = (device->depthStencil & ~0x1C000u) | 0x8000u;
        device->dirtyStates |= 0x800;
        Set2900Byte(device, 3, 1);
        Set2900Byte(device, 2, 1);
        Set2900Byte(device, 1, 1);
    }
    RenderFrameMessage message = MakeMessage(context, 4, world->frameIndex, colour);
    Common_util_82373EB8(nullptr, context, 4);
    Common_util_822E4EE0(model, &message, &placement, 1, 0, -1);
    message = MakeMessage(context, 8, world->frameIndex, colour);
    Common_util_82373EB8(nullptr, context, 8);
    Common_util_822E4EE0(model, &message, &placement, 1, 0, -1);
    if (view->drawsSilhouette)
    {
        D3DDevice* const device = g_device;
        device->depthStencil = (device->depthStencil & ~0x700u) | 0x200u;
        device->dirtyStates |= 0x800;
        device->pixelConstant0[0] = 0.0f;
        device->pixelConstant0[1] = 0.0f;
        device->pixelConstant0[2] = 0.0f;
        device->pixelConstant0[3] = 1.0f;
        device->dirtyPixelConstants |= 1ull << 63;
        D3DDevice_SetVertexShader(device, g_vertexShaders[0]);
        D3DDevice_SetPixelShader(device, g_solidConstantPixelShader);
        Render_DrawFullscreenTriangleUnitUV(g_displaySettings.width, g_displaySettings.height, device);
        device->stencilEnabled = 0;
        device->depthStencil &= ~1u;
        device->dirtyStates |= 0x20800;
        device->depthStencil |= 0x700;
        device->dirtyStates |= 0x800;
    }
    Class82159308_util_823743A0(context, 0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                                nullptr);
}

// 0x823B5160. A view of the model for the dynamic texture, which it then draws into through the callback.
DialogSceneView* Common_util_823B5160(DialogSceneView_A0* target, ModelInstance* model, const float* offset,
                                      float radius, const Vec4* unused, const Vec4* center)
{
    auto* const view = static_cast<DialogSceneView*>(Mem_Alloc(sizeof(DialogSceneView)));
    view->target = target;
    if (model)
        WorldHook4_util_823B5200(view, model, offset, unused, center, radius);
    else
        view->model = nullptr;
    view->hasTint = 0;
    view->drawsSilhouette = 0;
    view->tint = 0xFFFFFFFF;
    view->colour = 0xFFFFFFFF;
    target->draw = Common_util_callback_823B5600;
    target->drawData = view;
    target->cullMode = 2;
    return view;
}
