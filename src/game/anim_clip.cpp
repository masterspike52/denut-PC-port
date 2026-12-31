#include "game/anim_clip.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

#include "core/allocator.h"
#include "core/bit_array.h"
#include "core/caff.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/animation.h"
#include "game/entity_math.h"
#include "game/model_instance.h"

namespace
{

template <class T>
T* CaffAt(uint32_t address)
{
    return reinterpret_cast<T*>(Caff_Pointer(address));
}

void* AnimAlloc(uint32_t size, uint32_t type)
{
    AllocInfo info;
    AllocInfo_Init(&info, &type);
    return Allocator_OrDefault(g_animAllocator)->AllocObject(size, info);
}

void AnimFree(void* block, uint32_t type)
{
    AllocInfo info;
    AllocInfo_Init(&info, &type);
    Allocator_OrDefault(g_animAllocator)->Free(block, info);
}

const AnimRootRecord* RootRecord(const AnimClip* clip)
{
    return CaffAt<const AnimRootRecord>(clip->asset->rootRecord);
}

const AnimBlock* Block(const AnimAsset* asset, uint32_t index)
{
    const uint32_t blocks[3] = {asset->boneBlock, asset->channelBlock, asset->switchBlock};
    return CaffAt<const AnimBlock>(blocks[index]);
}

// The animated flags a root record gives a pose: rotation x, y, z and flag 8, then translation x, y, z.
uint8_t RootFlags(const AnimRootRecord* record)
{
    if (!record)
        return 0;
    uint8_t flags = record->rotationAnimated[0] ? 1 : 0;
    if (record->rotationAnimated[1])
        flags |= 2;
    if (record->rotationAnimated[2])
        flags |= 4;
    if (record->rotationFlag)
        flags |= 8;
    if (record->translationAnimated[0])
        flags |= 0x10;
    if (record->translationAnimated[1])
        flags |= 0x20;
    if (record->translationAnimated[2])
        flags |= 0x40;
    return flags;
}

// A quaternion's w from its x, y and z, 0 when they're already a unit or more.
float RebuildW(const float* q)
{
    const float rest = 1.0f - (q[2] * q[2] + (q[0] * q[0] + q[1] * q[1]));
    return rest > 0.0f ? Math_Sqrt(rest) : 0.0f;
}

float Dot4(const float* a, const float* b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
}

// The defaults a bone out of range takes: identity rotation, no translation, unit scale (0x82D7BEC0).
const float kBoneDefaults[12] = {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f};

extern const AnimBitstreamValue kBoneBlends[12];
extern const AnimBitstreamAfter kBoneAfterHeld[12];
extern const AnimBitstreamAfter kBoneAfterLerp[12];

// Euler_ToQuaternion's axis order per order value; the Xbox's 128-byte table repeats every 8 entries.
const uint8_t kEulerAxes[8][4] = {{0, 1, 2, 0}, {1, 2, 0, 0}, {2, 0, 1, 0}, {0, 0, 0, 0},
                                  {0, 2, 1, 0}, {1, 0, 2, 0}, {2, 1, 0, 0}, {0, 0, 0, 0}};

constexpr float kPi = 3.1415927f;
constexpr float kTwoPi = 6.2831855f;

} // namespace

// The codec table at 0x82D7BC80; the bitstream scratch is the same for the bone and plain forms.
const AnimCodec kAnimCodecs[8] = {
    {"QUAT_BITSTREAM", AnimClip_DecodeQuatBitstream, AnimClip_BitstreamScratchSize,
     AnimClip_QuatBitstreamInitScratch},
    {"BITSTREAM", AnimClip_DecodeBitstream, AnimClip_BitstreamScratchSize, AnimClip_BitstreamInitScratch},
    {"QUAT_UNCOMPRESSED", AnimClip_DecodeQuatUncompressed, nullptr, nullptr},
    {"UNCOMPRESSED", AnimClip_DecodeUncompressed, nullptr, nullptr},
    {"QUAT_BITSTREAM32", AnimClip_DecodeQuatBitstream, AnimClip_BitstreamScratchSize,
     AnimClip_QuatBitstreamInitScratch},
    {"BITSTREAM32", AnimClip_DecodeBitstream, AnimClip_BitstreamScratchSize, AnimClip_BitstreamInitScratch},
    {"QUAT_VARIABLE", AnimClip_DecodeQuatVariable, AnimClip_VariableScratchSize, AnimClip_VariableInitScratch},
    {"VARIABLE", AnimClip_DecodeVariable, AnimClip_VariableScratchSize, AnimClip_VariableInitScratch},
};

// 0x82241990. The node, its source and the clip's scratch share one block; the scratch the node allocated goes back.
Animation* Animation_Create(const AnimRef* ref, float time, float speed, int32_t mode)
{
    constexpr size_t kSourceOffset = (sizeof(Animation) + 15) & ~size_t{15};
    constexpr size_t kScratchOffset = (kSourceOffset + sizeof(AnimClipSource) + 15) & ~size_t{15};
    const auto* const asset = static_cast<const AnimAsset*>(ref->asset);
    AnimClip probe;
    AnimClip_ctor(&probe, asset);
    const uint32_t scratch = AnimClip_ScratchSize(&probe);
    auto* const block = static_cast<uint8_t*>(Mem_Alloc(static_cast<uint32_t>(kScratchOffset + scratch)));
    Animation* node = nullptr;
    if (block)
    {
        auto* const source = new (block + kSourceOffset) AnimClipSource;
        source->clipAsset = asset;
        source->eventAsset = nullptr;
        node = new (block) Animation(source, ref, time, speed, mode);
    }
    if (scratch)
    {
        AnimFree(node->scratchBlock, 4);
        node->scratchBlock = nullptr;
        AnimClip_SetScratch(&node->clip, block + kScratchOffset);
    }
    return node;
}

AnimClipNode::AnimClipNode(AnimClipSource* source, float time, float speed, int32_t mode)
    : AnimNode(&clipPose, 0, nullptr)
{
    this->source = source;
    AnimClipNode_InitPose(&clipPose, source->clipAsset);
    scratchBlock = nullptr;
    AnimClipNode_InitClip(this, source->clipAsset, source->eventAsset, time, speed, mode);
}

// 0x821DB900, AnimClipNode_ctor.
Animation::Animation(AnimClipSource* source, const AnimRef* ref, float time, float speed, int32_t mode)
    : AnimClipNode(source, time, speed, mode)
{
    assetId = ref->id ? *ref->id : 0;
    unk1D0 = 0.0f;
    loadedAsset = ref->asset;
}

// 0x8226FCF8. Releases the asset while it holds its id.
Animation::~Animation()
{
    if (assetId)
    {
        Asset_Release(loadedAsset);
        assetId = 0;
    }
}

// 0x826CA788 is the deleting form: the destructor and Mem_Free.
// 0x82274570
AnimClipNode::~AnimClipNode()
{
    float* floats = nullptr;
    AnimClip_GetSwitchValues(&clip, &floats);
    if (floats)
        AnimFree(floats, 4);
    if (scratchBlock)
        AnimFree(scratchBlock, 4);
    AnimCrossfade_DefaultFree(&clipPose);
}

// 0x82274AB8
void AnimClip_GetSwitchValues(const AnimClip* clip, float** out)
{
    *out = clip->switchValues;
}

// 0x8223CB80. Copies the asset's depth remap, sized by the deepest chain in its skeleton.
void AnimClipNode_InitPose(Pose* pose, const AnimAsset* asset)
{
    Pose_ctor(pose, nullptr);
    Pose_SetBoneCount(pose, asset->boneCount);
    Pose_SetFloatChannelCount(pose, asset->floatChannelCount);
    Pose_SetExtraChannelCount(pose, asset->extraChannelCount);
    if (asset->depthRemap)
    {
        const auto* const skeleton = CaffAt<const Skeleton>(asset->skeleton);
        const auto* const bones = CaffAt<const SkeletonBone>(skeleton->bones);
        uint32_t deepest = 0;
        for (uint32_t i = 0; i < skeleton->boneCount; ++i)
        {
            uint32_t depth = 0;
            for (uint32_t parent = bones[i].parent; parent != 0xFFFF; parent = bones[parent].parent)
                ++depth;
            if (depth > deepest)
                deepest = depth;
        }
        const uint32_t size = 2 * (deepest + 2);
        auto* const remap = static_cast<uint16_t*>(AnimAlloc(size, 0));
        std::memcpy(remap, CaffAt<const uint16_t>(asset->depthRemap), size);
        Pose_SetDepthEnds(pose, remap);
        Pose_SetDepth(pose, Pose_DepthCount(pose) - 1u);
    }
    RootTransform* transform;
    RootTransform* motion;
    Pose_GetRootTransform(pose, &transform);
    Pose_GetRootMotion(pose, &motion);
    std::memset(transform, 0, sizeof(RootTransform));
    std::memset(motion, 0, sizeof(RootTransform));
    motion->rotationW = 1.0f;
    transform->rotationW = 1.0f;
}

// 0x8223C828
void AnimClipNode_InitClip(AnimClipNode* node, const AnimAsset* asset, const AnimEventAsset* events, float time,
                           float speed, int32_t mode)
{
    AnimClip* const clip = &node->clip;
    std::memset(clip->rootEndTranslation, 0, sizeof(clip->rootEndTranslation));
    std::memset(clip->rootEndRotation, 0, sizeof(clip->rootEndRotation));
    clip->asset = nullptr;
    node->eventCursor.asset = nullptr;
    clip->rootEndRotation[3] = 1.0f;
    AnimClip_ctor(clip, asset);
    AnimClip_SetWrapMode(clip, mode);
    if (events)
        AnimEventCursor_Init(&node->eventCursor, events);
    AnimClipNode_SetSpeed(node, speed);
    AnimClipNode_SetTime(node, time, false);
    AnimClip_SetTarget(clip, &node->clipPose);
    if (AnimClip_GetSwitchCount(clip))
        AnimClip_SetSwitchValues(clip, static_cast<float*>(AnimAlloc(AnimClip_DefaultAlloc(clip), 0)));
    if (const uint32_t size = AnimClip_ScratchSize(clip))
    {
        node->scratchBlock = AnimAlloc(size, 0);
        AnimClip_SetScratch(clip, node->scratchBlock);
    }
}

// 0x82240540. Without a skeleton the pose takes its counts from the asset, at most 16 extra channels.
void AnimClip_ctor(AnimClip* clip, const AnimAsset* asset)
{
    clip->asset = asset;
    Pose* const pose = &clip->ownPose;
    Pose_ctor(pose, CaffAt<const Skeleton>(asset->skeleton));
    if (!clip->asset->skeleton)
    {
        Pose_SetBoneCount(pose, clip->asset->boneCount);
        Pose_SetFloatChannelCount(pose, clip->asset->floatChannelCount);
        Pose_SetExtraChannelCount(pose, std::min<uint16_t>(clip->asset->extraChannelCount, 16));
    }
    clip->blockScratch[0] = nullptr;
    clip->blockScratch[1] = nullptr;
    clip->blockScratch[2] = nullptr;
    clip->boneSubset = nullptr;
    clip->switchValues = nullptr;
    clip->blendsKeys = 1;
    if (clip->asset->depthRemap)
        Pose_SetDepthEnds(pose, CaffAt<uint16_t>(clip->asset->depthRemap));
    AnimClip_SetTarget(clip, pose);
    AnimPlayhead_Reset(&clip->playhead);
    clip->targetPose->rootParent = pose->rootParent; // the identity Pose_ctor hung it from (0x82062F60)
    clip->isMirrored = 0;
    AnimClip_ComputeEndRootMotion(clip);
    clip->floatChannelCount = clip->asset->floatChannelCount;
    clip->switchCount = clip->asset->switchCount;
    clip->extraChannelCount = std::min<uint16_t>(clip->asset->extraChannelCount, 16);
    clip->valuesPerBone = clip->asset->valuesPerBone;
}

// 0x82233C20
void AnimClip_SetTarget(AnimClip* clip, Pose* pose)
{
    clip->targetPose = pose;
    Pose_SetDepth(pose, Pose_DepthCount(pose) - 1u);
    if (clip->asset->undoParentScaleBits)
        pose->undoParentScaleBits = CaffAt<const uint8_t>(clip->asset->undoParentScaleBits);
    const uint8_t flags = RootFlags(RootRecord(clip));
    Pose_ResetRoots(pose, AnimClip_ResetRoots(clip));
    Pose_SetRootMotionAnimatedFlags(pose, flags);
}

// 0x82246CF8
uint8_t AnimClip_ResetRoots(const AnimClip* clip)
{
    const AnimRootRecord* const record = RootRecord(clip);
    return record ? record->usesQuaternion : 0;
}

// 0x822404C0
void AnimPlayhead_Reset(AnimPlayhead* playhead)
{
    playhead->wrapMode = 0;
    playhead->timePerSecond = 1.0f;
    playhead->timePerSecond = Math_Fabs(1.0f);
    AnimPlayhead_SetSpeed(playhead, 1.0f, 1.0f);
    playhead->laps = 0;
    playhead->addedKeys = 0;
    playhead->time = 0.0f;
    playhead->previousTime = 0.0f;
}

// 0x821DB138. The root's translation and rotation at the clip's last key.
void AnimClip_ComputeEndRootMotion(AnimClip* clip)
{
    const AnimRootRecord* const record = RootRecord(clip);
    const uint16_t count = record ? clip->asset->keyCount : 0;
    if (!count)
        return;
    const auto last = static_cast<int32_t>(Math_Ceil(static_cast<float>(count - 1) * record->keyRate + 1.0f));
    const float* src = CaffAt<const float>(record->keys) + AnimClip_RootValuesPerKey(clip) * (last - 1);
    clip->rootEndTranslation[0] = record->translationAnimated[0] ? *src++ : 0.0f;
    clip->rootEndTranslation[1] = record->translationAnimated[1] ? *src++ : 0.0f;
    clip->rootEndTranslation[2] = record->translationAnimated[2] ? *src++ : 0.0f;
    float z = 0.0f;
    if (record->usesQuaternion)
    {
        if (record->rotationAnimated[0] || record->rotationAnimated[1] || record->rotationAnimated[2])
        {
            clip->rootEndRotation[0] = src[0];
            clip->rootEndRotation[1] = src[1];
            clip->rootEndRotation[2] = src[2];
            clip->rootEndRotation[3] = src[3];
            return;
        }
        clip->rootEndRotation[0] = 0.0f;
        clip->rootEndRotation[1] = 0.0f;
    }
    else
    {
        clip->rootEndRotation[0] = record->rotationAnimated[0] ? *src++ : 0.0f;
        clip->rootEndRotation[1] = record->rotationAnimated[1] ? *src++ : 0.0f;
        if (record->rotationAnimated[2])
            z = *src;
    }
    clip->rootEndRotation[2] = z;
    clip->rootEndRotation[3] = 1.0f;
}

// 0x829FA1A0
void AnimClip_SetBlendsKeys(AnimClip* clip, int32_t blend)
{
    clip->blendsKeys = blend;
}

// 0x829FA280. The root record's first three floats.
void AnimClip_GetRootStartPosition(const AnimClip* clip, float* x, float* y, float* z)
{
    const AnimRootRecord* const record = RootRecord(clip);
    *x = record->startPosition[0];
    *y = record->startPosition[1];
    *z = record->startPosition[2];
}

// 0x829FA2B0. A quaternion takes four values when any axis turns.
uint32_t AnimClip_RootValuesPerKey(const AnimClip* clip)
{
    const AnimRootRecord* const record = RootRecord(clip);
    uint32_t count = (record->translationAnimated[2] != 0) + (record->translationAnimated[1] != 0) + (record->translationAnimated[0] != 0);
    if (record->usesQuaternion)
    {
        if (record->rotationAnimated[0] || record->rotationAnimated[1] || record->rotationAnimated[2])
            count += 4;
    }
    else
    {
        count += (record->rotationAnimated[2] != 0) + (record->rotationAnimated[1] != 0) + (record->rotationAnimated[0] != 0);
    }
    return count;
}

// 0x829FA1B8
uint32_t AnimClip_DefaultAlloc(const AnimClip* clip)
{
    return (4u * clip->switchCount) & 0x3FFFC;
}

// 0x829FA1B0
void AnimClip_SetSwitchValues(AnimClip* clip, float* floats)
{
    clip->switchValues = floats;
}

// 0x829FA1A8
int32_t AnimClip_IsMirrored(const AnimClip* clip)
{
    return clip->isMirrored;
}

// 0x82A515F8. The Xbox folds this getter with an XUI one.
int32_t AnimClip_GetBlendsKeys(const AnimClip* clip)
{
    return clip->blendsKeys;
}

// 0x82204A80
uint16_t AnimClip_GetSwitchCount(const AnimClip* clip)
{
    return clip->switchCount;
}

// 0x82214920
void AnimClip_GetTargetPose(const AnimClip* clip, Pose** out)
{
    *out = clip->targetPose;
}

// 0x821E3D58
int16_t AnimClip_GetLaps(const AnimClip* clip)
{
    return AnimPlayhead_GetLaps(&clip->playhead);
}

// 0x82B6D848
int16_t AnimPlayhead_GetLaps(const AnimPlayhead* playhead)
{
    return playhead->laps;
}

// 0x82B6D878
float AnimPlayhead_GetPreviousTime(const AnimPlayhead* playhead)
{
    return playhead->previousTime;
}

// 0x8220FCF8
uint16_t AnimPlayhead_GetAddedKeyCount(const AnimPlayhead* playhead)
{
    return playhead->addedKeys;
}

// 0x8223CDC0
uint16_t AnimClip_GetRootMotionKeyCount(const AnimClip* clip)
{
    return clip->asset->rootRecord ? clip->asset->keyCount : 0;
}

// 0x822218B8
uint16_t AnimClip_GetKeyCount(const AnimClip* clip)
{
    return clip->asset->keyCount;
}

// 0x8220FC90
float Math_Ceil(float x)
{
    return std::ceil(x);
}

// 0x8220FF90
float Math_Reciprocal(float x)
{
    return 1.0f / x;
}

// 0x821ED5A8
float AnimClip_LerpKey(float t, float a, float b)
{
    return (b - a) * t + a;
}

// 0x829FA528
float AnimClip_HoldKey(float, float a)
{
    return a;
}

// 0x8220FD00. keys[1] and keys[2] get the keys either side of the time, t the blend; root picks the root's keys.
// The keys left over past the last whole step blend over what remains.
void AnimClip_FindKeys(const AnimClip* clip, float* t, uint32_t* keys, int32_t root)
{
    const uint16_t count = root ? AnimClip_GetRootMotionKeyCount(clip) : AnimClip_GetKeyCount(clip);
    keys[3] = 0;
    keys[2] = 0;
    keys[1] = 0;
    keys[0] = 0;
    const AnimPlayhead* const playhead = &clip->playhead;
    float rate = clip->asset->keyRate;
    if (AnimPlayhead_GetAddedKeyCount(playhead))
        rate = Math_Reciprocal(static_cast<float>(AnimPlayhead_GetAddedKeyCount(playhead) + 1)) * rate;
    const int32_t last = count - 1;
    const auto lastF = static_cast<float>(last);
    const auto keyCount = static_cast<int16_t>(static_cast<int64_t>(Math_Ceil(lastF * rate + 1.0f)));
    const auto lastKey = static_cast<uint16_t>(keyCount - 1);
    if (keyCount == 1)
    {
        *t = 0.0f;
        return;
    }
    // The Xbox's divide by a zero step doesn't trap; it only comes with a rate above 2.
    const auto step = static_cast<uint16_t>(static_cast<int64_t>(Math_Reciprocal(rate) + 0.5f));
    const uint32_t rest = step ? static_cast<uint16_t>(last % step) : 0;
    const float scaled = AnimPlayhead_GetTime(playhead) * lastF;
    const auto restStart = static_cast<float>(count - static_cast<int32_t>(rest) - 1);
    const float key = scaled * rate;
    keys[1] = static_cast<uint16_t>(static_cast<int64_t>(key));
    if (scaled <= restStart)
        *t = key - static_cast<float>(keys[1]);
    else
        *t = Math_Reciprocal(static_cast<float>(rest)) * (scaled - restStart);
    const uint16_t wrapped = playhead->wrapMode ? lastKey : 1;
    if (clip->blendsKeys == 1)
        keys[2] = keys[1] == lastKey ? wrapped : keys[1] + 1;
    if (const uint16_t added = AnimPlayhead_GetAddedKeyCount(playhead))
    {
        const auto limit = static_cast<uint32_t>(static_cast<int64_t>(Math_Ceil(clip->asset->keyRate * lastF)));
        for (uint32_t i = 0; i < 4; ++i)
            keys[i] = std::min((added + 1u) * keys[i], limit);
    }
}

// 0x82249728
uint32_t AnimClip_ScratchSize(const AnimClip* clip)
{
    return AnimClip_CodecScratchSize(Block(clip->asset, 0)) + AnimClip_CodecScratchSize(Block(clip->asset, 1)) +
           AnimClip_CodecScratchSize(Block(clip->asset, 2));
}

// 0x822496F8
uint32_t AnimClip_CodecScratchSize(const AnimBlock* block)
{
    const AnimCodecScratchSize size = kAnimCodecs[block->codec].scratchSize;
    return size ? size(block) : 0;
}

// 0x82249788
void AnimClip_BlockInitScratch(void* scratch, const AnimBlock* block)
{
    if (const AnimCodecInit init = kAnimCodecs[block->codec].initScratch)
        init(scratch, block);
}

// 0x82249610. Hands each block with a header its share of the scratch, in order.
void AnimClip_SetScratch(AnimClip* clip, void* scratch)
{
    clip->blockScratch[0] = nullptr;
    clip->blockScratch[1] = nullptr;
    clip->blockScratch[2] = nullptr;
    if (!scratch)
        return;
    auto* next = static_cast<uint8_t*>(scratch);
    for (uint32_t i = 0; i < 3; ++i)
    {
        const AnimBlock* const block = Block(clip->asset, i);
        if (!block->header)
            continue;
        clip->blockScratch[i] = next;
        next += AnimClip_CodecScratchSize(block);
        AnimClip_BlockInitScratch(clip->blockScratch[i], block);
    }
}

// 0x82209D30
void AnimClipNode::Evaluate()
{
    AnimClip_Evaluate(&clip);
}

// 0x82210828. Decodes the bones, the channels and the third block at the playhead, then mirrors if asked.
void AnimClip_Evaluate(AnimClip* clip)
{
    const uint8_t* inRange = nullptr;
    Pose* pose;
    AnimClip_GetTargetPose(clip, &pose);
    uint8_t* buffer;
    Pose_GetBuffer(pose, &buffer);
    float* channels;
    Pose_GetChannelValues(pose, &channels);
    uint8_t* bonePresence;
    Pose_BonePresence(pose, &bonePresence);
    uint8_t* channelPresence;
    Pose_ChannelPresence(pose, &channelPresence);
    uint16_t limit;
    Pose_GetBonesInRange(pose, &limit, &inRange);
    float t;
    uint32_t keys[4];
    AnimClip_FindKeys(clip, &t, keys, 0);
    const AnimAsset* const asset = clip->asset;
    if (const AnimBlock* const block = Block(asset, 0); block->header)
        AnimClip_DecodeBlock(clip, t, block, reinterpret_cast<float*>(buffer), bonePresence, keys, inRange, limit,
                             clip->valuesPerBone, clip->blockScratch[0]);
    if (const AnimBlock* const block = Block(asset, 1); block->header)
        AnimClip_DecodeBlock(clip, t, block, channels, channelPresence, keys, nullptr, 1,
                             static_cast<uint16_t>(clip->extraChannelCount + clip->floatChannelCount), clip->blockScratch[1]);
    if (const AnimBlock* const block = Block(asset, 2); block->header)
        AnimClip_DecodeBlock(clip, t, block, clip->switchValues, nullptr, keys, nullptr, 1, clip->switchCount, clip->blockScratch[2]);
    if (AnimClip_IsMirrored(clip) == 1)
        Pose_Mirror(pose);
}

// 0x82209D50. With a depth remap the bones within the depth are a prefix; without, each bone says.
void Pose_GetBonesInRange(Pose* pose, uint16_t* limit, const uint8_t** inRange)
{
    if (pose->depthEnds)
    {
        const uint16_t within = Pose_GetDepthBoneCount(pose);
        *limit = pose->boneCount;
        if (within < *limit)
            *limit = within;
        *inRange = nullptr;
    }
    else
    {
        Pose_UpdateBonesInRange(pose);
        *limit = pose->boneCount;
        *inRange = pose->inRange;
    }
}

// 0x82209D48
uint16_t Pose_GetDepthBoneCount(const Pose* pose)
{
    return pose->depthBoneCount;
}

// 0x82209DB8
void Pose_GetChannelValues(const Pose* pose, float** out)
{
    uint8_t* buffer;
    Pose_GetBuffer(pose, &buffer);
    *out = reinterpret_cast<float*>(buffer + sizeof(PoseBone) * pose->boneCount);
}

// 0x82A02B70. Nothing allocates inRange, so on the Xbox this writes through null for an asset without a remap.
void Pose_UpdateBonesInRange(Pose* pose)
{
    const uint32_t count = Pose_BoneCount(pose);
    auto* const inRange = const_cast<uint8_t*>(pose->inRange);
    for (uint32_t i = 0; i < count; ++i)
    {
        const SkeletonBone* bone;
        Pose_GetBone(pose, i, &bone);
        inRange[i] = bone->depth <= pose->depthBoneCount;
    }
}

// 0x82210758
void AnimClip_DecodeBlock(const AnimClip* clip, float t, const AnimBlock* block, float* out, uint8_t* presence,
                          const uint32_t* keys, const uint8_t* inRange, uint16_t count, uint16_t valuesPer,
                          void* scratch)
{
    if (!block->header)
        return;
    if (const AnimCodecDecode decode = kAnimCodecs[block->codec].decode)
        decode(clip, t, CaffAt<const void>(block->header), out, presence, keys, inRange, count, valuesPer, scratch);
}

// 0x82A028A8. Swaps each bone with its mirror and flips it across x; 0xEEEE marks a bone that is its own mirror.
void Pose_Mirror(Pose* pose)
{
    auto* bone = reinterpret_cast<float*>(pose->buffer);
    for (uint32_t i = 0; i < pose->boneCount; ++i, bone += 12)
    {
        const uint16_t mirror = pose->bones[i].mirrorBone;
        if (mirror != 0xFFFF)
        {
            if (mirror == 0xEEEE)
            {
                bone[1] = -bone[1];
                bone[2] = -bone[2];
                bone[4] = -bone[4];
            }
            else
            {
                float* const other = reinterpret_cast<float*>(pose->buffer) + 12 * mirror;
                for (uint32_t j = 0; j < 12; ++j)
                    std::swap(bone[j], other[j]);
            }
        }
        bone[1] = -bone[1];
        bone[2] = -bone[2];
        bone[4] = -bone[4];
    }
}

// 0x829FA920. Copies or blends count * valuesPer floats; any other mode leaves out and presence alone.
void AnimClip_DecodeUncompressed(const AnimClip* clip, float t, const void* header, float* out, uint8_t* presence,
                                 const uint32_t* keys, const uint8_t*, uint16_t count, uint16_t valuesPer, void*)
{
    const auto* const keyData = static_cast<const AnimUncompressedHeader*>(header);
    const uint32_t total = static_cast<uint32_t>(count) * valuesPer;
    const int32_t mode = AnimClip_GetBlendsKeys(clip);
    if (mode != 0 && mode != 1)
        return;
    const float* const data = CaffAt<const float>(keyData->keys);
    const float* const a = data + keyData->floatsPerKey * keys[1];
    if (mode == 1)
    {
        const float* const b = data + keyData->floatsPerKey * keys[2];
        for (uint32_t i = 0; i < total; ++i)
            out[i] = AnimClip_LerpKey(t, a[i], b[i]);
    }
    else
    {
        for (uint32_t i = 0; i < total; ++i)
            out[i] = AnimClip_HoldKey(t, a[i]);
    }
    if (presence)
    {
        for (uint32_t i = 0; i < total; ++i)
            BitArray_Set(presence, i);
    }
}

// 0x829FAD88. Each bone keeps a rotation's x, y, z (and an unused w), a translation and a scale.
void AnimClip_DecodeQuatUncompressed(const AnimClip* clip, float t, const void* header, float* out,
                                     uint8_t* presence, const uint32_t* keys, const uint8_t*, uint16_t count,
                                     uint16_t valuesPer, void*)
{
    if (presence)
    {
        for (uint32_t i = 0; i < count; ++i)
            BitArray_Set(presence, i);
    }
    const auto* const keyData = static_cast<const AnimUncompressedHeader*>(header);
    const int32_t mode = AnimClip_GetBlendsKeys(clip);
    if (mode == 0)
        AnimClip_DecodeQuatUncompressedHeld(keyData, out, keys, count, valuesPer);
    else if (mode == 1)
        AnimClip_DecodeQuatUncompressedBlended(keyData, out, keys, t, count, valuesPer);
    // Other modes run a loop over keys the Xbox never sets up; nothing picks one, so it's left out with its helper
    // 0x829FA530, which makes a rotation's w positive.
}

// 0x829FAAA0. The Xbox reads the scale's w one float past each bone, which is the next bone's first value; the last
// bone's is left 0 here.
void AnimClip_DecodeQuatUncompressedHeld(const AnimUncompressedHeader* header, float* out,
                                                     const uint32_t* keys, uint16_t count, uint16_t valuesPer)
{
    const float* src = CaffAt<const float>(header->keys) + header->floatsPerKey * keys[1];
    std::memset(out, 0, sizeof(PoseBone) * count);
    for (uint32_t i = 0; i < count; ++i, src += valuesPer, out += 12)
    {
        out[0] = src[0];
        out[1] = src[1];
        out[2] = src[2];
        out[3] = Math_Sqrt(std::max(1.0f - (src[0] * src[0] + src[1] * src[1] + src[2] * src[2]), 0.0f));
        out[4] = src[4];
        out[5] = src[5];
        out[6] = src[6];
        out[7] = src[7];
        out[8] = src[7];
        out[9] = src[8];
        out[10] = src[9];
        out[11] = (valuesPer > 10 || i + 1 < count) ? src[10] : 0.0f;
    }
}

// 0x829FABB0. Blends the rotations the short way and renormalises them; the rest blends straight.
void AnimClip_DecodeQuatUncompressedBlended(const AnimUncompressedHeader* header, float* out,
                                                     const uint32_t* keys, float t, uint16_t count,
                                                     uint16_t valuesPer)
{
    const float* const data = CaffAt<const float>(header->keys);
    const float* a = data + header->floatsPerKey * keys[1];
    const float* b = data + header->floatsPerKey * keys[2];
    std::memset(out, 0, sizeof(PoseBone) * count);
    for (uint32_t i = 0; i < count; ++i, a += valuesPer, b += valuesPer, out += 12)
    {
        const bool hasW = valuesPer > 10 || i + 1 < count;
        const float aScaleW = hasW ? a[10] : 0.0f;
        const float bScaleW = hasW ? b[10] : 0.0f;
        for (uint32_t j = 0; j < 4; ++j)
            out[4 + j] = t * (b[4 + j] - a[4 + j]) + a[4 + j];
        for (uint32_t j = 0; j < 3; ++j)
            out[8 + j] = t * (b[7 + j] - a[7 + j]) + a[7 + j];
        out[11] = t * (bScaleW - aScaleW) + aScaleW;
        const float qa[4] = {a[0], a[1], a[2],
                             Math_Sqrt(std::max(1.0f - (a[0] * a[0] + a[1] * a[1] + a[2] * a[2]), 0.0f))};
        const float qb[4] = {b[0], b[1], b[2],
                             Math_Sqrt(std::max(1.0f - (b[0] * b[0] + b[1] * b[1] + b[2] * b[2]), 0.0f))};
        const float s = Dot4(qa, qb) <= 0.0f ? -t : t;
        float q[4];
        for (uint32_t j = 0; j < 4; ++j)
            q[j] = s * qb[j] + (1.0f - t) * qa[j];
        const float scale = 1.0f / std::sqrt(Dot4(q, q));
        for (uint32_t j = 0; j < 4; ++j)
            out[j] = q[j] * scale;
    }
}

// 0x8220B1F8. Bones: an out-of-range bone takes kBoneDefaults; mode 0 holds a key, 1 blends two.
void AnimClip_DecodeQuatBitstream(const AnimClip* clip, float t, const void* header, float* out, uint8_t* presence,
                                  const uint32_t* keys, const uint8_t* inRange, uint16_t count, uint16_t, void* scratch)
{
    AnimBitstreamDecoder decoder;
    BitstreamDecode_Init(&decoder);
    AnimBitstream_SetItemCount(&decoder, count);
    AnimBitstream_SetBlend(&decoder, t);
    AnimBitstream_SetCallbackItemCount(&decoder, count);
    AnimBitstream_SetFloatsPerItem(&decoder, 12);
    decoder.itemsAreBones = 1;
    decoder.outOfRangeFloats = kBoneDefaults;
    decoder.outOfRangeFloatCount = 12;
    decoder.inRange = inRange;
    AnimBitstream_SetCache(&decoder, static_cast<AnimBitstreamCache*>(scratch));
    decoder.subset = clip->boneSubset;
    const int32_t mode = AnimClip_GetBlendsKeys(clip);
    if (mode == 0)
    {
        decoder.afterCallbacks = kBoneAfterHeld;
        AnimBitstream_SetKeyMask(&decoder, 2);
    }
    else if (mode == 1)
    {
        decoder.valueBlends = kBoneBlends;
        decoder.afterCallbacks = kBoneAfterLerp;
        AnimBitstream_SetKeyMask(&decoder, 6);
    }
    const auto* const keyData = static_cast<const AnimBitstreamHeader*>(header);
    Bitstream_DecodeKeys(&decoder, keyData, out, keys);
    if (presence)
        Bitstream_Presence(&decoder, keyData, presence, 1);
}

// 0x8220B118
void AnimClip_DecodeBitstream(const AnimClip* clip, float t, const void* header, float* out, uint8_t* presence,
                              const uint32_t* keys, const uint8_t* inRange, uint16_t count, uint16_t, void* scratch)
{
    AnimBitstreamDecoder decoder;
    BitstreamDecode_Init(&decoder);
    AnimBitstream_SetItemCount(&decoder, count);
    AnimBitstream_SetBlend(&decoder, t);
    AnimBitstream_SetCallbackItemCount(&decoder, count);
    decoder.inRange = inRange;
    AnimBitstream_SetCache(&decoder, static_cast<AnimBitstreamCache*>(scratch));
    if (AnimClip_GetBlendsKeys(clip) == 1)
    {
        AnimBitstream_SetDefaultBlend(&decoder, AnimBitstream_LerpValue);
        AnimBitstream_SetKeyMask(&decoder, 6);
    }
    const auto* const keyData = static_cast<const AnimBitstreamHeader*>(header);
    Bitstream_DecodeKeys(&decoder, keyData, out, keys);
    if (presence)
        Bitstream_Presence(&decoder, keyData, presence, 0);
}

// 0x829FB028. Rounded up to 8 here so the next block's cache keeps its pointers aligned.
uint32_t AnimClip_BitstreamScratchSize(const AnimBlock* block)
{
    if (!block->header)
        return 0;
    return (AnimBitstream_ScratchSize(CaffAt<const AnimBitstreamHeader>(block->header)) + 7) & ~7u;
}

// 0x829FB040
void AnimClip_BitstreamInitScratch(void* scratch, const AnimBlock* block)
{
    if (block->header && scratch)
        AnimBitstream_InitScratch(static_cast<AnimBitstreamCache*>(scratch),
                                  CaffAt<const AnimBitstreamHeader>(block->header), 0);
}

// 0x829FB060
void AnimClip_QuatBitstreamInitScratch(void* scratch, const AnimBlock* block)
{
    if (block->header && scratch)
        AnimBitstream_InitScratch(static_cast<AnimBitstreamCache*>(scratch),
                                  CaffAt<const AnimBitstreamHeader>(block->header), 1);
}

// 0x829FA718
uint32_t AnimClip_VariableScratchSize(const AnimBlock* block)
{
    const auto* const header = CaffAt<const AnimVariableHeader>(block->header);
    return header ? 4 * header->cursorCount : 0;
}

// 0x829FA730
void AnimClip_VariableInitScratch(void* scratch, const AnimBlock* block)
{
    const auto* const header = CaffAt<const AnimVariableHeader>(block->header);
    if (header && scratch && header->cursorCount)
        std::memset(scratch, 0, 4 * header->cursorCount);
}

// 0x829FA758
void AnimClip_DecodeVariable(const AnimClip* clip, float t, const void* header, float* out, uint8_t* presence,
                             const uint32_t* keys, const uint8_t*, uint16_t count, uint16_t valuesPer, void* scratch)
{
    AnimVariableDecoder decoder;
    AnimClip_VariableDecodeInit(&decoder);
    AnimVariableDecoder_SetItemCount(&decoder, count);
    decoder.blend = t;
    decoder.cursors = static_cast<uint32_t*>(scratch);
    decoder.floatsPerItem = valuesPer;
    const int32_t mode = AnimClip_GetBlendsKeys(clip);
    if (mode == 0 || mode == 1)
        decoder.blendsKeys = static_cast<uint32_t>(mode);
    const auto* const keyData = static_cast<const AnimVariableHeader*>(header);
    AnimClip_VariableDecode(&decoder, keyData, out, keys);
    if (presence)
        AnimClip_VariablePresence(&decoder, keyData, presence, 0);
}

// 0x829FA820. Bones: 12 floats each, kBoneDefaults out of range.
void AnimClip_DecodeQuatVariable(const AnimClip* clip, float t, const void* header, float* out, uint8_t* presence,
                                 const uint32_t* keys, const uint8_t* inRange, uint16_t count, uint16_t,
                                 void* scratch)
{
    AnimVariableDecoder decoder;
    AnimClip_VariableDecodeInit(&decoder);
    AnimVariableDecoder_SetItemCount(&decoder, count);
    // 0x82B6DC20
    decoder.blend = t;
    decoder.outOfRangeFloats = kBoneDefaults;
    // 0x82B6DC38
    decoder.cursors = static_cast<uint32_t*>(scratch);
    decoder.inRange = inRange;
    decoder.itemsAreBones = 1;
    // 0x82B6DC10
    decoder.floatsPerItem = 12;
    // 0x82B6DBF8
    decoder.subset = clip->boneSubset;
    const int32_t mode = AnimClip_GetBlendsKeys(clip);
    if (mode == 0 || mode == 1)
        decoder.blendsKeys = static_cast<uint32_t>(mode);
    const auto* const keyData = static_cast<const AnimVariableHeader*>(header);
    AnimClip_VariableDecode(&decoder, keyData, out, keys);
    if (presence)
        AnimClip_VariablePresence(&decoder, keyData, presence, 1);
}

// 0x82B6DBB8
void AnimClip_VariableDecodeInit(AnimVariableDecoder* decoder)
{
    decoder->itemsAreBones = 0;
    decoder->blendsKeys = 0;
    decoder->itemCount = 0;
    decoder->blend = 0.0f;
    decoder->floatsPerItem = 0;
    decoder->inRange = nullptr;
    decoder->outOfRangeFloats = nullptr;
    decoder->cursors = nullptr;
    decoder->subset = nullptr;
}

// 0x82B6DC28
void AnimVariableDecoder_SetItemCount(AnimVariableDecoder* decoder, uint32_t count)
{
    decoder->itemCount = count;
}

namespace
{

uint32_t VariableKind(const AnimVariableHeader* header, uint32_t bit)
{
    return (header->kindBits[bit >> 5] >> (bit & 31)) & 3;
}

uint32_t VariableBits(const AnimVariableRecord* record, uint32_t bit, uint32_t width)
{
    const uint32_t* const words = CaffAt<const uint32_t>(record->bits) + (bit >> 5);
    const uint64_t pair = words[0] | (uint64_t{words[1]} << 32);
    return static_cast<uint32_t>((pair >> (bit & 31)) & ((uint64_t{1} << width) - 1));
}

float VariableValue(const AnimVariableRecord* record, uint32_t bits)
{
    return static_cast<float>(bits) * record->scale + record->base;
}

// A kind 2 value: entries of a key index and a value, found from the cursor (or the start, if it's past the key).
// a gets the last entry at or before key; when blending, b the next and fraction how far time is between them.
void VariableSparse(const AnimVariableRecord* record, uint32_t* cursor, uint32_t indexWidth, uint32_t key, float time,
                    bool blend, float* a, float* b, float* fraction)
{
    const auto entry = static_cast<uint16_t>(record->bitWidth + indexWidth);
    uint32_t index = VariableBits(record, *cursor, indexWidth);
    if (key < index)
    {
        index = 0;
        *cursor = 0;
    }
    uint32_t next;
    for (;;)
    {
        next = VariableBits(record, *cursor + entry, indexWidth);
        if (key < next)
            break;
        index = next;
        *cursor += entry;
    }
    *a = VariableValue(record, VariableBits(record, *cursor + indexWidth, record->bitWidth));
    if (blend)
    {
        *b = VariableValue(record, VariableBits(record, *cursor + indexWidth + entry, record->bitWidth));
        *fraction = (time - static_cast<float>(index)) / static_cast<float>(next - index);
    }
}

} // namespace

// 0x82B6DC40. Bones decode their rotation's x, y and z first, then w as 1 (blended and rebuilt when blending), and
// skip the translation's w. The last blend fraction found carries over, as on the Xbox.
void AnimClip_VariableDecode(AnimVariableDecoder* decoder, const AnimVariableHeader* header, float* out,
                              const uint32_t* keys)
{
    const uint32_t key = keys[1];
    const float time = static_cast<float>(key) + decoder->blend;
    const auto* record = CaffAt<const AnimVariableRecord>(header->records);
    const float* const defaults = CaffAt<const float>(header->defaults);
    const bool blending = decoder->blendsKeys != 0;
    uint32_t* cursor = decoder->cursors;
    uint32_t kindBit = 0;
    uint32_t subsetIndex = 0;
    float blend = 0.0f;
    for (uint32_t i = 0; i < decoder->itemCount; ++i)
    {
        if (decoder->subset)
        {
            if (decoder->subset[subsetIndex] != i)
            {
                out += decoder->floatsPerItem;
                continue;
            }
            ++subsetIndex;
        }
        if (decoder->inRange && !decoder->inRange[i])
        {
            std::memcpy(out, decoder->outOfRangeFloats, 4 * decoder->floatsPerItem);
            for (uint32_t v = 0; v < header->valuesPerItem; ++v, kindBit += 2)
            {
                const uint32_t kind = VariableKind(header, kindBit);
                if (kind == 2)
                    ++cursor;
                if (kind)
                    ++record;
            }
            // The Xbox doesn't move out past an item out of range, so the next item lands on it.
            continue;
        }
        uint32_t value = 0;
        uint32_t o = 0;
        if (decoder->itemsAreBones)
        {
            float next[3] = {0.0f, 0.0f, 0.0f};
            bool rotates = false;
            for (; value < 3 && value < header->valuesPerItem; ++value, kindBit += 2)
            {
                const uint32_t kind = VariableKind(header, kindBit);
                float a = 0.0f;
                if (kind == 0)
                {
                    a = defaults[value];
                    next[value] = a;
                }
                else if (kind == 1)
                {
                    a = record->base;
                    next[value] = a;
                    ++record;
                }
                else if (kind == 3)
                {
                    a = VariableValue(record, VariableBits(record, key * record->bitWidth, record->bitWidth));
                    if (blending)
                    {
                        next[value] = VariableValue(record, VariableBits(record, keys[2] * record->bitWidth, record->bitWidth));
                        blend = decoder->blend;
                        rotates = true;
                    }
                    else if (decoder->itemsAreBones == 1)
                    {
                        rotates = true;
                    }
                    ++record;
                }
                else
                {
                    float fraction = 0.0f;
                    VariableSparse(record, cursor, header->keyIndexWidth, key, time, blending, &a, &next[value], &fraction);
                    if (blending)
                    {
                        blend = fraction;
                        rotates = true;
                    }
                    else if (decoder->itemsAreBones == 1)
                    {
                        rotates = true;
                    }
                    ++cursor;
                    ++record;
                }
                out[o++] = a;
            }
            out[o++] = 1.0f;
            if (rotates)
            {
                if (blending)
                    AnimClip_BlendRotationKeys(out, next, blend);
                else if (out[3] < 0.0f)
                    out[3] = -out[3];
            }
        }
        for (; value < header->valuesPerItem; ++value, kindBit += 2)
        {
            const uint32_t kind = VariableKind(header, kindBit);
            if (kind == 0)
            {
                out[o++] = defaults[value];
            }
            else if (kind == 1)
            {
                out[o++] = record->base;
                ++record;
            }
            else if (kind == 3)
            {
                float a = VariableValue(record, VariableBits(record, key * record->bitWidth, record->bitWidth));
                if (blending)
                {
                    const float b = VariableValue(record, VariableBits(record, keys[2] * record->bitWidth, record->bitWidth));
                    a = (b - a) * decoder->blend + a;
                }
                out[o++] = a;
                ++record;
            }
            else
            {
                float a;
                float b = 0.0f;
                float fraction = 0.0f;
                VariableSparse(record, cursor, header->keyIndexWidth, key, time, blending, &a, &b, &fraction);
                if (blending)
                {
                    blend = fraction;
                    a = (b - a) * fraction + a;
                }
                out[o++] = a;
                ++cursor;
                ++record;
            }
            if (decoder->itemsAreBones && value == 5)
                ++o;
        }
        out += decoder->floatsPerItem;
    }
}

// 0x82B6DA28. Bones get a bit each, set when any value is animated (cleared without a subset); other items get a
// bit per value.
void AnimClip_VariablePresence(const AnimVariableDecoder* decoder, const AnimVariableHeader* header,
                               uint8_t* presence, int32_t quat)
{
    uint32_t kindBit = 0;
    uint32_t bit = 0;
    uint32_t subsetIndex = 0;
    for (uint32_t i = 0; i < decoder->itemCount; ++i)
    {
        if (!quat)
        {
            for (uint32_t v = 0; v < header->valuesPerItem; ++v, ++bit, kindBit += 2)
            {
                if (VariableKind(header, kindBit) >= 2)
                    BitArray_Set(presence, bit);
                else
                    BitArray_Clear(presence, bit);
            }
            continue;
        }
        const uint16_t* const subset = decoder->subset;
        bool animated = false;
        if (!subset || subset[subsetIndex] == i)
        {
            ++subsetIndex;
            for (uint32_t v = 0; v < header->valuesPerItem; ++v, kindBit += 2)
            {
                if (VariableKind(header, kindBit) >= 2)
                    animated = true;
            }
        }
        if (animated)
            BitArray_Set(presence, i);
        else if (!subset)
            BitArray_Clear(presence, i);
    }
}

// 0x82B6E508. Rebuilds both rotations' w, blends the short way and renormalises.
void AnimClip_BlendRotationKeys(float* q, const float* next, float t)
{
    auto rebuild = [](const float* v) {
        const float rest = 1.0f - (v[0] * v[0] + (v[2] * v[2] + v[1] * v[1]));
        return rest > 0.0f ? Math_Sqrt(rest) : 0.0f;
    };
    const Vec4 a{q[0], q[1], q[2], rebuild(q)};
    const Vec4 b{next[0], next[1], next[2], rebuild(next)};
    Vec4 blended;
    Quaternion_BlendShortWay(&a, &b, &blended, t);
    Quaternion_Normalize(&blended, &blended);
    q[0] = blended.x;
    q[1] = blended.y;
    q[2] = blended.z;
    q[3] = blended.w;
}

// 0x829FBD28. Not normalised.
void Quaternion_BlendShortWay(const Vec4* a, const Vec4* b, Vec4* out, float t)
{
    const float dot = b->z * a->z + (a->x * b->x + (b->y * a->y + b->w * a->w));
    const float s = dot < 0.0f ? -t : t;
    const float r = 1.0f - t;
    *out = Vec4{a->x * r + b->x * s, b->y * s + a->y * r, b->z * s + a->z * r, b->w * s + a->w * r};
}

// 0x82209F40. Leaves base32Cursor as it was.
void BitstreamDecode_Init(AnimBitstreamDecoder* decoder)
{
    decoder->controlCursor = nullptr;
    decoder->base16Cursor = nullptr;
    decoder->blend = 0.0f;
    decoder->widthCursor = nullptr;
    decoder->defaultBlend = nullptr;
    decoder->valueBlends = nullptr;
    decoder->afterCallbacks = nullptr;
    decoder->itemCount = 1;
    decoder->callbackItemCount = 0xFFFF;
    decoder->unk34 = 15;
    decoder->atHighNibble = 0;
    decoder->unk36 = 0;
    decoder->floatsPerItem = 0;
    decoder->keyMask = 2;
    decoder->itemsAreBones = 0;
    decoder->inRange = nullptr;
    decoder->outOfRangeFloats = nullptr;
    decoder->outOfRangeFloatCount = 0;
    decoder->cache = nullptr;
    decoder->subset = nullptr;
}

// 0x82209FC0
void AnimBitstream_SetItemCount(AnimBitstreamDecoder* decoder, uint16_t count)
{
    decoder->itemCount = count;
}

// 0x82209FC8
void AnimBitstream_SetCallbackItemCount(AnimBitstreamDecoder* decoder, uint16_t count)
{
    decoder->callbackItemCount = count;
}

// 0x82209D38
void AnimBitstream_SetFloatsPerItem(AnimBitstreamDecoder* decoder, uint32_t value)
{
    decoder->floatsPerItem = value;
}

// 0x82209FB0
void AnimBitstream_SetCache(AnimBitstreamDecoder* decoder, AnimBitstreamCache* cache)
{
    decoder->cache = cache;
}

// 0x8222F080
void AnimBitstream_SetDefaultBlend(AnimBitstreamDecoder* decoder, AnimBitstreamValue blend)
{
    decoder->defaultBlend = blend;
}

// 0x829FC5E8
void AnimBitstream_SetBlend(AnimBitstreamDecoder* decoder, float t)
{
    decoder->blend = t;
}

// 0x82209FB8
void AnimBitstream_SetKeyMask(AnimBitstreamDecoder* decoder, uint8_t mode)
{
    decoder->keyMask = mode;
}

namespace
{

// Counts the values of a group of three that have bits: present and not constant.
uint32_t CountStored(const AnimBitstreamHeader* header, uint8_t control, uint32_t value)
{
    uint32_t count = 0;
    for (uint32_t mask = 0x80; mask != 0x10 && value < header->valuesPerItem; mask >>= 1, ++value)
    {
        if ((control & mask) && !(control & (mask >> 3)))
            ++count;
    }
    return count;
}

// Fills up to three values from first with their defaults in both slots.
void PrimeDefaults(const AnimBitstreamHeader* header, uint32_t first, uint32_t outIndex, float* const* slots,
                   uint32_t* bitIndex)
{
    const float* const defaults = CaffAt<const float>(header->defaults);
    for (uint32_t value = first; value < header->valuesPerItem && value < first + 3; ++value, ++outIndex)
    {
        slots[0][outIndex] = defaults[value];
        slots[1][outIndex] = defaults[value];
        ++*bitIndex;
    }
}

// Reads a key's packed values from an address that needn't be aligned: whole words, low bits first.
struct BitReader
{
    const uint32_t* word;
    uint32_t shift;

    explicit BitReader(const uint8_t* address)
        : word(reinterpret_cast<const uint32_t*>(reinterpret_cast<uintptr_t>(address) & ~uintptr_t{3})),
          shift(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(address) * 8) & 0x18)
    {
    }

    BitReader(const uint32_t* from, uint32_t used) : word(from), shift(used)
    {
    }

    // 0x829FD590 is this for all four keys of the direct bone decode.
    uint32_t Read(uint32_t width)
    {
        const uint64_t pair = word[0] | (uint64_t{word[1]} << 32);
        const auto value = static_cast<uint32_t>((pair >> shift) & ((uint64_t{1} << width) - 1));
        const uint32_t next = (width + shift) & 0xFF;
        word += next >> 5;
        shift = next & 31;
        return value;
    }
};

// One group of three values of a key: each animated one is its bits plus its base value, scaled.
void DecodeGroup(const AnimBitstreamHeader* header, AnimBitstreamDecoder* decoder, BitReader* reader, uint8_t control,
                 uint32_t value, float*& out, bool wide)
{
    const float* const scales = CaffAt<const float>(header->scales);
    for (uint32_t mask = 0x80; mask != 0x10; mask >>= 1, ++out, ++value)
    {
        if (value >= header->valuesPerItem)
            break;
        if (!(control & mask))
            continue;
        if (control & (mask >> 3))
        {
            if (wide)
                ++decoder->base32Cursor;
            else
                ++decoder->base16Cursor;
            continue;
        }
        const int32_t base = wide ? *decoder->base32Cursor++ : *decoder->base16Cursor++;
        const uint32_t width = *decoder->widthCursor++;
        const uint32_t bits = reader->Read(width);
        *out = (static_cast<float>(bits) + static_cast<float>(base)) * scales[value];
    }
}

// The key decode the four key-frame functions share; bones rebuild w after their rotation and skip the
// translation's w.
void DecodeKeyFrame(const AnimBitstreamHeader* header, AnimBitstreamDecoder* decoder, const uint8_t* bits, float* out,
                    bool wide)
{
    const uint32_t quat = decoder->cache->itemsAreBones;
    BitReader reader(bits);
    float* item = out;
    for (uint32_t i = 0; i < decoder->itemCount; ++i, item += decoder->cache->floatsPerItem)
    {
        float* o = item;
        for (uint32_t v = 0; v < header->valuesPerItem; v += 9, ++decoder->controlCursor)
        {
            DecodeGroup(header, decoder, &reader, *decoder->controlCursor, v, o, wide);
            const bool padded = v == 0 && quat;
            if (padded)
            {
                if (quat == 1)
                    *o = RebuildW(item);
                ++o;
            }
            switch (*decoder->controlCursor & 3)
            {
            case 1:
                if (padded)
                    ++o;
                ++decoder->controlCursor;
                o += 3;
                DecodeGroup(header, decoder, &reader, *decoder->controlCursor, v + 6, o, wide);
                break;
            case 2:
                ++decoder->controlCursor;
                DecodeGroup(header, decoder, &reader, *decoder->controlCursor, v + 3, o, wide);
                if (padded)
                    ++o;
                o += 3;
                break;
            case 3:
                ++decoder->controlCursor;
                DecodeGroup(header, decoder, &reader, *decoder->controlCursor, v + 3, o, wide);
                if (padded)
                    ++o;
                ++decoder->controlCursor;
                DecodeGroup(header, decoder, &reader, *decoder->controlCursor, v + 6, o, wide);
                break;
            default:
                if (padded)
                    ++o;
                o += 6;
                break;
            }
        }
    }
}

const float* CacheSlot(const AnimBitstreamCache* cache, uint32_t key)
{
    return reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(cache->slots) +
                                          cache->slotOfKey[key] * cache->slotStride);
}

// The direct path's next bit width: a byte each, or a nibble with the low one first.
uint8_t NextWidth(const AnimBitstreamHeader* header, AnimBitstreamDecoder* decoder)
{
    if (header->isWide)
        return static_cast<uint8_t>(*decoder->widthCursor++ + 1);
    const uint32_t width = ((*decoder->widthCursor >> (4 * decoder->atHighNibble)) & 0xF) + 1;
    decoder->widthCursor += decoder->atHighNibble;
    decoder->atHighNibble = !decoder->atHighNibble;
    return static_cast<uint8_t>(width);
}

// Blends two rotations the short way and renormalises them; a zero one stays zero.
void NlerpUnit(const float* a, const float* b, float t, float* out)
{
    const Vec4 qa{a[0], a[1], a[2], a[3]};
    const Vec4 qb{b[0], b[1], b[2], b[3]};
    Vec4 q;
    Quaternion_NlerpShortest(&qa, &qb, t, &q);
    const float lengthSq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    const float scale = lengthSq == 0.0f ? 0.0f : 1.0f / std::sqrt(lengthSq);
    out[0] = q.x * scale;
    out[1] = q.y * scale;
    out[2] = q.z * scale;
    out[3] = q.w * scale;
}

// 0x829FD900
float BlendKeys(const float* const* keys, uint32_t index, const float* weights)
{
    return weights[0] * keys[0][index] + weights[1] * keys[1][index] + weights[2] * keys[2][index] +
           weights[3] * keys[3][index];
}

// 0x829FA550. The first rotation key's w alone.
void AfterRotationHeld(float* out, const float*, float, uint8_t, uint16_t* outIndex)
{
    out[3] = RebuildW(out);
    *outIndex = 4;
}

// 0x829FB008
void AfterTranslation(float*, const float*, float, uint8_t, uint16_t* outIndex)
{
    *outIndex = 8;
}

// The direct path's callbacks for a bone's values (0x82D7BDD0, 0x82D7BE60 and 0x82D7BE90).
const AnimBitstreamValue kBoneBlends[12] = {AnimBitstream_GetBothKeyValues, AnimBitstream_GetBothKeyValues, AnimBitstream_GetBothKeyValues,
                                            AnimBitstream_LerpValue, AnimBitstream_LerpValue, AnimBitstream_LerpValue,
                                            AnimBitstream_LerpValue, AnimBitstream_LerpValue, AnimBitstream_LerpValue};
const AnimBitstreamAfter kBoneAfterHeld[12] = {nullptr, nullptr, AfterRotationHeld,
                                               nullptr, nullptr, AfterTranslation};
const AnimBitstreamAfter kBoneAfterLerp[12] = {nullptr, nullptr, AnimBitstream_FinishBlendedRotation,
                                               nullptr, nullptr, AfterTranslation};

} // namespace

// 0x821DCFB8. The values the keys store bits for, over every item.
uint32_t AnimBitstream_StoredKeys(const AnimBitstreamHeader* header)
{
    const uint8_t* control = CaffAt<const uint8_t>(header->controlBytes);
    uint32_t total = 0;
    for (uint32_t i = 0; i < header->itemCount; ++i)
    {
        for (uint32_t v = 0; v < header->valuesPerItem; v += 9, ++control)
        {
            total += CountStored(header, *control, v);
            switch (*control & 3)
            {
            case 1:
                ++control;
                total += CountStored(header, *control, v + 6);
                break;
            case 2:
                ++control;
                total += CountStored(header, *control, v + 3);
                break;
            case 3:
                ++control;
                total += CountStored(header, *control, v + 3);
                ++control;
                total += CountStored(header, *control, v + 6);
                break;
            default:
                break;
            }
        }
    }
    return total;
}

// 0x821DD190. A 128-byte cache header, two slots, the key map, the value bits and the widths with a sentinel.
uint32_t AnimBitstream_ScratchSize(const AnimBitstreamHeader* header)
{
    const uint32_t values = header->itemCount * header->cachedFloatsPerItem;
    return ((AnimBitstream_StoredKeys(header) + 3) & ~3u) + 2 * (((4 * values + 127) & ~127u) + 74) +
           (((values + 31) >> 3) & ~3u) + ((header->keyCount + 3) & ~3u);
}

// 0x822354F8
void AnimBitstream_InitScratch(AnimBitstreamCache* cache, const AnimBitstreamHeader* header, uint32_t quat)
{
    static_assert(sizeof(AnimBitstreamCache) <= 128);
    const uint32_t values = header->itemCount * header->cachedFloatsPerItem;
    const uint32_t mapBytes = (header->keyCount + 3) & ~3u;
    const uint32_t slotBytes = (4 * values + 127) & ~127u;
    const uint32_t widthBytes = (AnimBitstream_StoredKeys(header) + 3) & ~3u;
    const uint32_t bitBytes = ((values + 31) >> 3) & ~3u;
    uint8_t* const base = reinterpret_cast<uint8_t*>(cache) + 128;
    cache->slots = reinterpret_cast<float*>(base);
    cache->slotOfKey = base + 2 * slotBytes;
    cache->animatedBits = reinterpret_cast<uint32_t*>(cache->slotOfKey + mapBytes);
    cache->animatedWidths = reinterpret_cast<uint8_t*>(cache->animatedBits) + bitBytes;
    const uint32_t sentinel = 0x12345678;
    std::memcpy(cache->animatedWidths + widthBytes, &sentinel, sizeof(sentinel));
    cache->slotBytes = 4 * values;
    cache->itemsAreBones = quat;
    cache->slotStride = slotBytes;
    cache->floatsPerItem = header->cachedFloatsPerItem;
    std::memset(cache->animatedBits, 0, bitBytes);
    for (uint32_t i = 0; i < 2; ++i)
    {
        cache->slotKeys[i] = -1;
        cache->slotAges[i] = 0;
    }
    for (uint32_t key = 0; key < header->keyCount; ++key)
        cache->slotOfKey[key] = 0xFF;
    AnimBitstream_Prime(header->itemCount, cache, header);
}

// 0x82209FD0
void AnimBitstream_PrimeGroup(const AnimBitstreamHeader* header, const uint8_t** data, const uint8_t** widths,
                              uint8_t** outWidths, AnimBitstreamCache* cache, uint8_t control, uint32_t* bitIndex,
                              uint32_t value, uint32_t outIndex, float* const* slots, bool* highNibble)
{
    const float* const scales = CaffAt<const float>(header->scales);
    const float* const defaults = CaffAt<const float>(header->defaults);
    for (uint32_t mask = 0x80; mask != 0x10 && value < header->valuesPerItem; mask >>= 1, ++value, ++outIndex)
    {
        float out = defaults[value];
        if (control & mask)
        {
            int32_t raw;
            if (header->isWide)
            {
                raw = *reinterpret_cast<const int32_t*>(*data);
                *data += 4;
            }
            else
            {
                raw = *reinterpret_cast<const int16_t*>(*data);
                *data += 2;
            }
            if (!(control & (mask >> 3)))
            {
                if (bitIndex)
                    cache->animatedBits[*bitIndex >> 5] |= 1u << (*bitIndex & 31);
                if (header->isWide)
                {
                    *(*outWidths)++ = static_cast<uint8_t>(**widths + 1);
                    ++*widths;
                }
                else
                {
                    *(*outWidths)++ = static_cast<uint8_t>(((**widths >> (4 * *highNibble)) & 0xF) + 1);
                    *widths += *highNibble;
                    *highNibble = !*highNibble;
                }
                out = 0.0f;
            }
            else
            {
                out = scales[value] * static_cast<float>(raw);
            }
        }
        slots[0][outIndex] = out;
        slots[1][outIndex] = out;
        if (bitIndex)
            ++*bitIndex;
    }
}

// 0x8220A178. Fills both slots with every item's constants and defaults, and notes the animated values' widths.
// The strides say where each group of three lands; bones get a w after their rotation and a pad after the translation.
void AnimBitstream_Prime(uint32_t items, AnimBitstreamCache* cache, const AnimBitstreamHeader* header)
{
    static const int32_t kStrides[4] = {3, 3, 3, -1};
    static const int32_t kBoneStrides[7] = {4, 4, 3, 0, 0, 0, -1};
    float* slots[2] = {cache->slots, cache->slots + (cache->slotStride & ~3u) / 4};
    const uint8_t* data = CaffAt<const uint8_t>(header->bases);
    const uint8_t* widths = CaffAt<const uint8_t>(header->widths);
    uint8_t* outWidths = cache->animatedWidths;
    const uint8_t* control = CaffAt<const uint8_t>(header->controlBytes);
    uint32_t bitIndex = 0;
    bool highNibble = false;
    std::memset(slots[0], 0, cache->slotStride);
    std::memset(slots[1], 0, cache->slotStride);
    for (; items; --items, slots[0] += cache->floatsPerItem, slots[1] += cache->floatsPerItem)
    {
        const int32_t* stride = nullptr;
        uint32_t out = 0;
        for (uint32_t v = 0; v < header->valuesPerItem; v += 9, ++control)
        {
            if (!stride || *stride == -1)
                stride = cache->itemsAreBones ? kBoneStrides : kStrides;
            if (v == 0 && cache->itemsAreBones)
            {
                AnimBitstream_PrimeGroup(header, &data, &widths, &outWidths, cache, *control, nullptr, 0, out, slots,
                                         &highNibble);
                const float w = RebuildW(slots[0]);
                slots[0][out + 3] = w;
                slots[1][out + 3] = w;
            }
            else
            {
                AnimBitstream_PrimeGroup(header, &data, &widths, &outWidths, cache, *control, &bitIndex, v, out,
                                         slots, &highNibble);
            }
            out += *stride++;
            switch (*control & 3)
            {
            case 0:
                PrimeDefaults(header, v + 3, out, slots, &bitIndex);
                out += *stride++;
                PrimeDefaults(header, v + 6, out, slots, &bitIndex);
                out += *stride++;
                break;
            case 1:
                PrimeDefaults(header, v + 3, out, slots, &bitIndex);
                out += *stride++;
                ++control;
                AnimBitstream_PrimeGroup(header, &data, &widths, &outWidths, cache, *control, &bitIndex, v + 6, out,
                                         slots, &highNibble);
                out += *stride++;
                break;
            case 2:
                ++control;
                AnimBitstream_PrimeGroup(header, &data, &widths, &outWidths, cache, *control, &bitIndex, v + 3, out,
                                         slots, &highNibble);
                out += *stride++;
                PrimeDefaults(header, v + 6, out, slots, &bitIndex);
                out += *stride++;
                break;
            default:
                ++control;
                AnimBitstream_PrimeGroup(header, &data, &widths, &outWidths, cache, *control, &bitIndex, v + 3, out,
                                         slots, &highNibble);
                out += *stride++;
                ++control;
                AnimBitstream_PrimeGroup(header, &data, &widths, &outWidths, cache, *control, &bitIndex, v + 6, out,
                                         slots, &highNibble);
                out += *stride++;
                break;
            }
        }
    }
}

// 0x8220AF98. Straight from the stream when there's no cache or a subset is set; the Xbox's switch for the cache
// (dword_82D7BF88) is never cleared.
void Bitstream_DecodeKeys(AnimBitstreamDecoder* decoder, const AnimBitstreamHeader* header, float* out,
                          const uint32_t* keys)
{
    if (decoder->cache && !decoder->subset)
    {
        Bitstream_CacheKeys(header, decoder, keys, decoder->keyMask);
        Bitstream_Interpolate(decoder, keys, out);
        return;
    }
    decoder->atHighNibble = 0;
    decoder->controlCursor = CaffAt<const uint8_t>(header->controlBytes);
    decoder->base16Cursor = CaffAt<const int16_t>(header->bases);
    decoder->base32Cursor = CaffAt<const int32_t>(header->bases);
    decoder->widthCursor = CaffAt<const uint8_t>(header->widths);
    if (!header->isWide && decoder->itemsAreBones == 1 && decoder->keyMask == 15 && !decoder->subset && header->bases &&
        header->widths)
    {
        AnimClip_BitstreamDecodeDirectBones(header, keys, out, decoder);
        return;
    }
    AnimClip_BitstreamFindKeysDirect(decoder, header, keys, decoder->keyMask);
    AnimClip_BitstreamDecodeDirect(header, out, decoder);
}

// 0x829FC6B0
void AnimClip_BitstreamFindKeysDirect(AnimBitstreamDecoder* decoder, const AnimBitstreamHeader* header,
                                      const uint32_t* keys, uint8_t mode)
{
    const uint8_t* const data = CaffAt<const uint8_t>(header->bases);
    for (uint32_t i = 0; i < 4; ++i)
    {
        decoder->keyWords[i] = nullptr;
        decoder->keyShifts[i] = 0;
        if (!(mode & (1u << i)))
            continue;
        const BitReader reader(data + header->bytesPerKey * keys[i] + header->keyBitsOffset + header->baseBytes);
        decoder->keyWords[i] = reader.word;
        decoder->keyShifts[i] = static_cast<uint8_t>(reader.shift);
    }
}

// 0x829FC5F0
void AnimClip_BitstreamReadValue(AnimBitstreamDecoder* decoder, uint8_t width, bool skip)
{
    for (uint32_t i = 0; i < 4; ++i)
    {
        if (!decoder->keyWords[i])
            continue;
        BitReader reader(decoder->keyWords[i], decoder->keyShifts[i]);
        const uint32_t value = reader.Read(width);
        if (!skip && (decoder->keyMask & (1u << i)))
            decoder->lastValues[i] = value;
        decoder->keyWords[i] = reader.word;
        decoder->keyShifts[i] = static_cast<uint8_t>(reader.shift);
    }
}

// 0x829FC778. A group of three values: constants and defaults go to both outputs, the rest through the blends.
void AnimClip_BitstreamDecodeGroup(const AnimBitstreamHeader* header, AnimBitstreamDecoder* decoder,
                                           float* out, float* next, uint16_t* outIndex, uint16_t* value, bool after,
                                           bool skip)
{
    const float* const scales = CaffAt<const float>(header->scales);
    const float* const defaults = CaffAt<const float>(header->defaults);
    const uint8_t control = *decoder->controlCursor;
    for (uint32_t mask = 0x80; mask != 0x10 && *value < header->valuesPerItem; mask >>= 1, ++*value)
    {
        const uint32_t v = *value;
        const float scale = scales[v];
        float* const o = out + *outIndex;
        float* const n = next + *outIndex;
        if (!(control & mask))
        {
            *o = defaults[v];
            *n = defaults[v];
        }
        else
        {
            const auto base = static_cast<float>(header->isWide ? *decoder->base32Cursor++ : *decoder->base16Cursor++);
            if (control & (mask >> 3))
            {
                *o = base * scale;
                *n = base * scale;
            }
            else
            {
                AnimClip_BitstreamReadValue(decoder, NextWidth(header, decoder), skip);
                if (!skip)
                {
                    AnimBitstreamValue blend = decoder->valueBlends ? decoder->valueBlends[v] : nullptr;
                    if (!blend)
                        blend = decoder->defaultBlend;
                    if (blend)
                    {
                        blend(decoder->lastValues, decoder->blend, scale, base, o, n);
                    }
                    else
                    {
                        *o = (static_cast<float>(decoder->lastValues[1]) + base) * scale;
                        *n = *o;
                    }
                }
            }
        }
        if (!skip && after && decoder->afterCallbacks && decoder->afterCallbacks[v])
            decoder->afterCallbacks[v](out, next, decoder->blend, control, outIndex);
        else
            ++*outIndex;
    }
}

// 0x829FCA30
void AnimClip_BitstreamDecodeDirect(const AnimBitstreamHeader* header, float* out, AnimBitstreamDecoder* decoder)
{
    const float* const defaults = CaffAt<const float>(header->defaults);
    const uint16_t* subset = decoder->subset;
    float next[128];
    for (uint32_t i = 0; i < decoder->itemCount; ++i)
    {
        if (decoder->subset && *subset != i)
        {
            out += decoder->floatsPerItem;
            continue;
        }
        if (subset)
            ++subset;
        const bool skip = decoder->inRange && !decoder->inRange[i];
        const bool after = decoder->callbackItemCount == 0xFFFF || i < decoder->callbackItemCount;
        uint16_t outIndex = 0;
        uint16_t value = 0;
        // Fills values first to end with their defaults; only the ones before a group run their callbacks.
        const auto fill = [&](uint32_t first, uint32_t end, bool callbacks) {
            if (skip)
                return;
            for (uint32_t v = first; v < header->valuesPerItem && v < end; ++v, ++value)
            {
                out[outIndex] = defaults[v];
                if (callbacks && decoder->afterCallbacks && decoder->afterCallbacks[value])
                    decoder->afterCallbacks[value](out, next, decoder->blend, 0, &outIndex);
                else
                    ++outIndex;
            }
        };
        const auto group = [&] {
            AnimClip_BitstreamDecodeGroup(header, decoder, out, next, &outIndex, &value, after, skip);
        };
        for (uint32_t v = 0; v < header->valuesPerItem; v += 9, ++decoder->controlCursor)
        {
            group();
            switch (*decoder->controlCursor & 3)
            {
            case 0:
                fill(v + 3, v + 9, true);
                break;
            case 1:
                fill(v + 3, v + 6, true);
                ++decoder->controlCursor;
                group();
                break;
            case 2:
                ++decoder->controlCursor;
                group();
                fill(v + 6, v + 9, false);
                break;
            default:
                ++decoder->controlCursor;
                group();
                ++decoder->controlCursor;
                group();
                break;
            }
        }
        uint32_t floats = decoder->floatsPerItem;
        if (skip)
        {
            std::copy_n(decoder->outOfRangeFloats, decoder->outOfRangeFloatCount, out);
            if (!floats)
                floats = decoder->outOfRangeFloatCount;
        }
        else if (!floats)
        {
            floats = outIndex;
        }
        out += floats;
    }
}

// 0x829FD918. The Xbox's VMX form for bones with 16-bit bases in mode 15, which nothing picks: rotations blend
// between the middle two keys, the rest along the curve through all four.
void AnimClip_BitstreamDecodeDirectBones(const AnimBitstreamHeader* header, const uint32_t* keys, float* out,
                                         AnimBitstreamDecoder* decoder)
{
    const float* const scales = CaffAt<const float>(header->scales);
    const uint8_t* const data = CaffAt<const uint8_t>(header->bases) + header->baseBytes + header->keyBitsOffset;
    const float t = decoder->blend;
    float weights[4];
    // 0x829FD788 loads the Xbox's vector masks and scales, which plain floats don't need.
    AnimClip_GetCatmullRomWeights(t, weights);
    // 0x829FD628
    BitReader readers[4] = {BitReader(data + header->bytesPerKey * keys[0]), BitReader(data + header->bytesPerKey * keys[1]),
                            BitReader(data + header->bytesPerKey * keys[2]), BitReader(data + header->bytesPerKey * keys[3])};
    // Reads one value of all four keys, its base added; false when it isn't there.
    const auto read = [&](uint8_t control, uint32_t mask, float* values) {
        if (!(control & mask))
            return false;
        const auto base = static_cast<float>(*decoder->base16Cursor++);
        const bool constant = (control & (mask >> 3)) != 0;
        const uint32_t width = constant ? 0 : NextWidth(header, decoder);
        for (uint32_t i = 0; i < 4; ++i)
            values[i] = base + (constant ? 0.0f : static_cast<float>(readers[i].Read(width)));
        return true;
    };
    for (uint32_t bone = 0; bone < decoder->itemCount; ++bone, out += 12)
    {
        std::copy_n(decoder->outOfRangeFloats, 12, out);
        const uint8_t first = *decoder->controlCursor++;
        float values[4];
        float a[4] = {};
        float b[4] = {};
        for (uint32_t i = 0; i < 3; ++i)
        {
            if (read(first, 0x80u >> i, values))
            {
                a[i] = values[1] * scales[i];
                b[i] = values[2] * scales[i];
            }
        }
        a[3] = RebuildW(a);
        b[3] = RebuildW(b);
        NlerpUnit(a, b, t, out);
        for (uint32_t part = 0; part < 2; ++part)
        {
            // Bit 1 says a translation follows and bit 0 a scale.
            if (!(first & (2u >> part)))
                continue;
            const uint8_t control = *decoder->controlCursor++;
            for (uint32_t i = 0; i < 3; ++i)
            {
                if (read(control, 0x80u >> i, values))
                    out[4 + 4 * part + i] = Dot4(values, weights) * scales[3 + 3 * part + i];
            }
        }
        if (header->valuesPerItem == 10 && read(*decoder->controlCursor++, 0x80, values))
            out[11] = Dot4(values, weights) * scales[9];
    }
}

// 0x829FD878. The weights of four keys on the curve through them (Catmull-Rom), from the constants at 0x820011E0.
void AnimClip_GetCatmullRomWeights(float t, float* weights)
{
    const float t2 = t * t;
    const float t3 = t * t2;
    weights[0] = -0.5f * t3 + t2 - 0.5f * t;
    weights[1] = 1.5f * t3 - 2.5f * t2 + 1.0f;
    weights[2] = -1.5f * t3 + 2.0f * t2 + 0.5f * t;
    weights[3] = 0.5f * t3 - 0.5f * t2;
}

// 0x829FB080. The two middle keys' values, left apart for the rotation's blend.
void AnimBitstream_GetBothKeyValues(const uint32_t* values, float, float scale, float base, float* out, float* next)
{
    *out = (static_cast<float>(values[1]) + base) * scale;
    *next = (static_cast<float>(values[2]) + base) * scale;
}

// 0x829FB0C8
void AnimBitstream_LerpValue(const uint32_t* values, float t, float scale, float base, float* out, float*)
{
    const auto a = static_cast<float>(values[1]);
    const auto b = static_cast<float>(values[2]);
    *out = ((b - a) * t + a + base) * scale;
}

// 0x829FA5D0. The rotation's w; keyed ones blend with the next key's.
void AnimBitstream_FinishBlendedRotation(float* out, const float* next, float t, uint8_t control,
                                                     uint16_t* outIndex)
{
    if (!(control & 0xE0))
    {
        out[3] = 1.0f;
    }
    else if ((control & 0x1C) == 0x1C)
    {
        out[3] = RebuildW(out);
    }
    else
    {
        const Vec4 a{out[0], out[1], out[2], RebuildW(out)};
        const Vec4 b{next[0], next[1], next[2], RebuildW(next)};
        Vec4 q;
        Quaternion_Slerp(&a, &b, &q, t);
        out[0] = q.x;
        out[1] = q.y;
        out[2] = q.z;
        out[3] = q.w;
    }
    *outIndex = 4;
}

// 0x8220A6A8. Decodes keys[1], and keys[2] for mode 6, into the cache slots unless they're there already; the
// slot evicted is the one not used this time or last.
void Bitstream_CacheKeys(const AnimBitstreamHeader* header, AnimBitstreamDecoder* decoder, const uint32_t* keys,
                         uint8_t mode)
{
    AnimBitstreamCache* const cache = decoder->cache;
    const uint8_t* const data = CaffAt<const uint8_t>(header->bases);
    for (uint32_t& age : cache->slotAges)
    {
        if (age)
            --age;
    }
    for (uint32_t i = 0; i < 2; ++i)
    {
        if (!(mode & (2u << i)))
            continue;
        const uint8_t slot = cache->slotOfKey[keys[1 + i]];
        if (slot != 0xFF)
            cache->slotAges[slot] = 2;
    }
    for (uint32_t i = 0; i < 2; ++i)
    {
        if (!(mode & (2u << i)))
            continue;
        const uint32_t key = keys[1 + i];
        if (cache->slotOfKey[key] != 0xFF)
            continue;
        const uint8_t* const bits = data + header->bytesPerKey * key + header->keyBitsOffset + header->baseBytes;
        uint32_t slot = 0;
        uint32_t youngest = 2;
        for (uint32_t j = 0; j < 2; ++j)
        {
            if (cache->slotAges[j] < youngest)
            {
                youngest = cache->slotAges[j];
                slot = j;
            }
        }
        if (cache->slotKeys[slot] != -1)
            cache->slotOfKey[cache->slotKeys[slot]] = 0xFF;
        cache->slotKeys[slot] = static_cast<int32_t>(key);
        cache->slotOfKey[key] = static_cast<uint8_t>(slot);
        cache->slotAges[slot] = 2;
        decoder->controlCursor = CaffAt<const uint8_t>(header->controlBytes);
        decoder->base16Cursor = CaffAt<const int16_t>(header->bases);
        decoder->base32Cursor = CaffAt<const int32_t>(header->bases);
        decoder->widthCursor = cache->animatedWidths;
        if (!header->bases)
            continue;
        float* const out = reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(cache->slots) + slot * cache->slotStride);
        if (!header->isWide)
            Bitstream_DecodeKeyFrame16(header, decoder, bits, out);
        else if (cache->itemsAreBones == 1)
            Bitstream_DecodeKeyFrame32Quat(header, decoder, bits, out);
        else
            DecodeKeyFrame(header, decoder, bits, out, true);
    }
}

// 0x829FBF00
void Bitstream_DecodeKeyFrame16(const AnimBitstreamHeader* header, AnimBitstreamDecoder* decoder,
                                const uint8_t* bits, float* out)
{
    if (decoder->cache->itemsAreBones == 1)
        Bitstream_DecodeKeyFrame16Quat(header, decoder, bits, out);
    else
        DecodeKeyFrame(header, decoder, bits, out, false);
}

// 0x82245B20. The Xbox's VMX form of the 16-bit decode for bones.
void Bitstream_DecodeKeyFrame16Quat(const AnimBitstreamHeader* header, AnimBitstreamDecoder* decoder,
                                    const uint8_t* bits, float* out)
{
    DecodeKeyFrame(header, decoder, bits, out, false);
}

// 0x829FCE48. The Xbox's VMX form of the 32-bit decode for bones.
void Bitstream_DecodeKeyFrame32Quat(const AnimBitstreamHeader* header, AnimBitstreamDecoder* decoder,
                                    const uint8_t* bits, float* out)
{
    DecodeKeyFrame(header, decoder, bits, out, true);
}

// 0x8220B0B8. keyMask is only ever 2 or 6; other modes blend four keys, which the cache's two slots can't hold.
void Bitstream_Interpolate(AnimBitstreamDecoder* decoder, const uint32_t* keys, float* out)
{
    const bool bones = decoder->cache->itemsAreBones == 1;
    if (decoder->keyMask == 2)
        Bitstream_Hold(decoder, keys, out);
    else if (decoder->keyMask == 6 && bones)
        Bitstream_LerpBones(decoder, keys, out);
    else if (decoder->keyMask == 6)
        Bitstream_Lerp(decoder, keys, out);
    else if (bones)
        AnimClip_BitstreamInterpolateOtherBones(decoder, keys, out);
    else
        AnimClip_BitstreamInterpolateOther(decoder, keys, out);
}

// 0x829FECC0. Every value along the curve through four keys.
void AnimClip_BitstreamInterpolateOther(AnimBitstreamDecoder* decoder, const uint32_t* keys, float* out)
{
    const AnimBitstreamCache* const cache = decoder->cache;
    const uint32_t floats = cache->floatsPerItem;
    const float* slots[4];
    for (uint32_t k = 0; k < 4; ++k)
        slots[k] = CacheSlot(cache, keys[k]);
    float weights[4];
    AnimClip_GetCatmullRomWeights(decoder->blend, weights);
    for (uint32_t i = 0; i < decoder->itemCount; ++i, out += floats)
    {
        if (decoder->inRange && !decoder->inRange[i])
        {
            std::memcpy(out, decoder->outOfRangeFloats, 4 * floats);
            continue;
        }
        for (uint32_t j = 0; j < floats; ++j)
            out[j] = BlendKeys(slots, i * floats + j, weights);
    }
}

// 0x829FEE38. The same for bones, their rotations blended between the middle two keys.
void AnimClip_BitstreamInterpolateOtherBones(AnimBitstreamDecoder* decoder, const uint32_t* keys, float* out)
{
    const AnimBitstreamCache* const cache = decoder->cache;
    const float* slots[4];
    for (uint32_t k = 0; k < 4; ++k)
        slots[k] = CacheSlot(cache, keys[k]);
    float weights[4];
    AnimClip_GetCatmullRomWeights(decoder->blend, weights);
    std::memset(out, 0, cache->slotBytes);
    for (uint32_t i = 0; i < decoder->itemCount; ++i, out += 12)
    {
        if (decoder->inRange && !decoder->inRange[i])
        {
            std::memcpy(out, decoder->outOfRangeFloats, sizeof(PoseBone));
            continue;
        }
        NlerpUnit(slots[1] + 12 * i, slots[2] + 12 * i, decoder->blend, out);
        for (uint32_t j = 4; j < 12; ++j)
            out[j] = BlendKeys(slots, 12 * i + j, weights);
    }
}

// 0x829FEB38
void Bitstream_Hold(AnimBitstreamDecoder* decoder, const uint32_t* keys, float* out)
{
    const AnimBitstreamCache* const cache = decoder->cache;
    const uint32_t itemBytes = 4u * cache->floatsPerItem;
    std::memcpy(out, CacheSlot(cache, keys[1]), cache->slotBytes);
    for (uint32_t i = 0; i < decoder->itemCount; ++i)
    {
        if (decoder->inRange && !decoder->inRange[i])
            std::memcpy(reinterpret_cast<uint8_t*>(out) + i * itemBytes, decoder->outOfRangeFloats, itemBytes);
    }
}

// 0x829FEBD8
void Bitstream_Lerp(AnimBitstreamDecoder* decoder, const uint32_t* keys, float* out)
{
    const AnimBitstreamCache* const cache = decoder->cache;
    const uint32_t floats = cache->floatsPerItem;
    const float* a = CacheSlot(cache, keys[1]);
    const float* b = CacheSlot(cache, keys[2]);
    for (uint32_t i = 0; i < decoder->itemCount; ++i, out += floats, a += floats, b += floats)
    {
        if (!decoder->inRange || decoder->inRange[i])
        {
            for (uint32_t j = 0; j < floats; ++j)
                out[j] = (b[j] - a[j]) * decoder->blend + a[j];
        }
        else
        {
            std::memcpy(out, decoder->outOfRangeFloats, 4 * floats);
        }
    }
}

// 0x822216C8. Bones: rotations blended the short way and renormalised, a zero one staying zero.
void Bitstream_LerpBones(AnimBitstreamDecoder* decoder, const uint32_t* keys, float* out)
{
    const AnimBitstreamCache* const cache = decoder->cache;
    const float t = decoder->blend;
    const float* a = CacheSlot(cache, keys[1]);
    const float* b = CacheSlot(cache, keys[2]);
    std::memset(out, 0, cache->slotBytes);
    for (uint32_t i = 0; i < decoder->itemCount; ++i, out += 12, a += 12, b += 12)
    {
        if (decoder->inRange && !decoder->inRange[i])
        {
            std::memcpy(out, decoder->outOfRangeFloats, sizeof(PoseBone));
            continue;
        }
        NlerpUnit(a, b, t, out);
        for (uint32_t j = 4; j < 12; ++j)
            out[j] = t * (b[j] - a[j]) + a[j];
    }
}

// 0x82221880. Not normalised.
void Quaternion_NlerpShortest(const Vec4* a, const Vec4* b, float t, Vec4* out)
{
    const float dot = a->x * b->x + a->y * b->y + a->z * b->z + a->w * b->w;
    const float s = 0.0f >= dot ? -t : t;
    const float r = 1.0f - t;
    *out = Vec4{s * b->x + r * a->x, s * b->y + r * a->y, s * b->z + r * a->z, s * b->w + r * a->w};
}

// 0x8220B370. Bones get a bit each, set when any of their values is present (cleared without a subset); other
// items pack a bit per value, MSB first.
void Bitstream_Presence(const AnimBitstreamDecoder* decoder, const AnimBitstreamHeader* header, uint8_t* presence,
                        int32_t quat)
{
    const uint8_t* control = CaffAt<const uint8_t>(header->controlBytes);
    if (quat)
    {
        uint32_t subsetIndex = 0;
        for (uint32_t i = 0; i < decoder->itemCount; ++i)
        {
            const uint16_t* const subset = decoder->subset;
            bool present = false;
            if (!subset || subset[subsetIndex] == i)
            {
                ++subsetIndex;
                if (header->valuesPerItem)
                {
                    for (uint32_t groups = (header->valuesPerItem - 1u) / 9 + 1; groups; --groups)
                    {
                        const uint8_t first = *control++;
                        present |= (first & 0xE0) != 0;
                        if (const uint32_t more = first & 3)
                        {
                            if (more > 2)
                                present |= (*control++ & 0xE0) != 0;
                            present |= (*control++ & 0xE0) != 0;
                        }
                    }
                }
            }
            if (present)
                BitArray_Set(presence, i);
            else if (!subset)
                BitArray_Clear(presence, i);
        }
        return;
    }
    uint32_t bits = 0;
    uint32_t filled = 0;
    for (uint32_t i = 0; i < decoder->itemCount; ++i)
    {
        uint32_t remaining = header->valuesPerItem;
        for (uint32_t v = 0; v < header->valuesPerItem; v += 9)
        {
            const uint8_t first = *control++;
            bits |= static_cast<uint32_t>(first & 0xE0) << (24 - filled);
            const uint32_t next = filled + 3;
            switch (first & 3)
            {
            case 1:
                bits |= static_cast<uint32_t>(*control++ & 0xE0) << (21 - next);
                break;
            case 2:
                bits |= static_cast<uint32_t>(*control++ & 0xE0) << (24 - next);
                break;
            case 3:
                bits |= static_cast<uint32_t>(*control++ & 0xE0) << (24 - next);
                bits |= static_cast<uint32_t>(*control++ & 0xE0) << (21 - next);
                break;
            default:
                break;
            }
            filled = std::min(next + 6, remaining);
            if (filled >= 8)
            {
                remaining -= filled & ~7u;
                for (uint32_t bytes = filled >> 3; bytes; --bytes)
                {
                    *presence++ = static_cast<uint8_t>(bits >> 24);
                    bits <<= 8;
                }
                filled &= 7;
            }
        }
    }
    if (filled)
        *presence = static_cast<uint8_t>(bits >> 24);
}

// 0x82214930. Samples the root's keys, turns them into this update's motion relative to the last, and counts in
// the clip's whole motion for each lap the playhead made.
void AnimClip_UpdateRootMotion(AnimClip* clip)
{
    Pose* pose;
    AnimClip_GetTargetPose(clip, &pose);
    const AnimRootRecord* const record = RootRecord(clip);
    const uint16_t keyCount = record ? clip->asset->keyCount : 0;
    if (keyCount)
    {
        RootTransform* transform;
        RootTransform* motion;
        Pose_GetRootTransform(pose, &transform);
        Pose_GetRootMotion(pose, &motion);
        int32_t laps = AnimClip_GetLaps(clip);
        const int32_t ends = clip->playhead.wrapMode;
        const int32_t mode = AnimClip_GetBlendsKeys(clip);
        const float* const keys = CaffAt<const float>(record->keys);
        const uint32_t perKey = AnimClip_RootValuesPerKey(clip);
        const auto mirror = static_cast<uint8_t>(AnimClip_IsMirrored(clip));
        if (ends == 1 || ends == 2)
            laps = 0;
        if (mode != 0 && mode != 1)
            return;
        float t;
        uint32_t k[4];
        AnimClip_FindKeys(clip, &t, k, 1);
        const float* a = keys + perKey * k[1];
        const float* b = mode == 1 ? keys + perKey * k[2] : a;
        auto sample = [&](float va, float vb) {
            return mode == 1 ? AnimClip_LerpKey(t, va, vb) : AnimClip_HoldKey(t, va);
        };
        float tx = 0.0f;
        float ty = 0.0f;
        float tz = 0.0f;
        if (record->translationAnimated[0])
            tx = sample(*a++, *b++);
        if (record->translationAnimated[1])
            ty = sample(*a++, *b++);
        if (record->translationAnimated[2])
            tz = sample(*a++, *b++);
        Vec4 q;
        Vec4 prev;
        Vec4 end;
        Vec4 delta;
        float angles[3] = {0.0f, 0.0f, 0.0f};
        if (record->usesQuaternion)
        {
            if (record->rotationAnimated[0] || record->rotationAnimated[1] || record->rotationAnimated[2])
            {
                const Vec4 qa{a[0], a[1], a[2], a[3]};
                if (mode == 1)
                {
                    const Vec4 qb{b[0], b[1], b[2], b[3]};
                    Quaternion_Slerp(&qa, &qb, &q, t);
                }
                else
                {
                    q = qa;
                }
            }
            else
            {
                Quaternion_SetIdentity(&q);
            }
            if (mirror)
            {
                q.y = -q.y;
                q.z = -q.z;
            }
            Vector4_Set(&prev, motion->rotation[0], motion->rotation[1], motion->rotation[2], motion->rotationW);
            Vector4_Set(&end, clip->rootEndRotation[0], clip->rootEndRotation[1], clip->rootEndRotation[2], clip->rootEndRotation[3]);
            AnimClip_RootRotationDelta(&delta, &q, &prev, &end, laps, mirror, &pose->rootTurn);
            transform->rotation[0] = delta.x;
            transform->rotation[1] = delta.y;
            transform->rotation[2] = delta.z;
            transform->rotationW = delta.w;
            if (mirror)
                tx = -tx;
        }
        else
        {
            // Angles blend the short way round.
            for (uint32_t i = 0; i < 3; ++i)
            {
                if (!record->rotationAnimated[i])
                    continue;
                float va = *a++;
                const float vb = *b++;
                if (mode)
                {
                    while (va - vb > kPi)
                        va -= kTwoPi;
                    while (va - vb < -kPi)
                        va += kTwoPi;
                }
                angles[i] = sample(va, vb);
            }
            if (mirror)
            {
                angles[1] = -angles[1];
                angles[2] = -angles[2];
                tx = -tx;
            }
            Euler_ToQuaternion(0, motion->rotation[0], motion->rotation[1], motion->rotation[2], &prev);
            Euler_ToQuaternion(0, angles[0], angles[1], angles[2], &q);
            Euler_ToQuaternion(0, clip->rootEndRotation[0], clip->rootEndRotation[1], clip->rootEndRotation[2], &end);
            AnimClip_RootRotationDelta(&delta, &q, &prev, &end, laps, mirror, &pose->rootTurn);
            Euler_FromQuaternion(&delta, 0, &transform->rotation[0], &transform->rotation[1], &transform->rotation[2]);
        }
        const float sampled[3] = {tx, ty, tz};
        for (uint32_t i = 0; i < 3; ++i)
        {
            const float step = sampled[i] - motion->translation[i];
            if (!laps)
                transform->translation[i] = step;
            else if (i == 0 && mirror)
                transform->translation[i] = -(clip->rootEndTranslation[i] * static_cast<float>(laps) - step);
            else
                transform->translation[i] = clip->rootEndTranslation[i] * static_cast<float>(laps) + step;
            motion->translation[i] = sampled[i];
        }
        if (record->usesQuaternion)
        {
            motion->rotation[0] = q.x;
            motion->rotation[1] = q.y;
            motion->rotation[2] = q.z;
            motion->rotationW = q.w;
        }
        else
        {
            motion->rotation[0] = angles[0];
            motion->rotation[1] = angles[1];
            motion->rotation[2] = angles[2];
        }
        // The translation goes into the new rotation's frame.
        Vec4 inverse;
        Quaternion_Conjugate(&q, &inverse);
        float translation[3] = {transform->translation[0], transform->translation[1], transform->translation[2]};
        Quaternion_Rotate(&inverse, translation, translation);
        transform->translation[0] = translation[0];
        transform->translation[1] = translation[1];
        transform->translation[2] = translation[2];
    }
    Pose_SetRootMotionAnimatedFlags(pose, RootFlags(record));
}

// 0x829FA350. The turn from prev to q, seen in the accumulated frame; each lap adds the clip's whole turn to it.
void AnimClip_RootRotationDelta(Vec4* out, const Vec4* q, const Vec4* prev, const Vec4* end, int32_t laps,
                                uint8_t mirror, Vec4* accum)
{
    Vec4 inverse;
    if (Quaternion_LengthSquared(prev) <= 0.0f)
    {
        Quaternion_SetIdentity(&inverse);
    }
    else
    {
        Vec4 unit;
        Quaternion_Normalize(prev, &unit);
        Quaternion_Conjugate(&unit, &inverse);
    }
    Vec4 lapped;
    if (laps)
    {
        Vec4 turn{end->x, mirror ? -end->y : end->y, mirror ? -end->z : end->z, end->w};
        if (Quaternion_LengthSquared(&turn) <= 0.0f)
            Quaternion_SetIdentity(&turn);
        else
            Quaternion_Normalize(&turn, &turn);
        if (laps < 0)
            Quaternion_Conjugate(&turn, &turn);
        Quaternion_Multiply(&turn, accum, accum);
        Quaternion_Multiply(q, &turn, &lapped);
        q = &lapped;
    }
    Quaternion_Multiply(q, &inverse, out);
    Vec4 accumInverse;
    Quaternion_Conjugate(accum, &accumInverse);
    Quaternion_Multiply(out, &accumInverse, out);
    Quaternion_Multiply(accum, out, out);
    if (Quaternion_LengthSquared(out) <= 0.0f)
        Quaternion_SetIdentity(out);
    else
        Quaternion_Normalize(out, out);
}

// 0x822002A8
float Quaternion_LengthSquared(const Vec4* q)
{
    return q->x * q->x + q->y * q->y + q->z * q->z + q->w * q->w;
}

// 0x822002D0
void Quaternion_Conjugate(const Vec4* q, Vec4* out)
{
    *out = Vec4{-q->x, -q->y, -q->z, q->w};
}

// 0x82200388. A quaternion already within 1e-5 of unit length is copied as it is.
void Quaternion_Normalize(const Vec4* q, Vec4* out)
{
    const float lengthSq = Quaternion_LengthSquared(q);
    if (Float_IsNearZero(lengthSq - 1.0f))
    {
        *out = *q;
        return;
    }
    const float scale = Math_InverseSqrt(lengthSq);
    *out = Vec4{q->x * scale, q->y * scale, q->z * scale, q->w * scale};
}

// 0x82208178. The angle less its whole turns.
float Quaternion_WrapAngle(float angle)
{
    const float turns = angle * 0.15915494f;
    return static_cast<float>((turns - std::nearbyint(static_cast<double>(turns))) * 6.283185482025146);
}

// 0x822081A8. Order bit 0x10 swaps a and c, 4 negates b, 8 picks the other composition; the low bits pick the axes.
void Euler_ToQuaternion(uint32_t order, float a, float b, float c, Vec4* out)
{
    float halfJ = b * 0.5f;
    float halfI;
    float halfK;
    if (order & 0x10)
    {
        halfI = c * 0.5f;
        halfK = a * 0.5f;
    }
    else
    {
        halfI = a * 0.5f;
        halfK = c * 0.5f;
    }
    if (order & 4)
        halfJ = -halfJ;
    const float wrappedI = Quaternion_WrapAngle(halfI);
    const float wrappedJ = Quaternion_WrapAngle(halfJ);
    const float wrappedK = Quaternion_WrapAngle(halfK);
    float si, ci, sj, cj, sk, ck;
    Math_SinCosReducedByPi(wrappedI, &si, &ci);
    Math_SinCosReducedByPi(wrappedJ, &sj, &cj);
    Math_SinCosReducedByPi(wrappedK, &sk, &ck);
    const float cc = ck * ci;
    const float sc = sk * ci;
    const float cs = ck * si;
    const float ss = sk * si;
    float x, y, z, w;
    if (order & 8)
    {
        x = (cs + sc) * cj;
        y = (ss + cc) * sj;
        z = (sc - cs) * sj;
        w = (cc - ss) * cj;
    }
    else
    {
        x = cs * cj - sc * sj;
        y = ss * cj + cc * sj;
        z = sc * cj - cs * sj;
        w = ss * sj + cc * cj;
    }
    const uint8_t* const axes = kEulerAxes[order & 7];
    float* const components[3] = {&out->x, &out->y, &out->z};
    *components[axes[0]] = x;
    *components[axes[1]] = y;
    *components[axes[2]] = z;
    out->w = w;
    if (order & 4)
        *components[axes[1]] = -*components[axes[1]];
}

// 0x8223CD10. Rotates v by q.
void Quaternion_Rotate(const Vec4* q, const float* v, float* out)
{
    const float qx = q->x;
    const float qy = q->y;
    const float qz = q->z;
    const float qw = q->w;
    const float vx = v[0];
    const float vy = v[1];
    const float vz = v[2];
    const float a = qx * vy + (vz * qw - qy * vx);
    const float b = qx * vx + (qy * vy + vz * qz);
    const float c = vz * qy + (vx * qw - vy * qz);
    const float d = qz * vx + (vy * qw - qx * vz);
    out[0] = -(qz * d - (qw * c + (qx * b + qy * a)));
    out[1] = -(qx * a - (d * qw + (qz * c + b * qy)));
    out[2] = -(c * qy - (a * qw + (qz * b + qx * d)));
}

// 0x82C68398
void AnimEventCursor_Init(AnimEventCursor* cursor, const AnimEventAsset* events)
{
    cursor->asset = events;
    AnimPlayhead_Reset(&cursor->playhead);
    cursor->unk1C = 0;
}

// 0x82C68748
void AnimEventCursor_SetPlayhead(AnimEventCursor* cursor, const AnimPlayhead* playhead)
{
    std::memcpy(&cursor->playhead, playhead, sizeof(AnimPlayhead));
}

// 0x82C68558. A move that crossed an end scans to that end, then from the other one (or back from it when the
// playhead turned there). Returns true when the records ran out.
bool AnimEventCursor_Collect(AnimEventCursor* cursor, AnimEventRecord* records, uint32_t* count)
{
    const uint32_t capacity = *count;
    *count = 0;
    const uint32_t eventCount = cursor->asset->eventCount;
    const auto* const events = CaffAt<const AnimEvent>(cursor->asset->events);
    const AnimPlayhead* const playhead = &cursor->playhead;
    const float time = AnimPlayhead_GetTime(playhead);
    const float prev = AnimPlayhead_GetPreviousTime(playhead);
    const auto laps = static_cast<float>(AnimPlayhead_GetLaps(playhead));
    const int32_t ends = playhead->wrapMode;
    const bool backwards = playhead->timePerSecond < 0.0f;
    auto scan = [&](float from, float to, bool back) {
        return AnimEvents_Scan(records, capacity, count, events, eventCount, from, to, back);
    };
    if (laps == 0.0f || ends == 1)
        return scan(prev, time, backwards);
    if (ends == 0)
    {
        if (backwards)
        {
            const bool full = scan(prev, 0.0f, true);
            return scan(1.0f, time, true) | full;
        }
        const bool full = scan(prev, 1.0f, false);
        return scan(0.0f, time, false) | full;
    }
    if (ends == 2)
    {
        if (cursor->playhead.timePerSecond >= 0.0f)
        {
            const bool full = scan(prev, 0.0f, true);
            return scan(0.0f, time, false) | full;
        }
        const bool full = scan(prev, 1.0f, false);
        return scan(1.0f, time, true) | full;
    }
    return false;
}

// 0x82C683D8. Records each event from crossed: 1 its start, 2 landing inside it, 4 its end (the ends swap
// running backwards). Running out of room empties the records and returns true.
bool AnimEvents_Scan(AnimEventRecord* records, uint32_t capacity, uint32_t* count, const AnimEvent* events,
                     uint32_t eventCount, float from, float to, bool backwards)
{
    for (uint32_t i = 0; i < eventCount; ++i)
    {
        const AnimEvent& event = events[i];
        uint32_t flags = 0;
        if (backwards)
        {
            if (from >= event.endTime && to <= event.endTime)
                flags = 1;
            if (to > event.startTime && to <= event.endTime)
                flags |= 2;
            if (from > event.startTime && to <= event.startTime)
                flags |= 4;
        }
        else
        {
            if (from <= event.startTime && to >= event.startTime)
                flags = 1;
            if (to >= event.startTime && to < event.endTime)
                flags |= 2;
            if (from < event.endTime && to >= event.endTime)
                flags |= 4;
        }
        if (!flags)
            continue;
        if (*count >= capacity)
        {
            *count = 0;
            return true;
        }
        records[*count] = AnimEventRecord{event.id, i, flags};
        ++*count;
    }
    return false;
}

// 0x82215318. Moves the playhead and the root, then hands the source the events crossed, last first.
void AnimClipNode::Advance(float dt)
{
    AnimClip_Advance(&clip, dt);
    AnimClip_UpdateRootMotion(&clip);
    if (!eventCursor.asset)
        return;
    AnimEventCursor_SetPlayhead(&eventCursor, &clip.playhead);
    AnimEventRecord records[50];
    uint32_t count = 50;
    AnimEventCursor_Collect(&eventCursor, records, &count);
    const auto* const events = CaffAt<const AnimEvent>(eventCursor.asset->events);
    for (int32_t i = static_cast<int32_t>(count) - 1; i >= 0; --i)
        source->OnEventCrossed(&eventCursor, &records[i], &events[records[i].eventIndex]);
}
