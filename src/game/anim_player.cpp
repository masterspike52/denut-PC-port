#include "game/anim_player.h"

#include <cstdio>
#include <cstring>
#include <new>
#include <vector>

#include "core/allocator.h"
#include "core/bit_array.h"
#include "core/caff.h"
#include "game/entity_math.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/render_graph.h"

namespace
{

template <class T>
T* CaffAt(uint32_t address)
{
    return reinterpret_cast<T*>(Caff_Pointer(address));
}

// The identity every pose's root hangs from (0x82062F60).
const Matrix44 kPoseRoot = {{{1.0f, 0.0f, 0.0f, 0.0f},
                             {0.0f, 1.0f, 0.0f, 0.0f},
                             {0.0f, 0.0f, 1.0f, 0.0f},
                             {0.0f, 0.0f, 0.0f, 1.0f}}};

void* AnimAlloc(uint32_t size, uint32_t type, uint32_t alignment = 0)
{
    AllocInfo info;
    AllocInfo_Init(&info, &type);
    if (alignment)
        info.alignment = alignment;
    return Allocator_OrDefault(g_animAllocator)->AllocObject(size, info);
}

void AnimFree(void* block, uint32_t type)
{
    AllocInfo info;
    AllocInfo_Init(&info, &type);
    Allocator_OrDefault(g_animAllocator)->Free(block, info);
}

uint32_t Align16(uint32_t size)
{
    return (size + 15) & ~15u;
}

PoseBone* Bones(const Pose* pose)
{
    uint8_t* buffer;
    Pose_GetBuffer(pose, &buffer);
    return reinterpret_cast<PoseBone*>(buffer);
}

bool QueueBit(uint8_t bits, uint32_t index)
{
    return (bits >> (index & 7)) & 1;
}

// A root's first six floats: the rotation's x, y and z, then the translation.
float* Floats(RootTransform* root)
{
    return reinterpret_cast<float*>(root);
}

const float* Floats(const RootTransform* root)
{
    return reinterpret_cast<const float*>(root);
}

void ResetRoot(RootTransform* root)
{
    std::memset(root, 0, sizeof(RootTransform));
    root->rotationW = 1.0f;
}

Vec4 Lerp(const Vec4& a, const Vec4& b, float t)
{
    return Vec4{(b.x - a.x) * t + a.x, (b.y - a.y) * t + a.y, (b.z - a.z) * t + a.z, (b.w - a.w) * t + a.w};
}

// The VMX blends: a slerp of the rotations and a straight blend of the rest.
void BlendBone(const PoseBone& a, const PoseBone& b, float weight, PoseBone* out)
{
    out->rotation = Quat_Slerp(a.rotation, b.rotation, weight);
    out->translation = Lerp(a.translation, b.translation, weight);
    out->scale = Lerp(a.scale, b.scale, weight);
}

// The VMX additive blends: b's rotation applied over a's, its translation added and its scale multiplied in.
void AddBone(const PoseBone& a, const PoseBone& b, float weight, PoseBone* out)
{
    out->rotation = Quat_Slerp(a.rotation, Quat_Multiply(b.rotation, a.rotation), weight);
    out->translation = Vec4{b.translation.x * weight + a.translation.x, b.translation.y * weight + a.translation.y,
                            b.translation.z * weight + a.translation.z, b.translation.w * weight + a.translation.w};
    out->scale = Vec4{((b.scale.x - 1.0f) * weight + 1.0f) * a.scale.x, ((b.scale.y - 1.0f) * weight + 1.0f) * a.scale.y,
                      ((b.scale.z - 1.0f) * weight + 1.0f) * a.scale.z, ((b.scale.w - 1.0f) * weight + 1.0f) * a.scale.w};
}

// The scalar additive blends; the w of the translation and the scale are left alone.
void AddBoneScalar(const PoseBone& a, const PoseBone& b, float weight, PoseBone* out)
{
    Vec4 turned;
    Quaternion_Multiply(&a.rotation, &b.rotation, &turned);
    Quaternion_Slerp(&a.rotation, &turned, &out->rotation, weight);
    out->translation.x = b.translation.x * weight + a.translation.x;
    out->translation.y = b.translation.y * weight + a.translation.y;
    out->translation.z = b.translation.z * weight + a.translation.z;
    out->scale.x = ((b.scale.x - 1.0f) * weight + 1.0f) * a.scale.x;
    out->scale.y = ((b.scale.y - 1.0f) * weight + 1.0f) * a.scale.y;
    out->scale.z = ((b.scale.z - 1.0f) * weight + 1.0f) * a.scale.z;
}

using BoneOp = void (*)(const PoseBone& a, const PoseBone& b, float weight, PoseBone* out);

// A bone b has, then the bones after it whose parents aren't before it, get op; the rest copy a.
void BlendLayers(const Pose* a, const Pose* b, float weight, Pose* out, BoneOp op)
{
    const uint16_t count = Pose_BoneCount(a);
    const SkeletonBone* const skeleton = a->bones;
    uint8_t* presence;
    Pose_BonePresence(b, &presence);
    const PoseBone* aBones = Bones(a);
    const PoseBone* bBones = Bones(b);
    PoseBone* outBones = Bones(out);
    uint32_t i = 0;
    while (i < count)
    {
        if (!BitArray_Test(presence, i))
        {
            outBones[i] = aBones[i];
            ++i;
            continue;
        }
        op(aBones[i], bBones[i], weight, &outBones[i]);
        uint32_t j = i + 1;
        for (; j < count && skeleton[j].parent >= i; ++j)
            op(aBones[j], bBones[j], weight, &outBones[j]);
        i = j;
    }
}

// The bones b has get op; the rest copy a.
void BlendPresent(const Pose* a, const Pose* b, float weight, Pose* out, BoneOp op)
{
    const uint16_t count = Pose_BoneCount(a);
    uint8_t* presence;
    Pose_BonePresence(b, &presence);
    const PoseBone* aBones = Bones(a);
    const PoseBone* bBones = Bones(b);
    PoseBone* outBones = Bones(out);
    for (uint32_t i = 0; i < count; ++i)
    {
        if (BitArray_Test(presence, i))
            op(aBones[i], bBones[i], weight, &outBones[i]);
        else
            outBones[i] = aBones[i];
    }
}

// Shared by the three bone matrix passes; the VMX ones clear the matrices first and skip no scale.
void ComputeBones(Pose* pose, uint32_t flags, bool scalar)
{
    const AnimBoneCallback* callback = pose->boneCallbacks;
    void* const context = pose->callbackContext;
    const uint16_t* hooked = pose->callbackBones;
    const PoseBone* const bones = Bones(pose);
    const uint16_t count = Pose_BoneCount(pose);
    if (!scalar)
        std::memset(pose->boneMatrices, 0, sizeof(Matrix44) * count);
    uint16_t index = 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        if (Pose_IsBoneSkipped(pose, i))
            continue;
        Matrix44* const out = pose->boneMatrices + i;
        Matrix44 scratch;
        Matrix44* local = &scratch;
        if (Pose_HasLocalMatrices(pose))
            Pose_GetLocalMatrix(pose, i, &local);
        const bool inRange = Pose_BoneInRange(pose, static_cast<uint16_t>(i));
        const uint32_t hook = callback && hooked && *hooked != 0xFFFF && *hooked == i ? 1 : 0;
        const SkeletonBone* bone;
        Pose_GetBone(pose, i, &bone);
        const PoseBone& b = bones[i];
        if (!inRange)
            Matrix_Translation(local, bone->parentOffset[0], bone->parentOffset[1], bone->parentOffset[2]);
        else if (scalar)
            Matrix_FromScaleRotationTranslation(local, b.scale.x, b.scale.y, b.scale.z, b.rotation.x,
                                                     b.rotation.y, b.rotation.z, b.rotation.w,
                                                     bone->parentOffset[0] + b.translation.x,
                                                     bone->parentOffset[1] + b.translation.y,
                                                     bone->parentOffset[2] + b.translation.z);
        else
        {
            *local = Matrix44_RotationQuaternion(b.rotation);
            const float scale[3] = {b.scale.x, b.scale.y, b.scale.z};
            for (int row = 0; row < 3; ++row)
            {
                local->r[row].x *= scale[row];
                local->r[row].y *= scale[row];
                local->r[row].z *= scale[row];
            }
            local->r[3] = Vec4{bone->parentOffset[0] + b.translation.x, bone->parentOffset[1] + b.translation.y,
                               bone->parentOffset[2] + b.translation.z, 1.0f};
        }
        const uint16_t parent = Pose_BoneParent(pose, i);
        const Matrix44* parentWorld = pose->rootParent;
        if (parent != 0xFFFF)
        {
            const bool parentInRange = Pose_BoneInRange(pose, parent);
            if (pose->undoParentScaleBits && BitArray_Test(pose->undoParentScaleBits, i) && parentInRange)
            {
                const Vec4& s = bones[parent].scale;
                if (scalar)
                    Matrix44_DivideColumnsByScale(s.x, s.y, s.z, local);
                else
                {
                    for (int row = 0; row < 3; ++row)
                    {
                        local->r[row].x /= s.x;
                        local->r[row].y /= s.y;
                        local->r[row].z /= s.z;
                    }
                }
            }
            parentWorld = pose->boneMatrices + parent;
        }
        if ((flags & 2) == 0)
        {
            if (inRange && hook)
                (*callback)(parentWorld, local, out, context, i, index);
            else
                Matrix_MultiplyReversed(parentWorld, local, out);
            callback += hook;
            hooked += hook;
            index = static_cast<uint16_t>(index + hook);
        }
    }
    if ((flags & 3) == 0)
        Pose_ApplyInverseBindOffsets(pose);
}

} // namespace

// 0x829FBD00
void Quaternion_SetIdentity(Vec4* out)
{
    *out = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
}

// 0x829FBDC8
void Vector4_Set(Vec4* out, float x, float y, float z, float w)
{
    *out = Vec4{x, y, z, w};
}

// 0x82215AF8
void Vector3_Add(const float* a, const float* b, float* out)
{
    out[0] = a[0] + b[0];
    out[1] = a[1] + b[1];
    out[2] = a[2] + b[2];
}

// 0x82215B30
void Vector4_Add(const float* a, const float* b, float* out)
{
    out[0] = a[0] + b[0];
    out[1] = a[1] + b[1];
    out[2] = a[2] + b[2];
    out[3] = a[3] + b[3];
}

// 0x8221B5E8
void Matrix_Translation(Matrix44* out, float x, float y, float z)
{
    *out = Matrix44{{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {x, y, z, 1.0f}}};
}

// 0x8221B640
void Matrix_MultiplyReversed(const Matrix44* a, const Matrix44* b, Matrix44* out)
{
    *out = Matrix44_Multiply(*b, *a);
}

// 0x8221ACB0
void Matrix_Transpose(const Matrix44* m, Matrix44* out)
{
    *out = Matrix44_Transpose(*m);
}

// 0x829FB540
void Matrix_Identity(Matrix44* out)
{
    Matrix_Translation(out, 0.0f, 0.0f, 0.0f);
}

// 0x829FB4B0. Copies from into to unless they're the same.
void Matrix_Copy(const Matrix44* from, Matrix44* to)
{
    if (from != to)
        *to = *from;
}

// 0x829FB618
void Matrix_Scaling(Matrix44* out, float x, float y, float z)
{
    *out = Matrix44_Scaling(x, y, z);
}

// 0x82276E90. A rotation about 'x', 'y' or 'z' (either case); the Xbox stores stale registers for any other axis.
void Matrix_RotationAxis(Matrix44* out, char axis, float angle)
{
    switch (axis)
    {
    case 'x':
    case 'X':
        Matrix_Rotation(out, angle);
        return;
    case 'y':
    case 'Y':
        Matrix44_RotationY(out, angle);
        return;
    case 'z':
    case 'Z':
        Matrix44_RotationZ(out, angle);
        return;
    default:
        return;
    }
}

// 0x829FB8A0
void Matrix_RotationQuaternion(Matrix44* out, const Vec4* q)
{
    *out = Matrix44_RotationQuaternion(*q);
}

// 0x82BC3480
uint32_t RenderGraph_GetSkeleton(const RenderGraph* graph)
{
    return graph->skeleton;
}

// 0x82C4FB08
uint16_t Skeleton_GetFloatChannelCount(const Skeleton* skeleton)
{
    return skeleton->floatChannelCount;
}

// 0x82C4FB10
uint16_t Skeleton_GetExtraChannelCount(const Skeleton* skeleton)
{
    return skeleton->extraChannelCount;
}

// 0x829FC5E0
void RenderGraphInstanceData_SetLastBones(RenderGraphInstanceData* data, Matrix44* bones)
{
    data->lastBones = Caff_Address(bones);
}

// 0x821DD360
void Pose_SetRootsToIdentity(Pose* pose)
{
    ResetRoot(&pose->rootMotion);
    ResetRoot(&pose->rootTransform);
    pose->rootTurn = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
}

// 0x821DD3B8
void Pose_ResetRoots(Pose* pose, uint8_t value)
{
    Pose_SetRootsToIdentity(pose);
    pose->rootTransform.usesQuaternion = value;
    pose->rootMotion.usesQuaternion = value;
    pose->rootTransform.flags = 0;
    pose->rootMotion.flags = 0;
}

// 0x821DD410
void Pose_ctor(Pose* pose, const Skeleton* skeleton)
{
    pose->skeleton = skeleton;
    pose->localMatrices = nullptr;
    pose->boneMatrices = nullptr;
    pose->undoParentScaleBits = nullptr;
    pose->rootParent = &kPoseRoot;
    if (skeleton)
    {
        pose->bones = CaffAt<const SkeletonBone>(skeleton->bones);
        pose->boneCount = skeleton->boneCount;
        pose->floatChannelCount = skeleton->floatChannelCount;
        Pose_SetExtraChannelCount(pose, skeleton->extraChannelCount);
    }
    else
    {
        pose->bones = nullptr;
        pose->boneCount = 0;
        pose->floatChannelCount = 0;
        Pose_SetExtraChannelCount(pose, 0);
    }
    pose->skippedBones = nullptr;
    pose->buffer = nullptr;
    pose->unk84 = 0;
    pose->depthBoneCount = 0;
    pose->depthEnds = nullptr;
    pose->inRange = nullptr;
    Pose_ResetRoots(pose, 0);
    pose->boneCallbacks = nullptr;
    pose->callbackContext = nullptr;
    pose->callbackBones = nullptr;
}

// 0x821DD408
void Pose_SetExtraChannelCount(Pose* pose, uint16_t count)
{
    pose->extraChannelCount = count;
}

// 0x821CB240
void Pose_SetFloatChannelCount(Pose* pose, uint16_t count)
{
    pose->floatChannelCount = count;
}

// 0x8225CF78
void Pose_SetBoneCount(Pose* pose, uint16_t count)
{
    pose->boneCount = count;
}

// 0x82246790
void Pose_SetDepthEnds(Pose* pose, uint16_t* remap)
{
    pose->depthEnds = remap;
}

// 0x821E1C20
void Pose_SetDepth(Pose* pose, uint32_t depth)
{
    pose->depthBoneCount = pose->depthEnds ? pose->depthEnds[depth] : static_cast<uint16_t>(depth);
}

// 0x82233098. With depthEnds, the depths it lists; without, one past the deepest bone's depth byte.
uint16_t Pose_DepthCount(const Pose* pose)
{
    if (pose->depthEnds)
    {
        uint16_t depth = 0;
        while (pose->depthEnds[depth] != Pose_BoneCount(pose))
            ++depth;
        return static_cast<uint16_t>(depth + 1);
    }
    const uint32_t count = Pose_BoneCount(pose);
    uint16_t deepest = 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        const SkeletonBone* bone;
        Pose_GetBone(pose, i, &bone);
        if (bone->depth > deepest)
            deepest = bone->depth;
    }
    return static_cast<uint16_t>(deepest + 1);
}

// 0x82233160
uint16_t Pose_BoneCount(const Pose* pose)
{
    return pose->boneCount;
}

// 0x82230318
uint16_t Pose_GetFloatChannelCount(const Pose* pose)
{
    return pose->floatChannelCount;
}

// 0x8221BEA0
uint16_t Pose_GetExtraChannelCount(const Pose* pose)
{
    return pose->extraChannelCount;
}

// 0x82A03888
void Pose_GetBone(const Pose* pose, uint32_t index, const SkeletonBone** out)
{
    *out = pose->bones + index;
}

// 0x82A02980
uint16_t Pose_BoneParent(const Pose* pose, uint32_t index)
{
    return pose->bones[index].parent;
}

// 0x8221BE38
uint32_t Pose_BufferSize(const Pose* pose)
{
    const uint32_t bones = pose->boneCount;
    const uint32_t channels = static_cast<uint32_t>(pose->floatChannelCount) + pose->extraChannelCount;
    return 4 * (12 * bones + channels) + (bones + 7) / 8 + (channels + 7) / 8;
}

// 0x822109A0
void Pose_GetBuffer(const Pose* pose, uint8_t** out)
{
    *out = pose->buffer;
}

// 0x82210CE8
void Pose_SetBuffer(Pose* pose, uint8_t* buffer)
{
    pose->buffer = buffer;
}

// 0x82209DD0
void Pose_BonePresence(const Pose* pose, uint8_t** out)
{
    *out = pose->buffer + 4 * (12 * pose->boneCount + pose->floatChannelCount + pose->extraChannelCount);
}

// 0x82209F00
void Pose_ChannelPresence(const Pose* pose, uint8_t** out)
{
    uint8_t* bones;
    Pose_BonePresence(pose, &bones);
    *out = bones + (pose->boneCount + 7) / 8;
}

// 0x82A02C98
bool Pose_FloatChannel(const Pose* pose, uint32_t index, float** out)
{
    if (!pose->floatChannelCount || index > static_cast<uint32_t>(pose->floatChannelCount - 1))
    {
        *out = nullptr;
        return false;
    }
    *out = reinterpret_cast<float*>(pose->buffer + 4 * (12 * pose->boneCount + index));
    return true;
}

// 0x82A03840
bool Pose_ExtraChannel(const Pose* pose, uint32_t index, float** out)
{
    if (index >= pose->extraChannelCount)
    {
        *out = nullptr;
        return false;
    }
    *out = reinterpret_cast<float*>(pose->buffer + 4 * (12 * pose->boneCount + pose->floatChannelCount + index));
    return true;
}

// 0x821D4128
bool AnimCrossfade_ChannelPresence(const Pose* pose, uint32_t index)
{
    uint8_t* bits;
    Pose_ChannelPresence(pose, &bits);
    return BitArray_Test(bits, index);
}

// 0x8224F000. No bone moved, turned or scaled, and nothing marked present.
void Pose_SetBindPose(Pose* pose)
{
    std::memset(pose->buffer, 0, Pose_BufferSize(pose));
    PoseBone* const bones = Bones(pose);
    for (uint32_t i = 0; i < pose->boneCount; ++i)
    {
        bones[i].rotation.w = 1.0f;
        bones[i].scale.x = 1.0f;
        bones[i].scale.y = 1.0f;
        bones[i].scale.z = 1.0f;
    }
}

// 0x82215A40
void Pose_GetRootTransform(Pose* pose, RootTransform** out)
{
    *out = &pose->rootTransform;
}

// 0x82215AE8
void Pose_GetRootMotion(Pose* pose, RootTransform** out)
{
    *out = &pose->rootMotion;
}

// 0x82215308
void Pose_SetRootMotionAnimatedFlags(Pose* pose, uint8_t value)
{
    pose->rootTransform.flags = value;
    pose->rootMotion.flags = value;
}

// 0x82215A50. The translation is added, then the first four floats, so the translation's x goes in twice.
void Pose_AccumulateRootMotion(AnimNode* node)
{
    RootTransform* motion;
    RootTransform* transform;
    Pose_GetRootMotion(node->pose, &motion);
    Pose_GetRootTransform(node->pose, &transform);
    Vector3_Add(transform->translation, motion->translation, motion->translation);
    Vector4_Add(Floats(transform), Floats(motion), Floats(motion));
}

// 0x82274440
void AnimCrossfade_DefaultFree(Pose* pose)
{
    if (pose->depthEnds)
        AnimFree(pose->depthEnds, 4);
}

// 0x82223E88
bool Pose_IsBoneSkipped(const Pose* pose, uint32_t index)
{
    return pose->skippedBones && pose->skippedBones[index];
}

// 0x82223F58
bool Pose_BoneInRange(const Pose* pose, uint16_t index)
{
    return pose->depthEnds ? index < pose->depthBoneCount : pose->inRange[index] != 0;
}

// 0x82223F88
bool Pose_HasLocalMatrices(const Pose* pose)
{
    return pose->localMatrices != nullptr;
}

// 0x82A03828
void Pose_GetLocalMatrix(const Pose* pose, uint32_t index, Matrix44** out)
{
    *out = pose->localMatrices + index;
}

// 0x826C9878. The player's counts and depth list, a copy of its own; both roots reset.
void BindPoseNode_ctor(Pose* pose, const AnimNode* player)
{
    Pose_ctor(pose, nullptr);
    Pose_SetBoneCount(pose, Pose_BoneCount(player->pose));
    Pose_SetFloatChannelCount(pose, Pose_GetFloatChannelCount(player->pose));
    Pose_SetExtraChannelCount(pose, Pose_GetExtraChannelCount(player->pose));
    uint16_t* source;
    Pose_GetDepthEnds(player->pose, &source);
    const uint32_t size = (2 * Pose_DepthCount(player->pose)) & 0x1FFFE;
    auto* const remap = static_cast<uint16_t*>(AnimAlloc(size, 0));
    std::memcpy(remap, source, size);
    Pose_SetDepthEnds(pose, remap);
    Pose_SetDepth(pose, Pose_DepthCount(pose) - 1u);
    RootTransform* transform;
    RootTransform* motion;
    Pose_GetRootTransform(pose, &transform);
    Pose_GetRootMotion(pose, &motion);
    ResetRoot(transform);
    ResetRoot(motion);
}

// 0x82A02B60
void Pose_GetDepthEnds(const Pose* pose, uint16_t** out)
{
    *out = pose->depthEnds;
}

// 0x82209A98
void Pose_SetBoneCallbacks(Pose* pose, const AnimBoneCallback* callbacks, void* context,
                                   const uint16_t* bones)
{
    pose->boneCallbacks = callbacks;
    pose->callbackContext = context;
    pose->callbackBones = bones;
}

// 0x822235A0. Every caller passes 1: no inverse bind offsets.
void Pose_ComputeBoneMatrices(Pose* pose)
{
    if (pose->skippedBones)
        Pose_ComputeBoneMatricesScalar(pose, 1);
    else if (pose->boneCallbacks)
        Pose_ComputeBoneMatricesWithCallbacks(pose, 1);
    else
        Pose_ComputeBoneMatricesVmx(pose, 1);
}

// 0x82A02D00
void Pose_ComputeBoneMatricesVmx(Pose* pose, uint32_t flags)
{
    ComputeBones(pose, flags, false);
}

// 0x82A03090. The VMX pass with boneCallbacks for the bones callbackBones lists.
void Pose_ComputeBoneMatricesWithCallbacks(Pose* pose, uint32_t flags)
{
    ComputeBones(pose, flags, false);
}

// 0x82A035D0
void Pose_ComputeBoneMatricesScalar(Pose* pose, uint32_t flags)
{
    ComputeBones(pose, flags, true);
}

// 0x829FB940. A w of exactly 1 is taken as no turn, and a scale of exactly 1 is skipped.
void Matrix_FromScaleRotationTranslation(Matrix44* out, float sx, float sy, float sz, float qx, float qy, float qz,
                                              float qw, float tx, float ty, float tz)
{
    if (qw == 1.0f)
        *out = kPoseRoot;
    else
    {
        Vec4 q;
        Vector4_Set(&q, qx, qy, qz, qw);
        Matrix_RotationQuaternion(out, &q);
    }
    out->r[3].x = tx;
    out->r[3].y = ty;
    out->r[3].z = tz;
    const float scale[3] = {sx, sy, sz};
    for (int row = 0; row < 3; ++row)
    {
        if (scale[row] != 1.0f)
        {
            out->r[row].x *= scale[row];
            out->r[row].y *= scale[row];
            out->r[row].z *= scale[row];
        }
    }
    out->r[0].w = 0.0f;
    out->r[1].w = 0.0f;
    out->r[2].w = 0.0f;
    out->r[3].w = 1.0f;
}

// 0x82A02BD8. Scales of 0 and 1 are skipped.
void Matrix44_DivideColumnsByScale(float sx, float sy, float sz, Matrix44* m)
{
    if (sx != 1.0f && sx != 0.0f)
    {
        const float inverse = 1.0f / sx;
        m->r[0].x *= inverse;
        m->r[1].x *= inverse;
        m->r[2].x *= inverse;
    }
    if (sy != 1.0f && sy != 0.0f)
    {
        const float inverse = 1.0f / sy;
        m->r[0].y *= inverse;
        m->r[1].y *= inverse;
        m->r[2].y *= inverse;
    }
    if (sz != 1.0f && sz != 0.0f)
    {
        const float inverse = 1.0f / sz;
        m->r[0].z *= inverse;
        m->r[1].z *= inverse;
        m->r[2].z *= inverse;
    }
}

// 0x82223EB0. Takes each bone's model-space position, turned by its matrix, off the matrix's translation.
void Pose_ApplyInverseBindOffsets(Pose* pose)
{
    for (uint32_t i = 0; i < pose->boneCount; ++i)
    {
        Matrix44& m = pose->boneMatrices[i];
        const float* const p = pose->bones[i].position;
        m.r[3].x -= p[0] * m.r[0].x + p[1] * m.r[1].x + p[2] * m.r[2].x;
        m.r[3].y -= p[0] * m.r[0].y + p[1] * m.r[1].y + p[2] * m.r[2].y;
        m.r[3].z -= p[0] * m.r[0].z + p[1] * m.r[1].z + p[2] * m.r[2].z;
    }
}

// 0x82209A90
void AnimPlayer_ApplyInverseBindOffsets(Pose* pose)
{
    Pose_ApplyInverseBindOffsets(pose);
}

// 0x82200300
void Quaternion_Multiply(const Vec4* a, const Vec4* b, Vec4* out)
{
    *out = Quat_Multiply(*a, *b);
}

// 0x829FBDE0. Turns the short way; within 0.99999 of no turn the blend is straight.
void Quaternion_Slerp(const Vec4* a, const Vec4* b, Vec4* out, float t)
{
    float s0 = 1.0f - t;
    float cosine = b->z * a->z + (b->w * a->w + (b->y * a->y + a->x * b->x));
    float s1 = t;
    if (cosine < 0.0f)
    {
        cosine = -cosine;
        s1 = -t;
    }
    if (cosine < 0.99999f)
    {
        const float angle = Math_Acos(cosine);
        const float inverse = Math_InverseSqrt(1.0f - cosine * cosine);
        s0 = Math_PolynomialSin(angle * s0) * inverse;
        s1 = Math_PolynomialSin(angle * s1) * inverse;
    }
    *out = Vec4{a->x * s0 + b->x * s1, b->y * s1 + a->y * s0, b->z * s1 + a->z * s0, b->w * s1 + a->w * s0};
}

// 0x82C4FB18
void Pose_BlendBones(const Pose* a, const Pose* b, float weight, Pose* out)
{
    const uint16_t count = Pose_BoneCount(a);
    const PoseBone* aBones = Bones(a);
    const PoseBone* bBones = Bones(b);
    PoseBone* outBones = Bones(out);
    for (uint32_t i = 0; i < count; ++i)
        BlendBone(aBones[i], bBones[i], weight, &outBones[i]);
}

// 0x82C4FD88
void Pose_AddBones(const Pose* a, const Pose* b, float weight, Pose* out)
{
    const uint16_t count = Pose_BoneCount(a);
    const PoseBone* aBones = Bones(a);
    const PoseBone* bBones = Bones(b);
    PoseBone* outBones = Bones(out);
    for (uint32_t i = 0; i < count; ++i)
        AddBone(aBones[i], bBones[i], weight, &outBones[i]);
}

// 0x82C50050
void Pose_BlendBonesLayered(const Pose* a, const Pose* b, float weight, Pose* out)
{
    BlendLayers(a, b, weight, out, BlendBone);
}

// 0x82C504D8
void Pose_AddBonesLayered(const Pose* a, const Pose* b, float weight, Pose* out)
{
    BlendLayers(a, b, weight, out, AddBoneScalar);
}

// 0x82C50790
void Pose_BlendBonesWherePresent(const Pose* a, const Pose* b, float weight, Pose* out)
{
    BlendPresent(a, b, weight, out, BlendBone);
}

// 0x82C50BE8
void Pose_AddBonesWherePresent(const Pose* a, const Pose* b, float weight, Pose* out)
{
    BlendPresent(a, b, weight, out, AddBoneScalar);
}

// 0x82C50DB0. Group 0 is the float channels, group 1 the extra ones; any other group is empty.
void Pose_ChannelGroup(const Pose* a, const Pose* b, const Pose* out, PoseChannelGroup* group)
{
    const Pose* const poses[3] = {a, b, out};
    float** const data[3] = {&group->a, &group->b, &group->out};
    uint32_t* const counts[3] = {&group->aCount, &group->bCount, &group->outCount};
    for (int i = 0; i < 3; ++i)
    {
        const Pose* const pose = poses[i];
        if (group->group == 0)
        {
            *data[i] = reinterpret_cast<float*>(pose->buffer + 48 * pose->boneCount);
            *counts[i] = pose->floatChannelCount;
        }
        else if (group->group == 1)
        {
            *data[i] = reinterpret_cast<float*>(pose->buffer + 4 * (12 * pose->boneCount + pose->floatChannelCount));
            *counts[i] = pose->extraChannelCount;
        }
        else
        {
            *data[i] = nullptr;
            *counts[i] = 0;
        }
    }
}

// 0x82C50EE0. A bone is present where either pose has it; so is a channel, its bit cleared first even when out is a.
void Pose_CombinePresence(const Pose* a, const Pose* b, Pose* out)
{
    const uint32_t bytes = (Pose_BoneCount(a) + 7u) >> 3;
    uint8_t* aBits;
    uint8_t* bBits;
    uint8_t* outBits;
    Pose_BonePresence(a, &aBits);
    Pose_BonePresence(b, &bBits);
    Pose_BonePresence(out, &outBits);
    for (uint32_t i = 0; i < bytes; ++i)
        outBits[i] = bBits[i] | aBits[i];
    Pose_ChannelPresence(a, &aBits);
    Pose_ChannelPresence(b, &bBits);
    Pose_ChannelPresence(out, &outBits);
    uint32_t outBase = 0;
    uint32_t aBase = 0;
    uint32_t bBase = 0;
    for (uint32_t g = 0; g < 2; ++g)
    {
        PoseChannelGroup group;
        group.group = g;
        Pose_ChannelGroup(a, b, out, &group);
        for (uint32_t j = 0; j < group.outCount; ++j)
        {
            BitArray_Clear(outBits, outBase + j);
            if ((j < group.aCount && BitArray_Test(aBits, aBase + j)) ||
                (j < group.bCount && BitArray_Test(bBits, bBase + j)))
                BitArray_Set(outBits, outBase + j);
        }
        outBase += group.outCount;
        aBase += group.aCount;
        bBase += group.bCount;
    }
}

// 0x82C51070
void Pose_WeighChannels(const Pose* a, const Pose* b, float aWeight, float bWeight, Pose* out)
{
    for (uint32_t g = 0; g < 2; ++g)
    {
        PoseChannelGroup group;
        group.group = g;
        Pose_ChannelGroup(a, b, out, &group);
        for (uint32_t j = 0; j < group.outCount; ++j)
        {
            const float bPart = j < group.bCount ? group.b[j] * bWeight : 0.0f;
            const float aPart = j < group.aCount ? group.a[j] * aWeight : 0.0f;
            group.out[j] = bPart + aPart;
        }
    }
}

// 0x82C51158. A channel only one pose has comes from that pose alone.
void Pose_BlendChannels(const Pose* a, const Pose* b, float weight, Pose* out)
{
    uint8_t* aBits;
    uint8_t* bBits;
    Pose_ChannelPresence(a, &aBits);
    Pose_ChannelPresence(b, &bBits);
    uint32_t aBase = 0;
    uint32_t bBase = 0;
    for (uint32_t g = 0; g < 2; ++g)
    {
        PoseChannelGroup group;
        group.group = g;
        Pose_ChannelGroup(a, b, out, &group);
        for (uint32_t j = 0; j < group.outCount; ++j)
        {
            float aWeight = 1.0f - weight;
            float bWeight = weight;
            if (j >= group.bCount || !BitArray_Test(bBits, bBase + j))
            {
                bWeight = 0.0f;
                aWeight = 1.0f;
            }
            if (j >= group.aCount || !BitArray_Test(aBits, aBase + j))
                aWeight = 0.0f;
            const float aPart = aWeight != 0.0f ? group.a[j] * aWeight : 0.0f;
            const float bPart = bWeight != 0.0f ? group.b[j] * bWeight : 0.0f;
            group.out[j] = aPart + bPart;
        }
        aBase += group.aCount;
        bBase += group.bCount;
    }
}

// 0x82259E18. Either root may be missing; the rotation is slerped as one when either root asks for it.
void RootTransform_Blend(const RootTransform* a, const RootTransform* b, float weight, RootTransform* out)
{
    const float aWeight = 1.0f - weight;
    uint32_t start = 0;
    if ((a && a->usesQuaternion) || (b && b->usesQuaternion))
    {
        Vec4 qa;
        Vec4 qb;
        Quaternion_SetIdentity(&qa);
        Quaternion_SetIdentity(&qb);
        if (a)
            qa = Vec4{a->rotation[0], a->rotation[1], a->rotation[2], a->rotationW};
        if (b)
            qb = Vec4{b->rotation[0], b->rotation[1], b->rotation[2], b->rotationW};
        Vec4 q;
        Quaternion_Slerp(&qa, &qb, &q, weight);
        out->usesQuaternion = 1;
        out->rotation[0] = q.x;
        out->rotation[1] = q.y;
        out->rotation[2] = q.z;
        out->rotationW = q.w;
        start = 3;
    }
    else
        out->usesQuaternion = 0;
    float* const o = Floats(out);
    if (a)
    {
        const float* const fa = Floats(a);
        if (b)
        {
            for (uint32_t i = start; i < 6; ++i)
                o[i] = fa[i] * aWeight + Floats(b)[i] * weight;
            out->flags = a->flags | b->flags;
        }
        else
        {
            for (uint32_t i = start; i < 6; ++i)
                o[i] = fa[i] * aWeight;
            out->flags = a->flags;
        }
    }
    else
    {
        if (!b)
            return;
        for (uint32_t i = start; i < 6; ++i)
            o[i] = Floats(b)[i] * weight;
        out->flags = b->flags;
    }
}

// 0x82A02998
void RootTransform_BlendAdditive(const RootTransform* a, const RootTransform* b, float weight, RootTransform* out)
{
    uint32_t start = 0;
    if ((a && a->usesQuaternion) || (b && b->usesQuaternion))
    {
        Vec4 qa;
        Vec4 qb;
        Quaternion_SetIdentity(&qa);
        Quaternion_SetIdentity(&qb);
        if (a)
            qa = Vec4{a->rotation[0], a->rotation[1], a->rotation[2], a->rotationW};
        if (b)
            qb = Vec4{b->rotation[0], b->rotation[1], b->rotation[2], b->rotationW};
        Quaternion_Multiply(&qa, &qb, &qb);
        Vec4 q;
        Quaternion_Slerp(&qa, &qb, &q, weight);
        out->usesQuaternion = 1;
        out->rotation[0] = q.x;
        out->rotation[1] = q.y;
        out->rotation[2] = q.z;
        out->rotationW = q.w;
        start = 3;
    }
    else
        out->usesQuaternion = 0;
    float* const o = Floats(out);
    if (a)
    {
        const float* const fa = Floats(a);
        if (b)
        {
            for (uint32_t i = start; i < 6; ++i)
                o[i] = Floats(b)[i] * weight + fa[i];
            out->flags = a->flags | b->flags;
        }
        else
        {
            for (uint32_t i = start; i < 6; ++i)
                o[i] = fa[i];
            out->flags = a->flags;
        }
    }
    else
    {
        if (!b)
            return;
        for (uint32_t i = start; i < 6; ++i)
            o[i] = Floats(b)[i] * weight;
        out->flags = b->flags;
    }
}

// 0x821E25F0
void Pose_Blend(const Pose* a, const RootTransform* aRoot, const Pose* b, const RootTransform* bRoot, float weight,
                Pose* out, RootTransform* outRoot)
{
    if (Pose_BoneCount(a))
        Pose_BlendBones(a, b, weight, out);
    if (outRoot)
        RootTransform_Blend(aRoot, bRoot, weight, outRoot);
    Pose_WeighChannels(a, b, 1.0f - weight, weight, out);
    Pose_CombinePresence(a, b, out);
}

// 0x82C512D0
void Pose_BlendAdditive(const Pose* a, const RootTransform* aRoot, const Pose* b, const RootTransform* bRoot,
                        float weight, Pose* out, RootTransform* outRoot)
{
    if (Pose_BoneCount(a))
        Pose_AddBones(a, b, weight, out);
    if (outRoot)
        RootTransform_BlendAdditive(aRoot, bRoot, weight, outRoot);
    Pose_WeighChannels(a, b, 1.0f, weight, out);
    Pose_CombinePresence(a, b, out);
}

// 0x82C51370
void Pose_BlendLayered(const Pose* a, const Pose* b, Pose* out, float weight)
{
    Pose_BlendBonesLayered(a, b, weight, out);
    Pose_BlendChannels(a, b, weight, out);
    Pose_CombinePresence(a, b, out);
}

// 0x82C513E0
void Pose_BlendLayeredAdditive(const Pose* a, const Pose* b, Pose* out, float weight)
{
    Pose_AddBonesLayered(a, b, weight, out);
    Pose_BlendChannels(a, b, weight, out);
    Pose_CombinePresence(a, b, out);
}

// 0x821E5D18
void Pose_BlendWherePresent(const Pose* a, const Pose* b, Pose* out, float weight)
{
    Pose_BlendBonesWherePresent(a, b, weight, out);
    Pose_BlendChannels(a, b, weight, out);
    Pose_CombinePresence(a, b, out);
}

// 0x82C51438
void Pose_BlendWherePresentAdditive(const Pose* a, const Pose* b, Pose* out, float weight)
{
    Pose_AddBonesWherePresent(a, b, weight, out);
    Pose_BlendChannels(a, b, weight, out);
    Pose_CombinePresence(a, b, out);
}

// 0x82C51490. Only the mask's bones are blended, every float straight, rotations too.
void Pose_BlendMasked(const Pose* a, const Pose* b, Pose* out, float weight, const uint16_t* mask)
{
    const PoseBone* aBones = Bones(a);
    const PoseBone* bBones = Bones(b);
    PoseBone* outBones = Bones(out);
    if (outBones != aBones)
        std::memcpy(outBones, aBones, sizeof(PoseBone) * Pose_BoneCount(a));
    for (; *mask != 0xFFFF; ++mask)
    {
        const float* const fa = &aBones[*mask].rotation.x;
        const float* const fb = &bBones[*mask].rotation.x;
        float* const fo = &outBones[*mask].rotation.x;
        for (int i = 0; i < 12; ++i)
            fo[i] = fa[i] * (1.0f - weight) + fb[i] * weight;
    }
    Pose_BlendChannels(a, b, weight, out);
}

// 0x82C515B8
void Pose_BlendMaskedAdditive(const Pose* a, const Pose* b, Pose* out, float weight, const uint16_t* mask)
{
    const PoseBone* aBones = Bones(a);
    const PoseBone* bBones = Bones(b);
    PoseBone* outBones = Bones(out);
    if (outBones != aBones)
        std::memcpy(outBones, aBones, sizeof(PoseBone) * Pose_BoneCount(a));
    for (; *mask != 0xFFFF; ++mask)
        AddBoneScalar(aBones[*mask], bBones[*mask], weight, &outBones[*mask]);
    Pose_BlendChannels(a, b, weight, out);
}

// 0x821C4290
AnimNode::AnimNode(Pose* pose, uint16_t count, AnimNode** storage)
    : pose(pose), scratch(nullptr), scratchBytes(0), childrenVersion(0), children(nullptr), childCount(0), ownsChildArray(0)
{
    SetChildCapacity(count, storage);
}

// 0x82274650
// 0x826C9AD0 is its deleting form.
AnimNode::~AnimNode()
{
    if (ownsChildArray)
        AnimFree(children, 4);
}

// 0x822235C8
const uint8_t* AnimNode::Motion()
{
    const uint8_t* motion = pose->undoParentScaleBits;
    for (uint32_t i = 0; !motion && i < childCount; ++i)
        motion = children[i]->Motion();
    return motion;
}

// 0x821C4180
void AnimNode::SetChildCapacity(uint16_t count, AnimNode** storage)
{
    if (!ownsChildArray || storage || count != childCount)
    {
        if (ownsChildArray)
            AnimFree(children, 4);
        childCount = count;
        children = storage;
        ownsChildArray = count && !storage;
        if (ownsChildArray)
            children = static_cast<AnimNode**>(AnimAlloc(sizeof(AnimNode*) * count, 0));
    }
    ++childrenVersion;
}

// The deleting destructors (0x826C9AD0 and the rest) give the block back to the anim allocator.
void AnimNode::operator delete(void* block)
{
    AnimFree(block, 4);
}

BindPoseNode::BindPoseNode(const AnimNode* player) : AnimNode(&ownPose, 0, nullptr)
{
    BindPoseNode_ctor(&ownPose, player);
}

// 0x826CBAB8
BindPoseNode::~BindPoseNode()
{
    AnimCrossfade_DefaultFree(&ownPose);
}

// 0x82216088
void BindPoseNode::Advance(float)
{
    RootTransform* transform;
    RootTransform* motion;
    Pose_GetRootTransform(&ownPose, &transform);
    Pose_GetRootMotion(&ownPose, &motion);
    ResetRoot(transform);
    ResetRoot(motion);
}

// 0x8224F080
void BindPoseNode::Evaluate()
{
    uint8_t* buffer;
    Pose_GetBuffer(&ownPose, &buffer);
    if (buffer)
        Pose_SetBindPose(&ownPose);
}

// 0x821C4030
AnimCrossfade::AnimCrossfade(int32_t flags, AnimNode* from, AnimNode* to, const AnimNode* poseOwner, float start,
                             float target, float duration, const uint16_t* mask)
    : AnimNode(poseOwner->pose, 2, childStorage)
{
    weightRange = target - start;
    targetWeight = target;
    this->duration = duration;
    boneMask = mask;
    elapsed = 0.0f;
    curve = static_cast<uint16_t>(flags / 6);
    blendMode = static_cast<uint16_t>(flags % 6);
    unbuiltPose.depthEnds = nullptr;
    fadeFlags = 0;
    if (children[0] != from)
    {
        children[0] = from;
        ++childrenVersion;
    }
    if (children[1] != to)
    {
        children[1] = to;
        ++childrenVersion;
    }
    if (const uint16_t* bone = boneMask)
    {
        for (; *bone != 0xFFFF; ++bone)
        {
            if (!*bone)
            {
                fadeFlags |= 0x10;
                break;
            }
        }
    }
}

// 0x821B0988
AnimCrossfade::~AnimCrossfade()
{
    AnimCrossfade_DefaultFree(&unbuiltPose);
}

// 0x8221F470
float AnimCrossfade_Weight(const AnimCrossfade* fade)
{
    if (fade->elapsed >= fade->duration)
        return fade->targetWeight;
    float t = fade->elapsed / fade->duration;
    switch (fade->curve)
    {
    case 1:
        t = 1.0f - Math_PolynomialCos(fade->elapsed / fade->duration * 1.5707964f);
        break;
    case 2:
        t = Math_PolynomialCos((fade->elapsed / fade->duration - 1.0f) * 1.5707964f);
        break;
    case 3:
        t = (1.0f - Math_PolynomialCos(fade->elapsed / fade->duration * 3.1415927f)) * 0.5f;
        break;
    }
    return (t - 1.0f) * fade->weightRange + fade->targetWeight;
}

// 0x826CB998. Fades from the weight now to the target.
void AnimCrossfade_SetFade(AnimCrossfade* fade, float target, float duration)
{
    const float range = target - AnimCrossfade_Weight(fade);
    fade->targetWeight = target;
    fade->weightRange = range;
    fade->elapsed = 0.0f;
    fade->duration = range != 0.0f ? duration : 0.0f;
    if (range == 0.0f || fade->duration <= 0.0f)
        fade->fadeFlags |= 0x20;
    else
        fade->fadeFlags &= ~0x20;
}

// 0x8221F300. At a weight of 0 or 1 only one child is kept, unless the roots or the blend need both.
void AnimCrossfade::Update(float dt)
{
    elapsed += dt;
    const float weight = AnimCrossfade_Weight(this);
    AnimNode** single = nullptr;
    if (weight == 0.0f)
    {
        if (!((fadeFlags & 1) && (fadeFlags & 2)) && !((fadeFlags & 4) && (fadeFlags & 8)))
            single = &childStorage[0];
    }
    else if (weight == 1.0f && !((fadeFlags & 1) && !(fadeFlags & 2)) && !((fadeFlags & 4) && !(fadeFlags & 8)) &&
             !((boneMask || blendMode) && (!(fadeFlags & 0x40) || blendMode != 2)))
        single = &childStorage[1];
    if (single)
    {
        if (childCount != 1 || children[0] != *single)
            SetChildCapacity(1, single);
    }
    else if (childCount != 2)
        SetChildCapacity(2, childStorage);
    if (weight == targetWeight)
        fadeFlags |= 0x20;
    else
        fadeFlags &= ~0x20;
}

// 0x822154F8. The Xbox picks the child the root comes from through children, past its end while only the second
// child is kept; childStorage is the same array otherwise.
void AnimCrossfade::Advance(float)
{
    RootTransform* own;
    Pose_GetRootTransform(pose, &own);
    RootTransform* a;
    Pose_GetRootTransform(children[0]->pose, &a);
    if (childCount == 1)
    {
        if (own != a)
            std::memcpy(own, a, sizeof(RootTransform));
    }
    else
    {
        RootTransform* b;
        Pose_GetRootTransform(children[1]->pose, &b);
        if (own != a && own != b)
            ResetRoot(own);
        bool blend = false;
        bool add = false;
        bool copy = false;
        switch (blendMode)
        {
        case 0:
            blend = !boneMask || (fadeFlags & 0x10);
            copy = !blend;
            break;
        case 1:
            add = !boneMask || (fadeFlags & 0x10);
            copy = !add;
            break;
        case 2:
        case 4:
            blend = (fadeFlags & 0x40) != 0;
            copy = !blend;
            break;
        case 3:
        case 5:
            add = (fadeFlags & 0x40) != 0;
            copy = !add;
            break;
        }
        if (blend)
            RootTransform_Blend(a, b, AnimCrossfade_Weight(this), own);
        else if (add)
            RootTransform_BlendAdditive(a, b, AnimCrossfade_Weight(this), own);
        else if (copy && own != a)
            std::memcpy(own, a, sizeof(RootTransform));
    }
    if (fadeFlags & 1)
    {
        RootTransform* source;
        Pose_GetRootTransform(childStorage[(fadeFlags & 2) ? 1 : 0]->pose, &source);
        own->rotation[0] = source->rotation[0];
        own->rotation[1] = source->rotation[1];
        own->rotation[2] = source->rotation[2];
        own->rotationW = source->rotationW;
        own->usesQuaternion = source->usesQuaternion;
        own->flags = static_cast<uint8_t>((own->flags & 0xF0) | (source->flags & 0x0F));
    }
    if (fadeFlags & 4)
    {
        RootTransform* source;
        Pose_GetRootTransform(childStorage[(fadeFlags & 8) ? 1 : 0]->pose, &source);
        own->translation[0] = source->translation[0];
        own->translation[1] = source->translation[1];
        own->translation[2] = source->translation[2];
        own->flags = static_cast<uint8_t>((source->flags & 0x70) | (own->flags & 0x8F));
    }
    Pose_AccumulateRootMotion(this);
}

// 0x8220FA50
void AnimCrossfade::Evaluate()
{
    if (childCount == 1)
    {
        uint8_t* own;
        uint8_t* child;
        Pose_GetBuffer(pose, &own);
        Pose_GetBuffer(children[0]->pose, &child);
        if (own != child)
            std::memcpy(own, child, Pose_BufferSize(children[0]->pose));
    }
    else
    {
        Pose* const out = pose;
        const Pose* const b = children[1]->pose;
        const Pose* const a = children[0]->pose;
        if (AnimCrossfade_ChannelPresence(b, 0))
            fadeFlags |= 0x40;
        else
            fadeFlags &= ~0x40;
        const float weight = AnimCrossfade_Weight(this);
        switch (blendMode)
        {
        case 0:
            if (boneMask)
                Pose_BlendMasked(a, b, out, weight, boneMask);
            else
                Pose_Blend(a, nullptr, b, nullptr, weight, out, nullptr);
            break;
        case 1:
            if (boneMask)
                Pose_BlendMaskedAdditive(a, b, out, weight, boneMask);
            else
                Pose_BlendAdditive(a, nullptr, b, nullptr, weight, out, nullptr);
            break;
        case 2:
            if (fadeFlags & 0x40)
                Pose_Blend(a, nullptr, b, nullptr, weight, out, nullptr);
            else
                Pose_BlendLayered(a, b, out, weight);
            break;
        case 3:
            if (fadeFlags & 0x40)
                Pose_BlendAdditive(a, nullptr, b, nullptr, weight, out, nullptr);
            else
                Pose_BlendLayeredAdditive(a, b, out, weight);
            break;
        case 4:
            Pose_BlendWherePresent(a, b, out, weight);
            break;
        case 5:
            Pose_BlendWherePresentAdditive(a, b, out, weight);
            break;
        }
    }
    if (fadeFlags & 4)
    {
        // The root bone's translation comes from the child the root translation does.
        PoseBone* const own = Bones(pose);
        own[0].translation = Bones(childStorage[(fadeFlags & 8) ? 1 : 0]->pose)[0].translation;
    }
}

// 0x82273378. Deletes the oldest node if the queue owns it, and the fade out of it.
void AnimPlayer_ReleaseOldest(AnimQueue* queue)
{
    const uint8_t i = queue->oldest;
    if (QueueBit(queue->ownedBits, i) && queue->nodes[i])
        delete queue->nodes[i];
    if (queue->fades[i])
        delete queue->fades[i];
    queue->nodes[i] = nullptr;
    queue->fades[i] = nullptr;
    queue->ownedBits &= static_cast<uint8_t>(~(1 << (i & 7)));
    queue->copiedBits &= static_cast<uint8_t>(~(1 << (i & 7)));
    queue->needsGather = 1;
}

// 0x821C9708. Without a fade every node goes; otherwise the newest fades to the new one, the oldest
// dropped when all four slots are taken.
void AnimPlayer_Push(AnimQueue* queue, AnimNode* node, float fade, int32_t flags)
{
    queue->timeSincePush = 0.0f;
    queue->idlePushTime = 0.0f;
    if (fade <= 0.0f)
    {
        while (queue->oldest != queue->newest)
        {
            AnimPlayer_ReleaseOldest(queue);
            queue->oldest = (queue->oldest + 1) & 3;
        }
        AnimPlayer_ReleaseOldest(queue);
    }
    else
    {
        void* const block = AnimAlloc(sizeof(AnimCrossfade), 0);
        AnimCrossfade* const crossfade =
            block ? new (block) AnimCrossfade(flags, queue, node, queue, 0.0f, 1.0f, fade, queue->boneMask) : nullptr;
        queue->fades[queue->newest] = crossfade;
        queue->newest = (queue->newest + 1) & 3;
        if (queue->newest == queue->oldest)
        {
            AnimPlayer_ReleaseOldest(queue);
            queue->oldest = (queue->oldest + 1) & 3;
        }
    }
    queue->nodes[queue->newest] = node;
    queue->fades[queue->newest] = nullptr;
    queue->needsGather = 1;
}

// 0x821C9698. The queue deletes the node once it's done with it.
void AnimPlayer_Play(AnimQueue* queue, AnimNode* node, float fade, int32_t flags)
{
    AnimPlayer_Push(queue, node, fade, flags);
    const uint8_t bit = static_cast<uint8_t>(1 << (queue->newest & 7));
    queue->ownedBits |= bit;
    queue->copiedBits &= static_cast<uint8_t>(~bit);
}

// 0x826CB928. The node is stepped and evaluated by its owner; the queue only copies its pose.
void AnimPlayer_PlayUnowned(AnimQueue* queue, AnimNode* node, float fade, int32_t flags)
{
    AnimPlayer_Push(queue, node, fade, flags);
    const uint8_t bit = static_cast<uint8_t>(1 << (queue->newest & 7));
    queue->ownedBits &= static_cast<uint8_t>(~bit);
    queue->copiedBits |= bit;
}

// 0x826CBA50
void* AnimPlayer_DefaultAlloc()
{
    return AnimAlloc(sizeof(BindPoseNode), 0);
}

AnimQueue::AnimQueue(const RenderGraph* graph) : AnimNode(&ownPose, 0, nullptr)
{
    ownedBits = 0;
    copiedBits = 0;
    newest = 0;
    oldest = 0;
    boneMask = nullptr;
    Pose_InitFromRenderGraph(&ownPose, graph);
    idleNode = nullptr;
    timeSincePush = 0.0f;
    idlePushTime = 0.0f;
    for (int i = 0; i < 4; ++i)
    {
        nodes[i] = nullptr;
        fades[i] = nullptr;
    }
    void* const block = AnimPlayer_DefaultAlloc();
    BindPoseNode* const node = block ? new (block) BindPoseNode(this) : nullptr;
    nodes[0] = node;
    gatheredVersions[0] = node->childrenVersion;
    fades[0] = nullptr;
    needsGather = 0;
    bindPoseNode = node;
    ownedBits |= 1;
}

AnimQueue::AnimQueue(const AnimNode* poseSource) : AnimNode(&ownPose, 0, nullptr)
{
    ownedBits = 0;
    copiedBits = 0;
    newest = 0;
    oldest = 0;
    boneMask = nullptr;
    BindPoseNode_ctor(&ownPose, poseSource);
    idleNode = nullptr;
    timeSincePush = 0.0f;
    idlePushTime = 0.0f;
    for (int i = 0; i < 4; ++i)
    {
        nodes[i] = nullptr;
        fades[i] = nullptr;
    }
    void* const block = AnimPlayer_DefaultAlloc();
    BindPoseNode* const node = block ? new (block) BindPoseNode(this) : nullptr;
    nodes[0] = node;
    gatheredVersions[0] = node->childrenVersion;
    fades[0] = nullptr;
    needsGather = 0;
    bindPoseNode = node;
    ownedBits |= 1;
}

// 0x826CB5D0 is the deleting form: the destructor and Mem_Free.
// 0x826CB660
AnimQueue::~AnimQueue()
{
    while (oldest != newest)
    {
        AnimPlayer_ReleaseOldest(this);
        oldest = (oldest + 1) & 3;
    }
    AnimPlayer_ReleaseOldest(this);
    AnimCrossfade_DefaultFree(&ownPose);
}

// 0x82215B78. Steps the nodes and fades, drops the nodes faded out, and gathers the children again when any
// node's changed.
void AnimQueue::Update(float dt)
{
    timeSincePush += dt;
    if (idlePushTime > 0.0f && timeSincePush >= idlePushTime)
    {
        const float elapsed = timeSincePush >= idleFade ? idleFade : timeSincePush;
        if (idleNode)
            AnimPlayer_PlayUnowned(this, idleNode, idleFade, idleFlags);
        else
        {
            void* const block = AnimPlayer_DefaultAlloc();
            BindPoseNode* const node = block ? new (block) BindPoseNode(this) : nullptr;
            AnimPlayer_Play(this, node, idleFade, idleFlags);
            bindPoseNode = node;
        }
        if (idleFade > 0.0f)
        {
            AnimCrossfade* const fade = fades[(newest - 1) & 3];
            fade->targetWeight = elapsed / idleFade;
            fade->weightRange = 0.0f;
            fade->duration = 0.0f;
            fade->elapsed = 0.0f;
            fade->fadeFlags |= 0x20;
            AnimCrossfade_SetFade(fade, 1.0f, idleFade - elapsed);
        }
    }
    for (uint32_t i = oldest;; i = (i + 1) & 3)
    {
        if (!QueueBit(copiedBits, i))
            nodes[i]->Update(dt);
        if (i == newest)
            break;
    }
    for (uint32_t i = oldest; i != newest; i = (i + 1) & 3)
    {
        fades[i]->Update(dt);
        if (fades[i]->fadeFlags & 0x20)
        {
            const uint32_t next = (i + 1) & 3;
            while (oldest != next)
            {
                AnimPlayer_ReleaseOldest(this);
                oldest = (oldest + 1) & 3;
            }
        }
    }
    if (!needsGather)
    {
        for (uint32_t i = oldest;; i = (i + 1) & 3)
        {
            if (nodes[i]->childrenVersion != gatheredVersions[i])
            {
                needsGather = 1;
                break;
            }
            if (i == newest)
                break;
        }
    }
    if (needsGather)
    {
        // 0x826CB4F8 grows the pooled list the Xbox gathers into; each child once, in order.
        std::vector<AnimNode*> children;
        auto add = [&children](AnimNode* node) {
            for (AnimNode* const child : children)
                if (child == node)
                    return;
            children.push_back(node);
        };
        for (uint32_t i = oldest;; i = (i + 1) & 3)
        {
            AnimNode* const node = nodes[i];
            if (QueueBit(copiedBits, i))
                add(node);
            else
                for (int32_t j = node->childCount - 1; j >= 0; --j)
                    add(node->children[j]);
            gatheredVersions[i] = node->childrenVersion;
            if (i == newest)
                break;
        }
        const uint16_t count = static_cast<uint16_t>(children.size());
        if (count != childCount)
            SetChildCapacity(count, nullptr);
        for (int32_t i = count - 1; i >= 0; --i)
        {
            if (this->children[i] != children[i])
            {
                this->children[i] = children[i];
                ++childrenVersion;
            }
        }
        needsGather = 0;
    }
    Pose_AccumulateRootMotion(this);
}

// 0x82215920. The oldest node's root, then each fade's over it.
void AnimQueue::Advance(float dt)
{
    for (uint32_t i = this->oldest;; i = (i + 1) & 3)
    {
        if (!QueueBit(copiedBits, i))
            nodes[i]->Advance(dt);
        if (i == newest)
            break;
    }
    uint32_t previous = this->oldest;
    for (uint32_t j = previous;; j = (j + 1) & 3)
    {
        if (j == previous)
        {
            RootTransform* own;
            RootTransform* oldest;
            Pose_GetRootTransform(pose, &own);
            Pose_GetRootTransform(nodes[j]->pose, &oldest);
            std::memcpy(own, oldest, sizeof(RootTransform));
        }
        else
            fades[previous]->Advance(dt);
        if (j == newest)
            break;
        previous = j;
    }
    Pose_AccumulateRootMotion(this);
}

// 0x82210CF0. One node evaluates straight into the queue's buffer. With more, each node the queue owns is
// evaluated into a buffer of its own carved from the scratch, then the fades blend them in turn into the queue's.
void AnimQueue::Evaluate()
{
    if (oldest == newest)
    {
        AnimNode* const node = nodes[newest];
        uint8_t* own;
        Pose_GetBuffer(pose, &own);
        if (QueueBit(copiedBits, newest))
        {
            uint8_t* source;
            Pose_GetBuffer(node->pose, &source);
            std::memcpy(own, source, Pose_BufferSize(node->pose));
        }
        else
        {
            Pose_SetBuffer(node->pose, own);
            node->scratch = this->scratch;
            node->scratchBytes = this->scratch ? scratchBytes : 0;
            node->Evaluate();
            Pose_SetBuffer(node->pose, nullptr);
            node->scratch = nullptr;
            node->scratchBytes = 0;
        }
        return;
    }

    bool done = false;
    const uint32_t poseSize = Align16(Pose_BufferSize(pose));
    uint32_t i = oldest;
    uint32_t childScratch = 0;
    uint8_t* records[4] = {};
    int32_t owned = !QueueBit(copiedBits, i);
    for (uint32_t k = i; k != newest;)
    {
        k = (k + 1) & 3;
        owned += !QueueBit(copiedBits, k);
    }
    if (owned > 0)
    {
        const uint32_t onlyFirst = owned <= 1 && !QueueBit(copiedBits, i) ? 1 : 0;
        childScratch = (scratchBytes - (1 - onlyFirst) * poseSize - 16) & ~15u;
    }
    uint8_t* cursor = this->scratch;
    int32_t evaluated = 0;
    for (;;)
    {
        if (!QueueBit(copiedBits, i))
        {
            uint8_t* out = cursor;
            if (i == oldest)
                Pose_GetBuffer(pose, &out);
            uint8_t* const base = cursor + (i == oldest ? 0 : poseSize);
            AnimNode* const node = nodes[i];
            records[i] = base + childScratch;
            cursor = base + childScratch + 16;
            Pose_SetBuffer(node->pose, out);
            node->scratchBytes = base ? childScratch : 0;
            node->scratch = base;
            node->Evaluate();
            ++evaluated;
        }
        if (i == newest)
        {
            done = true;
            break;
        }
        i = (i + 1) & 3;
        if (evaluated >= 1)
            break;
    }
    if (!records[oldest])
    {
        uint8_t* source;
        uint8_t* own;
        Pose_GetBuffer(nodes[oldest]->pose, &source);
        Pose_GetBuffer(pose, &own);
        std::memcpy(own, source, Pose_BufferSize(nodes[oldest]->pose));
    }
    uint32_t previous = oldest;
    for (uint32_t j = previous;; j = (j + 1) & 3)
    {
        if (j != previous)
            fades[previous]->Evaluate();
        if (uint8_t* const record = records[j])
        {
            if (!done)
            {
                bool found = !QueueBit(copiedBits, i);
                while (!found && i != newest)
                {
                    i = (i + 1) & 3;
                    found = !QueueBit(copiedBits, i);
                }
                if (!found)
                    done = true;
                else
                {
                    uint8_t* out = cursor;
                    if (j != previous)
                        Pose_GetBuffer(nodes[j]->pose, &out);
                    if (j == previous)
                        cursor += poseSize;
                    AnimNode* const node = nodes[i];
                    uint8_t* const scratch = nodes[j]->scratch;
                    records[i] = record;
                    Pose_SetBuffer(node->pose, out);
                    node->scratch = scratch;
                    node->scratchBytes = scratch ? childScratch : 0;
                    *reinterpret_cast<AnimNode**>(record) = node;
                    node->Evaluate();
                    if (i == newest)
                        done = true;
                    else
                        i = (i + 1) & 3;
                }
            }
            AnimNode* const node = nodes[j];
            Pose_SetBuffer(node->pose, nullptr);
            records[j] = nullptr;
            node->scratch = nullptr;
            node->scratchBytes = 0;
        }
        if (j == newest)
            break;
        previous = j;
    }
}

// 0x82223650
const uint8_t* AnimQueue::Motion()
{
    return nodes[newest]->Motion();
}

// 0x8221BC70. The most any owned node needs, then a pose buffer unless only the oldest is owned, then a record.
uint32_t AnimQueue::ScratchSize()
{
    uint32_t largest = 0;
    int32_t owned = 0;
    for (uint32_t i = oldest;; i = (i + 1) & 3)
    {
        if (!QueueBit(copiedBits, i))
        {
            ++owned;
            const uint32_t size = Align16(nodes[i]->ScratchSize());
            if (largest <= size)
                largest = size;
        }
        if (i == newest)
            break;
    }
    if (owned <= 0)
        return 0;
    const uint32_t onlyFirst = owned <= 1 && !QueueBit(copiedBits, oldest) ? 1 : 0;
    return Align16(Pose_BufferSize(pose)) * (1 - onlyFirst) + largest + 16;
}

// 0x826C9B60
AnimPlayer::AnimPlayer(const RenderGraph* graph, RenderGraphInstanceData* data, RenderGraphEffects* effects)
    : AnimQueue(graph)
{
    renderGraph = graph;
    instanceData = data;
    boneCallbacks = nullptr;
    hookedBones = nullptr;
    boneHooks = nullptr;
    hookCount = 0;
    isApplied = 0;
    this->effects = effects;
    if (graph->animProperties)
        RenderGraph_GetAnimPropertyCount(graph);
    boneCount = static_cast<uint16_t>(RenderGraph_GetBoneCount(graph));
    const uint32_t matrices = (static_cast<uint32_t>(boneCount) << 6) & 0x3FFFC0;
    auto* const block = static_cast<uint8_t*>(AnimAlloc(Align16(Pose_BufferSize(pose)) + matrices, 0, 16));
    boneMatrices = reinterpret_cast<Matrix44*>(block);
    Pose_SetBuffer(pose, block + matrices);
    if (const Skeleton* const skeleton = CaffAt<const Skeleton>(RenderGraph_GetSkeleton(renderGraph)))
    {
        uint32_t properties = 0;
        Skeleton_GetChannelProperties(skeleton, 1, &properties);
        if (properties)
        {
            for (int32_t i = 0; i < Skeleton_GetFloatChannelCount(skeleton); ++i)
            {
                const RenderGraphProperty* property = nullptr;
                RenderGraphProperties_GetAt(CaffAt<const RenderGraphProperties>(properties), i, &property);
                if (!property || !property->name)
                    continue;
                float* channel = nullptr;
                Pose_FloatChannel(pose, i, &channel);
                if (channel)
                    AnimPlayer_BindNamedParameter(renderGraph, instanceData, CaffAt<const char>(property->name), channel);
            }
        }
    }
    AnimPlayer_ComputePose(this);
    if (effects)
        AnimPlayer_BindEffectChannels(this, effects);
}

// 0x826C9E10 is the deleting form: the destructor and Mem_Free.
// 0x826C9EA0. Unbinds the named parameters and the effects' channels, then frees the matrices.
AnimPlayer::~AnimPlayer()
{
    const uint32_t count = RenderGraph_GetAnimPropertyCount(renderGraph);
    for (uint32_t i = 0; i < count; ++i)
    {
        uint32_t name = 0;
        RenderGraph_GetAnimPropertyName(renderGraph, static_cast<int32_t>(i), &name);
        AnimPlayer_BindNamedParameter(renderGraph, instanceData, CaffAt<const char>(name), nullptr);
    }
    if (effects)
    {
        const uint32_t emitters = RenderGraphEffects_GetEmitterCount(effects);
        for (uint32_t i = 0; i < emitters; ++i)
            RenderGraphEffects_BindEmitterChannels(effects, i, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
        const uint32_t colors = RenderGraphEffects_GetColourCount(effects);
        for (uint32_t i = 0; i < colors; ++i)
            for (const float*& channel : effects->colours[i].channels)
                channel = nullptr;
    }
    AnimFree(boneMatrices, 4);
    if (boneCallbacks)
        AnimFree(const_cast<AnimBoneCallback*>(boneCallbacks), 4);
}

namespace
{
// 0x821CF600. The callback of every hooked bone, handing it to its hook.
void AnimPlayer_PlaceHookedBone(const Matrix44* parent, const Matrix44* local, Matrix44* out, void* context, uint32_t bone,
                       uint16_t index)
{
    const auto* const player = static_cast<const AnimPlayer*>(context);
    const AnimBoneHookEntry& entry = player->boneHooks[index];
    entry.hook->PlaceBone(player->renderGraph, bone, entry.context, parent, local, out);
}

// Points the player at a new block for its hookCount hooks: the callbacks, the hooks, then the 0xFFFF-ended bones.
void AllocBoneHooks(AnimPlayer* player, AnimBoneHookEntry** entries, uint16_t** bones)
{
    const uint32_t count = player->hookCount;
    const uint32_t size =
        count * (sizeof(AnimBoneCallback) + sizeof(AnimBoneHookEntry)) + (count + 1) * sizeof(uint16_t);
    auto* const callbacks = static_cast<AnimBoneCallback*>(AnimAlloc(size, 0));
    for (uint32_t i = 0; i < count; ++i)
        callbacks[i] = AnimPlayer_PlaceHookedBone;
    *entries = reinterpret_cast<AnimBoneHookEntry*>(callbacks + count);
    *bones = reinterpret_cast<uint16_t*>(*entries + count);
    player->boneCallbacks = callbacks;
    player->boneHooks = *entries;
    player->hookedBones = *bones;
}
} // namespace

// 0x826CA058
void AnimPlayer_HookBone(AnimPlayer* player, uint16_t bone, const AnimBoneHook* hook, void* context)
{
    const AnimBoneCallback* const old = player->boneCallbacks;
    const uint16_t* from = player->hookedBones;
    const AnimBoneHookEntry* fromEntry = player->boneHooks;
    ++player->hookCount;
    AnimBoneHookEntry* entry;
    uint16_t* to;
    AllocBoneHooks(player, &entry, &to);
    while (from && *from < bone)
    {
        *to++ = *from++;
        *entry++ = *fromEntry++;
    }
    *to++ = bone;
    *entry++ = {hook, context};
    while (from && *from != 0xFFFF)
    {
        *to++ = *from++;
        *entry++ = *fromEntry++;
    }
    *to = 0xFFFF;
    if (old)
        AnimFree(const_cast<AnimBoneCallback*>(old), 4);
}

// 0x826CA230. The bone has to be hooked; the last hook to go takes the block with it.
void AnimPlayer_UnhookBone(AnimPlayer* player, uint16_t bone)
{
    const AnimBoneCallback* const old = player->boneCallbacks;
    const uint16_t* from = player->hookedBones;
    const AnimBoneHookEntry* fromEntry = player->boneHooks;
    if (--player->hookCount == 0)
    {
        player->boneCallbacks = nullptr;
        player->hookedBones = nullptr;
        player->boneHooks = nullptr;
        AnimFree(const_cast<AnimBoneCallback*>(old), 4);
        return;
    }
    AnimBoneHookEntry* entry;
    uint16_t* to;
    AllocBoneHooks(player, &entry, &to);
    while (*from < bone)
    {
        *to++ = *from++;
        *entry++ = *fromEntry++;
    }
    ++from;
    ++fromEntry;
    while (*from != 0xFFFF)
    {
        *to++ = *from++;
        *entry++ = *fromEntry++;
    }
    *to = 0xFFFF;
    if (old)
        AnimFree(const_cast<AnimBoneCallback*>(old), 4);
}

void AnimPlayer_ClearBoneHooks(AnimPlayer* player)
{
    const AnimBoneCallback* const old = player->boneCallbacks;
    player->boneCallbacks = nullptr;
    player->hookedBones = nullptr;
    player->boneHooks = nullptr;
    player->hookCount = 0;
    if (old)
        AnimFree(const_cast<AnimBoneCallback*>(old), 4);
}

// 0x82216218
void AnimPlayer_Step(AnimNode* player, float dt)
{
    player->Update(dt);
    player->Advance(dt);
}

// 0x822122A0. Evaluates the pose into scratch from the anim allocator, then builds the bone matrices.
void AnimPlayer_ComputePose(AnimPlayer* player)
{
    const uint32_t size = Align16(player->ScratchSize());
    auto* const scratch = static_cast<uint8_t*>(AnimAlloc(size, 1, 16));
    player->scratch = scratch;
    player->scratchBytes = scratch ? size : 0;
    player->Evaluate();
    Pose* const pose = player->pose;
    SkeletonBone* bones;
    ModelInstance_GetBoneArray(player->renderGraph, &bones);
    pose->bones = bones;
    Pose_SetBoneCallbacks(pose, player->boneCallbacks, player, player->hookedBones);
    const uint8_t* const motion = pose->undoParentScaleBits;
    pose->undoParentScaleBits = player->Motion();
    pose->boneMatrices = player->boneMatrices;
    Pose_ComputeBoneMatrices(pose);
    player->isApplied &= ~1;
    player->scratch = nullptr;
    player->scratchBytes = 0;
    AnimFree(scratch, 5);
    pose->undoParentScaleBits = motion;
}

// 0x8221AC00. Once per computed pose: the matrices less the bind offsets, transposed, become the model's bones.
void AnimPlayer_ApplyToModel(AnimPlayer* player, Matrix44* bones)
{
    const bool applied = player->isApplied & 1;
    player->isApplied |= 1;
    if (applied)
        return;
    std::memcpy(bones, player->boneMatrices, static_cast<size_t>(player->boneCount) << 6);
    RenderGraphInstanceData_SetLastBones(player->instanceData, bones);
    player->pose->boneMatrices = bones;
    AnimPlayer_ApplyInverseBindOffsets(player->pose);
    for (uint32_t i = 0; i < player->boneCount; ++i)
        Matrix_Transpose(&bones[i], &bones[i]);
}

// 0x826C99D0. The skeleton's counts, a depth list from the graph, every depth in range and the roots reset.
void Pose_InitFromRenderGraph(Pose* pose, const RenderGraph* graph)
{
    Pose_ctor(pose, nullptr);
    const Skeleton* const skeleton = CaffAt<const Skeleton>(RenderGraph_GetSkeleton(graph));
    Pose_SetBoneCount(pose, Skeleton_GetBoneCount(skeleton));
    Pose_SetFloatChannelCount(pose, Skeleton_GetFloatChannelCount(skeleton));
    Pose_SetExtraChannelCount(pose, Skeleton_GetExtraChannelCount(skeleton));
    SkeletonBone* bones;
    ModelInstance_GetBoneArray(graph, &bones);
    Pose_SetDepthEnds(pose, AnimPlayer_BuildDepthRemap(graph));
    Pose_SetDepth(pose, Pose_DepthCount(pose) - 1u);
    RootTransform* transform;
    RootTransform* motion;
    Pose_GetRootTransform(pose, &transform);
    Pose_GetRootMotion(pose, &motion);
    ResetRoot(transform);
    ResetRoot(motion);
}

// 0x826C9710. Entry d is the first bone, in order, deeper than d - 1; the list ends with the bone count.
uint16_t* AnimPlayer_BuildDepthRemap(const RenderGraph* graph)
{
    const uint32_t count = static_cast<uint32_t>(RenderGraph_GetBoneCount(graph));
    SkeletonBone* bones;
    ModelInstance_GetBoneArray(graph, &bones);
    auto depthOf = [bones](uint32_t bone) {
        uint32_t depth = 0;
        for (uint32_t parent = bones[bone].parent; parent != 0xFFFF; parent = bones[parent].parent)
            ++depth;
        return depth;
    };
    uint32_t deepest = 0;
    for (uint32_t i = 0; i < count; ++i)
        if (depthOf(i) > deepest)
            deepest = depthOf(i);
    auto* const remap = static_cast<uint16_t*>(AnimAlloc(2 * (deepest + 2), 0));
    remap[0] = 0;
    uint32_t next = 1;
    uint32_t best = 0;
    for (uint32_t i = 1; i < count; ++i)
    {
        const uint32_t depth = depthOf(i);
        if (depth > best)
        {
            best = depth;
            remap[next++] = static_cast<uint16_t>(i);
        }
    }
    remap[next] = static_cast<uint16_t>(count);
    return remap;
}

// 0x82209EE8. Word 8 + index of the skeleton: 1 is the float channels' properties, 2 the extra channels'.
void Skeleton_GetChannelProperties(const Skeleton* skeleton, int32_t index, uint32_t* out)
{
    *out = reinterpret_cast<const uint32_t*>(skeleton)[8 + index];
}

// 0x82BC4478
uint32_t RenderGraph_GetAnimPropertyCount(const RenderGraph* graph)
{
    return graph->animProperties ? RenderGraphProperties_GetCount(CaffAt<const RenderGraphProperties>(graph->animProperties)) : 0;
}

// 0x82BC4518
bool RenderGraph_GetAnimPropertyName(const RenderGraph* graph, int32_t index, uint32_t* name)
{
    if (!graph->animProperties)
        return false;
    const auto* const properties = CaffAt<const RenderGraphProperties>(graph->animProperties);
    if (index < 0 || index >= static_cast<int32_t>(RenderGraphProperties_GetCount(properties)))
        return false;
    const RenderGraphProperty* property;
    RenderGraphProperties_GetAt(properties, index, &property);
    *name = property->name;
    return true;
}

// 0x82BC4400. The parameter's offset in the instance data gets the value's address, the port's 32-bit form.
bool AnimPlayer_BindNamedParameter(const RenderGraph* graph, RenderGraphInstanceData* data, const char* name,
                                   const void* value)
{
    const RenderGraphProperty* property;
    if (!graph->animProperties ||
        !RenderGraphProperties_FindByName(CaffAt<const RenderGraphProperties>(graph->animProperties), name, 0, &property))
        return false;
    uint32_t offset;
    RenderGraphProperty_GetValueIfGiven(property, &offset);
    *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(data) + offset) = Caff_Address(value);
    return true;
}

// 0x82BC3680. The extra channel named "name.suffix" in the skeleton's extra channel properties.
bool AnimPlayer_FindExtraChannel(const RenderGraph* graph, const char* name, const char* suffix, uint32_t* out)
{
    const RenderGraphProperty* property = nullptr;
    char full[100];
    std::snprintf(full, sizeof(full), "%s.%s", name, suffix);
    full[99] = '\0';
    const Skeleton* const skeleton = CaffAt<const Skeleton>(graph->skeleton);
    if (!skeleton || !skeleton->extraChannelProperties)
        return false;
    RenderGraphProperties_FindByName(CaffAt<const RenderGraphProperties>(skeleton->extraChannelProperties), full, 0, &property);
    if (!property)
        return false;
    RenderGraphProperty_GetValue(property, out);
    return true;
}

// 0x82BC4AD8
uint32_t RenderGraphEffects_GetEmitterCount(const RenderGraphEffects* effects)
{
    return static_cast<uint32_t>(effects->asset->emitterCount);
}

// 0x82BC4AE8
uint32_t RenderGraphEffects_GetColourCount(const RenderGraphEffects* effects)
{
    return static_cast<uint32_t>(effects->asset->colourCount);
}

// 0x82BC4AF8
void RenderGraphEffects_BindEmitterChannels(RenderGraphEffects* effects, uint32_t index, const float* u, const float* v,
                                const float* framePosition, const float* turnX, const float* turnY, const float* rotation)
{
    RenderGraphEmitter& emitter = effects->emitters[index];
    emitter.offsetUChannel = u;
    emitter.offsetVChannel = v;
    emitter.frameChannel = framePosition;
    emitter.uvTurnChannel = rotation;
    emitter.turnXChannel = turnX;
    emitter.turnYChannel = turnY;
}

// 0x826CA438. Points each emitter's UV scroll and turn, and each colour's channels, at the pose's extra channels
// named for them; an emitter's fixed value keeps its channel unbound.
void AnimPlayer_BindEffectChannels(AnimPlayer* player, RenderGraphEffects* effects)
{
    uint32_t channel = 0;
    Skeleton_GetExtraChannelCount(CaffAt<const Skeleton>(RenderGraph_GetSkeleton(player->renderGraph)));
    const Pose* const pose = player->pose;
    const uint32_t emitters = RenderGraphEffects_GetEmitterCount(effects);
    for (uint32_t i = 0; i < emitters; ++i)
    {
        const RenderGraphEmitter& emitter = effects->emitters[i];
        const char* const name = CaffAt<const char>(emitter.desc->name);
        auto find = [&](const char* first, const char* second, float fixed) {
            float* bound = nullptr;
            if ((AnimPlayer_FindExtraChannel(player->renderGraph, name, first, &channel) ||
                 AnimPlayer_FindExtraChannel(player->renderGraph, name, second, &channel)) &&
                fixed == 0.0f)
                Pose_ExtraChannel(pose, channel, &bound);
            return bound;
        };
        const float* const u = find("offsetU", "translateFrameU", emitter.speeds[0]);
        const float* const v = find("offsetV", "translateFrameV", emitter.speeds[1]);
        const float* const rotation = find("rotateUV", "rotateFrame", emitter.speeds[2]);
        RenderGraphEffects_BindEmitterChannels(effects, i, u, v, nullptr, nullptr, nullptr, rotation);
    }
    const uint32_t colors = RenderGraphEffects_GetColourCount(effects);
    const auto* const descs = CaffAt<const RenderGraphColorDesc>(effects->asset->colourDescs);
    static const char* const kChannels[4] = {"red", "green", "blue", "alpha"};
    for (uint32_t i = 0; i < colors; ++i)
    {
        const char* const name = CaffAt<const char>(descs[i].name);
        float* bound[4];
        for (int c = 0; c < 4; ++c)
        {
            bound[c] = nullptr;
            if (AnimPlayer_FindExtraChannel(player->renderGraph, name, kChannels[c], &channel))
                Pose_ExtraChannel(pose, channel, &bound[c]);
        }
        for (int c = 0; c < 4; ++c)
            effects->colours[i].channels[c] = bound[c];
    }
}
