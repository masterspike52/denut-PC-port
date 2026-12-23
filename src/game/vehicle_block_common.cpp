#include "game/vehicle_block_common.h"

#include <cmath>

#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "game/anim_player.h"
#include "game/asset_handlers.h"
#include "game/entity_mind_drive.h"
#include "game/input.h"
#include "game/level_shapes.h"
#include "game/object_grid.h"
#include "game/objects.h"
#include "game/profiles.h"
#include "game/replay_recorder.h"
#include "game/script_conditions.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_spawn.h"
#include "game/worlds.h"

using namespace BlockMath;

namespace
{
constexpr int32_t kBoneRoles = 6; // model chunks
constexpr int32_t kPoints = 9;
constexpr uint16_t kNoParent = 0xFFFF;
constexpr uint32_t kNoBone = 0xFF;

// What Avatar_SendMessageIfAabbOverlaps takes, 48 bytes on the Xbox.
struct BoxMessage
{
    void* message;
    alignas(16) Vec4 min; // 0x10
    Vec4 max;             // 0x20
};

const void* ModelChunk(const VehicleBlock* block, int32_t chunk)
{
    const ModelAsset* const model = block->model ? block->model->asset : nullptr;
    return model ? reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->parts))->chunks[chunk] : nullptr;
}

// The frame with its rows moved by the offset first.
Matrix44 MoveFirst(const float (&offset)[3], float scale, const Matrix44& m)
{
    Matrix44 out = m;
    out.r[3] = TransformPoint(Vec4{offset[0] * scale, offset[1] * scale, offset[2] * scale, 0.0f}, m);
    return out;
}

class ReplayBoneHook final : public AnimBoneHook
{
public:
    // 0x825242E8
    void vf0(const ModelAsset_10_54*, uint32_t bone, void* context, const Matrix44*, const Matrix44*,
             Matrix44* out) const override
    {
        const auto* const block = static_cast<const VehicleBlock*>(context);
        const EntityBones* const bones = Block_Bones(block);
        const SkeletonBone* const node = Common_util_82212020(reinterpret_cast<void**>(block->model), bone);
        if (!bones || !node)
            return;
        Matrix44 frame;
        Class82004438_util_82211A40(&frame, bones, static_cast<int32_t>(bone));
        *out = MoveFirst(node->position, 1.0f, frame);
    }
};
const ReplayBoneHook kReplayHook{};
} // namespace

const uint8_t* Block_BoneRoles(const VehicleBlock* block)
{
    return static_cast<const uint8_t*>(ModelChunk(block, kBoneRoles));
}

const EntityAudioPoint10* Block_FindPoint(const VehicleBlock* block, uint16_t kind)
{
    const void* const list = ModelChunk(block, kPoints);
    if (!list)
        return nullptr;
    const auto* const points =
        reinterpret_cast<const EntityAudioPoint10*>(static_cast<const uint8_t*>(list) + sizeof(uint32_t));
    const int32_t count = *static_cast<const int32_t*>(list);
    for (int32_t i = 0; i < count; ++i)
    {
        if (*reinterpret_cast<const uint16_t*>(points[i].kind) == kind)
            return points + i;
    }
    return nullptr;
}

const EntityAudioPoint10* Block_FindNextPoint(const VehicleBlock* block, const EntityAudioPoint10* point)
{
    const void* const list = ModelChunk(block, kPoints);
    const EntityAudioPoint10* const end =
        reinterpret_cast<const EntityAudioPoint10*>(static_cast<const uint8_t*>(list) + sizeof(uint32_t)) +
        *static_cast<const int32_t*>(list);
    const uint16_t kind = *reinterpret_cast<const uint16_t*>(point->kind);
    while (++point < end)
    {
        if (*reinterpret_cast<const uint16_t*>(point->kind) == kind)
            return point;
    }
    return nullptr;
}

// 0x82253AB0
void vehicleBlockBlower_shared_82253AB0(const EntityAudioPoint10* point, Vec4* out)
{
    const Vec4 axis = Vec3_Normalize(Vec4{point->turnAxis[0], point->turnAxis[1], point->turnAxis[2], 0.0f});
    const float sine = std::sin(point->turnAngle * 0.5f);
    *out = Quat_Normalize(Vec4{axis.x * sine, axis.y * sine, axis.z * sine, std::cos(point->turnAngle * 0.5f)});
}

// 0x82253BB8
void vehicleBlockBlower_util_82253BB8(const EntityAudioPoint10* point, const Matrix44* matrix, const EntityBones* bones,
                                      Vec4* rotation)
{
    Matrix44 frame;
    avatar_util_82253E18(point, matrix, bones, &frame, 1);
    Vec4 turn;
    vehicleBlockBlower_shared_82253AB0(point, &turn);
    *rotation = Quat_Multiply(turn, Quat_Normalize(Quat_FromMatrix(frame)));
}

// 0x822540A8
void vehicleBlockBlower_util_822540A8(const EntityAudioPoint10* point, const Matrix44* matrix, const EntityBones* bones,
                                      Vec4* direction, const Vec4* axis)
{
    Matrix44 frame;
    avatar_util_82253E18(point, matrix, bones, &frame, 0);
    Vec4 turn;
    vehicleBlockBlower_shared_82253AB0(point, &turn);
    const Vec4 rotation = Quat_Multiply(turn, Quat_Normalize(Quat_FromMatrix(frame)));
    *direction = Quat_Rotate(rotation, axis ? *axis : kAxisZ);
}

// 0x822543C8
int32_t vehicleBlockBlower_util(const VehicleBlock* block, uint16_t kind, Vec4* position, Vec4* rotation,
                                Vec4* direction, const Vec4* axis)
{
    if (const EntityAudioPoint10* const point = Block_FindPoint(block, kind))
    {
        const Matrix44 transform = block->localTransform;
        const EntityBones* const bones = Block_Bones(block);
        if (position)
            Common_util_821EE470(point, &transform, bones, position);
        if (rotation)
            vehicleBlockBlower_util_82253BB8(point, &transform, bones, rotation);
        if (direction)
        {
            vehicleBlockBlower_util_822540A8(point, &transform, bones, direction, axis);
            *direction = Vec3_Normalize(*direction);
        }
        return 1;
    }
    const Vec4& turn = kBlockTurns[block->turn];
    if (position)
        *position = kNowhere;
    if (rotation)
        *rotation = turn;
    if (direction)
        *direction = Vec3_Normalize(Quat_Rotate(turn, axis ? *axis : kAxisZ));
    return 0;
}

// 0x8225BCE8
int32_t Common_util_8225BCE8(const Entity* vehicle, const VehicleBlock* block, uint16_t kind, Vec4* position,
                             Vec4* rotation, Vec4* direction, const Vec4* axis)
{
    Vec4 at, turn, way;
    if (!vehicleBlockBlower_util(block, kind, &at, &turn, &way, axis))
        return 0;
    if (position)
        *position = Point(Add(vehicle->position, Quat_Rotate(vehicle->rotation, at)));
    if (rotation)
        *rotation = Quat_Multiply(vehicle->rotation, turn);
    if (direction)
        *direction = Vec3_Normalize(Quat_Rotate(vehicle->rotation, way));
    return 1;
}

// 0x82211B58
void Group82211B58(ModelInstance* model, EntityBones* bones, uint32_t bone, const Vec4& axis, float angle)
{
    Matrix44 frame = g_identityMatrix;
    const SkeletonBone* const node = Common_util_82212020(reinterpret_cast<void**>(model), bone);
    if (node)
    {
        if (node->parent != kNoParent)
            Class82004438_util_82211A40(&frame, bones, node->parent);
        frame = MoveFirst(node->position, 1.0f, frame);
    }
    if (angle != 0.0f)
    {
        Matrix44 turn;
        FallingSquaresEffect_util(&turn, axis, angle);
        frame = Matrix44_Multiply(turn, frame);
    }
    if (node)
        frame = MoveFirst(node->position, -1.0f, frame);
    Common_util_82217308(bones, static_cast<int32_t>(bone), frame);
}

// 0x82211AD0
void Common_util_82211AD0(VehicleBlock* block, uint32_t bone, const Vec4& axis, float angle)
{
    if (Block_IsReplaying())
        return;
    Group82211B58(block->model, Block_Bones(block), bone, axis, angle);
    vehicleBlockWeapon_util(block, bone, 0);
}

// 0x8222BFA8
void Group8222BFA8(ModelInstance* model, EntityBones* bones, uint32_t bone, const Vec4& offset)
{
    Matrix44 frame = g_identityMatrix;
    const SkeletonBone* const node = Common_util_82212020(reinterpret_cast<void**>(model), bone);
    if (node)
    {
        if (node->parent != kNoParent)
            Class82004438_util_82211A40(&frame, bones, node->parent);
        frame = MoveFirst(node->position, 1.0f, frame);
    }
    frame.r[3] = TransformPoint(offset, frame);
    if (node)
        frame = MoveFirst(node->position, -1.0f, frame);
    Common_util_82217308(bones, static_cast<int32_t>(bone), frame);
}

// 0x8222C388
void Common_util_8222C388(VehicleBlock* block, uint32_t bone, const Vec4& offset)
{
    if (Block_IsReplaying())
        return;
    Group8222BFA8(block->model, Block_Bones(block), bone, offset);
    vehicleBlockWeapon_util(block, bone, 0);
}

// 0x825FFE38
void vehicleBlockAccessory_util(VehicleBlock* block, uint32_t bone, const Vec4& scale, const Vec4& rotation)
{
    if (Block_IsReplaying())
        return;
    EntityBones* const bones = Block_Bones(block);
    Matrix44 frame = g_identityMatrix;
    const SkeletonBone* const node = Common_util_82212020(reinterpret_cast<void**>(block->model), bone);
    if (node)
    {
        if (node->parent != kNoParent)
            Class82004438_util_82211A40(&frame, bones, node->parent);
        frame = MoveFirst(node->position, 1.0f, frame);
    }
    Matrix44 turn = Matrix44_RotationQuaternion(rotation);
    turn.r[0] = Scale(turn.r[0], scale.x);
    turn.r[1] = Scale(turn.r[1], scale.y);
    turn.r[2] = Scale(turn.r[2], scale.z);
    frame = Matrix44_Multiply(turn, frame);
    if (node)
        frame = MoveFirst(node->position, -1.0f, frame);
    Common_util_82217308(bones, static_cast<int32_t>(bone), frame);
    vehicleBlockWeapon_util(block, bone, 1);
}

// 0x8221BEA8
void vehicleBlockWeapon_util(VehicleBlock* block, uint32_t bone, uint8_t scaled)
{
    constexpr int32_t kBoneAddedEvent = 73;
    constexpr int32_t kBonePool = 8;
    struct BoneAddedEvent
    {
        uint32_t id;
        uint32_t block; // 0x04, the block's
        uint32_t bone;  // 0x08
        uint8_t scaled; // 0x0C
    };
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay)
        return;
    const ScriptHandle* const owner = ScriptHandles_Find(&script->handles, block, 0);
    if (!owner)
        return;
    void* const key = reinterpret_cast<void*>(static_cast<uintptr_t>((owner->id << 8) + bone));
    ScriptHandle* entry = ScriptHandles_Find(&script->handles, key, 1);
    if (!entry)
    {
        entry = ScriptHandles_Add(&script->handles, key, 1, kBonePool);
        entry->kind8.bone = bone;
        entry->kind8.block = block;
        entry->kind8.givesScale = scaled;
        const BoneAddedEvent event{entry->id, owner->id, bone, scaled};
        script->recorder->vf4(script, kBoneAddedEvent, &event);
    }
    Object_SetByte65(entry->kindId, entry); // the kind's vf16
}

const AnimBoneHook& kAnimBoneHook = kReplayHook; // 0x82D9F0D0

void Block_HookBone(VehicleBlock* block, uint32_t bone, const AnimBoneHook& hook, void* context)
{
    if (bone != kNoBone)
        Common_util_826CA058(block->animPlayer, static_cast<uint16_t>(bone), &hook, context);
}

bool Block_KeepAnimPlayer(VehicleBlock* block)
{
    if (!block->animPlayer)
        block->animPlayer = AnimPlayer_Create(block->model);
    block->ownsAnimPlayer = 0;
    return block->animPlayer != nullptr;
}

void Block_UnhookBone(VehicleBlock* block, uint32_t bone)
{
    if (bone != kNoBone && block->animPlayer->hookCount)
        Common_util_826CA230(block->animPlayer, static_cast<uint16_t>(bone));
}

// 0x825E93B8
bool Common_util_825E93B8(Entity* vehicle, const AssetId* asset)
{
    if (!asset || !*asset || vehicle->rumbleCooldown != 0.0f)
        return false;
    const Entity* const driver = Common_util_82200AA0(vehicle);
    if (!driver || !Common_util_82206CB0(driver) || !Common_util_822012A8(driver))
        return false;
    if (auto* const rumble = static_cast<RumbleAsset*>(Asset_Get(asset, 0)))
    {
        avatar_util_821CB3B0(asset, &vehicle->position, 1.0f, static_cast<uint32_t>(driver->player->padIndex));
        vehicle->rumbleTime += rumble->duration;
        Asset_Release(rumble);
    }
    return true;
}

// 0x82367EF0
int32_t vehicleBlockWeapon_util_82367EF0(const Vec4& axis)
{
    const auto is = [&](float x, float y, float z) { return axis.x == x && axis.y == y && axis.z == z; };
    if (is(1.0f, 0.0f, 0.0f))
        return 4;
    if (is(-1.0f, 0.0f, 0.0f))
        return 5;
    if (is(0.0f, 1.0f, 0.0f))
        return 0;
    if (is(0.0f, -1.0f, 0.0f))
        return 2;
    if (is(0.0f, 0.0f, 1.0f))
        return 1;
    return is(0.0f, 0.0f, -1.0f) ? 3 : -1;
}

// 0x82395240
int32_t Avatar_SendMessageIfAabbOverlaps(void* entry, void* context)
{
    auto* const entity = static_cast<Entity*>(static_cast<ObjectGridEntry*>(entry)->owner);
    const auto* const box = static_cast<const BoxMessage*>(context);
    Vec4 min, max;
    avatar_GetWorldAabb(entity, &min, &max);
    if (Aabb_Overlaps(&min, &max, &box->min, &box->max))
        entity->objectClass->handleMessage(reinterpret_cast<Object*>(entity), box->message);
    return 1;
}

// 0x8220CEB0
void Common_util_helper_8220CEB0(GameWorld* world, void* message, const Vec4* min, const Vec4* max)
{
    constexpr uint32_t kEntityType = 2;
    BoxMessage context{message, *min, *max};
    ObjectGrid* const grid = &world->objectGrid;
    const int32_t slot = Common_util_82230050(grid);
    int32_t minCode, maxCode;
    ObjectGrid_AabbToCellRange(&grid->range, min, max, &minCode, &maxCode);
    ObjectGrid_QueryAabb(grid, min, max, &minCode, &maxCode, kEntityType, Avatar_SendMessageIfAabbOverlaps, slot,
                         &context);
    grid->slotsInUse[slot] = 0;
}

// 0x821DAC60
void Common_util_helper_821DAC60(VehicleBlock* block, const EntityAudioPoint10* point, int32_t kind,
                                 int32_t index, int32_t several, Entity* vehicle, Object* who, int32_t isDriverSeat,
                                 int32_t preferredKinds, int32_t ignoresSight, int32_t anyTurn)
{
    constexpr float kReach = 6.0f;
    BlockMessageVehicleAvailable message{};
    message.type = kBlockMsgVehicleAvailable;
    const Vec4& turn = kBlockTurns[block->turn];
    float angles[3];
    Common_util_82217FD0(vehicle, angles);
    message.localPlacePosition = Point(block->localTransform.r[3]);
    QuaternionToAngles(turn, message.blockAngles);
    message.blockPosition = Add(vehicle->position, Vector3_RotateByEuler(angles, message.localPlacePosition));
    if (point)
        message.localPlacePosition = Add(message.localPlacePosition, Quat_Rotate(turn, Vec4{point->x, point->y, point->z, 0.0f}));
    message.vehicle = vehicle;
    message.block = block;
    message.placeKind = kind;
    message.placeIndex = index;
    message.hasSecondPlace = several;
    message.isDriverSeat = isDriverSeat;
    message.preferredKinds = preferredKinds;
    message.ignoresSight = ignoresSight;
    message.anyTurn = anyTurn;
    if (who)
    {
        who->objectClass->handleMessage(who, &message);
        return;
    }
    Vec4 min, max;
    avatar_GetWorldAabb(vehicle, &min, &max);
    const Vec4 reach{kReach, kReach, kReach, kReach};
    min = Sub(min, reach);
    max = Add(max, reach);
    Common_util_helper_8220CEB0(vehicle->world, &message, &min, &max);
}

// 0x8260F288. The Xbox gathers every overlap first and looks through them after.
bool vehicleBlockWing_util_8260F288(const VehicleBlock* block)
{
    class Collector final : public HavokCdBodyPairCollector
    {
    public:
        explicit Collector(const Entity* own) : vehicle(own) {}
        void vf1(const HavokCdBody*, const HavokCdBody* other) override
        {
            while (const HavokCdBody* const parent = HavokCdBody_Parent(other))
                other = parent;
            void* const body = HavokCollidable_Entity(other);
            if (body && HavokEntity_UserData(body) != vehicle)
                found = true;
        }

        const Entity* vehicle;
        bool found = false;
    };
    if (!block->foldedPhantom || !HavokPhantom_World(block->foldedPhantom) || !block->usesFoldedPhantom)
        return false;
    Collector collector(block->vehicle);
    HavokPhantom_GetPenetrations(block->foldedPhantom, &collector);
    return collector.found;
}

// 0x8260F5C8, also at 0x82274230 as a jump. Only for a block whose shapes go by its model's values.
void Common_util_8260F5C8(VehicleBlock* block, Entity* vehicle, float)
{
    constexpr int32_t kShapesByValue = 2;
    constexpr uint32_t kReplayFilter = 29;
    constexpr uint32_t kBlockFilter = 7;
    constexpr uint32_t kNoFilter = 30;
    block->shapesAreHeld = 0;
    if (block->shapeKind != kShapesByValue)
        return;
    if (block->shapeAsset)
    {
        bool added = false;
        auto* const shapes = static_cast<HavokListShape*>(vehicle->listShape);
        const HavokShapesChunk* const chunk = Common_util_82257208(block->shapeAsset);
        const auto* const records = reinterpret_cast<const BlockShapeRecord*>(Caff_Pointer(chunk->blockShapes));
        for (int32_t i = 0; i < chunk->shapeCount; ++i)
        {
            const BlockShapeRecord& record = records[i];
            if (record.unk00 <= 0)
                continue;
            const uint32_t value = record.modelValueIndex & 0xFF;
            const uint32_t shift = (value & 1) * 4;
            const uint32_t now = (block->model->objectValues.firstSlotValues[value >> 1] >> shift) & 0xF;
            if (((block->shapeModelValues.firstSlotValues[value >> 1] >> shift) & 0xF) == now)
                continue;
            uint32_t filter = kNoFilter;
            if (now == record.modelValue)
            {
                filter = kReplayFilter;
                if (!Block_IsReplaying())
                {
                    if (vehicleBlockWing_util_8260F288(block))
                    {
                        block->shapesAreHeld = 1;
                        continue;
                    }
                    filter = kBlockFilter;
                }
                added = true;
            }
            hkpListShape_setCollisionFilterInfo(shapes, block->firstShapeIndex + i, filter);
        }
        if (added)
        {
            hkpListShape_recalcAabbExtents(shapes);
            hkpWorld_UpdateCollisionFilterOnEntity(HavokEntity_World(vehicle->rigidBody), vehicle->rigidBody, 0, 1);
        }
    }
    if (!block->shapesAreHeld)
        block->shapeModelValues = block->model->objectValues;
}

// 0x8260E3C0
void Vehicle_util_8260E3C0(const Entity* vehicle, VehicleBlock* block)
{
    block->transform = Matrix44_Multiply(block->localTransform, vehicle->transform);
}

// 0x82246D18
float vehicleBlockBalloon_util(Entity* vehicle, int32_t id, const Vec4* a, const Vec4* b, const Vec4* c, const Vec4* d,
                               int32_t e, int32_t f, float strength, int32_t enabled, Vec4* out, Vec4* out2,
                               Vec4* out3, Vec4* out4)
{
    constexpr float kLeastAsked = 0.89999998f;
    constexpr float kSpeedScale = 30.0f;
    constexpr float kMostSpeed = 27000.0f;
    const int32_t part = Common_util_821DF078(vehicle);
    Vec4 asked = *b;
    bool runs = enabled && !vehicle->areControllersOff;
    if (runs && strength != 0.0f)
    {
        const VehicleDriveSummary& drive = vehicle->driveSummary;
        const float length = Length3(*b);
        runs = false;
        if (length >= kLeastAsked && vehicle->engineCount && drive.thrustShareSum > 0.0f)
        {
            const float force = std::fmin(drive.torque * kSpeedScale, kMostSpeed) * drive.wingForceShare *
                                (strength / drive.thrustShareSum);
            runs = force > 0.0f;
            asked = Scale(*b, force / length);
        }
    }
    if (runs && part != -1)
        return vehicle->controllers[part]->vf9(id, a, &asked, c, d, e, strength == 0.0f, f, 0.0f, out, out2, out3, out4);
    if (!runs && part > -1)
        vehicle->controllers[part]->vf10(id);
    *out2 = kNowhere;
    *out3 = kNowhere;
    *out4 = kNowhere;
    return 0.0f;
}

// 0x8224C930
int32_t Common_util_8224C930(VehicleBlock* block, Entity* vehicle, Object* who, int32_t preferredKinds, int32_t ignoresSight,
                             int32_t anyTurn)
{
    if (!block->firstPoint)
        return 0;
    const int32_t several = block->secondPoint != nullptr;
    const auto offer = [&](const EntityAudioPoint10* point, int32_t kind, const Entity* rider, int32_t claimed,
                           int32_t index) {
        if (point && !rider && !claimed)
            Common_util_helper_821DAC60(block, point, kind, index, several, vehicle, who, block->isDriverSeat, preferredKinds, ignoresSight,
                                        anyTurn);
    };
    offer(block->firstPoint, block->firstKind, block->firstRider, block->firstClaims, 0);
    offer(block->secondPoint, block->secondKind, block->secondRider, block->secondClaims, 1);
    offer(block->thirdPoint, block->thirdKind, block->thirdRider, block->thirdClaims, 2);
    return 1;
}
