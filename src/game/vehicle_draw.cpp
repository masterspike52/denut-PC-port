#include <cmath>
#include <cstdint>

#include "core/caff.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/asset_handlers.h"
#include "game/challenges.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_core.h"
#include "game/vehicle_editor.h"
#include "game/world_effects.h"
#include "game/worlds.h"

namespace
{
constexpr int kModelBoundsSlot = 5; // chunk 5: its radius at 0x10
constexpr uint32_t kInstanced = 0x8000000; // a draw list flag: the model takes more than one matrix a draw
constexpr uint32_t kGraphOffCursorLayer = 0x4000000; // a RenderGraphInstance::flags bit

// How much larger the garage's pulse makes what it draws.
float PulseScale(const PitStopGarage* garage)
{
    const float pulse = garage->pulse >= 0.0f ? garage->pulse : 0.0f;
    return Math_Remap(pulse >= 1.0f ? 1.0f : pulse, 0.5f, 1.0f, 0.95f, 1.05f);
}

// The script, or without one the level's, or null while its isReplay is clear.
LevelScript* ReplayScript(LevelScript* script)
{
    if (!script)
        script = Level_CurrentScript();
    return script && script->isReplay ? script : nullptr;
}

void SetTint(float* tint, float rgb, float w)
{
    tint[0] = rgb;
    tint[1] = rgb;
    tint[2] = rgb;
    tint[3] = w;
}

// Whether both entries can go in one draw.
bool SameDraw(const VehicleBlockEntry& a, const VehicleBlockEntry& b)
{
    return a.graph == b.graph && a.packedTint == b.packedTint && a.packedColour == b.packedColour && a.drawFlags[0] == b.drawFlags[0] &&
           a.drawFlags[1] == b.drawFlags[1];
}

bool DrawsBefore(const VehicleBlockEntry& a, const VehicleBlockEntry& b)
{
    if (a.graph != b.graph)
        return reinterpret_cast<uintptr_t>(a.graph) < reinterpret_cast<uintptr_t>(b.graph);
    if (a.packedTint != b.packedTint)
        return a.packedTint < b.packedTint;
    if (a.packedColour != b.packedColour)
        return a.packedColour < b.packedColour;
    if (a.drawFlags[0] != b.drawFlags[0])
        return a.drawFlags[0] < b.drawFlags[0];
    return a.drawFlags[1] < b.drawFlags[1];
}
} // namespace

// 0x825171C8
void LevelScript_GetReplayDamage(LevelScript* script, VehicleBlock* block, Entity* vehicle, uint32_t* stage,
                                  float* flash)
{
    *stage = 0;
    *flash = 0.0f;
    LevelScript* const replay = ReplayScript(script);
    if (!replay)
        return;
    if (replay->replayWasOnline)
    {
        *flash = vehicle->flashTime;
        if (ReplayObjects_FindByKey(replay, vehicle))
            *stage = 0;
        return;
    }
    *flash = block->flashTime;
    if (const ReplayObject* const object = ReplayObjects_FindByKey(replay, block))
        *stage = object->damageStage;
}

// 0x8260B4B0
void vehicleBlock_GetDamageTint(VehicleBlock* block, Entity* vehicle, LevelScript* script, float* tint)
{
    constexpr float kDark = 0.1f;
    if (vehicle->editorCount > 0)
        return;
    uint32_t stage;
    float flash;
    if (g_isOnline)
    {
        if (vehicle->health == 0.0f && vehicle->maxHealth != 0.0f)
        {
            SetTint(tint, kDark, kDark);
            return;
        }
        if (vehicle->vehicleFlags & 0x10)
        {
            const float period = vehicle->world->level->vehicleParams.blockGlobals[12] * 10.0f;
            const float turns = static_cast<float>(static_cast<int32_t>(period * 0.15915494f));
            const float angle = (turns * 6.2831855f + 2.4980915f) / period * vehicle->repairTimeLeft * 10.0f;
            SetTint(tint, Math_PolynomialCos(angle) * 0.5f + 0.5f, 1.0f);
            return;
        }
        stage = vehicle->damageStage;
        flash = vehicle->flashTime;
    }
    else
    {
        stage = block->damageStage;
        flash = block->flashTime;
    }

    if (LevelScript* const replay = ReplayScript(script))
    {
        const LevelScript* const current = ReplayScript(nullptr);
        if (current && current->replayWasOnline)
        {
            const ReplayObject* const object = ReplayObjects_FindByKey(replay, vehicle);
            if (object && !object->vehicle.isWhole)
            {
                SetTint(tint, kDark, kDark);
                return;
            }
        }
        LevelScript_GetReplayDamage(script, block, vehicle, &stage, &flash);
    }

    SetTint(tint, 1.0f, 1.0f);
    if (!g_isOnline && stage)
    {
        const GameWorld* const world = vehicle->world;
        const VehicleDamageStage& damage = world->level->vehicleParams.damageStages[stage];
        if (damage.pulseStrength > 0.0f)
        {
            const float strength =
                (Math_PolynomialSin(damage.pulseSpeed * world->clock.time) * 0.5f + 0.5f) * damage.pulseStrength;
            float colour[4];
            Color_UnpackArgb(damage.pulseColor, colour);
            for (int i = 0; i < 3; ++i)
                tint[i] = colour[i] * strength + 1.0f;
        }
    }
    if (flash != 0.0f)
    {
        const float pulse = (Math_PolynomialSin(flash * 20.0f) * 0.5f + 0.5f) * 4.0f;
        for (int i = 0; i < 3; ++i)
            tint[i] += pulse;
    }
}

// 0x8260AEE8
void Vehicle_FillBlockDraw(GameWorld* world, Entity* vehicle, VehicleBlock* block,
                                               void* const* avatars, const Vec4* colour, const int32_t* hidden,
                                               Profile* const* players, VehicleEditor* const* editors,
                                               LevelScript* script, VehicleBlockEntry* out)
{
    const PitStopGarage* const garage = world->level->garage;
    const int32_t faded[2] = {vehicle->isFadedFirst, vehicle->isFadedSecond};
    const float fadedOpacity[2] = {vehicle->firstChameleonOpacity, vehicle->secondChameleonOpacity};
    ModelInstance* const model = block->model;
    for (int viewport = 0; viewport < 2; ++viewport)
    {
        const Camera* const camera = g_viewportCameras[viewport];
        if (!camera)
            continue;
        RenderGraphInstance* const graph = model->renderGraph;
        out->model = model;
        out->graph = graph->graph;
        out->transform = block->transform;
        out->sphereCentre = block->transform.r[3];
        out->sphereRadius = block->boxReach;
        if (garage && vehicle->isPickedUp && !block->carriedCount)
        {
            const float scale = PulseScale(garage);
            out->transform = Matrix44_Multiply(Matrix44_Scaling(scale, scale, scale), block->transform);
        }

        float* const tint = out->tint;
        SetTint(tint, 0.99f, 1.0f);
        Entity* const owner = block->vehicle;
        bool cannotPlace = false;
        if (block->carriedCount || !players[viewport])
        {
            vehicleBlock_GetDamageTint(block, owner, script, tint);
        }
        else
        {
            cannotPlace = owner->isPickedUp && owner->editorSlots[Player_SlotFromController(players[viewport])].cannotPlace;
            if (!cannotPlace)
                vehicleBlock_GetDamageTint(block, owner, script, tint);
            tint[3] = (block->editorFlags[viewport] & 0x20) ? 0.54901963f : 1.0f;
        }

        if ((block->drawFlags & 0x20) && owner->editorCount > 0)
            graph->flags |= kGraphOffCursorLayer;
        else
            graph->flags &= ~kGraphOffCursorLayer;

        uint32_t flags = 0x481000;
        if (block->drawFlags & 8)
        {
            flags |= 0x20;
            tint[0] = 5.0f;
            tint[1] = 0.0f;
            tint[2] = 0.0f;
            tint[3] = 0.3f;
        }
        else if (tint[0] == 1.0f && tint[1] == 1.0f && tint[2] == 1.0f && tint[3] == 1.0f)
        {
            tint[0] = colour->x;
            tint[1] = colour->y;
            tint[2] = colour->z;
            tint[3] = colour->w;
        }
        for (int i = 0; i < 4; ++i)
            out->colour[i] = block->unpackedColour[i];

        if (editors[viewport])
            flags |= 0x120;
        else if (garage)
            flags |= 0x100;
        if (cannotPlace)
            flags |= 0x2000;
        if (hidden[viewport])
            flags |= 0x400;
        if (vehicle->onlyCamera && vehicle->onlyCamera == camera)
            flags |= 0x100000;
        if (faded[viewport])
        {
            tint[3] = fadedOpacity[viewport];
            flags |= 0x820;
        }
        else if (vehicle->drawFlags & 0x20)
        {
            tint[3] = vehicle->colour.w;
            flags |= 0x20;
        }
        const auto* const avatar = static_cast<const Entity*>(avatars[viewport]);
        if (avatar && avatar->ride == vehicle)
            flags |= 0x8000;
        if (graph->flags & kGraphOffCursorLayer)
            flags |= 0x2000000;
        if (graph->overlayAmount != 0.0f)
            flags |= 0x1000000;
        if (static_cast<const RenderGraphPasses*>(graph->passes)->matricesPerDraw > 1)
            flags |= kInstanced;
        out->drawFlags[viewport] = flags;

        const auto channel = [tint](int i) { return static_cast<uint32_t>(static_cast<int32_t>(tint[i] * 255.0f)); };
        out->packedTint = (channel(3) << 24) | ((channel(0) & 0xFF) << 16) | ((channel(1) & 0xFF) << 8) |
                     (channel(2) & 0xFF);
        out->packedColour = block->colour;
    }
}

// 0x825E7B30. Its assignment.
void VehicleBlockEntry_Assign(VehicleBlockEntry* to, const VehicleBlockEntry* from)
{
    *to = *from;
}

// 0x8254BF88
WorldDrawEntry* Vehicle_DrawMissingBlock(GameWorld* world, Entity* vehicle,
                                                                       uint32_t position, int32_t rotation,
                                                                       ModelInstance* model,
                                                                       WorldDrawList* list)
{
    WorldDrawEntry* const entry = WorldDrawList_AddEntry(list);
    entry->model = model;
    Vec4 place;
    VehicleBlockGrid_GridPosToCentroidSpace(&vehicle->blockGrid, &position, &place);
    Matrix44 local = Matrix44_RotationQuaternion(kBlockTurns[rotation]);
    local.r[3] = Vec4{place.x, place.y, place.z, 1.0f};
    *entry->frames = Matrix44_Multiply(local, vehicle->transform);

    const Vec4& centre = entry->frames->r[3];
    entry->center = Vec4{centre.x, centre.y, centre.z, 1.0f};
    const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->asset->parts));
    entry->radius = static_cast<const float*>(chunks->chunks[kModelBoundsSlot])[4];
    entry->color[0] = 1.0f;
    entry->color[1] = 0.0f;
    entry->color[2] = 0.0f;
    entry->color[3] = 0.351f;
    entry->flags[0] = 0x1820;
    entry->flags[1] = 0x1820;

    world->ghostBlocks.isRequested = 1;
    world->chameleon.isRequested[0] = 1;
    world->chameleon.isRequested[1] = 1;
    world->chameleon.strength = 0.2f;
    return entry;
}

// 0x825E8B40
void Vehicle_DrawEditorCursor(Entity* vehicle, WorldDrawList* list, int32_t slot)
{
    VehicleEditor* const editor = vehicle->editorSlots[slot].editor;
    if (!editor)
        return;
    if (!editor->isInGarage || !editor->tutorialPlacesBlock)
    {
        const int32_t mode = editor->mode;
        if (mode == 1 || mode == 4 || mode == 5 || mode == 7 || (mode == 6 && editor->paintsAll))
            return;
    }

    WorldDrawEntry* const entry = WorldDrawList_AddEntry(list);
    entry->model = editor->cursorModel;
    Vec4 position;
    VehicleEditor_GetCursorPosition(editor, &position);
    const PitStopGarage* const garage = vehicle->world->level->garage;
    const float scale = garage ? PulseScale(garage) : 1.0f;
    Matrix44 matrix =
        Matrix44_Multiply(Matrix44_Scaling(scale, scale, scale), Matrix44_RotationQuaternion(vehicle->rotation));
    matrix.r[3] = Vec4{position.x, position.y, position.z, 1.0f};
    *entry->frames = matrix;
    Color_UnpackArgb(0xFFFFFFFF, entry->color);
    entry->center = position;
    entry->radius = 2.0f;
    entry->flags[slot] = 2;
    entry->flags[1 - slot] = 0x400;
}

// 0x8221D918. Neighbouring blocks that look the same share a draw, unless an editor has the vehicle.
WorldDrawEntry* Vehicle_AddToDrawList(Entity* vehicle, void* const* avatars,
                                                                WorldDrawList* list)
{
    if (vehicle->hiddenCount || (!vehicle->isShownInSlot[0] && !vehicle->isShownInSlot[1]))
        return nullptr;
    GameWorld* const world = vehicle->world;
    LevelScript* const script = Level_CurrentScript();
    Vec4 middle;
    float radius;
    Entity_GetDrawSphere(vehicle, &middle, &radius);
    const Vec4 colour = Entity_GetColour(vehicle);
    const int32_t hidden[2] = {!vehicle->isShownInSlot[0], !vehicle->isShownInSlot[1]};

    // The Xbox leaves what follows the first editor unset.
    Profile* players[2] = {};
    VehicleEditor* editors[2] = {};
    bool batching = true;
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (player)
        {
            editors[slot] = vehicle->editorSlots[Player_SlotFromController(player)].editor;
            if (editors[slot])
            {
                batching = false;
                break;
            }
        }
        players[slot] = player;
    }

    VehicleBlockEntry* const end = vehicle->blocksEnd;
    for (VehicleBlockEntry* entry = vehicle->blocks; entry < end; ++entry)
        Vehicle_FillBlockDraw(world, vehicle, entry->block, avatars, &colour, hidden, players, editors,
                                                  script, entry);
    // One pass of a bubble sort a frame.
    if (batching && vehicle->blocks != end)
    {
        for (VehicleBlockEntry* entry = vehicle->blocks; entry + 1 < end; ++entry)
        {
            if (!DrawsBefore(entry[1], entry[0]))
                continue;
            const VehicleBlockEntry swapped = entry[0];
            VehicleBlockEntry_Assign(&entry[0], &entry[1]);
            VehicleBlockEntry_Assign(&entry[1], &swapped);
        }
    }

    Matrix44* const placing = &list->matrices[list->matrixCount++];
    *placing = vehicle->transform;
    WorldDrawEntry* draw = nullptr;
    for (const VehicleBlockEntry* entry = vehicle->blocks; entry < end; ++entry)
    {
        if (draw && batching && (entry->drawFlags[0] & kInstanced) && (entry[-1].drawFlags[0] & kInstanced) &&
            SameDraw(*entry, entry[-1]))
        {
            // Right after the draw's other matrices.
            list->matrices[list->matrixCount++] = entry->transform;
            ++draw->frameCount;
            draw->center = middle;
            draw->radius = radius;
            continue;
        }
        draw = WorldDrawList_AddEntry(list);
        draw->model = entry->model;
        *draw->frames = entry->transform;
        draw->matrix = placing;
        draw->center = entry->sphereCentre;
        draw->radius = entry->sphereRadius;
        for (int i = 0; i < 4; ++i)
            draw->color[i] = entry->tint[i];
        for (int i = 0; i < 3; ++i)
            draw->tint[i] = entry->colour[i];
        draw->tintAlpha = entry->colour[3];
        draw->flags[0] = entry->drawFlags[0];
        draw->flags[1] = entry->drawFlags[1];
    }

    if (vehicle->missingBlocksFrames == -1)
    {
        bool drawn = false;
        const VehicleMissingBlock* const missingEnd = InlineArray_End<VehicleMissingBlock>(vehicle->missingBlocks);
        for (const VehicleMissingBlock* missing = InlineArray_Begin<VehicleMissingBlock>(vehicle->missingBlocks); missing < missingEnd;
             ++missing)
        {
            if (missing->isFilled || !missing->model)
                continue;
            Vehicle_DrawMissingBlock(world, vehicle, missing->cell, missing->turn, missing->model,
                                                      list);
            drawn = true;
        }
        if (drawn)
            world->ghostBlocks.isRequested = 1;
    }
    for (int32_t slot = 0; slot < 2; ++slot)
    {
        if (g_viewportCameras[slot])
            Vehicle_DrawEditorCursor(vehicle, list, slot);
    }
    return nullptr;
}
