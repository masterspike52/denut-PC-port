#include "game/info_point_display.h"

#include <cmath>

#include "core/array.h"
#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/app.h"
#include "game/challenges.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/game_callback3.h"
#include "game/ingame_view.h"
#include "game/loading_screen.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/transitions.h"
#include "game/worlds.h"
#include "libraries/xui.h"

namespace
{
constexpr int kInfoPoint = 25; // IngameView::sceneIds index, 0x124
constexpr int32_t kInfoPointSceneIndex = 60;
constexpr int32_t kInfoPointButtonMenu = 0x100;
constexpr int32_t kObjMsgObjectGetScale = 150;
constexpr uint32_t kLoadVehicleAwardMode = 4;
constexpr uint32_t kFlagYAxisInverted = 0x3F; // Player_SetFlag's set 1
constexpr int kPadKindUser = 3;
constexpr int32_t kAllButtonMenus = 4094;
constexpr int32_t kOpenSound = 6;  // frontend sound 6
constexpr int32_t kCloseSound = 7; // frontend sound 7
constexpr uint32_t kAllGroups = 0xFFFF;
constexpr float kPreviewTilt = 0.34906584f; // flt_82109ABC, 20 degrees
constexpr float kSpinSpeed = 2.0f;
constexpr int kModelBoundsSlot = 5; // chunk 5: its centre at 0x04
constexpr int32_t kFirstGroupSize = 20;
constexpr int32_t kLastGroupSize = 3;
constexpr int32_t kTextSize = 2048;

// objMsgId_Object_GetPosition, 32 bytes on the Xbox.
struct PositionMessage : WorldMessage
{
    int32_t wantsMiddle; // set by the asker
    uint8_t unk08[8];
    Vec4 position;    // 0x10, the position
};

// objMsgId_Object_GetScale, 8 bytes on the Xbox.
struct ScaleMessage : WorldMessage
{
    float scale; // 0x04, 1 unless the object scales it
};

void Send(Object* object, void* message)
{
    reinterpret_cast<WorldEntityObject*>(object)->HandleMessage(message);
}

void SelectCamera(Camera* camera)
{
    g_currentCamera = camera;
    g_viewIsStale = 1;
    g_projectionIsStale = 1;
    g_hasPixelProjection = 0;
    dword_82E1B6C8 = 1;
    g_viewportIsStale = 1;
}

// The change, limited to step either way.
float Approach(float change, float step)
{
    change = change + step >= 0.0f ? change : -step;
    return change - step >= 0.0f ? step : change;
}

// Keeps value within [margin, size - margin].
float ClampToMargin(float value, float margin, float size)
{
    value = value - margin >= 0.0f ? value : margin;
    return value - (size - margin) >= 0.0f ? size - margin : value;
}

// The stick value squared, keeping its sign; at rest the speed decays.
float StickVelocity(float stick, float velocity, float decay)
{
    if (std::fabs(stick) > 0.01f)
        return std::fabs(stick) * stick;
    velocity *= decay;
    return std::fabs(velocity) >= 0.1f ? velocity : 0.0f;
}
} // namespace

// 0x8255A340. The badges, the crosshair texture and both cursors, centred on a 640x320 screen and hidden.
LevelDisplay* LevelDisplay_Create(GameWorld* world)
{
    auto* const display = static_cast<LevelDisplay*>(Mem_Alloc(sizeof(LevelDisplay)));
    auto* const badges = static_cast<ObjectHealthBadges*>(Mem_Alloc(sizeof(ObjectHealthBadges)));
    InlineArray_Init(&badges->badges, sizeof(ObjectHealthBadge), 6, 0);
    badges->world = world;
    badges->isShown = 1;
    display->healthBadges = badges;
    display->world = world;
    display->unlockedBlocks = nullptr;
    InlineArray_Init(&display->awardedVehicles, 4, 3, 0);

    AssetId id;
    NamedAssets_Find("crosshairtexture", &id);
    display->crosshairTexture = static_cast<const TextureRecord*>(Asset_Get(&id, 0));
    display->crosshairHalfWidth = static_cast<float>(TextureRecord_GetWidth(display->crosshairTexture)) * 0.5f;
    display->crosshairHalfHeight = static_cast<float>(TextureRecord_GetHeight(display->crosshairTexture)) * 0.5f;
    display->cursorWorld = world;
    for (CrosshairCursor& cursor : display->cursors)
    {
        cursor.x = Layout_Width() * 0.5f;
        cursor.y = 320.0f;
        cursor.velocityX = 0.0f;
        cursor.velocityY = 0.0f;
        cursor.isShown = 0;
        cursor.player = nullptr;
    }
    for (InfoPointView& view : display->infoPointViews)
        view.cameraAdded = 0;
    return display;
}

// 0x821CA708. Opens the component info for a queued component list and the award menu for queued awards, once
// nothing shows them.
void LevelDisplay_Update(LevelDisplay* display, float frameTime)
{
    ObjectHealthBadges* const badges = display->healthBadges;
    auto* const end = InlineArray_End<ObjectHealthBadge>(badges->badges);
    for (auto* badge = InlineArray_Begin<ObjectHealthBadge>(badges->badges); badge < end; ++badge)
        ObjectHealthBadge_Update(badges, badge, frameTime);

    Array* const components = display->unlockedBlocks;
    if (components && components->end != components->begin && !display->world->cutscenePlayer->current)
    {
        ComponentInfoParams params{};
        params.components = components;
        params.canToggleClass = 1;
        IngameView_ShowComponentInfo(g_app->layoutStack, g_session.players[0], &params);
        display->unlockedBlocks = nullptr;
    }
    if (display->awardedVehicles.end != display->awardedVehicles.data &&
        !IngameView_GetLoadVehicleScene(g_app->layoutStack, g_session.players[0]))
    {
        IngameView_ShowLoadVehicle(g_session.players[0], 0, 0, kLoadVehicleAwardMode, nullptr, 0);
        display->awardedVehicles.count = 0;
        display->awardedVehicles.end = display->awardedVehicles.data;
    }
    LevelDisplay_UpdateCursors(display, frameTime);
}

// 0x821CA838. The vertical axis follows the user's inverted-Y setting only for a user's pad.
void LevelDisplay_UpdateCursors(LevelDisplay* display, float frameTime)
{
    Viewport_ApplyAspect();
    const float width = static_cast<float>(g_currentViewport.width) / Layout_PixelsPerUnit();
    Viewport_ApplyAspect();
    const float height = static_cast<float>(g_currentViewport.height) / Layout_PixelsPerUnit();
    for (CrosshairCursor& cursor : display->cursors)
    {
        if (!cursor.isShown)
            continue;
        WorldPad* const pad = cursor.player->pad;
        const PadSample& sample = pad->state.samples[pad->state.latestIndex];
        const float decay =
            static_cast<float>(std::pow(static_cast<double>(0.85f), static_cast<double>(frameTime * 60.0f)));
        cursor.velocityX = StickVelocity(sample.leftX, cursor.velocityX, decay);
        cursor.velocityY = StickVelocity(sample.leftY, cursor.velocityY, decay);

        const float speed = width * frameTime * 0.8f;
        cursor.x = ClampToMargin(speed * cursor.velocityX + cursor.x, display->crosshairHalfWidth, width);
        bool inverted = false;
        if (pad->kind == kPadKindUser)
        {
            const Profile* const user = pad->getProfile(pad);
            inverted = (user->globalFlags->data[kFlagYAxisInverted >> 3] & (1 << (kFlagYAxisInverted & 7))) != 0;
        }
        const float y = inverted ? speed * cursor.velocityY + cursor.y : cursor.y - speed * cursor.velocityY;
        cursor.y = ClampToMargin(y, display->crosshairHalfHeight, height);
    }
}

// 0x825565D0. The Xbox checks the badge's bottom edge twice and never its top.
void ObjectHealthBadge_Update(ObjectHealthBadges* badges, ObjectHealthBadge* badge,
                                float frameTime)
{
    badge->isOnScreen = 0;
    const float fade = badge->fade;
    const float target = badge->targetFade;
    if (fade < target - 0.001f || fade > target + 0.001f)
        badge->fade = Approach(target - fade, badge->fadeSpeed * frameTime) + fade;

    GameWorld* const world = badges->world;
    if (!world->holds.holdCounts[1] && world->holds.releaseTimers[1] <= 0.0f && Transitions_IsIdle())
    {
        PositionMessage position{};
        WorldMessage_Init(&position, kObjMsgObjectGetPosition);
        position.wantsMiddle = 1;
        Send(badge->object, &position);
        Vec4 point = position.position;
        Camera* const camera = g_viewportCameras[badge->viewport];
        if (!camera)
            return;
        const float dx = point.x - camera->position.x;
        const float dy = point.y - camera->position.y;
        const float dz = point.z - camera->position.z;
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (distance < 80.0f)
        {
            const float nearDistance = distance - 5.0f >= 0.0f ? distance : 5.0f;
            const float clamped = nearDistance - 50.0f >= 0.0f ? 50.0f : nearDistance;
            const float t = (clamped - 5.0f) * 0.022222223f;
            ScaleMessage scale{};
            WorldMessage_Init(&scale, kObjMsgObjectGetScale);
            scale.scale = 1.0f;
            Send(badge->object, &scale);
            point.y = Math_Remap(t, 0.0f, 1.0f, 0.8f, 2.152f) * scale.scale + point.y;

            Camera* const saved = g_currentCamera;
            SelectCamera(camera);
            Restart_Begin();
            Viewport_ApplyAspect();
            Restart_Finish();
            float screen[4] = {};
            int32_t visible = 0;
            const int32_t onScreen = Viewport_ProjectToScreen(&point.x, screen, &visible, 0, 0, 1.0f, 1.0f, 0.0f, 0);
            if (saved)
                SelectCamera(saved);
            else
                g_currentCamera = &g_mainCamera;

            if (onScreen)
            {
                const int32_t screenWidth = static_cast<int32_t>(Layout_Width());
                const int32_t screenHeight = kLayoutHeight;
                badge->screenX = screen[0];
                badge->screenY = screen[1];
                const float size = Math_Remap(t, 0.0f, 1.0f, 0.8f, 0.5f);
                badge->distanceScale = size;
                float halfWidth;
                float halfHeight;
                if (badge->isGauge)
                {
                    halfWidth = badge->gaugeSize * size * 0.5f;
                    halfHeight = halfWidth;
                    badge->screenX = screen[0] - halfWidth;
                    badge->screenY = screen[1] - halfWidth;
                }
                else
                {
                    halfWidth = static_cast<float>(TextureRecord_GetWidth(badge->texture)) * badge->distanceScale * 0.5f;
                    halfHeight = static_cast<float>(TextureRecord_GetHeight(badge->texture)) * badge->distanceScale * 0.5f;
                }
                const int32_t left = static_cast<int32_t>(badge->screenX - halfWidth);
                const int32_t right = static_cast<int32_t>(badge->screenX + halfWidth);
                const int32_t bottom = static_cast<int32_t>(badge->screenY + halfHeight);
                if (left >= 0 && left < screenWidth && right >= 0 && right < screenWidth && bottom >= 0 &&
                    bottom < screenHeight)
                {
                    badge->isOnScreen = 1;
                    const float farDistance = distance - 40.0f >= 0.0f ? distance : 40.0f;
                    const float fadeOut = farDistance - 80.0f >= 0.0f ? 80.0f : farDistance;
                    badge->alpha = Math_Remap((fadeOut - 40.0f) * 0.025f, 0.0f, 1.0f, 255.0f, 0.0f) * badge->fade;
                }
            }
        }
    }

    if (badge->isOnScreen)
    {
        WorldMessageHealth health{};
        WorldMessage_Init(&health, kObjMsgObjectGetHealth);
        Send(badge->object, &health);
        badge->health = health.health;
        badge->pulses = health.isDestroyed;
    }
}

// 0x825563A0
void ObjectHealthBadges_Add(ObjectHealthBadges* badges, int32_t viewport, Object* object, int32_t sized,
                   const AssetId* texture, const AssetId* containerBack, const AssetId* containerFront, const AssetId* fluidColour, float size,
                   float fade, const AssetId* fluidSurface, const AssetId* bubble)
{
    auto* const badge = static_cast<ObjectHealthBadge*>(InlineArray_Push(&badges->badges));
    if (!badge)
        return;
    const auto load = [](const AssetId* id) { return id ? Asset_Get(id, 0) : nullptr; };
    badge->object = object;
    badge->isGauge = sized;
    badge->texture = static_cast<const TextureRecord*>(load(texture));
    badge->gaugeTextures[0] = load(containerBack);
    badge->gaugeTextures[1] = load(containerFront);
    badge->gaugeTextures[2] = load(fluidColour);
    badge->gaugeTextures[3] = load(fluidSurface);
    badge->gaugeTextures[4] = load(bubble);
    badge->gaugeSize = size;
    badge->fade = fade;
    badge->targetFade = fade;
    badge->viewport = viewport;
    badge->isOnScreen = 0;
    badge->scale = 1.0f;
    badge->fadeSpeed = 0.0f;
}

// 0x82556318. A badge in each viewport with only the texture.
void ObjectHealthBadges_AddIconInAllViewports(ObjectHealthBadges* badges, Object* object, const AssetId* texture)
{
    for (int32_t viewport = 0; viewport < 2; ++viewport)
        ObjectHealthBadges_Add(badges, viewport, object, 0, texture, nullptr, nullptr, nullptr, 100.0f, 1.0f, nullptr, nullptr);
}

// 0x825564F8. Removes the object's badges from each viewport, releasing their assets.
void ObjectHealthBadges_Remove(ObjectHealthBadges* badges, Object* object)
{
    for (int32_t viewport = 0; viewport < 2; ++viewport)
    {
        auto* end = InlineArray_End<ObjectHealthBadge>(badges->badges);
        for (auto* badge = InlineArray_Begin<ObjectHealthBadge>(badges->badges); badge < end; ++badge)
        {
            if (badge->object != object || badge->viewport != viewport)
                continue;
            if (badge->texture)
                Asset_Release(const_cast<TextureRecord*>(badge->texture));
            for (void* asset : badge->gaugeTextures)
            {
                if (asset)
                    Asset_Release(asset);
            }
            InlineArray_Remove(&badges->badges, badge);
            --badge;
            --end;
        }
    }
}

// 0x82558270. The Xbox doesn't check for an empty stack before IngameView_FromPlayer reads the entry.
void InfoPointDisplay_Open(InfoPointView* views, Profile* player, int32_t infoPoint)
{
    const int32_t params = infoPoint;
    InfoPointView* const view = &views[Player_SlotFromController(player)];
    if (view->hasCamera)
    {
        Camera_Init(&view->camera, "infopoint", kCameraFlagUsesAngles);
        view->camera.position = view->position;
        Camera_SetRotation(&view->camera, &view->rotation);
        CameraSystem_AddCamera(0, &view->camera, 0);
        view->cameraAdded = 1;
    }
    else
    {
        view->cameraAdded = 0;
    }
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = ViewportLayoutStack_GetTop(owner);
    if (player)
    {
        if (IngameView* const scene = IngameView_FromPlayer(owner, top, player))
            UIScene_LoadChildSceneIfNeeded(scene, u"Container_InfoPoint", kInfoPointSceneIndex, &scene->sceneIds[kInfoPoint],
                                           player, scene->infoPointHideCount, &params, 0, 0);
    }
    IngameView_ShowButtonMenu(player, kInfoPointButtonMenu);
    FullButtonMenu_SetBLabel(player, "back");
}

// 0x82558388. The Xbox doesn't check for an empty stack's entry either.
void InfoPointDisplay_Close(InfoPointView* views, Profile* player)
{
    InfoPointView* const view = &views[Player_SlotFromController(player)];
    IngameView_HideButtonMenu(player, kAllButtonMenus, 0);
    if (view->cameraAdded)
    {
        CameraSystem_RemoveCamera(&view->camera);
        view->cameraAdded = 0;
    }
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = ViewportLayoutStack_GetTop(owner);
    if (!player || !top)
        return;
    if (IngameView* const scene = IngameView_FromPlayer(owner, top, player))
    {
        IngameView_GetInfoPointScene(owner, player);
        UIScene_CloseSceneHandle(scene, &scene->sceneIds[kInfoPoint], 0);
    }
}

// 0x825BE0B8
int32_t InfoPointDisplay_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new InfoPointDisplay();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

InfoPointDisplay::InfoPointDisplay() : UIScene(kInfoPointSceneIndex)
{
    AssetId unused = 0;
    NamedAssets_Find("infopoint_loctext", &unused); // the Xbox looks it up and drops it
}

// 0x825BE1D0
// 0x825BE180 is the deleting form: the dtor, then Mem_Free.
InfoPointDisplay::~InfoPointDisplay()
{
    if (model)
    {
        DelayedRelease_Schedule(model);
        model = nullptr;
    }
    if (modelView)
    {
        Mem_Free(modelView);
        modelView = nullptr;
    }
}

// 0x825BE178
int32_t InfoPointDisplay::ProcessMessage(XuiMessage* message)
{
    return UIScene::ProcessMessage(message);
}

// 0x825BE240. Fills the texts from the id's record, with its number in its group of 20, 1 or 3, and spins its model.
// The Xbox traps when the data has no record for the id; the port leaves the texts as they are.
int32_t InfoPointDisplay::OnInit(const void* data)
{
    char16_t text[kTextSize] = {};
    XuiElementGetChildById(object, u"infoTitleText", &titleText);
    XuiElementGetChildById(object, u"infoDescText", &descriptionText);
    XuiElementGetChildById(object, u"currentPointText", &currentPointText);
    XuiElementGetChildById(object, u"numPointsText", &pointCountText);
    XuiElementGetChildById(object, u"preview", &preview);
    XuiElementGetChildById(object, u"backButton", &backButton);
    XuiElementGetChildById(object, u"continueButton", &continueButton);
    XuiElementGetChildById(object, u"slash", &slash);
    modelAngles[0] = kPreviewTilt;
    modelAngles[1] = 0.0f;
    modelAngles[2] = 0.0f;
    infoPoint = *static_cast<const int32_t*>(data);

    AssetId id = 0;
    NamedAssets_Find("infopoint_data", &id);
    void* const records = Asset_Get(&id, 0);
    const auto* record = static_cast<const InfoPointRecord*>(records);
    const auto* const end = record + Asset_GetSize(records) / sizeof(InfoPointRecord);
    while (record < end && record->id != infoPoint)
        ++record;
    if (record < end)
    {
        const char* section = "dialog";
        AssetId loctext = record->locText;
        if (!loctext)
        {
            NamedAssets_Find("infopoint_loctext", &loctext);
            section = "infopoint";
        }
        LocTextReader reader;
        LocTextReader_Open(&reader, &loctext, section);
        LocTextReader_Get(&reader, record->titleKey, text, kTextSize, 1);
        XuiTextElement_SetText(titleText, text);
        LocTextReader_Get(&reader, record->descriptionKey, text, kTextSize, 1);
        XuiTextElement_SetText(descriptionText, text);

        int32_t number;
        int32_t count;
        if (infoPoint < kFirstGroupSize)
        {
            number = infoPoint + 1;
            count = kFirstGroupSize;
        }
        else if (infoPoint == kFirstGroupSize)
        {
            number = 1;
            count = 1;
        }
        else
        {
            number = infoPoint - kFirstGroupSize;
            count = kLastGroupSize;
        }
        WString_Printf(text, kTextSize, u"%d", number);
        XuiTextElement_SetText(currentPointText, text);
        WString_Printf(text, kTextSize, u"%d", count);
        XuiTextElement_SetText(pointCountText, text);
        if (reader.data)
        {
            Asset_Release(reader.data);
            reader.data = nullptr;
        }

        if (record->model)
        {
            model = ModelInstance_Create(&record->model, 0, nullptr, 0);
            if (model)
            {
                // The Xbox fills the centre's w from a vector register it never sets.
                const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->asset->parts));
                const auto* const bounds = static_cast<const float*>(chunks->chunks[kModelBoundsSlot]);
                const Vec4 center{bounds[1], bounds[2], bounds[3], 0.0f};
                modelView = DialogSceneView_Create(XuiClass_DynamicTexture_c_FromHandle(preview), model, modelAngles, bounds[4],
                                             &center, &center);
            }
        }
    }
    Asset_Release(records);

    Audio_PlayCueFromTable(g_frontendSounds, kOpenSound);
    Profile* const player = userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(userIndex);
    FullButtonMenu_ClearAllTexts(player);
    FullButtonMenu_SetALabel(player, "back");
    FullButtonMenu_SetBLabel(player, "back");
    usesSceneStacks = 1;
    return 1;
}

// 0x825BE5F8
void InfoPointDisplay::Update(float frameTime)
{
    if (!modelView)
        return;
    modelAngles[1] += frameTime * kSpinSpeed;
    modelView->angles[0] = modelAngles[0];
    modelView->angles[1] = modelAngles[1];
    modelView->angles[2] = modelAngles[2];
}

// 0x825CFE20. Holds the world's groups while it shows; HumbaShop's too.
void UIScene_PauseWorldOnTransitionIn(UIScene* scene)
{
    EntityGroupPauses_HoldOrRelease(&g_uiWorld->holds, kAllGroups, 0);
    if (scene->usesSceneStacks)
        UIScene_RegisterFocus(scene);
}

void InfoPointDisplay::OnTransitionIn()
{
    UIScene_PauseWorldOnTransitionIn(this);
}

// 0x825BE5D8
void InfoPointDisplay::OnTransitionedOut()
{
    EntityGroupPauses_HoldOrRelease(&g_uiWorld->holds, kAllGroups, 1);
}

// 0x825BE638. The back and continue buttons close it.
int32_t InfoPointDisplay::OnPressing(void* source, int32_t, uint8_t user)
{
    Profile* const player = user == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(user);
    InfoPointView* const views = g_uiWorld->level->display->infoPointViews;
    if (source != backButton && source != continueButton)
        return 0;
    Audio_PlayCueFromTable(g_frontendSounds, kCloseSound);
    EntityGroupPauses_HoldOrRelease(&g_uiWorld->holds, kAllGroups, 1);
    InfoPointDisplay_Close(views, player);
    return 1;
}
