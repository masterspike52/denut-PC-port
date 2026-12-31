#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/inline_array.h"
#include "game/anim_events.h"
#include "game/anim_player.h"
#include "game/avatar_effects.h"
#include "game/avatars_banjoland.h"
#include "game/avatars_banjoland_util.h"
#include "game/camera_modes.h"
#include "game/collision_info.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/entity_strategy.h"
#include "game/object_grid.h"
#include "game/props.h"
#include "game/script_conditions.h"

using namespace banjoland;

namespace
{
constexpr int16_t kEyeBone = 4;
constexpr float kWatchRadius = 50.0f;
constexpr float kWatchAngle = 1.5f;
constexpr float kMaxTurn = 0.8f;
constexpr float kPi = 3.1415927f;

// What the eyes in the world share, 48 bytes on the Xbox (0x82E100C0).
struct ClankerEyes
{
    bool blinks;       // 0x00, set for the step both blink
    bool hasTarget;    // 0x01, set while target is something to watch
    bool hasFirstEye;  // 0x02, set once the first eye has put its place in middle
    bool hasSecondEye; // 0x03, and once the other has too
    Vec4 middle;       // 0x10, the middle between them
    Vec4 target;       // 0x20, what they watch
};
ClankerEyes s_clankerEyes; // 0x82E100C0

// Turns the eye's bone by the angle at context.
class EyeHook final : public AnimBoneHook
{
public:
    // The same code as the collectables' hook.
    void PlaceBone(const RenderGraph*, uint32_t, void* context, const Matrix44* parent, const Matrix44* local,
             Matrix44* out) const override
    {
        Matrix44 turn;
        Matrix44_SetRotationY(&turn, *static_cast<const float*>(context));
        *out = Matrix44_Multiply(Matrix44_Multiply(turn, *local), *parent);
    }
};
const EyeHook kEyeHook{};

// What World_FindNearestEntityAlongYaw hands its grid callback, 56 bytes on the Xbox.
struct WatchQuery
{
    Vec4 point;
    Entity* watcher;     // 0x10, the entity the query is for
    int32_t objectType;  // 0x14, the type to match, or 0 for any
    float yaw;           // 0x18, the yaw to look along
    float maxYawOffset;  // 0x1C, and how far off it something may be
    float radiusSquared; // 0x20, the squared radius
    uint32_t flags;      // 0x24, the Entity_PassesQueryFlags flags; 0x4000 adds a check
    int32_t (*filter)(Entity* unk, Entity* entity); // 0x28, an extra filter, or null
    Entity* nearest;              // 0x2C, the nearest match so far
    float nearestDistanceSquared; // 0x30, its squared distance
    float nearestYaw;             // 0x34, and its yaw
};

EntityAvatarBanjolandClankerEyeState& Eye(Entity* entity)
{
    return entity->banjolandClankerEye;
}

void KeepQuiet(EntityAvatarBanjolandClankerEyeState& own)
{
    own.quietTimeLeft = (own.maxQuietTime - own.minQuietTime) * Random() + own.minQuietTime;
}

// Queues the dialog unless it still keeps quiet or has one going.
void QueueWhenQuiet(Entity* entity, const AssetId* dialog)
{
    EntityAvatarBanjolandClankerEyeState& own = Eye(entity);
    if (own.quietTimeLeft > 0.0f || !*dialog || own.lastDialogId != -1)
        return;
    own.lastDialogId = QueueDialog(entity, dialog);
    KeepQuiet(own);
    own.timeSinceDialog = 0.0f;
    own.lastDialog = dialog;
}

// The most damage any of its contacts does, leaving out the world's own avatar and the type it watches.
float WorstDamage(Entity* entity)
{
    const EntityAvatarBanjolandClankerEyeState& own = Eye(entity);
    const GameWorld* const world = entity->world;
    const InlineArray& contacts = entity->collisionInfo.contacts;
    float worst = 0.0f;
    if (!contacts.count)
        return worst;
    const auto* const end = InlineArray_End<CollisionContact>(contacts);
    for (const auto* contact = InlineArray_Begin<CollisionContact>(contacts); contact < end; ++contact)
    {
        const auto* const other = static_cast<const Entity*>(contact->otherEntity);
        if ((other && other->tag == own.watchedType) || other == world->background)
            continue;
        const float damage = contact->damageRow == -2 ? 0.0f
                                                  : CollisionDamageTable_GetDamage(&world->collisionEffects, contact->damageRow, own.damageColumn,
                                                                          contact->impulse, contact->damageScale);
        worst = std::max(worst, damage);
    }
    return worst;
}
} // namespace

// 0x8243EDE8
void EntityPropsBanjolandClankerEye_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityPropsBanjolandClankerEyeParams);
}

// 0x8243EE00
const ObjectClass* EntityPropsBanjolandClankerEye_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityPropsBanjolandClankerEye_GetSize;
        table.init = EntityPropsBanjolandClankerEye_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityPropsBanjolandClankerEye_HandleMessage;
        table.step = EntityPropsBanjolandClankerEye_Step;
        table.stepAfterPhysics = propsSubclass_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x8243EE90
int32_t EntityPropsBanjolandClankerEye_Init(Object* object, const ObjCreateParams* createParams)
{
    if (!props_Init(object, createParams))
        return 0;
    Entity* const entity = AsEntity(object);
    const auto* const params = static_cast<const EntityPropsBanjolandClankerEyeParams*>(createParams);
    EntityAvatarBanjolandClankerEyeState& own = Eye(entity);
    own.hitDialog = params->hitDialog;
    own.defeatedDialog = params->defeatedDialog;
    own.targetGoneDialog = params->targetGoneDialog;
    own.targetSeenDialog = params->targetSeenDialog;
    own.watchedType = ObjType_FindByName(params->watchedTypeName);
    own.minQuietTime = params->minQuietTime;
    own.maxQuietTime = params->maxQuietTime;
    own.minHitDamage = params->minHitDamage;
    if (!entity->animPlayer)
        entity->animPlayer = AnimPlayer_Create(Model(entity));
    AnimPlayer_HookBone(entity->animPlayer, static_cast<uint16_t>(Entity_GetSkeletonBoneIndex(entity, kEyeBone)), &kEyeHook,
                         &own.turnAngle);
    own.lastDialogId = -1;
    own.hasSaidDefeated = 0;
    return 1;
}

// 0x8243EF60
void EntityPropsBanjolandClankerEye_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarBanjolandClankerEyeState& own = Eye(entity);
    const float step = Entity_GetUnpausedFrameTime(entity);
    own.blinkDelay = std::max(own.blinkDelay - step, 0.0f);
    if (!s_clankerEyes.hasFirstEye || !s_clankerEyes.hasSecondEye)
        EntityPropsBanjolandClankerEye_PairWithOtherEye(entity);
    if (own.isFirstEye)
    {
        if (own.blinkDelay == 0.0f)
        {
            // The game scales the random part by 0.
            s_clankerEyes.blinks = true;
            own.blinkDelay = Random() * 0.0f + 5.0f;
        }
        else
        {
            s_clankerEyes.blinks = false;
        }
    }

    if (WorstDamage(entity) > own.minHitDamage)
        EntityPropsBanjolandClankerEye_QueueDialog(entity, &own.hitDialog, 1);
    own.timeSinceDialog += step;
    own.quietTimeLeft = std::max(own.quietTimeLeft - step, 0.0f);
    if (own.isAttached)
        own.hasSaidDefeated = 0;
    else if (!own.hasSaidDefeated && own.isChallengeRunning && EntityPropsBanjolandClankerEye_QueueDialog(entity, &own.defeatedDialog, 1))
        own.hasSaidDefeated = 1;

    EntityPropsBanjolandClankerEye_WatchTarget(entity);
    own.turnAngle += (own.targetAngle - own.turnAngle) * step * 3.0f;
    if (s_clankerEyes.blinks)
        Entity_PlayAnimEntry(entity, Entity_PickAnim(entity, "blink", nullptr));
    if (!own.isAttached)
        own.turnAngle = 0.0f;
    if (TargetBox* const box = entity->targetBox)
    {
        if (!own.isAttached)
        {
            if (!own.hasReleasedTargetBox)
            {
                TargetBox_RaiseRemovedCount(box);
                own.hasReleasedTargetBox = 1;
            }
        }
        else if (own.hasReleasedTargetBox)
        {
            --box->removedCount;
            own.hasReleasedTargetBox = 0;
        }
    }
    props_Step(entity, world);
}

// 0x8243F220
void EntityPropsBanjolandClankerEye_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarBanjolandClankerEyeState& own = Eye(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneAvatarRemoved:
    {
        const int32_t type =
            static_cast<const Entity*>(static_cast<const WorldMessageAvatarInserted*>(message)->object)->tag;
        if (type == entity->tag)
        {
            s_clankerEyes.hasSecondEye = false;
            s_clankerEyes.hasFirstEye = false;
        }
        else if (type == own.watchedType && own.isFirstEye && own.isChallengeRunning)
        {
            QueueWhenQuiet(entity, &own.targetGoneDialog);
        }
        break;
    }
    case kObjMsgSceneBegin:
        EntityPropsBanjolandClankerEye_PairWithOtherEye(entity);
        break;
    case kObjMsgObjectGetHealth:
        static_cast<WorldMessageHealth*>(message)->health = 1.0f - own.totalDamage / own.detachTotalDamage;
        return;
    case kMsgBanjoChallengeFullyInitialised:
        own.isChallengeRunning = 1;
        break;
    case kMsgBanjoChallengeNotifyFinish:
        own.isChallengeRunning = 0;
        break;
    case kObjMsgBanjoDialogEnded:
        if (own.lastDialogId != -1 && static_cast<const WorldMessageDialogEnded*>(message)->dialog->id == own.lastDialogId)
            own.lastDialogId = -1;
        break;
    default:
        break;
    }
    props_HandleMessage(object, message);
}

// 0x8243F420. Only the first eye looks for something; the other goes by what it found.
void EntityPropsBanjolandClankerEye_WatchTarget(Entity* entity)
{
    EntityAvatarBanjolandClankerEyeState& own = Eye(entity);
    ClankerEyes& eyes = s_clankerEyes;
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    const float facing = angles[1];
    if (own.isFirstEye)
    {
        eyes.hasTarget = false;
        float yaw = facing;
        float distance = 10.0f;
        if (World_FindNearestInGrid(entity->world, entity, &eyes.middle, own.watchedType,
                                                                kWatchRadius) &&
            own.isChallengeRunning)
            QueueWhenQuiet(entity, &own.targetSeenDialog);
        if (World_FindNearestEntityAlongYaw(entity->world, entity, facing, &yaw, &distance, own.watchedType, &eyes.middle) ||
            World_FindNearestEntityAlongYaw(entity->world, entity, facing, &yaw, &distance, 0, &eyes.middle))
        {
            eyes.target = Vector3_MoveAlongAngles(eyes.middle, 0.0f, yaw, distance);
            eyes.hasTarget = true;
        }
    }
    if (!eyes.hasTarget)
    {
        own.targetAngle = 0.0f;
        return;
    }
    float yaw;
    if (Vector3_ToYaw(&yaw, Subtract(eyes.target, entity->position)))
    {
        Entity_GetWorldAngles(entity, angles);
        own.targetAngle = Angle_ClampBetween(camera_modes::WrapPi(yaw - angles[1]), -kMaxTurn, kMaxTurn);
    }
}

// 0x8243F698
int32_t EntityPropsBanjolandClankerEye_QueueDialog(Entity* entity, const AssetId* dialog, int32_t force)
{
    EntityAvatarBanjolandClankerEyeState& own = Eye(entity);
    if (!own.isChallengeRunning || (!force && own.quietTimeLeft > 0.0f))
        return 0;
    if (!*dialog || own.lastDialogId != -1)
        return *dialog == 0;
    own.lastDialogId = QueueDialog(entity, dialog);
    if (!force)
        KeepQuiet(own);
    own.timeSinceDialog = 0.0f;
    own.lastDialog = dialog;
    return 1;
}

// 0x8243F7D8
void EntityPropsBanjolandClankerEye_PairWithOtherEye(Entity* entity)
{
    const InlineArray& avatars = entity->world->objects;
    const void* first = nullptr;
    const auto* const end = InlineArray_End<WorldObjectEntry>(avatars);
    for (const auto* entry = InlineArray_Begin<WorldObjectEntry>(avatars); entry < end; ++entry)
    {
        if (entry->type == entity->tag)
        {
            first = entry->object;
            break;
        }
    }
    Eye(entity).isFirstEye = first == entity;
    if (first == entity)
    {
        s_clankerEyes = {};
        s_clankerEyes.hasFirstEye = true;
        s_clankerEyes.middle = entity->position;
    }
    else
    {
        s_clankerEyes.hasSecondEye = true;
        s_clankerEyes.middle =
            AddScaled(s_clankerEyes.middle, Subtract(entity->position, s_clankerEyes.middle), 0.5f);
    }
}

// 0x8239DA30
Entity* World_FindNearestEntityAlongYaw(GameWorld* world, Entity* entity, float yaw, float* yawOut,
                                      float* distanceOut, int32_t type, const Vec4* point)
{
    WatchQuery query{};
    query.point = point ? *point : entity->position;
    query.watcher = entity;
    query.objectType = type;
    query.yaw = yaw;
    query.maxYawOffset = kWatchAngle;
    query.radiusSquared = kWatchRadius * kWatchRadius;
    query.nearestDistanceSquared = kWatchRadius * kWatchRadius;
    query.nearestYaw = yaw + kPi;
    ObjectGrid* const grid = &world->objectGrid;
    const int32_t slot = ObjectGrid_ClaimQuerySlot(grid);
    ObjectGrid_QueryCube(grid, &query.point, kWatchRadius, 1, WatchQuery_KeepNearest, slot, &query);
    grid->slotsInUse[slot] = 0;
    if (query.nearest)
    {
        if (distanceOut)
            *distanceOut = std::sqrt(query.nearestDistanceSquared);
        if (yawOut)
            *yawOut = query.nearestYaw;
    }
    return query.nearest;
}

// 0x8239DF00
int32_t WatchQuery_KeepNearest(void* entry, void* context)
{
    auto& query = *static_cast<WatchQuery*>(context);
    auto* const entity = static_cast<Entity*>(static_cast<const ObjectGridEntry*>(entry)->owner);
    if (!Entity_PassesQueryFlags(query.watcher, entity, query.flags) || (query.objectType && entity->tag != query.objectType))
        return 1;
    const Vec4 way = Subtract(entity->position, query.point);
    const float distanceSquared = Dot3(way, way);
    float yaw = 0.0f;
    Vector3_ToYaw(&yaw, way);
    if (!(distanceSquared < query.nearestDistanceSquared) || !(std::fabs(camera_modes::WrapPi(yaw - query.yaw)) < query.maxYawOffset))
        return 1;
    if ((query.flags & 0x4000) && !Entity_CanReachEntity(query.watcher, entity))
        return 1;
    if (query.filter && !query.filter(query.watcher, entity))
        return 1;
    query.nearestDistanceSquared = distanceSquared;
    query.nearest = entity;
    query.nearestYaw = yaw;
    return 1;
}
