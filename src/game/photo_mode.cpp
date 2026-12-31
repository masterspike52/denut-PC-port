#include "game/photo_mode.h"

#include <cmath>

#include "core/array.h"
#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "core/vector_constants.h"
#include "game/app.h"
#include "game/challenges.h"
#include "game/content_albums.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/game_hooks.h"
#include "game/hud_indicators.h"
#include "game/info_point_display.h"
#include "game/ingame_view.h"
#include "game/input.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/named_assets.h"
#include "game/player_camera.h"
#include "game/post_process.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/system_ui.h"
#include "game/ui.h"
#include "game/world_clock.h"
#include "game/world_effects.h"
#include "game/world_query.h"
#include "game/worlds.h"
#include "libraries/d3d.h"

Vec4 g_photoQuad[4] = { // 0x82D8C718
    {-1.0f, 1.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 0.0f}, {1.0f, -1.0f, 1.0f, 1.0f}, {-1.0f, -1.0f, 0.0f, 1.0f}};

namespace
{
constexpr uint32_t kCastLayers = 0x2034F1BE;
constexpr uint32_t kCastMask = 4;
constexpr uint32_t kCastExclude = 0x5044000;
constexpr float kCastRadius = 0.75f; // flt_8210045C

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

// a * s + b, all four lanes.
Vec4 MulAdd(const Vec4& a, float s, const Vec4& b)
{
    return Vec4{a.x * s + b.x, a.y * s + b.y, a.z * s + b.z, a.w * s + b.w};
}

float Length3(const Vec4& v)
{
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec4 FromConstant(const Vec4Constant& c)
{
    return Vec4{c.x, c.y, c.z, c.w};
}

void ClearIgnored(WorldQuery* entry)
{
    entry->ignored.count = 0;
    entry->ignored.end = entry->ignored.data;
}

void ReleaseQuery(WorldQuery* entry)
{
    ClearIgnored(entry);
    entry->world->objectGrid.slotsInUse[entry->slot] = 0;
}

// A stick axis past its 0.1 dead zone, rescaled to reach 1 at the edge.
float DeadZone(float value)
{
    if (!(std::fabs(value) >= 0.1f))
        return 0.0f;
    const float sign = value >= 0.0f ? 1.0f : -1.0f;
    return (std::fabs(value) - 0.1f) * 1.1111112f * sign;
}

constexpr int32_t kMenuShowSound = 6;
constexpr int32_t kMenuHideSound = 7;
constexpr int32_t kTextCapacity = 2048;
constexpr float kAnchorRange = 30.0f; // flt_821024E0

// The world's first enclosedAreaSegments entry with the key, or null.
EnclosedAreaSegment* FindSegment(GameWorld* world, const void* key)
{
    auto* const end = InlineArray_End<EnclosedAreaSegment>(world->enclosedAreaSegments);
    for (auto* entry = InlineArray_Begin<EnclosedAreaSegment>(world->enclosedAreaSegments); entry < end; ++entry)
    {
        if (entry->owner == key)
            return entry;
    }
    return nullptr;
}

// The group the keyed entry is in, or null without one.
EnclosedArea* SegmentGroup(GameWorld* world, const void* key)
{
    const EnclosedAreaSegment* const entry = FindSegment(world, key);
    return entry ? entry->area : nullptr;
}

// The player's avatar, or null when the player isn't a local one.
Entity* PlayerAvatar(GameWorld* world, const Profile* player)
{
    if (!player || player->isAI || static_cast<uint32_t>(player->padIndex) >= 4)
        return nullptr;
    return world->players[player->padIndex].entity;
}
} // namespace

// 0x82515C30. Starts the free camera where it is, in the group the key's entry (or the player's view) is in, and
// anchors it to the player, or their ride, within 30 of it.
int32_t PhotoMode_Enter(PhotoMode* mode, Profile* player, void (*onExit)(), const void* key)
{
    mode->enterTime = Time_SinceStartup();
    mode->onExit = onExit;
    mode->justEntered = 1;
    GameWorld* const world = mode->world;
    EnclosedArea* const group = PhotoMode_FindStartArea(mode, player, key);
    PhotoMode_SetState(mode, 1);

    const Vec4 position = mode->camera.position;
    EnclosedAreaSegment segment{};
    segment.owner = &mode->camera;
    segment.end = position;
    segment.start = position;
    *static_cast<EnclosedAreaSegment*>(InlineArray_Push(&world->enclosedAreaSegments)) = segment;
    if (group)
    {
        // Found always, as it was just pushed.
        if (EnclosedAreaSegment* const entry = FindSegment(world, &mode->camera))
        {
            entry->area = group;
            entry->box = nullptr;
            entry->end = position;
            entry->start = position;
        }
    }
    PhotoMode_UpdateUnderwaterFlag(mode);

    mode->startPosition = mode->camera.position;
    Entity* anchor = PlayerAvatar(world, player);
    if (anchor && anchor->ride)
        anchor = anchor->ride;
    if (anchor && Length3(Sub(anchor->position, mode->camera.position)) < kAnchorRange)
        mode->startPosition = anchor->position;

    WorldLevel* const level = world->level;
    level->indicators.isShown = 0;
    level->display->healthBadges->isShown = 0;
    return 1;
}

// 0x825163C0. Tears down what the old state showed, then sets up the new one's camera, menu or message box.
void PhotoMode_SetState(PhotoMode* mode, int32_t state)
{
    const int32_t old = mode->state;
    if (old == state)
        return;
    Profile* const player = g_session.players[0];
    switch (old)
    {
    case 4:
        if (g_session.hasFirstPlayer)
            IngameView_HideButtonMenu(player, 8, 0);
        break;
    case 1:
        if (g_session.hasFirstPlayer && mode->showsButtonMenu)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kMenuHideSound);
            IngameView_HideButtonMenu(player, 2, 1);
        }
        break;
    case 7:
    case 8:
    case 9:
        if (old != 7 || (g_session.hasFirstPlayer && state == 11))
        {
            const uint32_t scene = static_cast<uint32_t>(mode->savingBox);
            App_CloseScene(g_app, &scene, 1);
            mode->savingBox = -1;
        }
        break;
    case 10:
    case 11:
        mode->messageBox = -1;
        break;
    default:
        break;
    }

    mode->state = state;
    char16_t text[kTextCapacity] = {};
    switch (state)
    {
    case 1:
        if (!mode->hasCamera)
        {
            CameraSystem_AddCamera(0, &mode->camera, 0);
            mode->hasCamera = 1;
        }
        if (mode->showsButtonMenu && g_session.hasFirstPlayer)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kMenuShowSound);
            IngameView_ShowButtonMenu(player, 2);
            FullButtonMenu_SetAllLabels(player, "PhotoTakePhoto", "PhotoQuit", "", "PhotoAlbum", "", "", "", "", "", "");
        }
        break;
    case 4:
        if (g_session.hasFirstPlayer)
        {
            IngameView_ShowButtonMenu(player, 8);
            FullButtonMenu_SetAllLabels(player, "save", "cancel", "ChooseStorageDevice", "", "", "", "", "", "", "");
        }
        break;
    case 0:
        if (mode->hasCamera)
        {
            CameraSystem_RemoveCamera(&mode->camera);
            mode->hasCamera = 0;
        }
        break;
    case 7:
        if (g_session.hasFirstPlayer)
        {
            GameText_GetIngame("savegameinprogress", text, kTextCapacity, 1);
            mode->savingBox = static_cast<int32_t>(MessageBox_ShowWithoutButtons(player, mode->world, text));
            mode->saveStartTime = Time_SinceStartup();
        }
        break;
    case 10:
        if (g_session.hasFirstPlayer)
        {
            GameText_GetIngame("saving_failed_title", text, kTextCapacity, 1);
            mode->messageBox = MessageBox_ShowOneButton(player, mode->world, text, "ok", PhotoMode_OnErrorDismissed, mode);
        }
        break;
    case 11:
        if (g_session.hasFirstPlayer)
        {
            GameText_GetFrontEnd("storage_nospace", text, kTextCapacity, 1);
            mode->messageBox = MessageBox_ShowOneButton(player, mode->world, text, "ok", PhotoMode_OnErrorDismissed, mode);
        }
        break;
    case 12:
        if (g_session.hasFirstPlayer)
        {
            GameText_GetIngame("profileerror", text, kTextCapacity, 1);
            MessageBox_ShowOneButton(player, mode->world, text, "ok", PhotoMode_OnErrorDismissed, mode);
        }
        break;
    case 13:
        if (g_session.hasFirstPlayer)
            Profile_ChooseSaveDevice(player, 1, PhotoMode_OnStoragePicked, reinterpret_cast<uintptr_t>(mode),
                            0);
        break;
    case 14:
        if (g_session.hasFirstPlayer)
        {
            GameText_GetIngame("nostorage", text, kTextCapacity, 1);
            MessageBox_ShowOneButton(player, mode->world, text, "ok", PhotoMode_OnNoStorageDismissed, mode);
        }
        break;
    default:
        break;
    }
}

// 0x82516A48. The keyed entry's group; without a key, the player's view's while viewport camera is that view's,
// else the slot's viewport camera's.
EnclosedArea* PhotoMode_FindStartArea(PhotoMode* mode, Profile* player, const void* key)
{
    GameWorld* const world = mode->world;
    const uint32_t slot = g_session.hasFirstPlayer ? Player_SlotFromController(player) : 0;
    if (key)
    {
        if (FindSegment(world, key))
            return SegmentGroup(world, key);
    }
    else if (const Entity* const avatar = PlayerAvatar(world, player))
    {
        const PlayerCamera* const view = avatar->camera;
        if (view && g_viewportCameras[slot] == &view->camera && FindSegment(world, view))
            return SegmentGroup(world, view);
    }
    const Camera* const camera = g_viewportCameras[slot];
    if (!camera || !FindSegment(world, camera))
        return nullptr;
    return SegmentGroup(world, camera);
}

// 0x82516800. Moves the camera's entry along, then marks the camera under water (0x20) when it's below the water,
// or in an enclosed area with water and has no box or is past the box's plane; else 0x10.
void PhotoMode_UpdateUnderwaterFlag(PhotoMode* mode)
{
    GameWorld* const world = mode->world;
    const Vec4 position = mode->camera.position;
    bool hidden = false;
    float height = 0.0f;
    if (world->water && LevelWater_GetHeight(world->water, &position.x, &height, nullptr, 0) && height > position.y)
    {
        hidden = true;
    }
    else
    {
        // The Xbox writes through null without the entry, and reads the 117C entry unchecked.
        EnclosedAreaSegment* const entry = FindSegment(world, &mode->camera);
        if (entry)
        {
            entry->start = entry->end;
            entry->end = position;
        }
        if (const EnclosedArea* const group = entry ? entry->area : nullptr)
        {
            const EnclosedAreaSurface* found = nullptr;
            auto* const end = InlineArray_End<EnclosedAreaSurface>(world->enclosedAreaSurfaces);
            for (auto* it = InlineArray_Begin<EnclosedAreaSurface>(world->enclosedAreaSurfaces); it < end; ++it)
            {
                if (it->surfaceKind == group->surfaceKind)
                {
                    found = it;
                    break;
                }
            }
            if (found && found->hasWater)
            {
                const EnclosedAreaBox* const box = entry->box;
                hidden = !box || Dot3(box->facing, position) > box->planeDistance;
            }
        }
    }
    uint32_t flags = mode->camera.flags & ~0x30u;
    flags |= hidden ? 0x20u : 0x10u;
    mode->camera.flags = flags;
}

int32_t g_isPhotoAlbumOpen; // 0x82E1A8F0

namespace
{
constexpr uint32_t kButtonBack = 0x20;
constexpr uint32_t kButtonA = 0x1000;
constexpr uint32_t kButtonB = 0x2000;
constexpr uint32_t kButtonX = 0x4000;
constexpr uint32_t kButtonY = 0x8000;
constexpr int32_t kAlbumScene = 30;
constexpr int32_t kSaveSound = 0;
constexpr int32_t kDeviceSound = 1;
constexpr int32_t kShutterSound = 8;
constexpr float kMessageTime = 3.0f;  // flt_8210219C
constexpr float kZoomTime = 1.2f;     // flt_8210389C
constexpr float kFlashStart = 1.3f;
constexpr float kFlashStep = 0.15f;
constexpr float kNoDuration = -1.0f;  // flt_820FF2E8

// State 2's curves over its progress, 0 to 1: the camera's focalLength, the effect's fade and its scale. The
// first curve's ends are set to the camera's own focalLength as the zoom starts.
float s_zoomFovCurve[6][2] = {{0.0f, 0.0f}, {0.3f, 26.0f}, {0.45f, 26.0f}, {0.6f, 24.0f}, {0.75f, 24.0f}, {0.9f, 0.0f}}; // 0x82D8C758
const float kZoomBlendCurve[8][2] = {{0.0f, 0.0f}, {0.15f, 0.0f}, {0.3f, 0.9f},  {0.48f, 0.9f}, // 0x82D8C788
                                  {0.6f, 0.5f}, {0.75f, 0.7f}, {0.9f, 0.0f}, {1.0f, 0.0f}};
const float kZoomScaleCurve[6][2] = {{0.0f, 1.0f},   {0.3f, 1.1f}, {0.5f, 1.1f}, // 0x82D8C7C8
                                  {0.62f, 0.93f}, {0.8f, 0.98f}, {1.0f, 1.0f}};

// Linear between the points, held at the end values past them.
template <size_t N>
float CurveAt(const float (&points)[N][2], float x)
{
    if (!(x > points[0][0]))
        return points[0][1];
    for (size_t i = 0; i + 1 < N; ++i)
    {
        if (!(x > points[i + 1][0]))
            return Math_Remap(x, points[i][0], points[i + 1][0], points[i][1], points[i + 1][1]);
    }
    return points[N - 1][1];
}

// What the album scene is opened with.
struct AlbumSceneParams
{
    void (*onClosed)(PhotoMode* mode); // 0x00, called once it closes
    PhotoMode* unk04;
    int32_t picksEntry;   // 0x08, set, the scene picks a slot to save over
    int32_t* pickedEntry; // 0x0C, where it puts the slot
};

// Steps every pad of the chain, then gives the first one's latest sample.
const PadSample& StepPads(PhotoMode* mode)
{
    for (WorldPad* pad = mode->pad; pad; pad = pad->next)
        pad->sample(pad);
    return mode->pad->state.samples[mode->pad->state.latestIndex];
}

// A press of any of the buttons, unless the quit box is up or an invite waits.
bool Pressed(const PadSample& sample, uint32_t buttons)
{
    return (sample.pressed & buttons) && g_quitMessageBoxId == -1 && !Storage_IsMessageBoxOpen();
}

void StopEffect(PhotoMode* mode)
{
    if (mode->screenEffect)
    {
        mode->screenEffect->isStopped = 1;
        mode->screenEffect = nullptr;
    }
}

uint32_t OpenAlbum(PhotoMode* mode, void (*onClosed)(PhotoMode*), bool pick)
{
    const AlbumSceneParams params{onClosed, mode, pick ? 1 : 0, pick ? &mode->pickedEntry : nullptr};
    return App_OpenScene(g_app, kAlbumScene, &params, static_cast<uint32_t>(g_session.players[0]->padIndex), 0,
                         0, 0, 0, 0);
}

constexpr float kPolaroidWidth = 0.68f * kMenuCanvasWidth;
constexpr float kPhotoWidth = 0.87987357f; // of the polaroid

// Puts the quads and the photo in the middle, whatever shape the picture has by now.
void PlaceAcross(PhotoMode* mode)
{
    if (!mode->viewfinderQuad || !mode->polaroidQuad)
        return;
    const float width = Layout_Width();
    mode->viewfinderQuad->x = width * 0.5f;
    mode->polaroidQuad->x = width * 0.5f;
    const float right = kPolaroidWidth * kPhotoWidth / width;
    g_photoQuad[0].x = -right;
    g_photoQuad[1].x = right;
    g_photoQuad[2].x = right;
    g_photoQuad[3].x = -right;
}
} // namespace

// 0x82269D20. States 8 and 9 hold their message 3 seconds; after the step the flash fades.
void PhotoMode_Update(PhotoMode* mode)
{
    PlaceAcross(mode);
    if (mode->state == 8)
    {
        if (Time_SinceStartup() - mode->saveStartTime > kMessageTime)
            PhotoMode_SetState(mode, 10);
    }
    else if (mode->state == 9 && Time_SinceStartup() - mode->saveStartTime > kMessageTime)
    {
        PhotoMode_SetState(mode, 1);
    }

    Profile* const player = g_session.players[0];
    switch (mode->state)
    {
    case 1:
    {
        PhotoMode_UpdateUnderwaterFlag(mode);
        const PadSample& sample = StepPads(mode);
        ScreenTextureQuad_Queue(mode->viewfinderQuad);
        if (Pressed(sample, kButtonB))
        {
            PhotoMode_Exit(mode);
            return;
        }
        if (Pressed(sample, kButtonA))
        {
            if (!g_session.hasFirstPlayer)
            {
                PhotoMode_SetState(mode, 12);
                break;
            }
            if (!(Time_SinceStartup() - mode->enterTime >= 1.0f))
                break;
            mode->focalLengthBefore = mode->camera.focalLength;
            mode->zoomTimer = kZoomTime;
            s_zoomFovCurve[0][1] = mode->focalLengthBefore;
            s_zoomFovCurve[5][1] = mode->focalLengthBefore;
            PhotoMode_SetState(mode, 2);
            mode->flash = 0.0f;
            if (mode->screenEffect)
                mode->screenEffect->isStopped = 1;
            mode->screenEffect = new ScreenBlurEffect(mode->world, kNoDuration, 1.0f, false);
            return;
        }
        if (Pressed(sample, kButtonY))
        {
            if (g_isPhotoAlbumOpen)
                return;
            mode->albumScene = static_cast<int32_t>(OpenAlbum(mode, PhotoMode_OnSceneClosed, false));
            PhotoMode_SetState(mode, 6);
            return;
        }
        if (Pressed(sample, kButtonBack))
        {
            mode->showsButtonMenu = !mode->showsButtonMenu;
            if (g_session.hasFirstPlayer)
            {
                if (mode->showsButtonMenu)
                {
                    Audio_PlayCueFromTable(g_frontendSounds, kMenuShowSound);
                    IngameView_ShowButtonMenu(player, 2);
                    FullButtonMenu_SetAllLabels(player, "PhotoTakePhoto", "PhotoQuit", "", "PhotoAlbum", "", "", "", "", "", "");
                }
                else
                {
                    Audio_PlayCueFromTable(g_frontendSounds, kMenuHideSound);
                    IngameView_HideButtonMenu(player, 2, 0);
                }
            }
        }
        break;
    }

    case 2:
    {
        PhotoMode_UpdateUnderwaterFlag(mode);
        int32_t next = 1;
        if (g_systemUIState != 1 && !g_systemUIBlockers)
        {
            if (!WorldClock_CountDown(&mode->world->clock, &mode->zoomTimer))
            {
                const float progress = 1.0f - mode->zoomTimer * (1.0f / kZoomTime);
                const float fov = CurveAt(s_zoomFovCurve, progress);
                const float blend = CurveAt(kZoomBlendCurve, progress);
                const float scale = CurveAt(kZoomScaleCurve, progress);
                mode->camera.focalLength = fov;
                if (ScreenBlurEffect* const effect = mode->screenEffect)
                {
                    effect->fade = blend;
                    effect->holdsValues = 1;
                    effect->scale = scale;
                    effect->secondFade = 0.0f;
                }
                break;
            }
            next = 3;
        }
        mode->camera.focalLength = mode->focalLengthBefore;
        PhotoMode_SetState(mode, next);
        break;
    }

    case 3:
        PhotoMode_UpdateUnderwaterFlag(mode);
        Audio_PlayCueFromTable(g_frontendSounds, kShutterSound);
        if (FrontBuffer_CopyToTexture(&g_photoTexture))
        {
            PhotoMode_SetState(mode, 4);
            mode->flash = kFlashStart;
        }
        break;

    case 4:
    {
        PhotoMode_UpdateUnderwaterFlag(mode);
        const PadSample& sample = StepPads(mode);
        ScreenTextureQuad_Queue(mode->polaroidQuad);
        if (Pressed(sample, kButtonX))
        {
            Audio_PlayCueFromTable(g_frontendSounds, kDeviceSound);
            PhotoMode_SetState(mode, 13);
            return;
        }
        if (Pressed(sample, kButtonB))
        {
            PhotoMode_SetState(mode, 1);
            return;
        }
        if (!Pressed(sample, kButtonA))
            break;
        if (!g_session.hasFirstPlayer)
        {
            PhotoMode_SetState(mode, 12);
            return;
        }
        if (!Profile_IsContentDeviceReady(player))
        {
            PhotoMode_SetState(mode, 14);
            return;
        }
        Audio_PlayCueFromTable(g_frontendSounds, kSaveSound);
        PhotoAlbum* const album = PhotoAlbum_Get();
        PhotoMode_EncodePhoto(mode, &g_photoTexture, true, true);
        ReplayAlbum_FindSaved(album);
        if (Array_Count(album->SaveSlotAlbum::usedSlots) < album->SaveSlotAlbum::slotCount)
        {
            PhotoMode_SetState(mode, 7);
            PhotoAlbum_SavePhoto(album, -1, nullptr, nullptr, nullptr, nullptr, true, mode->photoBuffer, mode->thumbnailBuffer,
                                 PhotoMode_OnPhotoSaved, mode);
        }
        else
        {
            // A full album lets the player pick a photo to save over.
            PhotoMode_SetState(mode, 5);
            mode->albumScene = static_cast<int32_t>(OpenAlbum(mode, PhotoMode_OnAlbumSlotPicked, true));
        }
        return;
    }

    default:
        break;
    }

    ScreenBlurEffect* const effect = mode->screenEffect;
    if (effect && mode->flash > 0.0f)
    {
        effect->fade = mode->flash;
        effect->holdsValues = 1;
        effect->scale = mode->flash + 1.0f;
        effect->secondFade = 0.0f;
        mode->flash -= kFlashStep * (g_frameTime * kXboxFrameRate);
        if (mode->flash <= 0.0f)
            StopEffect(mode);
    }
}

// 0x82515E28. Gives the level its pauses back, drops the camera's entry and the button menus, and hands the player
// their avatar again before calling onExit.
int32_t PhotoMode_Exit(PhotoMode* mode)
{
    GameWorld* const world = mode->world;
    WorldLevel* const level = world->level;
    level->indicators.isShown = 1;
    level->display->healthBadges->isShown = 1;
    PhotoMode_SetState(mode, 0);
    if (EnclosedAreaSegment* const entry = FindSegment(world, &mode->camera))
        InlineArray_RemoveUnordered(&world->enclosedAreaSegments, entry);
    if (Profile* const player = g_session.players[0])
    {
        Entity* const avatar = PlayerAvatar(world, player);
        IngameView_HideButtonMenu(player, 0xFFE, 1);
        if (avatar)
            IngameView_UpdateFaceButtonMenu(avatar);
    }
    StopEffect(mode);
    if (mode->onExit)
        mode->onExit();
    return 1;
}

// 0x82515F40
bool Photo_EncodeJpegAndThumbnail(D3DTexture* texture, D3DXBuffer** photo, D3DXBuffer** thumbnail)
{
    constexpr uint32_t kJpeg = 1; // D3DXIFF_JPG
    constexpr uint32_t kPng = 3;  // D3DXIFF_PNG
    constexpr float kThumbnailWidth = 90.0f; // flt_821080C0
    D3DXBuffer* jpeg = nullptr;
    bool made = false;
    if (photo)
        *photo = nullptr;
    if (thumbnail)
        *thumbnail = nullptr;
    if (D3DXSaveTextureToFileInMemory(&jpeg, kJpeg, texture, nullptr) < 0)
        return false;
    if (thumbnail)
    {
        XGTextureDesc desc;
        D3DTexture_WriteLevel(texture, 0, &desc);
        const float width = static_cast<float>(desc.width);
        const float scale = kThumbnailWidth / width;
        const auto smallWidth = static_cast<uint32_t>(static_cast<int64_t>(width * scale));
        const auto smallHeight = static_cast<uint32_t>(static_cast<int64_t>(static_cast<float>(desc.height) * scale));
        D3DTexture* small = nullptr;
        if (D3DTexture_CreateFromImage(jpeg->GetBufferPointer(), jpeg->GetBufferSize(), smallWidth, smallHeight, &small) >= 0)
        {
            if (D3DXSaveTextureToFileInMemory(thumbnail, kPng, small, nullptr) >= 0)
                made = true;
            Resource_UnbindAndRelease(&small);
        }
    }
    if (photo)
        *photo = jpeg;
    else
        jpeg->Release();
    return made;
}

// 0x82516250. Releases the buffers asked for first.
bool PhotoMode_EncodePhoto(PhotoMode* mode, D3DTexture* texture, bool photo, bool thumbnail)
{
    if (photo && mode->photoBuffer)
    {
        mode->photoBuffer->Release();
        mode->photoBuffer = nullptr;
    }
    if (thumbnail && mode->thumbnailBuffer)
    {
        mode->thumbnailBuffer->Release();
        mode->thumbnailBuffer = nullptr;
    }
    return Photo_EncodeJpegAndThumbnail(texture, photo ? &mode->photoBuffer : nullptr, thumbnail ? &mode->thumbnailBuffer : nullptr);
}

// 0x82516E20. Saves over the slot the album picked, or goes back to flying.
void PhotoMode_OnAlbumSlotPicked(PhotoMode* mode)
{
    PhotoAlbum* const album = PhotoAlbum_Get();
    mode->albumScene = -1;
    if (mode->isShutDown)
        return;
    if (mode->pickedEntry > -1 && g_session.hasFirstPlayer)
    {
        PhotoMode_SetState(mode, 7);
        PhotoAlbum_SavePhoto(album, mode->pickedEntry, nullptr, nullptr, nullptr, nullptr, true, mode->photoBuffer, mode->thumbnailBuffer,
                             PhotoMode_OnPhotoSaved, mode);
        mode->pickedEntry = -1;
    }
    else
    {
        PhotoMode_SetState(mode, 1);
    }
}

// 0x82516EF0
void PhotoMode_OnSceneClosed(PhotoMode* mode)
{
    mode->albumScene = -1;
    if (!mode->isShutDown)
        PhotoMode_SetState(mode, 1);
}

// 0x82516F10. 9 once saved, 11 without room, else 8.
void PhotoMode_OnPhotoSaved(int32_t error, void* mode)
{
    auto* const photoMode = static_cast<PhotoMode*>(mode);
    if (!error)
        PhotoMode_SetState(photoMode, 9);
    else if (error == 2)
        PhotoMode_SetState(photoMode, 11);
    else
        PhotoMode_SetState(photoMode, 8);
}

// 0x82516F40
bool PhotoMode_OnErrorDismissed(void* mode, Profile*)
{
    PhotoMode_SetState(static_cast<PhotoMode*>(mode), 1);
    return true;
}

// 0x82516F68
void PhotoMode_OnStoragePicked(uintptr_t mode, Profile*)
{
    PhotoMode_SetState(reinterpret_cast<PhotoMode*>(mode), 4);
}

// 0x82516F70
bool PhotoMode_OnNoStorageDismissed(void* mode, Profile*)
{
    PhotoMode_SetState(static_cast<PhotoMode*>(mode), 4);
    return true;
}

// 0x825162F0. Where the move takes the camera: x, y and z at 10, 5 and 20 a second, turned by its angles.
void PhotoMode_CalcMovedPosition(const Camera* camera, const float* move, float step, float speed, Vec4* out)
{
    const Vec4 local{speed * 10.0f * move[0] * step, speed * 5.0f * move[1] * step, speed * 20.0f * move[2] * step,
                     0.0f};
    *out = Add(camera->position, Vector3_RotateByEulerXYZ(&camera->pitch, local));
}

// 0x822BF848. Slides a sphere from from toward to, off what it hits, up to ten times; the first step goes no further
// than limit. When the last try finds nothing to slide off, it stays at from.
void World_SlideCameraSphere(GameWorld* world, Vec4* out, const Vec4& from, const Vec4& to, float limit)
{
    constexpr float kClearance = 0.751f; // flt_8210A11C
    WorldQuery* const entry = WorldQueries_ClaimQuery(world->queries);
    *out = to;
    entry->collisionLayers = kCastLayers;
    uint32_t tries = 10;
    bool first = true;
    for (;;)
    {
        Vec4 end = *out;
        --tries;
        if (!WorldQuery_SphereCast(entry, &from, &end, kCastRadius, kCastMask, kCastExclude, 0, 0))
        {
            if (!tries)
                *out = from;
            break;
        }
        if (first)
        {
            first = false;
            if (!(Length3(Sub(from, end)) > limit) && Length3(Sub(from, to)) > limit)
            {
                *out = MulAdd(Vec3_Normalize(Sub(to, from)), limit, from);
                if (!tries)
                    break;
                continue;
            }
        }
        const auto* const hits = entry->results[0].hits;
        const Vec4 point = reinterpret_cast<const CastHit*>(hits->begin)->position;
        const Vec4 target = *out;
        const Vec4 normal = Vec3_Normalize(Sub(end, point));
        const float push = Dot3(Sub(point, target), normal) + kClearance;
        if (push < 0.0f)
        {
            if (!tries)
                *out = from;
            break;
        }
        *out = MulAdd(normal, push, target);
        if (!tries)
            break;
    }
    ReleaseQuery(entry);
}

// 0x822BFAC0. 1 when a sphere at the point overlaps something, or a thin cast to the target hits an entity other
// than self. behind, if given, says the overlap, or that such a hit faces away from the cast past 0.01 out.
int32_t World_IsCameraBlocked(GameWorld* world, const Entity* self, int32_t* behind, const Vec4& point,
                                   const Vec4& target)
{
    constexpr float kThinRadius = 0.1f;  // flt_820FF3BC
    constexpr float kNearEnough = 0.01f; // flt_821051C0
    WorldQuery* const entry = WorldQueries_ClaimQuery(world->queries);
    entry->collisionLayers = kCastLayers;
    const int32_t overlaps = WorldQuery_SphereOverlap(entry, &point, kCastRadius, kCastMask, kCastExclude, 0) > 0;
    int32_t result = overlaps;
    int32_t away = overlaps;
    Vec4 end = target;
    if (!overlaps && WorldQuery_SphereCast(entry, &point, &end, kThinRadius, kCastMask, kCastExclude, 0, 0))
    {
        const auto* const hit = reinterpret_cast<const CastHit*>(entry->results[0].hits->begin);
        if (hit && self && hit->entity && hit->entity != self)
        {
            result = 1;
            const Vec4 offset = Sub(end, point);
            if (std::fabs(offset.x) > kNearEnough || std::fabs(offset.y) > kNearEnough ||
                std::fabs(offset.z) > kNearEnough)
            {
                if (Dot3(CastHit_GetFaceNormal(hit), offset) > 0.0f)
                    away = 1;
            }
        }
    }
    ReleaseQuery(entry);
    if (behind)
        *behind = away;
    return result;
}

// 0x82516C30. With the camera inside something, tries points 1 to 29 out along back, up, forward, right and left,
// and takes the first that's clear; failing that, the first that only hits a face turned toward the player.
void PhotoMode_MoveCameraOutOfWalls(PhotoMode* mode)
{
    Camera& camera = mode->camera;
    const float yaw = camera.yaw;
    const Vec4 start = camera.position;
    Vec4 target = start;
    const Entity* player = nullptr;
    if (const Profile* const profile = g_session.players[0];
        profile && !profile->isAI && static_cast<uint32_t>(profile->padIndex) < 4)
    {
        if (Entity* const entity = mode->world->players[profile->padIndex].entity)
        {
            const ActorBody* const actorBody = entity->body;
            void* const body = actorBody->physicsKind ? entity->rigidBody : actorBody->capsule->characterBody->rigidBody;
            if (body)
                target = HavokRigidBody_GetCurrentPosition(body);
            player = entity;
        }
    }
    if (!World_IsCameraBlocked(mode->world, player, nullptr, start, target))
        return;

    // The Xbox's v36 | v68 and v41 | v73; v36 and v41 aren't set, so they're taken as -z and x.
    const Vec4 forward = Vector3_RotateAboutY(FromConstant(kVecNegUnitZ), yaw);
    const Vec4 right = Vector3_RotateAboutY(FromConstant(kVecUnitX), yaw);
    const Vec4 directions[5] = {Vec4{-forward.x, -forward.y, -forward.z, -forward.w}, FromConstant(kVecUnitY),
                                forward, right, Vec4{-right.x, -right.y, -right.z, -right.w}};
    bool found = false;
    Vec4 fallback{};
    int32_t behind = 0;
    for (int32_t distance = 1; distance < 30; ++distance)
    {
        for (const Vec4& direction : directions)
        {
            const Vec4 candidate = MulAdd(direction, static_cast<float>(distance), start);
            if (!World_IsCameraBlocked(mode->world, player, &behind, candidate, target))
            {
                camera.position = candidate;
                return;
            }
            if (!found && !behind)
            {
                found = true;
                fallback = candidate;
            }
        }
    }
    if (found)
        camera.position = fallback;
}

// 0x82268538. In state 1 flies the camera from its pad: the left stick and d-pad move it (the triggers speed it up
// and slow it), the right stick turns it, and its focus follows the eased distance to what it looks at.
void PhotoMode_FlyCamera(PhotoMode* mode)
{
    constexpr float kTurnRate = -2.0943952f; // flt_82109894
    constexpr float kRange = 30.0f;          // flt_821024E0
    if (mode->state == 1)
    {
        const float step = g_frameTime;
        float speed = 1.0f;
        if (mode->justEntered)
            PhotoMode_MoveCameraOutOfWalls(mode);
        const WorldPad* const pad = mode->pad;
        const PadSample& sample = pad->state.samples[pad->state.latestIndex];
        if (sample.held & 0x40)
            speed = 0.0f;
        float dpad[2] = {};
        PadState_GetDpadAxes(pad, dpad);
        const float moveX = DeadZone(sample.leftX);
        const float moveZ = DeadZone(sample.leftY);
        const float turn = DeadZone(sample.rightX);
        float invert = -1.0f;
        if (g_session.hasFirstPlayer)
            invert = (g_session.players[0]->globalFlags->data[7] & 0x80) ? 1.0f : -1.0f;
        const float tilt = DeadZone(sample.rightY);
        const float boost = sample.leftTrigger * 4.0f + 1.0f - sample.rightTrigger;
        const float move[3] = {(moveX + dpad[0]) * boost, dpad[1] * boost, -moveZ * boost};
        const float pitch = tilt * invert;

        Camera& camera = mode->camera;
        Vec4 wanted;
        PhotoMode_CalcMovedPosition(&camera, move, step, speed, &wanted);
        const Vec4 offset = Sub(wanted, mode->startPosition);
        if (Length3(offset) > kRange)
            wanted = MulAdd(Vec3_Normalize(offset), kRange, mode->startPosition);
        Vec4 position;
        World_SlideCameraSphere(mode->world, &position, camera.position, wanted, step * 4.0f);
        camera.position = position;
        camera.roll = step * -0.0f + camera.roll;
        camera.yaw = turn * step * kTurnRate + camera.yaw;
        camera.pitch = pitch * step * kTurnRate + camera.pitch;
        Camera_GetDirection(&camera, &camera.lookAt);
        camera.lookAt = MulAdd(camera.lookAt, 3.0f, camera.position);

        Vec4 direction;
        Camera_GetDirection(&camera, &direction);
        Vec4 seen = MulAdd(direction, 2000.0f, camera.position);
        WorldQuery* const query = WorldQueries_ClaimQuery(mode->world->queries);
        ClearIgnored(query);
        WorldQuery_CastRay(query, &camera.position, &seen, kCastMask, 1, 0);
        ReleaseQuery(query);
        mode->focusDistance +=
            (Length3(Sub(camera.position, seen)) - mode->focusDistance) * Frame_ShareOver(0.12f, step);
        const float distance = mode->focusDistance;
        camera.depthOfField[4] = 0.0f;
        const float nearEdge = distance * 0.5f - 3.0f;
        const float nearest = distance * 0.1f - 4.0f;
        camera.depthOfField[3] = distance * 1.6f + 10.0f;
        camera.depthOfField[1] = distance * 5.0f + 15.0f;
        camera.depthOfField[2] = 0.11f - nearEdge >= 0.0f ? 0.11f : nearEdge;
        camera.depthOfField[0] = 0.1f - nearest >= 0.0f ? 0.1f : nearest;
    }
    mode->justEntered = 0;
}

// 0x825157A0. The quads aren't checked for a texture.
void PhotoMode_Init(PhotoMode* mode, GameWorld* world)
{
    constexpr float kPolaroidRaise = 50.0f;    // above the centre
    constexpr float kPhotoTop = 0.081447966f; // of its height, below its top
    mode->world = world;
    mode->isShutDown = 0;
    mode->onExit = nullptr;
    mode->photoBuffer = nullptr;
    mode->thumbnailBuffer = nullptr;
    mode->enterTime = Time_SinceStartup();
    const int32_t height = kLayoutHeight;

    AssetId id;
    NamedAssets_Find("photo_viewfinder", &id);
    ScreenTextureQuad_Create(&mode->viewfinderQuad, &id, 0xFFFFFFFF);
    mode->viewfinderQuad->y = static_cast<float>(height / 2);

    NamedAssets_Find("photo_polaroid", &id);
    ScreenTextureQuad_Create(&mode->polaroidQuad, &id, 0xFFFFFFFF);
    ScreenTextureQuad* const polaroid = mode->polaroidQuad;
    const float textureWidth = static_cast<float>(TextureRecord_GetWidth(polaroid->texture));
    const float textureHeight = static_cast<float>(TextureRecord_GetHeight(polaroid->texture));
    const float scale = polaroid->scaleX;
    const float fit = kPolaroidWidth / (scale * textureWidth);
    const float shownWidth = scale * textureWidth * fit;
    const float shownHeight = scale * textureHeight * fit;
    const float y = static_cast<float>(height / 2) - kPolaroidRaise;
    polaroid->y = y;
    polaroid->scaleX = shownWidth / (scale * textureWidth);
    polaroid->scaleY = shownHeight / (scale * textureHeight);
    const float halfHeight = static_cast<float>(height) * 0.5f;
    const float top = (halfHeight - (shownHeight * kPhotoTop - (shownHeight * 0.5f - y))) / halfHeight;
    g_photoQuad[0].y = top;
    g_photoQuad[1].y = top;
    const float photoHeight = kPolaroidWidth * kPhotoWidth * 2.0f / static_cast<float>(kMenuCanvasWidth);
    g_photoQuad[2].y = top - photoHeight;
    g_photoQuad[3].y = top - photoHeight;
    PlaceAcross(mode);

    if (g_session.hasFirstPlayer)
    {
        WorldPad_CreateForUser(&mode->pad);
        mode->pad->bindProfile(mode->pad, g_session.players[0]);
    }
    else
    {
        WorldPad_CreateMerged(&mode->pad);
    }
    Camera_Init(&mode->camera, "Photo_Camera_Name", 3);
    mode->camera.aspectMode = 3;
    mode->camera.flags |= kCameraFlagDepthOfField;
    mode->focusDistance = 10.0f;
    mode->state = 0;
    mode->startPosition = Vec4{};
    mode->showsButtonMenu = 1;
    mode->hasCamera = 0;
    mode->albumScene = -1;
    mode->pickedEntry = -1;
    mode->savingBox = -1;
    mode->messageBox = -1;
    mode->saveStartTime = Time_SinceStartup();
}

namespace
{
void FreeQuad(ScreenTextureQuad* quad)
{
    if (quad->texture)
    {
        Asset_Release(const_cast<TextureRecord*>(quad->texture));
        quad->texture = nullptr;
    }
    Mem_Free(quad);
}
} // namespace

// 0x82515B20. The pad is freed without being detached from the world.
void PhotoMode_Shutdown(PhotoMode* mode)
{
    mode->isShutDown = 1;
    if (mode->albumScene != -1)
    {
        const uint32_t scene = static_cast<uint32_t>(mode->albumScene);
        App_CloseScene(g_app, &scene, 1);
        mode->albumScene = -1;
    }
    if (mode->hasCamera)
    {
        CameraSystem_RemoveCamera(&mode->camera);
        mode->hasCamera = 0;
    }
    mode->pad->destroy(mode->pad);
    if (mode->photoBuffer)
    {
        mode->photoBuffer->Release();
        mode->photoBuffer = nullptr;
    }
    if (mode->thumbnailBuffer)
    {
        mode->thumbnailBuffer->Release();
        mode->thumbnailBuffer = nullptr;
    }
    FreeQuad(mode->viewfinderQuad);
    FreeQuad(mode->polaroidQuad);
    mode->polaroidQuad = nullptr;
    mode->viewfinderQuad = nullptr;
}
