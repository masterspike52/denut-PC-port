#include "game/anim_layers.h"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <new>
#include <vector>

#include "core/allocator.h"
#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/animation.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/model_instance.h"
#include "game/render_graph.h"
#include "game/worlds.h"
#include "libraries/havok.h"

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

uint32_t Align16(uint32_t size)
{
    return (size + 15) & ~15u;
}

bool Bit16(uint16_t bits, uint32_t index)
{
    return ((bits >> (index & 15)) & 1) != 0;
}

// Inlined on the Xbox wherever a node joins a graph: it becomes the root.
void AddNode(AnimNodeGraph* graph, AnimNode* node, bool owned)
{
    const uint16_t index = graph->nodeCount;
    graph->nodes[index] = node;
    graph->currentFlags &= ~1;
    graph->rootIndex = index;
    graph->currentFlags |= 2;
    graph->nodeCount = index + 1;
    const uint16_t bit = static_cast<uint16_t>(1 << (index & 15));
    if (owned)
        graph->ownedBits |= bit;
    else
        graph->ownedBits &= static_cast<uint16_t>(~bit);
    graph->copiedBits &= static_cast<uint16_t>(~bit);
}

// The graph index of the node, 0xFFFF when it isn't one of the graph's.
uint16_t NodeIndex(const AnimNodeGraph* graph, const AnimNode* node)
{
    for (int32_t i = graph->nodeCount - 1; i >= 0; --i)
        if (graph->nodes[i] == node)
            return static_cast<uint16_t>(i);
    return 0xFFFF;
}

// Whether any other node of the graph has this one as a child.
bool IsChildOfOther(const AnimNodeGraph* graph, uint32_t index)
{
    for (int32_t c = graph->nodeCount - 1; c >= 0; --c)
    {
        if (static_cast<uint32_t>(c) == index)
            continue;
        const AnimNode* const node = graph->nodes[c];
        for (int32_t j = node->childCount - 1; j >= 0; --j)
            if (node->children[j] == graph->nodes[index])
                return true;
    }
    return false;
}

// The node a queue goes back to when it has nothing to play, null when it has none.
const AnimNode* QueueIdle(const AnimQueue* queue)
{
    return queue->idleNode ? queue->idleNode : queue->bindPoseNode;
}

bool QueueNewestIdle(const AnimQueue* queue)
{
    const AnimNode* const idle = QueueIdle(queue);
    return idle && idle == queue->nodes[queue->newest];
}

// The events a slot drops as it plays something new or clears; inlined on the Xbox.
void ReleaseEvents(AnimSlot* slot)
{
    if (!slot->events)
        return;
    if (slot->advanceCount && slot->eventAnimation)
        AnimEvents_FireOnLeave(slot->eventAnimation, slot->index, slot->events, slot->eventCallback, slot->leaveCallback, slot->callbackContext);
    AnimSlot_ReleaseEvents(slot);
}

// Whether the root motion of the node's pose turns it.
bool TurnsRoot(const AnimNode* node)
{
    RootTransform* root;
    Pose_GetRootTransform(node->pose, &root);
    return (root->flags & 0xF) != 0;
}

// The newest fade takes the root's turn from the node it fades to.
void LockNewestFadeRoot(AnimQueue* queue)
{
    if (queue->newest != queue->oldest)
        queue->fades[(queue->newest - 1) & 3]->fadeFlags |= 1 | 2;
}

uint32_t TypeFlags(const AnimMixEvent* event)
{
    return event->type < kAnimEventTypeInfoCount ? kAnimEventTypes[event->type].flags : 0;
}

const AnimMixEvent* NextEvent(const AnimMixEvent* event)
{
    return reinterpret_cast<const AnimMixEvent*>(reinterpret_cast<const uint8_t*>(event) + event->size);
}

// objMsgId_Avatar_AnimationEvent, 20 bytes on the Xbox.
struct AvatarAnimationEventMessage
{
    int32_t type;
    float time;
    int32_t index;
    const AnimMixEvent* event;
    int32_t phase;
};

// objMsgId_Avatar_AnimationEvent_KillAnim, 16 bytes on the Xbox.
struct AvatarAnimationEventKillMessage
{
    int32_t type;
    float time;
    int32_t index;
    const AnimMixEvent* event;
};

} // namespace

// The table at 0x821082A0 less the names (animEvent_Null...).
const AnimEventTypeInfo kAnimEventTypes[kAnimEventTypeInfoCount] = {
    {0, 0x10}, {1, 0x10}, {1, 0x18}, {0, 0x50}, {1, 0x18}, {0, 0x14}, {0, 0x1C}, {1, 0x14}, {1, 0x14}, {0, 0x14},
    {0, 0x18}, {1, 0x18}, {0, 0x30}, {1, 0x40}, {0, 0x10}, {0, 0x10}, {0, 0x14}, {0, 0x30}, {0, 0x10}, {0, 0x18},
    {0, 0x14}, {0, 0x2C}, {0, 0x10}, {0, 0x10}, {0, 0x18}, {0, 0x10}, {0, 0x1C}, {0, 0x1C}, {0, 0x1C}, {1, 0x14},
    {0, 0x1C}, {0, 0x1C}, {0, 0x14}, {4, 0x1C}, {0, 0x30}, {0, 0x30}, {0, 0x24}, {0, 0x1C}, {0, 0x50}, {0, 0x50},
    {0, 0x18}, {1, 0x18}, {0, 0x1C}, {0, 0x1C}, {1, 0x18}, {4, 0x18}, {0, 0x54}, {0, 0x58}, {0, 0x50}, {0, 0x18},
};

AnimNodeGraph::AnimNodeGraph(const AnimNode* poseSource) : AnimNode(&graphPose, 0, nullptr)
{
    BindPoseNode_ctor(&graphPose, poseSource);
}

// 0x826CA818, the deleting destructor; the Xbox inlines the rest.
AnimNodeGraph::~AnimNodeGraph()
{
    AnimNodeGraph_DeleteNodes(this);
    AnimCrossfade_DefaultFree(&graphPose);
}

// 0x82216120. Steps the nodes it evaluates, then rebuilds the order once any node's children changed.
void AnimNodeGraph::Update(float dt)
{
    for (int32_t i = nodeCount - 1; i >= 0; --i)
        if (!Bit16(copiedBits, i))
            nodes[i]->Update(dt);
    if (currentFlags & 1)
    {
        for (int32_t i = nodeCount - 1; i >= 0; --i)
        {
            if (nodes[i]->childrenVersion != gatheredVersions[i])
            {
                currentFlags &= ~1;
                break;
            }
        }
    }
    if (!(currentFlags & 2) || !(currentFlags & 1))
        AnimNodeGraph_RebuildOrder(this);
}

// 0x82215830. The root's motion becomes the graph's; without a root it doesn't move.
void AnimNodeGraph::Advance(float dt)
{
    for (int32_t i = advancedCount - 1; i >= 0; --i)
        nodes[order[i].node]->Advance(dt);
    RootTransform* own;
    Pose_GetRootTransform(pose, &own);
    if (rootIndex == 0xFFFF)
    {
        std::memset(own, 0, sizeof(RootTransform));
        own->rotationW = 1.0f;
        return;
    }
    RootTransform* root;
    Pose_GetRootTransform(nodes[rootIndex]->pose, &root);
    std::memcpy(own, root, sizeof(RootTransform));
    Pose_AccumulateRootMotion(this);
}

// 0x822109B0. The deepest nodes first, up to parallelNodes side by side, each into its pose's buffer or one carved from
// the scratch; the root writes straight into the graph's buffer.
void AnimNodeGraph::Evaluate()
{
    uint8_t* own;
    Pose_GetBuffer(pose, &own);
    if (rootIndex == 0xFFFF)
    {
        if (own)
            Pose_SetBindPose(pose);
        return;
    }
    AnimNode* const root = nodes[rootIndex];
    if (Bit16(copiedBits, rootIndex))
    {
        uint8_t* source;
        Pose_GetBuffer(root->pose, &source);
        std::memcpy(own, source, Pose_BufferSize(root->pose));
        return;
    }

    uint8_t* cursor = this->scratch;
    const uint32_t poseSize = Align16(Pose_BufferSize(pose));
    const int32_t extra = (poseCount - 1) * static_cast<int32_t>(poseSize);
    uint8_t* const base = cursor + extra;
    const uint32_t per = static_cast<uint32_t>((static_cast<int32_t>(scratchBytes) - extra) / parallelNodes) & ~15u;
    const uint32_t record = per - 16;
    Pose_SetBuffer(root->pose, own);

    uint8_t* scratch[16] = {};
    uint8_t* records[16] = {};
    for (int32_t k = parallelNodes - 1; k >= 0; --k)
    {
        scratch[k] = base + k * per;
        records[k] = scratch[k] + record;
    }
    // The order entries whose nodes were handed a buffer here, the root's first.
    uint16_t given[17] = {0};
    int32_t givenCount = 1;

    int32_t i = evaluatedCount - 1;
    while (i >= 0)
    {
        const int32_t first = i;
        const uint16_t depth = order[i].depth;
        int32_t n = 0;
        do
        {
            if (order[i].depth != depth || n >= parallelNodes)
                break;
            AnimNode* const node = nodes[order[i].node];
            uint8_t* buffer;
            Pose_GetBuffer(node->pose, &buffer);
            if (!buffer)
            {
                given[givenCount++] = static_cast<uint16_t>(i);
                Pose_SetBuffer(node->pose, cursor);
                cursor += poseSize;
            }
            node->scratch = scratch[n];
            node->scratchBytes = scratch[n] ? record : 0;
            if (records[n])
                *reinterpret_cast<AnimNode**>(records[n]) = node;
            node->Evaluate();
            --i;
            ++n;
        } while (i >= 0);
        for (int32_t k = first - n + 1; k <= first; ++k)
        {
            AnimNode* const node = nodes[order[k].node];
            node->scratch = nullptr;
            node->scratchBytes = 0;
        }
    }
    for (int32_t k = givenCount - 1; k >= 0; --k)
        Pose_SetBuffer(nodes[order[given[k]].node]->pose, nullptr);
}

// 0x82205950. The first motion an advanced node has.
const uint8_t* AnimNodeGraph::Motion()
{
    const uint8_t* motion = nullptr;
    for (uint32_t i = 0; i < advancedCount && !motion; ++i)
        motion = nodes[order[i].node]->Motion();
    return motion;
}

// 0x8221BD88. A slice per side-by-side node, each the most any node needs and its record, then the extra poses.
uint32_t AnimNodeGraph::ScratchSize()
{
    if (!evaluatedCount)
        return 0;
    uint32_t largest = 0;
    for (int32_t i = evaluatedCount - 1; i >= 0; --i)
    {
        const uint32_t size = Align16(nodes[order[i].node]->ScratchSize());
        if (size > largest)
            largest = size;
    }
    return parallelNodes * (largest + 16) + (poseCount - 1) * Align16(Pose_BufferSize(pose));
}

// 0x826CAF18
void AnimNodeGraph_DeleteNodes(AnimNodeGraph* graph)
{
    for (int32_t i = graph->nodeCount - 1; i >= 0; --i)
        if (Bit16(graph->ownedBits, i) && graph->nodes[i])
            delete graph->nodes[i];
    graph->nodeCount = 0;
    graph->SetChildCapacity(0, nullptr);
}

// 0x826CA8C0. The last node added that no other node has as a child; with every node a child it stays.
void AnimNodeGraph_PickRoot(AnimNodeGraph* graph)
{
    if (!graph->nodeCount)
        graph->rootIndex = 0xFFFF;
    else
    {
        for (int32_t c = graph->nodeCount - 1; c >= 0; --c)
        {
            if (!IsChildOfOther(graph, c))
            {
                graph->rootIndex = static_cast<uint32_t>(c);
                break;
            }
        }
    }
    graph->currentFlags = static_cast<uint16_t>((graph->currentFlags & ~3) | 2);
}

// 0x826CA9A0. Orders what the root reaches, then each other tree, and gathers the children the graph's
// node has: the nodes only copied, and the outside children of the rest.
void AnimNodeGraph_RebuildOrder(AnimNodeGraph* graph)
{
    if (!(graph->currentFlags & 2))
        AnimNodeGraph_PickRoot(graph);
    graph->evaluatedCount = 0;
    graph->advancedCount = 0;
    graph->poseCount = 0;
    graph->parallelNodes = 1;
    if (graph->rootIndex != 0xFFFF)
    {
        const uint16_t count = graph->nodeCount;
        const uint16_t all = count == 0 ? 0 : count < 16 ? static_cast<uint16_t>((1u << count) - 1) : 0xFFFF;
        uint16_t available = static_cast<uint16_t>(~graph->copiedBits & all);
        AnimNodeGraph_OrderTree(graph, graph->rootIndex, &available, graph->order, &graph->evaluatedCount, &graph->parallelNodes);
        // The Xbox stores 1 over the width just found: r8 still points at parallelNodes.
        graph->parallelNodes = 1;
        graph->advancedCount = graph->evaluatedCount;
        if (available)
        {
            for (int32_t i = count - 1; i >= 0; --i)
            {
                if (!Bit16(available, i) || IsChildOfOther(graph, i))
                    continue;
                uint16_t added;
                uint16_t width;
                AnimNodeGraph_OrderTree(graph, i, &available, &graph->order[graph->advancedCount], &added, &width);
                graph->advancedCount += added;
            }
        }
        for (int32_t k = graph->evaluatedCount - 1; k >= 0; --k)
        {
            const Pose* const pose = graph->nodes[graph->order[k].node]->pose;
            int32_t later = graph->evaluatedCount - 1;
            while (later > k && graph->nodes[graph->order[later].node]->pose != pose)
                --later;
            if (later == k)
                ++graph->poseCount;
        }
    }

    // The Xbox gathers into a pooled list (0x826CB4F8); each child once, in order.
    std::vector<AnimNode*> children;
    auto listed = [&children](const AnimNode* node) {
        return std::find(children.begin(), children.end(), node) != children.end();
    };
    for (int32_t i = graph->nodeCount - 1; i >= 0; --i)
    {
        AnimNode* const node = graph->nodes[i];
        graph->gatheredVersions[i] = node->childrenVersion;
        if (Bit16(graph->copiedBits, i))
        {
            if (!listed(node))
                children.push_back(node);
            continue;
        }
        for (int32_t j = node->childCount - 1; j >= 0; --j)
        {
            AnimNode* const child = node->children[j];
            if (!listed(child) && NodeIndex(graph, child) == 0xFFFF)
                children.push_back(child);
        }
    }
    const uint16_t count = static_cast<uint16_t>(children.size());
    if (count != graph->childCount)
        graph->SetChildCapacity(count, nullptr);
    for (int32_t k = count - 1; k >= 0; --k)
    {
        if (graph->children[k] != children[k])
        {
            graph->children[k] = children[k];
            ++graph->childrenVersion;
        }
    }
    graph->currentFlags |= 1;
}

// 0x826CAFC0. Every available node the start reaches, each at its deepest depth below it, shallowest first;
// width is the most nodes sharing a depth. The ones listed stop being available.
void AnimNodeGraph_OrderTree(const AnimNodeGraph* graph, uint32_t start, uint16_t* available,
                               AnimNodeGraph::Order* out, uint16_t* count, uint16_t* width)
{
    *count = 0;
    *width = 0;
    if (!Bit16(*available, start))
        return;

    // The Xbox keeps both lists in pooled 16-entry lists.
    std::vector<AnimNodeGraph::Order> stack{{static_cast<uint16_t>(start), 0}};
    std::vector<AnimNodeGraph::Order> sorted;
    while (!stack.empty())
    {
        const AnimNodeGraph::Order entry = stack.back();
        stack.pop_back();
        auto at = std::find_if(sorted.begin(), sorted.end(),
                               [&entry](const AnimNodeGraph::Order& s) { return s.depth >= entry.depth; });
        sorted.insert(at, entry);

        const AnimNode* const node = graph->nodes[entry.node];
        const uint16_t depth = static_cast<uint16_t>(entry.depth + 1);
        for (int32_t j = node->childCount - 1; j >= 0; --j)
        {
            const uint16_t index = NodeIndex(graph, node->children[j]);
            if (index == 0xFFFF || !Bit16(*available, index))
                continue;
            auto waiting = std::find_if(stack.begin(), stack.end(),
                                        [index](const AnimNodeGraph::Order& s) { return s.node == index; });
            if (waiting != stack.end())
            {
                waiting->depth = std::max(waiting->depth, depth);
                continue;
            }
            auto done = std::find_if(sorted.begin(), sorted.end(),
                                     [index](const AnimNodeGraph::Order& s) { return s.node == index; });
            if (done == sorted.end())
                stack.push_back({index, depth});
            else if (done->depth < depth)
            {
                sorted.erase(done);
                stack.push_back({index, depth});
            }
        }
    }

    uint16_t lastDepth = 0xFFFF;
    uint16_t run = 0;
    for (const AnimNodeGraph::Order& entry : sorted)
    {
        if (entry.depth != lastDepth)
        {
            lastDepth = entry.depth;
            run = 0;
        }
        ++run;
        if (run > *width)
            *width = run;
        *available &= static_cast<uint16_t>(~(1 << (entry.node & 15)));
        out[(*count)++] = entry;
    }
}

// 0x822830E8
AnimSlot::AnimSlot(const AnimNode* poseSource, int32_t index) : AnimQueue(poseSource)
{
    eventAnimation = nullptr;
    animation = nullptr;
    isHeldStill = 0;
    switchIds.isParsed = 0;
    eventsId = 0;
    events = nullptr;
    eventsAreBorrowed = 0;
    eventCallback = nullptr;
    leaveCallback = nullptr;
    callbackContext = nullptr;
    this->index = index;
    advanceCount = 0;
    playFade = 0.25f;
    timeSincePlay = 0.0f;
    animEntry = 0;
}

// 0x82283248, the deleting destructor; AnimQueue's follows.
AnimSlot::~AnimSlot()
{
    AnimSlot_ReleaseEvents(this);
}

// 0x82215748. The first step fires the events it skipped; held still by isHeldStill it doesn't move.
void AnimSlot::Advance(float dt)
{
    if (animation)
    {
        if (events && !advanceCount && eventAnimation)
            AnimEvents_FireSkipped(eventAnimation, index, events, eventCallback, callbackContext);
        timeSincePlay += dt;
        ++advanceCount;
    }
    AnimQueue::Advance(static_cast<float>(1 - isHeldStill) * dt);
    if (events && !isHeldStill && eventAnimation)
        AnimEvents_Fire(eventAnimation, index, events, eventCallback, callbackContext);
}

// 0x822832E8
void AnimSlot::Play(AnimNode* node)
{
    const bool lock = eventAnimation && TurnsRoot(eventAnimation);
    ReleaseEvents(this);
    const float fade = AnimSlot_GetPlayFade(this);
    eventAnimation = nullptr;
    animation = nullptr;
    advanceCount = 0;
    animEntry = 0;
    timeSincePlay = 0.0f;
    AnimPlayer_Play(this, node, fade, 0);
    switchIds.isParsed = 0;
    if (lock)
        LockNewestFadeRoot(this);
}

// 0x822833F8
void AnimSlot::PlayBorrowed(AnimNode* node)
{
    const bool lock = eventAnimation && TurnsRoot(eventAnimation);
    ReleaseEvents(this);
    const float fade = AnimSlot_GetPlayFade(this);
    eventAnimation = nullptr;
    animation = nullptr;
    advanceCount = 0;
    animEntry = 0;
    timeSincePlay = 0.0f;
    AnimPlayer_PlayBorrowed(this, node, fade, 0);
    switchIds.isParsed = 0;
    if (lock)
        LockNewestFadeRoot(this);
}

// 0x82283508
void AnimSlot::PlayUnowned(AnimNode* node)
{
    const bool lock = eventAnimation && TurnsRoot(eventAnimation);
    ReleaseEvents(this);
    const float fade = AnimSlot_GetPlayFade(this);
    eventAnimation = nullptr;
    animation = nullptr;
    advanceCount = 0;
    animEntry = 0;
    timeSincePlay = 0.0f;
    AnimPlayer_PlayUnowned(this, node, fade, 0);
    switchIds.isParsed = 0;
    if (lock)
        LockNewestFadeRoot(this);
}

// 0x82282478. Per slot a queue and the slot over it in one block; each slot past the first is faded in over the
// slots before it.
EntityAnimSlots::EntityAnimSlots(AnimNodeGraph* inner, const AnimNode* player, uint32_t count) : AnimNodeGraph(inner)
{
    slotCount = count;
    innerGraph = inner;

    const uint32_t fades = count ? count - 1 : 0;
    const uint32_t queuesSize = Align16(static_cast<uint32_t>(sizeof(AnimQueue*)) * count);
    const uint32_t slotsSize = Align16(static_cast<uint32_t>(sizeof(AnimSlot*)) * count);
    const uint32_t fadesSize = Align16(static_cast<uint32_t>(sizeof(AnimCrossfade*)) * fades);
    const uint32_t statesSize = Align16(count);
    const uint32_t objects = count * (Align16(sizeof(AnimQueue)) + Align16(sizeof(AnimSlot))) +
                             fades * Align16(sizeof(AnimCrossfade));
    uint32_t type = 0;
    AllocInfo info;
    AllocInfo_Init(&info, &type);
    auto* const block = static_cast<uint8_t*>(
        g_defaultAllocator->AllocObject(queuesSize + slotsSize + fadesSize + statesSize + objects, info));
    std::memset(block, 0, queuesSize + slotsSize + fadesSize + statesSize + objects);
    poseQueues = reinterpret_cast<AnimQueue**>(block);
    slots = reinterpret_cast<AnimSlot**>(block + queuesSize);
    slotFades = reinterpret_cast<AnimCrossfade**>(block + queuesSize + slotsSize);
    slotEndFlags = block + queuesSize + slotsSize + fadesSize;

    uint8_t* at = slotEndFlags + statesSize;
    AnimNode* previous = nullptr;
    for (uint32_t i = 0; i < count; ++i)
    {
        poseQueues[i] = new (at) AnimQueue(player);
        at += Align16(sizeof(AnimQueue));
        slots[i] = new (at) AnimSlot(poseQueues[i], static_cast<int32_t>(i));
        at += Align16(sizeof(AnimSlot));
        AddNode(this, slots[i], false);
        if (i)
        {
            slotFades[i - 1] = new (at) AnimCrossfade(0, previous, slots[i], previous, 0.0f, 0.0f, 0.0f, nullptr);
            at += Align16(sizeof(AnimCrossfade));
            AddNode(this, slotFades[i - 1], false);
            previous = slotFades[i - 1];
        }
        else
            previous = slots[i];
    }
}

// 0x822829E0 is the deleting form: the destructor and Mem_Free.
// 0x82282A70
EntityAnimSlots::~EntityAnimSlots()
{
    for (uint32_t i = 0; i < slotCount; ++i)
    {
        if (i)
            slotFades[i - 1]->~AnimCrossfade();
        slots[i]->~AnimSlot();
        poseQueues[i]->~AnimQueue();
    }
    uint32_t type = 4;
    AllocInfo info;
    AllocInfo_Init(&info, &type);
    g_defaultAllocator->Free(poseQueues, info);
    innerGraph->~AnimNodeGraph();
}

// 0x822153D0. Slots marked 2 fade out once their animation's done; those marked 1 clear once they're idle.
void EntityAnimSlots::Advance(float dt)
{
    for (uint32_t i = 1; i < slotCount; ++i)
    {
        AnimSlot* const slot = slots[i];
        if (slotEndFlags[i] & 2)
        {
            if (!slot->animation || Animation_IsFinished(slot->animation))
                EntityAnimSlots_FadeOutLayer(this, static_cast<int32_t>(i), 1.0f, 1);
        }
        else if ((slotEndFlags[i] & 1) && ((slot->newest - slot->oldest) & 3) == 0 && QueueNewestIdle(slot))
            EntityAnimSlots_ClearLayer(this, static_cast<int32_t>(i));
    }
    AnimNodeGraph::Advance(dt);
}

// 0x822823B8. The slots and the graph their pose comes from share one block; it's freed through the anim
// allocator, which the Xbox never set apart from the default one.
EntityAnimSlots* EntityAnimSlots_Create(const AnimNode* player, uint32_t count)
{
    const uint32_t outer = Align16(sizeof(EntityAnimSlots));
    auto* const block = static_cast<uint8_t*>(Mem_Alloc(outer + static_cast<uint32_t>(sizeof(AnimNodeGraph))));
    if (!block)
        return nullptr;
    AnimNodeGraph* const inner = new (block + outer) AnimNodeGraph(player);
    return new (block) EntityAnimSlots(inner, player, count);
}

// 0x82282B90
void EntityAnimSlots_ClearLayer(EntityAnimSlots* slots, int32_t layer)
{
    AnimSlot* const slot = slots->slots[layer];
    ReleaseEvents(slot);
    AnimQueue_GoToIdle(slot, 0.0f);
    slot->animation = nullptr;
    slot->eventAnimation = nullptr;
    if (layer)
    {
        AnimCrossfade* const fade = slots->slotFades[layer - 1];
        fade->targetWeight = 0.0f;
        fade->weightRange = 0.0f;
        fade->duration = 0.0f;
        fade->elapsed = 0.0f;
        fade->fadeFlags |= 0x20;
    }
    slots->slotEndFlags[layer] = 0;
}

// 0x82282C58. With clearsSlot set the slot also goes back to idle and is cleared once it's there.
void EntityAnimSlots_FadeOutLayer(EntityAnimSlots* slots, int32_t layer, float fade, int32_t clearsSlot)
{
    if (!layer)
        return;
    AnimCrossfade_SetFade(slots->slotFades[layer - 1], 0.0f, fade);
    if (!clearsSlot)
        return;
    AnimSlot* const slot = slots->slots[layer];
    ReleaseEvents(slot);
    AnimQueue_GoToIdle(slot, fade);
    slot->animation = nullptr;
    slot->eventAnimation = nullptr;
    slots->slotEndFlags[layer] = 1;
}

// 0x82282D20. Whether the slot's last move took it past the time.
bool EntityAnimSlots_LayerCrossedTime(const EntityAnimSlots* slots, int32_t layer, float time)
{
    const Animation* const animation = slots->slots[layer]->animation;
    if (!animation)
        return false;
    float now = AnimPlayhead_GetTime_thisadj(&animation->clip);
    float last = AnimClip_GetPreviousTime(&animation->clip);
    if (now == last)
        return false;
    if (AnimClip_GetSpeed(&animation->clip) < 0.0f)
        std::swap(now, last);
    if (now <= last)
        return !(time < last && time >= now);
    return !(time < last || time >= now);
}

// 0x826CB6E8. With a fade the slot goes back to idle after it; an idle slot with older nodes drops them at once.
void AnimQueue_GoToIdle(AnimQueue* queue, float fade)
{
    const uint32_t extra = (queue->newest - queue->oldest) & 3;
    const bool newestIdle = QueueNewestIdle(queue);
    if (!extra && newestIdle)
        return;
    if (extra && newestIdle)
    {
        if (fade > 0.0f)
            return;
        AnimCrossfade* const last = queue->fades[(queue->newest - 1) & 3];
        last->blendMode = 0;
        last->curve = 3;
        AnimCrossfade_SetFade(last, 1.0f, 0.0f);
        return;
    }
    if (fade > 0.0f)
    {
        if (queue->idlePushTime > 0.0f && fade > queue->idlePushTime)
            return;
        queue->timeSincePush = 0.0f;
        queue->idlePushTime = fade;
        queue->idleFade = 0.0f;
        queue->idleFlags = 18;
        return;
    }
    if (queue->idleNode)
        AnimPlayer_PlayUnowned(queue, queue->idleNode, 0.0f, 18);
    else
    {
        void* const block = AnimPlayer_DefaultAlloc();
        BindPoseNode* const node = block ? new (block) BindPoseNode(queue) : nullptr;
        AnimPlayer_Play(queue, node, 0.0f, 18);
        queue->bindPoseNode = node;
    }
}

// 0x826CB8B8. The node is neither deleted nor only copied by the queue.
void AnimPlayer_PlayBorrowed(AnimQueue* queue, AnimNode* node, float fade, int32_t flags)
{
    AnimPlayer_Push(queue, node, fade, flags);
    const uint8_t bit = static_cast<uint8_t>(1 << (queue->newest & 7));
    queue->ownedBits &= static_cast<uint8_t>(~bit);
    queue->copiedBits &= static_cast<uint8_t>(~bit);
}

// 0x82265B60. None while the slot is idle with nothing older.
float AnimSlot_GetPlayFade(const AnimSlot* slot)
{
    if (((slot->newest - slot->oldest) & 3) == 0 && QueueNewestIdle(slot))
        return 0.0f;
    return slot->playFade;
}

// 0x821CD3E0
void AnimSlot_ReleaseEvents(AnimSlot* slot)
{
    if (!slot->eventsAreBorrowed && slot->events)
        Asset_Release(const_cast<AnimMixEvent*>(slot->events));
    slot->events = nullptr;
    slot->eventsAreBorrowed = 0;
    slot->eventsId = 0;
}

// 0x821EF338. The clip is moved to its end for the events that fire on a skip; each then goes to leave.
void AnimEvents_FireOnLeave(AnimClipNode* node, int32_t index, const AnimMixEvent* events, AnimMixEventCallback callback,
                     AnimMixEventLeave leave, void* context)
{
    if (!callback)
        return;
    AnimClip* const clip = &node->clip;
    const float time = AnimPlayhead_GetTime_thisadj(clip);
    const float last = AnimClip_GetPreviousTime(clip);
    AnimClipNode_SetTime(node, AnimClip_GetSpeed(clip) >= 0.0f ? 1.0f : 0.0f, false);
    AnimClip_SetPreviousTime(clip, time);
    for (const AnimMixEvent* event = events; event->type; event = NextEvent(event))
    {
        if (((event->flags | TypeFlags(event)) & 1) && !event->skipsOnClear)
            AnimEvents_FireOne(node, index, event, callback, context);
        if (leave)
            leave(event, index, AnimPlayhead_GetTime_thisadj(clip), context);
    }
    AnimClipNode_SetTime(node, time, false);
    AnimClip_SetPreviousTime(clip, last);
}

// 0x822085D0. From the clip's start, the events that fire on a skip.
void AnimEvents_FireSkipped(AnimClipNode* node, int32_t index, const AnimMixEvent* events,
                           AnimMixEventCallback callback, void* context)
{
    if (!callback)
        return;
    AnimClip* const clip = &node->clip;
    const float last = AnimClip_GetPreviousTime(clip);
    AnimClip_SetPreviousTime(clip, AnimClip_GetSpeed(clip) >= 0.0f ? 0.0f : 1.0f);
    for (const AnimMixEvent* event = events; event->type; event = NextEvent(event))
        if ((event->flags | TypeFlags(event)) & 1)
            AnimEvents_FireOne(node, index, event, callback, context);
    AnimClip_SetPreviousTime(clip, last);
}

// 0x82208530
void AnimEvents_Fire(AnimClipNode* node, int32_t index, const AnimMixEvent* events, AnimMixEventCallback callback,
                     void* context)
{
    if (!callback)
        return;
    for (const AnimMixEvent* event = events; event->type; event = NextEvent(event))
        if (event->type >= kAnimEventTypeInfoCount || event->size == kAnimEventTypes[event->type].size)
            AnimEvents_FireOne(node, index, event, callback, context);
}

// 0x82282238. Phase 0 as the start is passed, 2 while between start and end, 1 as the end is passed.
bool AnimEvents_FireOne(AnimClipNode* node, int32_t index, const AnimMixEvent* event, AnimMixEventCallback callback,
                        void* context)
{
    // The Xbox reads the size past its table for a type of 50 or more.
    if (event->type >= kAnimEventTypeInfoCount || event->size != kAnimEventTypes[event->type].size)
        return false;
    AnimClip* const clip = &node->clip;
    const bool started = Animation_Passed(node, event->startTime);
    if (started && callback)
        callback(event, index, AnimPlayhead_GetTime_thisadj(clip), context, 0);
    if ((event->flags | TypeFlags(event)) & 4)
    {
        const float now = AnimPlayhead_GetTime_thisadj(clip);
        if (now >= event->startTime && now < event->endTime && callback)
            callback(event, index, AnimPlayhead_GetTime_thisadj(clip), context, 2);
    }
    const bool ended = event->endTime != 0.0f && Animation_Passed(node, event->endTime);
    if (ended && callback)
        callback(event, index, AnimPlayhead_GetTime_thisadj(clip), context, 1);
    return started || ended;
}

// 0x822086C8
bool Animation_Passed(const AnimClipNode* node, float time)
{
    const AnimClip* const clip = &node->clip;
    float now = AnimPlayhead_GetTime_thisadj(clip);
    float last = AnimClip_GetPreviousTime(clip);
    if (now == last)
        return false;
    if (AnimClip_GetSpeed(clip) < 0.0f || AnimClip_IsReversed(clip))
        std::swap(now, last);
    if (now > last)
        return time >= last && time < now;
    return time >= last || time < now;
}

// 0x822087A8
float AnimClip_GetPreviousTime(const AnimClip* clip)
{
    return AnimPlayhead_GetPreviousTime(&clip->playhead);
}

// 0x821CD260. Each third-block channel is named SWITCH_ID_ and its switch's number.
void SwitchIdList_Parse(SwitchIdList* list, const AnimClipNode* node)
{
    const uint16_t count = node->clip.switchCount;
    for (uint32_t i = 0; i < count; ++i)
    {
        uint32_t name = 0;
        uint32_t value = 0;
        AnimClip_GetProperty(&node->clip, 3, i, &name, &value);
        list->ids[i] = static_cast<uint32_t>(std::atoi(CaffAt<const char>(name) + std::strlen("SWITCH_ID_")));
    }
    list->isParsed = 1;
}

// 0x829FB1E0
bool AnimClip_GetProperty(const AnimClip* clip, int32_t group, uint32_t index, uint32_t* name, uint32_t* value)
{
    const auto* const properties = CaffAt<const RenderGraphProperties>(clip->asset->groupProperties[group]);
    const uint32_t count = RenderGraphProperties_GetCount(properties);
    if (!count || index >= count)
        return false;
    const RenderGraphProperty* property = nullptr;
    RenderGraphProperties_GetAt(properties, static_cast<int32_t>(index), &property);
    *name = property->name;
    RenderGraphProperty_GetValue(property, value);
    return true;
}

// 0x821C0840
EntityAnimSlots* Entity_GetOrCreateAnimSlots(Entity* entity, int32_t slots)
{
    if (!entity->animPlayer)
        entity->animPlayer = AnimPlayer_Create(reinterpret_cast<ModelInstance*>(entity->model));
    if (!entity->animSlots)
    {
        EntityAnimSlots* const created = EntityAnimSlots_Create(entity->animPlayer, static_cast<uint32_t>(slots));
        entity->animSlots = created;
        AnimPlayer_PlayBorrowed(entity->animPlayer, created, 0.0f, 0x12);
        if (entity->ragdoll)
            Entity_CreateRagdollNode(entity, created, created->rootIndex == 0xFFFF ? nullptr : created->nodes[created->rootIndex]);
        for (uint32_t i = 0; i < created->slotCount; ++i)
        {
            AnimSlot* const slot = created->slots[i];
            slot->eventCallback = Entity_SendAnimEvent;
            slot->leaveCallback = Entity_SendAnimEventKilled;
            slot->callbackContext = entity;
        }
    }
    return entity->animSlots;
}

// 0x8229B6F8
void Entity_SendAnimEvent(const AnimMixEvent* event, int32_t index, float time, void* context, int32_t phase)
{
    AvatarAnimationEventMessage message;
    WorldMessage_Init(&message, kObjMsgAvatarAnimationEvent);
    message.time = time;
    message.index = index;
    message.event = event;
    message.phase = phase;
    static_cast<WorldActorObject*>(context)->HandleMessage(&message);
}

// 0x8229B760
void Entity_SendAnimEventKilled(const AnimMixEvent* event, int32_t index, float time, void* context)
{
    AvatarAnimationEventKillMessage message;
    WorldMessage_Init(&message, kObjMsgAvatarAnimationEventKillAnim);
    message.time = time;
    message.index = index;
    message.event = event;
    static_cast<WorldActorObject*>(context)->HandleMessage(&message);
}

namespace
{

const RagdollBody& RootBody(const EntityRagdoll* bodies)
{
    return bodies->bodies[bodies->ragdoll->rootEntry->bodyIndex];
}

// A body's bone's frame in the world.
Matrix44 BodyBoneFrame(const RagdollBody& body)
{
    return Matrix44_Multiply(body.source->boneInBody, body.pose);
}

Vec4 BoneRotation(const SkeletonBone& bone)
{
    return Vec4{bone.rotation[0], bone.rotation[1], bone.rotation[2], bone.rotation[3]};
}

// A bone's rotation in a pose's buffer; the Xbox loads it unaligned.
Vec4 PoseRotation(const uint8_t* buffer, uint32_t bone)
{
    Vec4 rotation;
    std::memcpy(&rotation, buffer + sizeof(PoseBone) * bone, sizeof(rotation));
    return rotation;
}

} // namespace

// 0x82372450. Starts at the root bone's frame and sets the bodies' +0xB4 and +0xB8 to 4 and 24.
PhysicsPoseNode::PhysicsPoseNode(Entity* entity, EntityRagdoll* bodies, AnimNode* source)
    : AnimNode(&ownPose, 1, childStorage)
{
    auto* const model = reinterpret_cast<ModelInstance*>(entity->model);
    Pose_InitFromRenderGraph(&ownPose, reinterpret_cast<const RenderGraphInstance*>(model->renderGraph)->graph);
    this->entity = entity;
    this->model = model;
    this->bodies = bodies;
    entityPosition = entity->position;
    if (children[0] != source)
    {
        children[0] = source;
        ++childrenVersion;
    }
    Matrix44 frame;
    Entity_GetBoneFrame(&frame, entity, static_cast<uint16_t>(RootBody(bodies).source->bone));
    rootBonePosition = frame.r[3];
    startRotation = Quat_Normalize(Quat_FromMatrix(frame));
    rootBoneRotation = startRotation;
    bodies->linearDamping = 4.0f;   // flt_82D99420
    bodies->angularDamping = 24.0f; // flt_82D9941C
    rootBoneOffset = Vec4{rootBonePosition.x - entityPosition.x, rootBonePosition.y - entityPosition.y, rootBonePosition.z - entityPosition.z, rootBonePosition.w - entityPosition.w};
}

// 0x82372738
PhysicsPoseNode::~PhysicsPoseNode()
{
    AnimCrossfade_DefaultFree(&ownPose);
}

// 0x823727E0. Leaves its child be: keeps entityPosition on the root body and moves rootBonePosition by the root motion.
void PhysicsPoseNode::Advance(float)
{
    const RagdollBody& root = RootBody(bodies);
    const Matrix44 frame = BodyBoneFrame(root);
    Matrix44 unused;
    Entity_GetBoneFrame(&unused, entity, static_cast<uint16_t>(root.source->bone));
    RootTransform* transform;
    Pose_GetRootTransform(pose, &transform);
    const Vec4 motion{transform->translation[0], transform->translation[1], transform->translation[2], 0.0f};
    Pose_AccumulateRootMotion(this);
    rootBonePosition = Vec4{rootBonePosition.x + motion.x, rootBonePosition.y + motion.y, rootBonePosition.z + motion.z, rootBonePosition.w};
    entityPosition = Vec4{frame.r[3].x - rootBoneOffset.x, frame.r[3].y - rootBoneOffset.y, frame.r[3].z - rootBoneOffset.z, frame.r[3].w - rootBoneOffset.w};
}

// 0x823729B8. Each body's frame becomes its bone's local part; with a child, the child's bones become the joints'
// targets, and the root takes the child's root rotation.
void PhysicsPoseNode::Evaluate()
{
    const auto* const graph = reinterpret_cast<const RenderGraphInstance*>(model->renderGraph)->graph;
    SkeletonBone* bones;
    ModelInstance_GetBoneArray(graph, &bones);
    const uint32_t boneBytes = sizeof(PoseBone) * Pose_BoneCount(pose);
    const uint32_t restBytes = Align16(Pose_BufferSize(pose)) - boneBytes;
    uint8_t* buffer;
    Pose_GetBuffer(pose, &buffer);
    std::memset(buffer + boneBytes, 0, restBytes);

    for (int32_t k = bodies->keptBoneCount - 1; k >= 0; --k)
    {
        const RagdollKeptBone& kept = bodies->keptBones[k];
        Pose_GetBuffer(pose, &buffer);
        std::memcpy(buffer + sizeof(PoseBone) * kept.bone, &kept.pose, sizeof(PoseBone));
    }

    uint8_t* source = nullptr;
    if (childCount == 1)
        Pose_GetBuffer(children[0]->pose, &source);

    const float minForce = std::bit_cast<float>(0xFF7FFFEEu); // flt_82109FF0, a hair inside -FLT_MAX
    const float maxForce = std::bit_cast<float>(0x7F7FFFEEu); // flt_82109980
    for (int32_t i = static_cast<int32_t>(bodies->ragdoll->entryCount) - 1; i >= 0; --i)
    {
        RagdollBody* const body = &bodies->bodies[i];
        HavokRigidBody_SetDamping(body->rigidBody, bodies->linearDamping, bodies->angularDamping);
        Pose_GetBuffer(pose, &buffer);
        const RagdollBone* const entry = body->source;
        PoseBone* const out = reinterpret_cast<PoseBone*>(buffer) + entry->bone;
        const Matrix44 frame = Matrix44_Multiply(entry->boneInBody, body->pose);
        if (body->parent)
        {
            if (source)
            {
                const Vec4 bone = Quat_Normalize(PoseRotation(source, entry->bone));
                const Matrix44 target = Matrix44_Multiply(entry->boneToJointTarget, Matrix44_RotationQuaternion(bone));
                const Vec4 rotation = Quat_Normalize(Quat_FromMatrix(target));
                hkpPoweredChainMapper_SetTargetRotation(bodies->poweredChain, entry->chainLink, &rotation);
                for (int32_t axis = 0; axis < 3; ++axis)
                    hkpPoweredChainMapper_SetForceLimits(bodies->poweredChain, entry->chainLink, axis, minForce, maxForce);
            }
            SkeletonBone_GetLocalPose(bones, entry->bone, frame, Matrix44_Multiply(body->jointFrame, body->parent->pose),
                                 out);
            continue;
        }

        const uint32_t rootBone = bodies->ragdoll->rootEntry->bone;
        if (bones[rootBone].parent == 0xFFFF)
        {
            if (source)
                rootBoneRotation = Quat_Multiply(startRotation, Quat_Normalize(PoseRotation(source, entry->bone)));
            SkeletonBone_GetLocalPose(bones, entry->bone, frame, entity->transform, out);
            continue;
        }
        // The root bone has a parent: parentInRootBone and firstBoneInRootBone place it and bone 0 by the root body.
        const Matrix44 parent = Matrix44_Multiply(bodies->parentInRootBone, frame);
        const Matrix44 boneZero = Matrix44_Multiply(bodies->firstBoneInRootBone, frame);
        Pose_GetBuffer(pose, &buffer);
        SkeletonBone_GetLocalPose(bones, rootBone, frame, parent, reinterpret_cast<PoseBone*>(buffer) + rootBone);
        Pose_GetBuffer(pose, &buffer);
        SkeletonBone_GetLocalPose(bones, 0, boneZero, entity->transform, reinterpret_cast<PoseBone*>(buffer));
    }
}

// 0x82370F68. Takes each bone's bind rotation off its frame and its parent's, then the frame against the parent's.
void SkeletonBone_GetLocalPose(const SkeletonBone* bones, uint32_t index, Matrix44 world, Matrix44 parent, PoseBone* out)
{
    const SkeletonBone& bone = bones[index];
    const Matrix44 frame = Matrix44_Multiply(Matrix_Inverse(Matrix44_RotationQuaternion(BoneRotation(bone))), world);
    if (bone.parent != 0xFFFF)
    {
        const Matrix44 parentBind = Matrix44_RotationQuaternion(BoneRotation(bones[bone.parent]));
        parent = Matrix44_Multiply(Matrix_Inverse(parentBind), parent);
    }
    const Matrix44 local = Matrix44_Multiply(frame, Matrix_Inverse(parent));
    out->scale = Vec4{1.0f, 1.0f, 1.0f, 1.0f};
    out->translation = Vec4{local.r[3].x - bone.parentOffset[0], local.r[3].y - bone.parentOffset[1],
                            local.r[3].z - bone.parentOffset[2], local.r[3].w};
    out->rotation = Quat_Normalize(Quat_Normalize(Quat_FromMatrix(local)));
}

// 0x822A96A8. The body node goes over the root, then a fade over both blends the body node's bones in.
AnimNode* Entity_CreateRagdollNode(Entity* entity, EntityAnimSlots* slots, AnimNode* root)
{
    if (entity->ragdollNode)
        delete entity->ragdollNode;
    void* const block = AnimAlloc(sizeof(PhysicsPoseNode), 0);
    PhysicsPoseNode* const node = block ? new (block) PhysicsPoseNode(entity, entity->ragdoll, root) : nullptr;
    entity->ragdollNode = node;
    AddNode(slots, node, false);
    void* const fadeBlock = AnimAlloc(sizeof(AnimCrossfade), 0);
    AnimCrossfade* const fade =
        fadeBlock ? new (fadeBlock) AnimCrossfade(0, node, root, node, 1.0f, 1.0f, 0.0f,
                                                  entity->ragdoll->ragdoll->fadedBones)
                  : nullptr;
    AddNode(slots, fade, true);
    return entity->ragdollNode;
}

// 0x82249C80
void EntityAnimSlots_PlayAnimation(EntityAnimSlots* slots, int32_t slot, Animation* animation, const AnimMixParams* params)
{
    float start = params->startTime;
    if (start == -1.0f)
    {
        const Animation* const playing = slots->slots[slot]->animation;
        start = playing ? AnimPlayhead_GetTime_thisadj(&playing->clip) : 0.0f;
    }
    else if (start == -2.0f)
    {
        g_randomSeed = g_randomSeed * 1664525 + 1013904223;
        start = std::bit_cast<float>((g_randomSeed & 0x7FFFFF) | 0x3F800000) - 1.0f;
    }
    AnimClipNode_SetTime(animation, start, true);
    AnimClip_SetPreviousTime(&animation->clip, start);
    AnimClip_SetWrapMode(&animation->clip, params->wrapMode);
    if (params->speed == 0.0f)
        AnimClipNode_SetSpeed(animation, 1.0f);
    else
        AnimClipNode_SetDuration(animation, params->speed);

    AnimSlot* const target = slots->slots[slot];
    target->playFade = params->playFade;
    if (params->events)
        AnimSlot_PlayAnimation(target, animation, static_cast<const AnimMixEvent*>(params->events),
                                    static_cast<int32_t>(params->animEntry));
    else
    {
        const auto* const events = static_cast<const AnimMixEvent*>(Asset_Get(&params->eventsId, 0));
        AnimSlot_PlayAnimation(target, animation, events, static_cast<int32_t>(params->animEntry));
        target->eventsAreBorrowed = 0;
        target->eventsId = params->eventsId;
    }
    if ((params->rootLockFlags & 1) && target->newest != target->oldest)
        target->fades[(target->newest - 1) & 3]->fadeFlags |= 4 | 8;
    if ((params->rootLockFlags & 2) && target->newest != target->oldest)
        target->fades[(target->newest - 1) & 3]->fadeFlags |= 1 | 2;

    if (!slot)
        return;
    AnimCrossfade* const fade = slots->slotFades[slot - 1];
    const float weight = params->blendType == 32 ? 0.5f : 1.0f;
    if (params->endMode == 65)
        slots->slotEndFlags[slot] = 3;
    int32_t mode = 0;
    switch (params->blendType)
    {
    case 33:
        mode = 1;
        break;
    case 34:
        mode = 4;
        break;
    }
    fade->curve = static_cast<uint16_t>(mode / 6);
    fade->blendMode = static_cast<uint16_t>(mode % 6);
    AnimCrossfade_SetFade(fade, weight, params->layerFade);
}

// 0x8224A568. Plays the animation with its events; a root turn on either side keeps the fade's root locked.
void AnimSlot_PlayAnimation(AnimSlot* slot, Animation* animation, const AnimMixEvent* events, int32_t animEntry)
{
    bool lock = slot->eventAnimation && TurnsRoot(slot->eventAnimation);
    if (TurnsRoot(animation))
        lock = true;
    ReleaseEvents(slot);
    const float fade = AnimSlot_GetPlayFade(slot);
    slot->eventAnimation = animation;
    slot->animation = animation;
    slot->advanceCount = 0;
    slot->animEntry = animEntry;
    slot->timeSincePlay = 0.0f;
    AnimPlayer_Play(slot, animation, fade, 0);
    slot->events = events;
    slot->eventsAreBorrowed = 1;
    SwitchIdList_Parse(&slot->switchIds, animation);
    if (lock)
        LockNewestFadeRoot(slot);
}

// 0x82204A88. Each slot's switch channels set the model's switches.
void EntityAnimSlots_ApplySwitches(EntityAnimSlots* slots, ModelInstance* model)
{
    for (uint32_t s = 0; s < slots->slotCount; ++s)
    {
        const AnimSlot* const slot = slots->slots[s];
        if (!slot->animation || !slot->switchIds.isParsed)
            continue;
        const AnimClip* const clip = &slot->animation->clip;
        const uint16_t count = AnimClip_GetSwitchCount(clip);
        for (uint32_t i = 0; i < count; ++i)
        {
            uint32_t name = 0;
            uint32_t value = 0;
            AnimClip_GetProperty(clip, 3, i, &name, &value);
            const float f = value ? *CaffAt<const float>(value) : 0.0f;
            ModelObjectValues_Set(&model->objectValues, static_cast<uint8_t>(slot->switchIds.ids[i]),
                                 static_cast<uint8_t>(static_cast<int32_t>(f)));
        }
    }
}
