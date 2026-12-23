#include <cmath>
#include <cstdint>

#include "core/asset_id.h"
#include "core/block_pool.h"
#include "core/inline_array.h"
#include "game/avatar_callouts.h"
#include "game/avatar_messages.h"
#include "game/avatars_banjoland.h"
#include "game/avatars_banjoland_util.h"
#include "game/effect_manager.h"
#include "game/entity_math.h"
#include "game/entity_phantom.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/script_conditions.h"
#include "game/vehicle_spawn.h"

using namespace banjoland;

namespace
{
constexpr int32_t kMsgBanjoMansionPieceNotify = 270; // objMsgId_Banjo_MansionPiece_Notify

constexpr int32_t kLastPiece = 4; // joined by two others where the rest are by one
constexpr float kNear = 50.0f;
constexpr int32_t kCalloutAccept = 1; // avatarCalloutId_Accept

// The pieces each one's two joins go to.
constexpr int32_t kJoins[4][2] = {{2, 3}, {1, 4}, {1, 4}, {3, 2}};
// And the locators in its own model they're at.
constexpr const char* kOwnLocators[4][2] = {{"MANSIONCONNECT12", "MANSIONCONNECT13"},
                                            {"MANSIONCONNECT12", "MANSIONCONNECT24"},
                                            {"MANSIONCONNECT13", "MANSIONCONNECT34"},
                                            {"MANSIONCONNECT34", "MANSIONCONNECT24"}};
// The locator in the other's model, by the piece and the one it joins.
constexpr const char* kLocators[4] = {"MANSIONCONNECT12", "MANSIONCONNECT13", "MANSIONCONNECT24",
                                      "MANSIONCONNECT34"};
constexpr int32_t kOtherLocators[4][4] = {{0, 0, 1, 0}, {0, 0, 0, 2}, {0, 1, 0, 3}, {0, 2, 3, 0}};

Entity_AC0BanjolandMansionPiece& Piece(Entity* entity)
{
    return entity->banjolandMansionPiece;
}

Vec4 ThroughMatrix(const Vec4& point, const Matrix44& matrix)
{
    return Add(Vec3_TransformNormal(point, matrix), matrix.r[3]);
}

WorldMessageMansionPieceNotify NotifyFrom(Entity* entity)
{
    WorldMessageMansionPieceNotify message{};
    WorldMessage_Init(&message, kMsgBanjoMansionPieceNotify);
    message.sender = entity;
    message.senderPiece = Piece(entity).piece;
    return message;
}

// The rotation that faces along the direction.
Vec4 RotationAlong(const Vec4& direction)
{
    float angles[3] = {0.0f, 0.0f, 0.0f};
    Vector3_ToPitchYaw(&angles[0], &angles[1], direction);
    return Quat_Normalize(Quat_FromEuler(angles));
}

// Puts it where it goes for good.
void PutInPlace(Entity* entity, const Vec4& target)
{
    Entity_AC0BanjolandMansionPiece& own = Piece(entity);
    entity->translation = Common_util_82217A50(entity) ? ThroughMatrix(target, entity->attachment->inverseParentFrame) : target;
    entity->wantedPosition = entity->translation;
    entity->hasTransform = 0;
    Common_util_82217AC8(entity);
    entity->hasTransform = 0;
    entity->rotation = Quat_Normalize(own.placeFrame.rotation);
    entity->wantedRotation = entity->rotation;
    Common_util_82217AC8(entity);
    entity->mass = 0.0f;
    avatar_util_8229ED40(entity);
    own.isInPlace = 1;
    ++entity->keyframedCount;
    own.placingTime = -1.0f;
    Common_util_82223698(entity, kCalloutAccept, nullptr);
}

// Makes the box where it goes, on the entity its place is given on.
void MakeBox(Entity* entity)
{
    Entity_AC0BanjolandMansionPiece& own = Piece(entity);
    Vec4 min;
    Vec4 max;
    Common_util_822052E8(entity, &min, &max);
    const Vec4 size = Subtract(max, min);
    float angles[3];
    QuaternionToAngles(own.placeFrame.rotation, angles);
    const Vec4 offset = Vector3_RotateByEuler(angles, Scaled(entity->capsuleBase, entity->modelScale * entity->scaleZ));
    Vec4 middle = own.placeFrame.position;
    middle.y += size.y * 0.5f;
    middle = Add(middle, offset);
    const Vec4 relative = Subtract(middle, own.placeFrame.entity->position);
    Common_util_823A7450(&own.placePhantom, own.placeFrame.entity, size.x, size.y, size.z, &relative, angles, 1, 2);
    Common_util_823A7500(&own.placePhantom);
    own.placeAngles[0] = angles[0];
    own.placeAngles[1] = angles[1];
    own.placeAngles[2] = angles[2];
    own.placeMiddle = middle;
    Common_util_821F4F80(&own.placePhantom, nullptr, nullptr);
}

// Another piece tells of itself: takes it as the one of a join that goes with it, or keeps it.
void TakePiece(Entity* entity, WorldMessageMansionPieceNotify* message)
{
    Entity_AC0BanjolandMansionPiece& own = Piece(entity);
    message->isInPlace = own.isInPlace;
    own.hasQueuedDialog |= message->hasQueuedDialog;
    for (BanjolandMansionJoin& join : own.joins)
    {
        if (join.otherFrame.entity == message->sender || join.isJoined || join.otherPiece != message->senderPiece)
            continue;
        join.otherFrame.entity = message->sender;
        EntityAvatarBanjolandMansionPiece_GetClass_callback_helper_823F5DD0(entity, &join);
        ++message->joinedCount;
        return;
    }
    if (message->senderPiece != own.piece)
        own.blockingPiece = message->sender;
}
} // namespace

// 0x823F4B18
void EntityAvatarBanjolandMansionPiece_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarBanjolandMansionPieceParams);
}

// 0x823F4B30
const ObjectClass* EntityAvatarBanjolandMansionPiece_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarBanjolandMansionPiece_GetSize;
        table.init = EntityAvatarBanjolandMansionPiece_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarBanjolandMansionPiece_HandleMessage;
        table.step = avatar_Slot5;
        table.stepAfterPhysics = EntityAvatarBanjolandMansionPiece_Slot6;
        return table;
    }();
    return &objectClass;
}

// 0x823F4BC0
int32_t EntityAvatarBanjolandMansionPiece_Init(Object* object, const ObjCreateParams* createParams)
{
    Entity* const entity = AsEntity(object);
    const auto* const params = static_cast<const EntityAvatarBanjolandMansionPieceParams*>(createParams);
    Entity_AC0BanjolandMansionPiece& own = Piece(entity);
    own.piece = params->piece;
    own.blockedDialog = params->blockedDialog;
    for (int32_t i = 0; i < 2; ++i)
    {
        own.joins[i].otherPiece = kJoins[own.piece - 1][i];
        own.joins[i].ownFrame.entity = entity;
    }
    own.placeFrame.position = Vec4{params->placePosition[0], params->placePosition[1], params->placePosition[2], 0.0f};
    own.placeFrame.rotation = Quat_Normalize(Quat_FromEuler(params->placeAngles));
    ++entity->noCarryCount;
    return 1;
}

// 0x823F50F0. Tells the others of itself until the pieces it joins have taken it.
void EntityAvatarBanjolandMansionPiece_Slot6(Entity* entity, GameWorld* world)
{
    Entity_AC0BanjolandMansionPiece& own = Piece(entity);
    if (own.joinedCount != (own.piece == kLastPiece ? 2 : 1))
    {
        WorldMessageMansionPieceNotify message = NotifyFrom(entity);
        Common_util_8220B828(world, &message);
        own.joinedCount += message.joinedCount;
        avatar_Slot6(entity, world);
        return;
    }

    const Vec4 rotation = entity->rotation;
    const Vec4 middle = ThroughMatrix(
        AddScaled(entity->localBoxMin, Subtract(entity->localBoxMax, entity->localBoxMin), 0.5f), entity->transform);
    Vec4 target;
    EntityAvatarBanjolandMansionPiece_GetClass_callback_helper_823F5C78(&own.placeFrame, &target);
    const Vec4 delta = Subtract(target, middle);
    const float distance = std::sqrt(Dot3(delta, delta));
    if (own.isInPlace && entity->keyframedCount)
    {
        const Vec4 position = own.placeFrame.position;
        Common_util_829DBDC0(&position, &own.placeFrame.rotation, 1.0f / entity->frameTime, entity->rigidBody);
    }
    else if (own.isNearPlace)
    {
        if (own.placingTime >= 0.0f)
            PutInPlace(entity, target);
    }
    else if (distance < kNear)
    {
        if (EntityAvatarBanjolandMansionPiece_GetClass_callback_helper_823F5B08(entity))
        {
            own.isNearPlace = 1;
            own.placingTime = 0.0f;
            own.nearMiddle = middle;
            own.nearRotation = rotation;
            Common_util_8229EDF8(entity);
            Common_util_822B0CC0(entity, 1, 0, false);
        }
        else if (!own.hasQueuedDialog && EntityAvatarBanjolandMansionPiece_TryStartDialog(entity))
        {
            WorldMessageMansionPieceNotify message = NotifyFrom(entity);
            message.hasQueuedDialog = 1;
            Common_util_8220B828(entity->world, &message);
            own.hasQueuedDialog = 1;
        }
    }
    avatar_Slot6(entity, world);
}

// 0x823F5490
void EntityAvatarBanjolandMansionPiece_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    Entity_AC0BanjolandMansionPiece& own = Piece(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneAvatarInserted:
        avatar_HandleMessage(object, message);
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object == entity)
        {
            Common_util_822B0CC0(entity, 1, 1, false);
            EntityAvatarBanjolandMansionPiece_GetClass_callback_helper_823F6330(entity);
            own.placeFrame.entity = static_cast<Entity*>(entity->world->background);
            MakeBox(entity);
        }
        return;
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        Common_util_823A7620(&own.placePhantom, removed);
        if (removed == entity)
            Common_util_823A75A0(&own.placePhantom);
        break;
    }
    case kObjMsgObjectGetInteractState:
        static_cast<WorldMessageInteractState*>(message)->state = own.isInPlace == 0;
        return;
    case kMsgBanjoMansionPieceNotify:
        TakePiece(entity, static_cast<WorldMessageMansionPieceNotify*>(message));
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x823F5A48
int32_t EntityAvatarBanjolandMansionPiece_TryStartDialog(Entity* entity)
{
    const AssetId none = 0;
    const AssetId* const dialog = &Piece(entity).blockedDialog;
    if (Movie_SameAsset(dialog, &none))
        return 1;
    if (RingQueue_Count(entity->world->level->dialogQueue))
        return 0;
    QueueDialog(entity, dialog);
    return 1;
}

// 0x823F5B08
bool EntityAvatarBanjolandMansionPiece_GetClass_callback_helper_823F5B08(Entity* entity)
{
    Entity_AC0BanjolandMansionPiece& own = Piece(entity);
    Common_util_821F4F80(&own.placePhantom, nullptr, nullptr);
    Entity* const* const end = InlineArray_End<Entity*>(own.placePhantom.entities);
    for (Entity* const* entry = InlineArray_Begin<Entity*>(own.placePhantom.entities); entry < end; ++entry)
    {
        Entity* const other = *entry;
        const bool joins = other == own.joins[0].otherFrame.entity || other == own.joins[1].otherFrame.entity;
        if (joins || (other && other == own.blockingPiece))
        {
            WorldMessageMansionPieceNotify message = NotifyFrom(entity);
            Entity_Class(other)->handleMessage(reinterpret_cast<Object*>(other), &message);
            // The piece that goes with neither join settles it by itself.
            if (!joins)
                return message.isInPlace != 0;
            if (!message.isInPlace)
                return false;
        }
        else if (other != entity)
        {
            return false;
        }
    }
    return true;
}

// 0x823F5C78
void EntityAvatarBanjolandMansionPiece_GetClass_callback_helper_823F5C78(const BanjolandMansionFrame* frame, Vec4* out)
{
    *out = Add(Quat_Rotate(frame->entity->rotation, frame->position), frame->entity->position);
}

// 0x823F5DD0
void EntityAvatarBanjolandMansionPiece_GetClass_callback_helper_823F5DD0(Entity* entity, BanjolandMansionJoin* join)
{
    const char* const name = kLocators[kOtherLocators[Piece(entity).piece - 1][join->otherPiece - 1]];
    const Effect* const locator = LocatorList_FindByName(&Model(join->otherFrame.entity)->effects, name);
    join->otherFrame.position = locator->position;
    join->otherFrame.direction = locator->axis;
    join->otherFrame.rotation = RotationAlong(join->otherFrame.direction);
    join->isJoined = 1;
}

// 0x823F6330. Both passes set the first join's rotation, from its own direction; the second's stays unset.
void EntityAvatarBanjolandMansionPiece_GetClass_callback_helper_823F6330(Entity* entity)
{
    Entity_AC0BanjolandMansionPiece& own = Piece(entity);
    for (int32_t i = 0; i < 2; ++i)
    {
        const Effect* const locator =
            LocatorList_FindByName(&Model(entity)->effects, kOwnLocators[own.piece - 1][i]);
        own.joins[i].ownFrame.position = locator->position;
        own.joins[i].ownFrame.direction = locator->axis;
        own.joins[0].ownFrame.rotation = RotationAlong(own.joins[0].ownFrame.direction);
    }
}
