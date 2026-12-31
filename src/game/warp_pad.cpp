#include "game/warp_pad.h"

#include <cmath>

#include "core/inline_array.h"
#include "core/math.h"
#include "game/achievements.h"
#include "game/app.h"
#include "game/avatar_callouts.h"
#include "game/draw_context.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/game_callback3.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/loading_screen.h"
#include "game/model_instance.h"
#include "game/profiles.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/ui.h"

namespace
{
constexpr int32_t kWarpBucket = 8;
constexpr int32_t kPads = 6;
constexpr int32_t kPadSet = 1;        // the progress flag set of the pads unlocked
constexpr int32_t kCalloutAppear = 9; // avatarCalloutId_Appear
constexpr int32_t kCalloutTurnOff = 247;
constexpr int32_t kCalloutTurnOn = 248;
constexpr int32_t kRampValue = 1;     // the model value SetRamp1Enabled sets
constexpr int32_t kMenuUse = 512;     // the button menus the states show
constexpr int32_t kMenuSelect = 64;
constexpr int32_t kWarpPadScene = 35; // WarpPadMenu_c
constexpr float kHalfPi = 1.57079637f; // flt_82109808

// SetState's states.
constexpr int32_t kStateLowered = 1;
constexpr int32_t kStateIdle = 2;
constexpr int32_t kStatePrompt = 3;
constexpr int32_t kStateMenu = 4;
constexpr int32_t kStatePicked = 5;

// SetWarpTargetMode's modes.
constexpr uint32_t kModeNone = 0;
constexpr uint32_t kModeOut = 1;
constexpr uint32_t kModeIn = 2;

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

// The point through the matrix's four rows, w included.
Vec4 TransformPoint(const Matrix44& m, const Vec4& v)
{
    const Vec4 turned = Vec3_TransformNormal(v, m);
    return Vec4{turned.x + m.r[3].x, turned.y + m.r[3].y, turned.z + m.r[3].z, turned.w + m.r[3].w};
}

// The middle of the entity's local box.
Vec4 BoxMiddle(const Entity* entity)
{
    const Vec4& min = entity->localBoxMin;
    const Vec4& max = entity->localBoxMax;
    return Vec4{(max.x - min.x) * 0.5f + min.x, (max.y - min.y) * 0.5f + min.y, (max.z - min.z) * 0.5f + min.z,
                (max.w - min.w) * 0.5f + min.w};
}

float Length3(const Vec4& v)
{
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

Matrix44 Translation(float x, float y, float z)
{
    return Matrix44{{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {x, y, z, 1.0f}}};
}

void Send(Entity* entity, void* message)
{
    reinterpret_cast<WorldEntityObject*>(entity)->HandleMessage(message);
}

// Has the player's body let go of the leave place while it holds it.
void ReleaseLeavePlace(EntityAvatarWarpPadState& warp)
{
    if (!warp.bodyHoldsLeavePlace)
        return;
    ActorBody* const body = warp.player->body;
    if (body->placesCamera)
    {
        body->cameraJumps = 1;
        body->releasesCamera = 1;
    }
    warp.bodyHoldsLeavePlace = 0;
}

void StartWarp(Entity* pad, int32_t reverse)
{
    InlineArray& warped = pad->warpPad.warpedEntities;
    new WarpPadEffect(pad->world, pad, InlineArray_Begin<Entity*>(warped), warped.count, reverse);
}
} // namespace

// 0x8249EF08. Asks each entity whether an actor drives it and hides its fuel; the blur starts held.
WarpPadEffect::WarpPadEffect(GameWorld* world, Entity* pad, Entity* const* entities, int32_t count,
                             int32_t reverse)
    : LinkedWorldObject(world, kWarpBucket)
{
    constexpr float kMinRange = 20.0f; // flt_821024E4
    entryCount = count;
    this->pad = pad;
    isReversed = reverse;
    duration = 1.0f;
    pullsToTarget = 0;
    isEndHandled = 0;
    onEnd = EntityAvatarShowDownTownWarpPad_OnWarpEnd;
    if (!pad)
    {
        targetPoint = Vec4{};
    }
    else
    {
        const auto* const model = reinterpret_cast<const ModelInstance*>(pad->model);
        if (!model || !ModelInstance_FindNamedPoint(model, world, "warptarget", &pad->transform, &targetPoint, nullptr, nullptr))
            targetPoint = TransformPoint(pad->transform, BoxMiddle(pad));
    }
    leadEntry = 0;
    WorldMessageFuelVisible hide;
    WorldMessage_Init(&hide, kObjMsgBanjoVehicleSetFuelVisible);
    hide.isVisible = 0;
    for (int32_t i = 0; i < count; ++i)
    {
        entries[i].entity = entities[i];
        WorldMessageDrivenByActor driven;
        WorldMessage_Init(&driven, kObjMsgBanjoAvatarDrivenByActor);
        Send(entities[i], &driven);
        entries[i].isDrivenByActor = driven.isDriven;
        if (driven.isDriven)
            leadEntry = i;
        Send(entities[i], &hide);
    }
    time = reverse ? 1.0f : 0.0f;
    blur = new ScreenBlurEffect(world, -1.0f, 0.0f, false);
    Entity* const first = entries[0].entity;
    center = TransformPoint(first->transform, BoxMiddle(first));
    flags |= 2;
    const float range = Length3(Sub(center, targetPoint));
    radius = kMinRange - range >= 0.0f ? kMinRange : range;
}

// 0x8249F1E8 is its deleting form: the blur is stopped first.
WarpPadEffect::~WarpPadEffect()
{
    if (blur)
    {
        blur->isStopped = 1;
        blur = nullptr;
    }
}

// 0x8249F260. Steps the time and drives the blur by it, then poses each entity's models for the slot: scaled about
// the driven entry's position, or turned to targetPoint and pulled onto it. Once the time runs out the end is handled.
int32_t WarpPadEffect::Update(float frameTime, int32_t index)
{
    bool done = false;
    if (!isReversed)
    {
        time += frameTime;
        if (time > duration)
        {
            time = duration;
            done = true;
        }
    }
    else
    {
        time -= frameTime;
        if (time < 0.0f)
        {
            time = 0.0f;
            done = true;
        }
    }
    if (blur)
    {
        const float part = time / duration;
        blur->holdsValues = 1;
        blur->fade = part;
        blur->scale = 1.0f;
        blur->secondFade = part;
    }

    if (entryCount <= 0)
    {
        done = true;
    }
    else
    {
        Values& values = slotValues[index];
        center = entries[0].entity->position;
        values.modelCount = 0;
        const float t = time / duration;
        const float cube = t * t * t;
        const float shine = Math_Remap(t, 0.0f, 0.7f, 0.0f, 0.2f);
        const float swell = -((t + 0.3f) * (t - 1.0f)) * 3.33333325f;
        const float stretch = cube >= 0.6f ? (1.0f - cube) * 2.5f * 4.0f : cube * 5.0f + 1.0f;
        const float fade = pullsToTarget ? 1.0f - t * 0.3f : 1.0f - t * 0.7f;
        Matrix44 scale = Matrix44_Scaling(fade * swell, fade * stretch, fade * swell);
        const Vec4 lead = entries[leadEntry].entity->position;
        for (int32_t i = 0; i < entryCount; ++i)
        {
            Entry& entry = entries[i];
            Entity* const entity = entry.entity;
            Matrix44 transform = entity->transform;
            entry.slotCentres[index] = TransformPoint(transform, BoxMiddle(entity));
            if (pullsToTarget)
            {
                // The scale is turned into the frame facing targetPoint and kept so for the entries after.
                const Vec4 away = Sub(entry.slotCentres[index], targetPoint);
                float pitch = 0.0f;
                float yaw = 0.0f;
                Vector3_ToPitchYaw(&pitch, &yaw, away);
                Matrix44 turn;
                Matrix44_SetRotationY(&turn, kHalfPi - yaw);
                Matrix44 roll;
                Matrix44_RotationZ(&roll, kHalfPi);
                const Matrix44 frame = Matrix44_Multiply(turn, roll);
                scale = Matrix44_Multiply(Matrix44_Multiply(frame, scale), Matrix_Inverse(frame));
                const float distance = Length3(away);
                const float pull = (distance - stretch * 0.5f) / distance * t * t * t;
                const Vec4 position = transform.r[3];
                transform = Matrix44_Multiply(transform, scale);
                transform.r[3] = Vec4{(targetPoint.x - position.x) * pull + position.x,
                                      (targetPoint.y - position.y) * pull + position.y,
                                      (targetPoint.z - position.z) * pull + position.z, 1.0f};
            }
            else
            {
                const Vec4 offset = Sub(entity->position, lead);
                transform = Matrix44_Multiply(Translation(-offset.x, -offset.y, -offset.z), transform);
                transform = Matrix44_Multiply(scale, transform);
                transform = Matrix44_Multiply(Translation(offset.x, offset.y, offset.z), transform);
            }
            ModelDrawEntry* const out = &values.models[values.modelCount];
            if (entry.isDrivenByActor)
            {
                values.modelCount += ModelDrawEntries_FillFromVehicle(out, entity, kModels - values.modelCount, shine, &transform);
            }
            else
            {
                values.modelCount += entity->world ? ModelDrawEntry_FillFromEntity(out, entity, shine) : 0;
                out->transform = transform;
            }
        }
        slotTimes[index] = time;
    }

    if (!done)
        return 0;
    if (isEndHandled)
        return 1;
    isEndHandled = 1;
    if (onEnd && pad)
        onEnd(pad);
    WorldMessageFuelVisible show;
    WorldMessage_Init(&show, kObjMsgBanjoVehicleSetFuelVisible);
    show.isVisible = 1;
    for (int32_t i = 0; i < entryCount; ++i)
        Send(entries[i].entity, &show);
    return 0;
}

// 0x8249FD38
void WarpPadEffect::Draw(const RenderFrameMessage* message, int32_t slot)
{
    Values& values = slotValues[slot];
    if (values.modelCount)
        ModelDrawEntries_Draw(values.models, values.modelCount, message, message->drawContext->view, 0, nullptr, 0, 0);
}

// 0x8249FDB8. A removed entity's entry takes the last one's place; a removed pad is let go.
void WarpPadEffect::HandleMessage(void* message)
{
    const auto* const base = static_cast<const WorldMessage*>(message);
    if (base->type != kObjMsgSceneAvatarRemoved)
        return;
    const void* const object = static_cast<const WorldMessageObject*>(base)->object;
    for (int32_t i = 0; i < entryCount; ++i)
    {
        if (object != entries[i].entity)
            continue;
        entries[i].entity = nullptr;
        if (i < entryCount - 1)
            entries[i] = entries[entryCount - 1];
        --i;
        --entryCount;
    }
    if (object == pad)
        pad = nullptr;
}

// 0x82204C30
void EntityAvatarShowDownTownWarpPad_OnWarpEnd(Entity* pad)
{
    if (pad->warpPad.warpMode == kModeOut)
    {
        EntityAvatarShowDownTownWarpPad_SetWarpTargetMode(pad, kModeIn);
        return;
    }
    EntityAvatarShowDownTownWarpPad_SetWarpTargetMode(pad, kModeNone);
    EntityAvatarShowDownTownWarpPad_SetState(pad, kStateIdle);
}

// 0x82426100. An unlocked pad starts idle with its ramp on.
int32_t EntityAvatarShowDownTownWarpPad_Init(Entity* pad, const WarpPadParams* params)
{
    EntityAvatarWarpPadState& warp = pad->warpPad;
    warp.padId = params->padId;
    warp.phantomHeight = params->phantomHeight;
    warp.warpMode = kModeNone;
    warp.phantomHalfWidth = params->phantomHalfWidth;
    warp.targetPad = kPads;
    InlineArray_Init(&warp.entitiesOnPad, sizeof(Entity*), 0, 0);
    InlineArray_Init(&warp.warpedEntities, sizeof(Entity*), 0, 0);
    warp.dialogs[0] = params->dialogs[0];
    warp.dialogs[1] = params->dialogs[1];
    warp.dialogs[2] = params->dialogs[2];
    const bool unlocked =
        Player_IsProgressFlagSet(g_session.players[0], kPadSet, static_cast<uint32_t>(warp.padId));
    EntityAvatarShowDownTownWarpPad_SetState(pad, unlocked ? kStateIdle : 0);
    EntityAvatarShowDownTownWarpPad_SetRamp1Enabled(pad, unlocked ? 1 : 0);
    return 1;
}

// 0x824261E8
void EntityAvatarShowDownTownWarpPad_Destroy(Entity* pad)
{
    InlineArray_Free(&pad->warpPad.entitiesOnPad);
    InlineArray_Free(&pad->warpPad.warpedEntities);
}

// 0x82427F48. Unlocks the pad for the first player; the first and second unlocked queue their dialog, which is
// true. The pad stands in as the dialog's object, which gets messages through its class's HandleMessage.
bool EntityAvatarShowDownTownWarpPad_Unlock(Entity* pad, GameWorld* world)
{
    EntityAvatarWarpPadState& warp = pad->warpPad;
    Profile* const first = g_session.players[0];
    Player_SetProgressFlag(first, kPadSet, static_cast<uint32_t>(warp.padId), true);
    int32_t unlocked = 0;
    for (int32_t i = 0; i < kPads; ++i)
        unlocked += Player_IsProgressFlagSet(first, kPadSet, static_cast<uint32_t>(i));
    const uint32_t* dialog = nullptr;
    if (unlocked == 1)
        dialog = &warp.dialogs[0];
    else if (unlocked == 2)
        dialog = &warp.dialogs[1];
    bool queued = false;
    if (dialog && *dialog)
    {
        warp.unlockDialogId = Dialog_QueueAsset(world->level->dialogQueue, dialog,
                                          reinterpret_cast<SceneListObject*>(pad), first, "", 1, nullptr, 0,
                                          nullptr, 0, 0, 0, 0);
        queued = true;
    }
    Entity_RunCallouts(pad, kCalloutAppear, 0);
    EntityAvatarShowDownTownWarpPad_SetRamp1Enabled(pad, 1);
    return queued;
}

// 0x82428548. Sets the model's ramp value; off keeps the "ramp1" emitter's values and zeroes them, on puts them back.
void EntityAvatarShowDownTownWarpPad_SetRamp1Enabled(Entity* pad, int32_t enable)
{
    EntityAvatarWarpPadState& warp = pad->warpPad;
    auto* const instance = reinterpret_cast<ModelInstance*>(pad->model);
    RenderGraphEffects* const effects = instance->renderGraph->effects;
    RenderGraphEmitter* emitter = nullptr;
    ModelObjectValues_Set(&instance->objectValues, kRampValue, enable != 0);
    if (!effects)
        return;
    RenderGraphEffects_FindEmitters(effects, "ramp1", 1, &emitter);
    if (!emitter)
        return;
    const float x = RenderGraphEmitter_GetUSpeed(emitter);
    const float y = RenderGraphEmitter_GetVSpeed(emitter);
    const float z = RenderGraphEmitter_GetTurnSpeed(emitter);
    if (enable)
    {
        if (x == 0.0f && y == 0.0f && z == 0.0f)
        {
            RenderGraphEmitter_SetFrame(emitter, 0.0f);
            RenderGraphEmitter_SetUSpeed(emitter, warp.rampValues[0]);
            RenderGraphEmitter_SetVSpeed(emitter, warp.rampValues[1]);
            RenderGraphEmitter_SetTurnSpeed(emitter, warp.rampValues[2]);
        }
    }
    else if (x != 0.0f || y != 0.0f || z != 0.0f)
    {
        warp.rampValues[0] = x;
        warp.rampValues[1] = y;
        warp.rampValues[2] = z;
        RenderGraphEmitter_SetUSpeed(emitter, 0.0f);
        RenderGraphEmitter_SetVSpeed(emitter, 0.0f);
        RenderGraphEmitter_SetTurnSpeed(emitter, 0.0f);
        RenderGraphEmitter_SetFrame(emitter, 0.0f);
    }
}

// 0x824286A8. Mode 0 lets the warped entities go; 1 holds the ones on the pad and warps them out; 2 moves them to
// the pad picked, stops the blur and warps them in. Other modes only set warpMode.
void EntityAvatarShowDownTownWarpPad_SetWarpTargetMode(Entity* pad, uint32_t mode)
{
    EntityAvatarWarpPadState& warp = pad->warpPad;
    InlineArray& warped = warp.warpedEntities;
    if (mode == kModeNone)
    {
        for (Entity** it = InlineArray_Begin<Entity*>(warped); it < InlineArray_End<Entity*>(warped); ++it)
            Entity_ReturnToVisibleList(*it);
        warped.count = 0;
        warped.end = warped.data;
    }
    else if (mode == kModeOut)
    {
        warped.count = 0;
        warped.end = warped.data;
        for (Entity** it = InlineArray_Begin<Entity*>(warp.entitiesOnPad); it < InlineArray_End<Entity*>(warp.entitiesOnPad); ++it)
        {
            *static_cast<Entity**>(InlineArray_Push(&warped)) = *it;
            Entity_RemoveFromVisibleList(*it);
        }
        StartWarp(pad, 0);
        Entity_RunCallouts(pad, kCalloutTurnOn, 0);
    }
    else if (mode == kModeIn)
    {
        WorldLevel* const level = pad->world->level;
        EntityAvatarShowDownTownWarpPad_MoveWarped(pad);
        LevelFillers_FillRegionsAround(&level->fillers, nullptr);
        if (warp.blur)
            warp.blur->isWarping = 1;
        StartWarp(pad, 1);
        Entity_RunCallouts(pad, kCalloutTurnOff, 0);
    }
    warp.warpMode = mode;
}

// 0x82428800. Leaving the prompt or the menu hides it and lets the player drive again; the new state shows its own.
// States 1, 4 and 5 keep the world's groups lowered, and 4 and 5 make the phantom's box three times the size.
void EntityAvatarShowDownTownWarpPad_SetState(Entity* pad, int32_t state)
{
    EntityAvatarWarpPadState& warp = pad->warpPad;
    bool lower = false;
    bool enlarged = false;
    if (warp.state == kStatePrompt)
    {
        IngameView_HideButtonMenu(warp.player->player, kMenuUse, 0);
        IngameView_UpdateFaceButtonMenu(warp.player);
    }
    else if (warp.state == kStateMenu)
    {
        Profile* const player = warp.player->player;
        IngameView_HideButtonMenu(player, kMenuSelect, 0);
        IngameView_HideFullViewport(g_app->layoutStack, player);
        IngameView_UpdateFaceButtonMenu(warp.player);
    }

    switch (state)
    {
    case kStateLowered:
        lower = true;
        break;
    case kStateIdle:
        ReleaseLeavePlace(warp);
        warp.player = nullptr;
        break;
    case kStatePrompt:
        IngameView_ShowButtonMenu(warp.player->player, kMenuUse);
        FullButtonMenu_SetXLabel(warp.player->player, "usewarppad");
        break;
    case kStateMenu:
    {
        Profile* const player = warp.player->player;
        IngameView_ShowButtonMenu(player, kMenuSelect);
        FullButtonMenu_SetALabel(player, "selectwarppad");
        FullButtonMenu_SetBLabel(player, "cancel");
        IngameView_ShowFullViewport(g_app->layoutStack, pad, kWarpPadScene, player);
        lower = true;
        enlarged = true;
        break;
    }
    case kStatePicked:
        lower = true;
        enlarged = true;
        break;
    default:
        break;
    }

    const uint8_t lowered = warp.holdsGroupsLowered;
    warp.state = state;
    warp.rebuildsPhantom = 1;
    warp.isPhantomEnlarged = enlarged;
    if (lower)
    {
        if (!lowered)
        {
            EntityGroupPauses_HoldOrRelease(&pad->world->holds, 0xFFFF, 0);
            warp.holdsGroupsLowered = 1;
        }
    }
    else if (lowered)
    {
        EntityGroupPauses_HoldOrRelease(&pad->world->holds, 0xFFFF, 1);
        warp.holdsGroupsLowered = 0;
    }
}

// 0x82426B90. The pad's frame takes the yaw of the player's ride; entities with a parent stay with it.
void EntityAvatarShowDownTownWarpPad_MoveWarped(Entity* pad)
{
    EntityAvatarWarpPadState& warp = pad->warpPad;
    const WarpPadPlacement& target = pad->world->level->warpPads[warp.targetPad];
    const Vec4 targetRotation = Quat_Normalize(Quat_FromEuler(target.angles));
    Matrix44 targetFrame = Matrix44_RotationQuaternion(targetRotation);
    targetFrame.r[3] = Vec4{target.position.x, target.position.y, target.position.z, 1.0f};

    Entity* const ride = warp.player->ride;
    float angles[3];
    Entity_GetWorldAngles(pad, angles);
    float rideAngles[3];
    Entity_GetWorldAngles(ride, rideAngles);
    angles[1] = rideAngles[1];
    const Vec4 rotation = Quat_Normalize(Quat_FromEuler(angles));
    Matrix44 frame = Matrix44_RotationQuaternion(rotation);
    frame.r[3] = Vec4{pad->position.x, pad->position.y, pad->position.z, 1.0f};
    const Matrix44 inverse = Matrix_Inverse(frame);
    const Vec4 unturn{-rotation.x, -rotation.y, -rotation.z, rotation.w};

    InlineArray& warped = warp.warpedEntities;
    for (Entity** it = InlineArray_Begin<Entity*>(warped); it < InlineArray_End<Entity*>(warped); ++it)
    {
        Entity* const entity = *it;
        const EntityNode* const parent = entity->node.parent;
        if (parent && parent->parent)
            continue;
        const Vec4 position = TransformPoint(targetFrame, TransformPoint(inverse, entity->position));
        const Vec4 turned = Quat_Multiply(targetRotation, Quat_Multiply(unturn, entity->rotation));
        float turnedAngles[3];
        QuaternionToAngles(turned, turnedAngles);
        Entity_MoveToPosition(entity, &position, turnedAngles, 0, 0);
    }
}
