#include "game/activation_table.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <vector>

#include "core/caff.h"
#include "core/inline_array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/jobs.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "core/thread_context.h"
#include "game/actuator.h"
#include "game/avatar_navigation.h"
#include "game/avatar_physics.h"
#include "game/body_actions.h"
#include "game/break_off_parts.h"
#include "game/collision_info.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/path_mesh.h"
#include "game/physics_sounds.h"
#include "game/physics_system.h"
#include "game/render_graph.h"
#include "game/worlds.h"

namespace
{
constexpr int32_t kActionMemoryClass = 41;
constexpr uint32_t kPropertyBreakablePart = 8193; // its value is a 1-based index into the activation table
constexpr uint32_t kPropertySpring = 8195;
constexpr uint32_t kSpringDoor = 8198;
constexpr uint32_t kSpringFlower = 8199;
constexpr uint32_t kPropertyBreaks = 8214;
constexpr uint32_t kPropertyStays = 8217;
constexpr uint32_t kPropertyHinged = 8223;
constexpr int32_t kConstraintHinge = 1;
constexpr int32_t kConstraintLimitedHinge = 2;
constexpr uint8_t kMotionKeyframed = 6;
constexpr uint8_t kMotionFixed = 7;
constexpr uint32_t kNoBone = 0xFFFF;
constexpr uint32_t kNoModelBone = 0xFF;
constexpr int kModelBonesSlot = 6;      // ModelChunks 0x18
constexpr int kModelPathShapeSlot = 17; // ModelChunks 0x44
constexpr uint32_t kInteractSoundSize = 72;
constexpr uint32_t kSoundNameSize = 64;

// An hkArray as the asset holds it.
struct PackedArray
{
    uint32_t elements; // 0x00, its data
    int32_t size;      // 0x04, its size
};

template <typename T>
const T* CaffAt(uint32_t address)
{
    return reinterpret_cast<const T*>(Caff_Pointer(address));
}

const HavokPhysicsChunk* PhysicsChunk(HavokAsset* asset)
{
    return static_cast<const HavokPhysicsChunk*>(HavokAsset_FindPhysicsChunk(asset));
}

const ModelChunks* AttachmentChunks(const ModelInstanceAttachment* attachment)
{
    if (!attachment || !attachment->instance->asset)
        return nullptr;
    return CaffAt<const ModelChunks>(attachment->instance->asset->parts);
}

bool ScriptIgnoresHandles()
{
    const LevelScript* const script = Level_CurrentScript();
    return script && script->isReplay;
}

template <typename T, typename... Args>
T* NewAction(Args&&... args)
{
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(T), kActionMemoryClass);
    T* const action = new (memory) T(args...);
    action->memSizeAndFlags = sizeof(T);
    return action;
}

// The transform without its scale, which the scale gets; the Xbox takes the rotation through a quaternion.
Matrix44 RemoveScale(const Matrix44& transform, Vec4* scale)
{
    float lengths[3];
    Matrix44 rows{};
    for (int i = 0; i < 3; ++i)
    {
        const Vec4& row = transform.r[i];
        lengths[i] = std::sqrt(row.x * row.x + row.y * row.y + row.z * row.z);
        const float inverse = 1.0f / lengths[i];
        rows.r[i] = Vec4{row.x * inverse, row.y * inverse, row.z * inverse, 0.0f};
    }
    rows.r[3] = Vec4{transform.r[3].x, transform.r[3].y, transform.r[3].z, 1.0f};
    *scale = Vec4{lengths[0], lengths[1], lengths[2], 0.0f};
    Vec4 rotation;
    hkQuaternion_setFromRotation(&rotation, &rows);
    hkRotation_setFromQuaternion(&rows, &rotation);
    return rows;
}

// Frees its hinges to turn all the way round, for their motors. fixed is set when one holds it to the world.
bool ScanConstraints(HavokReferencedObject* system, void* body, void* worldBody, bool* fixed)
{
    bool found = false;
    int32_t count = 0;
    void** const constraints = HavokPhysicsSystem_Constraints(system, &count);
    for (int32_t i = 0; i < count; ++i)
    {
        void* const bodyA = HavokConstraint_Entity(constraints[i], 0);
        void* const bodyB = HavokConstraint_Entity(constraints[i], 1);
        if (bodyA != body && bodyB != body)
            continue;
        void* const data = HavokConstraint_Data(constraints[i]);
        if (HavokConstraintData_Type(data) == kConstraintLimitedHinge && HavokLimitedHinge_HasMotor(data))
            HavokLimitedHinge_SetAngleLimits(data, -1.0e14f, 1.0e14f);
        found = true;
        if (bodyA == worldBody || bodyB == worldBody || !bodyA || !bodyB)
            *fixed = true;
    }
    return found;
}

void SetFilterInfo(void* body, bool fixed)
{
    constexpr uint32_t kScripted = 29;
    constexpr uint32_t kFixed = 1;
    constexpr uint32_t kFree = 2;
    constexpr uint32_t kHeld = 3;
    if (ScriptIgnoresHandles())
    {
        HavokEntity_SetFilterInfo(body, kScripted);
    }
    else if (HavokEntity_MotionType(body) == kMotionFixed)
    {
        HavokEntity_SetFilterInfo(body, kFixed);
    }
    else if (!fixed && HavokEntity_MotionType(body) != kMotionKeyframed)
    {
        HavokEntity_SetFilterInfo(body, kFree);
    }
    else
    {
        HavokEntity_SetFilterInfo(body, kHeld);
        hkpWorldObject_AddProperty(body, kPropertyStays, 1);
    }
}

// The bone "havokJoint_" and the end of the body's name give.
uint32_t FindBone(const ModelInstance* model, const char* name)
{
    if (const char* const last = std::strrchr(name, '|'))
        name = last + 1;
    static char joint[0x100]; // unk_82E2B9E8
    std::snprintf(joint, sizeof(joint), "havokJoint_%s", name);
    const auto* const skeleton = CaffAt<const Skeleton>(model->renderGraph->graph->skeleton);
    const RenderGraphProperty* property;
    if (!RenderGraphProperties_Find_thunk(CaffAt<const RenderGraphProperties>(skeleton->boneProperties), joint, 0, &property))
        return kNoBone;
    uint32_t bone;
    AnimPlayer_util_82A03910(property, &bone);
    return bone;
}

int32_t FindInteractSound(const char* name)
{
    for (uint32_t i = 0; i < g_interactSoundCount; ++i)
        if (String_CompareNoCase(name, reinterpret_cast<const char*>(g_interactSounds + i * kInteractSoundSize)) == 0)
            return static_cast<int32_t>(i);
    return -1;
}

// The springs the body's property asks for.
void AddSprings(void* world, void* body)
{
    const uint32_t kind = HavokEntity_PropertyValue(body, kPropertySpring);
    if (kind == kSpringDoor)
    {
        for (int32_t i = 0; i < hkpEntity_GetNumConstraints(body); ++i)
        {
            void* const constraint = hkpEntity_GetConstraint(body, i);
            const int32_t type = HavokConstraintData_Type(HavokConstraint_Data(constraint));
            if (type != kConstraintHinge && type != kConstraintLimitedHinge)
                continue;
            auto* const spring = NewAction<DoorSpringAction>(body, static_cast<HavokReferencedObject*>(constraint),
                                                          Vec4{0.0f, -1.0f, 0.0f, 0.0f});
            hkpWorld_AddAction(world, spring);
            HavokReferencedObject_RemoveReference(spring);
        }
    }
    else if (kind == kSpringFlower)
    {
        auto* const spring = NewAction<FlowerSpringAction>(body);
        hkpWorld_AddAction(world, spring);
        HavokReferencedObject_RemoveReference(spring);
    }
}
} // namespace

// 0x822AF040
void UsesStr_activation_table(Entity* entity, void* body, HavokAsset* asset, ModelInstance* model,
                              HavokReferencedObject* system, const Matrix44& transform,
                              ModelInstanceAttachment* attachment, uint32_t keys, uint32_t indices,
                              uint32_t indexCount)
{
    constexpr uint32_t kEntityHinged = 0x800;
    constexpr uint32_t kEntityBreaks = 0x40;
    constexpr uint32_t kListensToSelf = 2;
    constexpr uint32_t kBreakableFilterInfo = 4;
    WorldPhysics* const physics = &entity->world->physics;
    void* const world = physics->havokWorld;
    Vec4 scale;
    const Matrix44 placed = RemoveScale(transform, &scale);
    PhysicsSystem_ApplyTransform(system, &placed);

    void* table = nullptr;
    AssetId tableId;
    if (NamedAssets_Find("activation_table", &tableId))
        table = Asset_Get(&tableId, 0);

    void* const worldBody = HavokWorld_FixedBody(world);
    bool breakable = false;
    int32_t bodyCount = 0;
    void** const bodies = HavokPhysicsSystem_Bodies(system, &bodyCount);
    for (int32_t i = 0; i < bodyCount; ++i)
    {
        void* const own = bodies[i];
        HavokWorldObject_SetUserData(own, entity);
        bool fixed = false;
        if (ScanConstraints(system, own, worldBody, &fixed))
        {
            entity->bodyFlags |= kEntityHinged;
            if (!HavokEntity_HasProperty(own, kPropertyHinged))
                hkpWorldObject_AddProperty(own, kPropertyHinged, 1);
        }
        SetFilterInfo(own, fixed);
        if (HavokEntity_HasProperty(own, kPropertyBreakablePart))
            breakable = true;

        uint32_t bone = FindBone(model, HavokEntity_Name(own));
        const Matrix44 inverse = Matrix_Inverse(transform);
        const HavokPhysicsChunk_20* record = nullptr;
        const int32_t recordIndex = CaffAt<const int32_t>(PhysicsChunk(asset)->bodyRecordIndices)[i];
        if (recordIndex > -1 && PhysicsChunk(asset)->bodyRecords)
            record = CaffAt<const HavokPhysicsChunk_20>(PhysicsChunk(asset)->bodyRecords) + recordIndex;
        int32_t hasBone = 1;
        if (bone == kNoBone)
        {
            // The Xbox reads through a null attachment here.
            const ModelChunks* const chunks = AttachmentChunks(attachment);
            const auto* const modelBone =
                chunks ? static_cast<const uint8_t*>(chunks->chunks[kModelBonesSlot]) : nullptr;
            bone = modelBone ? *modelBone : kNoModelBone;
            hasBone = 0;
        }
        int32_t sinks = 1;
        if (record)
        {
            if (std::strcmp(record->buoyancy, "float") == 0)
                sinks = 0;
            else if (std::strcmp(record->buoyancy, "sink") != 0)
                sinks = record->buoyancy[0] == '\0';
        }
        UsesStr_activation_table_helper_82349358(entity, own, body, bone, model->boneSlots, attachment, hasBone, inverse,
                                                 scale, sinks, record ? record->sound : "",
                                                 record ? record->effect : "");
        entity->followsModelRadius = attachment == nullptr;
    }

    if (!breakable)
    {
        static_cast<HavokPhysicsSystemBase*>(system)->isActive = false;
        hkpWorld_AddPhysicsSystem(world, reinterpret_cast<HavokPhysicsSystem*>(system));
    }

    std::vector<float> impulses;
    for (int32_t i = 0; i < bodyCount; ++i)
    {
        void* const own = bodies[i];
        AddSprings(world, own);
        if (!breakable)
            continue;
        // The Xbox reads the word before the table for a body without the property.
        const uint32_t index = HavokEntity_PropertyValue(own, kPropertyBreakablePart);
        impulses.push_back(index ? static_cast<const float*>(table)[index - 1] : 0.0f);
        const Matrix44 at = HavokRigidBody_Transform(own);
        Matrix44 local;
        hkTransform_setMulInverseMul(&local, &placed, &at);
        Class82115548_util(own, &local);
    }
    if (breakable)
    {
        std::vector<HavokArray> partKeys(static_cast<size_t>(bodyCount));
        const auto* const packed = keys ? CaffAt<const PackedArray>(keys) : nullptr;
        for (int32_t i = 0; packed && i < bodyCount; ++i)
            partKeys[i] = HavokArray{Caff_Pointer(packed[i].elements), packed[i].size,
                                     packed[i].size | kHavokArrayDontDeallocate};
        const HavokArray bodyArray{bodies, bodyCount, bodyCount | kHavokArrayDontDeallocate};
        const HavokArray impulseArray{impulses.data(), bodyCount, bodyCount | kHavokArrayDontDeallocate};
        const HavokArray keyArray{partKeys.data(), bodyCount, bodyCount | kHavokArrayDontDeallocate};
        UsesStr_activation_table_helper(physics->breakOffParts, physics->breakOffUtil, body, &bodyArray, &impulseArray, &keyArray,
                                        reinterpret_cast<int32_t*>(Caff_Pointer(indices)),
                                        static_cast<int32_t>(indexCount));
        hkpWorldObject_AddProperty(body, kPropertyBreaks, 1);
        HavokEntity_SetFilterInfo(body, kBreakableFilterInfo);
        entity->bodyFlags |= kEntityBreaks;
        entity->collisionFlags |= kListensToSelf;
    }
    Asset_Release(table);

    int32_t constraintCount = 0;
    void** const constraints = HavokPhysicsSystem_Constraints(system, &constraintCount);
    for (int32_t i = 0; i < constraintCount; ++i)
    {
        const HavokPhysicsChunk* const chunk = PhysicsChunk(asset);
        const int32_t nameIndex = CaffAt<const int32_t>(chunk->constraintNameIndices)[i];
        if (nameIndex <= -1 || !chunk->constraintNames)
            continue;
        const char* const name = CaffAt<const char>(chunk->constraintNames) + static_cast<uint32_t>(nameIndex) * kSoundNameSize;
        if (!*name)
            continue;
        const int32_t sound = FindInteractSound(name);
        if (sound == -1)
            continue;
        auto* const swing = static_cast<Entity_490*>(InlineArray_PushZeroed(&entity->swings));
        swing->constraint = constraints[i];
        swing->sound.soundEntry = sound;
        swing->sound.swingEmitter = AudioEmitterHandle{nullptr, 0xFFFFFFFF, -1};
        swing->sound.hitEmitter = AudioEmitterHandle{nullptr, 0xFFFFFFFF, -1};
    }
}

// 0x82349358
Entity_758* UsesStr_activation_table_helper_82349358(Entity* entity, void* body, void* entityBody, uint32_t bone,
                                                     void** bones, ModelInstanceAttachment* attachment, int32_t hasBone,
                                                     const Matrix44& matrix, const Vec4& scale, int32_t sinks,
                                                     const char* sound, const char* effect)
{
    constexpr uint32_t kScriptedAvatar = 122;
    auto* const entry = static_cast<Entity_758*>(InlineArray_PushZeroed(&entity->movingPartList));
    entry->bone = bone;
    entry->body = static_cast<Entity_758_D4*>(body);
    entry->entity = entity;
    entry->boneSets = bones;
    entry->hasBone = hasBone;
    entry->offsetMatrix = matrix;
    entry->attachment = attachment;
    entry->spareBody = static_cast<Entity_758_D4*>(entityBody);
    entry->scale = scale;
    entry->unk3E0 = sinks;
    entry->probeDragLevel = 3;
    entry->attachmentNameId = attachment ? AssetId_FromName(attachment->name, 0) : 0;
    if (ScriptIgnoresHandles() && static_cast<uint32_t>(entity->type) == kScriptedAvatar)
        entry->worldState = 2;
    // The Xbox also asks for the body's mass here and drops it.
    UsesStr_activation_table_helper_82349D58(entry);
    UsesStr_activation_table_helper_82349E98(entry, scale);
    CollisionInfo_Init(&entry->collisionInfo, sound, effect, entity->collisionInfo.damageScale, entity->world);
    return entry;
}

// 0x82349D58
void UsesStr_activation_table_helper_82349D58(Entity_758* entry)
{
    entry->navigation = nullptr;
    if (!entry->entity->world->navigation.setup || HavokEntity_HasProperty(entry->body, kPropertyHinged))
        return;
    if (HavokEntity_HasProperty(entry->body, kPropertyBreakablePart) && entry->bone != 1)
        return;
    entry->navigation = static_cast<Entity_758_F8*>(Mem_AllocZeroed(sizeof(Entity_758_F8)));
    auto* const navigation = static_cast<Entity_9B0*>(Mem_AllocZeroed(sizeof(Entity_9B0)));
    navigation->holder = static_cast<NavigationHolder*>(Mem_AllocZeroed(sizeof(NavigationHolder)));
    navigation->holder->kind = 1;
    navigation->findQueryIndex = -1;
    navigation->stepQueryIndex = -1;
    entry->navigation->navigation = navigation;
}

// 0x82349E98
Entity_9B0* UsesStr_activation_table_helper_82349E98(Entity_758* entry, const Vec4& scale)
{
    Entity_758_F8* const place = entry->navigation;
    Entity_9B0* const navigation = place ? place->navigation : nullptr;
    GameWorld* const world = entry->entity->world;
    const NavigationSetup* const setup = world->navigation.setup;
    if (!place || !navigation || !setup)
        return navigation;
    UsesStr_activation_table_helper_8234A370(entry);
    place->keepsAgentStill = HavokEntity_HasProperty(entry->body, kPropertyBreakablePart);
    int32_t centreZ = 0;
    int32_t centreX = 0;
    int32_t set;
    Vec4 position;
    PathEngineShape* shape = nullptr;
    if (place->keepsAgentStill)
    {
        set = 2;
        float angles[3];
        if (!UsesStr_activation_table_helper_8234A1F0(entry, &position, angles))
            return navigation;
        if (const ModelChunks* const chunks = AttachmentChunks(entry->attachment))
        {
            const auto* const shapes = static_cast<const int32_t*>(chunks->chunks[kModelPathShapeSlot]);
            if (shapes && shapes[0] > 0)
                shape = avatar_NewRotatedPathShape(shapes + 1, -angles[1], scale.z, &centreZ, &centreX);
        }
    }
    else
    {
        set = 1;
        Vec4 corners[8] = {};
        avatar_util_8234A438(entry, corners, &position);
        shape = avatar_util_82202930(corners, &centreZ, &centreX);
    }
    if (shape)
        Common_util_821B5998(world, navigation, centreZ, centreX, shape, setup->obstacleSets[set], position);
    return navigation;
}

// 0x8234A1F0
bool UsesStr_activation_table_helper_8234A1F0(const Entity_758* entry, Vec4* position, float* angles)
{
    if (!entry->body)
        return false;
    const Matrix44 transform = HavokRigidBody_Transform(entry->body);
    *position = transform.r[3];
    Vec4 rotation;
    hkQuaternion_setFromRotation(&rotation, &transform);
    QuaternionToAngles(rotation, angles);
    return true;
}

// 0x8234A370
bool UsesStr_activation_table_helper_8234A370(Entity_758* entry)
{
    if (!entry->body)
        return false;
    // unk_82DA49C0, Havok's identity transform.
    const Matrix44 identity{{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {}}};
    Vec4 aabb[2];
    HavokShape_GetAabb(HavokEntity_Shape(entry->body), &identity, 0.0f, aabb);
    const Vec4 centreOfMass = HavokRigidBody_CenterOfMassLocal(entry->body);
    const Vec4 half{(aabb[1].x - aabb[0].x) * 0.5f, (aabb[1].y - aabb[0].y) * 0.5f, (aabb[1].z - aabb[0].z) * 0.5f,
                    (aabb[1].w - aabb[0].w) * 0.5f};
    entry->navigation->halfSize = half;
    entry->navigation->boxCentre = Vec4{aabb[0].x + half.x - centreOfMass.x, aabb[0].y + half.y - centreOfMass.y,
                               aabb[0].z + half.z - centreOfMass.z, aabb[0].w + half.w - centreOfMass.w};
    return true;
}

// 0x82349C98. An action still queued for removal just leaves the queue.
HavokReferencedObject* avatar_util_helper_82349C98(Entity_758* entry)
{
    if (entry->actuator)
        return entry->actuator;
    Actuator* const actuator = NewAction<Actuator>(static_cast<void*>(entry->body));
    entry->actuator = actuator;
    InlineArray* const removals = &entry->entity->world->physics.actionsToRemove;
    for (void** queued = InlineArray_Begin<void*>(*removals); queued < InlineArray_End<void*>(*removals); ++queued)
    {
        if (*queued == actuator)
        {
            InlineArray_Remove(removals, queued);
            return actuator;
        }
    }
    hkpWorld_AddAction(t_threadContext.world, actuator);
    return actuator;
}
