#include "game/camera.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/frame_timer.h"
#include "core/game_callbacks.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "core/vector_constants.h"
#include "game/app.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/engine.h"
#include "game/entity_math.h"
#include "game/game_globals.h"
#include "game/graphics_quality.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/d3d.h"

namespace
{
constexpr float kDegreesToRadians = 0.017453292f; // flt_820FF5C0
}

Matrix44 g_viewMatrix;        // 0x82E1B450
Matrix44 g_projectionMatrix;  // 0x82E1B490
Matrix44 g_inverseViewMatrix; // 0x82E1B4D0
Vec4 g_cameraForward;         // 0x82E1B510
Camera g_mainCamera;
Camera* g_currentCamera;       // 0x82E1B5F0
Frustum g_cameraFrustum;       // 0x82E1B5F4
Frustum g_viewportFrustums[2]; // 0x82E182B0
D3DViewport g_currentViewport; // 0x82E1B69C
float g_cameraFov;             // 0x82E1B6B4
float g_viewportLodScales[2];  // 0x82E1B75C
Vec4 g_viewportEyes[2];        // 0x82E1B770
int32_t g_displayAspectMode;   // 0x82E1B6B8
int32_t g_hasPixelProjection;  // 0x82E1B6BC
int32_t g_viewIsStale;         // 0x82E1B6C0
int32_t g_projectionIsStale;   // 0x82E1B6C4
int32_t dword_82E1B6C8;
int32_t g_viewportIsStale; // 0x82E1B6CC
int32_t dword_82E1B6D0;
ViewportView g_viewportViews[2]; // 0x82E1B7A0

// 0x821B8B98. A finished effect is unlinked and freed.
void CameraEffects_Update()
{
    GameWorld* const world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    if (!world)
        return;
    const float step = world->clock.stopTime <= 0.0f ? world->clock.timeScale * g_frameTime : 0.0f;

    CameraEffectLink* next = nullptr;
    for (CameraEffectLink* link = g_cameraEffects.next; link; link = next)
    {
        auto* const effect = static_cast<CameraEffect*>(link);
        next = effect->next;
        bool done = false;
        switch (effect->state)
        {
        case 1:
        case 2:
            effect->offsetSign = effect->offset < 0.0f ? -1.0f : 1.0f;
            effect->state = effect->state == 1 ? 3 : 4;
            effect->changesThisStep = 0;
            break;
        case 3:
        {
            const uint8_t toggle = effect->changesThisStep;
            if (effect->time != 0.0f)
            {
                const float time = effect->time - step;
                effect->time = -time >= 0.0f ? 0.0f : time;
                if (toggle)
                    effect->offset = Math_Remap(effect->time, effect->duration, 0.0f, effect->startOffset, effect->amplitude);
            }
            else if (toggle)
            {
                effect->offset = effect->decay * effect->decay * effect->offset;
            }
            effect->offsetSign = -effect->offsetSign;
            effect->changesThisStep = toggle ^ 1;
            done = effect->decay != 1.0f && std::fabs(effect->offset) < 0.001f;
            break;
        }
        case 4:
            if (effect->time >= effect->duration)
            {
                done = true;
            }
            else
            {
                const float time = effect->time + step;
                effect->time = effect->duration - time >= 0.0f ? time : effect->duration;
                effect->offset = Curve_Evaluate(effect->time / effect->duration, effect->curve, effect->curveKeyCount, true) *
                                effect->amplitude;
                effect->offsetSign = -effect->offsetSign;
            }
            break;
        default:
            break;
        }

        if (done)
        {
            if (effect->previous)
                effect->previous->next = next;
            if (effect->next)
                effect->next->previous = effect->previous;
            effect->previous = nullptr;
            effect->next = nullptr;
            Mem_Free(effect);
        }
    }
}

// 0x822BD5B0. The Xbox walks the previous links from the head first; nothing sets the head's, so the effect goes in
// right after the head.
CameraEffect* CameraEffects_Add(uint8_t kind)
{
    auto* const effect = static_cast<CameraEffect*>(Mem_Alloc(sizeof(CameraEffect))); // 0x90 bytes on the Xbox
    std::memset(effect, 0, sizeof(CameraEffect));
    CameraEffectLink* at = &g_cameraEffects;
    while (at->previous)
        at = at->previous;
    CameraEffectLink* const after = at->next;
    at->next = effect;
    effect->previous = at;
    effect->next = after;
    if (after)
        after->previous = effect;
    effect->kind = kind;
    effect->state = 1;
    effect->changesThisStep = 0;
    return effect;
}

namespace
{
// A camera effect asset: the kind, two of the effect's settings, then its placement sizes.
struct CameraEffectAsset
{
    uint32_t kind;      // 0x00, the kind
    float offset;       // 0x04
    float decay;        // 0x08
    float nearDistance; // 0x0C, the effect's when placed
    float farDistance;  // 0x10, likewise; it's only placed while positive
};
} // namespace

// 0x822BD4D0. Starts the camera effect in the asset, placed at the position when one is given; null without the
// asset.
CameraEffect* CameraEffects_StartFromAsset(const AssetId* id, const Vec4* position)
{
    if (!id || !*id)
        return nullptr;
    auto* const asset = static_cast<const CameraEffectAsset*>(Asset_Get(id, 0));
    if (!asset)
        return nullptr;
    CameraEffect* const effect = CameraEffects_Add(static_cast<uint8_t>(asset->kind));
    effect->offset = asset->offset;
    effect->decay = asset->decay;
    if (position && asset->farDistance > 0.0f)
    {
        effect->hasPosition = 1;
        effect->position = *position;
        effect->nearDistance = asset->nearDistance;
        effect->farDistance = asset->farDistance;
    }
    Asset_Release(const_cast<CameraEffectAsset*>(asset));
    return effect;
}

// 0x822BD740. The flags are a byte, stored widened.
void Camera_Init(Camera* camera, const char* name, uint32_t flags)
{
    // Both come from v77, the zero vector VectorConstants_OnThreadNotify keeps on every thread.
    constexpr Vec4 kZero{kVecZero.x, kVecZero.y, kVecZero.z, kVecZero.w};
    flags &= 0xFF;
    camera->flags = flags;
    camera->position = kZero;
    camera->lookAt = kZero;
    if (flags & kCameraFlagUsesAngles)
    {
        camera->roll = 0.0f;
        camera->yaw = 0.0f;
        camera->pitch = 0.0f;
    }
    else
    {
        camera->rotation = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    }

    camera->aspectMode = 1;
    camera->focalLength = 23.054667f;
    camera->nearPlane = 0.01f;
    camera->farPlane = 100.0f;
    String_CopyTruncated(camera->name, sizeof(camera->name), name);

    camera->previous = nullptr;
    camera->next = nullptr;
    camera->priority = 0;
    camera->viewportX = 0;
    camera->viewportY = 0;
    camera->width = g_displaySettings.width;
    camera->minZ = 1.0f;
    camera->maxZ = 0.0f;
    camera->height = g_displaySettings.height;
    camera->unk0C = 1;
}

// 0x822BB830
void CameraSystem_Init()
{
    g_hasPixelProjection = 0;
    g_viewIsStale = 1;
    g_currentCamera = &g_mainCamera;
    g_projectionIsStale = 1;
    dword_82E1B6C8 = 1;
    g_viewportIsStale = 1;
    dword_82E1B6D0 = 0;
    if (g_app)
        ViewportLayoutStack_SetLayout(g_app->layoutStack, g_uiWorld, 0);
    g_displayAspectMode = g_isWidescreen != 0;
    g_viewportViews[0].isActive = 0;
    g_viewportViews[1].isActive = 0;
}

// 0x822489E8. Mode 0 applies a pending restart; mode 1 only reapplies the aspect.
void Game_ProcessPendingReset(int32_t mode)
{
    if (mode == 1)
    {
        dword_82E1B6C8 = 1;
        Viewport_ApplyAspect();
        return;
    }
    if (mode != 0 || !g_hasPixelProjection)
        return;
    g_hasPixelProjection = 0;
    g_viewportIsStale = 1;
    g_viewIsStale = 1;
    g_projectionIsStale = 1;
    Restart_Begin();
    Viewport_ApplyAspect();
    Restart_Finish();
}

// 0x8255BDD0. Attaches the audio listener in the layout for the viewports in use.
void SplitScreen_Update()
{
    int32_t viewports = 0;
    for (const Camera* camera : g_viewportCameras)
    {
        if (camera)
            ++viewports;
    }

    int32_t layout;
    if (viewports <= 1)
    {
        layout = 1;
    }
    else if (viewports == 2)
    {
        g_wantsStackedSplit = 1;
        layout = g_splitIsStacked ? 2 : 3;
    }
    else if (viewports == 3)
    {
        layout = 4;
    }
    else if (viewports == 4)
    {
        layout = 5;
    }
    else
    {
        return;
    }
    if (g_app)
        ViewportLayoutStack_SetLayout(g_app->layoutStack, g_uiWorld, layout);
}

// 0x822DB248. Makes each viewport's camera current in turn to record its values, then restores the current one.
void CameraSystem_UpdateViewports()
{
    // The zero vector v77 holds; only reached when the camera just made current is null.
    constexpr Vec4 kZero{kVecZero.x, kVecZero.y, kVecZero.z, kVecZero.w};
    Camera* const saved = g_currentCamera;
    for (int32_t viewport = 0; viewport < 2; ++viewport)
    {
        Camera* const camera = g_viewportCameras[viewport];
        if (!camera)
            continue;
        g_currentCamera = camera;
        g_viewIsStale = 1;
        g_projectionIsStale = 1;
        g_hasPixelProjection = 0;
        dword_82E1B6C8 = 1;
        g_viewportIsStale = 1;
        const float height = static_cast<float>(static_cast<int32_t>(g_displaySettings.height));
        g_viewportLodScales[viewport] = Camera_LodScaleSquared(g_cameraFov * kDegreesToRadians, height);
        g_viewportEyes[viewport] = g_currentCamera ? g_currentCamera->position : kZero;
    }

    if (saved)
    {
        g_currentCamera = saved;
        g_viewIsStale = 1;
        g_projectionIsStale = 1;
        g_hasPixelProjection = 0;
        dword_82E1B6C8 = 1;
        g_viewportIsStale = 1;
    }
    else
    {
        g_currentCamera = &g_mainCamera;
    }
}

// 0x822BC848. True while more than one viewport has a camera.
bool CameraSystem_IsSplitScreen()
{
    int32_t viewports = 0;
    for (const Camera* camera : g_viewportCameras)
    {
        if (camera)
            ++viewports;
    }
    return viewports > 1;
}

// 0x822BC888. Copies the viewport's camera viewport into out, if the viewport is in use.
bool Viewport_CopyCameraViewport(int32_t viewport, D3DViewport* out)
{
    if (!g_isViewportUsed[viewport])
        return false;
    std::memcpy(out, &g_viewportCameras[viewport]->viewportX, sizeof(D3DViewport));
    return true;
}

// 0x8225CF80
float Camera_LodScaleSquared(float angle, float height)
{
    const float scale = height / (Math_Tan(angle * 0.5f) * 2.0f);
    return scale * scale;
}

// 0x821D66C8. The Xbox calls the CRT's double tan (0x821EAE98) and rounds the result.
float Math_Tan(float x)
{
    return static_cast<float>(std::tan(static_cast<double>(x)));
}

// 0x823B8178. Tells the scenes the old top's world is left, then pushes an entry for the world.
ViewportLayoutEntry* ViewportLayoutStack_PushWorld(ViewportLayoutStack* owner, GameWorld* world)
{
    const ViewportLayoutEntry* const top = ViewportLayoutStack_GetTop(owner);
    if (top && top->world != world)
        SceneTable_ForEach(g_app->sceneTable, Scene_OnWorldLeft, top->world);
    auto* const entry = static_cast<ViewportLayoutEntry*>(InlineArray_Push(&owner->entries));
    entry->world = world;
    entry->viewportCount = 0;
    entry->sceneId = kNoScene;
    entry->layout = 0;
    entry->appliedHold = 0;
    entry->wantedHold = 0;
    entry->showsSecondButtonMenu = 0;
    for (uint32_t i = 0; i < 2; ++i)
    {
        entry->playerSlots[i] = i;
        entry->sceneCloseTimers[i] = -1.0f;
        entry->closesMessageBox[i] = 0;
        entry->closesMessageBox[2 + i] = 0;
        entry->heldMenus[i] = 0;
        entry->heldMenus[2 + i] = 0;
    }
    return entry;
}

// 0x823B8250. Pops the top entry, closing its scenes; the entry below becomes the frontend world's unless it's
// the world going.
void ViewportLayoutStack_PopWorld(ViewportLayoutStack* owner, GameWorld* world)
{
    if (ViewportLayoutEntry* const top = ViewportLayoutStack_GetTop(owner))
    {
        IngameView_CloseViewportScenes(owner, top);
        if (top->sceneId != kNoScene)
        {
            App_CloseScene(owner->app, &top->sceneId, 0);
            top->sceneId = kNoScene;
        }
        InlineArray_Remove(&owner->entries, top);
    }
    const ViewportLayoutEntry* const next = ViewportLayoutStack_GetTop(owner);
    if (!next || next->world == world)
        return;
    GameWorld* const shown = next->world;
    if (g_uiWorld != shown)
    {
        g_uiWorld = shown;
        if (g_app)
            g_app->activeWorld = shown;
    }
    SceneTable_ForEach(g_app->sceneTable, Scene_OnWorldReturned, shown);
}

// 0x823B85B8. Opens the scene for the viewport layout on the top entry, then tells the world when it changed.
void ViewportLayoutStack_SetLayout(ViewportLayoutStack* owner, GameWorld* world, int32_t layout)
{
    ViewportLayoutEntry* const entry = ViewportLayoutStack_GetTop(owner);
    if (!entry)
        return;

    const int32_t scene = ViewportLayoutEntry_SetUpSlots(owner, entry, layout);
    if (layout == entry->layout)
        return;

    bool changed = false;
    if (entry->layout != 0)
    {
        uint32_t sceneId = static_cast<uint32_t>(-1);
        if (scene)
            sceneId = App_OpenScene(owner->app, scene, 0, 0xFF, reinterpret_cast<uintptr_t>(entry->world), 0, 0, 1, 1);
        if (entry->sceneId != static_cast<uint32_t>(-1) && App_FindScene(owner->app, entry->sceneId))
            App_CloseScene(owner->app, &entry->sceneId, 1);
        entry->sceneId = sceneId;
        changed = true;
    }
    else if (scene)
    {
        entry->sceneId =
            App_OpenScene(owner->app, scene, 0, 0xFF, reinterpret_cast<uintptr_t>(entry->world), 0, 0, 1, 1);
    }
    entry->layout = layout;

    if (!changed || !world)
        return;
    alignas(16) uint8_t message[0x40];
    WorldMessage_Init(message, 126);
    for (WorldActorEntry* it = world->actors; it < world->actorsEnd; ++it)
        it->actor->HandleMessage(message);
    WorldMessages_Post(world, message);
}

// 0x823B8728. Sets the entry's viewport slots for the layout and returns the scene to open, 0 for none.
int32_t ViewportLayoutEntry_SetUpSlots(ViewportLayoutStack* owner, ViewportLayoutEntry* entry, int32_t layout)
{
    uint32_t count;
    int32_t scene = 0;
    switch (layout)
    {
    case 1:
        count = 1;
        scene = 8;
        break;
    case 2:
        count = 2;
        scene = 9;
        break;
    case 3:
        count = 2;
        scene = 10;
        break;
    default:
        IngameView_CloseViewportScenes(owner, entry);
        count = 0;
        break;
    }
    entry->viewportCount = count;

    // Each slot takes the next viewport with a camera, or its own index when none is left.
    uint32_t viewport = 0;
    for (uint32_t i = 0; i < entry->viewportCount; ++i, ++viewport)
    {
        bool found = false;
        for (; viewport < 2; ++viewport)
        {
            if (g_viewportCameras[viewport])
            {
                found = true;
                break;
            }
        }
        entry->playerSlots[i] = found ? viewport : i;
    }
    return scene;
}

namespace
{
int32_t ViewportsInUse()
{
    int32_t count = 0;
    for (const Camera* camera : g_viewportCameras)
    {
        if (camera)
            ++count;
    }
    return count;
}

// The shared tail of Viewport_GetCameraAspect and Viewport_GetDisplayAspect: modes 0 and 2 are 4:3 and 2.35:1, or the display's
// shape if that's wider still. The rest have the display's, which was always 16:9 on the Xbox.
float AspectForMode(uint32_t mode)
{
    const auto displayWidth = static_cast<float>(g_displaySettings.width);
    const auto displayHeight = static_cast<float>(g_displaySettings.height);
    float width = displayWidth;
    float height = displayHeight;
    if (mode == 0)
    {
        width = 4.0f;
        height = 3.0f;
    }
    else if (mode == 2 && displayWidth < displayHeight * 2.35f)
    {
        width = 2.35f;
        height = 1.0f;
    }
    const float perColumn = width / SplitScreen_GetColumnCount();
    return perColumn / (height / SplitScreen_GetRowCount());
}

float ViewportOffset(uint32_t origin, uint32_t outer, uint32_t inner)
{
    return static_cast<float>(outer - inner) * 0.5f + static_cast<float>(origin);
}
} // namespace

// 0x822BC550
float SplitScreen_GetColumnCount()
{
    g_wantsStackedSplit = 1;
    const int32_t needed = g_splitIsStacked ? 3 : 2;
    return ViewportsInUse() >= needed ? 2.0f : 1.0f;
}

// 0x822BC5E0
float SplitScreen_GetRowCount()
{
    g_wantsStackedSplit = 1;
    const int32_t needed = g_splitIsStacked ? 2 : 3;
    return ViewportsInUse() >= needed ? 2.0f : 1.0f;
}

// 0x82208C50. Mode 3 defers to g_displayAspectMode.
float Viewport_GetCameraAspect()
{
    uint32_t mode = g_currentCamera->aspectMode;
    if (mode == 3)
        mode = static_cast<uint32_t>(g_displayAspectMode);
    return AspectForMode(mode);
}

// 0x822050D0
float Viewport_GetDisplayAspect()
{
    return AspectForMode(static_cast<uint32_t>(g_displayAspectMode));
}

// 0x821D6CF0. False for a viewport the layout hasn't got; with one camera in use, every viewport is the screen.
bool Viewport_GetSplitScreenRect(uint32_t viewport, float* left, float* right, float* top, float* bottom)
{
    struct Edges
    {
        float left;
        float right;
        float top;
        float bottom;
    };
    constexpr float kStackedSplit = 0.022222223f; // the stacked pair are 352 and 368 lines high at 720
    const int32_t count = ViewportsInUse();
    g_wantsStackedSplit = 1;

    Edges edges;
    if (count <= 1)
    {
        edges = {-1.0f, 1.0f, 1.0f, -1.0f};
    }
    else if (viewport == 0)
    {
        if (count == 2)
            edges = g_splitIsStacked ? Edges{-1.0f, 1.0f, 1.0f, kStackedSplit} : Edges{-1.0f, 0.0f, 1.0f, -1.0f};
        else if (count == 3)
            edges = {-1.0f, 1.0f, 1.0f, 0.0f};
        else if (count == 4)
            edges = {-1.0f, 0.0f, 1.0f, 0.0f};
        else
            return false;
    }
    else if (viewport == 1)
    {
        if (count == 2)
            edges = g_splitIsStacked ? Edges{-1.0f, 1.0f, kStackedSplit, -1.0f} : Edges{0.0f, 1.0f, 1.0f, -1.0f};
        else if (count == 3)
            edges = {-1.0f, 0.0f, 0.0f, -1.0f};
        else if (count == 4)
            edges = {0.0f, 1.0f, 1.0f, 0.0f};
        else
            return false;
    }
    else if (viewport == 2)
    {
        if (count == 3)
            edges = {0.0f, 1.0f, 0.0f, -1.0f};
        else if (count == 4)
            edges = {-1.0f, 0.0f, 0.0f, -1.0f};
        else
            return false;
    }
    else if (viewport == 3 && count == 4)
    {
        edges = {0.0f, 1.0f, 0.0f, -1.0f};
    }
    else
    {
        return false;
    }
    *left = edges.left;
    *right = edges.right;
    *top = edges.top;
    *bottom = edges.bottom;
    return true;
}

// 0x821D7CA0. The viewport's rectangle in display pixels, kept within the texture's top level.
void Viewport_GetSplitScreenPixelRect(uint32_t viewport, D3DRect* rect, D3DTexture* texture)
{
    // The Xbox leaves the edges unset for a viewport the layout hasn't got.
    float left = 0.0f;
    float right = 0.0f;
    float top = 0.0f;
    float bottom = 0.0f;
    Viewport_GetSplitScreenRect(viewport, &left, &right, &top, &bottom);

    const float width = static_cast<float>(static_cast<int32_t>(g_displaySettings.width));
    const float height = static_cast<float>(static_cast<int32_t>(g_displaySettings.height));
    rect->x1 = static_cast<int32_t>((left * 0.5f + 0.5f) * width);
    rect->y1 = static_cast<int32_t>((top * -0.5f + 0.5f) * height);
    rect->x2 = static_cast<int32_t>((right * 0.5f + 0.5f) * width);
    rect->y2 = static_cast<int32_t>((bottom * -0.5f + 0.5f) * height);

    D3DSurface* const surface = D3DTexture_GetSurfaceLevel(texture, 0);
    D3DSurfaceDesc desc;
    D3DSurface_GetDesc(surface, &desc);
    D3DResource_Release(surface);

    const int32_t rectWidth = rect->x2 - rect->x1;
    const int32_t rectHeight = rect->y2 - rect->y1;
    const int32_t textureWidth = static_cast<int32_t>(desc.width);
    const int32_t textureHeight = static_cast<int32_t>(desc.height);
    rect->x2 = rect->x1 + (rectWidth < textureWidth ? rectWidth : textureWidth);
    rect->y2 = rect->y1 + (rectHeight < textureHeight ? rectHeight : textureHeight);
}

// 0x821E2C08. Fits a rectangle of the aspect into in, centred; out keeps its depth range unless they're equal.
bool Viewport_FitAspectRect(D3DViewport* out, const D3DViewport* in, float aspect, float target)
{
    if (aspect == target)
    {
        *out = *in;
        return false;
    }
    out->width = static_cast<uint32_t>(static_cast<int32_t>(aspect / target * static_cast<float>(in->width)));
    if (out->width > in->width)
        out->width = in->width;
    out->x = static_cast<uint32_t>(static_cast<int32_t>(ViewportOffset(in->x, in->width, out->width)));
    out->height = static_cast<uint32_t>(static_cast<int32_t>(target / aspect * static_cast<float>(in->height)));
    if (out->height > in->height)
        out->height = in->height;
    out->y = static_cast<uint32_t>(static_cast<int32_t>(ViewportOffset(in->y, in->height, out->height)));
    return true;
}

// 0x822BC488. Applies a pending aspect change to the active camera's viewport.
void Viewport_ApplyAspect()
{
    if (!g_viewportIsStale)
        return;
    const float aspect = Viewport_GetCameraAspect();
    const float target = Viewport_GetDisplayAspect();
    const auto* viewport = reinterpret_cast<const D3DViewport*>(&g_currentCamera->viewportX);
    g_currentViewport = *viewport;
    Viewport_FitAspectRect(&g_currentViewport, viewport, aspect, target);
    D3DDevice_SetViewport(g_device, &g_currentViewport);
    g_currentCamera->viewportAspect = aspect / target;
    g_viewportIsStale = 0;
}

// 0x823A8438. Projects point to the screen, in layout units, returning 0 when it's behind the camera; visible gets
// whether it's that near the centre in clip space. In a viewport that isn't full height boundY is narrowed.
int32_t Viewport_ProjectToScreen(const float* point, float* out, int32_t* visible, int32_t useView, int32_t viewport,
                                 float boundX, float boundY, float offsetY, int32_t noOffset)
{
    Restart_Begin();
    Viewport_ApplyAspect();
    Restart_Finish();
    Viewport_ApplyAspect();

    float low = boundY;
    float high = boundY;
    if (g_currentViewport.height < g_displaySettings.height)
    {
        const float narrowed = 1.0f - (1.0f - boundY) * 2.0f;
        if (g_currentViewport.y)
            low = narrowed;
        else
            high = narrowed;
    }

    const Matrix44& view =
        useView && g_viewportViews[viewport].isActive ? g_viewportViews[viewport].view : g_viewMatrix;
    const Vec4 p{point[0], point[1], point[2], 1.0f};
    const auto transform = [](const Vec4& v, const Matrix44& m) {
        return Vec4{v.x * m.r[0].x + v.y * m.r[1].x + v.z * m.r[2].x + v.w * m.r[3].x,
                    v.x * m.r[0].y + v.y * m.r[1].y + v.z * m.r[2].y + v.w * m.r[3].y,
                    v.x * m.r[0].z + v.y * m.r[1].z + v.z * m.r[2].z + v.w * m.r[3].z,
                    v.x * m.r[0].w + v.y * m.r[1].w + v.z * m.r[2].w + v.w * m.r[3].w};
    };
    const Vec4 eye = transform(p, view);
    if (eye.z > -0.00001f) // 0x8210A0C0
    {
        if (visible)
            *visible = 0;
        return 0;
    }
    const Vec4 clip = transform(eye, g_projectionMatrix);
    float x = 0.0f;
    float y = 0.0f;
    if (clip.w != 0.0f)
    {
        const float inv = 1.0f / clip.w;
        x = inv * clip.x;
        y = inv * clip.y;
    }
    if (visible)
    {
        const float shifted = y + offsetY;
        *visible = !(x < -boundX) && x < boundX && !(shifted < -low) && shifted < high;
    }
    const float scale = Layout_PixelsPerUnit();
    out[0] = Math_Remap(x, -1.0f, 1.0f, 0.0f, static_cast<float>(g_currentViewport.width) / scale);
    out[1] = Math_Remap(y, -1.0f, 1.0f, static_cast<float>(g_currentViewport.height) / scale, 0.0f);
    if (!noOffset)
    {
        out[0] = static_cast<float>(g_currentViewport.x) / scale + out[0];
        out[1] = static_cast<float>(g_currentViewport.y) / scale + out[1];
    }
    return 1;
}

namespace
{
// 0x82D99BF8: per aspect mode, the ratio, a size and the default focal length.
constexpr float kAspectModeLenses[3][3] = {{0x1.555556p+0f, 0x1.F16F00p+3f, 0x1.DDC7D0p+3f},
                                      {0x1.C71C72p+0f, 0x1.800C4Ap+4f, 0x1.70DFEAp+4f},
                                      {0x1.2CCCCCp+1f, 0x1.800C4Ap+4f, 0x1.70DFEAp+4f}};

// The inlined XMQuaternionRotationRollPitchYawFromVector, then XMQuaternionNormalize.
Vec4 QuaternionFromAngles(float x, float y, float z)
{
    constexpr float kTwoPi = 6.28318548f;         // 0x820010F0's y
    constexpr float kInverseTwoPi = 0.159154937f; // 0x820010F0's w
    const float angles[3] = {x, y, z};
    float s[3];
    float c[3];
    for (int i = 0; i < 3; ++i)
    {
        const float half = angles[i] * 0.5f;
        const float turns = std::nearbyint(half * kInverseTwoPi);
        Math_SeriesSinCos(std::fmaf(-turns, kTwoPi, half), &s[i], &c[i]);
    }
    const Vec4 q{c[1] * s[0] * c[2] - s[1] * c[0] * s[2], c[1] * s[0] * s[2] + s[1] * c[0] * c[2],
                 c[1] * c[0] * s[2] - s[1] * s[0] * c[2], c[1] * c[0] * c[2] + s[1] * s[0] * s[2]};
    const float lengthSq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (lengthSq == 0.0f)
        return Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    const float scale = 1.0f / std::sqrt(lengthSq);
    return Vec4{q.x * scale, q.y * scale, q.z * scale, q.w * scale};
}
} // namespace

// 0x821E4540. Mode 3 is a fixed 55 degrees; the Camera_Init default focal length takes the mode's own. The graphics
// options' share of it is the port's.
void Camera_FovFromFocalLength(int32_t mode, float* fov, float focalLength)
{
    constexpr float kWidest = 150.0f;
    if (mode == 3)
    {
        *fov = 55.0f;
    }
    else
    {
        if (focalLength == 23.054667f)
            focalLength = kAspectModeLenses[mode][2];
        *fov = Math_AtanFast(kAspectModeLenses[mode][1] / (focalLength * 2.0f)) * 114.59155f;
    }
    *fov = std::min(*fov * g_graphicsQuality.fieldOfView, std::max(*fov, kWidest));
}

float Camera_FocalLengthFromFov(int32_t mode, float fov)
{
    return kAspectModeLenses[std::clamp(mode, 0, 2)][1] / (2.0f * std::tan(fov / 114.59155f));
}

// 0x822BB8F0. Rebuilds the view matrices from the current camera while g_viewIsStale asks for it.
void Restart_Begin()
{
    DrawContext* const context = g_drawContexts[0];
    if (!g_viewIsStale || g_hasPixelProjection)
        return;

    Viewport_ApplyAspect();
    int32_t mode = static_cast<int32_t>(g_currentCamera->aspectMode);
    if (mode == 3)
        mode = g_displayAspectMode;
    Camera_FovFromFocalLength(mode, &g_cameraFov, g_currentCamera->focalLength);
    const float height = static_cast<float>(g_currentViewport.height);
    float sine;
    float cosine;
    Math_SinCos(g_cameraFov * 0.0087266462f, &sine, &cosine);
    g_currentCamera->projectionScale = cosine / sine * height * 0.5f;

    Camera* const camera = g_currentCamera;
    if (camera->flags & kCameraFlagUsesAngles)
        camera->rotation = QuaternionFromAngles(camera->pitch, camera->yaw, camera->roll);

    // The view: move by the negated position, then turn by the conjugate.
    const Vec4& q = camera->rotation;
    const Vec4& position = camera->position;
    const Matrix44 translation{{{1.0f, 0.0f, 0.0f, 0.0f},
                                {0.0f, 1.0f, 0.0f, 0.0f},
                                {0.0f, 0.0f, 1.0f, 0.0f},
                                {-position.x, -position.y, -position.z, 1.0f}}};
    g_viewMatrix =
        Matrix44_Multiply(translation, Matrix44_RotationQuaternion(Vec4{-q.x, -q.y, -q.z, q.w}));
    DrawContext_SetView(context, &g_viewMatrix);

    // v68, (0, 0, -1, 0), turned by the camera.
    constexpr Vec4 kForward{kVecNegUnitZ.x, kVecNegUnitZ.y, kVecNegUnitZ.z, kVecNegUnitZ.w};
    g_cameraForward = Vec3_Normalize(Quat_Rotate(g_currentCamera->rotation, kForward));
    g_inverseViewMatrix = Matrix_Inverse(g_viewMatrix);
    g_viewIsStale = 0;
}

// 0x822BC0E0. Rebuilds the projection and g_cameraFrustum while g_projectionIsStale asks for it.
void Restart_Finish()
{
    DrawContext* const context = g_drawContexts[0];
    if (!g_projectionIsStale || g_hasPixelProjection)
        return;

    constexpr float kFarLimit = 5000.0f; // flt_82000AE0
    if (g_currentCamera->farPlane > kFarLimit)
        g_currentCamera->farPlane = kFarLimit;
    const float farZ = g_currentCamera->farPlane;
    const float nearZ = g_currentCamera->nearPlane;
    const float aspect = Viewport_GetCameraAspect();
    float sine;
    float cosine;
    Math_SinCosWrapped(&sine, &cosine, g_cameraFov * kDegreesToRadians * 0.5f);
    const float yScale = cosine / sine;
    const float zScale = farZ / (nearZ - farZ);
    g_projectionMatrix = Matrix44{{{yScale / aspect, 0.0f, 0.0f, 0.0f},
                               {0.0f, yScale, 0.0f, 0.0f},
                               {0.0f, 0.0f, zScale, -1.0f},
                               {0.0f, 0.0f, zScale * nearZ, 0.0f}}};
    Viewport_ApplyAspect();

    const float helperFar = g_currentCamera->farPlane;
    const float helperNear = g_currentCamera->nearPlane;
    Frustum_FromCamera(g_cameraFov, Viewport_GetCameraAspect(), helperNear, helperFar, &g_inverseViewMatrix, &g_cameraFrustum);
    DrawContext_SetProjection(context, &g_projectionMatrix);
    g_projectionIsStale = 0;
}

namespace
{
float Dot3(const float* a, const float* b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
} // namespace

// 0x8221DE68. Builds the corners and planes of the view volume, then moves them by the matrix's rows.
void Frustum_FromCamera(float fov, float aspect, float nearZ, float farZ, const Matrix44* matrix,
                           Frustum* out)
{
    float sine;
    float cosine;
    Math_SinCos(fov * 0.0087266462f, &sine, &cosine);
    const float tangent = sine / cosine;
    const float x = tangent * aspect * farZ;
    const float y = tangent * farZ;
    const float points[6][3] = {{-x, y, -farZ}, {x, y, -farZ}, {-x, -y, -farZ},
                                {x, -y, -farZ}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -nearZ}};
    float normals[6][3] = {{-farZ, 0.0f, x}, {farZ, 0.0f, x},     {0.0f, farZ, y},
                           {0.0f, -farZ, y}, {0.0f, 0.0f, -farZ}, {0.0f, 0.0f, nearZ}};
    // The Xbox scales by the reciprocal square root estimate alone.
    for (float* normal : normals)
    {
        const float scale = 1.0f / std::sqrt(normal[0] * normal[0] + normal[2] * normal[2] + normal[1] * normal[1]);
        normal[0] *= scale;
        normal[1] *= scale;
        normal[2] *= scale;
    }

    const Vec4* rows = matrix->r;
    for (int i = 0; i < 6; ++i)
    {
        const float* n = normals[i];
        out->planes[i][0] = n[0] * rows[0].x + n[1] * rows[1].x + n[2] * rows[2].x;
        out->planes[i][1] = n[0] * rows[0].y + n[1] * rows[1].y + n[2] * rows[2].y;
        out->planes[i][2] = n[0] * rows[0].z + n[1] * rows[1].z + n[2] * rows[2].z;
    }
    for (int i = 0; i < 6; ++i)
    {
        const float* p = points[i];
        out->points[i][0] = p[0] * rows[0].x + p[1] * rows[1].x + p[2] * rows[2].x + rows[3].x;
        out->points[i][1] = p[0] * rows[0].y + p[1] * rows[1].y + p[2] * rows[2].y + rows[3].y;
        out->points[i][2] = p[0] * rows[0].z + p[1] * rows[1].z + p[2] * rows[2].z + rows[3].z;
    }
    for (int i = 0; i < 4; ++i)
        out->planes[i][3] = Dot3(out->planes[i], out->points[4]);
    out->planes[4][3] = Dot3(out->points[0], out->planes[4]);
    out->planes[5][3] = Dot3(out->points[5], out->planes[5]);
}

// 0x82A03D50. Tests the box between corners a and b against the outward planes: 0 when it's wholly outside one,
// 1 when it crosses one, 2 when it's inside all six.
int32_t Frustum_TestBox(const Frustum* view, const Vec4* a, const Vec4* b)
{
    const float boxA[3] = {a->x, a->y, a->z};
    const float boxB[3] = {b->x, b->y, b->z};
    bool outside = false;
    bool crosses = false;
    for (const float* plane : view->planes)
    {
        float nearest = -plane[3];
        float farthest = -plane[3];
        for (int i = 0; i < 3; ++i)
        {
            const bool positive = plane[i] > 0.0f;
            nearest += plane[i] * (positive ? boxA[i] : boxB[i]);
            farthest += plane[i] * (positive ? boxB[i] : boxA[i]);
        }
        outside |= nearest > 0.0f;
        crosses |= farthest > 0.0f;
    }
    if (outside)
        return 0;
    return crosses ? 1 : 2;
}

// 0x821F45B8. Makes the viewport's camera with that name its active one; with flag 2 it first takes the old
// camera's position, and with flag 1 also faces the old camera's way.
bool CameraList_SelectByName(uint32_t viewport, const char* name)
{
    Camera* camera = g_viewportCameraLists[viewport].first;
    while (camera && String_CompareNoCase(camera->name, name) != 0)
        camera = camera->next;
    if (!camera)
        return false;

    Camera* const active = g_viewportCameras[viewport];
    if ((camera->flags & 2) && active && !(active->flags & 4))
    {
        camera->position = active->position;
        if (camera->flags & kCameraFlagUsesAngles)
        {
            Vec4 direction;
            Camera_GetDirection(g_viewportCameras[viewport], &direction);
            const Vec4 back{-direction.x, -direction.y, -direction.z, -direction.w};
            Vector3_ToPitchYaw(&camera->pitch, &camera->yaw, back);
            camera->roll = 0.0f;
        }
        else
        {
            Camera_GetRotation(g_viewportCameras[viewport], &camera->rotation);
        }
    }
    g_viewportCameras[viewport] = camera;
    return true;
}

// 0x822BC670. Links the camera in ahead of the first with no higher priority, and makes it the viewport's
// active camera when there is none or it went first.
void CameraSystem_AddCamera(uint32_t viewport, Camera* camera, int32_t priority)
{
    camera->priority = static_cast<uint32_t>(priority);
    // The list head stands in for a camera, as its two links match the first two fields.
    Camera* node = reinterpret_cast<Camera*>(&g_viewportCameraLists[viewport]);
    for (Camera* prev = node->previous; prev; prev = prev->previous)
        node = prev;
    while (Camera* const next = node->next)
    {
        node = next;
        if (priority >= static_cast<int32_t>(next->priority))
        {
            node = node->previous;
            break;
        }
    }
    Camera* const after = node->next;
    node->next = camera;
    camera->previous = node;
    camera->next = after;
    if (after)
        after->previous = camera;
    if (!g_viewportCameras[viewport] || g_viewportCameraLists[viewport].first == camera)
        CameraList_SelectByName(viewport, camera->name);
    CameraSystem_LayoutSplitScreen();
    Hooks_Call(31, 0);
}

// 0x821B8DF8. With flag 1 the camera takes the rotation as angles, turned half way round; otherwise as is.
void Camera_SetRotation(Camera* camera, const Vec4* rotation)
{
    if (!(camera->flags & kCameraFlagUsesAngles))
    {
        camera->rotation = *rotation;
        return;
    }
    const Vec4 q = *rotation;
    float a;
    float b;
    float c;
    Euler_FromQuaternion(&q, 0, &a, &b, &c);
    camera->pitch = -a;
    camera->roll = c;
    camera->yaw = b + 3.14159274f; // flt_82109804
}

// 0x822BD840. Turns the camera to face the point and keeps the point in lookAt; with flag 1 it takes the angles.
void Camera_LookAt(Camera* camera, const Vec4* target)
{
    float pitch;
    float yaw;
    Vector3_ToPitchYaw(&pitch, &yaw, Vec4{camera->position.x - target->x, camera->position.y - target->y,
                                          camera->position.z - target->z, camera->position.w - target->w});
    if (camera->flags & kCameraFlagUsesAngles)
    {
        camera->pitch = pitch;
        camera->yaw = yaw;
        camera->roll = 0.0f;
    }
    else
    {
        const Vec4 rotation = QuaternionFromAngles(pitch, yaw, 0.0f);
        Camera_SetRotation(camera, &rotation);
    }
    camera->lookAt = *target;
}

// 0x822BC730. Unlinks the camera; when a viewport was using it, the viewport's first camera takes over.
void CameraSystem_RemoveCamera(Camera* camera)
{
    if (camera->previous)
        camera->previous->next = camera->next;
    if (camera->next)
        camera->next->previous = camera->previous;
    camera->previous = nullptr;
    camera->next = nullptr;

    for (uint32_t viewport = 0; viewport < 2; ++viewport)
    {
        if (g_viewportCameras[viewport] != camera)
            continue;
        Camera* const first = g_viewportCameraLists[viewport].first;
        if (first)
        {
            CameraList_SelectByName(viewport, first->name);
            g_currentCamera = first;
            g_viewIsStale = 1;
            g_projectionIsStale = 1;
            g_hasPixelProjection = 0;
            dword_82E1B6C8 = 1;
            g_viewportIsStale = 1;
        }
        else
        {
            g_currentCamera = &g_mainCamera;
            g_viewportCameras[viewport] = nullptr;
        }
        break;
    }
    CameraSystem_LayoutSplitScreen();
    Hooks_Call(31, 0);
}

// 0x822BD358. Splits the display between the viewports with a camera: two sit side by side, or with
// g_splitIsStacked are stacked 352 and 368 lines of 720 high with a wider field of view.
void CameraSystem_LayoutSplitScreen()
{
    const uint32_t upperHeight = g_displaySettings.height * 352 / kLayoutHeight;
    const int32_t count = ViewportsInUse();
    for (uint32_t viewport = 0; viewport < 2; ++viewport)
    {
        if (!g_viewportCameras[viewport])
            continue;
        for (Camera* camera = g_viewportCameraLists[viewport].first; camera; camera = camera->next)
        {
            camera->viewportX = 0;
            camera->viewportY = 0;
            camera->width = g_displaySettings.width;
            camera->height = g_displaySettings.height;
            camera->minZ = 1.0f;
            camera->maxZ = 0.0f;
            float fov = 23.054667f;
            if (count == 2)
            {
                g_wantsStackedSplit = 1;
                if (g_splitIsStacked)
                {
                    if (viewport == 0)
                    {
                        camera->height = upperHeight;
                    }
                    else
                    {
                        camera->viewportY = upperHeight;
                        camera->height = g_displaySettings.height - upperHeight;
                    }
                    fov = 35.054668f;
                }
                else
                {
                    camera->width >>= 1;
                    if (viewport != 0)
                        camera->viewportX = camera->width;
                }
            }
            else if (count > 2)
            {
                camera->width >>= 1;
                camera->height >>= 1;
                if (viewport % 2)
                    camera->viewportX = camera->width;
                if (viewport > 1)
                    camera->viewportY = camera->height;
            }
            camera->focalLength = fov;
        }
    }
}

int32_t s_ignoresCameraEffects; // 0x82DE97D4, read by CameraEffects_Apply; nothing sets it

namespace
{
// The inlined XMQuaternionRotationRollPitchYaw with its factors in another order, which the camera's quaternion
// path uses to turn the angles Euler_FromQuaternion gave back.
Vec4 CameraQuatFromAngles(const float* angles)
{
    const float sx = std::sin(angles[0] * 0.5f), cx = std::cos(angles[0] * 0.5f);
    const float sy = std::sin(angles[1] * 0.5f), cy = std::cos(angles[1] * 0.5f);
    const float sz = std::sin(angles[2] * 0.5f), cz = std::cos(angles[2] * 0.5f);
    return Vec4{cy * sx * cz - sy * cx * sz, sy * cx * cz + cy * sx * sz, cy * cx * sz - sy * sx * cz,
                cy * cx * cz + sy * sx * sz};
}
} // namespace

// 0x822BC8E8. Makes the camera current. With update it runs the camera effects on its angles (flag 1) or its
// rotation, and with a world passes its depthOfField values to the world's; true when there's a world.
bool Camera_MakeCurrent(GameWorld* world, int32_t viewport, Camera* camera, int32_t update)
{
    if (!camera)
        return false;
    if (update)
    {
        if (camera->flags & kCameraFlagUsesAngles)
        {
            CameraEffects_Apply(&camera->position, &camera->pitch);
            camera->rotation = Quat_Normalize(Quat_FromEuler(&camera->pitch));
        }
        else
        {
            const Vec4 rotation = camera->rotation;
            float angles[3];
            Euler_FromQuaternion(&rotation, 0, &angles[0], &angles[1], &angles[2]);
            CameraEffects_Apply(&camera->position, angles);
            camera->rotation = Quat_Normalize(CameraQuatFromAngles(angles));
        }
        if (world)
        {
            WorldDepthOfField* const block = world->depthOfField;
            const bool values = (camera->flags & kCameraFlagDepthOfField) && !(camera->flags & 0xA0);
            if (values)
            {
                for (int i = 0; i < 5; ++i)
                    block->overrideRanges[i] = camera->depthOfField[i];
            }
            block->usesOverride = values;
            world->environment->isUnderwater[viewport] = (camera->flags & 0xA0) != 0;
            world->environment->usesOtherWaterColor[viewport] = (camera->flags >> 8) & 1;
        }
    }
    if (!(camera->flags & 0x40))
        camera->aspectMode = 3;
    g_currentCamera = camera;
    g_viewIsStale = 1;
    g_projectionIsStale = 1;
    g_hasPixelProjection = 0;
    dword_82E1B6C8 = 1;
    g_viewportIsStale = 1;
    Restart_Begin();
    Viewport_ApplyAspect();
    Restart_Finish();
    return world != nullptr;
}

// 0x82248958. Fits the camera's near and far planes to the world through the current view, then applies them.
bool Camera_FitDepthToWorld(GameWorld* world, int32_t viewport, Camera* camera)
{
    const Matrix44 view = g_viewMatrix;
    World_GetDepthRange(world, &view, &camera->nearPlane, &camera->farPlane);
    g_currentCamera->nearPlane = camera->nearPlane;
    g_currentCamera->farPlane = camera->farPlane;
    g_projectionIsStale = 1;
    Game_ProcessPendingReset(0);
    return true;
}

// 0x82249490. The near plane is 0.1; the far plane reaches 10 past the world's farthest corner in view, or is 150
// without corners.
void World_GetDepthRange(const GameWorld* world, const Matrix44* view, float* nearZ, float* farZ)
{
    float farthest = 150.0f; // flt_82107E08
    if (world->bounds.isSet)
    {
        const Matrix44 m = *view;
        float depth[8];
        for (int i = 0; i < 8; ++i)
        {
            const Vec4& p = world->bounds.corners[i];
            depth[i] = -(p.x * m.r[0].z + (p.y * m.r[1].z + (p.z * m.r[2].z + m.r[3].z)));
        }
        float nearest = depth[0];
        farthest = depth[0];
        for (int i = 1; i < 8; ++i)
        {
            if (depth[i] < nearest)
                nearest = depth[i];
            else if (depth[i] > farthest)
                farthest = depth[i];
        }
        farthest += 10.0f; // flt_821089C0
    }
    *nearZ = 0.1f; // flt_820FF3BC
    *farZ = farthest;
    const float least = *nearZ + 0.1f;
    if (!(farthest >= least))
        *farZ = least;
}

// 0x8226EE40. Adds each running camera effect to the position or angles, scaled down with distance when it has a
// position.
void CameraEffects_Apply(Vec4* position, float* angles)
{
    if (s_ignoresCameraEffects)
        return;
    const Vec4 at = *position;
    for (CameraEffectLink* link = g_cameraEffects.next; link; link = link->next)
    {
        const CameraEffect* const effect = static_cast<const CameraEffect*>(link);
        float scale = 1.0f;
        if (effect->hasPosition)
        {
            const float dx = at.x - effect->position.x;
            const float dy = at.y - effect->position.y;
            const float dz = at.z - effect->position.z;
            const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
            const float falloff = Math_Remap(distance, effect->nearDistance, effect->farDistance, 1.0f, 0.0f);
            scale = falloff - effect->minFalloff >= 0.0f ? falloff : effect->minFalloff;
            if (scale == 0.0f)
                continue;
        }
        float amount;
        if (!effect->state)
            continue;
        if (effect->state <= 2)
            amount = effect->offset;
        else if (effect->state <= 4)
            amount = effect->offsetSign * effect->offset;
        else
            continue;
        CameraEffect_ApplyOffset(effect->kind, position, angles, amount * scale);
    }
}

// 0x822BD650. Kinds 0 to 2 move the position along y, x or z turned by the angles; kind 3 adds to the second angle.
void CameraEffect_ApplyOffset(uint8_t kind, Vec4* position, float* angles, float amount)
{
    if (kind < 3)
    {
        Vec4 offset{0.0f, 0.0f, 0.0f, 0.0f};
        if (kind == 0)
            offset.y = amount;
        else if (kind == 1)
            offset.x = amount;
        else
            offset.z = amount;
        const Vec4 turned = Vector3_RotateByEulerXYZ(angles, offset);
        *position = Vec4{position->x + turned.x, position->y + turned.y, position->z + turned.z,
                         position->w + turned.w};
    }
    else if (kind == 3)
    {
        angles[1] += amount;
    }
}
