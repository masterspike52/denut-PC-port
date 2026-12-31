#pragma once

#include <cstdint>

#include "game/anim_clip.h"
#include "game/anim_player.h"

struct AnimMixParams;
struct Entity;
struct EntityRagdoll;
struct ModelInstance;

// An entry of an animation event list: a type from kAnimEventTypes and when it runs. 0 ends the list.
struct AnimMixEvent
{
    uint16_t size;         // 0x00, its size in bytes, which must be its type's
    uint16_t skipsOnClear; // 0x02, set to skip it when its slot is cleared
    float startTime;       // 0x04, when it starts
    float endTime;         // 0x08, when it ends; 0 for an event with no length
    uint16_t type;         // 0x0C, its type
    uint16_t flags;        // 0x0E, flags joined with the type's: 1 fires skipped events, 4 runs between start and end
};

// An event type at 0x821082A0, 12 bytes on the Xbox: its name, then these.
struct AnimEventTypeInfo
{
    uint32_t flags; // as AnimMixEvent::flags
    uint32_t size;  // its events' size
};
constexpr uint32_t kAnimEventTypeInfoCount = 50;
extern const AnimEventTypeInfo kAnimEventTypes[kAnimEventTypeInfoCount];

// What a slot hands each event: the phase is kAnimEventStart, End or Run.
using AnimMixEventCallback = void (*)(const AnimMixEvent* event, int32_t index, float time, void* context,
                                      int32_t phase);
// What a slot hands each event as it's cleared.
using AnimMixEventLeave = void (*)(const AnimMixEvent* event, int32_t index, float time, void* context);

// Each third-block channel's switch, from its name's SWITCH_ID_ number; 0x44 bytes on the Xbox.
struct SwitchIdList
{
    uint32_t ids[16]; // 0x00
    int32_t isParsed; // 0x40, set once parsed
};

// Up to 16 nodes evaluated in depth order into one pose, vtable 0x82166E90; 0x180 bytes on the Xbox.
// The last node added is the root; ownedBits are the nodes it deletes, copiedBits those it only copies.
class AnimNodeGraph : public AnimNode
{
public:
    explicit AnimNodeGraph(const AnimNode* poseSource); // inlined into EntityAnimSlots_Create
    ~AnimNodeGraph() override;                          // deleting 0x826CA818
    void Update(float dt) override;                     // 0x82216120
    void Advance(float dt) override;                    // 0x82215830
    void Evaluate() override;                           // 0x822109B0
    const uint8_t* Motion() override;                   // 0x82205950
    uint32_t ScratchSize() override;                    // 0x8221BD88

    struct Order
    {
        uint16_t node;  // 0x00, the node
        uint16_t depth; // 0x02, its depth below the root
    };

    Order order[16];               // 0x1C, the nodes the root reaches, shallowest first, then those nothing reaches
    uint32_t gatheredVersions[16]; // 0x5C, each node's childrenVersion when the children were last gathered
    AnimNode* nodes[16];           // 0x9C, the nodes
    uint16_t evaluatedCount = 0;   // 0xDC, how many of order are evaluated
    uint16_t advancedCount = 0;    // 0xDE, how many are advanced
    uint16_t parallelNodes = 0;    // 0xE0, the nodes evaluated side by side; always 1
    uint16_t poseCount = 0;        // 0xE2, the different poses evaluated
    uint16_t nodeCount = 0;        // 0xE4, the node count
    uint16_t currentFlags = 0;     // 0xE6, flags: 1 the order and children are current, 2 rootIndex is
    uint16_t ownedBits = 0;        // 0xE8
    uint16_t copiedBits = 0;       // 0xEA
    uint32_t rootIndex = 0xFFFF; // 0xEC, the root, 0xFFFF for none
    Pose graphPose;           // 0xF0
};

void AnimNodeGraph_DeleteNodes(AnimNodeGraph* graph); // 0x826CAF18, deletes its nodes
void AnimNodeGraph_PickRoot(AnimNodeGraph* graph);     // 0x826CA8C0, picks the root
void AnimNodeGraph_RebuildOrder(AnimNodeGraph* graph);     // 0x826CA9A0, rebuilds the order and children
void AnimNodeGraph_OrderTree(const AnimNodeGraph* graph, uint32_t start, uint16_t* available,
                               AnimNodeGraph::Order* out, uint16_t* count, uint16_t* width); // 0x826CAFC0

// One of an entity's animation slots, vtable 0x82002CC8; 0x180 bytes on the Xbox.
class AnimSlot : public AnimQueue
{
public:
    AnimSlot(const AnimNode* poseSource, int32_t index); // 0x822830E8, AnimSlot_Ctor
    ~AnimSlot() override;                                // deleting 0x82283248
    void Advance(float dt) override;                     // 0x82215748
    virtual void Play(AnimNode* node);                    // 0x822832E8, plays it, owned
    virtual void PlayBorrowed(AnimNode* node);                    // 0x822833F8, neither owned nor copied
    virtual void PlayUnowned(AnimNode* node);                    // 0x82283508, plays it unowned

    Animation* eventAnimation;  // 0x100, the animation its events and speed calls go to
    Animation* animation;       // 0x104, what it plays
    int32_t isHeldStill;        // 0x108, set by event 13 and cleared by event 14: holds it still
    SwitchIdList switchIds;     // 0x10C
    AssetId eventsId;           // 0x150, events's id when it was loaded by id
    const AnimMixEvent* events; // 0x154, the events
    int32_t eventsAreBorrowed;  // 0x158, set when events isn't released with the slot
    AnimMixEventCallback eventCallback; // 0x15C
    AnimMixEventLeave leaveCallback;    // 0x160
    void* callbackContext; // 0x164, what both are handed
    int32_t index;         // 0x168, its index
    uint32_t advanceCount; // 0x16C, its advances since the last play
    float playFade;        // 0x170, AnimMixParams::playFade: the fade a play takes; set by event 11
    float timeSincePlay;   // 0x174, the time since the last play
    int32_t animEntry;     // 0x178, AnimMixParams::animEntry
};

// An entity's animation slots, vtable 0x8200154C: slot 0 crossfaded into by each next. 0x1A0 bytes on the Xbox.
struct EntityAnimSlots : public AnimNodeGraph
{
    EntityAnimSlots(AnimNodeGraph* inner, const AnimNode* player, uint32_t count); // 0x82282478, EntityAnimSlots_Ctor
    ~EntityAnimSlots() override;     // 0x82282A70, EntityAnimSlots_Dtor; deleting 0x822829E0
    void Advance(float dt) override; // 0x822153D0

    uint32_t slotCount;        // 0x180, how many slots
    AnimSlot** slots;          // 0x184
    AnimQueue** poseQueues;    // 0x188, a queue per slot its pose comes from; the start of the slots' block
    AnimNodeGraph* innerGraph; // 0x18C, the node its own pose comes from, in its block
    AnimCrossfade** slotFades; // 0x190, per slot past the first, the fade into it
    uint8_t* slotEndFlags;     // 0x194, per slot: 1 clear once idle, 2 fade out once finished
};

// Poses the skeleton from its entity's Havok bodies, vtable 0x8211E62C; 0x120 bytes on the Xbox.
// Its child's pose drives the bodies' joints and is otherwise unused.
class PhysicsPoseNode : public AnimNode
{
public:
    PhysicsPoseNode(Entity* entity, EntityRagdoll* bodies, AnimNode* source); // 0x82372450, PhysicsPoseNode_ctor
    ~PhysicsPoseNode() override;     // deleting 0x82372738, PhysicsPoseNode_DeletingDtor
    void Advance(float dt) override; // 0x823727E0
    void Evaluate() override;        // 0x823729B8

    Pose ownPose;              // 0x1C
    Entity* entity;            // 0xAC
    ModelInstance* model;      // 0xB0, the entity's model
    EntityRagdoll* bodies;        // 0xB4
    Vec4 entityPosition;       // 0xC0, the entity's position, kept on the root body
    Vec4 rootBoneOffset;       // 0xD0, the root bone's offset from it
    Vec4 rootBonePosition;     // 0xE0, the root bone's position, moved by the root motion
    Vec4 rootBoneRotation;     // 0xF0, a quaternion: startRotation turned by the child's root bone
    Vec4 startRotation;        // 0x100, the root bone's rotation when it was made
    AnimNode* childStorage[1]; // 0x110, the child's storage
};

// A bone's local part of a pose, from its frame and its parent's frame in the world.
void SkeletonBone_GetLocalPose(const SkeletonBone* bones, uint32_t index, Matrix44 world, Matrix44 parent,
                          PoseBone* out); // 0x82370F68

EntityAnimSlots* EntityAnimSlots_Create(const AnimNode* player, uint32_t count); // 0x822823B8
void EntityAnimSlots_ClearLayer(EntityAnimSlots* slots, int32_t layer);                                   // 0x82282B90
void EntityAnimSlots_FadeOutLayer(EntityAnimSlots* slots, int32_t layer, float fade, int32_t clearsSlot); // 0x82282C58
bool EntityAnimSlots_LayerCrossedTime(const EntityAnimSlots* slots, int32_t layer, float time);  // 0x82282D20
void AnimQueue_GoToIdle(AnimQueue* queue, float fade); // 0x826CB6E8, goes to its idle node
void AnimPlayer_PlayBorrowed(AnimQueue* queue, AnimNode* node, float fade, int32_t flags); // 0x826CB8B8
float AnimSlot_GetPlayFade(const AnimSlot* slot); // 0x82265B60, the fade a play takes
void AnimSlot_ReleaseEvents(AnimSlot* slot);           // 0x821CD3E0, lets its events go

void AnimEvents_FireOnLeave(AnimClipNode* node, int32_t index, const AnimMixEvent* events, AnimMixEventCallback callback,
                     AnimMixEventLeave leave, void* context); // 0x821EF338, the events left as a slot clears
void AnimEvents_FireSkipped(AnimClipNode* node, int32_t index, const AnimMixEvent* events,
                           AnimMixEventCallback callback, void* context); // 0x822085D0, those a first step skips
void AnimEvents_Fire(AnimClipNode* node, int32_t index, const AnimMixEvent* events, AnimMixEventCallback callback,
                     void* context); // 0x82208530
bool AnimEvents_FireOne(AnimClipNode* node, int32_t index, const AnimMixEvent* event, AnimMixEventCallback callback,
                        void* context); // 0x82282238
bool Animation_Passed(const AnimClipNode* node, float time); // 0x822086C8, the last move crossed it
float AnimClip_GetPreviousTime(const AnimClip* clip);                // 0x822087A8, the time before the last move

void SwitchIdList_Parse(SwitchIdList* list, const AnimClipNode* node); // 0x821CD260
bool AnimClip_GetProperty(const AnimClip* clip, int32_t group, uint32_t index, uint32_t* name,
                          uint32_t* value); // 0x829FB1E0, a named property of the clip's asset

EntityAnimSlots* Entity_GetOrCreateAnimSlots(Entity* entity, int32_t slots); // 0x821C0840, makes the entity's AnimPlayer and slots
void Entity_SendAnimEvent(const AnimMixEvent* event, int32_t index, float time, void* context,
                          int32_t phase); // 0x8229B6F8
void Entity_SendAnimEventKilled(const AnimMixEvent* event, int32_t index, float time, void* context); // 0x8229B760
AnimNode* Entity_CreateRagdollNode(Entity* entity, EntityAnimSlots* slots, AnimNode* root); // 0x822A96A8, the body node
void EntityAnimSlots_PlayAnimation(EntityAnimSlots* slots, int32_t slot, Animation* animation,
                          const AnimMixParams* params); // 0x82249C80
void AnimSlot_PlayAnimation(AnimSlot* slot, Animation* animation, const AnimMixEvent* events,
                                 int32_t animEntry); // 0x8224A568
void EntityAnimSlots_ApplySwitches(EntityAnimSlots* slots, ModelInstance* model); // 0x82204A88, the switches to the model
