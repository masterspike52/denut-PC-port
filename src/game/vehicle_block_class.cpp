#include "game/vehicle_block_class.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

#include "core/array.h"
#include "core/asset_key.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/vector_constants.h"
#include "game/anim_layers.h"
#include "game/animation.h"
#include "game/asset_handlers.h"
#include "game/avatar_step.h"
#include "game/blueprint_preview.h"
#include "game/collision_info.h"
#include "game/effect_manager.h"
#include "game/entity_math.h"
#include "game/garage_block_sets.h"
#include "game/localization.h"
#include "game/model_instance.h"
#include "game/model_textures.h"
#include "game/named_assets.h"
#include "game/net_vehicle_fields.h"
#include "game/replay_events.h"
#include "game/rope_ends.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_block_net_object.h"
#include "game/vehicle_placement.h"
#include "game/vehicle_spawn.h"
#include "game/water_query.h"

using namespace BlockMath;

namespace
{
constexpr int32_t kStateEvent = 35;
constexpr float kStateSeconds = 2.0f;      // flt_820FF0B0
constexpr float kLeastHealth = 0.001f;     // flt_820FEFEC
constexpr float kEmptyDensity = 100.0f;
constexpr float kPercent = 0.01f;
constexpr uint32_t kDamageStages = 3;
constexpr int32_t kStates = 10;
constexpr uint8_t kModelHidden = 0x8; // in a block's drawFlags
constexpr uint8_t kPainted = 0x80;
constexpr uint32_t kSlotCount = 0x100; // the bits of a vehicle's usedBlockIds
constexpr int32_t kShapeMemoryClass = 39;
constexpr int32_t kShapeMemorySize = 0x80;
constexpr int32_t kListShape = 10;
constexpr uint32_t kNoShapeKey = 0xFFFFFFFFu;

const Vec4 kUp{0.0f, 1.0f, 0.0f, 0.0f};
const Vec4 kZero{0.0f, 0.0f, 0.0f, 0.0f};

float g_blockMaterialDensities[12] = {0.0f,   7280.1f, 7850.1f, 4500.1f, 2500.1f, 1500.1f, // 0x82D8AF3C
                          728.1f, 785.1f,  450.1f,  250.1f,  150.1f,  22610.1f};           // densities by material
int32_t g_blockMaterialDensitiesRead; // 0x82E1A9DC, set once "vehicleBlockMaterialDensities" has been read

struct BlockStateEvent
{
    uint32_t id;
    int32_t state; // 0x04
    int32_t unk08;
};

// An animation event that sets one of the block's 4-bit model values.
struct ModelValueAnimEvent : AnimMixEvent
{
    uint32_t modelValueIndex; // 0x10, which
    uint32_t modelValue;      // 0x14, to what
};

struct CellContext
{
    VehicleBlockGrid* grid;
    VehicleBlock* block;
};

// The Animation_Create mode the state plays its animation with.
int32_t StateMode(const VehicleBlock* block, int32_t state)
{
    if (state == 0)
        return 0;
    return state == 2 ? block->closesBackwards != 0 : 1;
}

void StopAnim(VehicleBlock* block)
{
    if (!block->animPlayer)
        return;
    if (block->ownsAnimPlayer)
    {
        delete block->animPlayer;
        block->animPlayer = nullptr;
    }
    block->animation = nullptr;
}

EntityBones* BoneSlot(const ModelInstance* model, uint32_t index)
{
    return static_cast<EntityBones*>(model->boneSlots[index]);
}

Matrix44* SlotBones(EntityBones* bones)
{
    return bones->hasNoBones ? nullptr : bones->matrices;
}

const uint8_t* HavokChunk(const HavokAsset* asset, uint32_t type)
{
    const auto* const chunks = reinterpret_cast<const HavokAssetChunk*>(Caff_Pointer(asset->chunkTable));
    for (uint32_t i = 0; i < asset->chunkCount; ++i)
    {
        if (chunks[i].type == type)
            return Caff_Pointer(chunks[i].data);
    }
    return nullptr;
}

// The vehicle asset bit an entry falls back on, by the button its params name.
void InitEntryButton(VehicleBlock* block, int32_t entry, const VehicleBlockParams* params, uint32_t button)
{
    constexpr uint32_t kButtonBits[] = {0, 0, 0x1000, 0x2000, 0x4000};
    block->buttonEntries[entry].buttons = 0;
    if (params->noButtonsOnline && g_isOnline)
    {
        block->hasButton = 0;
        return;
    }
    if (button >= 5)
        return;
    block->buttonEntries[entry].defaultButtons = kButtonBits[button];
    if (button)
        block->hasButton = 1;
}

// 0x82600700, the block's animation event callback.
void BlockAnimEventCallback(const AnimMixEvent* event, int32_t, float, void* context, int32_t)
{
    constexpr uint16_t kSetModelValue = 0x2C;
    auto* const block = static_cast<VehicleBlock*>(context);
    if (!block->vehicle || event->type != kSetModelValue)
        return;
    const auto* const value = static_cast<const ModelValueAnimEvent*>(event);
    vehicleBlock_SetModelValue(block, static_cast<uint8_t>(value->modelValueIndex), static_cast<uint8_t>(value->modelValue));
}

void ReadMaterialDensities()
{
    struct Entry
    {
        int32_t material;
        float density;
    };
    AssetId id;
    if (NamedAssets_Find("vehicleBlockMaterialDensities", &id))
    {
        if (void* const data = Asset_Get(&id, 1))
        {
            const uint32_t count = Asset_GetSize(data) / sizeof(Entry);
            const auto* const entries = static_cast<const Entry*>(data);
            for (uint32_t i = 0; i < count; ++i)
            {
                if (entries[i].material < 12)
                    g_blockMaterialDensities[entries[i].material] = entries[i].density;
            }
            Asset_Release(data);
        }
    }
    g_blockMaterialDensitiesRead = 1;
}

void ClearJoinedPoint(VehicleBlockPoint* point)
{
    point->isMatched = 0;
    point->matchedBlock = nullptr;
    point->matchedPoint = 0;
    point->matchedTurn = 0;
}

void PushShape(VehicleBlock* block, Entity* vehicle, HavokReferencedObject* shape)
{
    *static_cast<HavokReferencedObject**>(InlineArray_Push(&vehicle->newShapes)) = shape;
    *static_cast<uint32_t*>(InlineArray_Push(&vehicle->newShapeBlocks)) = Caff_Address(block);
    *static_cast<int32_t*>(InlineArray_Push(&vehicle->newShapeFlags)) = 1;
}

void* AllocShape()
{
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kShapeMemorySize, kShapeMemoryClass);
    static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = kShapeMemorySize;
    return memory;
}
} // namespace

void Block_StartState(VehicleBlock* block, int32_t state, int32_t held)
{
    block->animState = state;
    block->holdsAnimState = held;
    if (block->stateAnimations[state].animation)
    {
        vehicleBlock_PlayAnimation(block, &block->stateAnimations[state].animation, &block->stateAnimations[state].heldAsset,
                             StateMode(block, state), 0.0f, 1.0f, 0);
        Block_RecordEvent(block, kStateEvent, BlockStateEvent{0, state, held});
        return;
    }
    StopAnim(block);
    if (state == 1 || (state >= 3 && state < kStates))
        block->animStateTimeLeft = kStateSeconds;
}

// 0x826077A8
const ObjectClass* VehicleBlock_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlock_InitClass>();
}

// 0x826077F0. The second update, the physics lists', the net pair's and fireRemotely stay empty; callers check the
// ones a class may lack.
void vehicleBlock_InitClass(VehicleBlockTable* table)
{
    table->getSize = vehicleBlock_GetSize;
    table->init = vehicleBlock_Init;
    table->destroy = vehicleBlock_Destroy;
    table->handleMessage = vehicleBlock_HandleMessage;
    table->createNetObject = vehicleBlock_CreateNetObject;
    table->attachToVehicle = vehicleBlock_AttachToVehicle;
    table->detachFromVehicle = vehicleBlock_DetachFromVehicle;
    table->update = vehicleBlock_Update;
    table->enterWorld = vehicleBlock_EnterWorld;
    table->leaveWorld = vehicleBlock_LeaveWorld;
    table->addShapes = vehicleBlock_AddShapes;
    table->removePhysics = vehicleBlock_RemovePhysics;
    table->onDriverEntered = vehicleBlock_OnDriverEntered;
    table->onDriverLeft = vehicleBlock_OnDriverLeft;
    table->refill = ObjectClass_DoNothing;
    table->fire = ObjectClass_DoNothing;
    table->stopFire = ObjectClass_DoNothing;
    table->canFire = [](VehicleBlock*, Entity*) -> int32_t { return 0; };
}

// 0x82618A00. The Xbox gives its own 1152 bytes.
void vehicleBlock_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlock);
    sizes->paramsSize = sizeof(VehicleBlockParams);
}

// 0x82607A38
int32_t vehicleBlock_Init(Object* object, const ObjCreateParams* params)
{
    auto* const block = static_cast<VehicleBlock*>(object);
    const auto* const own = static_cast<const VehicleBlockParams*>(params);
    auto* const world = reinterpret_cast<GameWorld*>(Caff_Pointer(own->worldAddress));
    block->asset = own->assetId;
    block->icon = own->icon;
    block->vehicle = nullptr;
    block->kind = static_cast<uint16_t>(own->kind);
    block->flags = own->leavesCellFree ? 0x40 : 0;
    block->blockBits = own->blockBits;
    block->buttonEntryCount = 1;
    LocTextReader_Get(&g_blockText, own->textKey, block->name, 64, 1);
    auto* const asset = static_cast<uint32_t*>(Asset_Get(&own->cellsAsset, 1));
    block->mirrorTurnX = own->mirrorTurnX;
    block->mirrorTurnY = own->mirrorTurnY;
    block->mirrorTurnZ = own->mirrorTurnZ;
    vehicleBlock_InitModelAndPaint(block, own);
    block->baseHealth = own->health;
    block->maxHealth = own->health;
    block->health = own->health;
    block->damageStage = 0;
    block->group = -1;
    block->healthShare = 1.0f;
    block->healDelay = 0.0f;
    block->flashTime = 0.0f;
    block->collisionSoundIndex = vehicleBlock_FindIndexByName(own->collisionSoundName);
    block->ownDamageType = CollisionDamageTable_FindRow(&world->collisionEffects, own->damageTypeName);
    block->damageColumn = CollisionDamageTable_FindColumn(&world->collisionEffects, own->damageColumnName);
    vehicleBlock_InitDensityShapes(block, own, asset);
    for (uint8_t& flags : block->editorFlags)
        flags &= 0x1F;
    block->isChecked = 0;
    block->carriedCount = 0;
    block->ignoresTurn = own->ignoresTurn;
    block->setting = 0;
    vehicleBlock_InitCells(block, asset);
    vehicleBlock_InitConnectionPoints(block, asset);
    for (const VehicleBlockPoint* point = block->points; point < block->pointsEnd; ++point)
    {
        if (point->modelValue != -1)
            vehicleBlock_SetModelValue(block, static_cast<uint8_t>(point->modelValue), point->joinCount <= 0);
    }
    vehicleBlock_InitMassAndShape(block, own);
    vehicleBlock_InitAnimation(block, own);
    constexpr uint32_t kSoundSlots = 4;
    block->soundSlots = Array_Create(sizeof(VehicleBlockSoundSlot), kSoundSlots);
    std::memset(block->soundSlots->begin, 0, sizeof(VehicleBlockSoundSlot) * kSoundSlots);
    block->soundSlots->end = block->soundSlots->capacityEnd;
    vehicleBlock_InitSeatPoints(block, own);
    block->hasButton = 0;
    InitEntryButton(block, 0, own, own->firstButton);
    InitEntryButton(block, 1, own, own->secondButton);
    if (asset)
        Asset_Release(asset);

    LevelScript* const script = Level_CurrentScript();
    if (script && script->keepsHandles && !script->isReplay)
    {
        ScriptHandle* handle = ScriptHandles_Find(&script->handles, block, 0);
        if (!handle)
        {
            handle = ScriptHandles_Add(&script->handles, block, 0, 1);
            handle->sentVehicleHandleId = 0xFFFFFFFFu;
            handle->sentDamageStage = block->damageStage;
        }
        if (script->isRecording)
            LevelScript_RecordVehicleBlock(script, handle);
    }
    return 1;
}

// 0x82384F08. The column names come before CollisionDamageTable_FindRow's; a name without a match is tried again without
// its digits.
int32_t CollisionDamageTable_FindColumn(const void* const* table, const char* name)
{
    constexpr uint32_t kNameSize = 64;
    const auto* const header = static_cast<const uint32_t*>(*table);
    const uint32_t count = header[0];
    const char* const names = static_cast<const char*>(*table) + 20 + 8 * count * header[1];
    for (uint32_t i = 0; i < count; ++i)
    {
        if (!std::strcmp(names + i * kNameSize, name))
            return static_cast<int32_t>(i);
    }
    char plain[kNameSize];
    uint32_t length = 0;
    for (const char* c = name; *c && length < kNameSize - 1; ++c)
    {
        if (!std::strchr("0123456789", *c))
            plain[length++] = *c;
    }
    plain[length] = '\0';
    for (uint32_t i = 0; i < count; ++i)
    {
        if (!std::strcmp(names + i * kNameSize, plain))
            return static_cast<int32_t>(i);
    }
    return -1;
}

// 0x8260ABA0. The colour an unnamed paint takes is a light grey; model value 15 is one of three at random.
void vehicleBlock_InitModelAndPaint(VehicleBlock* block, const VehicleBlockParams* params)
{
    constexpr uint32_t kDefaultColour = 0xC0C0C0FF;
    constexpr size_t kPaintColour = 0x24; // in an Entry40
    block->colour = block->assetColour;
    block->drawFlags &= static_cast<uint8_t>(~kPainted);
    Color_UnpackArgb(block->colour, block->unpackedColour);
    block->assetColour = kDefaultColour;
    if (params->paintColourName[0])
    {
        AssetId id;
        NamedAssets_Find("paint_colours", &id);
        if (void* const table = Asset_Get(&id, 0))
        {
            if (const void* const entry = PaintColours_FindByName(table, params->paintColourName))
                block->assetColour = *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(entry) + kPaintColour);
            Asset_Release(table);
        }
    }
    block->drawFlags = static_cast<uint8_t>((block->drawFlags & 0xE7) | 0x10);
    block->modelAsset = params->modelAsset;
    if (!block->modelAsset)
    {
        block->model = nullptr;
        return;
    }
    block->model = ModelInstance_Create(&block->modelAsset, 1, nullptr,
                                         reinterpret_cast<GameWorld*>(Caff_Pointer(params->worldAddress)));
    const float unit = RandomUnit();
    if (!block->model)
        return;
    ModelObjectValues_Set(&block->model->objectValues, 15, static_cast<uint8_t>(static_cast<int32_t>(unit * 3.0f)));
    ModelAsset_SetTopMipsWanted(block->model->asset, 1);
}

// 0x82619620. Reads the block's density shapes from its asset's section 3; a replay can leave them all out.
void vehicleBlock_InitDensityShapes(VehicleBlock* block, const VehicleBlockParams* params,
                                           const uint32_t* asset)
{
    constexpr float kFixedUnderwaterWeight = 0.85f;
    constexpr float kDensityScale = 0.125f;
    constexpr uint32_t kRecordWords = 51;
    const uint32_t* const section = CellsAsset_GetSection(asset, 3);
    if (!section)
        return;
    const LevelScript* const script = Level_CurrentScript();
    const bool none = script && script->isReplay && script->replayWasOnline;
    const int32_t count = none ? 0 : static_cast<int32_t>(section[0]);
    InlineArray_Init(&block->shapes, sizeof(VehicleBlockShape), count, 0);
    std::memcpy(&block->weight, &section[1], sizeof(float));
    block->usesProbeShift = static_cast<int32_t>(section[2]);
    const uint32_t* words = section + 3;
    for (int32_t i = 0; i < count; ++i, words += kRecordWords)
    {
        const auto* const cell = reinterpret_cast<const int32_t*>(words);
        const auto* const values = reinterpret_cast<const float*>(words);
        auto* const shape = static_cast<VehicleBlockShape*>(InlineArray_Push(&block->shapes));
        shape->kind = words[8];
        shape->underwaterWeight = params->hasFixedUnderwaterWeight ? kFixedUnderwaterWeight : values[9];
        shape->unk0C = values[10];
        shape->cell = PackedGridPos_Make(cell[0], cell[1], cell[2]);
        shape->rotation = kBlockTurns[words[3]];
        shape->unk30 = Vec4{values[4], values[5], values[6], 0.0f};
        shape->usesProbeShift = static_cast<int32_t>(words[7]);
        float density = 0.0f;
        int32_t materials = 0;
        for (uint32_t m = 0; m < 4; ++m)
        {
            if (!g_blockMaterialDensitiesRead)
                ReadMaterialDensities();
            if (const uint32_t material = words[11 + m])
            {
                density += g_blockMaterialDensities[material] * kDensityScale;
                ++materials;
            }
        }
        if (materials > 0)
            shape->density = density / static_cast<float>(materials);
        const int32_t faces = ProbeShape_GetFaceCount(shape->kind);
        for (int32_t f = 0; f < faces; ++f)
        {
            const float* const face = values + 15 + 6 * f;
            ProbeFaceParams& out = shape->faces[f];
            out.flags = 0;
            out.unk04 = params->hasFixedUnderwaterWeight ? 0.0f : face[0];
            out.areaScale = face[1];
            out.dragCoefficient = face[2];
            const Vec4 normal{face[3], face[4], face[5], 0.0f};
            const float length = Length3(normal);
            const Vec4 unit = length <= kShort ? kZero : Scale(Point(normal), 1.0f / length);
            out.airLift = unit;
            out.waterLift = unit;
            shape->faceDirections[f] = unit;
            shape->secondFaceDirections[f] = unit;
        }
    }
}

// 0x8260DFF0. The block's box and cells, from its asset's section 1.
void vehicleBlock_InitCells(VehicleBlock* block, const uint32_t* asset)
{
    block->turn = 0;
    const auto* const section = reinterpret_cast<const int32_t*>(CellsAsset_GetSection(asset, 1));
    if (!section)
        return;
    const int32_t* const min = section + 1;
    const int32_t* const max = section + 4;
    block->boxMin = PackedGridPos_Make(min[0], min[1], min[2]);
    block->boxMax = PackedGridPos_Make(max[0], max[1], max[2]);
    block->boxCentre = Scale(PackedGridPos_GetSumVector(&block->boxMax, &block->boxMin), 0.5f);
    InlineArray_Init(&block->cellList, sizeof(uint32_t), section[0], 0);
    const int32_t* cell = section + 10;
    for (int32_t i = 0; i < section[0]; ++i, cell += 3)
        *static_cast<uint32_t*>(InlineArray_Push(&block->cellList)) = PackedGridPos_Make(cell[0], cell[1], cell[2]);
    float reach[3];
    for (int32_t axis = 0; axis < 3; ++axis)
        reach[axis] = std::max(static_cast<float>(max[axis]) + 0.5f, -(static_cast<float>(min[axis]) - 0.5f));
    block->boxReach = Length3(Vec4{reach[0], reach[1], reach[2], 0.0f});
}

// 0x826163F8. The points other blocks join it at, from its asset's section 2.
void vehicleBlock_InitConnectionPoints(VehicleBlock* block, const uint32_t* asset)
{
    struct Record
    {
        int32_t face;
        float position[3]; // 0x04
        int32_t present;   // 0x10
        int32_t value;     // 0x14, its model value
        uint32_t unk18[4];
    };
    const uint32_t* const section = CellsAsset_GetSection(asset, 2);
    InlineArray_Init(&block->pointList, sizeof(VehicleBlockPoint), section ? section[1] : 0, 0);
    if (!section)
        return;
    const auto* const records = reinterpret_cast<const Record*>(section + 5);
    for (int32_t i = 0; i < static_cast<int32_t>(section[0]); ++i)
    {
        const Record& record = records[i];
        if (!record.present)
            continue;
        Vec4 facing;
        VehicleBlockFace_GetDirection(record.face, &facing);
        auto* const point = static_cast<VehicleBlockPoint*>(InlineArray_Push(&block->pointList));
        *point = VehicleBlockPoint{};
        point->position = Vec4{record.position[0], record.position[1], record.position[2], 0.0f};
        point->localPosition = point->position;
        point->facing = Vec3_Normalize(facing);
        point->localFacing = point->facing;
        point->modelValue = record.value;
    }
}

// 0x8260EFC8. Its mass, and the collision shape the Havok asset of its model's id gives.
void vehicleBlock_InitMassAndShape(VehicleBlock* block, const VehicleBlockParams* params)
{
    constexpr uint32_t kHavokAssetType = 5;
    constexpr float kWorldOneMass = 2.0f;
    block->unk124 = nullptr;
    block->meshVertices = nullptr;
    block->meshIndices = nullptr;
    HavokMassProperties& mass = block->massProperties;
    mass.mass = params->mass;
    const auto* const world = reinterpret_cast<const GameWorld*>(Caff_Pointer(params->worldAddress));
    const auto kind = static_cast<int16_t>(block->kind);
    if (world->levelNumber == 1 && (kind == 5 || kind == 44 || kind == 21))
        mass.mass = kWorldOneMass;
    if (block->modelAsset)
    {
        AssetId id = block->modelAsset;
        AssetId_SetType(&id, kHavokAssetType);
        const AssetKey key(id);
        if (FileManager_Contains(&key, 0xFF))
            block->shapeAsset = static_cast<HavokAsset*>(Asset_Get(&id, 1));
    }
    HavokAsset* const asset = block->shapeAsset;
    if (!asset)
        return;
    block->shape = reinterpret_cast<HavokReferencedObject*>(Caff_Pointer(asset->mainObject));
    block->shapeKind = asset->loaderKind;
    switch (block->shapeKind)
    {
    case 1:
    case 2:
        HavokShapesChunk_GetMassProperties(HavokAsset_FindShapesChunk(asset), &mass, mass.mass);
        break;
    case 3:
    {
        const uint8_t* const chunk = HavokChunk(asset, 0);
        const auto* const words = reinterpret_cast<const uint32_t*>(chunk);
        block->meshVertices = Mem_Alloc(16 * words[5]);
        block->meshIndices = Mem_Alloc(4 * words[3]);
        std::memcpy(block->meshIndices, Caff_Pointer(words[2]), 4 * words[3]);
        const auto* const source = reinterpret_cast<const HavokMassProperties*>(chunk + 0x30);
        mass.volume = source->volume;
        mass.centerOfMass = source->centerOfMass;
        mass.inertiaTensor[0].x = source->inertiaTensor[0].x * mass.mass;
        mass.inertiaTensor[1].y = source->inertiaTensor[1].y * mass.mass;
        mass.inertiaTensor[2].z = source->inertiaTensor[2].z * mass.mass;
        break;
    }
    case 4:
        HavokPackfileChunk_GetMassProperties(HavokAsset_FindPackfileChunk(asset), &mass, mass.mass);
        break;
    default:
        break;
    }
}

// 0x825FFAB0
void vehicleBlock_InitAnimation(VehicleBlock* block, const VehicleBlockParams* params)
{
    block->animState = 0;
    block->animMode = 0;
    block->animAsset = nullptr;
    block->keepsAnimAsset = 0;
    block->animPlayer = nullptr;
    block->ownsAnimPlayer = 1;
    block->animation = nullptr;
    block->poseCopiesLeft = 0;
    for (int32_t i = 0; i < kStates; ++i)
    {
        block->stateAnimations[i].animation = params->stateAnimations[i].animation;
        block->stateAnimations[i].heldAsset = params->stateAnimations[i].heldAsset;
    }
    if (block->stateAnimations[0].animation && block->animMode != 3 && !block->holdsAnimState)
        Block_StartState(block, 0);
}

// 0x82617258. Finds the model's points of kinds 17 and 18 for who sits in the block; the second kind goes in pairs.
void vehicleBlock_InitSeatPoints(VehicleBlock* block, const VehicleBlockParams* params)
{
    constexpr uint32_t kPointSize = 68;
    constexpr int32_t kPointsSlot = 9;
    constexpr uint16_t kSeatPoint = 17;
    constexpr uint16_t kPairPoint = 18;
    const ModelAsset* const model = block->model ? block->model->asset : nullptr;
    const void* const list =
        model ? reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->parts))->chunks[kPointsSlot] : nullptr;
    if (list)
    {
        const uint8_t* const begin = static_cast<const uint8_t*>(list) + sizeof(uint32_t);
        const uint8_t* const end = begin + kPointSize * *static_cast<const uint32_t*>(list);
        const auto find = [end](const uint8_t* point, uint16_t kind) -> const uint8_t* {
            for (; point < end; point += kPointSize)
            {
                if (*reinterpret_cast<const uint16_t*>(point) == kind)
                    return point;
            }
            return nullptr;
        };
        block->firstPoint = reinterpret_cast<const ModelNode*>(find(begin, kSeatPoint));
        const uint8_t* const second = find(begin, kPairPoint);
        block->secondPoint = reinterpret_cast<const ModelNode*>(second);
        if (second)
        {
            block->thirdPoint = reinterpret_cast<const ModelNode*>(find(second + kPointSize, kPairPoint));
            if (block->thirdPoint)
            {
                block->secondKind = 2;
                block->thirdKind = 2;
            }
            else
            {
                block->secondPoint = nullptr;
            }
        }
    }
    block->ejectsRider = 0;
    block->firstKind = params->placeKind;
    block->unk33C = 0.0f;
}

// 0x82609ED0
void vehicleBlock_Destroy(Object* object)
{
    auto* const block = static_cast<VehicleBlock*>(object);
    LevelScript_ReleaseBlock(block);
    LevelScript* const script = Level_CurrentScript();
    if (script && script->isReplay)
        ReplayObjects_DestroyForObject(script, block);
    if (block->animAsset && !block->keepsAnimAsset)
        Asset_Release(block->animAsset);
    block->animAsset = nullptr;
    if (block->animPlayer)
    {
        delete block->animPlayer;
        block->animPlayer = nullptr;
        block->animation = nullptr;
    }
    block->shape = nullptr;
    if (block->meshVertices)
    {
        Mem_Free(block->meshVertices);
        block->meshVertices = nullptr;
    }
    if (block->meshIndices)
    {
        Mem_Free(block->meshIndices);
        block->meshIndices = nullptr;
    }
    if (block->unk124)
    {
        HavokReferencedObject_RemoveReference(block->unk124);
        block->unk124 = nullptr;
    }
    if (block->shapeAsset)
        Asset_Release(block->shapeAsset);
    for (VehicleBlockPoint* point = block->points; point < block->pointsEnd; ++point)
    {
        if (point->queuedEffect)
        {
            Mem_Free(point->queuedEffect);
            point->queuedEffect = nullptr;
        }
        if (point->effect)
        {
            EffectManager_RemoveEffect(point->effect->system->manager, point->effect);
            point->effect = nullptr;
        }
    }
    InlineArray_Free(&block->pointList);
    InlineArray_Free(&block->cellList);
    if (block->shapes.data)
        InlineArray_Free(&block->shapes);
    Mem_Free(block->soundSlots);
    block->soundSlots = nullptr;
    if (block->lastVehicle)
    {
        Vehicle_RemovePendingBlock(block->lastVehicle, block);
        block->lastVehicle = nullptr;
    }
    if (block->model)
    {
        DelayedRelease_Free(block->model);
        block->model = nullptr;
    }
}

// 0x821E3290
void vehicleBlock_HandleMessage(Object* object, void* message)
{
    auto* const block = static_cast<VehicleBlock*>(object);
    Entity* const vehicle = block->vehicle;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kBlockMsgAvatarFindDamageType:
        static_cast<BlockMessageFindDamageType*>(message)->damageType = block->ownDamageType;
        break;
    case kObjMsgAvatarGetDrawIndicator:
    {
        auto* const answer = static_cast<BlockMessageDrawIndicator*>(message);
        if (vehicle && (vehicle->isPickedUp || vehicle->editorCount > 0))
            answer->drawsArrow = 0;
        answer->position = vehicle ? block->transform.r[3] : kZero;
        break;
    }
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        for (VehicleBlockPoint* point = block->points; point < block->pointsEnd; ++point)
        {
            if (point->matchedBlock && point->matchedBlock->vehicle == removed)
                ClearJoinedPoint(point);
        }
        break;
    }
    case kObjMsgObjectGetPosition:
        static_cast<WorldMessagePosition*>(message)->position = vehicle ? block->transform.r[3] : kZero;
        break;
    case kObjMsgObjectGetInteractState:
        static_cast<WorldMessageInteractState*>(message)->state =
            std::none_of(block->points, block->pointsEnd, [](const VehicleBlockPoint& point) { return point.joinedBlock; });
        break;
    case kObjMsgBanjoGeneralFindParentFromChildOffset:
    {
        auto* const answer = static_cast<WorldMessageFindParentFromChildOffset*>(message);
        answer->parent = vehicle;
        answer->point = Add(block->localTransform.r[3], Quat_Rotate(kBlockTurns[block->turn], answer->offset));
        break;
    }
    case kBlockMsgVehicleBlockCollision:
        vehicleBlock_PlayAnimState(block, static_cast<const BlockMessageCollision*>(message)->animationIndex + 4, 0);
        break;
    case kObjMsgBanjoVehicleBlockSceneIdBlockRemoved:
    {
        const void* const removed = static_cast<const WorldMessageObject*>(message)->object;
        for (VehicleBlockPoint* point = block->points; point < block->pointsEnd; ++point)
        {
            if (point->matchedBlock && point->matchedBlock == removed)
                ClearJoinedPoint(point);
        }
        break;
    }
    default:
        break;
    }
}

// 0x826078D8
MultiplayerObject* vehicleBlock_CreateNetObject(MultiplayerSession* party)
{
    return VehicleBlockNetObject_New(party);
}

// 0x82618850. Puts the block in the vehicle's grid, its entries, its spotlights and the first free usedBlockIds bit.
int32_t vehicleBlock_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                           uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kHasButton = 0x4;
    constexpr uint32_t kHasSeat = 0x8;
    flags = block->hasButton ? flags | kHasButton : flags & ~kHasButton;
    if (block->firstPoint)
    {
        flags |= kHasSeat;
        ++vehicle->seatCount;
    }
    else
    {
        flags &= ~kHasSeat;
    }
    block->cell = position;
    block->turn = static_cast<uint32_t>(rotation);
    vehicle->blockGrid.centreIsStale = 1;
    if (!VehicleBlockGrid_PlaceBlock(&vehicle->blockGrid, block, &position, shift))
        return 0;
    vehicle->blockGrid.sizesAreStale = 1;
    if (block->lastVehicle)
    {
        Vehicle_RemovePendingBlock(block->lastVehicle, block);
        block->lastVehicle = nullptr;
    }
    block->vehicle = vehicle;
    auto* const entry = static_cast<VehicleBlockEntry*>(InlineArray_Push(&vehicle->blockList));
    entry->block = block;
    entry->flags = flags;
    if (const ModelInstance* const model = block->model)
    {
        for (uint32_t i = 0; i < model->effects.effectCount; ++i)
        {
            if (Effect* const effect = model->effects.effects[i])
                effect->vehicle = vehicle;
        }
    }
    uint32_t id = 0;
    while (id < kSlotCount && (vehicle->usedBlockIds[id >> 3] & (0x80 >> (id & 7))))
        ++id;
    if (id < kSlotCount)
        vehicle->usedBlockIds[id >> 3] |= static_cast<uint8_t>(0x80 >> (id & 7));
    else
        id = 0;
    block->id = static_cast<int32_t>(id);
    if (vehicle->world)
        Vehicle_RebuildSpotlight(Vehicle_AddBlockSpotlights(vehicle, block), vehicle->world);
    const int32_t shapes = block->shapes.count;
    vehicle->probeEntryCapacity += shapes;
    vehicle->probeFaceCapacity += 6 * shapes;
    vehicle->probeListCapacity += shapes;
    return 1;
}

// 0x825EBFE8. Gives the block its cells unless one is taken, moving the others first so none lies below zero.
int32_t VehicleBlockGrid_PlaceBlock(VehicleBlockGrid* grid, VehicleBlock* block, uint32_t* position,
                                  uint32_t* shift)
{
    CellContext context{grid, block};
    const Vec4& turn = kBlockTurns[block->turn];
    if (!vehicleBlock_VisitCells(block, *position, VehicleBlockGrid_VisitIsCellFree, &context, turn))
        return 0;
    uint32_t min, max;
    vehicleBlock_GetTurnedBox(block, *position, &min, &max, &turn);
    uint32_t low = 0;
    PackedGridPos_Min(&low, &low, &min);
    PackedGridPos_Min(&low, &low, &max);
    const uint32_t delta = PackedGridPos_Sub(0, low);
    if (delta)
    {
        const uint32_t moved = PackedGridPos_Add(block->cell, delta);
        VehicleBlockGrid_ShiftBlocksAndRebuild(grid, &delta);
        block->cell = moved;
    }
    if (shift)
        *shift = delta;
    vehicleBlock_VisitCells(block, PackedGridPos_Add(*position, delta), VehicleBlockGrid_VisitSetCell, &context,
                               turn);
    return 1;
}

// 0x825EC360
int32_t VehicleBlockGrid_VisitIsCellFree(const uint32_t* cell, void* context)
{
    const VehicleBlock* const there =
        VehicleBlockGrid_GetCell(static_cast<const CellContext*>(context)->grid, cell);
    return !there || (there->flags & 0x40);
}

// 0x825EC3A8
int32_t VehicleBlockGrid_VisitClearCell(const uint32_t* cell, void* context)
{
    VehicleBlockGrid* const grid = static_cast<const CellContext*>(context)->grid;
    VehicleBlock*& slot = grid->cells[PackedGridPos_Z(grid->size) * PackedGridPos_X(*cell) +
                                              PackedGridPos_Y(*cell) * grid->layerSize + PackedGridPos_Z(*cell)];
    const bool had = slot != nullptr;
    slot = nullptr;
    return had;
}

// 0x8260E5B8. The two corners of the block's box turned and moved; the turn can swap which is the lower.
void vehicleBlock_GetTurnedBox(const VehicleBlock* block, uint32_t position, uint32_t* min,
                                        uint32_t* max, const Vec4* rotation)
{
    PackedGridPos_Rotate(min, rotation, &block->boxMin);
    PackedGridPos_Rotate(max, rotation, &block->boxMax);
    *min = PackedGridPos_Add(*min, position);
    *max = PackedGridPos_Add(*max, position);
}

// 0x825EB760
int32_t VehicleBlockGrid_GetMaxSize(VehicleBlockGrid* grid)
{
    if (grid->sizesAreStale)
        VehicleBlockGrid_UpdateBounds(grid);
    return std::max({grid->sizeX, grid->sizeY, grid->sizeZ});
}

// 0x825EE338. Takes the block off the vehicle's pendingBlocks; the element moved onto a removed one isn't looked at.
void Vehicle_RemovePendingBlock(Entity* vehicle, VehicleBlock* block)
{
    auto** element = reinterpret_cast<VehicleBlock**>(vehicle->pendingBlocks->begin);
    auto** const end = reinterpret_cast<VehicleBlock**>(vehicle->pendingBlocks->end);
    for (; element < end; ++element)
    {
        if (*element == block)
            Array_RemoveElement(vehicle->pendingBlocks, element);
    }
}

// 0x82623018
void vehicleBlock_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    vehicleBlock_MatchJoinedPoints(block);
    if (block->attachedEffect)
    {
        if (world->effectManager)
            Effect_Deactivate(block->attachedEffect);
        block->attachedEffect = nullptr;
    }
    Vehicle_RemoveBlockSpotlights(vehicle, block);
    for (uint8_t& flags : block->editorFlags)
        flags &= 0x1F;
    block->leftVehicleAt = block->transform.r[3];
    CellContext context{&vehicle->blockGrid, block};
    vehicleBlock_VisitOwnCells(block, VehicleBlockGrid_VisitClearCell, &context);
    vehicle->blockGrid.sizesAreStale = 1;
    vehicle->blockGrid.centreIsStale = 1;
    block->vehicle = nullptr;
    block->lastVehicle = vehicle;
    *static_cast<VehicleBlock**>(Array_Push(&vehicle->pendingBlocks)) = block;
    if (block->firstPoint)
        --vehicle->seatCount;
    for (VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        if (entry->block == block)
        {
            InlineArray_RemoveUnordered(&vehicle->blockList, entry);
            break;
        }
    }
    const auto id = static_cast<uint32_t>(block->id);
    if (id < kSlotCount)
        vehicle->usedBlockIds[id >> 3] &= static_cast<uint8_t>(~(0x80 >> (id & 7)));
}

// 0x82212A48
void vehicleBlock_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    vehicleBlock_UpdateAnimation(block, dt);
    vehicleBlock_UpdateHealth(block, vehicle, dt);
    vehicleBlock_UpdateModel(block, vehicle, dt);
    if (block->empSmoke)
    {
        if (vehicle->vehicleFlags & 1)
        {
            block->empSmoke->placedPosition = block->transform.r[3];
        }
        else if (vehicle->world->effectManager)
        {
            block->empSmoke->isActive = 0;
            EffectManager_RemoveEffect(vehicle->world->effectManager, block->empSmoke);
            block->empSmoke = nullptr;
        }
    }
    if (block->netObject)
        VehicleBlockNetObject_SyncFields(static_cast<VehicleBlockNetObject*>(block->netObject));
}

// 0x82212090. A block left alone long enough gets its health back; any change sets its damage stage.
void vehicleBlock_UpdateHealth(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr int32_t kHealthPerSecond = 3; // in "vehicleBlockGlobals"
    if (Block_IsLocal(block) && !vehicle->neverRecovers)
    {
        block->healDelay = std::max(block->healDelay - dt, 0.0f);
        if (block->healDelay == 0.0f && block->healthShare < 1.0f)
        {
            const float rate = vehicle->world->level->vehicleParams.blockGlobals[kHealthPerSecond];
            block->healthChanged = 1;
            block->health = std::min(rate * dt + block->health, block->maxHealth);
        }
    }
    if (block->flashTime > 0.0f)
        block->flashTime = std::max(block->flashTime - dt, 0.0f);
    if (!block->healthChanged)
        return;
    uint32_t stage = 0;
    if (block->maxHealth >= kLeastHealth)
    {
        const VehicleDamageStage* const stages = block->vehicle->world->level->vehicleParams.damageStages;
        block->healthShare = block->health / block->maxHealth;
        while (stage < kDamageStages && block->healthShare < stages[stage].healthPercent * kPercent)
            ++stage;
    }
    else
    {
        block->healthShare = 1.0f;
    }
    block->damageStage = stage;
    vehicleBlock_RecordDamageStage(block);
    block->healthChanged = 0;
}

// 0x82212428. Steps the block's animation, then moves on from a state whose animation or wait is over.
void vehicleBlock_UpdateAnimation(VehicleBlock* block, float dt)
{
    constexpr int32_t kPoseCopies = 3;
    if (block->animPlayer)
    {
        const GameWorld* const world = block->vehicle->world;
        const ModelInstance* const model = block->model;
        if (block->animation)
        {
            AnimPlayer_Step(block->animPlayer, dt);
            AnimPlayer_ComputePose(block->animPlayer);
            block->poseCopiesLeft = kPoseCopies;
        }
        else if (block->poseCopiesLeft > 0)
        {
            EntityBones* const to = BoneSlot(model, world->frameIndex);
            EntityBones* const from = BoneSlot(model, world->lastFrameIndex);
            if (SlotBones(to) && SlotBones(from))
                std::memcpy(SlotBones(to), SlotBones(from), to->boneCount * sizeof(Matrix44));
            --block->poseCopiesLeft;
        }
        if (Pose_BoneCount(block->animPlayer->pose))
            AnimPlayer_ApplyToModel(block->animPlayer, SlotBones(BoneSlot(model, world->frameIndex)));
        if (block->animAsset && block->animation)
            AnimEvents_Fire(block->animation, 0, static_cast<const AnimMixEvent*>(block->animAsset), BlockAnimEventCallback,
                            block);
    }
    else if (block->animStateTimeLeft != 0.0f)
    {
        block->animStateTimeLeft = std::max(block->animStateTimeLeft - dt, 0.0f);
    }
    if (block->holdsAnimState || block->animMode == 3 || block->animMode == 2)
        return;
    int32_t next = 0;
    if (block->animState == 1)
        next = 2;
    else if (block->animState > 3 && block->animState < kStates)
        next = block->vehicle && Vehicle_CountRiders(block->vehicle, 2) ? 2 : 0;
    else if (block->animState != 3)
        return;
    if (block->animPlayer ? block->animation && !Animation_IsFinished(block->animation) : block->animStateTimeLeft != 0.0f)
        return;
    Block_StartState(block, next);
}

// 0x82212B40. Steps the model, except on the block types hidden while g_isOnline is set.
void vehicleBlock_UpdateModel(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr int32_t kHiddenTypes[] = {276, 288, 277, 299, 296}; // Towbar, Specospy, Vacomatic, Detacher, SelfDestruct
    block->drawFlags &= 0xE7;
    VehicleBlockGrid* const grid = &vehicle->blockGrid;
    if (grid->sizesAreStale)
        VehicleBlockGrid_UpdateBounds(grid);
    if (grid->centreIsStale)
        VehicleBlockGrid_UpdateWeightedCentroid(grid);
    if (g_isOnline && std::count(std::begin(kHiddenTypes), std::end(kHiddenTypes), block->type))
        block->drawFlags |= kModelHidden;
    if (block->model && !(block->drawFlags & kModelHidden))
    {
        const Matrix44 transform = block->transform;
        ModelInstance_Update(block->model, &transform, static_cast<int32_t>(vehicle->world->frameIndex), dt);
    }
}

// 0x82616890. Sends or takes the block's net fields, its fired pair and the way it's aimed.
void VehicleBlockNetObject_SyncFields(VehicleBlockNetObject* net)
{
    constexpr int32_t kPairSecond = 4;
    auto* const block = static_cast<VehicleBlock*>(net->linkedObject);
    if (!block)
        return;
    auto* const fields = static_cast<VehicleBlockNetFields*>(net->fields);
    if (NetObj_IsLocal(net))
        NetField_SetUIntInRange(&fields->flags, block->typeBits);
    else
        block->typeBits = static_cast<uint32_t>(fields->flags.GetLocalValue());

    Entity* const vehicle = block->vehicle;
    const auto* const table = static_cast<const VehicleBlockTable*>(block->objectClass);
    if (NetObj_IsLocal(net) && vehicle && table->fillNetPair && table->sendsNetPair && table->sendsNetPair(block))
    {
        int32_t pair[2] = {0, 0};
        table->fillNetPair(block, vehicle, pair);
        NetField_SetUIntInRange(&fields->blockState, static_cast<uint32_t>(pair[1] ? pair[0] | kPairSecond : pair[0]));
    }
    if (!net->aimNetObject && net->aimHasNetObject)
        VehicleBlockNetObject_FindAimNetObject(net);
    if (VehicleBlockWeaponNetObjControls* const aim = net->aimNetObject)
    {
        if (net->tellsLinks && !aim->tellsLinks)
            NetObj_SendCreateToAll(aim);
        if (aim->blockNetObject)
            VehicleBlockWeaponNetObjControls_SyncAim(aim);
    }
    if (NetObj_IsLocal(net) && vehicle && !net->tellsLinks && vehicle->netObject && vehicle->netObject->tellsLinks)
        avatar_SendNetChanges(reinterpret_cast<Entity*>(net->linkedObject));
}

// 0x82617190
uint32_t vehicleBlock_GetReceivedNetState(const VehicleBlock* block)
{
    return block->netObject ? static_cast<uint32_t>(static_cast<VehicleBlockNetFields*>(block->netObject->fields)->blockState.GetLocalValue()) : 0;
}

void Block_TakeNetPair(VehicleBlock* block, Entity* vehicle)
{
    if (Block_IsLocal(block))
        return;
    const auto* const table = static_cast<const VehicleBlockTable*>(block->objectClass);
    int32_t pair[2] = {0, 0};
    table->fillNetPair(block, vehicle, pair);
    const auto received = static_cast<int32_t>(vehicleBlock_GetReceivedNetState(block));
    if (received == pair[0])
        return;
    pair[0] = received;
    table->takeNetPair(block, vehicle, pair);
}

// 0x82628580. Sends the way the block is aimed as a rotation, or aims it by the one received.
void VehicleBlockWeaponNetObjControls_SyncAim(VehicleBlockWeaponNetObjControls* aim)
{
    VehicleBlockNetObject* const block = aim->blockNetObject;
    NetField* const field = &static_cast<WeaponControlsNetFields*>(aim->fields)->turretOrientation;
    if (NetObj_IsLocal(aim))
    {
        float angles[3] = {0.0f, 0.0f, 0.0f};
        block->GetAimAngles(&angles[0], &angles[1]);
        const Vec4 rotation = Quat_FromEuler(angles);
        NetField_WriteRotation(field, &rotation);
        return;
    }
    Vec4 rotation;
    NetField_ReadRotation(field, &rotation);
    float angles[3];
    QuaternionToAngles(rotation, angles);
    block->SetAimAngles(angles[0], angles[1]);
}

// 0x8260F230
void vehicleBlock_EnterWorld(VehicleBlock* block, Entity* vehicle, GameWorld*)
{
    vehicleBlock_AddProbeShapes(block, vehicle);
    vehicle->blockHealthTotal += block->maxHealth;
    block->flags &= ~0x2000u;
}

// 0x8260F3A8. Adds the block's density shapes to the vehicle's probe, its mass spread over what they fill.
void vehicleBlock_AddProbeShapes(VehicleBlock* block, Entity* vehicle)
{
    RigidBodyProbe* const probe = vehicle->probe;
    const Vec4& turn = kBlockTurns[block->turn];
    const uint32_t position = block->cell;
    block->probeShift = 0;
    if (block->usesProbeShift)
        block->probeShift = probe->nextGroup++;
    vehicle->blockWeight += block->weight;
    const float density =
        vehicle->blockWeight <= 0.0f ? kEmptyDensity : block->massProperties.mass / vehicle->blockWeight;
    for (const auto* shape = InlineArray_Begin<VehicleBlockShape>(block->shapes);
         shape < InlineArray_End<VehicleBlockShape>(block->shapes); ++shape)
    {
        uint32_t cell = shape->cell;
        PackedGridPos_Rotate(&cell, &turn, &cell);
        cell = PackedGridPos_Add(cell, position);
        Vec4 centre;
        VehicleBlockGrid_GridPosToCentroidSpace(&vehicle->blockGrid, &cell, &centre);
        const Vec4 rotation = Quat_Multiply(turn, shape->rotation);
        Matrix44 transform{};
        hkRotation_setFromQuaternion(&transform, &rotation);
        probe->AddShape(0, static_cast<int16_t>(block->id), shape->kind, shape->usesProbeShift ? block->probeShift : 0, &centre,
                   &transform, density, shape->underwaterWeight, shape->unk0C, shape->faces,
                   static_cast<int32_t>((block->flags >> 28) & 1));
    }
}

// 0x82614B68
void vehicleBlock_LeaveWorld(VehicleBlock* block, Entity* vehicle, GameWorld*)
{
    vehicle->blockWeight = std::max(vehicle->blockWeight - block->weight, 0.0f);
}

// 0x82600A20
void vehicleBlock_AddShapes(VehicleBlock* block, Entity* vehicle)
{
    vehicleBlock_UpdateLocalTransform(vehicle, block);
    vehicleBlock_PlacePoints(block);
    for (VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd && entry->block != block; ++entry)
        vehicleBlock_JoinNearbyPoints(entry->block, block);
    vehicleBlock_AddCollisionShapes(block, vehicle);
    VehicleMassParts& elements = vehicle->massParts;
    if (elements.elementCount == (elements.capacityAndFlags & 0x3FFFFFFF))
        hkArrayUtil__reserveMore(&elements, sizeof(HavokMassElement));
    elements.elements[elements.elementCount++] = HavokMassElement{block->massProperties, block->shapeTransform};
    if (vehicle->world)
        *static_cast<VehicleBlock**>(InlineArray_Push(&vehicle->world->level->vehicleBlocks)) = block;
}

// 0x82600B50. A list's children go in one by one; a model value can leave a kind 2 shape's part out of its filter.
void vehicleBlock_AddCollisionShapes(VehicleBlock* block, Entity* vehicle)
{
    HavokReferencedObject* const shape = block->shape;
    if (!shape)
        return;
    const Matrix44 transform = block->localTransform;
    Transform_CopyInSetHomogeneousW(&block->shapeTransform, &transform);
    alignas(16) uint8_t buffer[512];
    if (block->shapeKind == 1 || block->shapeKind == 4)
    {
        if (HavokShape_Type(shape) == kListShape)
        {
            const void* const container = HavokShape_Container(shape);
            for (uint32_t key = HavokShape_FirstKey(shape); key != kNoShapeKey; key = HavokShape_NextKey(shape, key))
            {
                void* const memory = AllocShape();
                const void* const child = HavokShapeContainer_ChildShape(container, key, buffer);
                PushShape(block, vehicle, hkpConvexTransformShape_ctor(memory, child, &block->shapeTransform));
            }
        }
        else if (block->ignoresTurn)
        {
            PushShape(block, vehicle, hkpConvexTranslateShape_ctor(AllocShape(), shape, &block->shapeTransform.r[3]));
        }
        else
        {
            PushShape(block, vehicle, hkpConvexTransformShape_ctor(AllocShape(), shape, &block->shapeTransform));
        }
        return;
    }
    if (block->shapeKind != 2)
        return;
    block->shapeModelValues = block->model->objectValues;
    block->firstShapeIndex = vehicle->newShapes.count;
    const void* const container = HavokShape_Container(shape);
    const BlockShapeRecord* records = nullptr;
    if (block->shapeAsset)
        records = reinterpret_cast<const BlockShapeRecord*>(Caff_Pointer(HavokAsset_FindShapesChunk(block->shapeAsset)->blockShapes));
    uint32_t index = 0;
    for (uint32_t key = HavokShape_FirstKey(shape); key != kNoShapeKey; key = HavokShape_NextKey(shape, key), ++index)
    {
        void* const memory = AllocShape();
        const void* const child = HavokShapeContainer_ChildShape(container, key, buffer);
        PushShape(block, vehicle, hkpConvexTransformShape_ctor(memory, child, &block->shapeTransform));
        if (!records || records[index].modelValueCount <= 0)
            continue;
        const uint32_t value = records[index].modelValueIndex & 0xFF;
        const uint32_t current = (block->shapeModelValues.firstSlotValues[value >> 1] >> ((value & 1) * 4)) & 0xF;
        InlineArray_End<int32_t>(vehicle->newShapeFlags)[-1] = records[index].modelValue == current;
    }
}

// 0x8261B7A0
void vehicleBlock_RemovePhysics(VehicleBlock* block, Entity* vehicle)
{
    if (!vehicle->world)
        return;
    InlineArray& blocks = vehicle->world->level->vehicleBlocks;
    for (auto** it = InlineArray_Begin<VehicleBlock*>(blocks); it < InlineArray_End<VehicleBlock*>(blocks);
         ++it)
    {
        if (*it == block)
        {
            InlineArray_RemoveUnordered(&blocks, it);
            return;
        }
    }
}

// 0x82617418
void vehicleBlock_OnDriverEntered(VehicleBlock* block, Entity*)
{
    if (!Block_StateLocked(block))
        Block_StartState(block, 1);
}

// 0x82622FB0
void vehicleBlock_OnDriverLeft(VehicleBlock* block, Entity* vehicle)
{
    vehicleBlock_StartOffState(block);
    if (vehicle->world && block->attachedEffect)
    {
        if (vehicle->world->effectManager)
            Effect_Deactivate(block->attachedEffect);
        block->attachedEffect = nullptr;
    }
}

// 0x825FFC18
void vehicleBlock_StartOffState(VehicleBlock* block)
{
    if (Block_StateLocked(block))
        block->animStateTimeLeft = kStateSeconds;
    else
        Block_StartState(block, 3);
}

// 0x825FEFD8
int32_t vehicleBlockAircushion_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                   uint32_t* shift, uint32_t flags)
{
    return vehicleBlock_AttachToVehicle(block, vehicle, position, rotation, shift, flags | 0x41003) != 0;
}

// 0x826009E8
int32_t VehicleBlockArmour_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                            int32_t rotation, uint32_t* shift, uint32_t flags)
{
    return vehicleBlock_AttachToVehicle(block, vehicle, position, rotation, shift, flags | 0x200001) != 0;
}

// 0x82600F50
int32_t vehicleBlock_AttachWithUpdates(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                            int32_t rotation, uint32_t* shift, uint32_t flags)
{
    return vehicleBlock_AttachToVehicle(block, vehicle, position, rotation, shift, flags | 1) != 0;
}

// 0x826002F8. The Xbox hands its third argument on to a register nothing reads.
bool vehicleBlock_PlayAnimState(VehicleBlock* block, int32_t state, int32_t)
{
    if (!block->stateAnimations[state].animation || Block_StateLocked(block))
        return false;
    Block_StartState(block, state);
    return true;
}

// 0x8260AD18
int32_t vehicleBlock_Unpaint(VehicleBlock* block, int32_t effect)
{
    int32_t result = 0;
    if ((block->drawFlags & kPainted) && effect)
    {
        GameWorld* const world = block->vehicle->world;
        AssetId id;
        NamedAssets_Find("unpaint_effect", &id);
        Vec4 position = block->transform.r[3];
        position.y -= 0.5f;
        World_SpawnEffect(world, &id, &position, 0.5f, &kUp, reinterpret_cast<const AssetId*>(&block->colour), nullptr,
                          nullptr);
        result = 1;
    }
    block->colour = block->assetColour;
    block->drawFlags &= static_cast<uint8_t>(~kPainted);
    Color_UnpackArgb(block->colour, block->unpackedColour);
    return result;
}

// 0x8260AE08
void vehicleBlock_SetPaintColour(VehicleBlock* block, const uint32_t* colour, int32_t effect)
{
    block->colour = *colour;
    block->drawFlags =
        static_cast<uint8_t>((block->drawFlags & ~kPainted) | (block->assetColour != *colour ? kPainted : 0));
    Color_UnpackArgb(block->colour, block->unpackedColour);
    if (!effect)
        return;
    GameWorld* const world = block->vehicle->world;
    AssetId id;
    NamedAssets_Find("paint_effect", &id);
    const Vec4 position = block->transform.r[3];
    World_SpawnEffect(world, &id, &position, 0.5f, &kUp, reinterpret_cast<const AssetId*>(colour), nullptr, nullptr);
}

// 0x8260DEE0
void vehicleBlock_SpawnEMPSmoke(VehicleBlock* block, GameWorld* world)
{
    if (block->empSmoke || !world->effectManager)
        return;
    AssetId id;
    NamedAssets_Find("fxEMPDisabledVehicleSmoke", &id);
    EffectSpawnBlock params{};
    params.position = block->transform.r[3];
    params.axis = kUp;
    params.placedPosition = params.position;
    params.placedAxis = kUp;
    params.placementFlags[0] = 1;
    params.boneIndex = 0xFFFFFFFFu;
    params.marker = kEffectSpawnMarker;
    block->empSmoke = Effect_Spawn(world->effectManager, &id, &params, true, 0, nullptr, world->clock.time, -1.0f, nullptr,
                                 nullptr);
}

// 0x8261C7C8
void vehicleBlock_PlaySoundInSlot(VehicleBlock* block, const uint32_t* cue, const Vec4* position, int32_t unk,
                                  int32_t* slot)
{
    if (!cue || !*cue || block->vehicle->cutscene)
        return;
    GameWorld* const world = block->vehicle->world;
    const int32_t index = vehicleBlock_AllocSoundSlot(block);
    VehicleBlockSoundSlot* const sound = Block_SoundSlot(block, index);
    AudioEmitter_PlayCue(&world->audioWorkspace, &sound->emitter, cue, nullptr, unk ? 4 : 0, position, nullptr, 1.0f);
    sound->isTaken = 1;
    *slot = index;
}

// 0x8261C888
int32_t vehicleBlock_ReleaseSoundSlot(VehicleBlock* block, int32_t* slot)
{
    VehicleBlockSoundSlot* const sound = Block_SoundSlot(block, *slot);
    sound->isTaken = 0;
    AudioEmitter_Release(&sound->emitter, true, 0);
    *slot = -1;
    return 1;
}

// 0x8261C8E8. The first free slot, or a new one.
int32_t vehicleBlock_AllocSoundSlot(VehicleBlock* block)
{
    const auto count = static_cast<int32_t>(Array_Count(block->soundSlots));
    for (int32_t i = 0; i < count; ++i)
    {
        if (!Block_SoundSlot(block, i)->isTaken)
            return i;
    }
    auto* const made = static_cast<VehicleBlockSoundSlot*>(Array_Push(&block->soundSlots));
    if (!made)
        return -1;
    *made = VehicleBlockSoundSlot{{nullptr, 0xFFFFFFFFu, -1}, 0};
    return count;
}
