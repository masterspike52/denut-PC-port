#include "game/avatar_contact_detector.h"

#include <algorithm>

#include "game/avatar_callouts.h"
#include "game/avatar_net_objects.h"
#include "game/avatars_misc_util.h"
#include "game/collision_info.h"
#include "game/multiplayer.h"
#include "game/object_grid.h"
#include "game/rope_ends.h"

using namespace avatars_misc;

namespace
{
// Which contacts count.
constexpr uint32_t kCountsAny = 0;
constexpr uint32_t kCountsHard = 1;       // hard enough ones, and being held, tied or flipped
constexpr uint32_t kCountsSameEntity = 2; // with the first one's entity
constexpr uint32_t kCountsSamePart = 3;   // with the first one's part
constexpr uint32_t kCountsSameBoth = 4;
constexpr uint32_t kCountsSameEither = 5;

constexpr float kHardImpulse = 1.0f;
constexpr uint32_t kRecordSounds = 0x10 | 0x10000; // a record that sounds however weak it is
constexpr int32_t kSoundIndex = 2;
constexpr int32_t kBoxKind = 4;
constexpr int32_t kCalloutCollected = 237;

EntityAvatarContactDetectorState& Fields(Entity* entity)
{
    return entity->contactDetector;
}
} // namespace

// 0x823FF668
const ObjectClass* EntityAvatarContactDetector_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarContactDetector_GetSize;
        table.init = EntityAvatarContactDetector_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarContactDetector_HandleMessage;
        table.createNetObject = EntityAvatarBallNetObj_New;
        table.step = EntityAvatarContactDetector_Step;
        table.stepAfterPhysics = EntityAvatarContactDetector_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x823FF650. The Xbox's own entity is 2848 bytes.
void EntityAvatarContactDetector_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarContactDetectorParams);
}

// 0x823FF708
int32_t EntityAvatarContactDetector_Init(Object* object, const ObjCreateParams* params)
{
    EntityAvatarContactDetectorState& own = Fields(AsEntity(object));
    const auto& ownParams = *static_cast<const EntityAvatarContactDetectorParams*>(params);
    own.unk00 = ownParams.unk20C;
    own.inactiveDelay = ownParams.inactiveDelay;
    own.timeSinceContact = 0.0f;
    own.isInactive = 0;
    own.hasFirstContact = 0;
    own.wasHitHard = 0;
    own.firstEntity = nullptr;
    own.firstPart = 0;
    own.driverType = ObjType_FindByName(ownParams.driverTagName);
    own.reportInterval = ownParams.reportInterval;
    own.reportDelayLeft = 0.0f;
    own.reportCount = 0;
    own.contactEntity = nullptr;
    own.stickyBallOwner = nullptr;
    own.flippedBy = nullptr;
    own.snapsToLevelShape = ownParams.snapsToLevelShape;
    own.contactKind = ownParams.contactKind;
    own.contactCue = ownParams.contactCue;
    own.cueEmitter = {nullptr, 0xFFFFFFFFu, -1};
    own.cueInterval = ownParams.cueInterval;
    own.cueImpulse = ownParams.cueImpulse;
    own.cueDelayLeft = 0.0f;
    return 1;
}

// 0x823FF7B0
void EntityAvatarContactDetector_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarContactDetectorState& own = Fields(entity);
    const float step = entity->frameTime;
    own.contactEntity = nullptr;
    const int32_t touched = EntityAvatarContactDetector_CheckContacts(entity);
    const bool placed = own.snapsToLevelShape && (entity->isPartlySubmerged || entity->isProbeInWater);

    if (own.contactCue && !AudioEmitter_IsPlaying(&own.cueEmitter))
    {
        if (own.cueDelayLeft == 0.0f)
        {
            const InlineArray& records = entity->collisionInfo.records;
            for (const auto* record = InlineArray_Begin<CollisionContactRecord>(records);
                 record < InlineArray_End<CollisionContactRecord>(records); ++record)
            {
                if (record->approachSpeed > own.cueImpulse || (record->flags & kRecordSounds))
                {
                    AudioEmitter_PlayCue(&entity->world->audioWorkspace, &own.cueEmitter, &own.contactCue, entity, kSoundIndex, nullptr,
                                         nullptr, 1.0f);
                    own.cueDelayLeft = own.cueInterval;
                }
            }
        }
        else
        {
            own.cueDelayLeft = std::max(own.cueDelayLeft - step, 0.0f);
        }
    }

    if (entity->targetBox)
    {
        TargetShape shape;
        Entity_GetBoundingCylinder(entity, &shape);
        TargetBox_SetShape(entity->targetBox, &shape, &entity->velocity);
    }

    if (!own.isInactive && own.inactiveDelay > 0.0f)
    {
        if (touched || entity->fixedCount > 0)
        {
            own.timeSinceContact = 0.0f;
        }
        else
        {
            own.timeSinceContact += step;
            if (own.timeSinceContact > own.inactiveDelay)
                own.isInactive = 1;
        }
    }

    if (own.reportInterval != 0.0f && (touched || placed) && own.reportDelayLeft <= 0.0f)
    {
        WorldMessageContactedObject message;
        WorldMessage_Init(&message, kObjMsgBanjoChallengeContactedObject);
        message.detector = entity;
        message.isForced = placed;
        message.toucher = own.contactEntity;
        message.wasHitHard = own.wasHitHard && !g_isOnline;
        WorldMessages_Post(entity->world, &message);
        own.reportDelayLeft = own.reportInterval;
        ++own.reportCount;
    }

    if (placed)
    {
        const Vec4 point = entity->position;
        const Vec4 extent = Vec4_Scaled(entity->localBoxMax, entity->modelScale * entity->scaleZ * 2.0f);
        Vec4 position;
        if (LevelShapes_FindPlaceThatFits(&entity->world->levelShapes, &point, &extent, &position, nullptr, nullptr))
        {
            float angles[3];
            Entity_GetWorldAngles(entity, angles);
            position = Vec4_AddScaled(position, kUnitY, entity->sphereRadius * entity->modelScale * entity->scaleZ);
            MoveTo(entity, position, angles);
        }
    }
    own.reportDelayLeft = std::max(own.reportDelayLeft - step, 0.0f);
    avatar_Step(entity, world);
}

// 0x823FFB08
void EntityAvatarContactDetector_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    if (entity->rigidBody)
        hkpEntity_Activate(entity->rigidBody);
    avatar_StepAfterPhysics(entity, world);
}

// 0x823FFB58
void EntityAvatarContactDetector_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarContactDetectorState& own = Fields(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarFlip:
        own.flippedBy = static_cast<const WorldMessageFlip*>(message)->flipper;
        break;
    case kObjMsgAvatarSceneInsert:
    {
        TargetShape shape;
        Entity_GetBoundingCylinder(entity, &shape);
        avatar_HandleMessage(object, message);
        TargetBox_Create(&entity->world->targets, entity, kBoxKind, 0, 1, &shape, 1, 1);
        return;
    }
    case kObjMsgAvatarSceneInsertHavok:
        if (entity->rigidBody)
            HavokEntity_SetContactCallbackDelay(entity->rigidBody, 1);
        break;
    case kObjMsgSceneAvatarRemoved:
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object == entity)
            AudioEmitter_Release(&own.cueEmitter, true, 0);
        break;
    case kObjMsgObjectGetInteractState:
        static_cast<WorldMessageInteractState*>(message)->state = own.isInactive == 0;
        return;
    case kObjMsgBanjoAvatarStickyBallAttach:
        own.stickyBallOwner = static_cast<const WorldMessageStickyBallAttach*>(message)->owner;
        break;
    case kObjMsgBanjoChallengeCollectedObject:
        Entity_RunCallouts(entity, kCalloutCollected, nullptr);
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x823FFC90
int32_t EntityAvatarContactDetector_CheckContacts(Entity* entity)
{
    EntityAvatarContactDetectorState& own = Fields(entity);
    int32_t touched = 0;
    const InlineArray& contacts = entity->collisionInfo.contacts;
    for (const auto* contact = InlineArray_Begin<CollisionContact>(contacts);
         contact < InlineArray_End<CollisionContact>(contacts); ++contact)
    {
        Entity* const other = static_cast<Entity*>(contact->otherEntity);
        if (!own.hasFirstContact && own.contactKind != kCountsHard)
        {
            own.firstEntity = other;
            own.firstPart = contact->otherPart;
            own.hasFirstContact = 1;
            own.contactEntity = other;
            continue;
        }
        if (own.driverType)
        {
            WorldMessageDrivenByActor message;
            WorldMessage_Init(&message, kObjMsgBanjoAvatarDrivenByActor);
            message.driver = nullptr;
            SendTo(other, &message);
            if (!message.driver || message.driver->tag != own.driverType)
                continue;
        }

        const bool sameEntity = own.firstEntity == other;
        const bool samePart = own.firstPart == contact->otherPart;
        bool counts = false;
        switch (own.contactKind)
        {
        case kCountsAny:
            counts = true;
            break;
        case kCountsHard:
            counts = !(contact->flags & 1) && Vec4_Length3(contact->otherVelocity) > kHardImpulse;
            if (counts)
                own.wasHitHard = 1;
            break;
        case kCountsSameEntity:
            counts = sameEntity;
            break;
        case kCountsSamePart:
            counts = samePart;
            break;
        case kCountsSameBoth:
            counts = sameEntity && samePart;
            break;
        case kCountsSameEither:
            counts = sameEntity || samePart;
            break;
        default:
            break;
        }
        if (counts)
        {
            touched = 1;
            own.contactEntity = other;
        }
    }

    if (own.contactKind == kCountsHard)
    {
        if (entity->ropeCount > 0 || entity->isHeld)
        {
            own.contactEntity = own.stickyBallOwner;
            own.wasHitHard = 0;
            touched = 1;
        }
        else if (own.flippedBy)
        {
            own.contactEntity = own.flippedBy;
            own.wasHitHard = 0;
            touched = 1;
        }
    }
    return touched;
}
