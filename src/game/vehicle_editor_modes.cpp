#include "game/vehicle_editor_modes.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

#include "core/array.h"
#include "core/inline_array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/achievements.h"
#include "game/actuator.h"
#include "game/avatar_messages.h"
#include "game/display.h"
#include "game/entity_math.h"
#include "game/garage_block_sets.h"
#include "game/garage_update.h"
#include "game/level_shapes.h"
#include "game/localization.h"
#include "game/model_instance.h"
#include "game/object_grid.h"
#include "game/profiles.h"
#include "game/script_conditions.h"
#include "game/select_effect.h"
#include "game/session.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"
#include "game/world_query.h"
#include "libraries/d3d.h"
#include "libraries/havok.h"
#include "libraries/xui.h"

using namespace vehicle_editor;
using BlockMath::Add;
using BlockMath::Dot3;
using BlockMath::MulAdd;
using BlockMath::Scale;
using BlockMath::Sub;

namespace
{
constexpr Vec4 kIdentity{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation
constexpr float kPi = 3.1415927f;
constexpr float kHalfPi = 1.5707964f;
constexpr float kStickReach = 0.2f;  // how far a stick is held to count
constexpr float kStickRepeat = 0.2f; // the time before it counts again
constexpr int32_t kCueCount = 44;
constexpr uint32_t kSmallColourFormat = 0x18280186;
constexpr int32_t kGridVehicles = 6;

// unk_820FE800, by the cursor's direction.
constexpr Vec4 kDirections[6] = {{0.0f, 0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {-1.0f, 0.0f, 0.0f, 0.0f},
                                 {1.0f, 0.0f, 0.0f, 0.0f},  {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f, 0.0f}};

// off_82D8AF6C, by a block's setting.
constexpr const char* kSettingKeys[] = {
    "previewer_setting_automatic",
    "previewer_setting_wheelfree",
    "previewer_setting_wheeldriven",
    "previewer_setting_wheelsteering",
    "previewer_setting_wheeldrivensteering",
    "previewer_setting_proppush",
    "previewer_setting_proppull",
};

// The settings a block that doesn't answer the message has.
const ComponentInfoSetting kAutomaticSetting = {"setting_automatic", 0};

// An entry of the editor's cue asset, 12 bytes.
struct CueEntry
{
    int32_t index;        // 0x00, its place in the editor's cues
    int32_t isPositional; // 0x04, set when it plays at a position
    uint32_t cue;         // 0x08, the cue
};

// What 82633E58 hands its visitor; offsets in comments are the Xbox's.
struct NearbyVehicleSearch
{
    VehicleEditor* editor; // 0x00
    Vec4 centre;           // 0x10, where the vehicle is
    float reachSquared;    // 0x20, the square of the reach
    float yaw;             // 0x24, the yaw the angles are taken from, which the Xbox leaves unset
    Vec4 cursor;           // 0x30, the cursor
};

void SendMessage(VehicleBlock* block, WorldMessage* message)
{
    block->objectClass->handleMessage(block, message);
}

// The direction the left stick is newly held in, or -1.
int32_t StickDirection(const VehicleEditor* editor, const PadSample& sample)
{
    const VehicleEditorStick& last = editor->sticks[0];
    const auto pushed = [&last](float value, float before) {
        return value > kStickReach && (before < kStickReach || last.repeatDelay <= 0.0f);
    };
    const float x = sample.leftX;
    const float y = sample.leftY;
    if (std::fabs(x) > std::fabs(y))
    {
        if (pushed(x, last.lastX))
            return 3;
        return pushed(-x, -last.lastX) ? 2 : -1;
    }
    if (pushed(y, last.lastY))
        return 0;
    return pushed(-y, -last.lastY) ? 1 : -1;
}

void SetInPreviewer(Profile* player, void* GaragePreviewer::*element, int32_t show)
{
    if (UIScene* const scene = IngameView_GetPreviewerScene(g_app->layoutStack, player))
        XuiElementSetShow(static_cast<GaragePreviewer*>(scene)->*element, show);
}

// The selected blocks of the vehicle; the caller frees the list.
Array* SelectedBlocks(VehicleEditor* editor, uint32_t capacity)
{
    Array* blocks = Array_Create(sizeof(VehicleBlock*), capacity);
    for (VehicleBlockEntry* it = editor->vehicle->blocks; it < editor->vehicle->blocksEnd; ++it)
    {
        if (Selected(editor, it->block))
            *static_cast<VehicleBlock**>(Array_Push(&blocks)) = it->block;
    }
    return blocks;
}

bool Holds(const Array* blocks, const VehicleBlock* block)
{
    auto* const begin = reinterpret_cast<VehicleBlock**>(blocks->begin);
    auto* const end = reinterpret_cast<VehicleBlock**>(blocks->end);
    return std::find(begin, end, block) != end;
}

int CompareByDistance(const void* a, const void* b)
{
    const float left = static_cast<const VehicleEditorNearbyVehicle*>(a)->distanceSquared;
    const float right = static_cast<const VehicleEditorNearbyVehicle*>(b)->distanceSquared;
    if (left < right)
        return -1;
    return left > right;
}

// The pixel shader of the asset, or null without one.
D3DPixelShader* LoadPixelShader(const AssetId* id)
{
    void* const microcode = Asset_Get(id, 0);
    if (!microcode)
        return nullptr;
    D3DPixelShader* const shader = D3DDevice_CreatePixelShader(microcode);
    Asset_Release(microcode);
    return shader;
}
} // namespace

// 0x8262D128
VehicleEditor* VehicleEditor_Create(Entity* avatar, PitStopGarage* garage, const VehicleEditorParams* params,
                                               float range)
{
    auto* const editor = static_cast<VehicleEditor*>(Mem_AllocZeroed(sizeof(VehicleEditor)));
    editor->skipsStep = 1;
    editor->avatar = avatar;
    editor->unk194 = 1.0f;
    editor->garage = garage;
    editor->minDamageDelay = params->minDamageDelay;
    editor->maxDamageDelay = params->maxDamageDelay;
    editor->damage = params->damage;
    editor->turnRepeatDelay = params->turnRepeatDelay;
    editor->blockingBlocks = Array_Create(sizeof(VehicleBlock*), 10);
    editor->touchedBlocks = Array_Create(sizeof(VehicleBlock*), 10);
    editor->markerTexture = params->markerTexture;
    InlineArray_Init(&editor->nearbyVehicles, sizeof(VehicleEditorNearbyVehicle), 16, 0);
    InlineArray_Init(&editor->mirrorPlaces, sizeof(VehicleEditorMirrorPlace), 16, 0);
    InlineArray_Init(&editor->outlineBlocks, sizeof(OutlinedBlock), 250, 0);
    editor->reach = range == -1.0f ? params->reach : range;

    if (void* const asset = Asset_Get(&params->cueTable, 0))
    {
        const auto* const entries = static_cast<const CueEntry*>(asset);
        for (int32_t i = 0; i < kCueCount; ++i)
        {
            VehicleEditorCue& cue = editor->cues[entries[i].index];
            cue.cue = entries[i].cue;
            cue.isPositional = entries[i].isPositional;
        }
        Asset_Release(asset);
    }

    editor->cursorModel = ModelInstance_Create(&params->cursorModel, 0, nullptr, nullptr);
    editor->startEffect = params->startEffect;
    const uint32_t width = g_displaySettings.width;
    const uint32_t height = g_displaySettings.height;
    const D3DSurfaceParameters parameters{2 * EdramTiles(width, height, kSmallColourFormat, 0), 0, 0};
    editor->surface = D3DDevice_CreateSurface(width / 4, height / 4, kSmallColourFormat, 0, &parameters);
    if (void* const microcode = Asset_Get(&params->vertexShader, 0))
    {
        editor->vertexShader = D3DDevice_CreateVertexShader(microcode);
        Asset_Release(microcode);
    }
    editor->firstPixelShader = LoadPixelShader(&params->firstPixelShader);
    editor->secondPixelShader = LoadPixelShader(&params->secondPixelShader);
    return editor;
}

// 0x8262DFC8
void VehicleEditor_SetWorldAndPlayer(VehicleEditor* editor, GameWorld* world, Profile* player, int32_t marker)
{
    editor->world = world;
    editor->player = player;
    if (marker && editor->markerTexture)
        editor->marker = new RegionWalls(world, &editor->markerTexture, 5.0f, 0, Vec4{0.3f, 0.3f, 1.0f, 1.0f},
                                           Vec4{0.2f, 0.2f, 1.0f, 1.0f});
    VehicleEditor_StopEditing(editor, player);
}

// 0x821B7120
void VehicleEditor_Step(VehicleEditor* editor, WorldPad* pad, Camera* camera, float time)
{
    VehicleEditor_ReadGarageState(editor);
    editor->unk19C += time * kPi;
    if (editor->marker)
        VehicleEditor_StepMarker(editor, time);
    if (editor->skipsStep)
    {
        editor->skipsStep = 0;
        return;
    }
    if (editor->isInGarage)
    {
        if (IngameView_GetComponentInfoScene(g_app->layoutStack, editor->player))
            return;
    }
    else if (editor->world->holds.holdCounts[1] || editor->world->holds.releaseTimers[1] > 0.0f)
    {
        return;
    }
    for (VehicleEditorStick& stick : editor->sticks)
    {
        if (stick.repeatDelay > 0.0f)
            stick.repeatDelay -= time;
    }
    if (editor->mode == 1)
        editor->dpadHeldTime = Pad(pad).held & kDpad ? editor->dpadHeldTime + time : 0.0f;
    if (editor->mode != 0 && editor->mode != 5)
        VehicleEditor_CollectNearbyVehicles(editor);
    if (time == 0.0f)
        return;

    if (Entity* const removed = editor->removedBlocks)
    {
        for (VehicleBlockEntry* it = removed->blocks; it < removed->blocksEnd; ++it)
            GarageBlocks_TakeOrGiveBack(&it->block->asset, editor->player, 1, 0);
        if (GaragePreviewer* const previewer = Previewer(editor))
            GaragePreviewer_c_ShowCount(previewer, 1);
        Entity_RemoveWithChildren(removed, 0);
        editor->removedBlocks = nullptr;
    }
    switch (editor->mode)
    {
    case 1:
        VehicleEditor_StepPlacing(editor, pad, camera);
        break;
    case 3:
        VehicleEditor_StepSelecting(editor, pad, camera, time);
        break;
    case 4:
        VehicleEditor_StepPicking(editor, pad, camera);
        break;
    case 6:
        VehicleEditor_StepPainting(editor, pad, camera);
        break;
    case 7:
        editor->damageDelay -= time;
        if (editor->damageDelay <= 0.0f)
        {
            editor->damageDelay = 0.0f;
            if (editor->vehicle)
                Vehicle_ApplyDamage(editor->vehicle, editor->damage, nullptr, false);
            VehicleEditor_StopEditing(editor, editor->player);
        }
        break;
    }
    editor->skipsStep = 0;
    if (editor->mode != 5 && editor->mode != 0)
        VehicleEditor_UpdateOutlines(editor);
    if (!pad)
        return;
    const PadSample& sample = Pad(pad);
    const float sticks[2][2] = {{sample.leftX, sample.leftY}, {sample.rightX, sample.rightY}};
    for (int32_t i = 0; i < 2; ++i)
    {
        VehicleEditorStick& stick = editor->sticks[i];
        stick.lastX = sticks[i][0];
        stick.lastY = sticks[i][1];
        if (std::sqrt(stick.lastX * stick.lastX + stick.lastY * stick.lastY) <= kStickReach)
            stick.heldTime = 0.0f;
        else
            stick.heldTime += time;
    }
}

// 0x8262DF50
void VehicleEditor_ForgetEntity(VehicleEditor* editor, Entity* entity)
{
    if (editor->vehicle == entity)
    {
        editor->vehicle = nullptr;
        VehicleEditor_SetMode(editor, 5);
    }
    if (editor->held == entity)
    {
        editor->held = nullptr;
        VehicleEditor_SetMode(editor, 3);
    }
    if (editor->previousPicked == entity)
        editor->previousPicked = nullptr;
    if (editor->pickedVehicle == entity)
        editor->pickedVehicle = nullptr;
}

// 0x8262E0A0
Entity* VehicleEditor_KeepLargerHalf(VehicleEditor* editor, Entity* vehicle, Entity* split, const uint32_t* origin,
                                       const uint32_t* offset)
{
    if (editor->vehicle == vehicle)
    {
        const uint32_t slot = Slot(editor);
        vehicle->editorSlots[slot].editor = nullptr;
        if (vehicle->blockCount < split->blockCount)
        {
            editor->cursor = PackedGridPos_Sub(editor->cursor, *offset);
            Vehicle_ClearEditorMarks(vehicle);
            editor->vehicle = split;
        }
        else
        {
            editor->cursor = PackedGridPos_Add(editor->cursor, *origin);
            Vehicle_ClearEditorMarks(split);
        }
        editor->vehicle->editorSlots[slot].editor = editor;
        editor->vehicle->blockGrid.sizesAreStale = 1;
        VehicleEditor_ClampCursor(editor);
    }
    return editor->vehicle;
}

// 0x8262CBE8
bool VehicleEditor_UpdateCursor(VehicleEditor* editor, Camera* camera, WorldPad* pad)
{
    const PadSample& sample = Pad(pad);
    bool moved = false;
    bool layer = false;
    if (!editor->locksLayer && sample.pressed & (kTriggerLeft | kTriggerRight))
    {
        moved = VehicleEditor_MoveCursorIfClear(editor, camera, sample.pressed & kTriggerLeft ? 5 : 4);
        layer = true;
    }
    else
    {
        const int32_t direction = StickDirection(editor, sample);
        if (direction >= 0)
        {
            editor->sticks[0].repeatDelay = kStickRepeat;
            moved = VehicleEditor_MoveCursorIfClear(editor, camera, direction);
        }
    }
    VehicleEditor_UpdateBlockFading(editor, editor->mode, moved);
    if (layer && editor->isInGarage)
        Hint(editor, 30);
    return moved;
}

// 0x82632E48
bool VehicleEditor_MoveCursorIfClear(VehicleEditor* editor, Camera* camera, int32_t direction)
{
    const uint32_t from = editor->cursor;
    const bool moved = VehicleEditor_MoveCursorByCell(editor, camera, direction);
    if ((direction == 5 && editor->isInGarage) || VehicleEditor_IsCursorPathClear(editor, &from))
    {
        if (moved)
            Cue(editor, direction == 4 ? 13 : direction == 5 ? 14 : 12);
        return moved;
    }
    editor->cursor = from;
    if (editor->held)
        VehicleEditor_UpdateHeldOrigin(editor);
    return false;
}

// 0x82633670. Moves the cursor a cell along the vehicle's axis nearest the direction seen from the camera; false when
// that is out of reach, which with a held vehicle shows a boundary decal.
bool VehicleEditor_MoveCursorByCell(VehicleEditor* editor, Camera* camera, int32_t direction)
{
    const Vec4 rotation = editor->vehicle->rotation;
    Vec4 view;
    Camera_GetRotation(camera, &view);
    const Vec4 inverse{-rotation.x, -rotation.y, -rotation.z, rotation.w};
    const Vec4 way = Quat_Rotate(Quat_Multiply(inverse, view), kDirections[direction]);
    Vec4 up;
    Quat_GetAxisNearestUp(&rotation, &up);
    const Vec4 along = Scale(up, Dot3(up, way) / Dot3(up, up));
    const Vec4 wanted = Vec3_Normalize(direction == 4 || direction == 5 ? along : Sub(way, along));

    float best = -1.0f;
    int32_t nearest = 0;
    for (int32_t i = 0; i < 6; ++i)
    {
        const float dot = Dot3(kDirections[i], wanted);
        if (dot > best)
        {
            nearest = i;
            best = dot;
        }
    }
    const Vec4& axis = kDirections[nearest];
    editor->cursor = PackedGridPos_Add(editor->cursor,
                                       PackedGridPos_Make(static_cast<int32_t>(axis.x), static_cast<int32_t>(axis.y),
                                                          static_cast<int32_t>(axis.z)));
    const bool clamped = VehicleEditor_ClampCursor(editor);
    if (clamped && editor->held)
    {
        VehicleEditor_UpdateHeldOrigin(editor);
        Vec4 position;
        VehicleEditor_GetCursorPosition(editor, &position);
        position = MulAdd(axis, 0.5f, position);
        if (QuadList* const list = Decals_GetHitLevelBoundaryBatch(editor->world))
        {
            const Vec4 normal{-axis.x, -axis.y, -axis.z, -axis.w};
            const Vec4 unitY{0.0f, 1.0f, 0.0f, 0.0f};
            DecalBatch_AddFacingQuad(editor->world, list, true, &normal, &unitY, &position, 2.5f, 2.5f, 1.0f);
        }
    }
    return !clamped;
}

// 0x82633A58
void Quat_GetAxisNearestUp(const Vec4* rotation, Vec4* out)
{
    float best = -1.0f;
    for (const Vec4& axis : kDirections)
    {
        const float height = Quat_Rotate(*rotation, axis).y;
        if (height > best)
        {
            best = height;
            *out = axis;
        }
    }
}

// 0x82633BA0
bool VehicleEditor_IsCursorPathClear(VehicleEditor* editor, const uint32_t* from)
{
    Entity* const vehicle = editor->vehicle;
    if (!editor->held)
        return !VehicleBlockGrid_IsBlockedBetweenCells(&vehicle->blockGrid, editor->world, &editor->cursor, from);
    const Vec4 cells = PackedGridPos_GetDifferenceVector(&editor->cursor, from);
    Vec4 start;
    Vehicle_GridPosToWorld(vehicle, from, &start);
    const Vec4 turn = Quat_Multiply(vehicle->rotation, kBlockTurns[editor->turn]);
    const Vec4 end = Add(start, Quat_Rotate(vehicle->rotation, cells));
    return !Vehicle_IsPlacingMoveBlocked(vehicle, editor->held, &end, &start, &turn, 0);
}

// 0x825EB270
bool VehicleBlockGrid_IsBlockedBetweenCells(VehicleBlockGrid* grid, GameWorld* world, const uint32_t* to,
                                    const uint32_t* from)
{
    if (*to == *from)
        return false;
    WorldQuery* const query = WorldQueries_ClaimQuery(world->queries);
    query->collisionLayers = 2;
    Vec4 end;
    Vec4 start;
    Vehicle_GridPosToWorld(grid->vehicle, to, &end);
    Vehicle_GridPosToWorld(grid->vehicle, from, &start);
    const bool hit = WorldQuery_CastRay(query, &start, &end, 4, 1, 1) != 0;
    ReleaseQuery(query);
    return hit;
}

// 0x82633E58
void VehicleEditor_CollectNearbyVehicles(VehicleEditor* editor)
{
    InlineArray& reach = editor->nearbyVehicles;
    reach.count = 0;
    reach.end = reach.data;
    NearbyVehicleSearch context{};
    context.editor = editor;
    context.centre = editor->vehicle->position;
    context.reachSquared = editor->reach * editor->reach;
    Vehicle_GridPosToWorld(editor->vehicle, &editor->cursor, &context.cursor);
    ObjectGrid* const grid = &editor->world->objectGrid;
    const int32_t slot = ObjectGrid_ClaimQuerySlot(grid);
    ObjectGrid_QueryCube(grid, &context.centre, editor->reach, kGridVehicles, VehicleEditor_VisitNearbyVehicle,
                         slot, &context);
    grid->slotsInUse[slot] = 0;
    // The Xbox sorts with VehicleEditorMirrorPlace_CompareScores, whose entries only have the same layout there.
    InlineArray_Sort(&reach, CompareByDistance);
}

// 0x82633F20
int32_t VehicleEditor_VisitNearbyVehicle(void* entry, void* context)
{
    const auto* const search = static_cast<const NearbyVehicleSearch*>(context);
    VehicleEditor* const editor = search->editor;
    Entity* const vehicle = editor->vehicle;
    auto* const other = static_cast<Entity*>(static_cast<ObjectGridEntry*>(entry)->owner);
    if (other == vehicle || other == editor->held || other->editorCount > 0 || other->isPickedUp || other->noEditBlockCount ||
        other->vehicleFlags & 0x100 || Vehicle_CountRiders(other, 1) || (vehicle->vehicleFlags ^ other->vehicleFlags) & 0x2000 ||
        other->stateFlags & 2)
        return 1;
    const Vec4 way = Sub(other->position, search->centre);
    if (way.x * way.x + way.z * way.z >= search->reachSquared || !BlockCount(other))
        return 1;

    auto* const found = static_cast<VehicleEditorNearbyVehicle*>(InlineArray_Push(&editor->nearbyVehicles));
    float yaw;
    Vector3_ToYaw(&yaw, Sub(other->position, vehicle->position));
    const Vec4 fromCursor = Sub(other->position, search->cursor);
    found->vehicle = other;
    found->angle = BlockMath::WrapAngle(search->yaw - yaw);
    found->distanceSquared = Dot3(fromCursor, fromCursor);
    other->editorSlots[Slot(editor)].nearStep = editor->world->clock.frameCount;
    return 1;
}

// 0x82634108
void VehicleEditor_StepMarker(VehicleEditor* editor, float time)
{
    constexpr float kLeast = 0.00001f;
    RegionWalls* const marker = editor->marker;
    if (editor->vehicle)
        marker->center = editor->vehicle->editorCuePosition;
    if (editor->markerFadesIn)
    {
        editor->markerFadeTime += time;
        if (editor->markerFadeTime > 0.5f)
        {
            editor->markerFadeTime = 0.5f;
            editor->markerFadesIn = 0;
        }
    }
    else if (editor->markerFadesOut)
    {
        editor->markerFadeTime -= time;
        if (editor->markerFadeTime < 0.0f)
        {
            editor->markerFadeTime = 0.0f;
            editor->markerFadesOut = 0;
            (Slot(editor) ? marker->drawsInSecondSlot : marker->drawsInFirstSlot) = 0;
        }
    }
    const float shown = std::min(editor->markerFadeTime * 2.0f, 1.0f);
    marker->wallHeight = std::max(shown * 10.0f, kLeast);
    marker->cylinderRadius = std::max(editor->reach * shown, kLeast);
    marker->radius = marker->wallHeight + marker->cylinderRadius;
    marker->alpha = shown * 0.65f;
}

// 0x82634240
void VehicleEditor_UpdateOutlines(VehicleEditor* editor)
{
    InlineArray& blocks = editor->outlineBlocks;
    blocks.count = 0;
    blocks.end = blocks.data;
    if (editor->vehicle)
        VehicleEditor_AddVehicleOutlines(editor, editor->vehicle, editor->garage);
    if (editor->held)
        VehicleEditor_AddVehicleOutlines(editor, editor->held, editor->garage);
    auto* const nearEnd = InlineArray_End<VehicleEditorNearbyVehicle>(editor->nearbyVehicles);
    for (auto* it = InlineArray_Begin<VehicleEditorNearbyVehicle>(editor->nearbyVehicles); it < nearEnd; ++it)
        VehicleEditor_AddVehicleOutlines(editor, it->vehicle, editor->garage);
    if (blocks.end == blocks.data)
        return;

    const Entity* const avatar = editor->isInGarage ? GarageSlot(editor).entity : editor->avatar;
    SelectEffect* const effect = avatar ? avatar->outline : nullptr;
    if (!effect)
        return;
    const uint32_t slot = Slot(editor);
    InlineArray_Assign(&blocks, &effect->outlinedBlocks);
    effect->outlinedVehicle = nullptr;
    effect->outlinedBody.bodyEntry = nullptr;
    effect->outlinesBlocks = 1;
    effect->outlinedBody.entity = nullptr;
    effect->outlinedBody.body = nullptr;
    effect->outlinedEntity = nullptr;
    effect->outlinedAttachment = nullptr;
    effect->bodyModel = nullptr;
    (slot ? effect->isShownSecond : effect->isShown) = 1;
    effect->outlineViewport = static_cast<int32_t>(slot);
}

// 0x82634370
void VehicleEditor_AddVehicleOutlines(VehicleEditor* editor, Entity* vehicle, PitStopGarage* garage)
{
    const int32_t step = editor->world->clock.frameCount;
    for (VehicleBlockEntry* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
    {
        VehicleBlock* const block = it->block;
        uint32_t colour;
        int32_t flash;
        if (block->carriedCount || !VehicleEditor_GetBlockOutlineColour(editor, &colour, block, step, &flash))
            continue;
        auto* const outlined = static_cast<OutlinedBlock*>(InlineArray_Push(&editor->outlineBlocks));
        outlined->block = block;
        outlined->colour = colour;
        outlined->flashes = flash;
        for (uint32_t i = 0; i < 2; ++i)
        {
            const bool pulses = garage && Session_GetLocalPlayerInSlot(i, false) && block->vehicle &&
                                block->vehicle->isPickedUp;
            outlined->scales[i] =
                pulses ? Math_Remap(std::clamp(garage->pulse, 0.0f, 1.0f), 0.5f, 1.0f, 0.95f, 1.05f) : 1.0f;
        }
    }
}

// 0x826344C0
bool VehicleEditor_GetBlockOutlineColour(VehicleEditor* editor, uint32_t* colour, const VehicleBlock* block,
                                           int32_t step, int32_t* flash)
{
    *flash = 0;
    *colour = 0xFFFFFFFF;
    const uint32_t slot = Slot(editor);
    if (editor->player)
    {
        if (block->editorFlags[slot] & kSelectedFlag)
        {
            *colour = 0xFF00FF80;
            return true;
        }
        if (block->editorFlags[slot] & kCursorFlag)
        {
            *colour = 0xFFFF0080;
            return true;
        }
    }
    const Entity* const vehicle = block->vehicle;
    const VehicleEditorSlot& mark = vehicle->editorSlots[slot];
    if (vehicle->isPickedUp)
        *colour = mark.cannotPlace ? 0xFF404080 : mark.wouldNotJoin ? 0xFF800080 : 0x50FF5080;
    else if (mark.isPicked)
        *colour = 0xFFFF0080;
    else if (mark.nearStep == step && step > 1)
        *colour = 0x6C6C0080;
    else if (block->drawFlags & 0x40)
    {
        *colour = 0xFF800080;
        *flash = 1;
    }
    else if (Holds(editor->blockingBlocks, block))
        *colour = 0x80202080;
    else if (editor->canPlace && Holds(editor->touchedBlocks, block))
        *colour = 0x28802880;
    else
        return false;
    return true;
}

// 0x8262E538
void VehicleEditor_StepSelecting(VehicleEditor* editor, WorldPad* pad, Camera* camera, float time)
{
    if (!editor->vehicle)
        return;
    Profile* const player = editor->player;
    const bool inReach = editor->nearbyVehicles.end != editor->nearbyVehicles.data;
    FullButtonMenu_SetLeftBumperLabel(player, inReach ? "pickup" : "");
    const bool exit = VehicleEditor_UpdateSelectCursor(editor, camera, pad);
    const PadSample& sample = Pad(pad);
    if (exit && sample.pressed & kButtonB)
    {
        VehicleEditor_StopEditing(editor, player);
        return;
    }
    VehicleBlock* const cursor = editor->cursorBlock;
    if (cursor && editor->isInGarage && !editor->isInTutorial && sample.pressed & kButtonY)
    {
        VehicleEditor_DeleteSelected(editor);
        VehicleEditor_UpdateSelectLabels(editor, VehicleEditor_CanExit(editor));
        Hint(editor, 43);
        return;
    }
    if (sample.pressed & kButtonLeftShoulder && inReach)
    {
        if (cursor && Selected(editor, cursor))
            BlockFlags(editor, cursor) &= ~kSelectedFlag;
        Cue(editor, 39);
        VehicleEditor_SetMode(editor, 4);
        return;
    }
    if (!cursor)
    {
        if (sample.pressed & kButtonB && editor->keepsDropped)
            Garage_BackToWorkshopMode(editor->garage, player);
        return;
    }
    if (sample.pressed & kButtonRightShoulder)
    {
        VehicleMessageSettingsList message{};
        WorldMessage_Init(&message, kVehicleMsgGetAdvancedSettingsList);
        message.settings = &kAutomaticSetting;
        message.settingCount = 1;
        SendMessage(cursor, &message);
        IngameView_ShowComponentInfoForBlock(player, VehicleEditor_OnBlockSettingChosen, editor, &cursor->asset, 1, -1,
                                             static_cast<int32_t>(cursor->setting), message.settings, message.settingCount,
                                             VehicleEditor_SetUpSettingModel, VehicleEditor_TickSettingModel);
    }
    if (sample.pressed & kButtonA)
    {
        if (Selected(editor, cursor))
        {
            // Outside the garage some of the vehicle has to stay.
            Entity* const vehicle = editor->vehicle;
            const bool stays = editor->isInGarage ||
                               std::any_of(vehicle->blocks, vehicle->blocksEnd, [editor](const VehicleBlockEntry& entry) {
                                   return !Selected(editor, entry.block);
                               });
            if (stays && IsLocal(vehicle))
            {
                VehicleEditor_PickUpSelected(editor);
                if (editor->isInGarage)
                    Hint(editor, 41);
                VehicleEditor_SetMode(editor, 1);
            }
        }
        else if (!(cursor->flags & 0x40))
        {
            editor->selectHoldTime = 1.0f;
            Cue(editor, 35);
            BlockFlags(editor, cursor) |= kSelectedFlag;
            VehicleEditor_UpdateSelectLabels(editor, false);
            if (editor->isInGarage)
                Hint(editor, 40);
        }
        return;
    }
    // Once the button has been held for a second the block's group follows.
    const auto heldOut = [time](float& left) {
        if (left <= 0.0f)
            return false;
        left -= time;
        return left < 0.0f;
    };
    if (sample.held & kButtonA)
    {
        if (heldOut(editor->selectHoldTime))
            VehicleEditor_SetGroupSelected(editor, 1);
    }
    else if (sample.pressed & kButtonB)
    {
        if (Selected(editor, cursor))
        {
            editor->deselectHoldTime = 1.0f;
            Cue(editor, 36);
            BlockFlags(editor, cursor) &= ~kSelectedFlag;
            VehicleEditor_UpdateSelectLabels(editor, VehicleEditor_CanExit(editor));
        }
        else if (editor->keepsDropped)
        {
            Garage_BackToWorkshopMode(editor->garage, player);
        }
    }
    else if (sample.held & kButtonB && heldOut(editor->deselectHoldTime))
    {
        VehicleEditor_SetGroupSelected(editor, 0);
    }
}

// 0x8262EA38. Moves the cursor and shows the block under it; whether the mode offers "exiteditor".
bool VehicleEditor_UpdateSelectCursor(VehicleEditor* editor, Camera* camera, WorldPad* pad)
{
    Profile* const player = editor->player;
    const bool moved = VehicleEditor_UpdateCursor(editor, camera, pad);
    const bool had = editor->cursorBlock != nullptr;
    if (had)
        BlockFlags(editor, editor->cursorBlock) &= ~kCursorFlag;
    Entity* const vehicle = editor->vehicle;
    VehicleBlock* const cursor = VehicleBlockGrid_GetCell(&vehicle->blockGrid, &editor->cursor);
    editor->cursorBlock = cursor;
    if (cursor)
        BlockFlags(editor, cursor) |= kCursorFlag;
    const bool exit = VehicleEditor_CanExit(editor);
    if (!moved && (!cursor || had))
        return exit;

    editor->selectHoldTime = 0.0f;
    editor->deselectHoldTime = 0.0f;
    if (cursor)
    {
        IngameView_PreviewerSetBlockSize(player, &cursor->asset, 1);
        if (cursor->setting)
            IngameView_PreviewerSetPartSetting(player, kSettingKeys[cursor->setting]);
        else
            SetInPreviewer(player, &GaragePreviewer::partSettingText, 0);
        SetInPreviewer(player, &GaragePreviewer::noneRemainingIcon, 0);
        SetInPreviewer(player, &GaragePreviewer::numLeftText, 0);
    }
    else
    {
        const auto* const end = InlineArray_End<VehicleMissingBlock>(vehicle->missingBlocks);
        const auto* const entry =
            std::find_if(InlineArray_Begin<const VehicleMissingBlock>(vehicle->missingBlocks), end,
                         [editor](const VehicleMissingBlock& model) { return model.cell == editor->cursor; });
        IngameView_PreviewerSetBlockSize(player, entry != end ? &entry->asset : &kNoBlock, 1);
        SetInPreviewer(player, &GaragePreviewer::partSettingText, 0);
    }
    VehicleEditor_UpdateSelectLabels(editor, exit);
    return exit;
}

// 0x825561F0. Shows the "ingame" text of the key as the previewer's setting in place of its size; no key hides it.
void IngameView_PreviewerSetPartSetting(Profile* player, const char* key)
{
    UIScene* const scene = IngameView_GetPreviewerScene(g_app->layoutStack, player);
    if (!scene)
        return;
    const auto* const previewer = static_cast<const GaragePreviewer*>(scene);
    if (!key)
    {
        XuiElementSetShow(previewer->partSettingText, 0);
        return;
    }
    char16_t text[2048] = {};
    GameText_GetIngame(key, text, 2048, 1);
    XuiTextElement_SetText(previewer->partSettingText, text);
    XuiElementSetShow(previewer->partSettingText, 1);
    XuiElementSetShow(previewer->partSizeText, 0);
}

// 0x8262EE50
int32_t VehicleEditor_DeleteSelected(VehicleEditor* editor)
{
    Entity* const vehicle = editor->vehicle;
    if (Selected(editor, editor->cursorBlock))
    {
        Array* const blocks = SelectedBlocks(editor, 10);
        editor->removedBlocks = Vehicle_SplitOffBlocks(vehicle, blocks, nullptr, nullptr, 1, true, true, false, nullptr);
        Mem_Free(blocks);
    }
    else
    {
        uint32_t origin;
        uint32_t offset;
        editor->removedBlocks =
            Vehicle_SplitOffBlock(vehicle, editor->cursorBlock, &origin, &offset, 1, true, true, nullptr);
    }
    VehicleEditor_ClampCursor(editor);
    CueAtCursor(editor, 9);
    VehicleEditor_UpdateStatusDials(editor);
    MarkChanged(editor);
    editor->cursorBlock = nullptr;
    return 1;
}

// 0x8262EFC0
int32_t VehicleEditor_PickUpSelected(VehicleEditor* editor)
{
    Entity* const vehicle = editor->vehicle;
    if (vehicle->blockGrid.centreIsStale)
        VehicleBlockGrid_UpdateWeightedCentroid(&vehicle->blockGrid);
    const Vec4 rotation = vehicle->rotation;
    const Vec4 before = vehicle->position;
    Array* const blocks = SelectedBlocks(editor, 5);
    for (auto** it = reinterpret_cast<VehicleBlock**>(blocks->begin);
         it < reinterpret_cast<VehicleBlock**>(blocks->end); ++it)
        (*it)->drawFlags &= ~0x40;
    uint32_t origin;
    uint32_t offset;
    editor->held = Vehicle_SplitOffBlocks(vehicle, blocks, &origin, &offset, 1, true, true, false, nullptr);
    Mem_Free(blocks);
    Entity* const held = editor->held;
    if (!held)
        return 0;

    Vehicle_StepPointJoinCounts(held, false);
    editor->cursor = PackedGridPos_Add(origin, offset);
    VehicleEditor_ClampCursor(editor);
    editor->undoCursor = editor->cursor;
    editor->canUndo =
        Vehicle_CanFitVehicle(vehicle, held, &editor->heldOrigin, &kIdentity, editor->player, 0, 1, nullptr, 0);
    const Vec4 after = vehicle->position;
    VehicleEditor_UpdateHeldOrigin(editor);
    Lift(editor);
    if (!vehicle->isOnBench)
    {
        const Vec4 shift = Sub(after, before);
        vehicle->editorCuePosition = Add(vehicle->editorCuePosition, Vec4{shift.x, 0.0f, shift.z, shift.w});
        if (vehicle->rigidBody)
            hkpRigidBody_setPositionAndRotation(vehicle->rigidBody, &after, &rotation);
        Entity_SetPositionAndRotation(vehicle, after, rotation);
        Vec4 position;
        Vec4 turn;
        Vehicle_UpdateHeldPose(vehicle, &position, &turn);
        if (!vehicle->actuator)
            Entity_MakeActuator(vehicle);
        auto* const actuator = static_cast<Actuator*>(vehicle->actuator);
        if (actuator && actuator->isActive)
            Actuator_SetTargets(actuator, position, turn);
    }
    CueAtCursor(editor, 9);
    VehicleEditor_UpdateStatusDials(editor);
    MarkChanged(editor);
    return 1;
}

// 0x8262F308
int32_t VehicleEditor_OnBlockSettingChosen(void* data, int32_t setting, ComponentInfoEntry*, int32_t closed)
{
    auto* const editor = static_cast<VehicleEditor*>(data);
    if (closed)
    {
        IngameView_ShowButtonMenu(editor->player, 2);
        VehicleEditor_UpdateSelectLabels(editor, VehicleEditor_CanExit(editor));
    }
    else if (editor->cursorBlock)
    {
        editor->cursorBlock->setting = static_cast<uint32_t>(setting);
        editor->cursorBlock->vehicle->vehicleState |= 0x400000;
        MarkChanged(editor);
    }
    return 1;
}

// 0x8262F3A8
void VehicleEditor_SetUpSettingModel(void* data, int32_t setting, ModelInstance* model, uint32_t* colour)
{
    VehicleBlock* const block = static_cast<const VehicleEditor*>(data)->cursorBlock;
    VehicleMessageSettingModel message{};
    WorldMessage_Init(&message, kVehicleMsgSetUpModelForSetting);
    message.model = model;
    message.setting = setting;
    SendMessage(block, &message);
    *colour = block->drawFlags & 0x80 ? block->colour : block->assetColour;
}

// 0x8262F420
void VehicleEditor_TickSettingModel(void* data, int32_t setting, ModelInstance* model, float time)
{
    VehicleMessageSettingModel message{};
    WorldMessage_Init(&message, kVehicleMsgTickModelForSetting);
    message.model = model;
    message.setting = setting;
    message.time = time;
    SendMessage(static_cast<const VehicleEditor*>(data)->cursorBlock, &message);
}

// 0x8262F4E8
void VehicleEditor_SetGroupSelected(VehicleEditor* editor, int32_t select)
{
    const VehicleBlock* const cursor = editor->cursorBlock;
    bool others = false;
    for (VehicleBlockEntry* it = editor->vehicle->blocks; it < editor->vehicle->blocksEnd; ++it)
    {
        VehicleBlock* const block = it->block;
        if (block->group != cursor->group)
            continue;
        uint8_t& flags = BlockFlags(editor, block);
        flags = static_cast<uint8_t>(select ? flags | kSelectedFlag : flags & ~kSelectedFlag);
        others |= block != cursor;
    }
    if (others)
        Cue(editor, select ? 35 : 36);
}

// 0x8262F598
void VehicleEditor_StepPainting(VehicleEditor* editor, WorldPad* pad, Camera* camera)
{
    if (!editor->paintsAll)
        VehicleEditor_UpdatePaintCursor(editor, camera, pad);
    if (!editor->paintIsPicked)
        return;
    Profile* const player = editor->player;
    PitStopGarage* const garage = editor->garage;
    GaragePlayerSlot& slot = GarageSlot(editor);
    const PadSample& sample = Pad(pad);
    if (sample.pressed & kButtonB)
    {
        VehicleEditor_PlayCue(slot.editor, 28, nullptr);
        Garage_SetMode(garage, player, 3, 0);
        return;
    }
    constexpr uint32_t kPaintAchievement = 45;
    Entity* const vehicle = editor->vehicle;
    if (sample.pressed & kButtonA)
    {
        if (editor->paintsAll)
        {
            Player_AwardAchievement(player, kPaintAchievement);
            Cue(editor, 33);
            for (VehicleBlockEntry* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
                vehicleBlock_SetPaintColour(it->block, &slot.pickedColor, 1);
            slot.hasUnsavedChanges = 1;
        }
        else
        {
            if (editor->cursorBlock)
            {
                Cue(editor, 31);
                Player_AwardAchievement(player, kPaintAchievement);
                vehicleBlock_SetPaintColour(editor->cursorBlock, &slot.pickedColor, 1);
                Hint(editor, 54);
                slot.hasUnsavedChanges = 1;
            }
            VehicleEditor_UpdatePaintLabels(editor);
        }
    }
    if (sample.pressed & kButtonX)
    {
        if (editor->paintsAll)
        {
            int32_t any = 0;
            for (VehicleBlockEntry* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
                any |= vehicleBlock_Unpaint(it->block, 1);
            Cue(editor, any ? 34 : 10);
            slot.hasUnsavedChanges = 1;
        }
        else
        {
            if (editor->cursorBlock && editor->cursorBlock->drawFlags & 0x80)
            {
                Cue(editor, 32);
                slot.hasUnsavedChanges = 1;
                vehicleBlock_Unpaint(editor->cursorBlock, 1);
            }
            else if (editor->cursorBlock)
            {
                Cue(editor, 10);
            }
            VehicleEditor_UpdatePaintLabels(editor);
        }
    }
    if (sample.pressed & kButtonY)
    {
        editor->paintsAll = !editor->paintsAll;
        Cue(editor, 35);
        VehicleEditor_UpdatePaintLabels(editor);
        VehicleEditor_UpdateBlockFading(editor, editor->mode, 0);
        if (editor->paintsAll)
        {
            IngameView_PreviewerSetBlockSize(player, &kNoBlock, 1);
            SetInPreviewer(player, &GaragePreviewer::partSettingText, 0);
        }
        for (VehicleBlockEntry* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
        {
            uint8_t& flags = BlockFlags(editor, it->block);
            const bool lit = it->block == editor->cursorBlock || editor->paintsAll;
            flags = static_cast<uint8_t>(lit ? flags | kCursorFlag : flags & ~kCursorFlag);
        }
        Hint(editor, editor->paintsAll ? 55 : 53);
    }
}

// 0x8262F978
void VehicleEditor_UpdatePaintCursor(VehicleEditor* editor, Camera* camera, WorldPad* pad)
{
    const bool moved = VehicleEditor_UpdateCursor(editor, camera, pad);
    const bool had = editor->cursorBlock != nullptr;
    if (moved && had)
        BlockFlags(editor, editor->cursorBlock) &= ~kCursorFlag;
    VehicleBlock* const cursor = VehicleBlockGrid_GetCell(&editor->vehicle->blockGrid, &editor->cursor);
    editor->cursorBlock = cursor;
    if (!moved && (!cursor || had))
        return;
    if (cursor)
    {
        IngameView_PreviewerSetBlockSize(editor->player, &cursor->asset, 0);
        BlockFlags(editor, cursor) |= kCursorFlag;
    }
    else
    {
        IngameView_PreviewerSetBlockSize(editor->player, &kNoBlock, 1);
    }
    VehicleEditor_UpdatePaintLabels(editor);
}

// 0x8262FC70
void VehicleEditor_StepPicking(VehicleEditor* editor, WorldPad* pad, Camera* camera)
{
    if (!editor->nearbyVehicles.count)
    {
        Cue(editor, 40);
        VehicleEditor_SetMode(editor, 3);
        return;
    }
    Profile* const player = editor->player;
    if (VehicleEditor_PickVehicleByStick(editor, pad, camera))
    {
        editor->previousPicked = editor->pickedVehicle;
        editor->pickedVehicle = InlineArray_Begin<VehicleEditorNearbyVehicle>(editor->nearbyVehicles)[editor->pickedIndex].vehicle;
        if (editor->previousPicked)
            editor->previousPicked->editorSlots[Slot(editor)].isPicked = 0;
        editor->pickedVehicle->editorSlots[Slot(editor)].isPicked = 1;
        VehicleEditor_UpdatePickLabels(editor);
        Cue(editor, 41);
    }
    const PadSample& sample = Pad(pad);
    Entity* const picked = editor->pickedVehicle;
    VehicleBlock* const single = picked ? Vehicle_GetSingleBlock(picked) : nullptr;
    if (single && sample.pressed & kButtonRightShoulder)
    {
        IngameView_ShowComponentInfoForBlock(player, VehicleEditor_OnPickedInfoClosed, editor, &single->asset, 0, 1, 0,
                                             nullptr, 0, nullptr, nullptr);
        return;
    }
    if (sample.pressed & kButtonB)
    {
        Cue(editor, 40);
        VehicleEditor_SetMode(editor, 3);
        return;
    }
    if (!(sample.pressed & kButtonA) || !picked)
        return;
    if (picked->netObject)
        NetObj_RequestOwnership(picked->netObject);
    if (!IsLocal(picked))
        return;

    bool placed = false;
    uint32_t position;
    Vec4 rotation;
    if (Vehicle_FindReattachPlace(editor->vehicle, picked, player, &position, &rotation) & 1)
    {
        editor->cursor = PackedGridPos_Add(Rotate(CentroidCell(picked), rotation), position);
        editor->turn = BlockTurn_FindNearest(rotation);
        placed = true;
    }
    editor->held = picked;
    if (editor->isInGarage)
        Garage_RemoveOtherVehicle(editor->garage, player, picked);
    if (!placed)
        editor->resetsTurn = VehicleEditor_FindPlaceForHeld(editor, 0) == 0;
    VehicleEditor_UpdateHeldOrigin(editor);
    Cue(editor, 42);
    VehicleEditor_SetMode(editor, 1);
}

// 0x8262FFC0. The nearbyVehicles entry the stick points at from the one picked, in pickedIndex; 0 when there is none.
int32_t VehicleEditor_PickVehicleByStick(VehicleEditor* editor, WorldPad* pad, Camera* camera)
{
    auto* const begin = InlineArray_Begin<VehicleEditorNearbyVehicle>(editor->nearbyVehicles);
    auto* const end = InlineArray_End<VehicleEditorNearbyVehicle>(editor->nearbyVehicles);
    if (std::none_of(begin, end,
                     [editor](const VehicleEditorNearbyVehicle& entry) { return entry.vehicle == editor->pickedVehicle; }))
    {
        if (editor->pickedVehicle)
            editor->pickedVehicle->editorSlots[Slot(editor)].isPicked = 0;
        editor->pickedIndex = 0;
        editor->pickedVehicle = begin->vehicle;
        editor->pickedVehicle->editorSlots[Slot(editor)].isPicked = 1;
    }
    const Entity* const from = editor->pickedVehicle ? editor->pickedVehicle : editor->vehicle;
    Vec4 forward;
    Camera_GetDirection(camera, &forward);
    forward.y = 0.0f;
    forward = Vec3_Normalize(forward);
    const int32_t direction = StickDirection(editor, Pad(pad));
    if (direction < 0)
        return 0;
    editor->sticks[0].repeatDelay = kStickRepeat;
    constexpr float kTurns[4] = {0.0f, kPi, kHalfPi, -kHalfPi};
    if (direction != 0)
        forward = Vector3_RotateAboutY(forward, kTurns[direction]);

    float best = FLT_MAX;
    int32_t found = -1;
    for (auto* it = begin; it < end; ++it)
    {
        if (it->vehicle == editor->pickedVehicle)
            continue;
        const Vec4 way = Sub(it->vehicle->position, from->position);
        const float dot = Dot3(forward, Vec3_Normalize(way));
        const float score = (1.0f - dot) * 15.0f + BlockMath::Length3(way);
        if (dot > 0.4f && score < best)
        {
            best = score;
            found = static_cast<int32_t>(it - begin);
        }
    }
    if (found == -1)
        return 0;
    editor->pickedIndex = found;
    return 1;
}

// 0x826302F8
int32_t VehicleEditor_OnPickedInfoClosed(void* data, int32_t, ComponentInfoEntry*, int32_t closed)
{
    auto* const editor = static_cast<VehicleEditor*>(data);
    if (closed)
    {
        IngameView_ShowButtonMenu(editor->player, 2);
        VehicleEditor_UpdatePickLabels(editor);
    }
    return 1;
}
