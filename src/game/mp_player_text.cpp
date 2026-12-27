#include "game/mp_player_text.h"

#include <bit>
#include <cmath>
#include <cstring>

#include "core/string_util.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/ingame_scenes.h"
#include "libraries/xui.h"

namespace
{
constexpr float kTagRaise = 66.0f;

// Makes the camera the current one, with the flags that rebuild its view.
void SelectCamera(Camera* camera)
{
    g_currentCamera = camera;
    g_viewIsStale = 1;
    g_projectionIsStale = 1;
    g_hasPixelProjection = 0;
    dword_82E1B6C8 = 1;
    g_viewportIsStale = 1;
}

// The row vector times the matrix.
Vec4 Transform(const Vec4& v, const Matrix44& m)
{
    return Vec4{v.x * m.r[0].x + v.y * m.r[1].x + v.z * m.r[2].x + v.w * m.r[3].x,
                v.x * m.r[0].y + v.y * m.r[1].y + v.z * m.r[2].y + v.w * m.r[3].y,
                v.x * m.r[0].z + v.y * m.r[1].z + v.z * m.r[2].z + v.w * m.r[3].z,
                v.x * m.r[0].w + v.y * m.r[1].w + v.z * m.r[2].w + v.w * m.r[3].w};
}
} // namespace

// 0x825C8A88
int32_t MPPlayerText_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new MPPlayerText();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825C8B58 is MPPlayerText's deleting dtor: UIScene's, then Mem_Free.

// 0x825C8BB0
void MPPlayerText_shared(MPPlayerText* scene)
{
    if (Camera* const camera = g_viewportCameras[scene->params.slot])
    {
        const float scale = Layout_PixelsPerUnit();
        scene->viewportLeft = static_cast<float>(camera->viewportX) / scale - Layout_MenuCanvasLeft();
        scene->viewportTop = static_cast<float>(camera->viewportY) / scale;
        const Vec4 corner{scene->viewportLeft, scene->viewportTop, 0.0f, 0.0f};
        XuiElement_SetPositionFromHandle(scene->object, &corner);
        XuiElementSetBounds(scene->object, static_cast<float>(camera->width) / scale,
                            static_cast<float>(camera->height) / scale);
        return;
    }
    scene->viewportLeft = 0.0f;
    scene->viewportTop = 0.0f;
    const Vec4 corner{};
    XuiElement_SetPositionFromHandle(scene->object, &corner);
    XuiElementSetBounds(scene->object, 1.0f, 1.0f);
}

// 0x825C8CE0. Finds the parts, hides the voice icon and fits the viewport; the name comes later.
int32_t MPPlayerText::OnInit(const void* data)
{
    XuiElementGetChildById(object, u"tag", &tag);
    XuiElementGetChildById(tag, u"arrow", &arrow);
    XuiElementGetChildById(arrow, u"arrowFill", &arrowFill);
    XuiElementGetChildById(arrow, u"arrowBorder", &arrowBorder);
    XuiElementGetChildById(tag, u"icon", &icon);
    XuiElementGetChildById(icon, u"iconTalking", &iconTalking);
    XuiElementGetChildById(icon, u"iconQuiet", &iconQuiet);
    XuiElementGetChildById(icon, u"iconMuted", &iconMuted);
    XuiElementGetChildById(icon, u"iconBorder", &iconBorder);
    XuiElementGetChildById(icon, u"iconFill", &iconFill);
    XuiElementGetChildById(tag, u"playerName", &playerName);
    XuiElementGetChildById(tag, u"border", &border);
    XuiElementGetChildById(tag, u"fillLeft", &fillLeft);
    XuiElementGetChildById(tag, u"fillCentre", &fillCentre);
    XuiElementGetChildById(tag, u"fillRight", &fillRight);
    XuiElementSetShow(icon, 0);
    std::memcpy(&params, data, sizeof(params));
    usesSceneStacks = 0;
    Common_util_82A25780(playerName, u"");
    MPPlayerText_shared(this);
    return 1;
}

// 0x825C8E80. Its entities are gone.
void MPPlayerText::vf5()
{
    params.entity = nullptr;
    params.replayEntity = nullptr;
}

// 0x825C8E90
bool MPPlayerText_c_vf6_helper(const Vec4* point, float* screen, int32_t* onScreen)
{
    constexpr float kBehind = -0.0000099999997f;
    constexpr float kMargin = 1.4f;
    Restart_Begin();
    Viewport_ApplyAspect();
    Restart_Finish();
    const Vec4 view = Transform(Vec4{point->x, point->y, point->z, 1.0f}, g_viewMatrix);
    if (!(view.z <= kBehind))
    {
        if (onScreen)
            *onScreen = 0;
        return false;
    }
    Viewport_ApplyAspect();
    const Vec4 clip = Transform(view, g_projectionMatrix);
    float x = 0.0f;
    float y = 0.0f;
    if (clip.w != 0.0f)
    {
        x = 1.0f / clip.w * clip.x;
        y = 1.0f / clip.w * clip.y;
    }
    if (onScreen)
        *onScreen = !(x < -kMargin || x >= kMargin || y < -kMargin || y >= kMargin);
    const D3DViewport& viewport = g_currentViewport;
    const float scale = Layout_PixelsPerUnit();
    screen[0] = (static_cast<float>(viewport.width) * 0.5f * (x + 1.0f) + static_cast<float>(viewport.x)) / scale -
                Layout_MenuCanvasLeft();
    screen[1] = (static_cast<float>(viewport.height) * -0.5f * (y - 1.0f) + static_cast<float>(viewport.y)) / scale;
    return true;
}

// 0x825C9100. Floats the tag over the entity's head, or its ride's, through its viewport's camera; it fades out
// near the viewport's edges, close up and far off, and hides without a camera.
void MPPlayerText::vf6(float)
{
    if (!params.entity && !params.replayEntity)
        return;
    Entity* target = params.replayEntity;
    EntityAC8* ride = nullptr;
    if (!target)
    {
        target = params.entity;
        ride = target->body;
        if (!ride)
            return;
    }
    Vec4 head = target->position;
    if (ride)
        head.y += ride->entity->modelScale * ride->entity->scaleY * ride->height;
    else
        head.y += target->modelScale * target->capsuleHeight * target->scaleZ;

    const uint32_t slot = params.slot;
    Camera* const camera = g_viewportCameras[slot];
    Camera* const saved = g_currentCamera;
    if (!camera)
    {
        XuiElementSetShow(object, 0);
        return;
    }
    SelectCamera(camera);
    Restart_Begin();
    Viewport_ApplyAspect();
    Restart_Finish();
    float screen[2];
    int32_t onScreen = 0;
    const bool projected = MPPlayerText_c_vf6_helper(&head, screen, &onScreen);
    const Vec4 eye = g_currentCamera->position;
    if (saved)
        SelectCamera(saved);
    else
        g_currentCamera = &g_mainCamera;
    MPPlayerText_shared(this);
    const int32_t hidden = slot == 0 ? target->isFadedFirst : target->isFadedSecond; // the Xbox indexes by slot
    if (!projected || !onScreen || hidden)
    {
        XuiElementSetShow(object, 0);
        return;
    }

    const Vec4 corner{screen[0] - this->halfWidth - viewportLeft, screen[1] - kTagRaise - viewportTop, 0.0f, 0.0f};
    XuiElement_SetPositionFromHandle(tag, &corner);
    const float halfWidth = static_cast<float>(camera->width) * 0.5f / Layout_PixelsPerUnit();
    const float halfHeight = static_cast<float>(camera->height) * 0.5f / Layout_PixelsPerUnit();
    float edge = std::fabs(this->halfWidth + corner.x - halfWidth) / halfWidth;
    const float edgeY = std::fabs(this->halfHeight + corner.y - halfHeight) / halfHeight;
    if (!(edge > edgeY))
        edge = edgeY;
    if (!(edge < 1.0f))
        edge = 1.0f;
    float fade = 1.0f;
    if (edge > 1.0f)
        fade = 0.0f;
    else if (edge > 0.9f)
        fade = (1.0f - edge) * 10.0f;

    const float dx = head.x - eye.x;
    const float dy = head.y - eye.y;
    const float dz = head.z - eye.z;
    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    float opacity = 0.0f;
    if (distance < 8.0f)
        opacity = distance * 0.125f;
    else if (distance < 75.0f)
        opacity = 1.0f;
    else if (distance < 90.0f)
        opacity = 1.0f - (distance - 75.0f) * 0.06666667f;
    Common_util_821E81A0(object, opacity * fade);
}

// The vtable holds Mem_Alloc_wrapper_825C9488 itself.
void* MPPlayerText::vf21()
{
    return Mem_Alloc_wrapper_825C9488(this);
}

// 0x825C94C8. Shows the name, sizes the box to it, and fills the parts with an RGBA colour when it changes.
void ReplaySaving_util_825C94C8(MPPlayerText* scene, const char* name, uint32_t colour)
{
    char16_t text[17];
    std::memset(text, 0, sizeof(text));
    String_AsciiToWide(text, name, 16);
    Common_util_82A25780(scene->playerName, text);
    float rect[4];
    Class82004560_util(scene->playerName, text, rect);
    const float width = rect[2] - rect[0] + 20.0f;
    float oldWidth = 0.0f;
    float height = 0.0f;
    XuiSend_XM_GET_BOUNDS(scene->tag, &oldWidth, &height);
    XuiElementSetBounds(scene->tag, width, height);
    scene->halfWidth = width * 0.5f;
    scene->halfHeight = height * 0.5f;
    if (colour == scene->lastColour)
        return;
    scene->lastColour = colour;

    constexpr int32_t kSolid = 1;
    constexpr int32_t kRadial = 3;
    const float scale[2] = {1.0f, 1.0f};
    const float offset[2] = {0.0f, 0.0f};
    const uint32_t argb = std::rotr(colour, 8);
    const XuiGradientStop stops[2] = {{0xFF000000, 0.0f}, {argb, 1.0f}};
    ReplaySaving_util_82A27270(scene->iconFill, kRadial, 0, stops, 2, 0.0f, scale, offset);
    ReplaySaving_util_82A27270(scene->fillCentre, kRadial, 0, stops, 2, 0.0f, scale, offset);
    ReplaySaving_util_82A27270(scene->fillLeft, kSolid, argb, nullptr, 0, 0.0f, scale, offset);
    ReplaySaving_util_82A27270(scene->fillRight, kSolid, argb, nullptr, 0, 0.0f, scale, offset);
    const uint32_t dim = ((colour >> 1) & 0x7F7F7F00) | (colour & 0xFF);
    ReplaySaving_util_82A27270(scene->arrowFill, kSolid, std::rotr(dim, 8), nullptr, 0, 0.0f, scale, offset);
}
