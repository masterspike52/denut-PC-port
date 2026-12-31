#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"

struct RenderGraph;
struct RenderGraphEffects;
struct RenderGraphInstanceData;
struct Skeleton;
struct SkeletonBone;

// A root's motion: a rotation kept as x, y, z with w at 0x18, and a translation; 0x20 bytes.
struct RootTransform
{
    float rotation[3];      // 0x00, the rotation's x, y and z
    float translation[3];   // 0x0C, the translation
    float rotationW;        // 0x18, the rotation's w
    uint8_t usesQuaternion; // 0x1C, set when the rotation is blended as one
    uint8_t flags;          // 0x1D, flags: the low nibble goes with the rotation, 0x70 with the translation
    uint8_t unk1E[2];
};
static_assert(sizeof(RootTransform) == 0x20);

// Called for the bones a pose's callbackBones lists in place of multiplying the local matrix by the parent's.
using AnimBoneCallback = void (*)(const Matrix44* parent, const Matrix44* local, Matrix44* out, void* context,
                                  uint32_t bone, uint16_t index);

// What places a bone hooked with AnimPlayer_HookBone, given what it was hooked with as context.
class AnimBoneHook
{
public:
    virtual void PlaceBone(const RenderGraph* graph, uint32_t bone, void* context, const Matrix44* parent,
                     const Matrix44* local, Matrix44* out) const = 0;
};
struct AnimBoneHookEntry
{
    const AnimBoneHook* hook; // 0x00
    void* context;            // 0x04, its context
};

// A skeleton's pose, 0x90 bytes on the Xbox. Its buffer holds per bone a rotation, a translation and a scale
// (48 bytes), then the float and extra channels, then a presence bit per bone and one per channel.
struct Pose
{
    const Matrix44* rootParent;            // 0x00, the root's parent: an identity (0x82062F60)
    const Skeleton* skeleton;              // 0x04
    const SkeletonBone* bones;             // 0x08, its bones
    const uint8_t* undoParentScaleBits;    // 0x0C, bits: the bones that undo their parent's scale
    Matrix44* boneMatrices;                // 0x10, the bone matrices Pose_ComputeBoneMatrices writes
    Matrix44* localMatrices;               // 0x14, where the local matrices go too, when set
    const uint8_t* skippedBones;           // 0x18, per bone: set to skip it; set at all picks the scalar matrices
    const AnimBoneCallback* boneCallbacks; // 0x1C
    void* callbackContext;                 // 0x20, what boneCallbacks's callbacks are handed
    const uint16_t* callbackBones;         // 0x24, the bones boneCallbacks's callbacks take, in order, 0xFFFF-ended
    uint16_t depthBoneCount;               // 0x28, the bones within the depth Pose_SetDepth picked
    uint16_t floatChannelCount;            // 0x2A, the float channel count
    uint16_t extraChannelCount;            // 0x2C, the extra channel count
    uint16_t boneCount;                    // 0x2E, the bone count
    RootTransform rootTransform;           // 0x30
    RootTransform rootMotion;              // 0x50, rootTransform summed over the updates
    Vec4 rootTurn;                         // 0x70, a quaternion, reset to identity
    uint8_t* buffer;                       // 0x80, the buffer
    uint32_t unk84;
    const uint8_t* inRange; // 0x88, per bone: in range, read while depthEnds is null
    uint16_t* depthEnds;    // 0x8C, per depth the first bone past it, ending with the bone count; freed with the pose
};

// One bone's part of a pose's buffer.
struct PoseBone
{
    Vec4 rotation;
    Vec4 translation;
    Vec4 scale;
};
static_assert(sizeof(PoseBone) == 48);

// The anim nodes' base, vtable 0x82166E08; nodes come from the anim allocator. 0x1C bytes on the Xbox.
class AnimNode
{
public:
    AnimNode(Pose* pose, uint16_t count, AnimNode** storage); // 0x821C4290
    virtual ~AnimNode();                                      // 0x82274650, deleting 0x826C9AD0
    virtual void Update(float) {}                             // 0x824E3AD0
    virtual void Advance(float) {}                            // 0x824E3AD0
    virtual void Evaluate() = 0;                              // writes the pose's buffer
    virtual const uint8_t* Motion();                          // 0x822235C8, the first scratchBytes, its or a child's
    virtual uint32_t ScratchSize() { return 0; }              // 0x826B9BC8

    // Count child pointers at storage, or allocated when storage is null; bumps childrenVersion.
    void SetChildCapacity(uint16_t count, AnimNode** storage); // 0x821C4180, AnimNode_SetChildCapacity

    static void operator delete(void* block);

    Pose* pose;               // 0x04
    uint8_t* scratch;         // 0x08, scratch Evaluate may use
    uint32_t scratchBytes;    // 0x0C, its size
    uint32_t childrenVersion; // 0x10, bumped whenever the children change
    AnimNode** children;      // 0x14, the children
    uint16_t childCount;      // 0x18, their count
    uint16_t ownsChildArray;  // 0x1A, set when children was allocated for them
};

// Holds a pose in its skeleton's bind pose, vtable 0x820015C4; 172 bytes on the Xbox.
class BindPoseNode : public AnimNode
{
public:
    explicit BindPoseNode(const AnimNode* player);
    ~BindPoseNode() override; // 0x826CBAB8
    void Advance(float dt) override; // 0x82216088
    void Evaluate() override;        // 0x8224F080

    Pose ownPose; // 0x1C
};

// Fades from its first child to its second, vtable 0x82001624; 208 bytes on the Xbox. fadeFlags's bits: 1 takes the
// root rotation from a child (2 picks the second), 4 the root translation (8 the second), 0x10 the mask has bone 0,
// 0x20 the fade is done, 0x40 the second child has float channel 0.
class AnimCrossfade : public AnimNode
{
public:
    AnimCrossfade(int32_t flags, AnimNode* from, AnimNode* to, const AnimNode* poseOwner, float start, float target,
                  float duration, const uint16_t* mask); // 0x821C4030, AnimCrossfade_Construct
    ~AnimCrossfade() override;                          // 0x821B0988
    void Update(float dt) override;                     // 0x8221F300
    void Advance(float dt) override;                    // 0x822154F8
    void Evaluate() override;                           // 0x8220FA50

    uint16_t blendMode;        // 0x1C, how it blends: 0 blends, 1 adds, 2 and 3 by layers, 4 and 5 where present
    uint16_t curve;            // 0x1E, its curve: 0 straight, 1 ease in, 2 ease out, 3 both
    float targetWeight;        // 0x20, the weight it ends at
    float weightRange;         // 0x24, how far the weight moves
    float duration;            // 0x28, how long that takes
    float elapsed;             // 0x2C, the time so far
    const uint16_t* boneMask;  // 0x30, the bones to blend, 0xFFFF-ended; null for all
    Pose unbuiltPose;          // 0x34, never built: only its depthEnds is cleared, for the destructor
    uint8_t fadeFlags;         // 0xC4
    AnimNode* childStorage[2]; // 0xC8, the children's storage
};

// Up to four nodes played in turn, each faded in over the last; vtable 0x82166EA8.
class AnimQueue : public AnimNode
{
public:
    explicit AnimQueue(const AnimNode* poseSource); // its pose a copy of the source's; inlined into AnimSlot_Ctor
    ~AnimQueue() override;           // 0x826CB660, AnimQueue_Destroy; deleting 0x826CB5D0
    void Update(float dt) override;  // 0x82215B78
    void Advance(float dt) override; // 0x82215920
    void Evaluate() override;        // 0x82210CF0
    const uint8_t* Motion() override; // 0x82223650, the newest node's
    uint32_t ScratchSize() override;  // 0x8221BC70

    AnimNode* nodes[4];           // 0x1C, the nodes, a ring from oldest to newest
    AnimCrossfade* fades[4];      // 0x2C, the fade from each to the next, null for the newest
    uint32_t gatheredVersions[4]; // 0x3C, each node's childrenVersion when the children were last gathered
    uint8_t needsGather;          // 0x4C, set when the children need gathering again
    uint8_t ownedBits;            // 0x4D, bits: the queue deletes the node
    uint8_t copiedBits;           // 0x4E, bits: the node is evaluated elsewhere and its pose only copied
    uint8_t newest;               // 0x4F, the newest
    uint8_t oldest;               // 0x50, the oldest
    const uint16_t* boneMask;     // 0x54, the bone mask new fades take
    Pose ownPose;                 // 0x58
    float timeSincePush;          // 0xE8, the time since the last push
    float idlePushTime;           // 0xEC, when to push idleNode or a bind pose; 0 for never
    float idleFade;               // 0xF0, that push's fade
    int32_t idleFlags;            // 0xF4, its flags
    AnimNode* idleNode;           // 0xF8, what to push then, unowned
    AnimNode* bindPoseNode;       // 0xFC, the bind pose node last made

protected:
    explicit AnimQueue(const RenderGraph* graph); // inlined into AnimPlayer_ctor
};

// A model's animation player, vtable 0x8200157C; 292 bytes on the Xbox.
class AnimPlayer : public AnimQueue
{
public:
    AnimPlayer(const RenderGraph* graph, RenderGraphInstanceData* data,
               RenderGraphEffects* effects); // 0x826C9B60, AnimPlayer_ctor
    ~AnimPlayer() override;                  // 0x826C9EA0, AnimPlayer_Destroy; deleting 0x826C9E10

    const RenderGraph* renderGraph; // 0x100, the render graph
    RenderGraphInstanceData* instanceData; // 0x104, its instance's data
    Matrix44* boneMatrices;                // 0x108, the bone matrices, then the pose's buffer, in one block
    uint16_t boneCount;                    // 0x10C, the bone count
    const AnimBoneCallback* boneCallbacks; // 0x110
    const uint16_t* hookedBones;           // 0x114, the bones boneCallbacks's callbacks take
    const AnimBoneHookEntry* boneHooks; // 0x118, and their hooks; all three in one block from boneCallbacks
    uint16_t hookCount;                 // 0x11C, how many
    uint16_t isApplied;                 // 0x11E, bit 0: AnimPlayer_ApplyToModel has run since the pose was computed
    RenderGraphEffects* effects;        // 0x120, the effects its extra channels drive
};

void Pose_SetRootsToIdentity(Pose* pose);                       // 0x821DD360
void Pose_ResetRoots(Pose* pose, uint8_t value);               // 0x821DD3B8
void Pose_ctor(Pose* pose, const Skeleton* skeleton);          // 0x821DD410
void Pose_SetExtraChannelCount(Pose* pose, uint16_t count);          // 0x821DD408
void Pose_SetFloatChannelCount(Pose* pose, uint16_t count);          // 0x821CB240
void Pose_SetBoneCount(Pose* pose, uint16_t count);          // 0x8225CF78
void Pose_SetDepthEnds(Pose* pose, uint16_t* remap);         // 0x82246790
void Pose_SetDepth(Pose* pose, uint32_t depth);                // 0x821E1C20
uint16_t Pose_DepthCount(const Pose* pose);                    // 0x82233098
uint16_t Pose_BoneCount(const Pose* pose);                     // 0x82233160
uint16_t Pose_GetFloatChannelCount(const Pose* pose);                          // 0x82230318
uint16_t Pose_GetExtraChannelCount(const Pose* pose);                          // 0x8221BEA0
void Pose_GetBone(const Pose* pose, uint32_t index, const SkeletonBone** out); // 0x82A03888
uint16_t Pose_BoneParent(const Pose* pose, uint32_t index);    // 0x82A02980
uint32_t Pose_BufferSize(const Pose* pose);                    // 0x8221BE38
void Pose_GetBuffer(const Pose* pose, uint8_t** out);          // 0x822109A0
void Pose_SetBuffer(Pose* pose, uint8_t* buffer);              // 0x82210CE8
void Pose_BonePresence(const Pose* pose, uint8_t** out);       // 0x82209DD0
void Pose_ChannelPresence(const Pose* pose, uint8_t** out);    // 0x82209F00
bool Pose_FloatChannel(const Pose* pose, uint32_t index, float** out); // 0x82A02C98
bool Pose_ExtraChannel(const Pose* pose, uint32_t index, float** out); // 0x82A03840
bool AnimCrossfade_ChannelPresence(const Pose* pose, uint32_t index);  // 0x821D4128
void Pose_SetBindPose(Pose* pose);                             // 0x8224F000
void Pose_GetRootTransform(Pose* pose, RootTransform** out);   // 0x82215A40
void Pose_GetRootMotion(Pose* pose, RootTransform** out);      // 0x82215AE8
void Pose_SetRootMotionAnimatedFlags(Pose* pose, uint8_t value); // 0x82215308
void Pose_AccumulateRootMotion(AnimNode* node);                // 0x82215A50
void AnimCrossfade_DefaultFree(Pose* pose);                    // 0x82274440, frees the pose's depthEnds
bool Pose_IsBoneSkipped(const Pose* pose, uint32_t index);     // 0x82223E88
bool Pose_BoneInRange(const Pose* pose, uint16_t index);       // 0x82223F58
bool Pose_HasLocalMatrices(const Pose* pose);                      // 0x82223F88
void Pose_GetLocalMatrix(const Pose* pose, uint32_t index, Matrix44** out); // 0x82A03828
void BindPoseNode_ctor(Pose* pose, const AnimNode* player);   // 0x826C9878
void Pose_GetDepthEnds(const Pose* pose, uint16_t** out); // 0x82A02B60
void Pose_SetBoneCallbacks(Pose* pose, const AnimBoneCallback* callbacks, void* context,
                                   const uint16_t* bones); // 0x82209A98

void Quaternion_SetIdentity(Vec4* out);                                            // 0x829FBD00, the identity quaternion
void Vector4_Set(Vec4* out, float x, float y, float z, float w);               // 0x829FBDC8
void Vector3_Add(const float* a, const float* b, float* out);                    // 0x82215AF8
void Vector4_Add(const float* a, const float* b, float* out);                    // 0x82215B30
void Matrix_Translation(Matrix44* out, float x, float y, float z);              // 0x8221B5E8
void Matrix_MultiplyReversed(const Matrix44* a, const Matrix44* b, Matrix44* out); // 0x8221B640, out = b * a
void Matrix_Transpose(const Matrix44* m, Matrix44* out);                        // 0x8221ACB0
void Matrix_Identity(Matrix44* out);                                            // 0x829FB540
void Matrix_Copy(const Matrix44* from, Matrix44* to);      // 0x829FB4B0, a copy
void Matrix_Scaling(Matrix44* out, float x, float y, float z); // 0x829FB618, a scaling
void Matrix_RotationAxis(Matrix44* out, char axis, float angle);                // 0x82276E90
void Matrix_RotationQuaternion(Matrix44* out, const Vec4* q);    // 0x829FB8A0, XMMatrixRotationQuaternion
uint32_t RenderGraph_GetSkeleton(const RenderGraph* graph);                              // 0x82BC3480, its Skeleton
uint16_t Skeleton_GetFloatChannelCount(const Skeleton* skeleton);                                   // 0x82C4FB08, the float channel count
uint16_t Skeleton_GetExtraChannelCount(const Skeleton* skeleton);                                   // 0x82C4FB10, the extra channel count
void RenderGraphInstanceData_SetLastBones(RenderGraphInstanceData* data, Matrix44* bones);           // 0x829FC5E0

void Pose_ComputeBoneMatrices(Pose* pose);                             // 0x822235A0
void Pose_ComputeBoneMatricesVmx(Pose* pose, uint32_t flags);          // 0x82A02D00
void Pose_ComputeBoneMatricesWithCallbacks(Pose* pose, uint32_t flags); // 0x82A03090
void Pose_ComputeBoneMatricesScalar(Pose* pose, uint32_t flags);       // 0x82A035D0
void Matrix_FromScaleRotationTranslation(Matrix44* out, float sx, float sy, float sz, float qx, float qy, float qz,
                                              float qw, float tx, float ty, float tz); // 0x829FB940
void Matrix44_DivideColumnsByScale(float sx, float sy, float sz, Matrix44* m); // 0x82A02BD8
void Pose_ApplyInverseBindOffsets(Pose* pose);                         // 0x82223EB0
void AnimPlayer_ApplyInverseBindOffsets(Pose* pose);                   // 0x82209A90

// Pose blends: a and b into out by the weight; out may be a.
void Quaternion_Multiply(const Vec4* a, const Vec4* b, Vec4* out);              // 0x82200300
void Quaternion_Slerp(const Vec4* a, const Vec4* b, Vec4* out, float t);       // 0x829FBDE0
void Pose_BlendBones(const Pose* a, const Pose* b, float weight, Pose* out);   // 0x82C4FB18
void Pose_AddBones(const Pose* a, const Pose* b, float weight, Pose* out);     // 0x82C4FD88
void Pose_BlendBonesLayered(const Pose* a, const Pose* b, float weight, Pose* out); // 0x82C50050
void Pose_AddBonesLayered(const Pose* a, const Pose* b, float weight, Pose* out);   // 0x82C504D8
void Pose_BlendBonesWherePresent(const Pose* a, const Pose* b, float weight, Pose* out); // 0x82C50790
void Pose_AddBonesWherePresent(const Pose* a, const Pose* b, float weight, Pose* out);   // 0x82C50BE8

// A pose's float (group 0) or extra (group 1) channels for three poses at once.
struct PoseChannelGroup
{
    uint32_t group;
    float* a;
    float* b;
    float* out;
    uint32_t aCount;
    uint32_t bCount;
    uint32_t outCount;
};
void Pose_ChannelGroup(const Pose* a, const Pose* b, const Pose* out, PoseChannelGroup* group); // 0x82C50DB0
void Pose_CombinePresence(const Pose* a, const Pose* b, Pose* out);                            // 0x82C50EE0
void Pose_WeighChannels(const Pose* a, const Pose* b, float aWeight, float bWeight, Pose* out); // 0x82C51070
void Pose_BlendChannels(const Pose* a, const Pose* b, float weight, Pose* out);                // 0x82C51158
void RootTransform_Blend(const RootTransform* a, const RootTransform* b, float weight, RootTransform* out); // 0x82259E18
void RootTransform_BlendAdditive(const RootTransform* a, const RootTransform* b, float weight,
                                 RootTransform* out); // 0x82A02998
void Pose_Blend(const Pose* a, const RootTransform* aRoot, const Pose* b, const RootTransform* bRoot, float weight,
                Pose* out, RootTransform* outRoot); // 0x821E25F0
void Pose_BlendAdditive(const Pose* a, const RootTransform* aRoot, const Pose* b, const RootTransform* bRoot,
                        float weight, Pose* out, RootTransform* outRoot);           // 0x82C512D0
void Pose_BlendLayered(const Pose* a, const Pose* b, Pose* out, float weight);         // 0x82C51370
void Pose_BlendLayeredAdditive(const Pose* a, const Pose* b, Pose* out, float weight); // 0x82C513E0
void Pose_BlendWherePresent(const Pose* a, const Pose* b, Pose* out, float weight);    // 0x821E5D18
void Pose_BlendWherePresentAdditive(const Pose* a, const Pose* b, Pose* out, float weight); // 0x82C51438
void Pose_BlendMasked(const Pose* a, const Pose* b, Pose* out, float weight, const uint16_t* mask); // 0x82C51490
void Pose_BlendMaskedAdditive(const Pose* a, const Pose* b, Pose* out, float weight,
                              const uint16_t* mask); // 0x82C515B8

float AnimCrossfade_Weight(const AnimCrossfade* fade);                            // 0x8221F470
void AnimCrossfade_SetFade(AnimCrossfade* fade, float target, float duration);     // 0x826CB998

void AnimPlayer_ReleaseOldest(AnimQueue* queue);                                   // 0x82273378
void AnimPlayer_Push(AnimQueue* queue, AnimNode* node, float fade, int32_t flags); // 0x821C9708
void AnimPlayer_Play(AnimQueue* queue, AnimNode* node, float fade, int32_t flags); // 0x821C9698
void AnimPlayer_PlayUnowned(AnimQueue* queue, AnimNode* node, float fade, int32_t flags); // 0x826CB928
void AnimPlayer_Step(AnimNode* player, float dt);                                  // 0x82216218
void AnimPlayer_ComputePose(AnimPlayer* player);                                   // 0x822122A0
// Hooks the bone, keeping the hooks in bone order, and unhooks it again.
void AnimPlayer_HookBone(AnimPlayer* player, uint16_t bone, const AnimBoneHook* hook, void* context); // 0x826CA058
void AnimPlayer_UnhookBone(AnimPlayer* player, uint16_t bone);                                          // 0x826CA230
void AnimPlayer_ClearBoneHooks(AnimPlayer* player); // inlined on the Xbox: unhooks them all
void AnimPlayer_ApplyToModel(AnimPlayer* player, Matrix44* bones);                 // 0x8221AC00

void* AnimPlayer_DefaultAlloc();                                          // 0x826CBA50, a BindPoseNode's block
void Pose_InitFromRenderGraph(Pose* pose, const RenderGraph* graph); // 0x826C99D0, the player's own pose
uint16_t* AnimPlayer_BuildDepthRemap(const RenderGraph* graph);      // 0x826C9710
void Skeleton_GetChannelProperties(const Skeleton* skeleton, int32_t index, uint32_t* out); // 0x82209EE8
uint32_t RenderGraph_GetAnimPropertyCount(const RenderGraph* graph);                 // 0x82BC4478, the named parameter count
bool RenderGraph_GetAnimPropertyName(const RenderGraph* graph, int32_t index, uint32_t* name); // 0x82BC4518
bool AnimPlayer_BindNamedParameter(const RenderGraph* graph, RenderGraphInstanceData* data, const char* name,
                                   const void* value); // 0x82BC4400
bool AnimPlayer_FindExtraChannel(const RenderGraph* graph, const char* name, const char* suffix,
                                 uint32_t* out); // 0x82BC3680
uint32_t RenderGraphEffects_GetEmitterCount(const RenderGraphEffects* effects); // 0x82BC4AD8, the emitter count
uint32_t RenderGraphEffects_GetColourCount(const RenderGraphEffects* effects); // 0x82BC4AE8, the colour count
void RenderGraphEffects_BindEmitterChannels(RenderGraphEffects* effects, uint32_t index, const float* u, const float* v,
                                const float* framePosition, const float* turnX, const float* turnY,
                                const float* rotation); // 0x82BC4AF8
void AnimPlayer_BindEffectChannels(AnimPlayer* player, RenderGraphEffects* effects); // 0x826CA438
