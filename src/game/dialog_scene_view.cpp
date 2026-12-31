#include <cstdint>

#include "core/math.h"
#include "core/memory.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/engine.h"
#include "game/entity_math.h"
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
void SetStencilByte(D3DDevice* device, uint32_t index, uint8_t value)
{
    const uint32_t shift = (3 - index) * 8;
    device->stencilMasks = (device->stencilMasks & ~(0xFFu << shift)) | (static_cast<uint32_t>(value) << shift);
    device->dirtyStates |= 0x10000000;
}

// The XMLoadColor of a 0xRRGGBBAA colour.
Vec4 ColourToVec4(uint32_t colour)
{
    Vec4 loaded;
    Color_UnpackArgb(colour, &loaded.x);
    return loaded;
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
    message.tintPulse = 0.0f;
    message.drawFlags = 3;
    return message;
}
} // namespace

// 0x823B5600. Draws the view's model into its texture, turned by angles about its centre, in the 4 then 8 passes;
// with drawsSilhouette set it draws under a changed device state, then covers the screen with "solidconstant" black.
void DialogSceneView_DrawModel(void*, void* data)
{
    auto* const view = static_cast<DialogSceneView*>(data);
    GameWorld* const world = g_uiWorld;
    DrawContext* const context = g_drawContexts[0];
    ModelInstance* const model = view->model;
    if (!model)
        return;
    DrawContext_SetView(context, &view->view);
    DrawContext_SetProjection(context, &view->projection);
    DrawContext_SetFixedLights(context, &view->lightDirection);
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
    ModelObjectState_UpdateShownObjects(&model->objectState, 0);
    ModelObjectState_SelectLods(&model->objectState, 0, Matrix4_GetIdentity(), Matrix4_GetIdentity(), kDrawScale, 0, 0);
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
        SetStencilByte(device, 3, 1);
        SetStencilByte(device, 2, 1);
        SetStencilByte(device, 1, 1);
    }
    RenderFrameMessage message = MakeMessage(context, 4, world->frameIndex, colour);
    DrawContext_PrepareForMode(nullptr, context, 4);
    ModelInstance_Draw(model, &message, &placement, 1, 0, -1);
    message = MakeMessage(context, 8, world->frameIndex, colour);
    DrawContext_PrepareForMode(nullptr, context, 8);
    ModelInstance_Draw(model, &message, &placement, 1, 0, -1);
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
    DrawContext_SetOwnLights(context, 0, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                                nullptr);
}

// 0x823B5160. A view of the model for the dynamic texture, which it then draws into through the callback.
DialogSceneView* DialogSceneView_Create(XuiClassDynamicTexture* target, ModelInstance* model, const float* offset,
                                      float radius, const Vec4* unused, const Vec4* center)
{
    auto* const view = static_cast<DialogSceneView*>(Mem_Alloc(sizeof(DialogSceneView)));
    view->target = target;
    if (model)
        DialogSceneView_SetModel(view, model, offset, unused, center, radius);
    else
        view->model = nullptr;
    view->hasTint = 0;
    view->drawsSilhouette = 0;
    view->tint = 0xFFFFFFFF;
    view->colour = 0xFFFFFFFF;
    target->draw = DialogSceneView_DrawModel;
    target->drawData = view;
    target->cullMode = 2;
    return view;
}
