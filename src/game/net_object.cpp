#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <list>
#include <string>
#include <vector>

#include "core/memory.h"
#include "core/system_clock.h"
#include "game/multiplayer.h"
#include "game/net_message.h"
#include "game/network.h"

namespace
{
constexpr int32_t kCreateNetObjMsgType = 13;
constexpr int32_t kLinkGetsObjects = 1; // a link's linkState while it gets the party's objects
constexpr float kObjectsPerSendRate = 2.0f; // 0x820FF0B0: a link gets this many objects per unit of its sendRate

// The object's first source in the list, as 0x826A2538 finds it.
std::list<NetPrioritySource*>::iterator FindSource(std::list<NetPrioritySource*>& sources, const MultiplayerObject* object)
{
    return std::find_if(sources.begin(), sources.end(),
                        [object](const NetPrioritySource* source) { return source->object == object; });
}
} // namespace

// 0x8267B620
MultiplayerObject::MultiplayerObject(MultiplayerSession* party, uint16_t classId)
{
    this->party = party;
    key = kNoNetObjKey;
    fieldScope.kind = 2;
    ++party->netObjects->objectCount;
    Group8267B940(this, classId, nullptr, this->party->localMachine);
}

// 0x8267B718. The Xbox also builds the text "Remote netobj construct" and drops it.
MultiplayerObject::MultiplayerObject(const RemoteObjectParams* params)
{
    party = params->machine->party;
    this->key = kNoNetObjKey;
    fieldScope.kind = 2;
    ++party->netObjects->objectCount;
    const NetObjKey key = params->key;
    Group8267B940(this, key.classId, &key, params->machine);
    unk5D = 1;
    tellsLinks = 1;
    NetObjNewOwner_util(this, params->fieldStates);
    if (NetMachine* const link = Common_util_8268C3F0(party, static_cast<uint32_t>(fields->owner->key)))
        createAcked[link->peerSlot] = true;
}

// 0x8267BE28
// 0x8267B6C0 is its deleting form.
MultiplayerObject::~MultiplayerObject()
{
    Common_util_helper_8269FF50(SlaveNetParty_util_821CF4F8(), this);
    MultiplayerSession* const party = this->party;
    --party->netObjects->objectCount;
    if (NetObj_IsLocal(this) && tellsLinks)
    {
        for (const auto& [key, machine] : party->links)
        {
            if (machine->linkState == kLinkGetsObjects)
                Common_util_helper_8267CF90(this, machine);
        }
    }
    unk5D = 0;
    Common_util_helper_82680910(party->netObjects, this);
    if (key.machineSlot == party->localMachine->peerSlot && !keepsId)
        party->netObjects->freeIds.at(key.classId).push_back(key.index);
    key.isValid = 0;
    key.machineSlot = 0x8000;
    key.classId = 0x8000;
    key.index = 0x8000;
    delete fields;
    fields = nullptr;
}

// 0x8267C018
void SlaveNetParty_util_8267C018(const std::string& name, uint16_t classId, uint16_t ids,
                                 NetFieldBlock* (*makeFields)(MultiplayerObject* object),
                                 void (*makeRemote)(RemoteObjectParams* params),
                                 void (*destroy)(MultiplayerObject* object), NetFieldBlockDesc* desc,
                                 MultiplayerSession* party, bool flag)
{
    desc->name = name;
    NetObjectClass entry{};
    entry.name = name;
    entry.classId = classId;
    entry.maxObjects = ids;
    uint16_t bits = 0;
    for (uint32_t rest = ids >= 2 ? ids - 1u : ids; rest; rest >>= 1)
        ++bits;
    entry.idBits = bits;
    entry.makeFields = makeFields;
    entry.makeRemote = makeRemote;
    entry.destroy = destroy;
    entry.fieldDescs = desc;
    entry.handsOverObjects = flag ? 1 : 0;
    party->netObjects->classes.push_back(entry);
}

// 0x8267B940
void Group8267B940(MultiplayerObject* object, uint16_t classId, const NetObjKey* key, NetMachine* machine)
{
    object->unk5D = 0;
    if (key && key != &object->key)
        object->key = *key;
    object->syncNumber = 0;
    object->tellsLinks = 0;
    object->fields = nullptr;
    object->keepsId = 0;
    object->ownership = 0;
    object->askTime = 0.0f;
    object->handedTime = 0.0f;
    MultiplayerSession* const party = object->party;
    if (machine->vf4())
        object->key = Group8267B940_82680600(party->netObjects, static_cast<uint16_t>(party->localMachine->peerSlot), classId);

    PartyNetObjects* const objects = party->netObjects;
    const NetObjKey& own = object->key;
    if (own.isValid)
        object->fieldScope.key = static_cast<int32_t>(((static_cast<uint32_t>(own.classId) << 4 | own.machineSlot) << 9) | own.index);
    else
        object->fieldScope.key = static_cast<int32_t>(g_currentNetworkSettings->noClass << 13);
    object->fieldScope.kind = 1;

    object->objectClass = &objects->classes.at(classId);
    object->fields = object->objectClass->makeFields(object);
    ObjectFieldCodec_util_8267B5B8(object->fields, machine);
    NetMachine_util(object->fields, object->objectClass->fieldDescs, &object->fieldScope);
    ObjectFieldCodec_util_8267B548(object->fields, true);
    object->createAcked.clear();
    object->createAcked.resize(16, false);
    Group8267B940_82680818(objects, object);
    object->createTime = SystemClock_GetInstance()->GetMilliseconds();
}

// 0x8267B5B8
void ObjectFieldCodec_util_8267B5B8(NetFieldBlock* block, NetMachine* machine)
{
    block->owner = machine;
    block->ownerPeer = Common_util_8268C608(machine);
    block->ownerKey = machine->key;
}

// 0x8267B328
void NetMachine_util(NetFieldBlock* block, NetFieldBlockDesc* desc, NetFieldScope* scope)
{
    block->descs = desc;
    block->scope = scope;
    const uint32_t count = desc->fieldCount;
    block->fields = count ? static_cast<NetField**>(Mem_Alloc(count * sizeof(NetField*))) : nullptr;
    if (block->fields)
        std::fill_n(block->fields, count, nullptr);
    block->vf2();
}

// 0x8267B548
void ObjectFieldCodec_util_8267B548(NetFieldBlock* block, bool initial)
{
    const uint32_t count = block->descs->fieldCount;
    for (uint32_t i = 0; i < count; ++i)
    {
        NetField* const field = i < block->descs->fieldCount ? block->fields[i] : nullptr;
        ObjectFieldCodec_util_helper(field, block->owner, initial);
    }
}

// 0x8267CF90
void Common_util_helper_8267CF90(MultiplayerObject* object, NetMachine* machine)
{
    // A create message still queued for the machine goes; the peer isn't checked, as on the Xbox.
    NetPeerMessageCursor cursor{static_cast<uint32_t>(machine->peerId), nullptr};
    NetPeer* const peer = Network_FindPeer(cursor.peerId);
    cursor.message = peer->sendQueue.first;
    if (!cursor.message)
        cursor.message = peer->resendQueue.first;
    while (cursor.message)
    {
        if (cursor.message->vf1() == kCreateNetObjMsgType)
        {
            auto* const create = static_cast<CreateNetObjMsg_c*>(cursor.message);
            if (create->isCreate && NetObjID_Equals(&create->netObjId, &object->key))
            {
                delete create;
                break;
            }
        }
        ObjectFieldCodec_shared_8224C6C0(&cursor);
    }

    auto* const message = new CreateNetObjMsg_c(object, static_cast<uint32_t>(machine->key), false);
    Common_util_823DF0A0(message, 1000);
    Common_util_8269B890(object->party, message, Common_util_8268C608(machine));
}

// 0x8267EE90
std::string NetObj_FormatDebugString(MultiplayerObject* object, bool html)
{
    char text[512];
    const char* const side = NetObj_IsLocal(object) ? "Local" : "Remote";
    const std::string key = NetObjID_ToStringWithMachineName(&object->key, html, object->party);
    if (html)
        std::snprintf(text, sizeof(text), "<font color=blue>NETOBJ</font>{%s <font color=gray>%s</font>}", side,
                      key.c_str());
    else
        std::snprintf(text, sizeof(text), "NETOBJ{%s %s}", side, key.c_str());
    return text;
}

// 0x82680600
NetObjKey Group8267B940_82680600(PartyNetObjects* objects, uint16_t machine, uint16_t classId)
{
    std::deque<uint16_t>& ids = objects->freeIds.at(classId);
    uint16_t id = 0;
    if (!ids.empty())
    {
        id = ids.front();
        ids.pop_front();
    }
    return {machine, classId, id, 0xDE, 1};
}

// 0x82680818
void Group8267B940_82680818(PartyNetObjects* objects, MultiplayerObject* object)
{
    objects->objects.insert({object->key, object});
    objects->objectsByClass.at(object->key.classId).insert({object->key, object});
    if (NetObj_IsLocal(object))
    {
        Group8267B940_82680C60(objects, object);
        Group8267B940_82680BA0(objects, object);
    }
    objects->objectList.push_back(object);
}

// 0x82680C60
void Group8267B940_82680C60(PartyNetObjects* objects, MultiplayerObject* object)
{
    objects->localObjects.insert({object->key, object});
    objects->localObjectsByClass.at(object->key.classId).insert({object->key, object});
}

// 0x82680BA0
void Group8267B940_82680BA0(PartyNetObjects* objects, MultiplayerObject* object)
{
    // The Xbox asks vf2 for them, but the object is still being made here and has none on the PC yet.
    if (object->fields->descs->clearsPeerStates)
        objects->stateSenders.insert({object->key.classId, object});
}

// 0x82680910
void Common_util_helper_82680910(PartyNetObjects* objects, MultiplayerObject* object)
{
    // The maps' finds are erased unchecked, as on the Xbox.
    objects->objects.erase(objects->objects.find(object->key));
    MultiplayerObjectMap& byClass = objects->objectsByClass.at(object->key.classId);
    byClass.erase(byClass.find(object->key));
    const auto listed = std::find(objects->objectList.begin(), objects->objectList.end(), object);
    if (listed != objects->objectList.end())
        objects->objectList.erase(listed);
    if (NetObj_IsLocal(object))
    {
        Common_util_helper_82680E88(objects, object);
        Common_util_helper_82680F50(objects, object);
    }
    Common_util_helper_82680A90(objects, object);
    Common_util_helper_82680B28(objects, object);
}

// 0x82680E88
void Common_util_helper_82680E88(PartyNetObjects* objects, MultiplayerObject* object)
{
    objects->localObjects.erase(objects->localObjects.find(object->key));
    MultiplayerObjectMap& byClass = objects->localObjectsByClass.at(object->key.classId);
    byClass.erase(byClass.find(object->key));
}

// 0x82680F50
void Common_util_helper_82680F50(PartyNetObjects* objects, MultiplayerObject* object)
{
    auto [first, last] = objects->stateSenders.equal_range(object->key.classId);
    for (auto it = first; it != last; ++it)
    {
        if (it->second == object)
        {
            objects->stateSenders.erase(it);
            return;
        }
    }
}

// 0x82680A90
void Common_util_helper_82680A90(PartyNetObjects* objects, MultiplayerObject* object)
{
    const auto listed = std::find(objects->settlingObjects.begin(), objects->settlingObjects.end(), object);
    if (listed != objects->settlingObjects.end())
        objects->settlingObjects.erase(listed);
}

// 0x82680B28
void Common_util_helper_82680B28(PartyNetObjects* objects, MultiplayerObject* object)
{
    const auto found = objects->objectsToDestroy.find(object);
    if (found != objects->objectsToDestroy.end())
        objects->objectsToDestroy.erase(found);
}

// 0x821CF4F8. 0x8269F230 destroys it at exit.
NetPriorityTable* SlaveNetParty_util_821CF4F8()
{
    // 0x8269F0C0 makes it, with both containers empty.
    static NetPriorityTable instance;
    return &instance;
}

// 0x8269FF50. The Xbox also searches the lists for the object and drops what it finds.
void Common_util_helper_8269FF50(NetPriorityTable* table, MultiplayerObject* object)
{
    for (auto& [key, entry] : table->links)
    {
        const auto found = entry.priorities.find(object);
        if (found != entry.priorities.end())
            entry.priorities.erase(found);
    }
}

// 0x826A00B8
NetPriorityTable::Entry* SlaveNetParty_util_826A00B8(NetPriorityTable* table, NetMachine* link)
{
    NetPriorityTable::Entry& entry = table->links[link];
    entry.priorities.clear();
    entry.sources.clear();
    entry.sendThreshold = 0;
    entry.thresholdCount = 0;
    return &entry;
}

// 0x82D00A68, the static's atexit destructor
// 0x8235BB38. The Xbox rewrites unk10 from two vector registers nothing sets on each call; the port keeps it zero.
NetPriorityOrigin* Class8214221C_vf1()
{
    static NetPriorityOrigin origin;
    return &origin;
}

NetPrioritySource::NetPrioritySource(MultiplayerObject* object) : object(object)
{
    SlaveNetParty_shared(SlaveNetParty_util_821CF4F8(), this);
}

// 0x8269F058
NetPrioritySource::~NetPrioritySource()
{
    Group8269F4E8(SlaveNetParty_util_821CF4F8(), this);
}

// 0x8269F2A8. The Xbox first searches every list for the source and ignores what it finds.
void SlaveNetParty_shared(NetPriorityTable* table, NetPrioritySource* source)
{
    NetFieldBlock* const block = source->object->fields;
    if (block && block->owner && block->owner->vf4())
    {
        table->localSources.push_back(source);
        return;
    }
    NetMachine* const link = source->object->fields->owner->vf2();
    const auto owner = table->links.find(link);
    NetPriorityTable::Entry* const entry =
        owner != table->links.end() ? &owner->second : SlaveNetParty_util_826A00B8(table, link);
    entry->sources.push_back(source);
}

// 0x8269F4E8
void Group8269F4E8(NetPriorityTable* table, NetPrioritySource* source)
{
    const auto local = std::find(table->localSources.begin(), table->localSources.end(), source);
    if (local != table->localSources.end())
        table->localSources.erase(local);
    for (auto& [link, entry] : table->links)
    {
        const auto found = std::find(entry.sources.begin(), entry.sources.end(), source);
        if (found != entry.sources.end())
            entry.sources.erase(found);
    }
}

// 0x821CFCA0. The Xbox sorts the sums by their low 32 bits.
void SharedVf0_util_helper_821CFCA0(NetPriorityTable* table, MultiplayerSession* party)
{
    PartyNetObjects* const objects = party->netObjects;
    NetLinkStatsTable* const links = WorldHook4_util();
    for (const auto& [key, link] : party->activeLinks)
    {
        const auto stats = links->links.find(static_cast<uint32_t>(Common_util_8268C608(link)));
        if (stats == links->links.end() || !stats->second.sendsAllowed)
            continue;
        const auto found = table->links.find(link);
        NetPriorityTable::Entry& entry =
            found != table->links.end() ? found->second : *SlaveNetParty_util_826A00B8(table, link);

        const auto count = static_cast<uint32_t>(objects->stateSenders.size());
        std::vector<uint64_t> sums(count);
        uint32_t next = 0;
        for (const auto& [classId, object] : objects->stateSenders)
        {
            uint32_t best = 0;
            for (NetPrioritySource* const source : entry.sources)
            {
                NetPriorityOrigin* const origin = Class8214221C_vf1();
                object->vf10(origin);
                best = std::max(best, source->vf1(origin).priority);
            }
            uint64_t& sum = entry.priorities[object];
            sum += best;
            sums[next++] = sum;
        }
        std::sort(sums.begin(), sums.end(), [](uint64_t a, uint64_t b)
                  { return static_cast<uint32_t>(a) < static_cast<uint32_t>(b); });

        const auto limit =
            static_cast<uint32_t>(static_cast<int64_t>(stats->second.sendRate * kObjectsPerSendRate));
        if (count <= limit)
        {
            entry.thresholdCount = count;
            entry.sendThreshold = 0;
            continue;
        }
        const uint32_t first = count - limit;
        entry.sendThreshold = sums[first];
        entry.thresholdCount = 0;
        for (uint32_t i = 0; i < limit && sums[first + i] == entry.sendThreshold; ++i)
            ++entry.thresholdCount;
    }
}

// 0x8269F9C8
void NetObjNewOwner_util_helper(NetPriorityTable* table, MultiplayerObject* object, NetMachine* oldOwner)
{
    const bool remoteToRemote = oldOwner->vf5() && !NetObj_IsLocal(object);
    const bool localToRemote = oldOwner->vf4() && !NetObj_IsLocal(object);
    std::list<NetPrioritySource*>& local = table->localSources;
    const auto listed = FindSource(local, object);
    const bool inLocal = listed != local.end();
    bool unplaced = inLocal && localToRemote;
    for (auto it = table->links.begin(); it != table->links.end(); ++it)
    {
        NetPriorityTable::Entry& entry = it->second;
        const auto found = FindSource(entry.sources, object);
        const auto mapped = entry.priorities.find(object);
        if (remoteToRemote)
        {
            if (found == entry.sources.end())
                continue;
            NetMachine* const link = object->fields->owner->vf3();
            auto owner = table->links.find(link);
            NetPriorityTable::Entry* const target =
                owner != table->links.end() ? &owner->second : SlaveNetParty_util_826A00B8(table, link);
            target->sources.splice(target->sources.end(), entry.sources, found);
            break;
        }
        if (!localToRemote)
        {
            if (found != entry.sources.end())
                local.splice(local.end(), entry.sources, found);
            continue;
        }
        if (inLocal && object->fields->owner->vf3() == it->first)
        {
            entry.sources.splice(entry.sources.end(), local, listed);
            unplaced = false;
        }
        if (mapped != entry.priorities.end())
            entry.priorities.erase(mapped);
    }
    if (unplaced)
    {
        NetPriorityTable::Entry* const entry = SlaveNetParty_util_826A00B8(table, object->fields->owner->vf3());
        entry->sources.splice(entry->sources.end(), local, listed);
    }
}
