#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

#include "core/array.h"
#include "core/asset_id.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/jobs.h"
#include "core/memory.h"
#include "core/vector_constants.h"
#include "game/avatar.h"
#include "game/avatar_navigation.h"
#include "game/avatar_physics.h"
#include "game/challenges.h"
#include "game/collision_info.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/ingame_view.h"
#include "game/model_instance.h"
#include "game/mp_objectives.h"
#include "game/multiplayer.h"
#include "game/net_object_factories.h"
#include "game/objects.h"
#include "game/profiles.h"
#include "game/replay_recorder.h"
#include "game/rope_ends.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/vehicle_audio.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_block_sounds.h"
#include "game/vehicle_boat.h"
#include "game/vehicle_core.h"
#include "game/vehicle_editor.h"
#include "game/vehicle_editor_modes.h"
#include "game/vehicle_engine.h"
#include "game/vehicle_flight.h"
#include "game/vehicle_join.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_physics.h"
#include "game/vehicle_spawn.h"
#include "game/vehicle_status.h"
#include "game/worlds.h"
#include "libraries/havok.h"

using namespace vehicle_core;

namespace
{
constexpr int32_t kVehicleType = 267;
constexpr int32_t kArrayMemoryClass = 23;
constexpr uint32_t kSoundGroups = 128;
constexpr uint32_t kQueuedSounds = 32;
constexpr uint32_t kSoundTails = 8;
constexpr uint32_t kReasonEscapedBackground = 46;

// vehicleState's bits 17 to 20.
constexpr uint32_t kStateHoldMask = 0xFFE1FFFF;
constexpr uint32_t kStateHoldFlip = 0xE0000;
constexpr uint32_t kStateHoldFlipStop = 0x160000;

const Vec4 kIdentity{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation

struct ConstraintNotificationMessage : WorldMessage // objMsgId_Banjo_Avatar_ConstraintNotification, 48 bytes on the Xbox
{
    Entity* heldEntity; // 0x04, the entity held
    void* otherEntity;  // 0x08, the constraint's holder
    int32_t isAttached; // 0x0C, clear when it lets go
    Vec4 holdPoint;     // 0x10, the point it's held at
    VehicleBlock* heldBlock; // 0x20, the answer: the block it's held to
    int32_t isHandled;       // 0x24, set by a vehicle
    uint8_t unk28[8];
};
struct MovedMessage : WorldMessage // objMsgId_Scene_MoveToPositionHavok
{
    Entity* entity;
};

const AudioEmitterHandle kNoSound{nullptr, 0xFFFFFFFFu, -1};

void EmptyArray(InlineArray* array)
{
    array->count = 0;
    array->end = array->data;
}

void SendToBlocks(const Entity* vehicle, void* message)
{
    Entity_1498* const end = vehicle->blocksEnd;
    for (Entity_1498* entry = vehicle->blocks; entry < end; ++entry)
        Send(entry->block, message);
}

// Takes the first match out of an array of entities, keeping the rest's order or not.
bool RemoveEntity(InlineArray* array, const void* entity, bool ordered)
{
    for (Entity** it = InlineArray_Begin<Entity*>(*array); it < InlineArray_End<Entity*>(*array); ++it)
    {
        if (*it != entity)
            continue;
        if (ordered)
            InlineArray_Remove(array, it);
        else
            InlineArray_Remove_822ED9F0(array, it);
        return true;
    }
    return false;
}

Entity_C40* DriverSeat(const Entity* vehicle)
{
    for (const Entity_1220* part = vehicle->parts; part < vehicle->partsEnd; ++part)
    {
        if (part->kind == 2)
            return part->block;
    }
    return nullptr;
}

void ReleaseSplitModels(Entity* vehicle)
{
    Entity_14B0* const end = InlineArray_End<Entity_14B0>(vehicle->missingBlocks);
    for (Entity_14B0* it = InlineArray_Begin<Entity_14B0>(vehicle->missingBlocks); it < end; ++it)
    {
        if (it->model)
        {
            DelayedRelease_Schedule(it->model);
            it->model = nullptr;
        }
    }
    EmptyArray(&vehicle->missingBlocks);
}

void ForgetWheel(VehicleWheelCollideWheel* wheel)
{
    wheel->entity = nullptr;
    wheel->surface = 0;
    wheel->surfaceFlags = 0;
    wheel->shapeKey = 0xFFFFFFFF;
}

// Calls the visitor with each wheel of the vehicle's cars that touches a body.
template <typename Visitor>
void ForEachTouchingWheel(Entity* vehicle, Visitor visitor)
{
    const Entity_AC0Vehicle& cars = vehicle->vehicleParts;
    for (uint32_t i = 0; i < cars.carCount; ++i)
    {
        VehicleCar820037CC* const car = cars.cars[i];
        if (!car)
            continue;
        const HavokArray& wheels = car->wheelCollide->wheels;
        for (int32_t wheel = 0; wheel < wheels.size; ++wheel)
        {
            VehicleWheelCollideWheel* const entry = static_cast<VehicleWheelCollideWheel*>(wheels.data) + wheel;
            if (entry->entity)
                visitor(entry);
        }
    }
}

// What a vehicle does with a flip, a constraint and a sticky ball, whose cases are long.
void OnConstraint(Entity* vehicle, ConstraintNotificationMessage* message)
{
    if (message->isAttached)
        message->heldBlock = Vehicle_shared_8260FEC8(vehicle, &message->holdPoint);
    auto* const other = static_cast<Entity*>(message->otherEntity);
    if (other)
    {
        VehicleMessageGruntbot told{};
        told.gruntbot = other;
        told.vehicle = vehicle;
        if (message->isAttached)
        {
            *static_cast<Entity**>(InlineArray_Push(&vehicle->gruntbots)) = other;
            ++vehicle->gruntbotCount;
            Entity** const end = InlineArray_End<Entity*>(vehicle->gruntbots);
            for (Entity** it = InlineArray_Begin<Entity*>(vehicle->gruntbots); it < end; ++it)
            {
                if (*it == other)
                    continue;
                WorldMessage_Init(&told, kVehicleMsgGruntbotAdded);
                told.gruntbot = other;
                told.vehicle = vehicle;
                Send(*it, &told);
            }
        }
        else if (RemoveEntity(&vehicle->gruntbots, other, false))
        {
            --vehicle->gruntbotCount;
            Entity** const end = InlineArray_End<Entity*>(vehicle->gruntbots);
            for (Entity** it = InlineArray_Begin<Entity*>(vehicle->gruntbots); it < end; ++it)
            {
                WorldMessage_Init(&told, kVehicleMsgGruntbotRemoved);
                told.gruntbot = other;
                told.vehicle = vehicle;
                Send(*it, &told);
            }
        }
    }
    message->isHandled = 1;
}

void OnStickyBallCheck(const Entity* vehicle, WorldMessageStickyBallCheckAttach* message)
{
    message->mayStick = vehicle->editorCount <= 0 && !vehicle->isPickedUp && !vehicle->isGhost;
    if (!message->mayStick)
        return;
    if (g_isOnline)
    {
        const Entity_C40* const seat = DriverSeat(vehicle);
        if (seat && seat->firstRider && seat->firstRider->player)
            message->mayStick = 0;
    }
    else if (vehicle->isAttached &&
             (Holds(vehicle->attachedList, message->owner) || Holds(vehicle->ropes, message->owner)))
    {
        message->mayStick = 0;
    }
}

void OnRemoved(Entity* vehicle, WorldMessageAvatarInserted* message)
{
    if (RemoveEntity(&vehicle->gruntbots, message->object, false))
        --vehicle->gruntbotCount;
    Vehicle_GetClass_callback_helper_825FA950(vehicle, message);
    Vehicle_GetClass_callback_helper_825F7790(vehicle, message->object);
    if (vehicle->isAttached)
    {
        if (RemoveEntity(&vehicle->attachedList, message->object, true))
            vehicle->isAttachedStale = 1;
        if (RemoveEntity(&vehicle->ropes, message->object, true))
            vehicle->isAttachedStale = 1;
    }
    if (static_cast<const Object*>(message->object)->type == kVehicleType)
        SendToBlocks(vehicle, message);
    else
        Vehicle_BroadcastMessageToBlocks(vehicle, message, 0x20000);
    if (message->object != vehicle)
        return;
    WorldMessage removed{};
    WorldMessage_Init(&removed, kVehicleMsgVehicleRemoved);
    Vehicle_BroadcastMessageToBlocks(vehicle, &removed, 0x40000);
    Vehicle_GetClass_callback_helper_825EF480(vehicle, message->world);
}

void OnSerialise(Entity* vehicle, WorldPendingTask* task)
{
    AssetId best;
    Unlockables_GetBestGolfCart(&best);
    if (vehicle->cutscene || !Movie_SameAsset(&best, &vehicle->spawnBlueprintId))
        return;
    const Vec4 rotation = vehicle->rotation;
    Vec4 up;
    Common_util_82257258(vehicle, &up);
    const Vec4 position = BlockMath::MulAdd(up, -Vehicle_util_8254B478(vehicle, nullptr), vehicle->position);
    Common_util_8239EEB0(task, &position, &rotation, 3, 0, 0, 0);
}

void OnBodyRemoved(Entity* vehicle, WorldMessageRigidBody* message)
{
    Vehicle_BroadcastMessageToBlocks(vehicle, message, 0x200);
    if (!message->body)
        return;
    Vehicle_GetClass_callback_helper_825F76C8(vehicle, message->body);
    VehicleSpringArray821159F4* const springs = vehicle->vehicleParts.springs;
    if (!springs)
        return;
    for (int32_t i = 0; i < springs->springs.size; ++i)
    {
        VehicleSpring& spring = static_cast<VehicleSpring*>(springs->springs.data)[i];
        if (spring.pushedEntity == message->body)
        {
            spring.hitEntity = nullptr;
            spring.hitShapeKey = 0xFFFFFFFF;
            spring.pushedEntity = nullptr;
        }
    }
}
} // namespace

// 0x825D9710
const ObjectClass* Vehicle_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = Vehicle_GetClass_callback_825D96F8;
        table.init = UsesStr_weldarsbreath_825DBA20;
        table.destroy = Vehicle_ReleaseResources;
        table.handleMessage = Vehicle_GetClass_callback;
        table.createNetObject = Vehicle_GetClass_callback_825D97B8;
        table.step = Vehicle_GetClass_callback_82220038;
        table.stepAfterPhysics = Vehicle_GetClass_callback_821ECA98;
        table.addToDrawList = Vehicle_GetClass_callback_8221D918;
        return table;
    }();
    return &objectClass;
}

// 0x825D96F8
void Vehicle_GetClass_callback_825D96F8(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(VehicleParams);
}

// 0x825DBA20
int32_t UsesStr_weldarsbreath_825DBA20(Object* object, const ObjCreateParams* createParams)
{
    auto* const vehicle = reinterpret_cast<Entity*>(object);
    const auto* const params = static_cast<const VehicleParams*>(createParams);
    auto* const world = reinterpret_cast<GameWorld*>(Caff_Pointer(params->worldAddress));

    std::fill(std::begin(vehicle->usedBlockIds), std::end(vehicle->usedBlockIds), uint8_t{0});
    vehicle->waitsForBlocks = 0;
    vehicle->ownerPlayer = nullptr;
    vehicle->spawnBlueprintId = params->blueprint;
    vehicle->displayName[0] = u'\0';
    vehicle->pendingBlocks = Array_Create(sizeof(VehicleBlock*), 5);
    InlineArray_Init(&vehicle->blockList, sizeof(Entity_1498), 0, 0);

    VehicleBlockGrid& grid = vehicle->blockGrid;
    grid.mass = 0.0f;
    grid.layerSize = 1;
    grid.centre = Vec4{};
    grid.size = PackedGridPos_Make(1, 1, 1);
    grid.weightedSum = Vec4{};
    grid.cells = static_cast<VehicleBlock**>(Mem_AllocZeroed(sizeof(VehicleBlock*)));
    grid.vehicle = vehicle;
    grid.centreIsStale = 0;
    grid.sizeX = 0;
    grid.sizeY = 0;
    grid.sizeZ = 0;
    grid.cellCount = 0;
    grid.filledCellCount = 0;
    grid.blockCount = 0;
    grid.sizesAreStale = 0;

    InlineArray_Init(&vehicle->blockGroups, sizeof(Array*), 3, 0);
    vehicle->chargedShields = Array_Create(sizeof(VehicleBlock*), 2);
    vehicle->averageBlockHealth = 0.0f;
    vehicle->maxHealth = 0.0f;
    vehicle->groupsAreStale = 1;
    vehicle->health = 0.0f;
    vehicle->damageStage = 0;
    vehicle->healthShare = 1.0f;
    std::fill(std::begin(vehicle->wreckEffects), std::end(vehicle->wreckEffects), nullptr);
    vehicle->flashTime = 0.0f;
    vehicle->repairEffect = nullptr;
    vehicle->unkD40 = Vec4{};
    vehicle->noSplitCount = 0;
    vehicle->neverRecovers = 0;
    vehicle->damageEffect = nullptr;
    if (world)
        vehicle->weldarsBreathRow = Common_util_82384E78(&world->collisionEffects, "weldarsbreath");
    vehicle->hitByWeldarsBreath = 0;
    vehicle->everHitByWeldarsBreath = 0;
    vehicle->massParts.elements = nullptr;
    vehicle->massParts.elementCount = 0;
    vehicle->massParts.capacityAndFlags = kHavokArrayDontDeallocate;

    Entity_AC0Vehicle& cars = vehicle->vehicleParts;
    cars.gripScale = 1.0f;
    cars.unk110 = 0.0f;
    cars.suspensionShare = 1.0f;
    std::fill(std::begin(cars.cars), std::end(cars.cars), nullptr);
    cars.carCount = 0;
    std::fill(std::begin(cars.touchCounts), std::end(cars.touchCounts), -1);
    cars.springs = nullptr;
    vehicle->vehicleState = 0x60000;
    UsesStr_fxBlobsVehicleSplash(vehicle);

    vehicle->liftHeight = 0.0f;
    vehicle->previewSteer = 0.0f;
    vehicle->previewSteerWay = 1.0f;
    vehicle->previewSpin = 0.0f;
    vehicle->previewPropellerAngle = 0.0f;
    vehicle->editorCount = 0;
    vehicle->heldRotation = vehicle->rotation;
    vehicle->heldOffset = Vec4{};
    vehicle->isPickedUp = 0;
    vehicle->unk11C4 = 0;
    vehicle->heldPosition = vehicle->position;
    vehicle->isHeldPlaceNew = 0;
    vehicle->heldRotationOverride = kIdentity;

    vehicle->isSpinTracked = 0;
    vehicle->spinWay = 1.0f;
    vehicle->spinIndex = 0;
    vehicle->lastSpinCos = 1.0f;
    vehicle->keepsSpinTime = 0;
    vehicle->spinTimeLeft = 2.0f;
    vehicle->spinAxis = BlockMath::kAxisX;

    vehicle->isChameleonOn = 0;
    vehicle->chameleonTime = 0.0f;
    vehicle->isChameleonEnding = 0;
    vehicle->chameleonShown = 1.0f;
    vehicle->unkF70 = 0;
    vehicle->chameleonSpeedShare = 0.1f;
    vehicle->keepsChameleonCharge = 0;
    vehicle->mendShare = 0.0f;
    vehicle->unkF7C = 0;
    vehicle->mendTimeLeft = -1.0f;
    vehicle->looksForMend = 1;
    vehicle->mendTime = 0.0f;
    vehicle->mendedBlock = nullptr;
    vehicle->mendEffect = nullptr;
    vehicle->isRefuelling = 0;
    vehicle->hasRefuelSettings = 0;
    vehicle->refuelCue = nullptr;
    vehicle->refuelEmitter = kNoSound;
    vehicle->isReloading = 0;
    vehicle->hasReloadSettings = 0;
    vehicle->reloadCue = nullptr;
    vehicle->reloadEmitter = kNoSound;
    vehicle->liftShare = 1.0f;
    vehicle->isLiftShareStale = 1;
    InlineArray_Init(&vehicle->gruntbots, sizeof(Entity*), 0, 0);

    vehicle->collisionGroup = static_cast<uint32_t>(HavokGroupFilter_NewSystemGroup(world->physics.groupFilter));
    vehicle->empTimeLeft = 0.0f;
    vehicle->rustDamageDelay = -1.0f;
    vehicle->rustInterval = 0.0f;
    vehicle->rustRow = -1;
    vehicle->rustEmitter = kNoSound;
    InlineArray_Init(&vehicle->rustBalls, sizeof(Entity*), 8, 0);
    vehicle->statusEmitter = kNoSound;
    vehicle->statusCue = nullptr;
    std::memset(&vehicle->accessoryCount, 0,
                static_cast<size_t>(reinterpret_cast<uint8_t*>(&vehicle->spinAxis) - &vehicle->accessoryCount));
    vehicle->fuelCapacity = 0.0f;
    vehicle->ammoCapacity = 0.0f;
    vehicle->thirdCapacity = 0.0f;
    std::fill(std::begin(vehicle->resourcesLeft), std::end(vehicle->resourcesLeft), 0.0f);
    std::fill(std::begin(vehicle->unkEB8), std::end(vehicle->unkEB8), 0.0f);
    std::fill(std::begin(vehicle->hasUnlimitedResource), std::end(vehicle->hasUnlimitedResource), 0);
    std::fill(std::begin(vehicle->resourceCameBack), std::end(vehicle->resourceCameBack), 0);
    vehicle->isGridBoxStale = 1;
    vehicle->breakOffTrail = nullptr;
    vehicle->shieldEffect = nullptr;
    vehicle->shieldEffectInstance = nullptr;
    std::memset(&vehicle->isRewinding, 0,
                static_cast<size_t>(reinterpret_cast<uint8_t*>(&vehicle->rumbleTime) -
                                    reinterpret_cast<uint8_t*>(&vehicle->isRewinding)));

    InlineArray_Init(&vehicle->partList, sizeof(Entity_1220), 8, 0);
    InlineArray_Init(&vehicle->riders, sizeof(Entity_1234), 8, 0);
    if (params->driver)
        banjoactorNetObjVDTStateDriveVehicle_util_825F6540(
            vehicle, reinterpret_cast<Entity*>(Caff_Pointer(static_cast<uint32_t>(params->driver))), 2, nullptr, 1);
    if (params->secondRider)
        banjoactorNetObjVDTStateDriveVehicle_util_825F6540(
            vehicle, reinterpret_cast<Entity*>(Caff_Pointer(static_cast<uint32_t>(params->secondRider))), 4, nullptr, 1);
    if (params->passenger)
        banjoactorNetObjVDTStateDriveVehicle_util_825F6540(
            vehicle, reinterpret_cast<Entity*>(Caff_Pointer(static_cast<uint32_t>(params->passenger))), 8, nullptr, 1);
    UsesStr_weldarsbreath_helper_825F9560(vehicle, params);

    vehicle->takenButtons = 0;
    std::fill(std::begin(vehicle->buttonEntries), std::end(vehicle->buttonEntries), 0u);
    std::fill(std::begin(vehicle->buttonAssets), std::end(vehicle->buttonAssets), AssetId{0});
    vehicle->blockReadiness = new std::unordered_map<uint32_t, int32_t>;
    vehicle->unk1484 = 0;
    vehicle->showsIndicator[0] = 0;
    vehicle->showsIndicator[1] = 0;
    vehicle->countScalePower = 0;
    vehicle->usesCountScale = 0;
    vehicle->missingBlocksFrames = -1;
    InlineArray_Init(&vehicle->missingBlocks, sizeof(Entity_14B0), 4, 0);
    vehicle->unk155C = -1.0f;
    vehicle->specospyAction = nullptr;
    vehicle->wantsSpecospyAction = 0;
    vehicle->wantsBuoyancyListener = 0;
    vehicle->hasSpecospyParams = 0;
    vehicle->buoyancyMode = 0;
    vehicle->buoyancyListener = nullptr;
    vehicle->isBodyKeyframed = 0;
    vehicle->wasBodyKeyframed = 0;
    vehicle->keyframedTimeLeft = 0.0f;
    vehicle->unk157C = 0;
    InlineArray_Init(&vehicle->attachedList, sizeof(Entity*), 0, 0);
    InlineArray_Init(&vehicle->connectedVehicles, sizeof(Entity*), 0, 0);
    InlineArray_Init(&vehicle->ropes, sizeof(Entity*), 0, 0);
    vehicle->spotlightWorld = nullptr;
    vehicle->spotlight = -1;
    vehicle->spotlightsChanged = 0;
    vehicle->spotlightCount = 0;
    vehicle->gridEntry.typeBits |= 0x40;
    vehicle->gridEntry.skipsAutoUpdate = 1;
    vehicle->unk9BC = 1;
    vehicle->collisionInfo.surface = 2;
    vehicle->collisionFlags |= 0x400;
    return 1;
}

// 0x825DC068. Makes the vehicle's engine, flight and boat.
void UsesStr_fxBlobsVehicleSplash(Entity* vehicle)
{
    std::fill(std::begin(vehicle->controllers), std::end(vehicle->controllers), nullptr);
    vehicle->isStickReversed = 0;
    vehicle->fuelShare = 1.0f;
    vehicle->areControllersOff = 0;
    vehicle->controllers[0] = new VehicleEngine1060(vehicle);
    vehicle->controllers[1] = new VehicleFlight1064(vehicle);
    vehicle->controllers[2] = new VehicleBoat1068(vehicle);
}

// 0x825F9560. The vehicle's sounds, none of them playing.
void UsesStr_weldarsbreath_helper_825F9560(Entity* vehicle, const VehicleParams* params)
{
    vehicle->rollEmitter = kNoSound;
    vehicle->skidEmitter = kNoSound;
    vehicle->breakUpEmitter = kNoSound;
    vehicle->suspensionEmitter = kNoSound;
    vehicle->gripFadeEmitter = kNoSound;
    auto* const sounds = static_cast<Entity_1390*>(Mem_Alloc(sizeof(Entity_1390)));
    if (sounds)
    {
        sounds->world = nullptr;
        sounds->groupCount = 0;
        sounds->maxGroups = kSoundGroups;
        sounds->groups = {};
        sounds->maxQueued = kQueuedSounds;
        sounds->queuedCount = 0;
        sounds->queued = static_cast<Entity_1390_Queued*>(Mem_Alloc(kQueuedSounds * sizeof(Entity_1390_Queued)));
        sounds->maxTails = kSoundTails;
        sounds->tailCount = 0;
        sounds->tails = static_cast<Entity_1390_Tail*>(Mem_Alloc(kSoundTails * sizeof(Entity_1390_Tail)));
        for (uint32_t i = 0; i < kSoundTails; ++i)
        {
            sounds->tails[i].handle = nullptr;
            sounds->tails[i].firstSound = nullptr;
            sounds->tails[i].secondSound = nullptr;
        }
    }
    vehicle->blockSounds = sounds;
    vehicle->rollingSurface = 0;
    vehicle->editingDuck = 0.0f;
    const auto* const world = reinterpret_cast<const GameWorld*>(Caff_Pointer(params->worldAddress));
    std::memcpy(&vehicle->breakUpSoundDelay, static_cast<const uint8_t*>(world->level->vehicleParams.defaultSettings) + 0x20, sizeof(float));
    vehicle->gripFadeCue = params->gripFadeCue;
    vehicle->gripLostCue = params->gripLostCue;
}

// 0x825E7740
void Vehicle_ReleaseResources(Object* object)
{
    auto* const vehicle = reinterpret_cast<Entity*>(object);
    for (const Entity_18E8* entry = vehicle->riderPads; entry; entry = entry->next)
    {
        if (entry->isDriver && Common_util_82206CB0(entry->rider))
            IngameView_HideVehicleDials(entry->rider->player);
    }
    Entity_1498* const blocksEnd = vehicle->blocksEnd;
    for (Entity_1498* entry = vehicle->blocks; entry < blocksEnd; ++entry)
        Vehicle_util_825EDDA0(vehicle, entry->block, vehicle->world);
    EmptyArray(&vehicle->blockList);
    if (Array* const left = vehicle->pendingBlocks)
    {
        for (uint32_t i = 0; i < Array_Count(left); ++i)
        {
            VehicleBlock* const block = reinterpret_cast<VehicleBlock**>(left->begin)[i];
            block->lastVehicle = nullptr;
            WorldHook2_util_8260FBC8(block);
        }
        Mem_Free(vehicle->pendingBlocks);
        vehicle->pendingBlocks = nullptr;
    }
    for (Effect*& effect : vehicle->wreckEffects)
        EndEffect(effect);
    EndEffect(vehicle->repairEffect);

    Array** const groupsEnd = InlineArray_End<Array*>(vehicle->blockGroups);
    for (Array** group = InlineArray_Begin<Array*>(vehicle->blockGroups); group < groupsEnd; ++group)
        Mem_Free(*group);
    EmptyArray(&vehicle->blockGroups);
    for (Entity_1498* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
        entry->block->group = -1;
    InlineArray_Free(&vehicle->blockGroups);
    if (vehicle->chargedShields)
    {
        Mem_Free(vehicle->chargedShields);
        vehicle->chargedShields = nullptr;
    }
    Vehicle_ReleaseCollisionShape(vehicle);

    Entity_C10Vehicle& elements = vehicle->massParts;
    if (elements.capacityAndFlags >= 0)
        hkThreadMemory_deallocateChunk(t_havokThreadMemory, elements.elements,
                                       (elements.capacityAndFlags & kHavokArrayCapacityMask) *
                                           static_cast<int32_t>(sizeof(HavokMassElement)),
                                       kArrayMemoryClass);
    elements.elements = nullptr;
    elements.elementCount = 0;
    elements.capacityAndFlags = kHavokArrayDontDeallocate | (elements.capacityAndFlags & kHavokArrayLocked);

    for (Entity_1060*& part : vehicle->controllers)
    {
        delete part;
        part = nullptr;
    }
    if (vehicle->blockGrid.cells)
    {
        Mem_Free(vehicle->blockGrid.cells);
        vehicle->blockGrid.cells = nullptr;
    }
    InlineArray_Free(&vehicle->gruntbots);
    InlineArray_Free(&vehicle->rustBalls);
    InlineArray_Free(&vehicle->partList);
    InlineArray_Free(&vehicle->riders);
    vehicle->breakOffTrail = nullptr;
    vehicle->shieldEffect = nullptr;
    vehicle->shieldEffectInstance = nullptr;
    std::memset(&vehicle->isRewinding, 0,
                static_cast<size_t>(reinterpret_cast<uint8_t*>(&vehicle->rumbleTime) -
                                    reinterpret_cast<uint8_t*>(&vehicle->isRewinding)));

    if (vehicle->blockSounds)
    {
        if (vehicle->blockSounds->world)
        {
            Common_util_8239F790(&vehicle->breakUpEmitter, true, 0);
            Common_util_8239F790(&vehicle->rollEmitter, true, 0);
            Common_util_8239F790(&vehicle->skidEmitter, true, 0);
            Common_util_8239F790(&vehicle->suspensionEmitter, true, 0);
        }
        vehicle->isBreakUpPlaying = 0;
        entityAvatarBuggy_util_823A1778(vehicle->blockSounds);
        Mem_Free(vehicle->blockSounds);
        vehicle->blockSounds = nullptr;
    }
    vehicle->takenButtons = 0;
    std::fill(std::begin(vehicle->buttonEntries), std::end(vehicle->buttonEntries), 0u);
    delete vehicle->blockReadiness;
    vehicle->blockReadiness = nullptr;
    InlineArray_Free(&vehicle->blockList);
    ReleaseSplitModels(vehicle);
    InlineArray_Free(&vehicle->missingBlocks);
    if (vehicle->specospyParams)
    {
        Mem_Free(vehicle->specospyParams);
        vehicle->specospyParams = nullptr;
    }
    if (vehicle->buoyancyListener)
    {
        Common_util_825F7620(vehicle, vehicle->buoyancyListener);
        Mem_Free(vehicle->buoyancyListener);
        vehicle->buoyancyListener = nullptr;
    }
    InlineArray_Free(&vehicle->attachedList);
    InlineArray_Free(&vehicle->connectedVehicles);
    InlineArray_Free(&vehicle->ropes);
}

// 0x821E9AE8. The masks pick the blocks by what their classes listen to.
void Vehicle_GetClass_callback(Object* object, void* message)
{
    auto* const vehicle = reinterpret_cast<Entity*>(object);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kVehicleMsgCarryActionLost:
        avatar_HandleMessage(object, message);
        vehicle->controlsOffTime = 3.0f;
        return;
    case kObjMsgAvatarEscapedBackground:
    {
        for (const Entity_18E8* entry = vehicle->riderPads; entry;)
        {
            const Entity_18E8* const next = entry->next;
            Send(entry->rider, message);
            entry = next;
        }
        if (!g_isOnline || !vehicle->netObject)
            break;
        if (NetObj_IsLocal(vehicle->netObject))
            Common_util_82353820(kReasonEscapedBackground);
        else if (vehicle->netObject)
            vehicle->netObject->escapedBackground = 1;
        return;
    }
    case kVehicleMsgFindDamageType:
        if (Object* const part = static_cast<BlockMessageFindDamageType*>(message)->hitPart)
            Send(part, message);
        break;
    case kObjMsgAvatarFlip:
    {
        auto* const flip = static_cast<WorldMessageFlip*>(message);
        if (Vehicle_GetClass_callback_helper_825EF6B8(vehicle, flip->unk0C, flip->unk08, flip->unk10, flip->flipperPosition,
                                                      flip->rotation))
            ++flip->wasFlipped;
        return;
    }
    case kVehicleMsgFlipStop:
        vehicle->vehicleState = (vehicle->vehicleState & kStateHoldMask) | kStateHoldFlipStop;
        RigidBodyPhysics_825F6E48(vehicle);
        break;
    case kVehicleMsgFlipFindUpVector:
        if (Vehicle_util_825F6710(vehicle, 1, 0, 0) || vehicle->attachedList.count)
        {
            auto* const answer = static_cast<VehicleMessageFindUpVector*>(message);
            answer->hasUpVector = 1;
            answer->prefersZAxis = 1;
            answer->upVector = BlockMath::kAxisY;
        }
        break;
    case kObjMsgAvatarDeleteShapeReferences:
        Vehicle_BroadcastMessageToBlocks(vehicle, message, 0x8000);
        if (vehicle->vehicleParts.springs)
        {
            const auto* const range = static_cast<const WorldMessageRange*>(message);
            vehicle->vehicleParts.springs->ClearMatchingContacts(
                static_cast<const BrokenOffPart*>(range->begin),
                static_cast<const BrokenOffPart*>(range->end));
        }
        break;
    case kObjMsgAvatarFindCollisionId:
    {
        auto* const answer = static_cast<WorldMessageFindCollisionId*>(message);
        answer->soundIndex = answer->part ? reinterpret_cast<const VehicleBlock*>(answer->part)->collisionSoundIndex : -1;
        break;
    }
    case kVehicleMsgInteractiveObjectQuery:
    {
        auto* const query = static_cast<VehicleMessageInteractive*>(message);
        const bool attached =
            query->asker && vehicle->isAttached &&
            (Holds(vehicle->attachedList, query->asker) || Holds(vehicle->ropes, query->asker));
        if (!attached && vehicle->containerCount)
            Vehicle_BroadcastMessageToBlocks(vehicle, message, 0x80);
        if (vehicle->blockGrid.sizesAreStale)
            VehicleBlockGrid_UpdateBounds(&vehicle->blockGrid);
        query->blockCount = vehicle->blockGrid.blockCount;
        break;
    }
    case kObjMsgAvatarPlayObjectImpact:
    {
        auto* const impact = static_cast<WorldMessagePlayObjectImpact*>(message);
        impact->wasPlayed = Vehicle_PlayImpactSound(vehicle, reinterpret_cast<VehicleBlock*>(impact->part),
                                                impact->strength, impact->sharpness, impact->sound);
        break;
    }
    case kObjMsgAvatarPlayObjectSliding:
    {
        const auto* const slide = static_cast<const WorldMessagePlayObjectSliding*>(message);
        UsesStr_mass_amount_vehicle_825F9A98(vehicle, reinterpret_cast<const VehicleBlock*>(slide->part),
                                             slide->sound);
        break;
    }
    case kObjMsgAvatarPlayObjectToppling:
    {
        auto* const topple = static_cast<WorldMessagePlayObjectToppling*>(message);
        UsesStr_vehicle_topple_cubes(vehicle, &topple->creakCue, &topple->sliderName, &topple->sliderSetting);
        break;
    }
    case kVehicleMsgCheckCollisionFxOverrides:
    {
        auto* const answer = static_cast<VehicleMessageFxOverrides*>(message);
        if (!answer->isScrape)
        {
            answer->overridesOwn = 1;
            answer->playOwn = 1;
        }
        break;
    }
    case kObjMsgAvatarPlayCustomAnim:
    {
        const uint32_t* const words = static_cast<const WorldMessageCustomAnim*>(message)->unk04;
        if (!Movie_SameAsset(&words[0], &vehicle->spawnBlueprintId))
            break;
        Entity_1498* const end = vehicle->blocksEnd;
        for (Entity_1498* entry = vehicle->blocks; entry < end; ++entry)
        {
            VehicleBlock* const block = entry->block;
            if (!Movie_SameAsset(&block->asset, &words[1]))
                continue;
            block->holdsAnimState = 1;
            block->animMode = 1;
            Common_util_82600600(block, &words[2], &words[3], 1, 0.0f, 1.0f, 0);
        }
        break;
    }
    case kObjMsgAvatarActivateChild:
    {
        const auto* const child = static_cast<const WorldMessageActivateChild*>(message);
        if (!Movie_SameAsset(&child->vehicleId, &vehicle->spawnBlueprintId))
            break;
        Entity_1498* const end = vehicle->blocksEnd;
        for (Entity_1498* entry = vehicle->blocks; entry < end; ++entry)
        {
            VehicleBlock* const block = entry->block;
            if (!Movie_SameAsset(&block->asset, &child->blockAssetId))
                continue;
            if (child->isActive)
            {
                Common_util_8260FC20(block, vehicle, 0);
                continue;
            }
            for (uint32_t i = 0; i < block->buttonEntryCount; ++i)
                Vehicle_util_8260FD50(block, vehicle, static_cast<int32_t>(i));
        }
        break;
    }
    case kVehicleMsgPortalProximity:
        if (Entity* const rider = Common_util_82200AA0(vehicle))
            Send(rider, message);
        break;
    case kObjMsgAvatarSceneInsert:
    {
        avatar_HandleMessage(object, message);
        Vehicle_GetClass_callback_helper_825EF358(vehicle, static_cast<const WorldMessageWorld*>(message));
        avatar_util_82217618(vehicle);
        GameWorld* const world = static_cast<const WorldMessageWorld*>(message)->world;
        if (vehicle->gameRef && world->level->gameId)
            Vehicle_GetClass_callback_helper_825EDF00(vehicle, world);
        return;
    }
    case kObjMsgAvatarSceneInsertHavok:
        Vehicle_GetClass_callback_helper_825EC440(vehicle);
        break;
    case kObjMsgAvatarSerialise:
        OnSerialise(vehicle, static_cast<const WorldMessageSerialise*>(message)->task);
        break;
    case kVehicleMsgSceneReplayCreateFunctional:
        static_cast<VehicleMessageInt*>(message)->unk04 = 4;
        return;
    case kObjMsgAvatarMultiPlayerGetControllingPlayerID:
        if (vehicle->ownerPlayer)
        {
            auto* const answer = static_cast<WorldMessageControllingPlayer*>(message);
            answer->player = vehicle->ownerPlayer;
            answer->wasAnswered = 1;
            return;
        }
        break;
    case kObjMsgSceneAvatarRemoved:
        OnRemoved(vehicle, static_cast<WorldMessageAvatarInserted*>(message));
        break;
    case kObjMsgSceneEnd:
        Vehicle_BroadcastMessageToBlocks(vehicle, message, 0x1000000);
        break;
    case kObjMsgSceneMoveToPositionHavok:
    {
        if (static_cast<const MovedMessage*>(message)->entity != vehicle)
            break;
        Vehicle_BroadcastMessageToBlocks(vehicle, message, 0x100);
        HavokReferencedObject* const constraint = vehicle->breakableConstraint;
        GameWorld* const world = vehicle->world;
        if (constraint && HavokConstraint_Owner(constraint) && world->physics.stepFinished)
        {
            int32_t result;
            hkpWorld_RemoveConstraint(&result, world->physics.havokWorld, constraint);
        }
        break;
    }
    case kObjMsgSceneRigidBodyRemoved:
        OnBodyRemoved(vehicle, static_cast<WorldMessageRigidBody*>(message));
        break;
    case kObjMsgSceneTargetRemoved:
    case kVehicleMsgWeaponFire:
        Vehicle_BroadcastMessageToBlocks(vehicle, message, 0x40);
        break;
    case kObjMsgObjectGetHealth:
        if (g_isOnline)
        {
            auto* const answer = static_cast<WorldMessageHealth*>(message);
            answer->health = vehicle->healthShare;
            answer->isDestroyed = vehicle->health == 0.0f;
            return;
        }
        break;
    case kObjMsgObjectGetSuitableForNetObject:
        if (vehicle->blockGrid.sizesAreStale)
            VehicleBlockGrid_UpdateBounds(&vehicle->blockGrid);
        if (!vehicle->blockGrid.blockCount)
        {
            auto* const answer = static_cast<WorldMessageSuitableForNetObject*>(message);
            answer->isSuitable = 0;
            answer->wasAnswered = 1;
            return;
        }
        break;
    case kObjMsgBanjoAvatarDetached:
        --vehicle->attachedAvatarCount;
        break;
    case kObjMsgBanjoAvatarAttached:
        ++vehicle->attachedAvatarCount;
        break;
    case kObjMsgBanjoAvatarDrivenByActor:
    {
        auto* const answer = static_cast<WorldMessageDrivenByActor*>(message);
        answer->isDriven = 1;
        answer->driver = Common_util_8254B988(vehicle);
        break;
    }
    case kObjMsgBanjoAvatarConstraintNotification:
        OnConstraint(vehicle, static_cast<ConstraintNotificationMessage*>(message));
        break;
    case kObjMsgBanjoAvatarFindMagnet:
        Vehicle_BroadcastMessageToBlocks(vehicle, message, 0x800);
        break;
    case kVehicleMsgFreeze:
    {
        const auto* const freeze = static_cast<const VehicleMessageFreeze*>(message);
        if (!freeze->block)
            break;
        Vehicle_GetClass_callback_helper_82234970(vehicle, freeze->block, freeze->duration, freeze->refreezeDelay);
        if (freeze->notifiesRemotes)
            Vehicle_GetClass_callback_helper_824150D8(vehicle, freeze->block);
        break;
    }
    case kVehicleMsgHitByFire:
        if (vehicle->vehicleFlags & 2)
            vehicle->freezeTimeLeft -= static_cast<const VehicleMessageFloat*>(message)->unk04;
        break;
    case kVehicleMsgGetClosestMatePoint:
    {
        auto* const answer = static_cast<VehicleMessagePoint*>(message);
        answer->vehicle = vehicle;
        Vehicle_GetClass_callback_helper_825EEF70(vehicle, answer->requester, answer->onlyFreePoints, &answer->point,
                                                  &answer->block);
        answer->handled = 1;
        break;
    }
    case kVehicleMsgHitByDamageArea:
    {
        auto* const area = static_cast<VehicleMessageDamageArea*>(message);
        area->didHit = Vehicle_GetClass_callback_helper_8223F138(vehicle, &area->centre, area->radius, area->damageRow,
                                                                area->damageScale, area->hitBlocks);
        vehicle->controlsOffTime = 0.5f;
        break;
    }
    case kVehicleMsgHitByEMP:
        vehicle->vehicleFlags |= 1;
        vehicle->empTimeLeft = static_cast<const VehicleMessageEMP*>(message)->duration;
        break;
    case kVehicleMsgInFlubber:
        Vehicle_BroadcastMessageToBlocks(vehicle, message, 0x100000);
        break;
    case kVehicleMsgShouldApplyContainerEffect:
        if (vehicle->isGhost || Common_util_8223EBF0(vehicle, 2) > 0)
            static_cast<VehicleMessageContainerEffect*>(message)->shouldApply = 0;
        break;
    case kObjMsgBanjoAvatarMagnetAttach:
        if (!vehicle->magnetsOnCount)
        {
            vehicle->isAttached = 1;
            vehicle->isAttachedStale = 1;
        }
        ++vehicle->magnetsOnCount;
        break;
    case kObjMsgBanjoAvatarMagnetDetach:
        if (vehicle->magnetsOnCount == 1)
            vehicle->isAttachedStale = 1;
        --vehicle->magnetsOnCount;
        break;
    case kVehicleMsgReduceGrip:
    {
        auto* const grip = static_cast<VehicleMessageGrip*>(message);
        Vehicle_GetClass_callback_helper_825FAB88(vehicle, grip->duration, grip->grip);
        grip->handled = 1;
        break;
    }
    case kObjMsgBanjoAvatarGetSfxFadeValue:
        static_cast<WorldMessageSfxFadeValue*>(message)->editingDuck = vehicle->editingDuck;
        break;
    case kObjMsgBanjoAvatarStickyBallCheckAttach:
        OnStickyBallCheck(vehicle, static_cast<WorldMessageStickyBallCheckAttach*>(message));
        break;
    case kObjMsgBanjoAvatarStickyBallForceDetach:
    case kObjMsgBanjoAvatarStickyBallConnection:
    case kObjMsgBanjoAvatarGrabRopeGrabbed:
    case kObjMsgBanjoAvatarDetachRopeAvatar:
        Vehicle_BroadcastMessageToBlocks(vehicle, message, 0x4000);
        break;
    case kVehicleMsgCanCarriedBeReattached:
    {
        auto* const ask = static_cast<VehicleMessageReattach*>(message);
        if (ask->carried)
            ask->answer = Vehicle_GetClass_callback_helper_825E81F0(ask->carried, vehicle, ask->player, ask->packedPosition,
                                                                   ask->rotation);
        break;
    }
    case kVehicleMsgGetWantedLiftForEditing:
    {
        auto* const ask = static_cast<VehicleMessageWantedLift*>(message);
        ask->wantedLift = Vehicle_util_8224D340(ask->carried, vehicle, ask->packedPosition, ask->turnIndex);
        break;
    }
    case kVehicleMsgActivateEditorWithCarried:
    {
        auto* const ask = static_cast<VehicleMessageActivateEditor*>(message);
        Common_util_8262D4D8(ask->editor, ask->vehicle, vehicle, ask->player, ask->bench, ask->carriedPosition, ask->carriedRotation, 0);
        ask->handled = 1;
        break;
    }
    case kVehicleMsgIsCarried:
    {
        const int32_t carried = static_cast<const VehicleMessageInt*>(message)->unk04;
        Entity_1498* const end = vehicle->blocksEnd;
        for (Entity_1498* entry = vehicle->blocks; entry < end; ++entry)
        {
            entry->block->carriedCount += carried ? 1 : -1;
            if (carried)
                continue;
            for (uint8_t& flags : entry->block->editorFlags)
                flags &= 0x1F;
        }
        break;
    }
    case kObjMsgBanjoAvatarGrabIsConnectorAttachmentStillValid:
        static_cast<WorldMessageStillValid*>(message)->isValid = vehicle->editorCount <= 0 && !vehicle->isPickedUp;
        break;
    case kObjMsgBanjoAvatarGrabFindChildOffset:
    {
        auto* const ask = static_cast<WorldMessageFindChildOffset*>(message);
        if (const VehicleBlock* const block = ask->block)
            ask->offset = BlockMath::InverseRotate(kBlockTurns[block->turn],
                                                  BlockMath::Sub(ask->point, block->localTransform.r[3]));
        break;
    }
    case kVehicleMsgRustBallAttached:
    case kVehicleMsgRustBallDetached:
        Vehicle_GetClass_callback_helper_825FA950(vehicle, message);
        break;
    case kObjMsgBanjoChallengeCanCheckObjectsDistance:
    {
        static_cast<VehicleMessageInt*>(message)->unk04 = DriverSeat(vehicle) != nullptr;
        return;
    }
    case kVehicleMsgCanBeBung:
    {
        auto* const answer = static_cast<VehicleMessageBung*>(message);
        answer->canBeBung = 0;
        answer->mass = vehicle->mass;
        return;
    }
    case kVehicleMsgAvatarBeingPushed:
        vehicle->controlsOffTime = 3.0f;
        break;
    case kObjMsgBanjoSceneVehicleBreakUp:
        Vehicle_BroadcastMessageToBlocks(vehicle, message, 0x400);
        Vehicle_GetClass_callback_helper_825FA950(vehicle, message);
        break;
    case kObjMsgBanjoSceneVehicleMerge:
        Vehicle_BroadcastMessageToBlocks(vehicle, message, 0x2000000);
        Vehicle_GetClass_callback_helper_825FA950(vehicle, message);
        break;
    case kVehicleMsgGamePaused:
    {
        const Entity* const rider = Common_util_82200AA0(vehicle);
        if (rider && Common_util_82206CB0(rider) && IsLocal(rider))
        {
            vehicle->lockedButtons = 0x7000;
            vehicle->lockedButtonTime = 0.5f;
        }
        break;
    }
    case kVehicleMsgActivateContainerContents:
    case kObjMsgBanjoVehicleCheckInContainer:
        Vehicle_BroadcastMessageToBlocks(vehicle, message, 0x80);
        return;
    case kVehicleMsgGetActiveSpecOSpy:
    case kVehicleMsgRewindStarting:
    case kObjMsgBanjoVehicleSetFuelVisible:
    case kObjMsgBanjoVehicleBlockSceneIdBlockRemoved:
        SendToBlocks(vehicle, message);
        break;
    case kVehicleMsgGetCombinedFriction:
        Vehicle_BroadcastMessageToBlocks(vehicle, message, 0x20);
        break;
    case kVehicleMsgGetNumberOfContainerObjects:
        Vehicle_BroadcastMessageToBlocks(vehicle, message, 0x80);
        break;
    case kVehicleMsgRestartEngineSounds:
        Vehicle_BroadcastMessageToBlocks(vehicle, message, 0x4000000);
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x825EF6B8
bool Vehicle_GetClass_callback_helper_825EF6B8(Entity* vehicle, int32_t rightsItself, int32_t evenIfHeld, int32_t ignoresUpVector,
                                               const Vec4& position, const Vec4& rotation)
{
    if (vehicle->editorCount > 0 || vehicle->isPickedUp || (!rightsItself && Common_util_82200AA0(vehicle)) ||
        !avatar_util_822A98D0(vehicle, vehicle->rigidBody, rightsItself, &position, &rotation, evenIfHeld, ignoresUpVector))
        return false;
    vehicle->vehicleState = (vehicle->vehicleState & kStateHoldMask) | kStateHoldFlip;
    RigidBodyPhysics_825F6E48(vehicle);
    return true;
}

// 0x825EF358
void Vehicle_GetClass_callback_helper_825EF358(Entity* vehicle, const WorldMessageWorld* message)
{
    GameWorld* const world = message->world;
    *static_cast<Entity**>(InlineArray_Push(&world->level->vehicles)) = vehicle;
    Vehicle_util_825EE8B8(vehicle, world);
    avatar_Show(vehicle, world);
    Vehicle_BuildPhysicsBody(vehicle, world);
    Vehicle_util_825F6FC0(vehicle, world);
    Vehicle_CreateBreakableConstraint(vehicle, world);
    Vehicle_util_821ECCE8(vehicle);
    Entity_9B0* const navigation = vehicle->navigation;
    if (navigation && navigation->holder && navigation->holder->kind == 2)
    {
        const NavigationSetup* const setup = vehicle->world->navigation.setup;
        int32_t centreZ;
        int32_t centreX;
        PathEngineShape* const shape = avatar_util_821DEF10(vehicle, &centreZ, &centreX);
        if (shape && setup)
            Common_util_821B5998(vehicle->world, navigation, centreZ, centreX, shape, setup->obstacleSets[1],
                                 vehicle->position);
    }
    Vehicle_SpawnQueuedBlockEffects(vehicle);
    if (vehicle->blockSounds)
        entityAvatarBuggy_util_823A1C40(vehicle->blockSounds, world);
    Vehicle_shared(vehicle);
}

// 0x825EF118. Spawns what each point's unk4C names, shown only while the point is free.
void Vehicle_SpawnQueuedBlockEffects(Entity* vehicle)
{
    EffectManager* const effects = vehicle->world->effectManager;
    const float time = vehicle->world->clock.time;
    Entity_1498* const end = vehicle->blocksEnd;
    for (Entity_1498* entry = vehicle->blocks; entry < end; ++entry)
    {
        VehicleBlockPoint* const pointsEnd = entry->block->pointsEnd;
        for (VehicleBlockPoint* point = entry->block->points; point < pointsEnd; ++point)
        {
            if (!point->unk4C || point->effect)
                continue;
            Vec4 position;
            Vehicle_shared_82615F60(vehicle, &point->position, &position);
            EffectSpawnBlock params{};
            params.placementFlags[0] = 1;
            params.placementFlags[3] = 0;
            params.marker = kEffectSpawnMarker;
            params.position = point->position;
            params.axis = point->facing;
            params.placedPosition = position;
            params.placedAxis = Quat_Rotate(vehicle->rotation, point->facing);
            params.boneIndex = 0xFFFFFFFF;
            params.boneBuffers = 0;
            point->effect = Effect_Spawn(effects, static_cast<const AssetId*>(point->unk4C), &params, false, 0, nullptr,
                                        time, -1.0f, nullptr, nullptr);
            Mem_Free(point->unk4C);
            point->unk4C = nullptr;
            if (!point->joinedBlock)
                Common_util_821DDB40(point->effect);
        }
    }
}

// 0x825EDF00. Takes the blocks with a looseId off the vehicle and leaves them in the level's list.
void Vehicle_GetClass_callback_helper_825EDF00(Entity* vehicle, GameWorld* world)
{
    Array* list = nullptr;
    Entity_1498* const end = vehicle->blocksEnd;
    for (Entity_1498* entry = vehicle->blocks; entry < end; ++entry)
    {
        VehicleBlock* const block = entry->block;
        if (!block->looseId)
            continue;
        if (!list)
            list = Array_Create(sizeof(VehicleBlock*), 8);
        *static_cast<VehicleBlock**>(Array_Push(&list)) = block;
    }
    if (!list)
        return;
    InlineArray* const left = &world->level->looseBlocks->blocks;
    Vehicle_util_825ED570(vehicle, list, nullptr, nullptr, 0, true, true, true, world);
    auto** const blocksEnd = reinterpret_cast<VehicleBlock**>(list->end);
    for (auto** it = reinterpret_cast<VehicleBlock**>(list->begin); it < blocksEnd; ++it)
    {
        VehicleBlock* const block = *it;
        vehicleBlock_util_825EE338(vehicle, block);
        block->lastVehicle = nullptr;
        const uint32_t bits = vehicle->gameRef;
        auto* const entry = static_cast<LooseBlockEntry*>(InlineArray_Push(left));
        entry->gameRef = bits;
        entry->block = block;
        entry->unk00 = block->looseId;
        block->looseId = 0;
    }
    Mem_Free(list);
}

// 0x825EC440. Its box in its own space, as its sphere, capsule and grid shape want it.
void Vehicle_GetClass_callback_helper_825EC440(Entity* vehicle)
{
    Vec4 min;
    Vec4 max;
    Vehicle_util_82235310(vehicle, &min, &max, true);
    const Vec4 extent = BlockMath::Sub(min, max);
    const Vec4 centre = BlockMath::MulAdd(BlockMath::Sub(max, min), 0.5f, min);
    vehicle->sphereCentre = centre;
    vehicle->sphereRadius = BlockMath::Length3(extent) * 0.5f;
    vehicle->localBoxMin = min;
    vehicle->localBoxMax = max;
    constexpr int32_t kShape[4] = {4, 0x40, 1, 0};
    std::memcpy(vehicle->gridShapeBase, kShape, sizeof(kShape));
    vehicle->capsuleBase = Vec4{centre.x, min.y, centre.z, centre.w};
    vehicle->capsuleAxis = Vec4{0.0f, max.y - min.y, 0.0f, 0.0f};
    vehicle->capsuleRadius = std::sqrt(extent.x * extent.x + extent.z * extent.z) * 0.5f;
}

// 0x825F7790. The wheels let go of the entity's bodies.
void Vehicle_GetClass_callback_helper_825F7790(Entity* vehicle, const void* entity)
{
    ForEachTouchingWheel(vehicle, [entity](VehicleWheelCollideWheel* wheel) {
        if (HavokEntity_UserData(wheel->entity) == entity)
            ForgetWheel(wheel);
    });
}

// 0x825F76C8. The wheels let go of the body.
void Vehicle_GetClass_callback_helper_825F76C8(Entity* vehicle, const void* body)
{
    ForEachTouchingWheel(vehicle, [body](VehicleWheelCollideWheel* wheel) {
        if (wheel->entity == body)
            ForgetWheel(wheel);
    });
}

// 0x825EF480. The vehicle leaves the world.
void Vehicle_GetClass_callback_helper_825EF480(Entity* vehicle, GameWorld* world)
{
    RemoveEntity(&world->level->vehicles, vehicle, true);
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        if (!Session_GetLocalPlayerInSlot(slot, false))
            continue;
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (VehicleEditor* const editor = vehicle->editorSlots[Player_SlotFromController(player)].editor)
            Common_util_8262DF50(editor, vehicle);
    }
    if (vehicle->world)
    {
        if (EffectManager* const effects = vehicle->world->effectManager)
        {
            if (vehicle->breakOffTrail)
            {
                Common_util_821ED860(effects, vehicle->breakOffTrail);
                vehicle->breakOffTrail = nullptr;
            }
            if (vehicle->shieldEffect)
            {
                Common_util_821ED860(effects, vehicle->shieldEffect);
                vehicle->shieldEffect = nullptr;
            }
        }
    }
    if (vehicle->spotlight != -1)
    {
        if (vehicle->spotlightWorld)
            FxGravityGun_RemoveEntry(vehicle->spotlightWorld->environment, vehicle->spotlight);
        vehicle->spotlightWorld = nullptr;
        vehicle->spotlight = -1;
    }
    vehicle->refuelCue = nullptr;
    StopSound(&vehicle->refuelEmitter);
    vehicle->reloadCue = nullptr;
    StopSound(&vehicle->reloadEmitter);
    vehicle->flightExtraMass = 0.0f;
    for (Entity_1060* part : vehicle->controllers)
    {
        if (part)
            part->vf4();
    }
    Vehicle_util_825F6D48(vehicle, world);
    Common_util_82211560(&vehicle->collisionInfo.sounds);
    avatar_util_822A26A0(&vehicle->collisionInfo.effects, vehicle->world);
    Entity_1498* const end = vehicle->blocksEnd;
    for (Entity_1498* entry = vehicle->blocks; entry < end; ++entry)
    {
        VehicleBlockPoint* const pointsEnd = entry->block->pointsEnd;
        for (VehicleBlockPoint* point = entry->block->points; point < pointsEnd; ++point)
            vehicleBlockSelfDestruct_util(entry->block, point, nullptr);
    }
    vehicle->groupsAreStale = 1;
    Vehicle_ReleaseCollisionShape(vehicle);
    if (vehicle->damageEffect)
    {
        Common_util_821ED860(world->effectManager, vehicle->damageEffect);
        vehicle->damageEffect = nullptr;
    }
}
