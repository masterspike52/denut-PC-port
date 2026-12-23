#include "game/entity_phantom.h"

#include <cmath>

#include "core/thread_context.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/render_spatial.h"
#include "game/world_step.h"
#include "game/worlds.h"
#include "libraries/havok.h"

namespace
{
constexpr Vec4 kUnitX{1.0f, 0.0f, 0.0f, 0.0f}; // v73
constexpr Vec4 kUnitY{0.0f, 1.0f, 0.0f, 0.0f}; // v72
constexpr Vec4 kUnitZ{0.0f, 0.0f, 1.0f, 0.0f}; // v71

const EntityBones* BoneSlot(const Entity* entity)
{
    if (!entity->world || !entity->model)
        return nullptr;
    return static_cast<const EntityBones*>(
        reinterpret_cast<const ModelInstance*>(entity->model)->boneSlots[entity->world->frameIndex]);
}

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 Scale(const Vec4& v, float scale)
{
    return Vec4{v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}

// The radius of the entity's bounding sphere in the world.
float WorldRadius(const Entity* entity)
{
    return entity->modelScale * entity->sphereRadius * entity->scaleZ;
}
} // namespace

// 0x823A73C0
void Common_util_823A73C0(EntityPhantom* phantom, Entity* entity, float length, float radius,
                          const EntityAudioPoint10* point, const Vec4* offset, int32_t skipsRopeHeld, uint32_t filterInfo)
{
    if (phantom->isSetUp)
        return;
    phantom->radius = radius;
    phantom->sizeY = length;
    phantom->skipsRopeHeld = skipsRopeHeld;
    phantom->shape = kEntityPhantomCylinder;
    phantom->entity = entity;
    phantom->modelPoint = point;
    phantom->filterInfo = filterInfo;
    phantom->accepts = nullptr;
    phantom->hasOwnPosition = 0;
    phantom->hasOwnAngles = 0;
    phantom->skipsNextUpdate = 1;
    phantom->takesChildren = 0;
    if (offset)
        phantom->offset = *offset;
    Common_shared_823A7698(phantom);
    phantom->isSetUp = 1;
}

// 0x823A7450
void Common_util_823A7450(EntityPhantom* phantom, Entity* entity, float x, float y, float z, const Vec4* offset,
                          const float* angles, int32_t skipsRopeHeld, uint32_t filterInfo)
{
    if (phantom->isSetUp)
        return;
    phantom->sizeX = x;
    phantom->entity = entity;
    phantom->sizeY = y;
    phantom->shape = kEntityPhantomBox;
    phantom->sizeZ = z;
    phantom->modelPoint = nullptr;
    phantom->skipsRopeHeld = skipsRopeHeld;
    phantom->filterInfo = filterInfo;
    phantom->accepts = nullptr;
    phantom->hasOwnPosition = 0;
    phantom->hasOwnAngles = 0;
    phantom->takesChildren = 0;
    if (offset)
        phantom->offset = *offset;
    if (angles)
        Vector3_Set(phantom->angles, angles[0], angles[1], angles[2]);
    Common_shared_823A7698(phantom);
    phantom->isSetUp = 1;
}

// 0x823A7500
void Common_util_823A7500(EntityPhantom* phantom)
{
    constexpr int32_t kPhantomSize = sizeof(HavokAabbPhantom); // 0xD0 on the Xbox
    constexpr int32_t kPhantomMemoryClass = 49;
    if (!phantom->phantom)
    {
        Common_shared_823A7898(phantom, &phantom->box[0], &phantom->box[1]);
        void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kPhantomSize, kPhantomMemoryClass);
        static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = kPhantomSize;
        phantom->phantom = hkpAabbPhantom_ctor(memory, phantom->box, phantom->filterInfo);
        hkpWorld_AddPhantom(t_threadContext.world, phantom->phantom);
    }
    Common_util_821F4F80(phantom, nullptr, nullptr);
}

// 0x823A75A0
void Common_util_823A75A0(EntityPhantom* phantom)
{
    if (!phantom->isSetUp)
        return;
    if (phantom->phantom)
    {
        hkpWorld_RemovePhantom(t_threadContext.world, phantom->phantom);
        hkReferencedObject_removeReference(phantom->phantom);
        phantom->phantom = nullptr;
    }
    InlineArray_Free(&phantom->entities);
    InlineArray_Free(&phantom->takenTags);
    phantom->isSetUp = 0;
    phantom->entity = nullptr;
}

// 0x823A7620
bool Common_util_823A7620(EntityPhantom* phantom, const void* entity)
{
    if (!phantom->isSetUp)
        return false;
    Entity** const end = InlineArray_End<Entity*>(phantom->entities);
    for (Entity** entry = InlineArray_Begin<Entity*>(phantom->entities); entry < end; ++entry)
    {
        if (*entry == entity)
        {
            InlineArray_Remove_822ED9F0(&phantom->entities, entry);
            return true;
        }
    }
    return false;
}

// 0x823A7698
void Common_shared_823A7698(EntityPhantom* phantom)
{
    if (!phantom->entities.data)
        InlineArray_Init(&phantom->entities, sizeof(Entity*), 0, 0); // 4 bytes on the Xbox
    if (!phantom->takenTags.data)
        InlineArray_Init(&phantom->takenTags, sizeof(int32_t), 0, 0);
}

// 0x821F4F80
void Common_util_821F4F80(EntityPhantom* phantom, const Vec4* position, const float* angles)
{
    if (!phantom->isSetUp || !phantom->phantom || !HavokPhantom_World(phantom->phantom))
        return;
    if (phantom->skipsNextUpdate)
    {
        phantom->skipsNextUpdate = 0;
        return;
    }
    if (position)
    {
        phantom->hasOwnPosition = 1;
        phantom->ownPosition = *position;
    }
    if (angles)
    {
        phantom->hasOwnAngles = 1;
        Vector3_Set(phantom->ownAngles, angles[0], angles[1], angles[2]);
    }
    Common_shared_823A7898(phantom, &phantom->box[0], &phantom->box[1]);
    hkpAabbPhantom_SetAabb(static_cast<HavokAabbPhantom*>(phantom->phantom), phantom->box);
    Common_util_helper_8221D6D8(phantom);
}

// 0x8221D6D8. Fills its list from what the hkpAabbPhantom overlaps.
void Common_util_helper_8221D6D8(EntityPhantom* phantom)
{
    phantom->entities.count = 0;
    phantom->entities.end = phantom->entities.data;
    for (int32_t i = 0; i < HavokPhantom_OverlapCount(phantom->phantom); ++i)
    {
        auto* const entity = static_cast<Entity*>(HavokPhantom_OverlapUserData(phantom->phantom, i));
        Common_util_helper_823A7700(phantom, entity);
        if (!entity || !phantom->takesChildren)
            continue;
        for (EntityNode* node = entity->node.firstChild; node; node = node->nextSibling)
            Common_util_helper_823A7700(phantom, Entity_FromNode(node));
    }
}

// 0x823A7700
void Common_util_helper_823A7700(EntityPhantom* phantom, Entity* entity)
{
    if (!entity || !entity->world)
        return;
    Entity* const* const end = InlineArray_End<Entity*>(phantom->entities);
    for (Entity* const* entry = InlineArray_Begin<Entity*>(phantom->entities); entry < end; ++entry)
    {
        if (*entry == entity)
            return;
    }
    if (phantom->skipsRopeHeld && entity->ropeCount > 0)
        return;
    if (!Common_util_helper_823A77B0(phantom, entity))
        return;
    if (phantom->accepts && !phantom->accepts(entity))
        return;
    *static_cast<Entity**>(InlineArray_Push(&phantom->entities)) = entity;
}

// 0x823A77B0. Never its own entity, the world's avatar, one on hold or with a keyframed body.
bool Common_util_helper_823A77B0(const EntityPhantom* phantom, Entity* entity)
{
    constexpr uint8_t kMotionKeyframed = 6;
    if (!entity || entity == phantom->entity)
        return false;
    if (entity->rigidBody && (entity->fixedCount > 0 || HavokEntity_MotionType(entity->rigidBody) == kMotionKeyframed))
        return false;
    const GameWorld* const world = phantom->entity->world;
    if (!world || entity == world->background)
        return false;
    const int32_t* const tagsEnd = InlineArray_End<int32_t>(phantom->takenTags);
    const int32_t* tag = InlineArray_Begin<int32_t>(phantom->takenTags);
    if (tag != tagsEnd)
    {
        bool found = false;
        for (; tag < tagsEnd; ++tag)
            found = found || *tag == entity->tag;
        if (!found)
            return false;
    }
    return Common_util_helper_823A7BA0(phantom, entity);
}

// 0x823A7BA0. Goes by the entity's bounding sphere, or for a sphere by the larger of its capsuleHeight and
// capsuleRadius.
bool Common_util_helper_823A7BA0(const EntityPhantom* phantom, Entity* entity)
{
    const Vec4 place = EntityAvatarWorldOfSportDartboardPlatform_util_8221D7D0(phantom);
    float angles[3];
    EntityAvatarNuttyAcresCoconutCocoon_util(angles, phantom);
    switch (phantom->shape)
    {
    case kEntityPhantomCylinder:
    {
        const Vec4 axis = Scale(Vector3_RotateByEuler(angles, kUnitY), phantom->sizeY);
        return World_util_8221C380(entity->position, WorldRadius(entity), phantom->radius, std::fabs(phantom->sizeY),
                                   place, axis);
    }
    case kEntityPhantomBox:
    {
        const Vec4 max{phantom->sizeX * 0.5f, phantom->sizeY * 0.5f, phantom->sizeZ * 0.5f, 0.0f};
        const Vec4 min{-max.x, -max.y, -max.z, -max.w};
        Vec4 centre;
        EntityAvatarWorldOfSportDartboardPlatform_util(phantom, entity, &centre);
        return Aabb_OverlapsSphere(&centre, WorldRadius(entity), &min, &max);
    }
    case kEntityPhantomSphere:
    {
        const float x = entity->position.x - place.x;
        const float y = entity->position.y - place.y;
        const float z = entity->position.z - place.z;
        const float a = entity->capsuleRadius * entity->scaleZ * entity->modelScale;
        const float b = entity->capsuleHeight * entity->scaleZ * entity->modelScale;
        const float reach = (a - b >= 0.0f ? a : b) + phantom->radius;
        return !(x * x + y * y + z * z > reach * reach);
    }
    default:
        return false;
    }
}

// 0x823A7898. The Xbox's result for any other shape comes from points it never sets.
void Common_shared_823A7898(const EntityPhantom* phantom, Vec4* min, Vec4* max)
{
    const Vec4 place = EntityAvatarWorldOfSportDartboardPlatform_util_8221D7D0(phantom);
    float angles[3];
    EntityAvatarNuttyAcresCoconutCocoon_util(angles, phantom);
    const Vec4 xAxis = Vector3_RotateByEuler(angles, kUnitX);
    const Vec4 yAxis = Vector3_RotateByEuler(angles, kUnitY);
    const Vec4 zAxis = Vector3_RotateByEuler(angles, kUnitZ);
    if (phantom->shape == kEntityPhantomSphere)
    {
        const float radius = phantom->radius;
        *min = Vec4{place.x - radius, place.y - radius, place.z - radius, 0.0f};
        *max = Vec4{place.x + radius, place.y + radius, place.z + radius, 0.0f};
        return;
    }

    float xReach = 0.0f;
    float yFrom = 0.0f;
    float yTo = 0.0f;
    float zReach = 0.0f;
    if (phantom->shape == kEntityPhantomCylinder)
    {
        xReach = phantom->radius;
        yTo = phantom->sizeY;
        zReach = phantom->radius;
    }
    else if (phantom->shape == kEntityPhantomBox)
    {
        xReach = phantom->sizeX * 0.5f;
        yTo = phantom->sizeY * 0.5f;
        yFrom = -yTo;
        zReach = phantom->sizeZ * 0.5f;
    }
    for (int32_t i = 0; i < 8; ++i)
    {
        Vec4 corner = Add(place, Scale(xAxis, i & 1 ? xReach : -xReach));
        corner = Add(corner, Scale(yAxis, i & 4 ? yTo : yFrom));
        corner = Add(corner, Scale(zAxis, i & 2 ? zReach : -zReach));
        if (i == 0)
        {
            *min = corner;
            *max = corner;
            continue;
        }
        *min = Vec4{std::fmin(min->x, corner.x), std::fmin(min->y, corner.y), std::fmin(min->z, corner.z),
                    std::fmin(min->w, corner.w)};
        *max = Vec4{std::fmax(max->x, corner.x), std::fmax(max->y, corner.y), std::fmax(max->z, corner.z),
                    std::fmax(max->w, corner.w)};
    }
}

// 0x8221D7D0
Vec4 EntityAvatarWorldOfSportDartboardPlatform_util_8221D7D0(const EntityPhantom* phantom)
{
    if (phantom->hasOwnPosition)
        return phantom->ownPosition;
    Entity* const entity = phantom->entity;
    if (phantom->modelPoint)
    {
        Vec4 place;
        Common_util_821EE470(phantom->modelPoint, &entity->transform, BoneSlot(entity), &place);
        return place;
    }
    float angles[3];
    Common_util_82217FD0(entity, angles);
    return Add(entity->position, Vector3_RotateByEuler(angles, phantom->offset));
}

// 0x8221FA08
float* EntityAvatarNuttyAcresCoconutCocoon_util(float* out, const EntityPhantom* phantom)
{
    if (phantom->hasOwnAngles)
        return Vector3_Set(out, phantom->ownAngles[0], phantom->ownAngles[1], phantom->ownAngles[2]);
    Entity* const entity = phantom->entity;
    float angles[3];
    if (phantom->modelPoint)
    {
        actorBody_util(phantom->modelPoint, &entity->transform, BoneSlot(entity), angles);
        return Vector3_Set(out, angles[0], angles[1], angles[2]);
    }
    Common_util_82217FD0(entity, angles);
    return Vector3_Set(out, phantom->angles[0] + angles[0], phantom->angles[1] + angles[1],
                       phantom->angles[2] + angles[2]);
}

// 0x8221D420
void EntityAvatarWorldOfSportDartboardPlatform_util(const EntityPhantom* phantom, const Entity* entity, Vec4* out)
{
    const Vec4 place = EntityAvatarWorldOfSportDartboardPlatform_util_8221D7D0(phantom);
    float angles[3];
    EntityAvatarNuttyAcresCoconutCocoon_util(angles, phantom);
    float sp;
    float cp;
    float sy;
    float cy;
    float sr;
    float cr;
    Math_SinCos(angles[0], &sp, &cp);
    Math_SinCos(angles[1], &sy, &cy);
    Math_SinCos(angles[2], &sr, &cr);
    const Matrix44 frame{{{sy * sp * sr + cr * cy, sr * cp, sr * cy * sp - cr * sy, 0.0f},
                          {cr * sy * sp - sr * cy, cr * cp, sr * sy + cr * cy * sp, 0.0f},
                          {sy * cp, -sp, cy * cp, 0.0f},
                          {place.x, place.y, place.z, 1.0f}}};
    const Matrix44 inverse = Matrix_Inverse(frame);
    const Vec4 offset = Vec3_TransformNormal(entity->position, inverse);
    *out = Add(offset, inverse.r[3]);
}
