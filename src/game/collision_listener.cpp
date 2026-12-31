#include "game/collision_listener.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

#include "core/caff.h"
#include "core/inline_array.h"
#include "core/thread_registry.h"
#include "game/collision_attach.h"
#include "game/entity.h"
#include "game/physics_audio.h"
#include "game/physics_sounds.h"
#include "game/physics_world.h"
#include "game/world_query.h"
#include "libraries/havok.h"
#include "platform/platform.h"

namespace
{
constexpr int32_t kHavokWorkerSlot = 5; // the job worker whose records go in a listener's first arrays
constexpr uint8_t kMotionKeyframed = 6;
constexpr uint8_t kMotionFixed = 7;
constexpr uint32_t kLayerMask = 0x3F;
constexpr uint32_t kPropertyShapeTable = 0x2009;
constexpr uint32_t kPropertyDrivenFast = 0x2017;
constexpr uint32_t kPropertyHinged = 0x201F;
constexpr uint32_t kNoShapeKey = 0xFFFFFFFFu;
constexpr uint16_t kMaxContacts = 32;
constexpr uint16_t kMaxRecords = 16;
constexpr int32_t kMaxPointsPerStep = 4;
constexpr float kSlowSquared = 0.25f;    // flt_82108AAC
constexpr float kSamePoint = 0.01f;      // flt_821051C0
constexpr float kFixedMass = 1000000.0f; // flt_82109988
constexpr float kLeastImpulse = 0.1f;    // flt_820FF3BC
constexpr float kRestitutionScale = 0.0078125f;
constexpr int32_t kNoContactId = -2;

void* s_transformBody;                     // 0x82E1B3A0, the body s_bodyTransform is the transform of
uint32_t s_triangleShapeKey = kNoShapeKey; // 0x82E1B3A4, the shape key s_triangleCorners was read at
Matrix44 s_bodyTransform;                  // 0x82E1B3B0
Vec4 s_triangleCorners[3];                 // 0x82E1B3F0

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

Vec4 Negate(const Vec4& v)
{
    return Vec4{-v.x, -v.y, -v.z, -v.w};
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec4 Xyz(const Vec4& v)
{
    return Vec4{v.x, v.y, v.z, 0.0f};
}

Vec4 TransformPoint(const Vec4& p, const Matrix44& m)
{
    Vec4 out;
    out.x = p.x * m.r[0].x + p.y * m.r[1].x + p.z * m.r[2].x + m.r[3].x;
    out.y = p.x * m.r[0].y + p.y * m.r[1].y + p.z * m.r[2].y + m.r[3].y;
    out.z = p.x * m.r[0].z + p.y * m.r[1].z + p.z * m.r[2].z + m.r[3].z;
    out.w = p.x * m.r[0].w + p.y * m.r[1].w + p.z * m.r[2].w + m.r[3].w;
    return out;
}

bool Unmovable(const void* body)
{
    const uint8_t type = HavokEntity_MotionType(body);
    return type == kMotionFixed || type == kMotionKeyframed;
}

uint32_t Layer(const void* body)
{
    return HavokEntity_FilterInfo(body) & kLayerMask;
}

bool OnWorker()
{
    return ThreadRegistry_GetSlot(platform::CurrentThreadId()) == kHavokWorkerSlot;
}

void* RootEntity(const HavokCdBody* body)
{
    while (const HavokCdBody* const parent = HavokCdBody_Parent(body))
        body = parent;
    return HavokCollidable_Entity(body);
}

// The body's velocity at a point.
Vec4 VelocityAt(const void* body, const Vec4& point)
{
    const Vec4 arm = Sub(point, HavokEntity_CenterOfMass(body));
    return Add(Vec3_Cross(HavokRigidBody_AngularVelocity(body), arm), HavokRigidBody_LinearVelocity(body));
}

// Within kSamePoint on each axis.
bool SamePoint(const Vec4& a, const Vec4& b)
{
    return std::fabs(a.x - b.x) <= kSamePoint && std::fabs(a.y - b.y) <= kSamePoint &&
           std::fabs(a.z - b.z) <= kSamePoint;
}

// Empties an inline array without freeing it.
void Clear(InlineArray* array)
{
    array->count = 0;
    array->end = array->data;
}

template <typename Record, typename Predicate>
void RemoveRecordsIf(InlineArray* array, Predicate matches)
{
    Record* end = InlineArray_End<Record>(*array);
    for (Record* record = InlineArray_Begin<Record>(*array); record < end; ++record)
    {
        if (matches(*record))
        {
            InlineArray_RemoveUnordered(array, record);
            --record;
            --end;
        }
    }
}

// The flags of a contact that the other body's own collision info gives.
uint32_t InfoFlags(const CollisionInfo* info)
{
    uint32_t flags = 0;
    if (info->flags & 1)
        flags |= 0x400;
    if (info->flags & 2)
        flags |= 0x800;
    if (info->flags & 4)
        flags |= 0x1000;
    if (info->flags & 8)
        flags |= 0x2000;
    return flags;
}

// What both kinds of record fill the same way, before their own flags.
void FillContact(CollisionContact* contact, void* body, const Vec4& point, const Vec4& normal, const Vec4& velocity,
                 const Vec4& otherVelocity, void* other, uint32_t key, uint32_t otherKey)
{
    contact->body = body;
    contact->otherEntity = HavokEntity_UserData(other);
    contact->otherBody = other;
    contact->point = Xyz(point);
    contact->normal = Xyz(normal);
    contact->velocity = Xyz(velocity);
    contact->otherVelocity = Xyz(otherVelocity);
    contact->otherPart = HavokEntity_GetPartForShapeKey(other, static_cast<int32_t>(otherKey));
    contact->part = HavokEntity_GetPartForShapeKey(body, static_cast<int32_t>(key));
    contact->shapeKey = static_cast<int32_t>(key);
    contact->otherShapeKey = static_cast<int32_t>(otherKey);
}

// Flags 1 and 0x400000 for an other body that can't move.
uint32_t MotionFlags(CollisionInfo* info, const void* other)
{
    if (!Unmovable(other))
        return 0;
    info->flags |= 0x40;
    return HavokEntity_MotionType(other) == kMotionFixed ? 0x400001 : 1;
}

// The rest of a contact both kinds of record share, then its CollisionContactRecord.
void FinishContact(CollisionInfo* info, CollisionContact* contact, uint32_t contactFlags, uint32_t flags)
{
    auto* const other = static_cast<Entity*>(contact->otherEntity);
    if (flags & 0x100)
    {
        contact->otherLocalPoint = TransformPoint(contact->point, Matrix_Inverse(HavokRigidBody_GetTransformNow(contact->otherBody)));
        contact->localPoint = TransformPoint(contact->point, Matrix_Inverse(HavokRigidBody_GetTransformNow(contact->body)));
    }
    if ((other->bodyFlags & 0x40) && (flags & 0x20))
    {
        BreakOffPartsRegistry* const parts = other->world->physics.breakOffParts;
        const intptr_t index = hkMap_getWithDefault(&parts->breakableOfBody, reinterpret_cast<uintptr_t>(contact->otherBody), -1);
        if (index != -1 &&
            hkMap_getWithDefault(&parts->breakables[index].partOfShapeKey, static_cast<uint32_t>(contact->otherShapeKey), -1) != -1)
            contactFlags |= 0x100;
    }
    if ((other->bodyFlags & 0x800) && (flags & 0x40) && HavokEntity_HasProperty(contact->otherBody, kPropertyHinged))
        contactFlags |= 0x80000;
    contact->flags = contactFlags;

    auto* const record = static_cast<CollisionContactRecord*>(InlineArray_Push(&info->records));
    *record = CollisionContactRecord{};
    record->flags = contact->flags;
    record->approachSpeed = contact->approachSpeed;
    record->otherEntity = contact->otherEntity;
}
} // namespace

// 0x822A54C8
CollisionInfoListener::CollisionInfoListener(int32_t takesEveryContact, Entity* pushedEntity)
    : workerPending{}, isWorkerPendingConfirmed(0), mainPending{}, isMainPendingConfirmed(0), rejected(nullptr), scalesMass(0), inverseMassScale(1.0f), otherInverseMassScale(1.0f),
      hasPushedEntity(pushedEntity != nullptr), pushedEntity(pushedEntity), minSpeed(0.2f), pointCount(0), fixedPointCount(0), takesEveryContact(takesEveryContact)
{
    RecursiveLock_Reset(&lock);
    InlineArray_Init(&workerImpacts, sizeof(ListenerImpactRecord), 0, 0);
    InlineArray_Init(&mainImpacts, sizeof(ListenerImpactRecord), 0, 0);
    InlineArray_Init(&workerContacts, sizeof(ListenerContactRecord), 0, 0);
    InlineArray_Init(&mainContacts, sizeof(ListenerContactRecord), 0, 0);
}

CollisionInfoListener::~CollisionInfoListener()
{
    InlineArray_Free(&workerImpacts);
    InlineArray_Free(&mainImpacts);
    InlineArray_Free(&workerContacts);
    InlineArray_Free(&mainContacts);
    RecursiveLock_Enter(&lock, 0, platform::CurrentThreadId() + 1);
    if (platform::Event* const event = lock.event.load())
    {
        platform::DestroyEvent(event);
        lock.event.store(nullptr);
    }
}

// 0x822A55F8
void CollisionInfoListener::Destroy(int32_t flags)
{
    if (flags & 1)
        delete this;
    else
        this->~CollisionInfoListener();
}

// 0x822A56C8. Counts the point, rejects it when its body is one to ignore, has the solver treat the bodies as lighter
// or heavier, and keeps it for contactPointConfirmedCallback to confirm while there's room.
void CollisionInfoListener::contactPointAddedCallback(HavokContactPointAddedEvent* event)
{
    void* const bodyA = RootEntity(event->bodyA);
    const bool isA = event->callbackBody == bodyA;
    void* const own = isA ? bodyA : RootEntity(event->bodyB);
    void* const other = RootEntity(isA ? event->bodyB : event->bodyA);
    if (event->type)
    {
        ++pointCount;
        if (other && HavokEntity_MotionType(other) == kMotionFixed)
            ++fixedPointCount;
    }

    const auto isOther = [other](const void* ignored) {
        return ignored == other || ignored == HavokEntity_UserData(other);
    };
    if ((rejected && isOther(rejected)) || std::any_of(moreRejected.begin(), moreRejected.end(), isOther))
    {
        event->isRejected = 1;
        return;
    }

    if (scalesMass)
    {
        constexpr uint32_t kLayerRidden = 20;
        if (Layer(other) == kLayerRidden || HavokEntity_HasProperty(other, kPropertyShapeTable))
            ConstraintModifier_SetMassChange(event->constraint, own, other, event->collisionOutput, inverseMassScale, otherInverseMassScale);
    }
    else if (hasPushedEntity && (other == pushedEntity || HavokEntity_UserData(other) == pushedEntity))
    {
        ConstraintModifier_SetMassChange(event->constraint, own, other, event->collisionOutput, 1.0f, 0.01f);
    }

    if (event->type || !HavokEntity_UserData(other))
        return;
    const bool worker = OnWorker();
    if (worker ? isWorkerPendingConfirmed : isMainPendingConfirmed)
        return;
    ListenerImpactRecord& record = worker ? workerPending : mainPending;
    record.otherBody = other;
    record.point = event->contactPoint->position;
    record.normal = isA ? event->contactPoint->normal : Negate(event->contactPoint->normal);
    record.restitution = static_cast<float>(event->properties->restitution) * kRestitutionScale;
    record.approachSpeed = event->separatingSpeed;
    record.shapeKey = HavokContact_ShapeKey(event->constraint, event->properties, own);
    record.otherShapeKey = HavokContact_ShapeKey(event->constraint, event->properties, other);
    record.otherVelocity = VelocityAt(other, record.point);
    record.velocity = VelocityAt(own, record.point);
}

// 0x822A5D20. Records a point whose bodies meet faster than minSpeed, or marks the one kept above as confirmed.
void CollisionInfoListener::contactPointConfirmedCallback(void* message)
{
    const auto* const event = static_cast<const HavokContactPointConfirmedEvent*>(message);
    if (!(event->separatingSpeed < -minSpeed))
        return;
    void* const own = event->callbackBody;
    const bool isA = own == HavokCollidable_Entity(event->bodyA);
    void* const other = HavokCollidable_Entity(isA ? event->bodyB : event->bodyA);
    InlineArray* const records = OnWorker() ? &workerImpacts : &mainImpacts;
    if (!HavokEntity_UserData(other))
        return;

    if (event->type)
    {
        if (records->count >= kMaxRecords)
            return;
        const float speed = std::fabs(event->separatingSpeed);
        for (const ListenerImpactRecord* it = InlineArray_Begin<ListenerImpactRecord>(*records);
             it < InlineArray_End<ListenerImpactRecord>(*records); ++it)
        {
            if (it->otherBody == other && speed < it->approachSpeed)
                return;
        }
        auto* const record = static_cast<ListenerImpactRecord*>(InlineArray_Push(records));
        record->otherBody = other;
        record->point = event->contactPoint->position;
        record->normal = isA ? event->contactPoint->normal : Negate(event->contactPoint->normal);
        record->restitution = static_cast<float>(event->properties->restitution) * kRestitutionScale;
        record->approachSpeed = speed;
        record->otherVelocity = VelocityAt(other, record->point);
        record->velocity = VelocityAt(own, record->point);
        void* const constraint = HavokContact_GetConstraint(event);
        record->shapeKey = HavokContact_ShapeKey(constraint, event->properties, own);
        record->otherShapeKey = HavokContact_ShapeKey(constraint, event->properties, other);
        return;
    }

    if (workerPending.otherBody == other && SamePoint(workerPending.point, event->contactPoint->position))
    {
        isWorkerPendingConfirmed = 1;
    }
    else if (mainPending.otherBody == other && SamePoint(mainPending.point, event->contactPoint->position))
    {
        isMainPendingConfirmed = 1;
    }
    else
    {
        workerPending.otherBody = nullptr;
        isWorkerPendingConfirmed = 0;
        mainPending.otherBody = nullptr;
        isMainPendingConfirmed = 0;
    }
}

// 0x822A5C58. Counts a removed point down.
void CollisionInfoListener::contactPointRemovedCallback(void* message)
{
    constexpr uint16_t kNoPoint = 0xFFFF;
    const auto* const event = static_cast<const HavokContactPointRemovedEvent*>(message);
    if (event->contactPointId == kNoPoint)
        return;
    void* const other = event->callbackBody == event->bodyA ? event->bodyB : event->bodyA;
    if (other && HavokEntity_MotionType(other) == kMotionFixed)
        fixedPointCount = std::max(fixedPointCount - 1, 0);
    pointCount = std::max(pointCount - 1, 0);
}

// 0x822A6108. Records up to four of the step's points with a body, one once its own body is slow.
void CollisionInfoListener::contactProcessCallback(void* message)
{
    const auto* const event = static_cast<const HavokContactProcessEvent*>(message);
    void* const own = event->callbackBody;
    InlineArray* const records = OnWorker() ? &workerContacts : &mainContacts;
    const bool isA = HavokCollidable_Entity(event->collidableA) == own;
    void* const other = HavokCollidable_Entity(isA ? event->collidableB : event->collidableA);
    if (!HavokEntity_UserData(other))
        return;
    if (!takesEveryContact)
    {
        for (const ListenerContactRecord* it = InlineArray_Begin<ListenerContactRecord>(*records);
             it < InlineArray_End<ListenerContactRecord>(*records); ++it)
        {
            if (it->otherBody == other)
                return;
        }
    }

    int32_t count = 1;
    const Vec4 linear = HavokRigidBody_LinearVelocity(own);
    const Vec4 angular = HavokRigidBody_AngularVelocity(own);
    if (takesEveryContact || Dot3(linear, linear) > kSlowSquared || Dot3(angular, angular) > kSlowSquared)
        count = std::min(static_cast<int32_t>(event->contacts->pointsEnd - event->contacts->points), kMaxPointsPerStep);
    if (records->count + count >= kMaxRecords)
        count = kMaxRecords - records->count;
    for (int32_t i = 0; i < count; ++i)
    {
        const HavokContactPoint& point = event->contacts->points[i].contactPoint;
        auto* const record = static_cast<ListenerContactRecord*>(InlineArray_Push(records));
        record->otherBody = other;
        record->shapeKey = HavokContact_ShapeKey(event->contactConstraint, event->pointProperties[i], own);
        record->otherShapeKey = HavokContact_ShapeKey(event->contactConstraint, event->pointProperties[i], other);
        record->normal = isA ? point.normal : Negate(point.normal);
        record->point = point.position;
        record->otherVelocity = VelocityAt(other, point.position);
        record->velocity = VelocityAt(own, point.position);
    }
}

// 0x822A6480
void CollisionInfoListener_AddUnique(CollisionInfoListener* listener, void* body)
{
    if (std::find(listener->moreRejected.begin(), listener->moreRejected.end(), body) == listener->moreRejected.end())
        listener->moreRejected.push_back(body);
}

// 0x822A1ED8
void CollisionInfoListener_ForgetEntity(CollisionInfoListener* listener, const Entity* entity)
{
    const auto ofEntity = [entity](const auto& record) { return HavokEntity_UserData(record.otherBody) == entity; };
    if (listener->workerPending.otherBody && ofEntity(listener->workerPending))
    {
        listener->workerPending.otherBody = nullptr;
        listener->isWorkerPendingConfirmed = 0;
    }
    if (listener->mainPending.otherBody && ofEntity(listener->mainPending))
    {
        listener->mainPending.otherBody = nullptr;
        listener->isMainPendingConfirmed = 0;
    }
    RemoveRecordsIf<ListenerImpactRecord>(&listener->workerImpacts, ofEntity);
    RemoveRecordsIf<ListenerImpactRecord>(&listener->mainImpacts, ofEntity);
    RemoveRecordsIf<ListenerContactRecord>(&listener->workerContacts, ofEntity);
    RemoveRecordsIf<ListenerContactRecord>(&listener->mainContacts, ofEntity);
}

// 0x822A21D0
void CollisionInfoListener_ForgetBrokenOffParts(CollisionInfoListener* listener, const void* body,
                                          const BrokenOffPart* begin,
                                          const BrokenOffPart* end)
{
    for (const BrokenOffPart* it = begin; it < end; ++it)
    {
        const uint32_t key = static_cast<uint32_t>(it->shapeKey);
        if (body == it->body)
        {
            if (listener->isWorkerPendingConfirmed && listener->workerPending.otherBody && listener->workerPending.shapeKey == key)
            {
                listener->isWorkerPendingConfirmed = 0;
                listener->workerPending.otherBody = nullptr;
            }
            if (listener->isMainPendingConfirmed && listener->mainPending.otherBody && listener->mainPending.shapeKey == key)
            {
                listener->isMainPendingConfirmed = 0;
                listener->mainPending.otherBody = nullptr;
            }
            const auto atKey96 = [key](const ListenerImpactRecord& record) { return record.shapeKey == key; };
            const auto atKey80 = [key](const ListenerContactRecord& record) { return record.shapeKey == key; };
            RemoveRecordsIf<ListenerImpactRecord>(&listener->workerImpacts, atKey96);
            RemoveRecordsIf<ListenerImpactRecord>(&listener->mainImpacts, atKey96);
            RemoveRecordsIf<ListenerContactRecord>(&listener->workerContacts, atKey80);
            RemoveRecordsIf<ListenerContactRecord>(&listener->mainContacts, atKey80);
            continue;
        }
        const void* const other = it->body;
        const auto matches96 = [other, key](const ListenerImpactRecord& record) {
            return record.otherBody == other && record.otherShapeKey == key;
        };
        const auto matches80 = [other, key](const ListenerContactRecord& record) {
            return record.otherBody == other && record.otherShapeKey == key;
        };
        if (listener->workerPending.otherBody && matches96(listener->workerPending))
        {
            listener->isWorkerPendingConfirmed = 0;
            listener->workerPending.otherBody = nullptr;
        }
        if (listener->mainPending.otherBody && matches96(listener->mainPending))
        {
            listener->isMainPendingConfirmed = 0;
            listener->mainPending.otherBody = nullptr;
        }
        RemoveRecordsIf<ListenerImpactRecord>(&listener->workerImpacts, matches96);
        RemoveRecordsIf<ListenerImpactRecord>(&listener->mainImpacts, matches96);
        RemoveRecordsIf<ListenerContactRecord>(&listener->workerContacts, matches80);
        RemoveRecordsIf<ListenerContactRecord>(&listener->mainContacts, matches80);
    }
}

// 0x822A0600
void Entity_ForgetContactsWith(Entity* entity, const Entity* other)
{
    if (!(entity->collisionFlags & 1))
        return;
    CollisionInfo* const info = &entity->collisionInfo;
    CollisionContact* end = InlineArray_End<CollisionContact>(info->contacts);
    for (CollisionContact* contact = InlineArray_Begin<CollisionContact>(info->contacts); contact < end; ++contact)
    {
        if (contact->otherEntity != other)
            continue;
        const ptrdiff_t index = contact - InlineArray_Begin<CollisionContact>(info->contacts);
        InlineArray_RemoveUnordered(&info->records, InlineArray_Begin<CollisionContactRecord>(info->records) + index);
        InlineArray_RemoveUnordered(&info->contacts, contact);
        --contact;
        --end;
    }
    for (EntityBodyListener* it = InlineArray_Begin<EntityBodyListener>(entity->bodyListeners);
         it < InlineArray_End<EntityBodyListener>(entity->bodyListeners); ++it)
        CollisionInfoListener_ForgetEntity(it->listener, other);
}

// 0x82216D88
void CollisionInfo_CollectContacts(CollisionInfo* info, void* body, CollisionInfoListener* listener, uint32_t flags)
{
    s_transformBody = nullptr;
    s_triangleShapeKey = kNoShapeKey;
    info->flags &= ~0x40u;
    if (!listener)
        listener = info->listener;
    InlineArray* const contacts = &info->contacts;
    if (listener->isWorkerPendingConfirmed)
        CollisionInfo_AddNewContact(info, contacts, body, &listener->workerPending, flags);
    listener->isWorkerPendingConfirmed = 0;
    if (listener->isMainPendingConfirmed)
        CollisionInfo_AddNewContact(info, contacts, body, &listener->mainPending, flags);
    listener->isMainPendingConfirmed = 0;
    for (const InlineArray* records : {&listener->workerImpacts, &listener->mainImpacts})
    {
        if (contacts->count >= kMaxContacts)
            continue;
        const ListenerImpactRecord* const end = InlineArray_End<ListenerImpactRecord>(*records);
        for (const ListenerImpactRecord* it = InlineArray_Begin<ListenerImpactRecord>(*records); it < end; ++it)
            CollisionInfo_AddNewContact(info, contacts, body, it, flags);
    }
    for (const InlineArray* records : {&listener->workerContacts, &listener->mainContacts})
    {
        if (contacts->count >= kMaxContacts)
            continue;
        const ListenerContactRecord* const end = InlineArray_End<ListenerContactRecord>(*records);
        for (const ListenerContactRecord* it = InlineArray_Begin<ListenerContactRecord>(*records); it < end; ++it)
            CollisionInfo_AddLastingContact(info, contacts, body, it, flags);
    }
    Clear(&listener->workerImpacts);
    Clear(&listener->mainImpacts);
    Clear(&listener->workerContacts);
    Clear(&listener->mainContacts);
    info->angularVelocity = HavokRigidBody_AngularVelocity(body);
    info->position = HavokEntity_Position(body);
    info->rotation = HavokRigidBody_Rotation(body);
}

// 0x822A11D0. A new contact; none while there are 32 or both bodies are slow there.
void CollisionInfo_AddNewContact(CollisionInfo* info, InlineArray* contacts, void* body, const ListenerImpactRecord* record,
                          uint32_t flags)
{
    constexpr uint32_t kLayerCharacter = 5;
    constexpr uint32_t kLayerVehicle = 7;
    constexpr uint32_t kLayerProjectile = 12;
    void* const other = record->otherBody;
    auto* const entity = static_cast<Entity*>(HavokEntity_UserData(other));
    if (contacts->count >= kMaxContacts)
        return;
    if (Dot3(record->otherVelocity, record->otherVelocity) < kSlowSquared && Dot3(record->velocity, record->velocity) < kSlowSquared)
        return;
    if (!HavokEntity_World(other))
        return;

    auto* const contact = static_cast<CollisionContact*>(InlineArray_Push(contacts));
    FillContact(contact, body, record->point, record->normal, record->velocity, record->otherVelocity, other, record->shapeKey,
                record->otherShapeKey);
    contact->approachSpeed = std::fabs(record->approachSpeed);
    contact->impulse = CollisionContact_GetImpulse(contact, record->restitution);
    contact->otherInfo = Entity_GetBodyCollisionInfo(entity, other);
    contact->damageRow = Entity_GetDamageRow(entity, body, Caff_Pointer(contact->otherPart), contact->otherInfo);
    contact->damageScale = entity->collisionInfo.damageScale;
    uint32_t contactFlags = 0x800000 | InfoFlags(contact->otherInfo);
    CollisionInfo_GetSurfaceAtShapeKey(contact->otherInfo, entity, other, contact->otherPart, record->otherShapeKey, &contact->otherSurface,
                           &contact->otherSurfaceFlags, contact->point);
    if ((flags & 0x80) && HavokRigidBody_GetMeshTriangle(other, record->otherShapeKey, contact->triangle))
        contactFlags |= 0x20;
    contactFlags |= MotionFlags(info, other);
    const uint32_t layer = Layer(other);
    if (layer == kLayerProjectile)
        contactFlags |= 0x10;
    else if (layer == kLayerCharacter)
        contactFlags |= 8;
    else if (layer == kLayerVehicle && HavokEntity_HasProperty(other, kPropertyDrivenFast))
        contactFlags |= 0x80;
    FinishContact(info, contact, contactFlags, flags);
}

// 0x822A16E0. A contact that goes on, with no impulse; none while there are 32.
void CollisionInfo_AddLastingContact(CollisionInfo* info, InlineArray* contacts, void* body,
                                   const ListenerContactRecord* record, uint32_t flags)
{
    constexpr uint32_t kLayerCharacter = 5;
    void* const other = record->otherBody;
    auto* const entity = static_cast<Entity*>(HavokEntity_UserData(other));
    if (contacts->count >= kMaxContacts || !HavokEntity_World(other))
        return;

    auto* const contact = static_cast<CollisionContact*>(InlineArray_Push(contacts));
    FillContact(contact, body, record->point, record->normal, record->velocity, record->otherVelocity, other, record->shapeKey,
                record->otherShapeKey);
    contact->impulse = 0.0f;
    contact->approachSpeed = 0.0f;
    contact->damageRow = kNoContactId;
    contact->damageScale = entity->collisionInfo.damageScale;
    contact->otherInfo = Entity_GetBodyCollisionInfo(entity, other);
    uint32_t contactFlags = 0x800004 | InfoFlags(contact->otherInfo);
    CollisionInfo_GetSurfaceAtShapeKey(contact->otherInfo, entity, other, contact->otherPart, record->otherShapeKey, &contact->otherSurface,
                           &contact->otherSurfaceFlags, contact->point);
    if ((flags & 0x80) && HavokRigidBody_GetMeshTriangle(other, record->otherShapeKey, contact->triangle))
        contactFlags |= 0x20;
    contactFlags |= MotionFlags(info, other);
    if (Layer(other) == kLayerCharacter)
        contactFlags |= 8;
    FinishContact(info, contact, contactFlags, flags);
}

// 0x822A1B38
float CollisionContact_GetImpulse(const CollisionContact* contact, float restitution)
{
    const bool otherUnmovable = Unmovable(contact->otherBody);
    const bool ownUnmovable = Unmovable(contact->body);
    float otherMass = hkpRigidBody_getMass(HavokEntity_Motion(contact->otherBody));
    float mass = hkpRigidBody_getMass(HavokEntity_Motion(contact->body));
    if (otherUnmovable)
        otherMass = kFixedMass;
    if (mass == 0.0f)
        mass = otherMass;
    float scale = 1.0f;
    if (!(static_cast<const Entity*>(contact->otherEntity)->collisionFlags & 0x10))
        scale = std::clamp(otherMass / mass, kLeastImpulse, 1.0f);
    if (!otherUnmovable && !ownUnmovable)
    {
        // How far each body's motion there points along the line between them.
        const Vec4 between = Sub(HavokEntity_Position(contact->body), HavokEntity_Position(contact->otherBody));
        float own = 0.0f;
        float other = 0.0f;
        if (Dot3(contact->velocity, contact->velocity) > kSamePoint)
            own = std::fabs(Dot3(between, Vec3_Normalize(contact->velocity)));
        if (Dot3(contact->otherVelocity, contact->otherVelocity) > kSamePoint)
            other = std::fabs(Dot3(between, Vec3_Normalize(contact->otherVelocity)));
        if (own > other)
            scale *= 1.0f - std::clamp(own - other, 0.0f, 1.0f) * 0.5f;
    }
    if (restitution > 0.5f)
        scale *= std::clamp(1.0f - restitution + 0.5f, kLeastImpulse, 1.0f);
    const float impulse = std::fabs(contact->approachSpeed) * scale;
    return impulse < kLeastImpulse ? 0.0f : impulse;
}

// 0x822A1DC0
void CollisionInfo_GetSurfaceAtShapeKey(CollisionInfo* info, Entity* entity, void* body, uint32_t part, uint32_t key,
                            uint8_t* surface, int32_t* flags, const Vec4& point)
{
    constexpr int32_t kShapeTree = 11;
    constexpr int32_t kShapeMesh = 15;
    const HavokMeshMaterial* material = nullptr;
    if (key != kNoShapeKey && body)
    {
        const void* const shape = HavokEntity_Shape(body);
        if (HavokShape_Type(shape) == kShapeTree)
        {
            const void* const child = HavokShape_MoppCollection(shape);
            if (HavokShape_Type(child) == kShapeMesh)
                material = hkpExtendedMeshShape_getMeshMaterial(child, key);
        }
    }
    *surface = material ? material->surface : 0;
    *flags = material ? static_cast<int32_t>(material->flags) : 0;
    if (*surface)
        return;
    if (!(info->flags & 0x10))
    {
        *surface = info->surface;
        return;
    }
    const int32_t sound = PhysicsAudio_FindSoundAtPoint(entity, &info->sounds, reinterpret_cast<Object*>(Caff_Pointer(part)),
                                             info->position, info->rotation, point);
    if (sound != -1)
        *surface = static_cast<uint8_t>(reinterpret_cast<const PhysicsSound*>(g_physicsSounds)[sound].surfaceType);
}

// 0x822A2518. Keeps the last body's transform and the last triangle for the next call.
bool HavokRigidBody_GetMeshTriangle(void* body, uint32_t key, Vec4* corners)
{
    constexpr int32_t kShapeTree = 11;
    constexpr int32_t kShapeTriangle = 4;
    constexpr size_t kShapeBuffer = 512;
    if (s_transformBody != body)
    {
        HavokRigidBody_GetCurrentTransform(&s_bodyTransform, body);
        s_transformBody = body;
    }
    if (key == kNoShapeKey)
        return false;
    if (s_triangleShapeKey == key)
    {
        std::copy(s_triangleCorners, s_triangleCorners + 3, corners);
        return true;
    }
    const void* const shape = HavokEntity_Shape(body);
    if (HavokShape_Type(shape) != kShapeTree)
        return false;
    alignas(16) uint8_t buffer[kShapeBuffer];
    const void* const child =
        HavokShapeContainer_ChildShape(HavokShape_Container(HavokShape_MoppCollection(shape)), key, buffer);
    if (HavokShape_Type(child) != kShapeTriangle)
        return false;
    const Vec4* const vertices = HavokTriangleShape_Vertices(child);
    for (int i = 0; i < 3; ++i)
        hkVector4_setTransformedPos(&corners[i], &s_bodyTransform, &vertices[i]);
    s_triangleShapeKey = key;
    std::copy(corners, corners + 3, s_triangleCorners);
    return true;
}

// 0x82217130
Matrix44 HavokRigidBody_GetTransformNow(void* body)
{
    Matrix44 transform;
    hkpMotion_approxTransformAt(HavokEntity_Motion(body), hkpWorld_GetCurrentTime(HavokEntity_World(body)), &transform);
    Matrix44 out;
    Transform_CopyOutSetHomogeneousW(&transform, &out);
    return out;
}
