#include <cstdint>

#include "core/inline_array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "game/anim_layers.h"
#include "game/animation.h"
#include "game/avatar_callouts.h"
#include "game/avatar_effects.h"
#include "game/avatars_banjoland.h"
#include "game/avatars_banjoland_util.h"
#include "game/avatars_showdown_town.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/level_script.h"
#include "game/props.h"

using namespace banjoland;

namespace
{
constexpr int32_t kStateOff = 0;
constexpr int32_t kStateStand = 1;
constexpr int32_t kStateTurnOff = 2;
constexpr int32_t kStateTurnOn = 3;

constexpr int32_t kCalloutTurnOff = 247; // avatarCalloutId_TurnOff
constexpr int32_t kCalloutTurnOn = 248;  // avatarCalloutId_TurnOn
constexpr float kDegrees = 0.017453292f;

Entity_AC0BanjolandSecurityCamera& SecurityCamera(Entity* entity)
{
    return entity->banjolandSecurityCamera;
}

void Play(Entity* entity, const char* name)
{
    Common_util_821C5848(entity, Common_util_8229BE40(entity, name, nullptr));
}

// Whether the animation in its first slot is over, also when it has none.
bool Finished(const Entity* entity)
{
    if (!entity->animSlots)
        return true;
    const Animation* const animation = entity->animSlots->slots[0]->animation;
    return !animation || Animation_IsFinished(animation);
}

void SetBoltHeadActive(Entity* entity, int32_t active)
{
    if (SecurityCamera(entity).isBoltHeadActive == active)
        return;
    Common_util_82542FC8(entity, active);
    SecurityCamera(entity).isBoltHeadActive = active;
}

// Puts what its params name where it is, and gives it to the level's place with its usedPlaceId.
void PutAvatar(Entity* entity, GameWorld* world)
{
    Entity_AC0BanjolandSecurityCamera& own = SecurityCamera(entity);
    if (!own.placedAsset)
        return;
    const Vec4 position = entity->position;
    float angles[3];
    Common_util_82217FD0(entity, angles);
    own.placedAvatar =
        AsEntity(Common_util_82384028(world, &own.placedAsset, &position, angles, 1.0f, entity->gameRef, 0, 0));
    const InlineArray& entries = entity->world->level->places;
    auto* const end = InlineArray_End<LevelPlace>(entries);
    for (auto* entry = InlineArray_Begin<LevelPlace>(entries); entry < end; ++entry)
    {
        if (entry->placeId == own.usedPlaceId)
        {
            entry->avatar = own.placedAvatar;
            return;
        }
    }
}
} // namespace

// 0x8243F8C0
void EntityPropsBanjolandSecurityCamera_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityPropsBanjolandSecurityCameraParams);
}

// 0x8243F8D8
const ObjectClass* EntityPropsBanjolandSecurityCamera_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityPropsBanjolandSecurityCamera_GetSize;
        table.init = EntityPropsBanjolandSecurityCamera_Init;
        table.destroy = EntityPropsBanjolandSecurityCamera_Destroy;
        table.handleMessage = EntityPropsBanjolandSecurityCamera_HandleMessage;
        table.step = EntityPropsBanjolandSecurityCamera_Slot5;
        table.stepAfterPhysics = MultiRef_callback_823F3CE8;
        return table;
    }();
    return &objectClass;
}

// 0x8243F968
int32_t EntityPropsBanjolandSecurityCamera_Init(Object* object, const ObjCreateParams* createParams)
{
    if (!props_Init(object, createParams))
        return 0;
    Entity* const entity = AsEntity(object);
    const auto* const params = static_cast<const EntityPropsBanjolandSecurityCameraParams*>(createParams);
    Entity_AC0BanjolandSecurityCamera& own = SecurityCamera(entity);
    own.unk164 = 0;
    own.unk10C = params->unk2AC * kDegrees;
    own.unk110 = params->unk2B0;
    for (int32_t i = 0; i < 6; ++i)
        own.unk114[i] = params->unk2B4[i] * kDegrees;
    own.unk12C = params->unk2CC;
    own.turnOnBlinkTime = params->turnOnBlinkTime;
    own.state = kStateOff;
    own.onBlinkTime = params->onBlinkTime;
    own.isBoltHeadActive = 1;
    own.lastIndicatorStatus = -1;
    own.boltHeadWaitTime = params->boltHeadWaitTime;
    own.placedAsset = params->placedAsset;
    avatar_util(entity, 1);
    own.unk150 = params->unk2D8;
    own.unk158 = params->unk2DC;
    own.unk154 = Asset_Get(&own.unk150, 0);
    return 1;
}

// 0x8243FA80
void EntityPropsBanjolandSecurityCamera_Destroy(Object* object)
{
    Entity_AC0BanjolandSecurityCamera& own = SecurityCamera(AsEntity(object));
    if (!own.unk154)
        return;
    Asset_Release(own.unk154);
    own.unk154 = nullptr;
}

// 0x8243FAC0
void EntityPropsBanjolandSecurityCamera_Slot5(Entity* entity, GameWorld* world)
{
    Entity_AC0BanjolandSecurityCamera& own = SecurityCamera(entity);
    const float step = entity->frameTime;
    if (own.state == kStateStand || own.state == kStateTurnOn)
    {
        if (own.timeSinceBlink > (own.state == kStateStand ? own.onBlinkTime : own.turnOnBlinkTime))
        {
            own.timeSinceBlink = 0.0f;
            Common_util_822B0CC0(entity, 1, Common_util_822B0D58(entity, 1) == 0, false);
        }
    }
    own.timeSinceBlink += step;
    own.stateTime += step;

    if (!own.isAttached && own.hasBegun)
    {
        if (own.state == kStateTurnOff)
        {
            if (Finished(entity))
            {
                own.stateTime = 0.0f;
                own.state = kStateOff;
            }
        }
        else if (own.state != kStateOff)
        {
            EntityPropsBanjolandSecurityCamera_SetState(entity, kStateTurnOff);
        }
        SetBoltHeadActive(entity, 0);
    }
    else
    {
        if (own.state == kStateTurnOn && Finished(entity))
        {
            Play(entity, "onstand");
            own.state = kStateStand;
            own.stateTime = 0.0f;
        }
        else if (own.state == kStateTurnOff && Finished(entity))
        {
            own.state = kStateOff;
            own.stateTime = 0.0f;
        }
        SetBoltHeadActive(entity, 1);
    }
    props_Slot5(entity, world);
}

// 0x8243FCF0
void EntityPropsBanjolandSecurityCamera_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    Entity_AC0BanjolandSecurityCamera& own = SecurityCamera(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsert:
        props_HandleMessage(object, message);
        PutAvatar(entity, static_cast<const WorldMessageWorld*>(message)->world);
        return;
    case kObjMsgAvatarSetIndicatorActiveStatus:
    {
        const int32_t active = static_cast<const WorldMessageIndicatorActive*>(message)->isActive;
        if (own.lastIndicatorStatus != active)
        {
            own.lastIndicatorStatus = active;
            if (Entity* const boltHead = Group82542E90(entity))
                Entity_Class(boltHead)->handleMessage(reinterpret_cast<Object*>(boltHead), message);
        }
        break;
    }
    case kObjMsgSceneAvatarRemoved:
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object == own.placedAvatar)
            own.placedAvatar = nullptr;
        break;
    case kObjMsgSceneBegin:
        Common_util_82542F10(entity, 1, 1, 0, 0.0f, own.boltHeadWaitTime, 0);
        Play(entity, "offimmediately");
        own.hasBegun = entity->rigidBody != nullptr;
        break;
    case kObjMsgObjectGetInteractState:
        static_cast<WorldMessageInteractState*>(message)->state = own.state == kStateOff;
        return;
    case kObjMsgBanjoBoltHeadActivated:
        EntityPropsBanjolandSecurityCamera_SetState(
            entity, own.state == kStateOff || own.state == kStateTurnOff ? kStateTurnOn : kStateTurnOff);
        break;
    case kObjMsgBanjoBoltHeadLockOn:
        static_cast<WorldMessageBoltHeadLockOn*>(message)->canBeTurned = 1;
        break;
    case kObjMsgBanjoChallengeObjectsInitialised:
        if (static_cast<uint32_t>(entity->world->level->gameRef) & entity->gameRef)
            own.state = kStateOff;
        break;
    default:
        break;
    }
    props_HandleMessage(object, message);
}

// 0x8243FF18
int32_t EntityPropsBanjolandSecurityCamera_SetState(Entity* entity, int32_t state)
{
    Entity_AC0BanjolandSecurityCamera& own = SecurityCamera(entity);
    if (state == own.state)
        return 0;
    switch (state)
    {
    case kStateStand:
        Play(entity, "onstand");
        break;
    case kStateTurnOff:
        Common_util_82223698(entity, kCalloutTurnOff, nullptr);
        Common_util_822B0CC0(entity, 1, 0, false);
        Common_util_822B0CC0(entity, 2, 0, false);
        Play(entity, "off");
        break;
    case kStateTurnOn:
        Common_util_822B0CC0(entity, 1, 1, false);
        Common_util_822B0CC0(entity, 2, 1, false);
        own.timeSinceBlink = 0.0f;
        if (own.state == kStateOff || own.state == kStateTurnOff)
            Common_util_82223698(entity, kCalloutTurnOn, nullptr);
        Play(entity, "on");
        break;
    default:
        break;
    }
    own.stateTime = 0.0f;
    own.state = state;
    return 1;
}
