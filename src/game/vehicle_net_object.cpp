#include "game/vehicle_net_object.h"

#include <algorithm>
#include <cstring>
#include <tuple>

#include "core/array.h"
#include "core/caff.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/actuator.h"
#include "game/effect_manager.h"
#include "game/live_challenges.h"
#include "game/named_assets.h"
#include "game/net_block_list.h"
#include "game/net_vehicle_fields.h"
#include "game/network_enum.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_net_object.h"
#include "game/vehicle_spawn.h"
#include "game/water_query.h"
#include "game/worlds.h"

namespace
{
constexpr uint16_t kVehicleObjectClass = 9;
constexpr int32_t kConnected = 5; // the party's state

constexpr uint32_t kPaintSize = 0x28; // a "paint_colours" entry
constexpr uint32_t kPaintColour = 0x24;

Entity* VehicleOf(const MultiplayerObject* net)
{
    return reinterpret_cast<Entity*>(net->linkedObject);
}

bool Online()
{
    const UIManager* const manager = UIManager_Get();
    return g_isOnline && manager->isInLobby;
}

uint32_t PaintColour(uint32_t index)
{
    uint32_t colour;
    std::memcpy(&colour, static_cast<const uint8_t*>(g_paintColours) + kPaintSize * index + kPaintColour,
                sizeof(colour));
    return colour;
}

// The "paint_colours" entry of the colour, the first for one that isn't there.
uint32_t FindPaint(uint32_t colour)
{
    const uint32_t count = Asset_GetSize(g_paintColours) / kPaintSize;
    for (uint32_t i = 0; i < count; ++i)
    {
        if (PaintColour(i) == colour)
            return i;
    }
    return 0;
}
} // namespace

// 0x825F3E40
FoundBlockNetObj::FoundBlockNetObj(const FoundBlockNetObj& other) : key(other.key), link(other.link) {}

// 0x825EFFD0
VehicleNetObj::VehicleNetObj(MultiplayerSession* party) : AvatarNetObj(party, kVehicleObjectClass)
{
    hasBlocks = 0;
    VehicleNetObj_ResetState(this);
}

// 0x825F0130
VehicleNetObj::VehicleNetObj(const RemoteObjectParams* params) : AvatarNetObj(params)
{
    hasBlocks = 0;
    VehicleNetObj_ResetState(this);
}

// 0x825F0238
VehicleNetObj::~VehicleNetObj()
{
    if (NetObj_IsLocal(this) || party->state != kConnected || !Online())
        return;
    const Entity* const vehicle = VehicleOf(this);
    if (!vehicle || !vehicle->world)
        return;
    const Vec4 position = vehicle->position;
    AssetId id;
    NamedAssets_Find("mpVehicleSpawn", &id);
    World_SpawnEffect(vehicle->world, &id, &position, 0.0f, nullptr, nullptr, nullptr, nullptr);
}

// 0x825F00D8
// 0x825F3F00, from the 0x68 sub-object
void VehicleNetObj::vf0(int32_t flags)
{
    this->~VehicleNetObj();
    if (flags & 1)
        Mem_Free(this);
}

// 0x825F3018
bool VehicleNetObj::vf3()
{
    const bool ready = ObjNetObj::vf3();
    if (pendingBlocks.empty())
        return ready;
    VehicleNetObj_shared(this);
    return ready && pendingBlocks.empty();
}

// 0x825F15E0
bool VehicleNetObj::vf5()
{
    if (Online())
        return false;
    const CurrentLiveChallenge* const game = Multiplayer_Get();
    return (!game || game->allowsVehicleOwnerChange) && !escapedBackground;
}

// 0x825F1318
bool VehicleNetObj::vf7()
{
    return !creditsKiller && AvatarNetObj::vf7();
}

// 0x825F1330
MultiplayerObject_vf8 VehicleNetObj::vf8()
{
    const MultiplayerObject_vf8 allowed = AvatarNetObj::vf8();
    if (!allowed.isAllowed)
        return allowed;
    if (Online())
        return {0, 10};
    const CurrentLiveChallenge* const game = Multiplayer_Get();
    if (game && !game->allowsVehicleOwnerChange)
        return {0, 19};
    if (creditsKiller)
        return {0, 18};
    if (!pendingBlocks.empty())
        return {0, 11};
    if (static_cast<uint8_t>(VehicleFields(this)->damagedEffect.vf14()))
        return {0, 12};
    for (const FoundBlockNetObj& entry : foundBlocks)
    {
        MultiplayerObject* const block = entry.link.Owner();
        if (!block)
            return {0, 26};
        if (!block->vf8().isAllowed)
            return {0, 13};
        if (!Common_util_8267BBF0(block))
            return {0, 14};
    }
    if (const Entity* const vehicle = VehicleOf(this))
    {
        if (vehicle->vehicleFlags & 0x800)
            return {0, 15};
        if (vehicle->attachedAvatarCount)
            return {0, 16};
    }
    return {1, 0};
}

// 0x825F10C0. For a block's object that's gone the Xbox reads from address 0x78; the port passes it by.
void VehicleNetObj::vf9(NetMachine* oldOwner)
{
    AvatarNetObj::vf9(oldOwner);
    Entity* const vehicle = VehicleOf(this);
    if (!vehicle)
        return;
    if (NetObj_IsLocal(this))
    {
        if (vehicle->editorCount <= 0 && !vehicle->isPickedUp)
        {
            if (auto* const actuator = static_cast<Actuator*>(vehicle->actuator))
            {
                actuator->isActive = 0;
                actuator->name = "Actuator (disabled)";
                actuator->cancelsGravityWhenOff = 0;
            }
        }
        NetField_SetBool(&VehicleFields(this)->isRewinding, false);
    }
    else if (oldOwner->vf4())
    {
        if (vehicle->wreckTimeLeft > 0.0f)
        {
            vehicle->wreckTimeLeft = 0.0f;
            --vehicle->disabledCount;
        }
        NetMachine* const machine = fields->owner;
        for (const FoundBlockNetObj& entry : foundBlocks)
        {
            const MultiplayerObject* const owner = entry.link.Owner();
            const Object* const block = owner ? owner->linkedObject : nullptr;
            if (block && block->netObject)
                Common_util_8267F340(block->netObject, machine, false);
        }
    }
    if (const auto* const action = static_cast<const HavokActionRigidBodyPhysics*>(vehicle->probeAction))
    {
        const bool local = NetObj_IsLocal(this);
        if (action->probe)
            action->probe->isEnabled = local ? 1 : 0;
    }
    const int32_t local = NetObj_IsLocal(this) ? 1 : 0;
    for (const Entity_1498* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        if (!entry->block->netObject)
            entry->block->isLocal = local;
    }
}

// 0x825F1BE8
MultiplayerObject_vf11 VehicleNetObj::vf11()
{
    constexpr int32_t kPartKind = 2;
    const Entity* const vehicle = VehicleOf(this);
    if (vehicle && Common_util_8223EBF0(vehicle, kPartKind) > 0)
        return {0.0f};
    return AvatarNetObj::vf11();
}

// 0x826B9BD0
bool VehicleNetObj::vf12()
{
    return true;
}

// 0x826BCC98
uint16_t VehicleNetObj::vf14()
{
    return kVehicleObjectClass;
}

// 0x825F1030. The Xbox doesn't check that it has its vehicle.
bool VehicleNetObj::vf16()
{
    const Entity* const vehicle = VehicleOf(this);
    return vehicle && vehicle->world && (Online() || vehicleFlags[1]);
}

// 0x825F0368. A bare vehicle, which a second one made of the blocks is then merged into.
// The Xbox doesn't check that either was made.
bool VehicleNetObj::vf17()
{
    constexpr int32_t kUnloading = 2;
    constexpr uint32_t kMostBlocks = 255;
    if (!g_canMakeNetEntities)
        return false;

    VehicleNetFields* const fields = VehicleFields(this);
    const auto slotValue = static_cast<uint8_t>(fields->sceneId.vf14());
    GameWorld* world = nullptr;
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (slot.sceneId == slotValue)
        {
            world = slot.world;
            break;
        }
    }
    if (!world || world->state == kUnloading)
        return false;

    Vec4 position{};
    Vec4 rotation{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation
    NetField_ReadPosition(&fields->position, &position.x);
    NetField_ReadRotation(&fields->rotation, &rotation);
    NetVehicleSpawner bare(world, &position, &rotation);
    bare.netObject = this;
    bare.blueprintId = 0;
    bare.staysAfterGame = static_cast<uint8_t>(fields->isGlobal.vf14());
    bare.gameRef = fields->gameRef.vf14();
    Entity* const vehicle = UsesStr_vehicle_params_8254D498(&bare);
    if (!vehicle)
        return false;
    vehicle->isHeldPlaceNew = 1;
    vehicle->heldPosition = position;
    vehicle->heldRotation = rotation;

    const int32_t player = fields->creatorPlayerId.vf14();
    if (player != -1)
        vehicle->onlineOwner = Session_FindPlayerByValue(player);

    const auto* const list = reinterpret_cast<const VehicleBlockList*>(
        Caff_Pointer(static_cast<uint32_t>(fields->blockList.vf14())));
    Array* blocks = Array_Create(sizeof(VehicleBlock*), kMostBlocks);
    const uint32_t count = list ? static_cast<uint32_t>(list->blocks.size()) : 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        const VehicleBlockListEntry entry = list->blocks[i];
        const AssetId id = g_networkEnumAssets.at(entry.networkEnumIndex);
        const uint32_t colour = PaintColour(entry.colour);
        VehicleBlock* const block = VehicleBlock_CreateFromAsset(&id, &colour, world, 0, 1);
        block->turn = entry.orientation;
        block->cell = (entry.x << 10 | (entry.y & 0x3FF)) << 11 | (entry.z & 0x7FF);
        VehicleNetObj_PushBlock(this, static_cast<Entity_C40*>(block));
        block->setting = entry.netEnum;
        *static_cast<VehicleBlock**>(Array_Push(&blocks)) = block;
        if (g_networkEnumHasNetObj[entry.networkEnumIndex])
            VehicleNetObj_shared_825F3088(this, &entry.netObjKey, i);
    }
    hasBlocks = 1;

    const Vec4 origin{};
    SplitVehicleSpawner holder(world, &origin, nullptr);
    holder.blocks = blocks;
    holder.unk58 = 1;
    Entity* const other = VehicleNetObj_util_8254CCE8(&holder);
    Mem_Free(blocks);
    const uint32_t offset = 0;
    if (other)
        FnTable821007C8_util_825ECD28(vehicle, other, &offset, 0, nullptr, 0, 0);
    return true;
}

// 0x825F0800
intptr_t VehicleNetObj::vf18()
{
    if (Entity* const vehicle = VehicleOf(this))
        vehicle->waitsForBlocks = 1;
    return 0;
}

// 0x825F1670. The blocks go by y, then z, then x, all unsigned, and blocks gets them in that order.
void VehicleNetObj::vf22()
{
    constexpr uint8_t kRepainted = 0x80;
    struct Sent
    {
        VehicleBlockListEntry entry;
        VehicleBlock* block; // the Xbox keeps it in the entry's unk18 meanwhile
    };
    const Entity* const vehicle = VehicleOf(this);
    auto* const list = new VehicleBlockList;
    std::vector<Sent> sent;
    uint32_t index = 0;
    for (const Entity_1498* it = vehicle->blocks; it < vehicle->blocksEnd; ++it, ++index)
    {
        VehicleBlock* const block = it->block;
        const auto packed = static_cast<int32_t>(block->cell);
        Sent next{{}, block};
        VehicleBlockListEntry& entry = next.entry;
        entry.networkEnumIndex = NetworkEnum_FindIndex(&block->assetId);
        entry.colour = FindPaint(block->drawFlags & kRepainted ? block->colour : block->assetColour);
        entry.orientation = block->ignoresTurn ? 0 : block->turn;
        entry.x = static_cast<uint32_t>(packed >> 21);
        entry.y = static_cast<uint32_t>(static_cast<int32_t>(block->cell << 11) >> 22);
        entry.z = static_cast<uint32_t>(static_cast<int32_t>(block->cell << 21) >> 21);
        entry.isSpecial = g_networkEnumSpecialBlocks[entry.networkEnumIndex] ? 1 : 0;
        entry.netEnum = block->setting;
        entry.hasNetObj = g_networkEnumHasNetObj[entry.networkEnumIndex] ? 1 : 0;
        if (entry.hasNetObj)
        {
            entry.netObjKey = block->netObject->key;
            VehicleNetObj_shared_825F3088(this, &entry.netObjKey, index);
        }
        sent.push_back(next);
    }
    VehicleNetObj_shared(this);

    // 0x825F4370
    std::sort(sent.begin(), sent.end(), [](const Sent& a, const Sent& b) {
        return std::tie(a.entry.y, a.entry.z, a.entry.x) <
               std::tie(b.entry.y, b.entry.z, b.entry.x);
    });
    for (const Sent& each : sent)
    {
        list->blocks.push_back(each.entry);
        VehicleNetObj_PushBlock(this, static_cast<Entity_C40*>(each.block));
    }
    hasBlocks = 1;
    NetField_SetRefPtr(&VehicleFields(this)->blockList, list);
}

// 0x826B9BC8
bool VehicleNetObj::vf27()
{
    return false;
}

// 0x825F26C8
bool VehicleNetObj_vf21(const VehicleNetObj* net)
{
    return net->pendingBlocks.empty();
}

// 0x825F1AB0
void VehicleNetObj_ResetState(VehicleNetObj* net)
{
    net->freeze.vehicleFreeze.isSet = 0;
    net->freeze.vehicleFreeze.duration = 0.0f;
    net->freeze.vehicleFreeze.refreezeDelay = 0.0f;
    net->escapedBackground = 0;
    net->vehicleFlags[0] = 0;
    net->vehicleFlags[1] = 0;
    net->creditsKiller = 0;
    net->lastDamageTime = 0;
    net->lastAttacker = nullptr;
    net->keptInRegion = 0;
    net->region = nullptr;
    net->outsideDamage = 0;
    net->damageInterval = 0;
    net->outsideTime = 0;
    net->wasInRegion = 1;
    net->isOutOrWrecked = 0;
    net->wrecksDestroyed = 0;
    net->mustWreck = 0;
    net->wasWrecked = 0;
    net->countsLives = 1;
    net->startLives = 1;
    net->livesLeft = 1;
    net->hasLivesBadge = 0;
    VehicleNetFields* const fields = VehicleFields(net);
    fields->isRewinding.watcher = net;
    if (const auto value = static_cast<uint8_t>(fields->isRewinding.vf14()))
    {
        if (Entity* const vehicle = VehicleOf(net))
            vehicle->isRewinding = value;
    }
    fields->invulnerableSignal.watcher = net;
}

// 0x825F2B08. The Xbox writes through null for an index past blocks; the port leaves that object without a block.
void VehicleNetObj_shared(VehicleNetObj* net)
{
    auto it = net->pendingBlocks.begin();
    while (it != net->pendingBlocks.end())
    {
        MultiplayerObject* const found = Class821638AC_FindNetObj(net->party->netObjects, &it->key);
        if (!found)
        {
            ++it;
            continue;
        }
        auto* const object = static_cast<VehicleBlockNetObject*>(found);
        const uint32_t index = it->blockIndex;
        net->foundBlocks.emplace_back(it->key, &object->links);
        object->vehicleKey = net->key;
        VehicleNetObj_util_824DB620(&object->vehicleLink, &net->links);
        if (!NetObj_IsLocal(object))
        {
            Object* const block = index < net->blocks.size() ? net->blocks[index] : nullptr;
            NetObj_SetLinkedObject(object, block);
            if (block)
            {
                block->netObject = object;
                block->isNetworked = 1;
                object->ObjNetObj::vf19();
                object->vf19();
            }
        }
        it = net->pendingBlocks.erase(it);
    }
}

// 0x825F3088
void VehicleNetObj_shared_825F3088(VehicleNetObj* net, const NetObjKey* key, uint32_t index)
{
    net->pendingBlocks.push_back({*key, index});
}

// 0x825F3168
void VehicleNetObj_PushBlock(VehicleNetObj* net, Entity_C40* block)
{
    net->blocks.push_back(block);
}
