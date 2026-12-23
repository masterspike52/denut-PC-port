#include "game/props.h"

#include <algorithm>

#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/vector_constants.h"
#include "game/achievements.h"
#include "game/actuator.h"
#include "game/avatar_callouts.h"
#include "game/avatar_net_objects.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_nutty_acres.h"
#include "game/collision_info.h"
#include "game/entity_math.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/object_grid.h"
#include "game/scene_control_common.h"
#include "game/ui.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_core.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"

using namespace avatars_misc;

namespace
{
constexpr int32_t kMsgCreateTarget = 18;        // objMsgId_Avatar_CreateTarget
constexpr int32_t kMsgPropDestroyed = 139;      // objMsgId_Scene_PropDestroyed
constexpr int32_t kMsgGetAttachPointTags = 192; // objMsgId_Banjo_Avatar_GetAttachPointTags

constexpr int32_t kCalloutDestroyed = 9;
constexpr int32_t kCalloutGone = 76;
constexpr int32_t kCalloutBroken = 77;
constexpr int32_t kCalloutHurt = 156;
constexpr int32_t kCalloutLoose = 187;
constexpr int32_t kCalloutNow = 190;
constexpr int32_t kCalloutAttached = 197;
constexpr int32_t kCalloutCollected = 237;

constexpr int32_t kGridBoxKind = 4;
constexpr uint32_t kOnFloor = 0x40; // of its collision info's flags
constexpr uint8_t kKeyframedMotion = 6;
constexpr uint32_t kDamageColour = 0xFF0000FF; // dword_82104A98
constexpr uint32_t kFlagToldOfBlocks = 0x5A9;
constexpr const char* kPropLocator = "propLocator";

constexpr uint8_t kLeavesObject = 0;
constexpr uint8_t kLeavesListedObject = 1;
constexpr uint8_t kLeavesBlock = 2;

// Where the things it leaves go, against it. unk_82E1BD50
constexpr Vec4 kScatter[5] = {
    {0.0f, 0.0f, 0.0f, 0.0f},  {1.0f, 0.0f, 0.0f, 0.0f},  {-1.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f},
};

Entity_AC0Props& Props(Entity* entity)
{
    return entity->props;
}

// The level's attach point of the id, or null.
LevelPlace* FindPoint(const Entity* entity, uint32_t id)
{
    const InlineArray& points = entity->world->level->places;
    auto* const end = InlineArray_End<LevelPlace>(points);
    auto* const found = std::find_if(InlineArray_Begin<LevelPlace>(points), end,
                                     [id](const auto& point) { return point.placeId == id; });
    return found == end ? nullptr : found;
}

// Counts down to 0; whether it just got there.
bool CountDown(float& time, float step)
{
    if (time == 0.0f)
        return false;
    time = std::max(time - step, 0.0f);
    return time == 0.0f;
}

// Whether the level is played as one of the challenges that show its locator.
bool InLocatorChallenge(Entity* entity)
{
    const Entity_AC0Props& own = Props(entity);
    if (!own.modelValues[4])
        return false;
    const GameWorld* const world = entity->world;
    int32_t index = 0;
    uint8_t kind = 0;
    Common_util_824A2270(&world->assetId, &index, &kind);
    return kind == own.modelValues[4] && (world->level->gameRef & own.locatorChallengeBits);
}

// Leaves the level's loose blocks of its kind around it, and tells the player of them the first time.
void LeaveBlocks(Entity* entity, GameWorld* world)
{
    Entity_AC0Props& own = Props(entity);
    const Vec4 rotation = entity->rotation;
    WorldLevel* const level = world->level;
    InlineArray* const blocks = &level->looseBlocks->blocks;
    uint32_t count = 0;
    for (;; ++count)
    {
        auto* const end = InlineArray_End<LooseBlockEntry>(*blocks);
        auto* const entry = std::find_if(InlineArray_Begin<LooseBlockEntry>(*blocks), end,
                                         [&own](const auto& each) { return each.unk00 == own.leftObjectKinds[1]; });
        if (entry == end)
            break;
        VehicleBlock* const block = entry->block;
        InlineArray_Remove_822ED9F0(blocks, entry);
        if (!block)
            break;
        const Vec4 position = Vec4_Add(kScatter[count % 5], entity->position);
        SingleBlockSpawner spawn(world, &position, &rotation);
        spawn.block = block;
        spawn.turn = static_cast<int32_t>(block->turn);
        FnTable82100A40_util_8254CD78(&spawn);
    }
    if (count && !PlayerHasFlag(kFlagToldOfBlocks))
    {
        AssetId dialog;
        if (NamedAssets_Find("dialog_componentsincrate", &dialog))
        {
            Common_util_823F0890(level->dialogQueue, &dialog, nullptr, g_session.players[0], "", 1, nullptr, 0, nullptr, 0,
                                 0, 0, 0);
        }
        Player_SetFlag(g_session.players[0], 0, kFlagToldOfBlocks, true);
    }
    own.leftObjectKinds[1] = 0;
}
} // namespace

// 0x8236F570
const ObjectClass* Props_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        props_InitClass(&table);
        return table;
    }();
    return &objectClass;
}

// 0x8236F5B8
void props_InitClass(AvatarClass* objectClass)
{
    avatar_InitClass(objectClass);
    objectClass->getSize = props_GetSize;
    objectClass->init = props_Init;
    objectClass->destroy = ObjectClass_DoNothing;
    objectClass->handleMessage = props_HandleMessage;
    objectClass->createNetObject = props_Slot4;
    objectClass->step = props_Slot5;
    objectClass->stepAfterPhysics = props_Slot6;
}

// 0x8236F558. The Xbox's own entity is 3008 bytes.
void props_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(PropsParams);
}

// 0x8236FC30
int32_t props_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    Entity_AC0Props& own = Props(entity);
    const auto& prop = *static_cast<const PropsParams*>(params);
    own.unk74 = entity->mass;
    own.hasTargetBox = prop.hasTargetBox;
    own.targetBoxFlags = prop.targetBoxFlags;
    own.canBeSuckedUp = prop.canBeSuckedUp;
    own.isBeingSuckedUp = 0;
    own.lifetime = prop.lifetime;
    own.ownPointTag = prop.ownPointTag;
    own.attachTag = prop.attachTag;
    own.attachDistance = prop.attachDistance;
    std::copy(prop.drag, prop.drag + 3, own.drag);
    own.strength = prop.strength;
    own.health = 1.0f;
    own.takesDamage = prop.takesDamage;
    own.unk18 = prop.unk1D1;
    own.staysWhenDestroyed = 0;
    own.attachedPlaceId = 0;
    own.unk78 = prop.unk1D3;
    own.destroyedStayTime = prop.destroyedStayTime;
    own.leftObjectCount = prop.leftObjectCount;
    own.leftObjectKinds[0] = prop.leftObjectKind;
    own.leftObjectKinds[1] = prop.leftBlockGroup;
    own.reddensWhenDamaged = prop.reddensWhenDamaged;
    own.leftObjectAsset = prop.leftObjectAsset;
    own.leftObjectExtraAsset = prop.leftObjectExtraAsset;
    if (prop.allegiance)
    {
        if (entity->targetBox)
            entity->targetBox->allegiance = prop.allegiance;
        entity->targetKind = prop.allegiance;
    }

    own.damageColumn = -1;
    own.destroyingRow = -1;
    if (own.takesDamage)
    {
        const void* const* const table =
            &reinterpret_cast<const GameWorld*>(Caff_Pointer(params->worldAddress))->collisionEffects;
        own.damageColumn = Common_util_82384F08(table, prop.damageColumnName[0] ? prop.damageColumnName : "default_props");
        own.destroyingRow = Common_util_82384E78(table, prop.destroyingRowName);
        own.dropsBody[0] = 0;
        own.minDamage = prop.minDamage;
        own.startsAttached = prop.startsAttached;
        own.isAttached = 0;
        own.wantsAttached = prop.startsAttached;
        own.impulseDetaches = prop.impulseDetaches;
        own.detachImpulse = prop.detachImpulse;
        own.damageDetaches = prop.damageDetaches;
        own.detachDamage = prop.detachDamage;
        own.totalDamageDetaches = prop.totalDamageDetaches;
        own.detachTotalDamage = prop.detachTotalDamage;
        own.totalDamageDecay = prop.totalDamageDecay;
    }
    own.setsModelValues = prop.setsModelValues;
    own.modelValues[0] = prop.firstModelValueSlot;
    own.modelValues[1] = prop.firstModelValue;
    own.modelValues[2] = prop.secondModelValueSlot;
    own.modelValues[3] = prop.secondModelValue;
    own.modelValues[4] = prop.locatorChallengeKind;
    own.locatorChallengeBits = prop.locatorChallengeBits;
    own.calloutDelay = scene_control::Random() * 10.0f + 5.0f;
    if (prop.unk1C0)
        ++entity->noCarryCount;
    if (prop.unk1C1)
        entity->unk1B6[1] = 1; // 0x1B7
    return 1;
}

// 0x8236F638
MultiplayerObject* props_Slot4(MultiplayerSession* party)
{
    return PropsNetObj_New(party);
}

// 0x82237038
void props_Slot5(Entity* entity, GameWorld* world)
{
    Entity_AC0Props& own = Props(entity);
    if (CountDown(own.calloutDelay, entity->frameTime))
    {
        Common_util_82223698(entity, kCalloutNow, nullptr);
        own.calloutDelay = scene_control::Random() * 5.0f + 3.0f;
    }
    if (own.hasTargetBox && !entity->targetBox && (entity->collisionInfo.flags & kOnFloor))
        props_shared(entity, entity->world);
    if (entity->targetBox && own.hasTargetBox)
    {
        TargetShape shape;
        Common_util_82237268(entity, &shape);
        Common_util_8222BC70(entity->targetBox, &shape, &entity->velocity);
    }
    UsesStr_dialog_componentsincrate(entity);
    avatar_Slot5(entity, world);
    if (CountDown(own.lifetime, entity->frameTime))
        Common_util_82384340(entity, 0);
}

// 0x821DD660
void props_Slot6(Entity* entity, GameWorld* world)
{
    avatar_Slot6(entity, world);
    Common_util_823703C0(entity);
    Common_util_821DD6A0(entity);
}

// 0x8236FF30
void props_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    Entity_AC0Props& own = Props(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgCreateTarget:
        own.hasTargetBox = 1;
        props_shared(entity, entity->world);
        break;
    case kObjMsgAvatarMoveToPosition:
        if (own.isBeingSuckedUp)
        {
            Common_util_823A5E00(entity);
            Common_util_823A5E70(entity, own.unkF0);
            own.isBeingSuckedUp = 0;
        }
        break;
    case kObjMsgAvatarSceneInsert:
        avatar_HandleMessage(object, message);
        props_HandleMessage_helper(entity);
        return;
    case kObjMsgAvatarSceneInsertHavok:
        if (entity->rigidBody)
        {
            HavokEntity_SetFilterInfoWord(entity->rigidBody, 2);
            if (own.wakesOnInsert)
                Common_util_8295DB70(entity->rigidBody);
        }
        props_shared(entity, entity->world);
        break;
    case kObjMsgAvatarSuckUpQuery:
    {
        if (!own.canBeSuckedUp)
            break;
        auto& query = *static_cast<WorldMessageSuckUpQuery*>(message);
        if (query.takesIt && !own.isBeingSuckedUp)
        {
            if (entity->targetBox)
            {
                Common_util_823A0A78(&entity->world->targets, entity->targetBox);
                entity->targetBox = nullptr;
            }
            own.unkF0 = entity->queryMask;
            Common_util_823A5D18(entity);
            Common_util_823A5D68(entity, true);
            own.isBeingSuckedUp = 1;
            own.unk0C = 2;
        }
        const Vec4 toward = Vec4_Sub(query.suckPosition, entity->position);
        const float distance = Vec4_Length3(toward);
        const float strength = query.strength == 0.0f ? 250.0f : query.strength;
        float impulse = strength;
        if (!query.ignoresDistance)
            impulse = distance < 3.0f ? strength * 0.11111111f : strength / (distance * distance);
        impulse *= entity->frameTime * kXboxFrameRate; // it's asked every frame
        const Vec4 push = Vec4_Scaled(Vec3_Normalize(toward), impulse);
        hkpRigidBody_applyLinearImpulse(entity->rigidBody, &push);
        query.isAccepted = 1;
        break;
    }
    case kObjMsgSceneBegin:
        if (own.setsModelValues)
        {
            Common_util_822B0CC0(entity, own.modelValues[0], own.modelValues[1], false);
            if (own.modelValues[2] || own.modelValues[3])
                Common_util_822B0CC0(entity, own.modelValues[2], own.modelValues[3], false);
        }
        break;
    case kObjMsgObjectGetInteractState:
    {
        uint32_t state = 0;
        if (own.takesDamage && own.startsAttached && !own.isAttached)
            state = 1;
        else if (own.health == 0.0f && own.strength != 0.0f)
            state = 2;
        static_cast<WorldMessageInteractState*>(message)->state = state;
        return;
    }
    case kObjMsgObjectGetIsContactingFloor:
        static_cast<WorldMessageContactingFloor*>(message)->isOnFloor = entity->collisionInfo.flags & kOnFloor;
        break;
    case kObjMsgObjectGetHealth:
        static_cast<WorldMessageHealth*>(message)->health = own.health;
        return;
    case kVehicleMsgAttachToAttachPoint:
        props_HandleMessage_helper_8236F8D8(
            entity, static_cast<uint32_t>(static_cast<const VehicleMessageInt*>(message)->unk04));
        break;
    case kMsgGetAttachPointTags:
        if (!own.isAttached)
        {
            auto& tags = *static_cast<WorldMessageAttachPointTags*>(message);
            tags.attachTag = own.attachTag;
            tags.attachDistance = static_cast<int32_t>(own.attachDistance);
        }
        break;
    case kMsgFullyInitialised:
        if (InLocatorChallenge(entity))
            Common_util_823A8DB8(entity->world, Model(entity), kPropLocator, 0.0f);
        break;
    case kMsgNotifyFinish:
        if (InLocatorChallenge(entity))
            Common_util_823A8E90(entity->world, Model(entity), kPropLocator);
        break;
    case kObjMsgBanjoChallengeCollectedObject:
        Common_util_82223698(entity, kCalloutCollected, nullptr);
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x8236F6B0
void props_HandleMessage_helper(Entity* entity)
{
    void* const body = entity->rigidBody;
    if (!body)
        return;
    Entity_AC0Props& own = Props(entity);
    const Vec4 position = HavokEntity_CenterOfMass(body);
    const Vec4 rotation = entity->rotation;
    if (own.ownPointTag)
    {
        WorldLevel* const level = entity->world->level;
        auto* const point = static_cast<LevelPlace*>(InlineArray_Push(&level->places));
        point->position = position;
        point->rotation = rotation;
        point->tag = own.ownPointTag;
        point->placeId = static_cast<uint32_t>(level->nextPlaceId++);
        point->kind = 1;
        point->isUsed = 1;
        point->avatar = nullptr;
        own.usedPlaceId = point->placeId;
        hkpWorldObject_AddProperty(body, 0, own.attachTag);
    }
    if (own.startsAttached)
    {
        own.wantsAttached = 1;
        own.attachedPosition = position;
        own.attachedRotation = rotation;
        if (own.holdsTargetBox && own.hasTargetBox && entity->targetBox)
            --entity->targetBox->removedCount;
    }
}

// 0x8236F8D8
void props_HandleMessage_helper_8236F8D8(Entity* entity, uint32_t point)
{
    Entity_AC0Props& own = Props(entity);
    if (own.isAttached)
        return;
    own.attachedPlaceId = point;
    own.usedPlaceId = point;
    if (point)
    {
        own.wantsAttached = 1;
        if (own.holdsTargetBox && own.hasTargetBox && entity->targetBox)
            --entity->targetBox->removedCount;
    }
    if (LevelPlace* const found = FindPoint(entity, point))
    {
        found->isUsed = 1;
        if (Entity* const holder = found->avatar)
            Common_util_823A8E90(holder->world, Model(holder), kPropLocator);
        Common_util_82223698(found->avatar ? found->avatar : entity, kCalloutAttached, nullptr);
    }
    Common_util_82223698(entity, kCalloutAttached, nullptr);
}

// 0x8236FEB8
void props_shared(Entity* entity, GameWorld* world)
{
    const Entity_AC0Props& own = Props(entity);
    if (!own.hasTargetBox || entity->targetBox)
        return;
    TargetShape shape;
    Common_util_821E37E8(entity, &shape);
    Common_util_823A0968(&world->targets, entity, kGridBoxKind, 0, own.targetBoxFlags, &shape, 1, 1);
}

// 0x823703C0. Past the speed that counts the Xbox takes that speed over the body's own rather than the speed itself.
void Common_util_823703C0(Entity* entity)
{
    const Entity_AC0Props& own = Props(entity);
    void* const body = entity->rigidBody;
    Vec4 force;
    if (own.drag[2] > 0.0f && Common_util_helper_82370550(entity))
    {
        if (!body)
            return;
        force = Vec4_Scaled(HavokRigidBody_LinearVelocity(body), -(entity->mass * own.drag[2]));
    }
    else
    {
        if (own.drag[0] <= 0.0f || !body)
            return;
        Vec4 velocity = HavokRigidBody_LinearVelocity(body);
        const float speed = Vec4_Length3(velocity);
        if (own.drag[1] > 0.0f && speed > own.drag[1])
            velocity = Vec4_Scaled(Vec3_Normalize(velocity), own.drag[1] / speed);
        force = Vec4_Scaled(velocity, -(entity->mass * own.drag[0]));
    }
    // The Xbox takes a frame for a hundredth of a second at least.
    Common_util_82256130(body, entity->frameTime, &force);
}

// 0x82370550
int32_t Common_util_helper_82370550(Entity* entity)
{
    if (entity->isPartlySubmerged || entity->isProbeInWater)
        return 1;
    LevelWater* const water = entity->world->water;
    const float size = Size(entity);
    float height;
    if (!water || !Common_util_8221D328(water, &entity->position.x, &height, nullptr, 0))
        return 0;
    return height > size * 0.4f + (entity->position.y - size);
}

// 0x821DD6A0
void Common_util_821DD6A0(Entity* entity)
{
    Entity_AC0Props& own = Props(entity);
    if (!own.takesDamage)
        return;
    if (own.dropsBody[0])
    {
        if (void* const body = entity->rigidBody)
        {
            Common_util_8229EDF8(entity);
            HavokEntity_ClearProperties(body);
            hkReferencedObject_removeReference(body);
            entity->rigidBody = nullptr;
        }
        own.dropsBody[0] = 0;
        return;
    }
    if (!own.startsAttached)
        return;
    const bool wasAttached = own.isAttached != 0;
    if (!Common_util_helper(entity) || wasAttached || !own.attachedPlaceId)
        return;
    if (const LevelPlace* const point = FindPoint(entity, own.attachedPlaceId))
    {
        own.attachedPosition = point->position;
        own.attachedRotation = point->rotation;
        void* const body = entity->rigidBody;
        const Vec4 position = Vec4_Sub(own.attachedPosition,
                                       Quat_Rotate(own.attachedRotation, HavokRigidBody_CenterOfMassLocal(body)));
        Common_util_8296B108(body, &position, &own.attachedRotation);
    }
}

// 0x821BD428
bool Common_util_helper(Entity* entity)
{
    Entity_AC0Props& own = Props(entity);
    const void* const body = entity->rigidBody;
    if (!body || own.isAttached == own.wantsAttached)
        return false;
    const bool keyframed = HavokEntity_MotionType(body) == kKeyframedMotion;
    if (own.isAttached && !own.wantsAttached && keyframed)
    {
        --entity->keyframedCount;
        avatar_UpdateKeyframedMotion(entity);
        own.isAttached = 0;
        return true;
    }
    if (!own.isAttached && own.wantsAttached && !keyframed)
    {
        ++entity->keyframedCount;
        avatar_UpdateKeyframedMotion(entity);
        own.isAttached = 1;
        return true;
    }
    return false;
}

// 0x822430F8
float EntityPropsCPUChip_util(Entity* entity, int32_t column, float threshold, float* hardest)
{
    constexpr uint32_t kHandledFlag = 4;
    if (hardest)
        *hardest = 0.0f;
    const void* const* const table = &entity->world->collisionEffects;
    Vehicle_util_822A0878(entity);

    const CollisionInfo& info = entity->collisionInfo;
    const auto* const records = InlineArray_Begin<CollisionContactRecord>(info.records);
    const void* previous = nullptr;
    const CollisionContact* worst = nullptr;
    float most = 0.0f;
    float total = 0.0f;
    for (const CollisionContactRecord* record = records; record < InlineArray_End<CollisionContactRecord>(info.records);
         ++record)
    {
        if (record->flags & kHandledFlag)
            continue;
        const CollisionContact* const contact = InlineArray_Begin<CollisionContact>(info.contacts) + (record - records);
        const float damage = Vehicle_util_82385140(table, contact->damageRow, column, contact->impulse, contact->damageScale);
        if (hardest)
            *hardest = std::max(*hardest, contact->approachSpeed);
        if (contact->otherEntity == previous)
        {
            if (damage <= most)
                continue;
        }
        else if (worst && most > threshold)
        {
            total += most;
        }
        previous = contact->otherEntity;
        worst = contact;
        most = damage;
    }
    return worst && most > threshold ? total + most : total;
}

// 0x82242C20
void UsesStr_dialog_componentsincrate(Entity* entity)
{
    constexpr float kNoHealth = 0.001f; // flt_820FEFEC
    Entity_AC0Props& own = Props(entity);
    if (!own.takesDamage)
    {
        own.lastDamage = 0.0f;
        return;
    }
    if (own.health >= 0.0f)
    {
        bool destroyed = false;
        if (own.reddensWhenDamaged)
        {
            float colour[4];
            Color_UnpackArgb(kDamageColour, colour);
            const Vec4 tint{colour[0], colour[1], colour[2], colour[3]};
            avatar_SetTintColor(entity, &tint, 1.0f - own.health, 1);
            ModelInstance_SetGlow(Model(entity), Clamp01(1.0f - own.health), 0.0f, 1, 0);
        }
        if (own.damageColumn > -1)
        {
            float hardest = 0.0f;
            own.lastDamage = EntityPropsCPUChip_util(entity, own.damageColumn, own.minDamage, &hardest);
            if (own.lastDamage > own.minDamage)
            {
                Common_util_82223698(entity, kCalloutHurt, nullptr);
                if (own.strength > 0.0f && own.health > 0.0f)
                {
                    own.health -= own.lastDamage / own.strength;
                    if (own.health <= kNoHealth)
                    {
                        own.health = 0.0f;
                        destroyed = true;
                    }
                }
            }
            if (own.isAttached)
            {
                bool loose = (own.impulseDetaches && hardest > own.detachImpulse) || (own.damageDetaches && own.lastDamage > own.detachDamage);
                if (!loose && own.totalDamageDetaches)
                {
                    own.totalDamage = (1.0f - own.totalDamageDecay) * (own.totalDamage + own.lastDamage);
                    loose = own.totalDamage > own.detachTotalDamage;
                }
                if (loose)
                {
                    UsesStr_dialog_componentsincrate_helper(entity, 0);
                    Common_util_82223698(entity, kCalloutLoose, nullptr);
                }
            }
        }
        if (own.destroyingRow > -1)
        {
            auto* const end = InlineArray_End<CollisionContact>(entity->collisionInfo.contacts);
            const auto* const contact =
                std::find_if(InlineArray_Begin<CollisionContact>(entity->collisionInfo.contacts), end,
                             [&own](const CollisionContact& each) { return each.damageRow == own.destroyingRow; });
            if (contact < end)
            {
                own.health = 0.0f;
                destroyed = true;
                Common_util_823A5580(entity, kCalloutHurt, &contact->point);
            }
        }
        if (destroyed)
        {
            if (own.leftObjectCount)
                Common_util_82223698(entity, kCalloutDestroyed, nullptr);
            own.dropsBody[0] = 1;
            Common_util_82223698(entity, kCalloutBroken, nullptr);
        }
    }

    if (own.health != 0.0f || own.destroyedStayTime < 0.0f || own.staysWhenDestroyed)
        return;
    GameWorld* const world = entity->world;
    own.destroyedStayTime -= scene_control::WorldStep(world);
    if (own.destroyedStayTime >= 0.0f)
        return;
    Common_util_82223698(entity, kCalloutGone, nullptr);
    WorldMessagePropDestroyed message;
    WorldMessage_Init(&message, kMsgPropDestroyed);
    message.prop = entity;
    message.world = world;
    message.unk0C = own.unk78;
    Common_util_8220B828(world, &message);
    WorldMessages_Post(world, &message);
    Common_util_82384340(entity, 0);
    for (int32_t i = 0; i < own.leftObjectCount; ++i)
        UsesStr_dialog_componentsincrate_helper_8236F9D8(entity);
    if (own.leftObjectKinds[1])
        LeaveBlocks(entity, world);
}

// 0x8236F7D8
void UsesStr_dialog_componentsincrate_helper(Entity* entity, int32_t attached)
{
    Entity_AC0Props& own = Props(entity);
    own.wantsAttached = attached;
    if (!attached)
    {
        if (own.usedPlaceId)
        {
            if (LevelPlace* const point = FindPoint(entity, own.usedPlaceId))
            {
                point->isUsed = 0;
                if (Entity* const holder = point->avatar)
                {
                    Common_util_823A8DB8(holder->world, Model(holder), kPropLocator, 0.0f);
                    Common_util_82223698(point->avatar, kCalloutLoose, nullptr);
                }
            }
            own.usedPlaceId = 0;
        }
        own.totalDamage = 0.0f;
        own.attachedPlaceId = 0;
    }
    if (own.holdsTargetBox && own.hasTargetBox && entity->targetBox)
    {
        if (attached)
            --entity->targetBox->removedCount;
        else
            Common_util_823A0B18(entity->targetBox);
    }
}

// 0x8236F9D8
void UsesStr_dialog_componentsincrate_helper_8236F9D8(Entity* entity)
{
    Entity_AC0Props& own = Props(entity);
    if (!own.leftObjectAsset)
        return;
    Vec4 middle = entity->capsuleBase;
    middle.y += entity->capsuleHeight * 0.5f;
    float angles[3];
    Common_util_82217FD0(entity, angles);
    const Vec4 position = Vec4_AddScaled(Vec4_Through(middle, entity->transform),
                                         kScatter[static_cast<uint32_t>(own.madeObjectCount) % 5], Size(entity));
    ++own.madeObjectCount;

    switch (own.leftObjectKinds[0])
    {
    case kLeavesObject:
        Common_util_82384028(entity->world, &own.leftObjectAsset, &position, angles, 1.0f, entity->gameRef, 0, 0);
        break;
    case kLeavesListedObject:
        World_SpawnObjectFromAsset(entity->world, &position, angles, 1.0f, &own.leftObjectAsset, nullptr,
                                   own.leftObjectExtraAsset ? &own.leftObjectExtraAsset : nullptr, 0, 0, entity->gameRef, 0, 0);
        break;
    case kLeavesBlock:
    {
        VehicleBlock* const block = VehicleBlock_CreateFromAsset(&own.leftObjectAsset, nullptr, entity->world, 0, 0);
        if (!block)
            break;
        const Vec4 rotation = entity->rotation;
        SingleBlockSpawner spawn(entity->world, &position, &rotation);
        spawn.block = block;
        spawn.turn = 0;
        spawn.staysAfterGame = !entity->leavingGameRef && entity->gameRef;
        spawn.gameRef = static_cast<int32_t>(entity->gameRef);
        spawn.typeBits = static_cast<int32_t>(entity->typeBits);
        FnTable82100A40_util_8254CD78(&spawn);
        break;
    }
    default:
        break;
    }
}
