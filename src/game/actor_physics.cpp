#include "game/actor_physics.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/array.h"
#include "core/inline_array.h"
#include "core/memory.h"
#include "core/thread_context.h"
#include "game/actor_body_physics.h"
#include "game/actor_body_points.h"
#include "game/actor_body_rigid.h"
#include "game/actor_parts.h"
#include "game/anim_layers.h"
#include "game/avatars_nutty_acres.h"
#include "game/challenges.h"
#include "game/collision_effects.h"
#include "game/collision_info.h"
#include "game/entity_math.h"
#include "game/gruntbot_constraint.h"
#include "game/model_instance.h"
#include "game/mouse_spring.h"
#include "game/object_grid.h"
#include "game/rope_ends.h"
#include "game/script_conditions.h"
#include "game/select_effect.h"
#include "game/specospy_action.h"
#include "game/state_common.h"
#include "game/world_effects.h"
#include "game/world_query.h"
#include "game/worlds.h"
#include "libraries/havok.h"

using actor_state::ClearFlag;
using actor_state::Flag;
using actor_state::PutFlag;
using actor_state::Send;
using actor_state::SetFlag;

namespace
{
constexpr Vec4 kZero{0.0f, 0.0f, 0.0f, 0.0f};
constexpr Vec4 kUp{0.0f, 1.0f, 0.0f, 0.0f};
constexpr float kUnbreakable = 1.0e9f;
constexpr int32_t kShapeTree = 11;
constexpr int32_t kShapeMesh = 15;
constexpr int32_t kVehicleType = 267;
constexpr uint32_t kPropertyBodyEntry = 0x201E; // the MovingPart of a body
constexpr uint32_t kPropertyCollectable = 0x200B;
constexpr uint32_t kPropertyRopeEnd = 0x2025;

// CollisionContact::flags.
constexpr uint32_t kContactTriangle = 0x20;
constexpr uint32_t kContactCharacter = 0x8;

// ActorCapsule::flags.
constexpr uint32_t kPhysicsStuckTest = 0x2;
constexpr uint32_t kPhysicsLocalHeight = 0x20;
constexpr uint32_t kPhysicsTellFloor = 0x40;
constexpr uint32_t kPhysicsWorldHeight = 0x100;

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}
Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}
Vec4 Scale(const Vec4& v, float s)
{
    return Vec4{v.x * s, v.y * s, v.z * s, v.w * s};
}
float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
float Length3(const Vec4& v)
{
    return std::sqrt(Dot3(v, v));
}
Vec4 PointThrough(const Vec4& v, const Matrix44& m)
{
    return Add(Vec3_TransformNormal(v, m), m.r[3]);
}

// Whether each component of a is within the tolerance of b's, or of its negative's: the same rotation.
bool SameRotation(const Vec4& a, const Vec4& b, float tolerance)
{
    const auto near = [&](float sign) {
        return std::fabs(a.x - sign * b.x) <= tolerance && std::fabs(a.y - sign * b.y) <= tolerance &&
               std::fabs(a.z - sign * b.z) <= tolerance && std::fabs(a.w - sign * b.w) <= tolerance;
    };
    return near(1.0f) || near(-1.0f);
}

void ClearHit(CastHit* hit)
{
    hit->isHit = 0;
    hit->entity = nullptr;
    hit->contactFlags = 0;
    hit->body = nullptr;
    hit->part = 0;
}

void TakeHit(const CollisionContact* contact, CastHit* hit)
{
    if (contact)
        CollisionContact_ToCastHit(contact, hit);
    else
        ClearHit(hit);
}

// The way the entity faces, unscaled.
Vec4 Forward(const Entity* entity)
{
    return Scale(entity->transform.r[2], 1.0f / (entity->modelScale * entity->scaleZ));
}

const EntityBones* Bones(const Entity* entity)
{
    if (!entity->world || !entity->model)
        return nullptr;
    const auto* const model = reinterpret_cast<const ModelInstance*>(entity->model);
    return static_cast<const EntityBones*>(model->boneSlots[entity->world->frameIndex]);
}

// A query entry of the world's, given back at the end.
class GridQuery
{
public:
    explicit GridQuery(GameWorld* world) : entry(WorldQueries_ClaimQuery(world->queries)) {}
    ~GridQuery()
    {
        entry->ignored.end = entry->ignored.data;
        entry->ignored.count = 0;
        entry->world->objectGrid.slotsInUse[entry->slot] = 0;
    }
    GridQuery(const GridQuery&) = delete;
    GridQuery& operator=(const GridQuery&) = delete;
    void Ignore(const void* object) { *static_cast<const void**>(InlineArray_Push(&entry->ignored)) = object; }

    WorldQuery* entry;
};

// The material byte of the mesh triangle a hit is on, else 0.
uint8_t MeshSurface(const CastHit& hit)
{
    if (hit.shapeKey == -1 || !hit.body)
        return 0;
    const void* const shape = HavokEntity_Shape(hit.body);
    if (HavokShape_Type(shape) != kShapeTree)
        return 0;
    const void* const mesh = HavokShape_MoppCollection(shape);
    if (HavokShape_Type(mesh) != kShapeMesh)
        return 0;
    const HavokMeshMaterial* const material =
        hkpExtendedMeshShape_getMeshMaterial(mesh, static_cast<uint32_t>(hit.shapeKey));
    return material ? material->surface : 0;
}

// What the outline goes round when it's one thing: everything else it could be is cleared.
void ClearOutline(SelectEffect* outline)
{
    outline->outlinesBlocks = 0;
    outline->outlinedEntity = nullptr;
    outline->outlinedVehicle = nullptr;
    outline->outlinedAttachment = nullptr;
    outline->bodyModel = nullptr;
    outline->outlinedBody.entity = nullptr;
    outline->outlinedBody.body = nullptr;
}

void ShowOutline(SelectEffect* outline, uint32_t slot)
{
    (slot ? outline->isShownSecond : outline->isShown) = 1;
}

// Outlines what's held for the player: the entity, the part of one the body is, or what it answers it to be.
void OutlineHeld(SelectEffect* outline, const ActorWrenchCarry* carry, uint32_t slot)
{
    Entity* const held = carry->heldEntity;
    void* const body = carry->heldBody;
    if (held->type == kVehicleType)
    {
        ClearOutline(outline);
        outline->outlinedBody.bodyEntry = nullptr;
        outline->outlinedVehicle = held;
    }
    else if (held->hasGrabJoints)
    {
        WorldMessageFindJoint find{};
        WorldMessage_Init(&find, kObjMsgBanjoAvatarGrabFindJointToCarry);
        find.body = body;
        Send(held, &find);
        ClearOutline(outline);
        outline->outlinedBody.bodyEntry = nullptr;
        outline->outlinedBody.entity = held;
        outline->outlinedBody.body = body;
        outline->outlinedBody.bone = find.bone;
    }
    else if (auto* const part = static_cast<MovingPart*>(HavokEntity_PropertyPointer(body, kPropertyBodyEntry)))
    {
        if (part->entity == outline->world->background && !part->attachment)
            return;
        ClearOutline(outline);
        outline->outlinedBody.bodyEntry = part;
    }
    else if (HavokEntity_HasProperty(body, kPropertyCollectable))
    {
        outline->modelBody = body;
        outline->bodyModel = reinterpret_cast<ModelInstance*>(held->model);
    }
    else if (HavokEntity_HasProperty(body, kPropertyRopeEnd))
    {
        WorldMessageFindModel find{};
        WorldMessage_Init(&find, kObjMsgBanjoAvatarGrabFindModelToCarry);
        find.body = body;
        Send(held, &find);
        outline->modelBody = body;
        outline->bodyModel = find.model;
    }
    else
    {
        ClearOutline(outline);
        outline->outlinedBody.bodyEntry = nullptr;
        outline->outlinedEntity = held;
    }
    ShowOutline(outline, slot);
    outline->outlineViewport = static_cast<int32_t>(slot);
}
} // namespace

// 0x822316E0
void CollisionContact_ToCastHit(const CollisionContact* contact, CastHit* hit)
{
    hit->position = contact->point;
    hit->normal = contact->normal;
    hit->bone = 0;
    hit->unk38 = 1;
    hit->unk34 = 64;
    if (contact->flags & kContactTriangle)
    {
        hit->shapeKind = 0;
        for (int i = 0; i < 3; ++i)
            hit->shapePoints[i] = contact->triangle[i];
    }
    else
    {
        hit->shapeKind = 5;
        hit->shapePoints[0] = hit->position;
        hit->shapePoints[1] = hit->normal;
    }
    hit->surfaceFlags = static_cast<uint32_t>(contact->otherSurfaceFlags);
    hit->surface = contact->otherSurface;
    hit->part = contact->otherPart;
    hit->body = contact->otherBody;
    hit->entity = contact->otherEntity;
    hit->contactFlags = contact->flags;
    hit->isHit = 1;
}

// 0x8222F088
void actorBody_SortCapsuleContacts(ActorCapsule* physics)
{
    constexpr float kTiltTolerance = 0.001f;
    constexpr float kUpward = 0.1f;
    constexpr float kFacing = -0.2f;
    constexpr float kFootHeight = 0.25f; // in heights: what it touches below that isn't a wall
    constexpr float kFloorSlope = 0.5f;
    constexpr float kCeiling = -0.8f;
    constexpr float kStuckFall = -0.05f;
    constexpr float kNearFloor = 0.15f;
    constexpr uint8_t kLongGrass = 24;
    constexpr Vec4 kUpright{0.0f, 0.0f, 0.0f, 1.0f};
    constexpr Vec4 kDown{0.0f, -1.0f, 0.0f, 0.0f};
    constexpr int32_t kFloating[] = {33, 36, 77}; // dword_82115BE0

    ActorBody* const body = physics->body;
    Entity* const entity = physics->entity;
    Vec4 velocity = entity->velocity;
    const Vec4 position = entity->position;
    Vec4 direction = velocity;
    if (velocity.x * velocity.x + velocity.z * velocity.z > 0.0f)
        direction = Scale(velocity, 1.0f / Length3(velocity));
    const bool tilted = body->isTilted || !SameRotation(physics->turn, kUpright, kTiltTolerance);

    const CollisionContact* floor = nullptr;
    const CollisionContact* wall = nullptr;
    const CollisionContact* ceiling = nullptr;
    Vec4 sum = kZero;
    int32_t floors = 0;
    int32_t above = 0;
    int32_t opposed = 0;
    const auto* const end = InlineArray_End<CollisionContact>(entity->collisionInfo.contacts);
    for (const auto* it = InlineArray_Begin<CollisionContact>(entity->collisionInfo.contacts); it < end; ++it)
    {
        const Vec4& normal = it->normal;
        if (normal.y > 0.0f)
            ++above;
        if ((physics->flags & kPhysicsStuckTest) && normal.y > kUpward)
        {
            for (const CollisionContact* other = it + 1; other < end; ++other)
            {
                if (other->normal.y > kUpward && Dot3(other->normal, normal) < kFacing)
                    ++opposed;
            }
        }

        bool high;
        if ((physics->flags & kPhysicsLocalHeight) && !(physics->flags & kPhysicsWorldHeight))
        {
            Vec4 local;
            hkVector4_setTransformedPos(&local, &physics->inverseTransform, &it->point);
            high = (local.y + physics->radius) / physics->height >= kFootHeight &&
                   (!tilted || local.z <= physics->radius * 0.5f);
        }
        else
        {
            high = (it->point.y - position.y) / physics->height >= kFootHeight;
        }
        if (!high)
        {
            if (!(normal.y > kFloorSlope))
                continue;
            sum = Add(sum, normal);
            ++floors;
            if (!floor || Dot3(kUp, normal) > Dot3(kUp, floor->normal))
                floor = it;
        }
        else if (normal.y >= kCeiling)
        {
            if (!wall || Dot3(direction, normal) < Dot3(direction, wall->normal))
                wall = it;
        }
        else if (!ceiling || Dot3(kDown, normal) > Dot3(kUp, ceiling->normal)) // up, as on the Xbox
        {
            ceiling = it;
        }
    }
    if (floors > 1)
        sum = Vec3_Normalize(Scale(sum, 1.0f / static_cast<float>(floors)));

    CastHit& ground = body->contacts[0];
    physics->slidesWithoutFloor = above;
    physics->groundVelocity = kZero;
    physics->floorNormal = sum;
    TakeHit(floor, &ground);
    if (floor)
    {
        if (floor->otherBody && !(floor->flags & kContactCharacter))
            physics->groundVelocity = floor->otherVelocity;
        ground.surface = Flag(body, kActorBodyFlagIsInLongGrass) ? kLongGrass : floor->otherSurface;
        body->floorSurface = ground.surface;
        body->floorFlags = static_cast<int32_t>(ground.surfaceFlags);
    }
    else
    {
        body->floorSurface = 0;
        body->floorFlags = 0;
    }
    Vector3_Store(body->groundVelocity, physics->groundVelocity);
    TakeHit(wall, &body->contacts[1]);
    TakeHit(ceiling, &body->contacts[3]);

    const bool stuck = opposed >= 1 && velocity.y < 0.0f && !floor;
    bool found = floor != nullptr;
    if (stuck)
    {
        found = true;
        ground.position = position;
        ground.normal = kUp;
        ground.bone = 0;
        ground.isHit = 1;
        ground.surface = 0;
        ground.surfaceFlags = 4;
        ground.entity = nullptr;
        ground.shapeKind = 5;
        ground.unk34 = 64;
        ground.unk38 = 1;
        ground.shapePoints[0] = ground.position;
        ground.shapePoints[1] = ground.normal;
        ground.body = nullptr;
    }
    if (found && velocity.y < 0.0f && body->targetVelocity[1] <= 0.0f && !Flag(body, kActorBodyFlagIsJumping) &&
        (stuck || !actorBody_HasAnyFlag(body, kFloating, 3)))
    {
        velocity.y = stuck ? kStuckFall : 0.0f;
        Actor_SetVelocity(body, &velocity, false);
    }
    if (!stuck && !ground.isHit && physics->ground.isHit)
        ground = physics->ground;
    PutFlag(body, kActorBodyFlagIsOnTheFloor, found);
    PutFlag(body, kActorBodyFlagIsContactingWall, wall != nullptr);
    if (found)
    {
        physics->airTime = 0.0f;
    }
    else
    {
        physics->airTime += entity->frameTime;
        if (actorBody_IsNearFloor(body, kNearFloor))
        {
            found = true;
            body->floorSurface = ground.surface;
            body->floorFlags = static_cast<int32_t>(ground.surfaceFlags);
        }
    }
    PutFlag(body, kActorBodyFlagIsStandingOnCharacter, floor && (floor->flags & kContactCharacter));

    if (found && (physics->flags & kPhysicsTellFloor) && ground.isHit && ground.entity)
    {
        WorldMessageStandingOnSolidObject message{};
        WorldMessage_Init(&message, kObjMsgActorStandingOnSolidObject);
        message.stander = entity;
        Send(static_cast<Entity*>(ground.entity), &message);
        if (message.material)
        {
            body->floorSurface = message.material;
            body->floorFlags = static_cast<int32_t>(ground.surfaceFlags);
        }
    }
}

// 0x82239F40
void actorBody_UpdateFloorContact(ActorBody* body)
{
    const Entity* const entity = body->entity;
    CastHit& ground = body->contacts[0];
    const CastHit before = ground;
    const bool had = Flag(body, kActorBodyFlagIsOnTheFloor);

    const CollisionContact* floor = nullptr;
    const auto* contact = InlineArray_Begin<CollisionContact>(entity->collisionInfo.contacts);
    for (const auto* record = InlineArray_Begin<CollisionContactRecord>(entity->collisionInfo.records);
         record < InlineArray_End<CollisionContactRecord>(entity->collisionInfo.records); ++record, ++contact)
    {
        if (record->otherEntity && (!(record->flags & 1) || contact->normal.y >= 0.0f))
            floor = contact->normal.y >= 0.5f ? contact : nullptr;
    }
    ClearHit(&ground);
    ClearHit(&body->contacts[1]);
    if (floor)
    {
        CollisionContact_ToCastHit(floor, &ground);
        ground.surface = floor->otherSurface;
        body->floorFlags = static_cast<int32_t>(ground.surfaceFlags);
        body->floorSurface = floor->otherSurface;
    }
    else
    {
        body->floorSurface = 0;
        body->floorFlags = 0;
    }
    PutFlag(body, kActorBodyFlagIsOnTheFloor, floor != nullptr);
    ClearFlag(body, kActorBodyFlagIsContactingWall);
    if (Flag(body, kActorBodyFlagIsAdjustingPositionForFloor))
    {
        if (had && !floor && body->mover->hasGoalPosition)
        {
            SetFlag(body, kActorBodyFlagIsOnTheFloor);
            ground = before;
        }
        ClearFlag(body, kActorBodyFlagIsAdjustingPositionForFloor);
    }
}

// 0x82212D80
void actorBody_SyncWithCapsule(ActorCapsule* physics)
{
    constexpr uint32_t kPlacedByEntity = 0x4; // Entity::bodyFlags
    Entity* const entity = physics->entity;
    void* const capsule = physics->characterBody->rigidBody;
    if (entity->bodyFlags & kPlacedByEntity)
    {
        const Vec4 position = Add(entity->position, EntityBodyHuman_GetCapsuleOffset(physics));
        float angles[3];
        Entity_GetWorldAngles(entity, angles);
        const Vec4 rotation = Quat_Multiply(Quat_Normalize(Quat_FromEuler(angles)), physics->turn);
        hkpRigidBody_setPosition(capsule, &position);
        hkpRigidBody_setRotation(capsule, &rotation);
        hkpCharacterRigidBody_setLinearVelocity(physics->characterBody, &kZero, entity->frameTime);
        hkpRigidBody_setAngularVelocity(capsule, &kZero);
    }
    else
    {
        const Vec4 position = Sub(HavokRigidBody_GetCurrentPosition(capsule), EntityBodyHuman_GetCapsuleOffset(physics));
        entity->translation =
            Entity_GetParentKind(entity) ? PointThrough(position, entity->attachment->inverseParentFrame) : position;
        if (!physics->body->isUnpushed && !physics->body->wasUnpushed)
            entity->wantedPosition = entity->translation;
        entity->hasTransform = 0;
        Entity_UpdateTransform(entity);
    }
    if (physics->flags & kPhysicsLocalHeight)
    {
        const Matrix44 transform = HavokRigidBody_Transform(capsule);
        hkTransform_setInverse(&physics->inverseTransform, &transform);
    }
}

// 0x82202588
void actorBody_UpdateCarryEffects(ActorCapsule* physics)
{
    constexpr uint32_t kCarryOntoVehicle = 0x10; // ActorWrenchCarry::flags
    constexpr uint32_t kCarryFits = 0x20;
    constexpr uint32_t kCarryOwnPosition = 0x40;
    constexpr uint32_t kCarrySecondBeam = 0x80;
    constexpr uint32_t kCarryHeld = 0x100;

    ActorWrenchCarry* const carry = physics->carry;
    if (!carry)
        return;
    if (carry->heldEntity)
    {
        if (GravityGunBeam* const beam = carry->beam)
        {
            beam->fixedEnd = HavokRigidBody_Transform(carry->heldBody).r[3];
            beam->hasFixedEnd = 1;
            if (carry->flags & kCarryOntoVehicle)
            {
                GravityGunBeam::Beam& first = beam->beams[0];
                first.start = carry->vehiclePosition;
                if (carry->flags & kCarryOwnPosition)
                {
                    first.end = carry->vehicleOrigin;
                    first.hasEnd = 1;
                }
                else
                {
                    first.hasEnd = 0;
                }
                first.isShown = 1;
            }
            if (carry->flags & kCarrySecondBeam)
            {
                beam->beams[1].start = carry->vehicleBodyPosition;
                beam->beams[1].isShown = 1;
            }
        }
        const Entity* const entity = physics->body->entity;
        if (SelectEffect* const outline = entity->outline)
        {
            const uint32_t slot = Player_SlotFromController(entity->player);
            OutlineHeld(outline, carry, slot);
            if (carry->ontoVehicle && (carry->flags & kCarryOntoVehicle))
            {
                outline->shownVehicle = carry->ontoVehicle;
                outline->shownPosition = carry->vehiclePosition;
                outline->shownRotation = carry->vehicleRotation;
                outline->shownFits = (carry->flags & kCarryFits) != 0;
                ShowOutline(outline, slot);
            }
        }
    }
    carry->ontoVehicle = nullptr;
    carry->flags &= ~(kCarryOntoVehicle | kCarrySecondBeam | kCarryHeld);
}

// 0x82256720
void actorBody_UpdateAttackPoints(Entity* entity, ActorAttackPoints* points)
{
    for (auto* hit = InlineArray_Begin<ActorAttackPointHit>(points->hits);
         hit < InlineArray_End<ActorAttackPointHit>(points->hits); ++hit)
        hit->time += entity->frameTime;
    if (!points->activeCount || !(entity->frameTime > 0.0f))
        return;
    if (entity->animSlots && entity->animSlots->slots[0]->isHeldStill)
        return;
    if (!entity->usesLayerSix)
    {
        points->defersRemovals = 1;
        actorBody_SweepAttackPoints(entity, points);
        points->defersRemovals = 0;
    }
    if (!points->deferredRemovals)
        return;
    void** const end = reinterpret_cast<void**>(points->deferredRemovals->end);
    for (void** gone = reinterpret_cast<void**>(points->deferredRemovals->begin); gone < end; ++gone)
    {
        for (auto* hit = InlineArray_Begin<ActorAttackPointHit>(points->hits);
             hit < InlineArray_End<ActorAttackPointHit>(points->hits); ++hit)
        {
            if (hit->entity == *gone)
            {
                InlineArray_RemoveUnordered(&points->hits, hit);
                break;
            }
        }
    }
    Mem_Free(points->deferredRemovals);
    points->deferredRemovals = nullptr;
}

// 0x823AA478
void actorBody_SweepAttackPoints(Entity* entity, ActorAttackPoints* points)
{
    constexpr uint16_t kPointSweeps = 0x10; // an Item's flags
    constexpr uint32_t kMostHits = 32;
    const GridQuery query(entity->world);
    WorldQuery* const entry = query.entry;
    const auto ignore = [entry](const void* object) {
        *static_cast<const void**>(InlineArray_Push(&entry->ignored)) = object;
    };
    for (const auto* hit = InlineArray_Begin<ActorAttackPointHit>(points->hits);
         hit < InlineArray_End<ActorAttackPointHit>(points->hits); ++hit)
        ignore(hit->entity);
    ignore(entity);

    const EntityBones* const bones = Bones(entity);
    for (int32_t i = 0; i < points->pointCount; ++i)
    {
        ActorAttackPoints::Item& item = points->points[i];
        if (!item.isActive)
            continue;
        Vec4 to;
        const float reach = ModelSphere_GetCentreAndRadius(item.modelEntry, &entity->transform, bones, &to);
        if (reach == 0.0f)
            continue;
        const float radius = item.radiusScale * reach;
        const Vec4 from{item.position[0], item.position[1], item.position[2], 0.0f};
        Vector3_Store(item.position, to);
        if (!(item.flags & kPointSweeps))
            continue;
        entry->resultCount = 0;
        const WorldQueryIgnored skip = WorldQuery_Ignore(entry);
        const int32_t count =
            World_SphereCastAllHits(entity->world, &from, &to, kMostHits, entry->results, &skip, radius);
        for (int32_t result = 0; result < count; ++result)
        {
            const Array* const hits = entry->results[result].hits;
            const auto* const last = reinterpret_cast<const CastHit*>(hits->end) - 1;
            const Vec4 point = last->position;
            void* part = last->body;
            auto* const target = static_cast<Entity*>(HavokEntity_UserData(entry->results[result].body));
            int16_t kind;
            std::memcpy(&kind, item.modelEntry + 2, sizeof(kind));
            const int32_t stop = actorBody_DeliverAttackPointHit(entity, target, &part, &point, hits, kind);
            if (!points->activeCount) // the hit ended the attack
                return;
            actorBody_AddAttackPointHit(points, entity, part);
            ignore(target);
            if (stop)
                return;
        }
    }
}

// 0x8227B340
int32_t actorBody_DeliverAttackPointHit(Entity* entity, Entity* target, void** part, const Vec4* point, const Array* hits,
                                    int16_t kind)
{
    constexpr float kImpulse = 5.0f;
    constexpr int32_t kMostTold = 50;
    constexpr uint32_t kTellsOfEach = 2; // Entity::collisionFlags
    constexpr uint32_t kHitFlags = 0x10000;
    ActorBody* const body = entity->body;
    const Vec4 direction = Scale(Vec3_Normalize(Sub(*point, entity->position)), kImpulse);

    WorldMessageHitByActor hitBy{};
    WorldMessage_Init(&hitBy, kMsgAvatarHitByActor);
    hitBy.attacker = entity;
    hitBy.direction = direction;
    hitBy.hits = hits;
    hitBy.point = *point;
    Send(target, &hitBy);

    const auto* const first = reinterpret_cast<const CastHit*>(hits->begin);
    int32_t told = std::min(static_cast<int32_t>(Array_Count(hits)), kMostTold);
    if (!(target->collisionFlags & kTellsOfEach))
        told = 1;
    void* broken = nullptr;
    const auto* const end = reinterpret_cast<const CastHit*>(hits->end);
    for (const CastHit* hit = first; hit < end && hit - first < told; ++hit)
        Entity_RecordContact(target, hit->body, hit->part, entity, entity->rigidBody, &hit->position, &hit->normal,
                            hit->shapeKey, &direction, body->attackDamageRow, kHitFlags, broken ? nullptr : &broken, 1.0f);
    if (broken)
        *part = broken;

    ActorHitConnectedMessage connected{};
    WorldMessage_Init(&connected, kMsgActorHitConnected);
    connected.hitPointId = kind;
    connected.direction = direction;
    connected.target = target;
    connected.targetBody = *part;
    connected.hits = hits;
    connected.pushPoint = *point;
    connected.reacts = hitBy.wasTaken;
    connected.material = MeshSurface(*first);
    if (!connected.material)
    {
        CollisionContact contact{}; // the Xbox hands the hit itself, which starts alike; only the point is read
        contact.point = first->position;
        contact.normal = first->normal;
        connected.material = Entity_GetSurfaceAtContact(static_cast<Entity*>(first->entity), first->body, first->part,
                                              &contact, nullptr);
    }
    Send(entity, &connected);
    if (hitBy.wasTaken)
        ++body->attackPointHits;
    return 0;
}

// 0x821E5050
void actorBody_StepMover(ActorBody* body)
{
    Entity* const entity = body->entity;
    PutFlag(body, kActorBodyFlagIsAtWaterTop, entity->isPartlySubmerged != 0);
    actorBody_UpdateStabilisers(body);

    ActorRigidMover* const own = body->mover;
    if (own->action)
    {
        WorldPhysics* const block = &entity->world->physics;
        const bool inWorld = HavokAction_World(own->action) != nullptr;
        if (own->actionHoldCount && !inWorld)
        {
            void** queued = InlineArray_Begin<void*>(block->actionsToRemove);
            while (queued < InlineArray_End<void*>(block->actionsToRemove) && *queued != own->action)
                ++queued;
            if (queued < InlineArray_End<void*>(block->actionsToRemove))
                InlineArray_Remove(&block->actionsToRemove, queued);
            else
                hkpWorld_AddAction(t_threadContext.world, own->action);
        }
        else if (!own->actionHoldCount && inWorld)
        {
            WorldPhysics_RemoveAction(block, own->action);
        }
        if (own->deletesAction)
        {
            delete own->action;
            own->action = nullptr;
            own->deletesAction = 0;
        }
    }
    actorBody_UpdateSpecospyAction(body);
    actorBody_UpdateAvoidance(body);

    if (own->listShape && own->sphereUseChanged)
    {
        auto* const shapes = static_cast<HavokListShape*>(own->listShape);
        HavokListShape_EnableChild(shapes, 1, own->usesSphere != 0);
        hkpListShape_recalcAabbExtents(shapes);
        hkpWorld_UpdateCollisionFilterOnEntity(t_threadContext.world, entity->rigidBody, 0, 1);
        own->sphereUseChanged = 0;
    }
    GruntbotConstraint_Step(&own->constraint);
}

// 0x821E4CF0
void actorBody_UpdateStabilisers(ActorBody* body)
{
    constexpr float kSameTolerance = 0.01f;
    constexpr float kTurnShare = 0.8f;
    Entity* const entity = body->entity;
    ActorRigidMover* const own = body->mover;
    GameWorld* const world = entity->world;
    if (!entity->isPlayerNear)
    {
        if (!own->isAtRest)
        {
            bool moves = false;
            if (hkpEntity_IsActive(entity->rigidBody) && !Flag(body, kActorBodyFlagIsOnTheFloor))
            {
                const uint8_t kind = entity->navigationPlace;
                moves = !kind || ((kind == 2 || kind == 3) && !entity->isProbeInWater && !entity->isPartlySubmerged);
            }
            if (!moves && (!own->hasGoalRotation || SameRotation(own->goalRotation, entity->rotation, kSameTolerance)))
            {
                if (own->positionSpring)
                    actorBody_ReleaseStabiliserMouseSpring(body, world);
                if (own->rotationDashpot)
                    actorBody_ReleaseStabiliserAngularDashpot(body, world);
                hkpEntity_Deactivate(entity->rigidBody);
                own->isAtRest = 1;
            }
        }
        if (own->isAtRest)
            return;
    }
    own->isAtRest = 0;
    if (own->hasGoalPosition)
    {
        hkpEntity_Activate(entity->rigidBody);
        if (!own->positionSpring)
            actorBody_CreateStabiliserMouseSpring(body, world);
        if (own->positionSpring)
        {
            own->positionSpring->maxAcceleration = own->springStrength;
            const Vec4 goal = own->goalPosition;
            HavokActionMouseSpring_SetTarget(own->positionSpring, &goal);
        }
    }
    else if (own->positionSpring)
    {
        actorBody_ReleaseStabiliserMouseSpring(body, world);
    }
    if (own->hasGoalRotation)
    {
        hkpEntity_Activate(entity->rigidBody);
        if (!own->rotationDashpot)
            actorBody_CreateStabiliserAngularDashpot(body, world);
        if (own->rotationDashpot)
        {
            const float strength = entity->mass * own->turnStrength;
            own->rotationDashpot->damping = own->turnDamping * strength;
            own->rotationDashpot->strength = strength;
            own->rotationDashpot->targetRotation = Quat_Slerp(entity->rotation, own->goalRotation, kTurnShare);
        }
    }
    else if (own->rotationDashpot)
    {
        actorBody_ReleaseStabiliserAngularDashpot(body, world);
    }
}

// 0x821E51F8
void actorBody_UpdateSpecospyAction(ActorBody* body)
{
    const Entity* const entity = body->entity;
    ActorRigidMover* const own = body->mover;
    if (!entity->isPlayerNear && !hkpEntity_IsActive(entity->rigidBody))
        return;
    if (body->health == 0.0f && body->maxHealth != 0.0f)
        own->isPowered = 0;
    SpecospyAction* const action = own->specospyAction;
    if (!action)
        return;
    if (own->isPowered)
        hkpEntity_Activate(action->entity);
    std::memcpy(action->specospyParams, own->specospyParams, sizeof(own->specospyParams));
    action->throttle = own->throttle;
    action->hasInput = 1;
    action->stepsWithoutInput = 0;
    action->pitch = own->pitch;
    action->yaw = own->yaw;
    action->lift = own->lift;
    action->strafe = own->roll;
    if (own->isPowered && own->isPowered != action->isFlying)
        action->startsFlying = 1;
    action->isFlying = own->isPowered;
    action->name = own->isPowered ? "Powered Motion Specospy Action (ACTIVE)" : "Powered Motion Specospy Action (inactive)";
    own->throttle = 0.0f;
    own->pitch = 0.0f;
    own->yaw = 0.0f;
    own->lift = 0.0f;
    own->roll = 0.0f;
}

// 0x821E4B28
void GruntbotConstraint_Step(GruntbotConstraint* constraint)
{
    if (constraint->breakableData)
    {
        const float step = constraint->heldEntity->frameTime;
        if (constraint->unbreakableTime != 0.0f)
            constraint->unbreakableTime = actor_state::CountDown(constraint->unbreakableTime, step);
        float threshold = kUnbreakable;
        if (constraint->unbreakableTime == 0.0f)
        {
            if (constraint->thresholdTimeLeft != 0.0f)
                constraint->thresholdTimeLeft = actor_state::CountDown(constraint->thresholdTimeLeft, step);
            constraint->currentThreshold =
                Math_Remap(constraint->thresholdTimeLeft, constraint->thresholdTime, 0.0f, constraint->breakThreshold, constraint->endBreakThreshold);
            threshold = constraint->currentThreshold;
        }
        HavokBreakableData_SetLimit(constraint->breakableData, threshold);
    }
    if (constraint->constraint && constraint->isDone)
    {
        GruntbotConstraint_Destroy(constraint);
        constraint->needsRemake = 0;
    }
    if (constraint->needsRemake && constraint->target && constraint->target->rigidBody &&
        HavokEntity_World(constraint->target->rigidBody))
    {
        if (!constraint->isDone)
        {
            const Vec4 point = GruntbotConstraint_GetWorldPoint(constraint);
            GruntbotConstraint_Attach(constraint, constraint->heldEntity, nullptr, constraint->target, &point,
                                               constraint->isBreakable, constraint->currentThreshold, constraint->endBreakThreshold,
                                               constraint->thresholdTimeLeft);
            if (constraint->isBreakable)
            {
                HavokBreakableData_SetLimit(constraint->breakableData, kUnbreakable);
                constraint->unbreakableTime = 1.0f;
            }
        }
        constraint->needsRemake = 0;
    }
    if (constraint->beam)
    {
        constraint->beam->fixedEnd = GruntbotConstraint_GetWorldPoint(constraint);
        constraint->beam->hasFixedEnd = 1;
    }
}

// 0x82279C10
bool actorBody_HasToSteerOffHit(const ActorBody* body, const CastHit* hit)
{
    const Entity* const entity = body->entity;
    const auto* const other = static_cast<const Entity*>(hit->entity);
    if (!other)
        return false;
    const TargetBox* const box = other->targetBox;
    if (box && !box->kind && box->entity->body->physicsKind == 1)
        return false;
    if (Dot3(Forward(entity), hit->normal) > 0.0f)
        return false;
    const TargetBox* const target = entity->mind ? entity->mind->target : nullptr;
    if (!target)
        return true;
    const Vec4 fromTarget = Sub(hit->position, target->entity->position);
    if (Dot3(fromTarget, fromTarget) < g_avoidanceSettings[8] * g_avoidanceSettings[8])
        return false;
    const Vec4 toHit = Sub(entity->position, hit->position);
    const Vec4 toTarget = Sub(entity->position, target->entity->position);
    return Dot3(toHit, toHit) < Dot3(toTarget, toTarget);
}

// 0x82279DB8
float actorBody_GetAvoidanceTurn(const ActorBody* body, const Vec4* push)
{
    constexpr float kPi = 3.1415927f;
    constexpr float kTwoPi = 6.2831855f;
    float facing;
    float pushed;
    Vector3_ToYaw(&facing, Vec3_Normalize(Forward(body->entity)));
    Vector3_ToYaw(&pushed, Vec3_Normalize(*push));
    float turn = pushed - facing;
    if (std::fabs(turn) > kPi)
        turn += turn > 0.0f ? -kTwoPi : kTwoPi;
    return Length3(*push) * g_avoidanceSettings[4] * turn;
}

// 0x82279F98
float actorBody_GetAvoidanceRadius(const ActorBody* body)
{
    const auto radius = [](const Entity* entity) { return entity->modelScale * entity->sphereRadius * entity->scaleZ; };
    const Entity* const parent = Entity_GetParent(body->entity);
    const float own = radius(body->entity);
    return parent ? std::max(radius(parent), own) : own;
}

// 0x821E45E0
void actorBody_UpdateAvoidance(ActorBody* body)
{
    constexpr int32_t kSteps = 2;
    constexpr float kStart = 0.2f; // in radii ahead of its middle
    constexpr uint32_t kMaterialMask = 4;
    ActorRigidMover* const own = body->mover;
    if (--own->avoidStepsLeft > 0)
        return;
    own->avoidStepsLeft = kSteps;
    own->avoidLift = 0.0f;
    own->avoidPitch = 0.0f;
    own->avoidTurn = 0.0f;
    own->avoidPush = kZero;
    if (!own->avoidsObstacles)
        return;

    Entity* const entity = body->entity;
    GameWorld* const world = entity->world;
    const bool held = Entity_GetParent(entity) != nullptr;
    const float radius = actorBody_GetAvoidanceRadius(body) * g_avoidanceSettings[held ? 10 : 9];
    const float farthest = g_avoidanceSettings[held ? 3 : 1];
    const float nearest = g_avoidanceSettings[held ? 2 : 0];
    const float topSpeed = body->carrySpeedScale * body->speedLimitScale * body->speedScale * body->runSpeed;
    const float distance = Math_Remap(Length3(entity->velocity), 0.0f, topSpeed, nearest, farthest);
    const Vec4 forward = Forward(entity);
    const Vec4 from = Add(entity->position, Scale(forward, actorBody_GetAvoidanceRadius(body) * kStart));
    Vec4 to = Add(from, Scale(forward, distance));

    GridQuery query(world);
    query.Ignore(entity);
    if (const TargetBox* const target = entity->mind ? entity->mind->target : nullptr)
    {
        query.Ignore(target->entity);
        Entity* const parent = target->kind ? nullptr : Entity_FromNode(target->entity->node.parent);
        if (parent)
            query.Ignore(parent);
    }
    if (world->bounds.isSet && !Aabb_ContainsPoint(&world->bounds.lowCorner, &world->bounds.highCorner, &to))
        return;
    if (!WorldQuery_SphereCast(query.entry, &from, &to, radius, kMaterialMask, 0, 0, 0))
        return;

    int32_t count = 0;
    float pitch = 0.0f;
    float turn = 0.0f;
    Vec4 sum = kZero;
    for (int32_t i = 0; i < query.entry->resultCount; ++i)
    {
        const auto* const hit = reinterpret_cast<const CastHit*>(query.entry->results[i].hits->begin);
        if (!actorBody_HasToSteerOffHit(body, hit))
            continue;
        ++count;
        Vec4 up;
        Entity_GetUpAxis(entity, &up);
        Vec4 side = Vec3_Cross(up, forward);
        if (Dot3(side, hit->normal) < 0.0f)
        {
            side = Scale(side, -1.0f);
            pitch -= g_avoidanceSettings[7];
        }
        else
        {
            pitch += g_avoidanceSettings[7];
        }
        if (std::fabs(hit->normal.y) > g_avoidanceSettings[5])
            own->avoidLift = hit->normal.y > 0.0f ? g_avoidanceSettings[6] : -g_avoidanceSettings[6];
        const float share = Math_Remap(Length3(Sub(hit->position, entity->position)), g_avoidanceSettings[1], g_avoidanceSettings[0],
                                       0.0f, 1.0f);
        const Vec4 push = Scale(Vec3_Normalize(side), share);
        turn = actorBody_GetAvoidanceTurn(body, &push); // only the last one's is kept
        sum = Add(sum, push);
    }
    if (!count)
        return;
    const float scale = 1.0f / static_cast<float>(count);
    own->avoidPush = Scale(sum, scale);
    own->avoidPitch = scale * pitch;
    own->avoidTurn = scale * turn;
}
