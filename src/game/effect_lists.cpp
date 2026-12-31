#include "game/effect_lists.h"

#include "core/asset_key.h"
#include "core/io/file_manager.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/level_script.h"
#include "game/replay_recorder.h"

namespace
{
constexpr uint8_t kAnyDatabase = 0xFF;
constexpr float kNoDuration = -1.0f; // flt_820FF2E8

// An entry of a kind 4 effect's asset, from 4 bytes in.
struct EffectListEntry
{
    AssetId effectId; // 0x00, the effect
    uint32_t unk04;
};

// Sets the replay's first record flag while the script records handles.
void SetRecording(uint8_t value)
{
    LevelScript* const script = Level_CurrentScript();
    if (script && script->keepsHandles && !script->isReplay)
        script->recordsEffects[0] = value;
}
}  // namespace

// 0x822FFA08. Spawns each listed effect the file manager has, at the effect's place, unrecorded.
EffectListInstance::EffectListInstance(Effect* effect, void* asset, float time, const AssetId* id, EffectManager* manager)
{
    lastUpdateTime = time;
    startTime = time;
    childManager = manager;
    firstChild = nullptr;
    ownerEffect = effect;
    const uint32_t count = Asset_GetSize(asset) >> 3;
    const auto* entry = reinterpret_cast<const EffectListEntry*>(static_cast<const uint8_t*>(asset) + 4);
    Child* last = nullptr;
    for (uint32_t i = 0; i < count; ++i, ++entry)
    {
        if (!entry->effectId)
            continue;
        AssetKey key(entry->effectId);
        if (!FileManager_Contains(&key, kAnyDatabase))
            continue;
        SetRecording(0);
        Effect* const spawned =
            Effect_Spawn(manager, &entry->effectId, &ownerEffect->position, true, 0, id, time, kNoDuration, nullptr, nullptr);
        SetRecording(1);
        if (!spawned)
            continue;
        auto* const child = static_cast<Child*>(Mem_Alloc(sizeof(Child)));
        if (last)
            last->next = child;
        else
            firstChild = child;
        last = child;
        child->effect = spawned;
        child->instance = spawned->instance;
        child->next = nullptr;
    }
    childrenActive = effect->isActive;
}

// 0x822FFBB0 is the deleting form: the destructor and Mem_Free.
// 0x822FFC08. Removes each child effect from the manager.
EffectListInstance::~EffectListInstance()
{
    for (Child* child = firstChild; child;)
    {
        Child* const next = child->next;
        EffectManager_RemoveEffect(childManager, child->effect);
        Mem_Free(child);
        child = next;
    }
    firstChild = nullptr;
}

// 0x822FFC68
int32_t EffectListInstance::SetParameter(int32_t param, uintptr_t value)
{
    for (Child* child = firstChild; child; child = child->next)
        child->instance->SetParameter(param, value);
    if (param != 5)
        return EffectInstance::SetParameter(param, value);
    startTime = lastUpdateTime;
    ownerEffect->isActive = 1;
    EffectInstance_RecordParameter(this, 5, 0, 0);
    return 0;
}

// 0x82266D88. Gives the children the effect's isActive when it changed; while the effect is placed or held, also its
// frame, and it's done once every live child has stopped.
void EffectListInstance::Update(float time)
{
    Effect* effect = ownerEffect;
    if (childrenActive != effect->isActive)
    {
        for (Child* child = firstChild; child; child = child->next)
            child->effect->isActive = ownerEffect->isActive;
        effect = ownerEffect;
        childrenActive = effect->isActive;
    }
    if ((effect->wasPlaced || effect->skipsPlacement) && effect->isActive)
    {
        bool done = true;
        for (Child* child = firstChild; child; child = child->next)
        {
            Effect* const other = child->effect;
            if (!other->isFinished && other->isActive)
                done = false;
            other->boneBuffers = ownerEffect->boneBuffers;
            child->effect->followedFrame = ownerEffect->followedFrame;
            child->effect->transform = ownerEffect->transform;
            child->effect->transformChanged = ownerEffect->transformChanged;
        }
        if (done)
            ownerEffect->isFinished = 1;
    }
    lastUpdateTime = time;
}

// 0x822FFD58
EffectListSystem::~EffectListSystem()
{
    for (Node* node = firstNode; node;)
    {
        if (node->instance)
        {
            delete node->instance;
            node->instance = nullptr;
        }
        Node* const next = node->next;
        Mem_Free(node);
        node = next;
    }
    firstNode = nullptr;
}

// 0x822FFD00, EffectListSystem's deleting destructor: the body above, then Mem_Free.

// 0x822FFDD0
EffectInstance* EffectListSystem::CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void*)
{
    auto* const node = static_cast<Node*>(Mem_Alloc(sizeof(Node)));
    node->instance = new EffectListInstance(effect, asset, time, id, manager);
    node->next = firstNode;
    firstNode = node;
    return node->instance;
}

// 0x82266D00
void EffectListSystem::Update(GameWorld*, float time)
{
    for (Node* node = firstNode; node;)
    {
        Node* const next = node->next;
        Effect* const effect = node->instance->ownerEffect;
        if (effect->heldByModel || effect->heldBySpawner || !effect->isFinished)
        {
            static_cast<EffectListInstance*>(node->instance)->Update(time);
            node = node->next;
        }
        else
        {
            EffectManager_RemoveEffect(manager, effect);
            node = next;
        }
    }
}
