#include "game/avatar_bodies.h"

#include <cstdio>
#include <cstring>

#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/memory.h"
#include "game/anim_layers.h"
#include "game/asset_handlers.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/model_instance.h"
#include "game/render_graph.h"
#include "game/worlds.h"
#include "libraries/havok.h"

// The next ragdoll's number.
uint32_t s_nextRagdollNumber; // 0x82E0B168

namespace
{
constexpr uint32_t kNoBone = 0xFFFF;
constexpr uint32_t kNoEntry = 64;
constexpr uint32_t kMaxBodies = 64;
constexpr uint32_t kMaxBones = 256; // what the holder's bits and bytes have room for

template <typename T>
T* CaffAt(uint32_t address)
{
    return reinterpret_cast<T*>(Caff_Pointer(address));
}

// The Xbox reads and writes past the arrays for a bone from 256 on; here it counts as clear.
bool TestBone(const uint32_t* bits, uint32_t bone)
{
    return bone < kMaxBones && (bits[bone >> 5] >> (bone & 31) & 1);
}

void SetBone(uint32_t* bits, uint32_t bone)
{
    if (bone < kMaxBones)
        bits[bone >> 5] |= 1u << (bone & 31);
}

Matrix44 BoneMatrix(const SkeletonBone& bone)
{
    Matrix44 m = Matrix44_RotationQuaternion(Vec4{bone.rotation[0], bone.rotation[1], bone.rotation[2], bone.rotation[3]});
    m.r[3] = Vec4{bone.position[0], bone.position[1], bone.position[2], 1.0f};
    return m;
}

Matrix44 BoneFrame(Entity* entity, uint32_t bone)
{
    Matrix44 m;
    PhysicsPoseNode_util(&m, entity, static_cast<uint16_t>(bone));
    return m;
}

Matrix44 BodyMatrix(const void* body)
{
    const Matrix44 transform = HavokRigidBody_Transform(body);
    Matrix44 m;
    Transform_CopyOutSetHomogeneousW(&transform, &m);
    return m;
}

// The bone the body is named after, past the name's first eight letters.
uint32_t BodyBone(const ModelAsset_10_54* graph, const SkeletonBone* bones, const void* body)
{
    constexpr int kPrefixLength = 8;
    const auto* const skeleton = CaffAt<const Skeleton>(graph->skeleton);
    uint32_t bone = 0xFFFFFFFF;
    const RenderGraphProperty* property;
    if (RenderGraphProperties_Find_thunk(CaffAt<const RenderGraphProperties>(skeleton->boneProperties),
                                         HavokEntity_Name(body) + kPrefixLength, 0, &property))
        AnimPlayer_util_82A03910(property, &bone);
    return bones && bone == kNoBone ? 0 : bone;
}

// The constraint named as the body is.
uint32_t BodyConstraint(HavokReferencedObject* system, const void* body)
{
    int32_t count = 0;
    void** const constraints = HavokPhysicsSystem_Constraints(system, &count);
    for (int32_t i = 0; i < count; ++i)
    {
        const char* const name = HavokConstraint_Name(constraints[i]);
        if (name && std::strcmp(name, HavokEntity_Name(body)) == 0)
            return static_cast<uint32_t>(i);
    }
    return 0xFFFFFFFF;
}

// Lists each bone once that is between one without children and the bone its entry goes with.
void ListFadedBones(Entity_7B4* holder, const SkeletonBone* bones, uint32_t boneCount)
{
    uint32_t listed = 0;
    for (uint32_t i = 0; i < boneCount; ++i)
    {
        if (TestBone(holder->parentBones, i))
            continue;
        const uint32_t entry = i < kMaxBones ? holder->entryOfBone[i] : kNoEntry;
        uint32_t index = entry == kNoEntry ? kNoEntry : holder->entries[entry].entryNumber;
        if (holder->replayNumbers)
            index = holder->replayNumbers[index];
        // The Xbox reads through a null entry for 64.
        const uint32_t stop = index == kNoEntry ? kNoBone : static_cast<uint16_t>(holder->entries[index].bone);
        for (uint32_t bone = i; bone != kNoBone && bone != stop; bone = bones[bone].parent)
        {
            bool found = false;
            for (uint32_t j = 0; j < listed; ++j)
                found |= holder->fadedBones[j] == bone;
            if (!found && listed < kMaxBones - 1)
                holder->fadedBones[listed++] = static_cast<uint16_t>(bone);
        }
    }
    holder->fadedBones[listed] = static_cast<uint16_t>(kNoBone);
}
} // namespace

// 0x823715E0
Entity_7B4* UsesStr_PART_s(const ModelInstance* model, const AssetId* asset)
{
    constexpr uint32_t kChunk5 = 5;
    auto* const holder = static_cast<Entity_7B4*>(Mem_AllocZeroed(sizeof(Entity_7B4)));
    std::memset(holder->entryOfBone, kNoEntry, sizeof(holder->entryOfBone));
    holder->unk34C = holder;
    auto* const havok = static_cast<HavokAsset*>(Asset_Get(asset, 0));
    holder->asset = havok;
    if (!havok)
        return holder;
    const auto* const chunks = CaffAt<const HavokAssetChunk>(havok->chunkTable);
    for (uint32_t i = 0; i < havok->chunkCount; ++i)
    {
        if (chunks[i].type == kChunk5)
        {
            holder->ragdollChunk = Caff_Pointer(chunks[i].data);
            break;
        }
    }
    if (!holder->ragdollChunk)
        return holder;

    void* const container = HavokAsset_LoadChunk5Packfile(havok);
    int32_t systemCount = 0;
    holder->physicsSystem = HavokPhysicsData_Systems(
        UsesStr_PART_s_helper_829F5020(container, Get32_0(&g_physicsDataClass), nullptr), &systemCount)[0];
    holder->chainMapper = UsesStr_PART_s_helper_829F5020(container, Get32_0(&g_poweredChainMapperClass), nullptr);

    const ModelAsset_10_54* const graph = model->renderGraph->graph;
    SkeletonBone* bones = nullptr;
    const RenderGraphObjects* objects = nullptr;
    ModelInstance_GetBoneArray(graph, &bones);
    World_util_82BC3660(graph, &objects);

    int32_t bodyCount = 0;
    void** const bodies = HavokPhysicsSystem_Bodies(holder->physicsSystem, &bodyCount);
    uint32_t boneOf[kMaxBodies];
    for (int32_t i = 0; i < bodyCount; ++i)
    {
        const uint32_t bone = BodyBone(graph, bones, bodies[i]);
        bool known = false;
        for (uint32_t j = 0; j < holder->entryCount; ++j)
            known |= boneOf[j] == bone;
        if (known || holder->entryCount == kMaxBodies)
            continue;
        boneOf[holder->entryCount++] = bone;
        SetBone(holder->bonesWithBody, bone);
    }

    // Each bone goes with its nearest ancestor's entry, or its own.
    const auto boneCount = static_cast<uint32_t>(ModelInstance_SkeletonBoneCount_8222B7B8(graph));
    for (uint32_t i = boneCount; i-- > 0;)
    {
        if (bones[i].parent != kNoBone)
            SetBone(holder->parentBones, bones[i].parent);
        uint32_t bone = i;
        while (bone != kNoBone && !TestBone(holder->bonesWithBody, bone))
            bone = bones[bone].parent;
        if (bone == kNoBone || i >= kMaxBones)
            continue;
        for (uint32_t j = holder->entryCount; j-- > 0;)
        {
            if (boneOf[j] == bone)
            {
                holder->entryOfBone[i] = static_cast<uint8_t>(j);
                break;
            }
        }
    }

    const auto entriesSize = static_cast<uint32_t>(holder->entryCount * sizeof(Entity_7B0_00_Entry));
    holder->entries = static_cast<Entity_7B0_00_Entry*>(Mem_AllocAligned(entriesSize, 16));
    std::memset(static_cast<void*>(holder->entries), 0, entriesSize);
    for (uint32_t i = holder->entryCount; i-- > 0;)
    {
        Entity_7B0_00_Entry* const entry = &holder->entries[i];
        const uint32_t bone = boneOf[i];
        entry->bone = bone;
        entry->parentBone = kNoBone;
        entry->partObject = 0xFFFFFFFF;
        entry->entryNumber = i;
        entry->bodyIndex = i;
        entry->assetBody = bodies[i];
        entry->bodyShape = HavokEntity_Shape(bodies[i]);
        entry->chainLink = BodyConstraint(holder->physicsSystem, bodies[i]);
        if (bones && bone < boneCount)
        {
            entry->parentBone = bones[bone].parent;
            if (objects)
            {
                const RenderGraphProperty* property = nullptr;
                uint32_t name = 0;
                UsesStr_PART_s_helper_82BC33F8(graph, static_cast<int32_t>(bone), &property);
                Ptr_Copy_wrapper(property, &name);
                char part[0x200];
                std::snprintf(part, sizeof(part), "_PART_%s", name ? CaffAt<const char>(name) : "(null)");
                UsesStr_PART_s_helper_82BC3B78(objects, part, &entry->partObject);
                holder->hasPartObjects |= entry->partObject != 0xFFFFFFFF;
            }
        }
        // The Xbox points past the entries when no ancestor has a body; here that one is the root too.
        const uint32_t parent = entry->parentBone < kMaxBones ? holder->entryOfBone[entry->parentBone] : kNoEntry;
        if (parent == kNoEntry)
            holder->rootEntry = entry;
        else
            entry->parentEntry = &holder->entries[parent];
    }

    for (uint32_t i = holder->entryCount; i-- > 0;)
    {
        Entity_7B0_00_Entry* const entry = &holder->entries[i];
        const Matrix44 bone =
            bones && entry->bone < boneCount ? BoneMatrix(bones[entry->bone]) : *Matrix4_GetIdentity();
        entry->bodyInBone = Matrix44_Multiply(BodyMatrix(entry->assetBody), Matrix_Inverse(bone));
        entry->boneInBody = Matrix_Inverse(entry->bodyInBone);
    }
    for (uint32_t i = holder->entryCount; i-- > 0;)
    {
        Entity_7B0_00_Entry* const entry = &holder->entries[i];
        if (entry->parentEntry)
            entry->boneToJointTarget =
                Matrix44_Multiply(BodyMatrix(entry->assetBody), Matrix_Inverse(BodyMatrix(entry->parentEntry->assetBody)));
    }
    ListFadedBones(holder, bones, boneCount);
    return holder;
}

// 0x82370620
Entity_7B0* avatar_HandleMessage_helper_82370620(Entity* entity, Entity_7B4* holder, const uint8_t* flags)
{
    constexpr uint32_t kPropertyRagdollEntry = 0x200F; // of a body: its entry's entryNumber
    constexpr uint32_t kFilterLayer = 15;
    constexpr int32_t kMotionKeyframed = 6;
    auto* const ragdoll = static_cast<Entity_7B0*>(Mem_AllocAligned(sizeof(Entity_7B0), 16));
    std::memset(static_cast<void*>(ragdoll), 0, sizeof(Entity_7B0));
    ragdoll->ragdoll = holder;
    ragdoll->innerChains.capacityAndFlags = kHavokArrayDontDeallocate;
    ragdoll->parentInRootBone = *Matrix4_GetIdentity();
    ragdoll->firstBoneInRootBone = *Matrix4_GetIdentity();
    ragdoll->keyframesRoot[0] = flags[0];
    ragdoll->keyframesRoot[1] = flags[1];

    const ModelAsset_10_54* const graph = reinterpret_cast<const ModelInstance*>(entity->model)->renderGraph->graph;
    SkeletonBone* bones = nullptr;
    ModelInstance_GetBoneArray(graph, &bones);
    const int32_t boneCount = ModelInstance_SkeletonBoneCount_8222B7B8(graph);
    const uint32_t keptCount = boneCount ? static_cast<uint32_t>(boneCount) - holder->entryCount : 0;
    if (!(holder->entryCount + keptCount))
        return ragdoll;
    ragdoll->filterNumber = s_nextRagdollNumber++;

    const size_t bodiesSize = holder->entryCount * sizeof(Entity_7B0_04_Entry);
    const size_t blockSize = bodiesSize + keptCount * sizeof(Entity_7B0_08_Entry);
    auto* const block = static_cast<uint8_t*>(Mem_AllocAligned(static_cast<uint32_t>(blockSize), 16));
    std::memset(block, 0, blockSize);
    ragdoll->bodies = reinterpret_cast<Entity_7B0_04_Entry*>(block);
    auto* const kept = reinterpret_cast<Entity_7B0_08_Entry*>(block + bodiesSize);
    ragdoll->keptBones = kept;

    for (uint32_t i = holder->entryCount; i-- > 0;)
    {
        Entity_7B0_04_Entry* const body = &ragdoll->bodies[i];
        const Entity_7B0_00_Entry* const entry = &holder->entries[i];
        const Entity_7B0_00_Entry* const parent = entry->parentEntry;
        body->source = entry;
        body->parent = parent ? &ragdoll->bodies[parent->bodyIndex] : nullptr;
        if (!parent)
            body->jointFrame = *Matrix4_GetIdentity();
        else if (entry->parentBone == parent->bone)
            body->jointFrame = parent->boneInBody;
        else
            body->jointFrame =
                Matrix44_Multiply(Matrix44_Multiply(BoneFrame(entity, entry->parentBone),
                                                    Matrix_Inverse(BoneFrame(entity, parent->bone))),
                                  parent->boneInBody);

        // A body doesn't touch the one its parent entry has, by the parent's number under its own ragdoll's.
        const uint32_t parentNumber = parent ? parent->entryNumber : entry->entryNumber;
        const uint32_t filterInfo =
            (((ragdoll->filterNumber << 6 | parentNumber) << 6 | entry->entryNumber) << 6) | kFilterLayer;
        body->pose = entry->bone == kNoBone ? entity->transform : BoneFrame(entity, entry->bone);
        body->rigidBody = avatar_HandleMessage_helper_82373438(entry, body->pose, filterInfo);
        HavokWorldObject_SetUserData(body->rigidBody, entity);
        hkpWorldObject_AddProperty(body->rigidBody, kPropertyRagdollEntry, entry->entryNumber);
    }
    avatar_HandleMessage_helper_82372370(holder, &ragdoll->poweredChain, &ragdoll->innerChains);

    for (int32_t i = boneCount - 1; i >= 0; --i)
    {
        const auto bone = static_cast<uint32_t>(i);
        if (TestBone(holder->bonesWithBody, bone))
            continue;
        Entity_7B0_08_Entry* const out = &kept[ragdoll->keptBoneCount++];
        const uint32_t parent = bones[bone].parent;
        out->bone = bone;
        avatar_util_82370F68(bones, bone, BoneFrame(entity, bone),
                             parent == kNoBone ? entity->transform : BoneFrame(entity, parent), &out->pose);
    }

    if (bones)
    {
        const uint32_t root = holder->rootEntry->bone;
        if (const uint32_t parent = bones[root].parent; parent != kNoBone)
        {
            const Matrix44 inverse = Matrix_Inverse(BoneFrame(entity, root));
            ragdoll->parentInRootBone = Matrix44_Multiply(BoneFrame(entity, parent), inverse);
            ragdoll->firstBoneInRootBone = Matrix44_Multiply(BoneFrame(entity, 0), inverse);
        }
    }
    if (flags[0])
        hkpRigidBody_SetMotionType(static_cast<Entity_758_D4*>(ragdoll->bodies[holder->rootEntry->bodyIndex].rigidBody),
                                   kMotionKeyframed, 1, 0);
    return ragdoll;
}

// 0x82372370
void avatar_HandleMessage_helper_82372370(const Entity_7B4* holder, void** chain, HavokArray* chains)
{
    constexpr int32_t kElementSize = sizeof(void*); // 4 on the Xbox
    constexpr int32_t kArrayMemoryClass = 23;
    *chain = holder->chainMapper;
    const HavokArray* const source = hkpPoweredChainMapper_Chains(holder->chainMapper);
    const int32_t capacity = chains->capacityAndFlags & kHavokArrayCapacityMask;
    if (capacity < source->size)
    {
        if (!(chains->capacityAndFlags & kHavokArrayDontDeallocate))
            hkThreadMemory_deallocateChunk(t_havokThreadMemory, chains->data, kElementSize * capacity,
                                           kArrayMemoryClass);
        chains->data = hkThreadMemory_allocateChunk(t_havokThreadMemory, kElementSize * source->size,
                                                    kArrayMemoryClass);
        chains->capacityAndFlags = (chains->capacityAndFlags & kHavokArrayLocked) | source->size;
    }
    chains->size = source->size;
    if (source->size > 0)
        std::memcpy(chains->data, source->data, static_cast<size_t>(source->size) * kElementSize);
}

// 0x82373438
void* avatar_HandleMessage_helper_82373438(const Entity_7B0_00_Entry* entry, const Matrix44& world,
                                           uint32_t filterInfo)
{
    void* const body = entry->assetBody;
    const Matrix44 own = BodyMatrix(body);
    const Vec4 worldRotation = Quat_Normalize(Quat_FromMatrix(world));
    const Vec4 ownRotation = Quat_Normalize(Quat_FromMatrix(own));
    const Vec4 offset = Quat_Rotate(worldRotation, own.r[3]);
    Matrix44 placed = Matrix44_RotationQuaternion(Quat_Multiply(worldRotation, ownRotation));
    placed.r[3] = Vec4{world.r[3].x + offset.x, world.r[3].y + offset.y, world.r[3].z + offset.z, 1.0f};
    Class82115548_util(body, &placed);
    HavokEntity_SetFilterInfo(body, filterInfo);
    hkpRigidBody_SetMotionType(static_cast<Entity_758_D4*>(body), 1, 1, 0);
    return body;
}
