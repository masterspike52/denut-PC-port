#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <string_view>

#include "game/display.h"
#include "game/ingame_scenes.h"
#include "xui/controls.h"
#include "xui/core.h"
#include "xui/object.h"

namespace
{
thread_local int32_t g_loading = 0; // dword_82D83060's value for the thread

void* OuterOf(const XuiElementData* element)
{
    return element ? XuiGetOuter(element->object) : nullptr;
}

bool IsEffect(void* object)
{
    return XuiGetClassObject(XuiGetOuter(object), g_xuiEffectClass) != nullptr;
}

void InitSize(XuiMessage* message, uint32_t id, XuiSizeData* data, float oldWidth, float oldHeight, float width,
              float height)
{
    XuiObject_XuiMessage_82A661E0(message, id);
    XuiObject_XuiMessageSetData(message, data, sizeof(*data));
    *data = {oldWidth, oldHeight, width, height};
}

// XuiElement_SetBounds with the Xbox's mask: 1 sets the width and 2 the height.
int32_t SetBounds(XuiElementData* element, float width, float height, uint32_t mask)
{
    width = std::max(width, 0.0f);
    height = std::max(height, 0.0f);
    const XuiElementData* const parent = element->parent;
    if (parent && (parent->flags & kElementScalesChildren) != 0)
    {
        if ((element->anchor & (kAnchorLeft | kAnchorRight)) == (kAnchorLeft | kAnchorRight))
            width *= parent->width / parent->baseWidth;
        if ((element->anchor & (kAnchorTop | kAnchorBottom)) == (kAnchorTop | kAnchorBottom))
            height *= parent->height / parent->baseHeight;
    }
    const bool layingOut = (element->flags & kElementLayingOut) != 0;
    element->flags |= kElementLayingOut;
    if ((mask & 1) == 0)
        width = element->width;
    if ((mask & 2) == 0)
        height = element->height;

    XuiMessage message;
    XuiSizeData size;
    InitSize(&message, kXmSize, &size, element->width, element->height, width, height);
    element->width = width;
    element->height = height;
    XuiSendMessage(OuterOf(element), &message);
    if (!layingOut)
        element->flags &= ~kElementLayingOut;
    if (element->firstChild)
    {
        InitSize(&message, kXm8, &size, element->width, element->height, width, height);
        XuiSendMessage(OuterOf(element->firstChild), &message);
    }
    XuiObject_XuiMessage_82A661E0(&message, kXm2061);
    return XuiSendMessage(OuterOf(element), &message);
}

// 0x82A2D7A8
int32_t SetScale(XuiElementData* element, const float* scale)
{
    const uint32_t anchor = element->anchor;
    const bool leftRight = (anchor & (kAnchorLeft | kAnchorRight)) == (kAnchorLeft | kAnchorRight);
    const bool topBottom = (anchor & (kAnchorTop | kAnchorBottom)) == (kAnchorTop | kAnchorBottom);
    const bool layingOut = (element->flags & kElementLayingOut) != 0;
    if (layingOut || !leftRight || (anchor & kAnchorScaleX) == 0)
        element->scale[0] = scale[0];
    if (layingOut || !topBottom || (anchor & kAnchorScaleY) == 0)
        element->scale[1] = scale[1];
    element->scale[2] = scale[2];
    const XuiElementData* const parent = element->parent;
    if (parent && !layingOut && (parent->flags & kElementScalesChildren) != 0)
    {
        if (leftRight)
            element->scale[0] *= parent->baseWidth / parent->width;
        if (topBottom)
            element->scale[1] *= parent->baseHeight / parent->height;
    }
    element->flags |= kElementMoved;
    return kXuiOk;
}

// Finds the child's instance. It can't be the element or one of its parents, or have a parent already.
int32_t CheckNewChild(const XuiElementData* element, void* child, XuiElementData** out)
{
    *out = XuiElement_FromHandle(child);
    if (!*out)
        return kXuiErrorNoObject;
    for (const XuiElementData* above = element; above; above = above->parent)
    {
        if (above == *out)
            return kXuiErrorArgument;
    }
    return (*out)->parent ? kXuiErrorArgument : kXuiOk;
}

// 0x82A2D8A0
int32_t AppendEffect(XuiElementData* element, XuiElementData* effect)
{
    if (effect->parent)
        return kXuiErrorArgument;
    XuiElementData* last = element->firstEffect;
    while (last && last->next)
        last = last->next;
    if (last)
        last->next = effect;
    else
        element->firstEffect = effect;
    effect->previous = last;
    effect->next = nullptr;
    effect->parent = element;
    element->flags |= kElementRedraw;
    return kXuiOk;
}

int32_t FinishInsert(XuiElementData* element, XuiElementData* child)
{
    child->parent = element;
    child->flags |= kElementMoved;
    XuiElement_CacheLayout(child, child->width, child->height);
    XuiMessage message;
    void* added;
    XuiObject_XuiMessage_82A661E0(&message, kXmChildAdded);
    XuiObject_XuiMessageSetData(&message, &added, sizeof(added));
    added = OuterOf(child);
    int32_t result = XuiSendMessage(OuterOf(element), &message);
    if (result >= 0 && !KeTlsGetValue_wrapper())
        result = XuiElementNotifyAttached(OuterOf(child), 1, nullptr, OuterOf(element));
    if (result < 0)
        XuiElementData_Unlink(child, 0);
    return result;
}

// 0x82A3C0D8
int32_t InsertChildAt(XuiElementData* element, void* childObject, void* previousObject, void* nextObject)
{
    XuiElementData* child;
    const int32_t result = CheckNewChild(element, childObject, &child);
    if (result < 0)
        return result;
    XuiElementData* const previous = XuiElement_FromHandle(previousObject);
    XuiElementData* const next = XuiElement_FromHandle(nextObject);
    if ((previousObject && !previous) || (nextObject && !next))
        return kXuiErrorNoObject;
    if ((previous && previous->parent != element) || (next && next->parent != element))
        return kXuiErrorArgument;
    child->next = nullptr;
    child->previous = nullptr;

    if (IsEffect(childObject))
    {
        child->parent = element;
        child->previous = previous;
        child->next = next;
        if (previous)
            previous->next = child;
        if (next)
            next->previous = child;
        if (!previous)
            element->firstEffect = child;
        element->flags |= kElementRedraw;
        return kXuiOk;
    }
    if (!previous)
    {
        child->next = element->firstChild;
        if (element->firstChild)
            element->firstChild->previous = child;
        else
            element->lastChild = child;
        element->firstChild = child;
    }
    else if (!next)
    {
        child->previous = element->lastChild;
        element->lastChild->next = child;
        element->lastChild = child;
    }
    else
    {
        child->previous = previous;
        child->next = next;
        previous->next = child;
        next->previous = child;
    }
    return FinishInsert(element, child);
}

// 0x82A26688
int32_t InitTree(void* object, void* parent, void* initData)
{
    XuiMessage message;
    XuiParentChangedData changed;
    XuiObject_XuiMessage_82A661E0(&message, kXmParentChanged);
    XuiObject_XuiMessageSetData(&message, &changed, sizeof(changed));
    changed = {1, nullptr, parent};
    int32_t result = XuiSendMessage(object, &message);
    if (result < 0 && result != kXuiErrorNoFrames)
        return result;
    void* child = nullptr;
    XuiElementGetFirstChild(object, &child);
    while (child)
    {
        result = InitTree(child, object, nullptr);
        if (result >= 0)
            result = XuiElementGetNext(child, &child);
        if (result < 0)
            return result;
    }
    void* data;
    XuiObject_XuiMessage_82A661E0(&message, kXmInit);
    XuiObject_XuiMessageSetData(&message, &data, sizeof(data));
    data = initData;
    return XuiSendMessage(object, &message);
}

// Matrices.
Matrix44 Translation(float x, float y, float z)
{
    Matrix44 matrix = Matrix44_Scaling(1.0f, 1.0f, 1.0f);
    matrix.r[3] = {x, y, z, 1.0f};
    return matrix;
}

// 0x82A56758, D3DXVec3TransformCoord without the z.
void TransformPoint(float* point, const Matrix44& m)
{
    const float x = point[0] * m.r[0].x + point[1] * m.r[1].x + m.r[3].x;
    const float y = point[0] * m.r[0].y + point[1] * m.r[1].y + m.r[3].y;
    const float w = point[0] * m.r[0].w + point[1] * m.r[1].w + m.r[3].w;
    const float scale = w != 0.0f ? 1.0f / w : 1.0f;
    point[0] = x * scale;
    point[1] = y * scale;
}

// 0x82A30D38
int32_t HitTest(XuiElementData* element, XuiMessage* message)
{
    auto* const data = static_cast<XuiHitTestData*>(message->payload);
    message->isHandled = 1;
    data->isInside = 0;
    if ((element->flags & kElementShown) == 0)
        return kXuiOk;
    float width = 0.0f;
    float height = 0.0f;
    XuiElementGetBounds(element->object, &width, &height);
    XuiElement_PrepareRender(element);
    float point[2] = {static_cast<float>(data->x), static_cast<float>(data->y)};
    TransformPoint(point, Matrix_Inverse(element->worldMatrix));
    data->isInside = point[0] >= -1.0f && point[0] <= width + 1.0f && point[1] >= -1.0f && point[1] <= height + 1.0f;
    return kXuiOk;
}
} // namespace

struct XuiClipPlanes // the clipping an element replaced
{
    uint32_t mask;
    float planes[16];
};

namespace
{
// Drawing.
void SetClipping(XuiElementData* element, void* dc, XuiRenderSavedState* saved)
{
    D3DViewport viewport;
    XuiElement_util_helper_82A53540(dc, &viewport);
    Matrix44 screen = Matrix44_Scaling(2.0f / static_cast<float>(viewport.width),
                                       -2.0f / static_cast<float>(viewport.height),
                                       1.0f / (viewport.maxZ - viewport.minZ));
    screen.r[3] = {-1.0f, 1.0f, 0.0f, 1.0f};
    Matrix44 depth = Matrix44_Scaling(1.0f, 1.0f, 1.0f);
    depth.r[2].w = 0.001f;
    Matrix44 view;
    ComObject_CallVf24(dc, &view);
    const Matrix44 toClip =
        Matrix44_Multiply(Matrix44_Multiply(Matrix44_Multiply(element->worldMatrix, view), depth), screen);

    auto* const clip = static_cast<XuiClipPlanes*>(XuiAlloc(sizeof(XuiClipPlanes)));
    if (!clip)
        return;
    clip->mask = 0;
    float corners[4][2] = {{-0.5f, -0.5f},
                           {element->width, -0.5f},
                           {element->width, element->height},
                           {-0.5f, element->height}};
    for (float* const corner : corners)
        TransformPoint(corner, toClip);
    // Each side as the plane through its first corner: left, top, right and bottom.
    constexpr int kSides[4][3] = {{3, 0, 0}, {0, 1, 0}, {1, 2, 1}, {2, 3, 2}};
    float planes[16];
    for (int i = 0; i < 4; ++i)
    {
        const float* const from = corners[kSides[i][0]];
        const float* const to = corners[kSides[i][1]];
        const float* const point = corners[kSides[i][2]];
        float* const plane = &planes[i * 4];
        plane[0] = to[1] - from[1];
        plane[1] = -(to[0] - from[0]);
        plane[2] = 0.0f;
        plane[3] = -(plane[0] * point[0] + plane[1] * point[1]);
    }
    XuiElement_util_helper_82A53610(dc, clip->planes, &clip->mask);
    XuiElement_shared_82A535E8(dc, planes);
    saved->clipPlanes = clip;
}

// 0x8222A950
void BeginDrawing(XuiElementData* element, XuiRenderData* data, XuiRenderSavedState* saved)
{
    void* const dc = data->deviceContext;
    const auto colour = static_cast<uint32_t>(data->colour);
    *saved = {colour, data->blendMode, static_cast<uint32_t>(data->colourWriteMask), nullptr};
    const float alpha = std::clamp(static_cast<float>(colour >> 24) * element->opacity, 0.0f, 255.0f);
    const uint32_t faded = (colour & 0x00FFFFFF) | static_cast<uint32_t>(alpha + 0.5f) << 24;
    data->colour = static_cast<int32_t>(faded);
    ComObject_CallVf31(dc, faded);
    if (element->blendMode)
    {
        data->blendMode = static_cast<int32_t>(element->blendMode);
        ComObject_CallVf32(dc, data->blendMode);
    }
    if (const uint32_t channels = (element->flags >> kElementColorWriteShift) & 0xF)
    {
        data->colourWriteMask = static_cast<int32_t>(channels);
        ComObject_CallVf33(dc, channels);
    }
    if ((element->flags & kElementMoved) != 0)
        XuiElement_PrepareRender(element);
    if ((element->flags & kElementClipChildren) != 0)
        SetClipping(element, dc, saved);
}

// 0x8222AFF8
void EndDrawing(XuiRenderData* data, XuiRenderSavedState* saved)
{
    void* const dc = data->deviceContext;
    data->colour = static_cast<int32_t>(saved->colour);
    data->blendMode = saved->blendMode;
    data->colourWriteMask = static_cast<int32_t>(saved->channels);
    ComObject_CallVf32(dc, saved->blendMode);
    ComObject_CallVf33(dc, saved->channels);
    ComObject_CallVf31(dc, saved->colour);
    if (saved->clipPlanes)
    {
        XuiElement_shared_82A535E8(dc, saved->clipPlanes->mask ? saved->clipPlanes->planes : nullptr);
        XuiFree(saved->clipPlanes);
        saved->clipPlanes = nullptr;
    }
}

// 0x8222A1D0
void RenderChildren(XuiElementData* element, XuiRenderData* data, uint32_t id)
{
    if ((element->flags & kElementMoved) != 0)
        XuiElement_PrepareRender(element);
    XuiMessage message;
    XuiObject_XuiMessage_82A661E0(&message, id);
    message.dataSize = sizeof(*data);
    message.payload = data;
    for (XuiElementData* child = element->firstChild; child;)
    {
        XuiElementData* const next = child->next;
        const bool visible = child->opacity != 0.0f || (child->blendMode != 1 && (child->blendMode != 0 || data->blendMode != 1));
        if ((child->flags & kElementShown) != 0 && visible)
            XuiSendMessage_NoCheck(child->object, &message);
        child = next;
    }
}

struct DeferredElement // one that's drawn on top of its canvas, and how it was to be drawn in its place; dword_82DAA858
{
    void* element;
    bool pending;
    int32_t blend;
    uint32_t colour;
    uint32_t channels;
    Matrix44 transform;
    Matrix44 view;
    XuiRenderData data;
};
std::vector<DeferredElement> g_deferred;

void ReadState(void* dc, DeferredElement* state)
{
    XuiElement_util_82A53550(dc, &state->blend, &state->colour, &state->channels);
    XuiElement_util_82A52CC0(dc, &state->transform);
    ComObject_CallVf24(dc, &state->view);
}

void WriteState(void* dc, const DeferredElement& state)
{
    ComObject_CallVf32(dc, state.blend);
    ComObject_CallVf31(dc, state.colour);
    ComObject_CallVf33(dc, state.channels);
    ComObject_CallVf21(dc, &state.transform);
    ComObject_CallVf23(dc, &state.view);
}

// 0x82A30900
void DrawDeferred(const XuiElementData* root, void* dc)
{
    DeferredElement before{};
    bool drawn = false;
    for (size_t i = 0; i < g_deferred.size(); ++i)
    {
        const DeferredElement entry = g_deferred[i];
        if (!entry.pending || !XuiElementIsDescendant_thunk(root->object, entry.element))
            continue;
        if (!drawn)
            ReadState(dc, &before);
        drawn = true;
        WriteState(dc, entry);
        XuiMessage message;
        XuiRenderData data;
        XuiMsgInit_XM_0(&message, &data, dc, static_cast<uint32_t>(entry.data.colour), entry.data.blendMode);
        data.renderFlags |= 1;
        XuiSendMessage(entry.element, &message);
        if (i < g_deferred.size() && g_deferred[i].element == entry.element)
            g_deferred[i].pending = false;
    }
    if (drawn)
        WriteState(dc, before);
}

// 0x82A3B9C0. The element's effects would run on the texture afterwards, but no file has any.
void DrawToTexture(XuiElementData* element, XuiRenderData* data)
{
    void* const dc = data->deviceContext;
    const auto width = static_cast<int32_t>(std::ceil(element->width));
    const auto height = static_cast<int32_t>(std::ceil(element->height));
    const int32_t result = element->renderTarget ? XuiElement_shared_82A58088(dc, element->renderTarget, width, height)
                                          : XuiElement_OnMessage1_helper_82A5A5C8(dc, &element->renderTarget, width, height);
    if (result < 0 || XuiElement_OnMessage1_helper_82A58248(dc, element->renderTarget) < 0)
        return;
    XuiElement_PrepareRender(element);
    const Matrix44 whole = element->worldMatrix;
    Matrix44 view;
    ComObject_CallVf24(dc, &view);
    const float scale = Layout_PixelsPerUnit();
    const Matrix44 toTexture = Matrix44_Multiply(Matrix_Inverse(whole), Matrix44_Scaling(scale, scale, 1.0f));
    ComObject_CallVf23(dc, &toTexture);
    XuiRenderSavedState saved;
    BeginDrawing(element, data, &saved);
    RenderChildren(element, data, kXmRender);
    EndDrawing(data, &saved);
    XuiElement_OnMessage1_helper_82A583A8(dc, element->renderTarget);
    ComObject_CallVf23(dc, &view);
    ComObject_CallVf21(dc, &whole);
    XuiElement_util_82A52FA0(dc);
}

// 0x82A3BD58
int32_t PreRender(XuiElementData* element, XuiMessage* message)
{
    message->isHandled = 1;
    element->flags |= kElementDrawnToTexture;
    if (element->firstChild)
    {
        auto* const data = static_cast<XuiRenderData*>(message->payload);
        RenderChildren(element, data, kXmPreRender);
        if ((element->flags & kElementEnableEffects) != 0)
            DrawToTexture(element, data);
    }
    return kXuiOk;
}

// 0x8222A8B0
int32_t Render(XuiElementData* element, XuiMessage* message)
{
    message->isHandled = 1;
    if (!element->firstChild)
        return kXuiOk;
    auto* const data = static_cast<XuiRenderData*>(message->payload);
    XuiRenderSavedState saved;
    BeginDrawing(element, data, &saved);
    if ((element->flags & kElementEnableEffects) != 0)
    {
        element->flags &= ~kElementDrawnToTexture;
        if (data->deviceContext && element->renderTarget)
        {
            ComObject_CallVf21(data->deviceContext, &element->worldMatrix);
            XuiElement_Render_helper_82A584A8(data->deviceContext, element->renderTarget);
        }
    }
    else
    {
        RenderChildren(element, data, kXmRender);
    }
    EndDrawing(data, &saved);
    if (!element->parent)
        DrawDeferred(element, data->deviceContext);
    return kXuiOk;
}

// Gives away the focus of what's in the element, as it's no longer to have any.
void MoveFocusOut(XuiElementData* element)
{
    while (void* const inside = XuiElementGetFocusInside(element->object))
    {
        const uint8_t user = XuiElementGetFocusUser(inside);
        XuiMessage message;
        XuiNavigateData data;
        XuiMsgInit_XM_2048(&message, &data, 0, OuterOf(element));
        XuiSendMessage(OuterOf(element), &message);
        j_XuiElementSetUserFocus(message.isHandled && !data.isStopped ? data.target : nullptr, user);
    }
}

void SetFocusRecursion(XuiElementData* element, bool disable)
{
    if (disable)
    {
        element->flags |= kElementNoFocusRecursion;
        MoveFocusOut(element);
    }
    else
    {
        element->flags &= ~kElementNoFocusRecursion;
    }
}

void OnDestroy(XuiElementData* element)
{
    if (XuiElementHasFocus(element->object))
        j_XuiElementSetUserFocus(nullptr, XuiElementGetFocusUser(element->object));
    XuiFocus_Forget(element->object);
    XuiElementData_SetTimeline(element, nullptr);
    XuiElementData_Unlink(element, 1);
    for (XuiElementData* const* const first : {&element->firstChild, &element->firstEffect})
    {
        while (XuiElementData* const child = *first)
        {
            void* const object = child->object;
            XuiDestroyObject(object);
            // One whose own message handler won't let it go is only taken from the tree.
            if (*first == child)
                XuiElementData_Unlink(child, 1);
        }
    }
}

// Property setters; the object is the element's own handle.
template <typename Set>
int32_t SetValue(void* object, const XUIElementPropVal* value, uint32_t type, Set set)
{
    XuiElementData* const element = XuiElement_FromHandle(object);
    if (!element)
        return kXuiErrorNoElement;
    if (value->type != type)
        return kXuiErrorArgument;
    set(element);
    return kXuiOk;
}

// 0x82A1CC18
int32_t XuiElement_SetWidth(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue(object, value, kXuiValueFloat, [value](XuiElementData* element) {
        const float width = std::max(XuiValue_Float(value), 0.0f);
        SetBounds(element, width, element->height, 1);
        element->width = width;
        XuiElement_CacheLayout(element, width, element->height);
    });
}

// 0x82A1CCC0
int32_t XuiElement_SetHeight(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue(object, value, kXuiValueFloat, [value](XuiElementData* element) {
        const float height = std::max(XuiValue_Float(value), 0.0f);
        SetBounds(element, element->width, height, 2);
        element->height = height;
        XuiElement_CacheLayout(element, element->width, height);
    });
}

// 0x82A14448
int32_t XuiElement_SetPosition(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue(object, value, kXuiValueVector,
                    [value](XuiElementData* element) { XuiElementSetPosition(element, XuiValue_Floats(value)); });
}

// 0x82A14458
int32_t XuiElement_SetScale_82A14458(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue(object, value, kXuiValueVector,
                    [value](XuiElementData* element) { SetScale(element, XuiValue_Floats(value)); });
}

// 0x82A144B8
int32_t XuiElement_SetRotation(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue(object, value, kXuiValueQuaternion, [value](XuiElementData* element) {
        std::memcpy(element->rotation, XuiValue_Floats(value), sizeof(element->rotation));
        element->flags |= kElementMoved;
    });
}

// 0x82A14558
int32_t XuiElement_SetAnchor(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue(object, value, kXuiValueUnsigned, [value](XuiElementData* element) {
        element->anchor = XuiValue_Number(value);
        XuiElement_CacheLayout(element, element->width, element->height);
    });
}

// 0x82A144C8
int32_t XuiElement_SetPivot(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue(object, value, kXuiValueVector,
                    [object, value](XuiElementData*) { XuiElementSetPivot(object, XuiValue_Floats(value)); });
}

// 0x82A1CE60
int32_t XuiElement_SetShow(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue(object, value, kXuiValueBool, [object, value](XuiElementData*) {
        XuiElementSetShow(XuiGetOuter(object), XuiValue_Number(value) != 0);
    });
}

// 0x82A15B20
int32_t XuiElement_SetBlendMode(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue(object, value, kXuiValueUnsigned,
                    [value](XuiElementData* element) { element->blendMode = XuiValue_Number(value); });
}

// 0x82A15BB0
int32_t XuiElement_GetColorWriteFlags(uint32_t, void* object, XUIElementPropVal* value)
{
    const XuiElementData* const element = XuiElement_FromHandle(object);
    if (!element)
        return kXuiErrorNoElement;
    XUIElementPropVal_SetUint(value, (element->flags >> kElementColorWriteShift) & 0xF);
    return kXuiOk;
}

// 0x82A15B68
int32_t XuiElement_SetColorWriteFlags(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue(object, value, kXuiValueUnsigned, [value](XuiElementData* element) {
        element->flags = (element->flags & ~(0xFu << kElementColorWriteShift)) |
                         (XuiValue_Number(value) & 0xF) << kElementColorWriteShift;
    });
}

// 0x82A144D8
int32_t XuiElement_SetEnableEffects(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue(object, value, kXuiValueBool, [value](XuiElementData* element) {
        if (XuiValue_Number(value))
        {
            element->flags |= kElementEnableEffects;
        }
        else
        {
            element->flags &= ~kElementEnableEffects;
            XuiElement_ReleaseRenderCache(element);
        }
    });
}

// 0x82A1CD68
int32_t XuiElement_SetDisableFocusRecursion(uint32_t, void* object, const XUIElementPropVal* value)
{
    return SetValue(object, value, kXuiValueBool,
                    [value](XuiElementData* element) { SetFocusRecursion(element, XuiValue_Number(value) != 0); });
}

// 0x82A18CF0
int32_t XuiElement_DestroyInstance(void* instance)
{
    auto* const element = static_cast<XuiElementData*>(instance);
    XuiFree(element->id);
    XuiElement_ReleaseRenderCache(element);
    delete element;
    return kXuiOk;
}

// Gives back what the element's bounds message answers; both of the ways to ask share it.
int32_t GetBounds(void* element, float* width, float* height)
{
    XuiMessage message;
    float bounds[2];
    XuiObject_XuiMessage_82A661E0(&message, kXmGetBounds);
    XuiObject_XuiMessageSetData(&message, bounds, sizeof(bounds));
    const int32_t result = XuiSendMessage(element, &message);
    if (result < 0)
        return result;
    if (!message.isHandled)
        return static_cast<int32_t>(0x80300011u);
    *width = bounds[0];
    *height = bounds[1];
    return kXuiOk;
}

int32_t GetShow(void* element)
{
    XuiMessage message;
    int32_t shown;
    XuiObject_XuiMessage_82A661E0(&message, kXmGetShowState);
    XuiObject_XuiMessageSetData(&message, &shown, sizeof(shown));
    XuiSendMessage(element, &message);
    return shown;
}

int32_t GetNeighbour(void* object, XuiElementData* XuiElementData::*link, void** out)
{
    *out = nullptr;
    const XuiElementData* const element = XuiElement_FromHandle(object);
    if (!element)
        return kXuiErrorNoElement;
    *out = OuterOf(element->*link);
    return kXuiOk;
}
} // namespace

int32_t XuiElement_Register()
{
    static const XuiPropDef properties[] = {
        XuiMakeProp(u"Id", kXuiValueString, offsetof(XuiElementData, id), XuiDefault_EmptyString()),
        XuiMakeProp(u"Width", kXuiValueFloat, offsetof(XuiElementData, width), XuiDefault_Float(60.0f), 0,
                    XuiElement_SetWidth),
        XuiMakeProp(u"Height", kXuiValueFloat, offsetof(XuiElementData, height), XuiDefault_Float(30.0f), 0,
                    XuiElement_SetHeight),
        XuiMakeProp(u"Position", kXuiValueVector, offsetof(XuiElementData, position), XuiDefault_Vector(0.0f, 0.0f, 0.0f),
                    0, XuiElement_SetPosition),
        XuiMakeProp(u"Scale", kXuiValueVector, offsetof(XuiElementData, scale), XuiDefault_Vector(1.0f, 1.0f, 1.0f), 0,
                    XuiElement_SetScale_82A14458),
        XuiMakeProp(u"Rotation", kXuiValueQuaternion, offsetof(XuiElementData, rotation),
                    XuiDefault_Quaternion(0.0f, 0.0f, 0.0f, 1.0f), 0, XuiElement_SetRotation),
        XuiMakeProp(u"Opacity", kXuiValueFloat, offsetof(XuiElementData, opacity), XuiDefault_Float(1.0f)),
        XuiMakeProp(u"Anchor", kXuiValueUnsigned, offsetof(XuiElementData, anchor), XuiDefault_Unsigned(0), 0,
                    XuiElement_SetAnchor),
        XuiMakeProp(u"Pivot", kXuiValueVector, offsetof(XuiElementData, pivot), XuiDefault_Vector(0.0f, 0.0f, 0.0f), 0,
                    XuiElement_SetPivot),
        XuiMakeBoolProp(u"Show", offsetof(XuiElementData, flags), kElementShown, XuiDefault_True(),
                        XuiElement_SetShow),
        XuiMakeProp(u"BlendMode", kXuiValueUnsigned, offsetof(XuiElementData, blendMode), XuiDefault_Unsigned(0), 0,
                    XuiElement_SetBlendMode),
        XuiMakeBoolProp(u"DisableTimelineRecursion", offsetof(XuiElementData, flags), kElementNoTimelineRecursion,
                        XuiDefault_False()),
        XuiMakeBoolProp(u"DesignTime", offsetof(XuiElementData, flags), kElementDesignTime, XuiDefault_False(), nullptr,
                        8),
        XuiMakeProp(u"ColorWriteFlags", kXuiValueUnsigned, offsetof(XuiElementData, flags), XuiDefault_Unsigned(0), 0,
                    XuiElement_SetColorWriteFlags, XuiElement_GetColorWriteFlags),
        XuiMakeBoolProp(u"ClipChildren", offsetof(XuiElementData, flags), kElementClipChildren, XuiDefault_False()),
        XuiMakeBoolProp(u"EnableEffects", offsetof(XuiElementData, flags), kElementEnableEffects, XuiDefault_False(),
                        XuiElement_SetEnableEffects),
        XuiMakeBoolProp(u"DisableFocusRecursion", offsetof(XuiElementData, flags), kElementNoFocusRecursion,
                        XuiDefault_False(), XuiElement_SetDisableFocusRecursion),
    };
    return XuiClass_Register(u"XuiElement", nullptr, XuiElement_ObjectProc, XuiInstance_Create<XuiElementData>,
                             XuiElement_DestroyInstance, properties, static_cast<uint32_t>(std::size(properties)),
                             &g_xuiElementClass);
}

XuiElementData* XuiElement_FromHandle(void* object)
{
    return static_cast<XuiElementData*>(XuiObject_XuiGetInstance(object, g_xuiElementClass));
}

// 0x82229F48, with 0x8222A568
int32_t XuiElement_ObjectProc(void*, XuiMessage* message, void* instance)
{
    auto* const element = static_cast<XuiElementData*>(instance);
    switch (message->id)
    {
    case kXmRender:
        XuiElement_PrepareRender(element);
        message->isHandled = 1;
        return (element->flags & kElementShown) != 0 ? Render(element, message) : kXuiOk;
    case kXmPreRender:
        XuiElement_PrepareRender(element);
        message->isHandled = 1;
        return (element->flags & kElementShown) != 0 ? PreRender(element, message) : kXuiOk;
    case kXmHitTest:
        return HitTest(element, message);
    case kXmGetBounds:
    {
        auto* const bounds = static_cast<float*>(message->payload);
        bounds[0] = element->width;
        bounds[1] = element->height;
        message->isHandled = 1;
        return kXuiOk;
    }
    case kXmDestroy:
        OnDestroy(element);
        return kXuiOk;
    case kXmGetShowState:
        message->isHandled = 1;
        *static_cast<int32_t*>(message->payload) = static_cast<int32_t>(element->flags & kElementShown);
        return kXuiOk;
    case kXmSetShowState:
        message->isHandled = 1;
        if (*static_cast<const int32_t*>(message->payload))
            element->flags |= kElementShown;
        else
            element->flags &= ~kElementShown;
        return kXuiOk;
    case kXmInit:
        if (element->firstEffect)
            element->flags |= kElementRedraw;
        return kXuiOk;
    case kXmDiscardResources:
        if ((*static_cast<const uint32_t*>(message->payload) & 1) != 0)
            XuiElement_ReleaseRenderCache(element);
        return kXuiOk;
    case kXm2048:
    {
        auto* const data = static_cast<XuiNavigateData*>(message->payload);
        data->target = XuiElement_OnSetFocusRecursion_helper(element->object, data->direction, 0, 1);
        if (data->target)
        {
            message->isHandled = 1;
            if (data->target == XuiGetOuter(data->source))
                data->isStopped = 1;
        }
        return kXuiOk;
    }
    case kXm2054:
        message->isHandled = 1;
        *static_cast<int32_t*>(message->payload) = (element->flags & kElementNoFocusRecursion) != 0;
        return kXuiOk;
    case kXm2055:
        message->isHandled = 1;
        SetFocusRecursion(element, *static_cast<const int32_t*>(message->payload) != 0);
        return kXuiOk;
    default:
        return kXuiOk;
    }
}

// 0x82A24E70
void XuiSetLoading(int32_t loading)
{
    g_loading += loading ? 1 : -1;
}

// 0x82259DD8
bool KeTlsGetValue_wrapper()
{
    return g_loading > 0;
}

// 0x82A275C8
int32_t XuiElementInit(void* element, void* initData)
{
    void* parent = nullptr;
    XuiElementGetParent(element, &parent);
    return InitTree(element, parent, initData);
}

// 0x82A30A78
int32_t XuiElementNotifyAttached(void* object, int32_t attached, void* oldParent, void* newParent)
{
    XuiMessage message;
    XuiParentChangedData data;
    XuiObject_XuiMessage_82A661E0(&message, kXmParentChanged);
    XuiObject_XuiMessageSetData(&message, &data, sizeof(data));
    data = {attached, oldParent, newParent};
    int32_t result = XuiSendMessage(object, &message);
    if (result < 0 && result != kXuiErrorNoFrames)
        return result;
    void* child = nullptr;
    result = kXuiOk;
    XuiElementGetFirstChild(object, &child);
    while (child && result >= 0)
    {
        result = XuiElementNotifyAttached(child, attached, object, object);
        if (result >= 0)
            result = XuiElementGetNext(child, &child);
    }
    return result;
}

// 0x82A3BF50
int32_t XuiElementData_InsertChild(XuiElementData* element, void* childObject)
{
    XuiElementData* child = XuiElement_FromHandle(childObject);
    if (!child)
        return kXuiErrorNoObject;
    if (IsEffect(childObject))
        return AppendEffect(element, child);
    const int32_t result = CheckNewChild(element, childObject, &child);
    if (result < 0)
        return result;
    child->next = nullptr;
    child->previous = element->lastChild;
    if (element->lastChild)
        element->lastChild->next = child;
    else
        element->firstChild = child;
    element->lastChild = child;
    return FinishInsert(element, child);
}

// 0x82A3BDD8
void XuiElementData_Unlink(XuiElementData* element, int32_t destroying)
{
    XuiElementData* const parent = element->parent;
    if (!parent)
        return;
    element->flags |= kElementMoved;
    const bool effect = IsEffect(element->object);
    if (element->next)
        element->next->previous = element->previous;
    else if (!effect)
        parent->lastChild = element->previous;
    if (element->previous)
        element->previous->next = element->next;
    else if (!effect)
        parent->firstChild = element->next;
    if (effect && parent->firstEffect == element)
        parent->firstEffect = element->next;
    element->parent = nullptr;
    element->next = nullptr;
    element->previous = nullptr;
    if (effect)
    {
        parent->flags |= kElementRedraw;
        return;
    }
    void* const parentObject = OuterOf(parent);
    XuiMessage message;
    void* removed;
    XuiObject_XuiMessage_82A661E0(&message, kXmChildRemoved);
    XuiObject_XuiMessageSetData(&message, &removed, sizeof(removed));
    removed = OuterOf(element);
    XuiSendMessage(parentObject, &message);
    if (!destroying && !KeTlsGetValue_wrapper())
        XuiElementNotifyAttached(OuterOf(element), 0, parentObject, nullptr);
    XuiElement_ReleaseRenderCache(element);
}

// 0x82A24F68
void XuiElementAddChild(void* parent, void* child)
{
    if (XuiElementData* const element = XuiElement_FromHandle(parent))
        XuiElementData_InsertChild(element, child);
}

// 0x82A25078
int32_t XuiElementInsertChild(void* parent, void* child, void* previous, void* next)
{
    XuiElementData* const element = XuiElement_FromHandle(parent);
    return element ? InsertChildAt(element, child, previous, next) : kXuiErrorNoElement;
}

// 0x82A24FB8
int32_t XuiElementUnlink(void* object)
{
    XuiElementData* const element = XuiElement_FromHandle(object);
    if (!element)
        return kXuiErrorNoElement;
    XuiElementData_Unlink(element, 0);
    return kXuiOk;
}

// 0x82229C90
int32_t XuiElementGetParent(void* element, void** parent)
{
    return GetNeighbour(element, &XuiElementData::parent, parent);
}

// 0x8222D2D0
int32_t XuiElementGetFirstChild(void* object, void** child)
{
    return GetNeighbour(object, &XuiElementData::firstChild, child);
}

// 0x822335D8
int32_t XuiElementGetLastChild(void* object, void** child)
{
    return GetNeighbour(object, &XuiElementData::lastChild, child);
}

// 0x82229110
int32_t XuiElementGetNext(void* object, void** next)
{
    return GetNeighbour(object, &XuiElementData::next, next);
}

// 0x82A25000
int32_t XuiElement_util_82A25000(void* object, void** previous)
{
    return GetNeighbour(object, &XuiElementData::previous, previous);
}

// 0x82247F88
void XuiElementGetChildById(void* object, const char16_t* id, void** child)
{
    if (!id || !child)
        return;
    *child = nullptr;
    const XuiElementData* const element = XuiElement_FromHandle(object);
    if (!element)
        return;
    for (const XuiElementData* it = element->firstChild; it; it = it->next)
    {
        if (it->id && std::u16string_view(it->id) == id)
        {
            *child = OuterOf(it);
            return;
        }
    }
}

// 0x82265D20
int32_t XuiElementIsDescendant(void* object, void* descendant, void** child)
{
    void* const outer = XuiGetOuter(object);
    if (child)
        *child = nullptr;
    while (descendant)
    {
        void* parent = nullptr;
        if (XuiElementGetParent(descendant, &parent) < 0)
            return 0;
        if (parent == outer)
        {
            if (child)
                *child = descendant;
            return parent != nullptr;
        }
        descendant = parent;
    }
    return 0;
}

// 0x82270258
int32_t XuiElementIsDescendant_thunk(void* object, void* descendant)
{
    return XuiElementIsDescendant(object, descendant, nullptr);
}

// 0x82242A68
int32_t XuiObject_XuiGetInstance_wrapper_82242A68(void* object, const char16_t** id)
{
    *id = nullptr;
    const XuiElementData* const element = XuiElement_FromHandle(object);
    if (!element)
        return kXuiErrorNoElement;
    *id = element->id;
    return kXuiOk;
}

// 0x82228960
IngameView* XuiIngameContainer_FromHandle(void* object)
{
    if (!g_ingameContainerClass)
    {
        g_ingameContainerClass = XuiFindClass(u"Xui_IngameContainer_c");
        g_ingameContainerBaseClass = XuiFindClass(u"XuiScene");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<IngameView*>(instance);
}

// 0x82242968
int32_t XuiElementSetPosition(XuiElementData* element, const float* position)
{
    std::copy_n(position, 3, element->position);
    const XuiElementData* const parent = element->parent;
    if (parent && (parent->flags & kElementScalesChildren) != 0)
    {
        element->position[0] *= parent->width / parent->baseWidth;
        element->position[1] *= parent->height / parent->baseHeight;
    }
    element->flags |= kElementMoved;
    XuiElement_CacheLayout(element, element->width, element->height);
    return kXuiOk;
}

// 0x82235C88
int32_t XuiElement_SetPositionFromHandle(void* object, const Vec4* position)
{
    XuiElementData* const element = XuiElement_FromHandle(object);
    return element ? XuiElementSetPosition(element, &position->x) : kXuiErrorNoElement;
}

// 0x8223D020
int32_t XuiElementGetPosition(void* object, Vec4* position)
{
    const XuiElementData* const element = XuiElement_FromHandle(object);
    if (!element)
        return kXuiErrorNoElement;
    std::copy_n(element->position, 3, &position->x);
    return kXuiOk;
}

// 0x821E0AF0
int32_t XuiElement_SetRotationFromHandle(void* object, const Vec4* rotation)
{
    XuiElementData* const element = XuiElement_FromHandle(object);
    if (!element)
        return kXuiErrorNoElement;
    std::copy_n(&rotation->x, 4, element->rotation);
    element->flags |= kElementMoved;
    return kXuiOk;
}

// 0x82A25168
int32_t XuiElementSetScale(void* object, const float* scale)
{
    XuiElementData* const element = XuiElement_FromHandle(object);
    return element ? SetScale(element, scale) : kXuiErrorNoElement;
}

// 0x82A25118
int32_t MultiPlayerCollectPoints_util(void* object, float* scale)
{
    const XuiElementData* const element = XuiElement_FromHandle(object);
    if (!element)
        return kXuiErrorNoElement;
    std::copy_n(element->scale, 3, scale);
    return kXuiOk;
}

// 0x82A251B8
int32_t XuiElementSetPivot(void* object, const float* pivot)
{
    XuiElementData* const element = XuiElement_FromHandle(object);
    if (!element)
        return kXuiErrorNoElement;
    std::copy_n(pivot, 3, element->pivot);
    element->flags |= kElementMoved;
    return kXuiOk;
}

// 0x82A25350
int32_t XuiElementGetAnchor(void* object, uint32_t* anchor)
{
    const XuiElementData* const element = XuiElement_FromHandle(object);
    if (!element)
        return kXuiErrorNoElement;
    *anchor = element->anchor;
    return kXuiOk;
}

// 0x821E81A0
void Common_util_821E81A0(void* object, float opacity)
{
    if (XuiElementData* const element = XuiElement_FromHandle(object))
        element->opacity = opacity;
}

// 0x821ED5B8
int32_t BanjoHealthIndicator_util(void* object, float* opacity)
{
    const XuiElementData* const element = XuiElement_FromHandle(object);
    if (!element)
        return kXuiErrorNoElement;
    *opacity = element->opacity;
    return kXuiOk;
}

// 0x82A1CA88
int32_t XuiElement_SetBounds(XuiElementData* element, float width, float height)
{
    return SetBounds(element, width, height, 3);
}

// 0x82A27180
int32_t XuiElementSetBounds(void* object, float width, float height)
{
    XuiElementData* const element = XuiElement_FromHandle(object);
    if (!element)
        return kXuiErrorNoElement;
    SetBounds(element, width, height, 3);
    return kXuiOk;
}

// 0x82A66278
int32_t XuiElementGetBounds(void* element, float* width, float* height)
{
    return GetBounds(element, width, height);
}

// 0x825AB210
int32_t XuiSend_XM_GET_BOUNDS(void* element, float* width, float* height)
{
    return GetBounds(element, width, height);
}

// 0x822428D8
void XuiElement_CacheLayout(XuiElementData* element, float width, float height)
{
    const XuiElementData* const parent = element->parent;
    if (parent && (parent->flags & kElementLayingOut) != 0)
        return;
    element->baseWidth = width;
    element->baseHeight = height;
    if (parent)
        XuiElementGetBounds(parent->object, &element->baseParentWidth, &element->baseParentHeight);
    std::copy_n(element->position, 3, element->basePosition);
    element->baseScaleX = element->scale[0];
    element->baseScaleY = element->scale[1];
}

void XuiElement_CopyLayoutReference(XuiElementData* element, const XuiElementData* other)
{
    if (!element || !other)
        return;
    element->baseWidth = other->baseWidth;
    element->baseHeight = other->baseHeight;
    element->baseParentWidth = other->baseParentWidth;
    element->baseParentHeight = other->baseParentHeight;
}

// 0x82A2DA38
int32_t XuiElement_ApplyAnchor(void* object, uint32_t anchor, float width, float height, int32_t reset)
{
    XuiElementData* const element = XuiElement_FromHandle(object);
    if (!element)
        return kXuiErrorNoObject;
    const float grown[2] = {reset ? 0.0f : width - element->baseParentWidth, reset ? 0.0f : height - element->baseParentHeight};
    const float cachedScale[2] = {element->baseScaleX, element->baseScaleY};
    float size[2] = {element->baseWidth, element->baseHeight};
    Vec4 position{element->basePosition[0], element->basePosition[1], element->basePosition[2], 0.0f};
    float scale[3] = {element->scale[0], element->scale[1], element->scale[2]};
    float* const place[2] = {&position.x, &position.y};
    for (int axis = 0; axis < 2; ++axis)
    {
        const uint32_t start = axis ? kAnchorTop : kAnchorLeft;
        const uint32_t end = axis ? kAnchorBottom : kAnchorRight;
        if ((anchor & (start | end)) != (start | end))
        {
            if ((anchor & end) != 0)
                *place[axis] += grown[axis];
            else if ((anchor & (axis ? kAnchorCenterY : kAnchorCenterX)) != 0)
                *place[axis] += grown[axis] * 0.5f;
        }
        else if ((anchor & (axis ? kAnchorScaleY : kAnchorScaleX)) != 0)
        {
            const float scaled = cachedScale[axis] * size[axis];
            scale[axis] = size[axis] == 0.0f ? 0.0f : (scaled + grown[axis]) / scaled * cachedScale[axis];
            const float pivot = element->pivot[axis];
            *place[axis] += pivot * scale[axis] - pivot;
        }
        else
        {
            size[axis] = element->scale[axis] == 0.0f ? 0.0f : grown[axis] / element->scale[axis] + size[axis];
        }
    }
    element->flags |= kElementLayingOut;
    XuiElementSetPosition(element, &position.x);
    SetBounds(element, size[0], size[1], 3);
    SetScale(element, scale);
    element->flags &= ~kElementLayingOut;
    return kXuiOk;
}

// 0x82A2DCB0
int32_t XuiElement_LayOutChildren(XuiElementData* element, float width, float height)
{
    element->flags |= kElementLayingOut;
    const int32_t reset = (element->flags & kElementScalesChildren) != 0;
    for (const XuiElementData* child = element->firstChild; child; child = child->next)
        XuiElement_ApplyAnchor(child->object, child->anchor, width, height, reset);
    element->flags &= ~kElementLayingOut;
    return kXuiOk;
}

// 0x8222A3A8
void XuiElement_PrepareRender(XuiElementData* element)
{
    if ((element->flags & kElementMoved) == 0)
        return;
    const float* const pivot = element->pivot;
    const Matrix44 scale = Matrix44_Scaling(element->scale[0], element->scale[1], element->scale[2]);
    const Matrix44 rotation =
        Matrix44_RotationQuaternion({element->rotation[0], element->rotation[1], element->rotation[2], element->rotation[3]});
    Matrix44 local = Matrix44_Multiply(Translation(-pivot[0], -pivot[1], -pivot[2]), scale);
    local = Matrix44_Multiply(local, rotation);
    local = Matrix44_Multiply(local, Translation(pivot[0] + element->position[0], pivot[1] + element->position[1],
                                                 pivot[2] + element->position[2]));
    element->localMatrix = local;
    element->flags &= ~kElementMoved;
    element->worldMatrix = element->parent ? Matrix44_Multiply(local, element->parent->worldMatrix) : local;
    for (XuiElementData* child = element->firstChild; child; child = child->next)
    {
        child->flags |= kElementMoved;
        XuiElement_PrepareRender(child);
    }
}

// 0x82A250C8
int32_t XuiComboBox_util_82A250C8(void* object, Matrix44* matrix)
{
    XuiElementData* const element = XuiElement_FromHandle(object);
    if (!element)
        return kXuiErrorNoElement;
    XuiElement_PrepareRender(element);
    *matrix = element->worldMatrix;
    return kXuiOk;
}

// 0x82A3B948
void XuiElement_ReleaseRenderCache(XuiElementData* element)
{
    if (element->renderTarget)
    {
        XuiElementData_FreeEffectRenderData(element->renderTarget);
        element->renderTarget = nullptr;
    }
}

// 0x8223F9D8
int32_t Common_util_8223F9D8(void* object, XuiRenderData* data, XuiRenderSavedState* saved)
{
    XuiElementData* const element = XuiElement_FromHandle(object);
    if (!element)
        return kXuiErrorNoElement;
    BeginDrawing(element, data, saved);
    ComObject_CallVf21(data->deviceContext, &element->worldMatrix);
    return kXuiOk;
}

// 0x821DA650
int32_t XuiImagePresenter_Forward8222AFF8(void*, XuiRenderData* data, XuiRenderSavedState* saved)
{
    EndDrawing(data, saved);
    return kXuiOk;
}

// 0x82A3C390
void XuiComboBox_util_82A3C390(void* element, int32_t add, const XuiRenderData* data)
{
    const auto found = std::find_if(g_deferred.begin(), g_deferred.end(),
                                    [element](const DeferredElement& entry) { return entry.element == element; });
    if (!add)
    {
        if (found != g_deferred.end())
            g_deferred.erase(found);
        return;
    }
    DeferredElement entry{};
    entry.element = element;
    entry.pending = true;
    ReadState(data->deviceContext, &entry);
    entry.data = *data;
    if (found != g_deferred.end())
        *found = entry;
    else
        g_deferred.push_back(entry);
}

// 0x82A2EE00
void XuiMsgInit_XM_0(XuiMessage* message, XuiRenderData* data, void* dc, uint32_t colour, int32_t blend)
{
    XuiObject_XuiMessage_82A661E0(message, kXmRender);
    XuiObject_XuiMessageSetData(message, data, sizeof(*data));
    data->deviceContext = dc;
    data->colour = static_cast<int32_t>(colour);
    data->blendMode = blend;
}

// 0x824FC1B8
void XuiElementSetShow(void* element, int32_t show)
{
    XuiMessage message;
    int32_t data;
    XuiObject_XuiMessage_82A661E0(&message, kXmSetShowState);
    XuiObject_XuiMessageSetData(&message, &data, sizeof(data));
    data = show;
    XuiSendMessage(element, &message);
}

// 0x822850F0
bool XuiElementIsShown(void* object)
{
    return GetShow(object) != 0;
}

// 0x82A25F30
int32_t XuiElementIsShown_82A25F30(void* element)
{
    return GetShow(element);
}
