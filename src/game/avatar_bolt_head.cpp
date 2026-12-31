#include "game/avatar_bolt_head.h"

#include <algorithm>
#include <cmath>

#include "core/inline_array.h"
#include "core/math.h"
#include "game/anim_layers.h"
#include "game/animation.h"
#include "game/app.h"
#include "game/avatar_callouts.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_showdown_town.h"
#include "game/avatars_world_of_sport.h"
#include "game/engine.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/game_callback3.h"
#include "game/hud_indicators.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/loading_screen.h"
#include "game/r1_audio.h"
#include "game/scene_control_common.h"
#include "game/session.h"
#include "game/vehicle_block_messages.h"
#include "game/world_effects.h"
#include "game/worlds.h"

using namespace avatars_misc;

namespace
{
enum State : int32_t
{
    kFree,
    kHeld,
    kOff,
    kWaiting,
};

enum Direction : int32_t
{
    kAtRest,
    kWindingUp,
    kGoingBack,
};

// The second animation slot's, in heldAnimState.
enum HeldAnim : int32_t
{
    kAnimOff,
    kAnimHeld,
    kAnimOutOfHeld,
    kAnimIntoHeld,
};

constexpr int32_t kKindTurns = 0;
constexpr int32_t kKindLock = 1;
constexpr int32_t kRotatePlays = 5;
constexpr int32_t kMsgBoltHeadProximity = 239; // objMsgId_Banjo_BoltHead_Proximity
constexpr int32_t kCalloutTurned = 1;
constexpr int32_t kCalloutRefused = 81;
constexpr int32_t kCalloutUnlocked = 237;
constexpr int32_t kCalloutGoingBack = 247;
constexpr int32_t kCalloutWindingUp = 248;
constexpr int32_t kGoingBackSound = 1;
constexpr int32_t kWindupSound = 4;
constexpr uint32_t kPlayerSlots = 2;

EntityAvatarBoltHeadState& Fields(Entity* entity)
{
    return entity->boltHead;
}

void Send(Object* object, void* message)
{
    object->objectClass->handleMessage(object, message);
}

// Passes the message on to everything it turns.
void SendToTurned(const EntityAvatarBoltHeadState& own, void* message)
{
    Entity* const* const end = InlineArray_End<Entity*>(own.turnedEntities);
    for (Entity* const* turned = InlineArray_Begin<Entity*>(own.turnedEntities); turned < end; ++turned)
        SendTo(*turned, message);
}

// The whole turns, as the Xbox rounds them.
float WholeTurns(float turns)
{
    return std::floor(turns);
}

void Play(Entity* entity, const char* name)
{
    Entity_PlayAnimEntry(entity, Entity_PickAnim(entity, name, nullptr));
}

bool SecondAnimationDone(const Entity* entity)
{
    const Animation* const animation = entity->animSlots ? entity->animSlots->slots[1]->animation : nullptr;
    return !animation || Animation_IsFinished(animation);
}

void RemoveIndicators(Entity* entity)
{
    HudIndicatorSet* const set = entity->world->level->indicators.levelSet;
    for (uint32_t slot = 0; slot < kPlayerSlots; ++slot)
    {
        if (Profile* const player = Session_GetLocalPlayerInSlot(slot, false))
            HudIndicators_Remove(set, player, reinterpret_cast<Object*>(entity), nullptr);
    }
}

void GetDrawIndicator(Entity* entity, BlockMessageDrawIndicator* message)
{
    constexpr int32_t kRaisedKind = 110;
    constexpr float kRaise = 1.2f;
    if (message->usesMiddle)
    {
        const float scaled = entity->modelScale * entity->capsuleHeight * entity->scaleZ;
        Vec4 place = entity->capsuleBase;
        place.y += entity->capsuleHeight * 0.5f;
        message->position = Vec4_Through(place, entity->transform);
        message->position.y += scaled * 0.5f;
        if (message->indicatorType == kRaisedKind)
            message->position.y += kRaise;
    }
    else
    {
        message->position = entity->position;
    }
    if (message->indicatorType != kRaisedKind)
        message->drawsArrow = Fields(entity).state != kHeld;
}

void Register(Entity* entity, WorldMessageBoltHeadRegister* message)
{
    EntityAvatarBoltHeadState& own = Fields(entity);
    if (message->boltHeadId && message->boltHeadId != own.boltHeadId)
        return;
    *static_cast<Entity**>(InlineArray_Push(&own.turnedEntities)) = message->turnedEntity;
    own.state = message->canBeTurned ? kFree : kOff;
    own.releasesAfterTurn = message->releasesAfterTurn;
    own.combination = message->combination;
    own.isSilent = message->isSilent;
    if (message->waitTime > 0.0f)
        own.waitTime = message->waitTime;
    else if (message->waitTime < 0.0f)
        own.waitTime = 0.0f;
    if (message->proximityRange > 0.0f)
        own.proximityRange = message->proximityRange;
    message->isRegistered = 1;
}

void Activated(Entity* entity, WorldMessageBoltHeadActivated* message)
{
    EntityAvatarBoltHeadState& own = Fields(entity);
    message->canTurnAgain = 1;
    message->releasesTurner = own.releasesAfterTurn;
    SendToTurned(own, message);
    if (message->releasesTurner)
    {
        own.turner = nullptr;
        own.stepsSinceRelease = 0;
        own.state = kFree;
        own.wantedTurns = 1.0f;
    }
    if (!message->canTurnAgain)
        own.state = kOff;
    if (!message->keepsHold)
        own.state = kWaiting;
}

void LockOn(Entity* entity, WorldMessageBoltHeadLockOn* message)
{
    constexpr int32_t kSceneComboLock = 50;
    EntityAvatarBoltHeadState& own = Fields(entity);
    own.stepsSinceRelease = 0;
    own.turner = message->turner;
    message->canBeTurned = 1;
    SendToTurned(own, message);
    if (!message->canBeTurned)
    {
        own.wasLockOnAccepted = 0;
        own.state = kFree;
        Entity_RunCallouts(entity, kCalloutRefused, nullptr);
        return;
    }
    own.wasLockOnAccepted = 1;
    if (own.state == kFree)
    {
        message->canBeTurned = 1;
        message->turnsInSteps = own.kind == kKindLock;
        EntityAvatarBoltHead_GetStandPlace(entity, message);
        own.state = kHeld;
    }
    if (own.kind == kKindLock && own.wasLockOnAccepted)
    {
        const Entity* const player = World_GetLocalPlayerActor(entity->world);
        IngameView_ShowFullViewport(g_app->layoutStack, &own.comboLock, kSceneComboLock, player->player);
    }
}

void Release(Entity* entity, void* message)
{
    EntityAvatarBoltHeadState& own = Fields(entity);
    if (own.kind == kKindLock && own.comboLock.isOpen)
    {
        own.comboLock.wantsClose = 1;
        own.comboLock.outcome = 1;
    }
    own.turner = nullptr;
    own.stepsSinceRelease = 0;
    own.wantedTurns = 0.0f;
    own.turnsMade -= WholeTurns(own.turnsMade);
    if (own.state == kHeld)
        own.state = kFree;
    SendToTurned(own, message);
}

void Progress(Entity* entity, WorldMessageBoltHeadProgress* message)
{
    EntityAvatarBoltHeadState& own = Fields(entity);
    if (own.kind != kKindTurns)
        return;
    if (own.motion == kGoingBack)
    {
        message->turns = 0.0f;
        message->isOver = 1;
    }
    else if (own.motion == kAtRest && message->turns != 0.0f)
    {
        own.isReversed = message->isReversed;
    }
    if (message->turns == 0.0f)
    {
        own.stepsSinceRelease = 0;
        own.turnsMade -= WholeTurns(own.turnsMade);
    }
    else if (message->isStep)
    {
        ++own.stepsSinceRelease;
    }
    own.wantedTurns = message->turns;
}

// Tells everything it has made another turn, and lets go or waits as they answer.
void Turned(Entity* entity)
{
    EntityAvatarBoltHeadState& own = Fields(entity);
    WorldMessageBoltHeadActivated message{};
    WorldMessage_Init(&message, kObjMsgBanjoBoltHeadActivated);
    message.turnCount = static_cast<int32_t>(WholeTurns(own.turnsMade));
    message.boltHeadId = static_cast<uint8_t>(own.boltHeadId);
    message.canTurnAgain = 1;
    message.releasesTurner = own.releasesAfterTurn;
    SendToTurned(own, &message);
    if (message.releasesTurner || !message.canTurnAgain)
        message.keepsHold |= own.waitTime > 0.0f;
    if (own.turner)
        Send(own.turner, &message);
    if (message.releasesTurner)
    {
        if (!message.keepsHold)
            own.turner = nullptr;
        own.stepsSinceRelease = 0;
        own.turnsMade = 1.0f;
        own.state = kFree;
        own.wantedTurns = 1.0f;
    }
    if (!message.canTurnAgain)
    {
        if (!message.keepsHold)
            own.turner = nullptr;
        own.turnsMade = 0.0f;
        own.state = kOff;
        own.wantedTurns = 0.0f;
    }
    if (!own.isSilent)
        Entity_RunCallouts(entity, kCalloutTurned, nullptr);
    StopHandle(&entity->soundSlots[kGoingBackSound].handle);
    Play(entity, "oninto");
    if (ModelInstance* const model = Model(entity))
        ModelEffects_StartByName(entity->world, model, "wrenchitactivate", 1.0f);
    if (message.keepsHold)
    {
        own.waitTimeLeft = own.waitTime;
        own.state = kWaiting;
        own.canTurnAgain = message.canTurnAgain;
    }
}

void StepTurning(Entity* entity, float before, float perSecond)
{
    constexpr float kNear = 0.001f;
    EntityAvatarBoltHeadState& own = Fields(entity);
    if (own.turnsMade > before)
    {
        const float speed = Math_Remap((own.turnsMade - before) * perSecond, 0.0f, 2.0f, 0.0f, 1.0f);
        EntityAvatarBoltHead_UpdateWindupSound(entity, 0, speed);
        own.motion = kWindingUp;
    }
    WorldMessageBoltHeadProgress progress{};
    WorldMessage_Init(&progress, kObjMsgBanjoBoltHeadProgress);
    progress.turns = own.turnsMade;
    SendToTurned(own, &progress);
    if (WholeTurns(before) < WholeTurns(own.turnsMade))
        Turned(entity);
    if (own.turnsMade < before - kNear)
    {
        StopHandle(&entity->soundSlots[kWindupSound].handle);
        if (!AudioEmitter_IsPlaying(&entity->soundSlots[kGoingBackSound].handle))
            Entity_RunCallouts(entity, kCalloutGoingBack, nullptr);
        own.motion = kGoingBack;
    }
}
} // namespace

// 0x8220CFF8
const ObjectClass* EntityAvatarBoltHead_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarBoltHead_GetSize;
        table.init = EntityAvatarBoltHead_Init;
        table.destroy = EntityAvatarBoltHead_Destroy;
        table.handleMessage = EntityAvatarBoltHead_HandleMessage;
        table.step = EntityAvatarBoltHead_Step;
        return table;
    }();
    return &objectClass;
}

// 0x823F8B28. The Xbox's own entity is 2896 bytes.
void EntityAvatarBoltHead_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarBoltHeadParams);
}

// 0x823F8B40
int32_t EntityAvatarBoltHead_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarBoltHeadState& own = Fields(entity);
    const auto& ownParams = *static_cast<const EntityAvatarBoltHeadParams*>(params);
    entity->gridEntry.skipsAutoUpdate = 1;
    own.kind = ownParams.kind;
    own.boltHeadId = ownParams.id;
    own.waitTime = ownParams.waitTime;
    InlineArray_Init(&own.turnedEntities, sizeof(Entity*), 0, 0);
    own.wasLockOnAccepted = 1;
    own.motion = kAtRest;
    own.rotateAnimState = 0;
    own.state = kFree;
    own.turnsMade = 0.0f;
    own.wantedTurns = 0.0f;
    own.shownTurnShare = 0.0f;
    own.proximityRange = 5.0f;
    own.indicatorType = HudIndicators_FindTypeByName(ownParams.indicatorName);
    own.heldAnimState = kAnimHeld;
    own.isHeld = 0;
    return 1;
}

// 0x823F8BE0
void EntityAvatarBoltHead_Destroy(Object* object)
{
    InlineArray_Free(&Fields(AsEntity(object)).turnedEntities);
}

// 0x823F8BE8
void EntityAvatarBoltHead_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarBoltHeadState& own = Fields(entity);
    const float step = Entity_GetUnpausedFrameTime(entity);
    avatar_Step(entity, world);
    ModelInstance* const model = Model(entity);
    if (own.areEffectsOff && own.state == kOff)
    {
        if (model)
            ModelEffects_StopByName(world, model, "wrenchit");
        own.areEffectsOff = 0;
    }
    else if (!own.areEffectsOff && own.state != kOff)
    {
        if (model)
            ModelEffects_StartByName(world, model, "wrenchit", 1.0f);
        own.areEffectsOff = 1;
    }

    if (own.state == kFree)
    {
        WorldMessageObject message{};
        WorldMessage_Init(&message, kMsgBoltHeadProximity);
        message.object = entity;
        own.waitTimeLeft = 0.0f;
        const Vec4 position = entity->position;
        const float range = own.proximityRange * own.proximityRange;
        const WorldPlayerActor* const end = world->playerActorsEnd;
        for (const WorldPlayerActor* entry = world->playerActors; entry < end; ++entry)
        {
            const Vec4 offset = Vec4_Sub(entry->actor->position, position);
            if (Vec4_Dot3(offset, offset) < range)
                SendTo(entry->actor, &message);
        }
    }
    else if (own.state == kWaiting)
    {
        own.waitTimeLeft = std::max(own.waitTimeLeft - step, 0.0f);
        if (own.waitTimeLeft == 0.0f)
        {
            EntityAvatarBoltHead_ReleaseAttached(entity);
            own.state = own.canTurnAgain ? kFree : kOff;
        }
    }

    if (own.kind == kKindTurns)
        EntityAvatarBoltHead_UpdateRotate(entity);
    else if (own.kind == kKindLock)
        EntityAvatarBoltHead_CheckCombination(entity);
    EntityAvatarBoltHead_UpdateLockedOnAnim(entity);
}

// 0x823F8DB0
void EntityAvatarBoltHead_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarBoltHeadState& own = Fields(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarGetDrawIndicator:
        GetDrawIndicator(entity, static_cast<BlockMessageDrawIndicator*>(message));
        return;
    case kObjMsgAvatarSetIndicatorActiveStatus:
    {
        if (!own.indicatorType)
            break;
        const int32_t active = static_cast<const WorldMessageIndicatorActive*>(message)->isActive;
        for (uint32_t slot = 0; slot < kPlayerSlots; ++slot)
        {
            if (Profile* const player = Session_GetLocalPlayerInSlot(slot, false))
                HudIndicators_SetLevelIndicatorActive(&entity->world->level->indicators, player, object, nullptr, active);
        }
        break;
    }
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        Entity** const end = InlineArray_End<Entity*>(own.turnedEntities);
        Entity** const turned =
            std::find_if(InlineArray_Begin<Entity*>(own.turnedEntities), end, [&](const Entity* it) { return it == removed; });
        if (turned != end)
            InlineArray_Remove(&own.turnedEntities, turned);
        break;
    }
    case kObjMsgSceneBegin:
        if (own.indicatorType && !InChallenge(entity))
            HudIndicators_AddForLocalPlayers(entity, nullptr, own.indicatorType, nullptr);
        break;
    case kObjMsgSceneEnd:
        if (own.indicatorType && !InChallenge(entity))
            RemoveIndicators(entity);
        break;
    case kObjMsgBanjoBoltHeadRegister:
        Register(entity, static_cast<WorldMessageBoltHeadRegister*>(message));
        break;
    case kObjMsgBanjoBoltHeadActivated:
        Activated(entity, static_cast<WorldMessageBoltHeadActivated*>(message));
        break;
    case kObjMsgBanjoBoltHeadLockOn:
        LockOn(entity, static_cast<WorldMessageBoltHeadLockOn*>(message));
        break;
    case kObjMsgBanjoBoltHeadRelease:
        Release(entity, message);
        break;
    case kObjMsgBanjoBoltHeadProgress:
        Progress(entity, static_cast<WorldMessageBoltHeadProgress*>(message));
        break;
    case kObjMsgBanjoBoltHeadSetActiveStatus:
    {
        const auto& status = *static_cast<const WorldMessageBoltHeadActiveStatus*>(message);
        if (status.boltHeadId && status.boltHeadId != own.boltHeadId)
            break;
        if (status.canBeTurned)
        {
            own.state = kFree;
        }
        else
        {
            own.state = kOff;
            EntityAvatarBoltHead_ReleaseAttached(entity);
        }
        break;
    }
    case scene_control::kObjMsgBanjoChallengeStart:
        if (own.indicatorType && InChallenge(entity))
            HudIndicators_AddForLocalPlayers(entity, nullptr, own.indicatorType, nullptr);
        break;
    case scene_control::kObjMsgBanjoChallengeNotifyFinish:
        if (own.indicatorType && InChallenge(entity))
            RemoveIndicators(entity);
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x823F94A0
void EntityAvatarBoltHead_UpdateRotate(Entity* entity)
{
    constexpr float kShortestStep = 0.001f;
    constexpr float kMostBack = -1.0f; // turns a second
    constexpr float kMostOn = 5.0f;
    constexpr float kMoved = 0.00001f;
    constexpr float kShownAtRest = 0.02f;
    EntityAvatarBoltHeadState& own = Fields(entity);
    const float before = own.turnsMade;
    const float step = std::max(entity->frameTime, kShortestStep);
    const float perSecond = 1.0f / step;
    own.turnsMade += std::clamp((own.wantedTurns - before) * 0.5f * perSecond, kMostBack, kMostOn) * step;
    if (!own.rotateAnimState)
    {
        Play(entity, "rotate");
        Avatar_HoldAnimLayer(entity, 0);
        own.rotateAnimState = kRotatePlays;
    }

    if (own.rotateAnimState == kRotatePlays && (before < own.turnsMade - kMoved || before > own.turnsMade + kMoved))
    {
        if (own.motion != kGoingBack)
            StepTurning(entity, before, perSecond);
    }
    else
    {
        StopHandle(&entity->soundSlots[kWindupSound].handle);
        StopHandle(&entity->soundSlots[kGoingBackSound].handle);
    }
    if (own.shownTurnShare < kShownAtRest)
    {
        StopHandle(&entity->soundSlots[kGoingBackSound].handle);
        own.motion = kAtRest;
    }

    const float part = own.turnsMade - WholeTurns(own.turnsMade);
    if ((own.turnsMade < before && part > own.shownTurnShare) || own.turnsMade == 0.0f)
        own.shownTurnShare = 0.0f;
    else
        own.shownTurnShare = std::max(part, 0.0f);
    if (HasSlotAnim(entity) && own.rotateAnimState == kRotatePlays)
        Avatar_SetAnimLayerTime(entity, 0, own.isReversed ? own.shownTurnShare : 1.0f - own.shownTurnShare);
}

// 0x823F99A8
void EntityAvatarBoltHead_CheckCombination(Entity* entity)
{
    EntityAvatarBoltHeadState& own = Fields(entity);
    if (own.state != kHeld)
        return;
    int32_t shown = 0;
    for (const uint8_t digit : own.comboLock.digits)
        shown = shown * 10 + digit;
    if (shown != own.combination)
        return;
    Entity_RunCallouts(entity, kCalloutUnlocked, nullptr);
    own.state = kOff;
    WorldMessageBoltHeadActivated message{};
    WorldMessage_Init(&message, kObjMsgBanjoBoltHeadActivated);
    message.releasesTurner = 1;
    message.canTurnAgain = 0;
    SendToTurned(own, &message);
    if (own.turner)
        Send(own.turner, &message);
    own.comboLock.wantsClose = 1;
    own.comboLock.outcome = 2;
    Play(entity, "activate");
}

// 0x823F9AC0
void EntityAvatarBoltHead_GetStandPlace(const Entity* entity, WorldMessageBoltHeadLockOn* message)
{
    constexpr float kPi = 3.1415927f;
    if (!entity->linkedElementId)
        return;
    const LevelElementLists* const lists = entity->world->elementLists;
    Vec4 position{};
    float angles[3] = {};
    message->hasStandPosition = 1;
    LevelElements_GetPosition(lists, entity->linkedElementId, &position);
    LevelElements_GetAngles(lists, entity->linkedElementId, angles);
    // Who turns it faces it.
    angles[0] = -angles[0];
    angles[1] += kPi;
    message->standPosition = position;
    message->standRotation = Quat_Normalize(Quat_FromEuler(angles));
}

// 0x823F9FB0
void EntityAvatarBoltHead_UpdateWindupSound(Entity* entity, uint32_t kind, float speed)
{
    constexpr const char* kSlider = "bolthead_windup_speed";
    switch (kind)
    {
    case 0:
    {
        AudioEmitterHandle& sound = entity->soundSlots[kWindupSound].handle;
        if (AudioEmitter_IsPlaying(&sound))
        {
            AudioEmitter_SetSliderValue(sound.emitter, kSlider, speed * 100.0f);
            LevelScript_RecordCueSlider(sound.emitter, kSlider);
        }
        else
        {
            Entity_RunCallouts(entity, kCalloutWindingUp, nullptr);
        }
        break;
    }
    case 1:
        if (!AudioEmitter_IsPlaying(&entity->soundSlots[kGoingBackSound].handle))
            Entity_RunCallouts(entity, kCalloutGoingBack, nullptr);
        break;
    case 2:
        if (!Fields(entity).isSilent)
            Entity_RunCallouts(entity, kCalloutTurned, nullptr);
        break;
    default:
        break;
    }
}

// 0x823FA088. With a wait set it first tells who turns it that it has turned, and lets go after the wait.
void EntityAvatarBoltHead_ReleaseAttached(Entity* entity)
{
    EntityAvatarBoltHeadState& own = Fields(entity);
    if (!own.turner)
        return;
    if (own.state == kWaiting)
    {
        if (own.waitTimeLeft > 0.0f)
            return;
    }
    else if (own.waitTime > 0.0f)
    {
        WorldMessageBoltHeadActivated activated{};
        WorldMessage_Init(&activated, kObjMsgBanjoBoltHeadActivated);
        activated.canTurnAgain = 1;
        activated.releasesTurner = 1;
        activated.keepsHold = 1;
        activated.turnCount = 0;
        activated.boltHeadId = static_cast<uint8_t>(own.boltHeadId);
        Send(own.turner, &activated);
        own.waitTimeLeft = own.waitTime;
        own.state = kWaiting;
        return;
    }
    WorldMessage release{};
    WorldMessage_Init(&release, kObjMsgBanjoBoltHeadRelease);
    Send(own.turner, &release);
    SendToTurned(own, &release);
    own.turner = nullptr;
}

// 0x823FA198
void EntityAvatarBoltHead_UpdateLockedOnAnim(Entity* entity)
{
    EntityAvatarBoltHeadState& own = Fields(entity);
    own.isHeld = own.state == kHeld;
    switch (own.heldAnimState)
    {
    case kAnimOff:
        if (own.isHeld)
        {
            Play(entity, "lockedoninto");
            own.heldAnimState = kAnimIntoHeld;
        }
        break;
    case kAnimHeld:
        if (!own.isHeld)
        {
            Play(entity, "lockedonoutof");
            own.heldAnimState = kAnimOutOfHeld;
        }
        break;
    case kAnimOutOfHeld:
        if (SecondAnimationDone(entity))
        {
            Play(entity, "off");
            own.heldAnimState = kAnimOff;
        }
        break;
    case kAnimIntoHeld:
        if (SecondAnimationDone(entity))
        {
            Play(entity, "lockedon");
            own.heldAnimState = kAnimHeld;
        }
        break;
    default:
        break;
    }
}
