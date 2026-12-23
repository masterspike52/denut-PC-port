#include "game/challenges.h"

#include <algorithm>
#include <bit>

#include "core/array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/achievements.h"
#include "game/app.h"
#include "game/audio.h"
#include "game/blueprint_save.h"
#include "game/cutscene.h"
#include "game/effect_manager.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/game_callback3.h"
#include "game/game_state.h"
#include "game/garage_block_sets.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/loading_screen.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/objects.h"
#include "game/profiles.h"
#include "game/select_effect.h"
#include "game/session.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_editor.h"
#include "game/vehicle_placement.h"
#include "game/vehicle_spawn.h"
#include "game/worlds.h"

// A block kind the garage spawns turned: 32 bytes on the Xbox.
struct TurnedSpawnBlock
{
    AssetId blockParams;      // 0x00, the block's params
    uint32_t unk04[3];
    Vec4 turn;         // 0x10, the turn it spawns with
};

namespace
{
constexpr Vec4 kIdentity{0.0f, 0.0f, 0.0f, 1.0f};                 // kDefaultRotation
constexpr Vec4 kQuarterTurnX{0.70710677f, 0.0f, 0.0f, 0.70710677f}; // unk_82105F30
constexpr Vec4 kHalfTurnX{1.0f, 0.0f, 0.0f, 0.0f};                 // unk_82105F40
constexpr Vec4 kHalfTurnY{0.0f, 1.0f, 0.0f, 0.0f};                 // unk_82105F70
}  // namespace

// 0x82CF17C8's
TurnedSpawnBlock s_turnedSpawnBlocks[8] = { // 0x82E28DF0
    {AssetId_FromName("aid_objparams_banjox_vehicleblock_fuel_smallcapacity", 0), {}, kQuarterTurnX},
    {AssetId_FromName("aid_objparams_banjox_vehicleblock_fuel_mediumcapacity", 0), {}, kQuarterTurnX},
    {AssetId_FromName("aid_objparams_banjox_vehicleblock_fuel_largecapacity", 0), {}, kQuarterTurnX},
    {AssetId_FromName("aid_objparams_banjox_vehicleblock_fuel_supercapacity", 0), {}, kQuarterTurnX},
    {AssetId_FromName("aid_objparams_banjox_vehicleblock_gadgets_spring", 0), {}, kHalfTurnX},
    {AssetId_FromName("aid_objparams_banjox_vehicleblock_weapon_citrusslick", 0), {}, kHalfTurnY},
    {AssetId_FromName("aid_objparams_banjox_vehicleblock_weapon_mumbobombo", 0), {}, kHalfTurnY},
    {AssetId_FromName("aid_objparams_banjox_vehicleblock_gadgets_stickyball", 0), {}, kHalfTurnY},
};

namespace
{
constexpr AssetId kNone = 0; // dword_82108278
constexpr float kPitches[5] = {1.3962634f, 0.6981317f, 0.0f, -0.6981317f, -1.3962634f}; // flt_821018C8
constexpr float kYaws[4] = {0.0f, 1.5707964f, 3.1415927f, -1.5707964f};                 // flt_821018DC
constexpr float kDistances[3] = {6.0f, 10.0f, 20.0f};                                   // flt_821018EC
constexpr float kStickPush = 0.6f; // flt_82102F50, and flt_8210041C negated
constexpr float kEffectTime = 0.1f; // flt_820FF3BC

ChallengesSlot& Slot(Challenges* garage, Profile* player)
{
    return garage->slots[Player_SlotFromController(player)];
}

App_50* Owner()
{
    return g_app->layoutStack;
}

// Modes 5 and 0 leave the cursor off the vehicle.
bool EditorIdle(const VehicleEditor* editor)
{
    return editor->mode == 5 || editor->mode == 0;
}

float RandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    return std::bit_cast<float>((g_randomSeed & 0x7FFFFF) | 0x3F800000) - 1.0f;
}

Vec4 Transform(const Matrix44& m, float x, float y, float z)
{
    return Vec4{x * m.r[0].x + y * m.r[1].x + z * m.r[2].x + m.r[3].x,
                x * m.r[0].y + y * m.r[1].y + z * m.r[2].y + m.r[3].y,
                x * m.r[0].z + y * m.r[1].z + z * m.r[2].z + m.r[3].z,
                x * m.r[0].w + y * m.r[1].w + z * m.r[2].w + m.r[3].w};
}

struct WorldLevel* Level(Challenges* garage)
{
    return garage->world->level;
}

// Points the slot's camera at target from position; snap puts it there at once.
void MoveCamera(ChallengesSlot& slot, const Vec4& target, const Vec4& position, int32_t snap)
{
    slot.cameraWasMoved = 1;
    slot.cameraPosition = position;
    slot.usesCameraAngles = 0;
    slot.cameraTarget = target;
    if (snap)
    {
        slot.camera.position = position;
        WorldHook7_util_822BD840(&slot.camera, &target);
    }
}
}  // namespace

// 0x8221A350. The profile's slot in the session's players, else in the released ones, else 0.
uint32_t Player_SlotFromController(Profile* profile)
{
    for (uint32_t i = 0; i < kSessionPlayerCount; ++i)
    {
        if (g_session.players[i] == profile)
            return i;
    }
    for (uint32_t i = 0; i < kSessionPlayerCount; ++i)
    {
        if (g_session.releasedPlayers[i] == profile)
            return i;
    }
    return 0;
}

// 0x824ED228. True when either value in the profile's slot is set.
bool Challenges_Includes(Challenges* challenges, Profile* profile)
{
    const ChallengesSlot& slot = challenges->slots[Player_SlotFromController(profile)];
    return slot.isEntering != 0 || slot.mode != 0;
}

// 0x824ED278
bool banjoactor_util_824ED278(Challenges* challenges, Entity* entity, Profile* player, int32_t transition)
{
    constexpr uint32_t kAllGroups = 0xFFFF;
    ChallengesSlot& slot = challenges->slots[Player_SlotFromController(player)];
    slot.entity = entity;
    challenges->enteringPlayerSlot = Player_SlotFromController(player);
    challenges->visitDialogId = -1;
    slot.takenPosition = entity->position;
    Common_util_82217FD0(entity, slot.takenAngles);
    slot.entityPosition = slot.takenPosition;
    slot.entityAngles[0] = slot.takenAngles[0];
    slot.entityAngles[1] = slot.takenAngles[1];
    slot.entityAngles[2] = slot.takenAngles[2];
    Common_util_82383B88(&challenges->world->holds, kAllGroups, 0);
    if (transition)
    {
        challenges->holdsTransition = 1;
        Transitions_Begin(0, 0);
    }
    slot.isEntering = 1;
    challenges->leavesVehicleBehind = 0;
    return true;
}

// 0x824EC148
void EntityAvatarPitStop_DestroyGarage(Challenges* garage)
{
    InlineArray_Free(&garage->paintSets);
    if (garage->hints)
    {
        Asset_Release(garage->hints);
        garage->hints = nullptr;
    }
    if (garage->locText.data)
    {
        Asset_Release(garage->locText.data);
        garage->locText.data = nullptr;
    }
    if (garage->saveBackPointer)
        *garage->saveBackPointer = nullptr;
    if (garage->openScene != 0xFFFFFFFFu)
    {
        const uint32_t scene = garage->openScene;
        App_CloseScene(g_app, &scene, 1);
    }
    for (uint32_t i = 0; i < 2; ++i)
    {
        ChallengesSlot& slot = garage->slots[i];
        if (slot.mode)
        {
            Profile* const player = Session_GetLocalPlayerInSlot(i, false);
            EntityAvatarPitStop_SetGarageMode(garage, player, 0, 0);
            if (Slot(garage, player).tutorialAsset)
                EntityAvatarPitStop_EndGarageTutorial(garage, player, 0);
        }
        CameraSystem_RemoveCamera(&slot.camera);
        if (WorldPad* const pad = slot.pad)
        {
            World_DetachPad(garage->world, pad);
            pad->destroy(pad);
            slot.pad = nullptr;
        }
        if (slot.otherVehicles)
        {
            Mem_Free(slot.otherVehicles);
            slot.otherVehicles = nullptr;
        }
        if (slot.editor)
        {
            entityMindPlayer_util_8262D3B8(slot.editor);
            slot.editor = nullptr;
        }
        slot.entity = nullptr;
    }
    if (g_keptSaveRecord)
    {
        Mem_Free(g_keptSaveRecord);
        g_keptSaveRecord = nullptr;
    }
    for (int i = 0; i < 2; ++i)
    {
        InlineArray_Free(&garage->removedCameras[i]);
        garage->removedCameraPlayers[i] = nullptr;
    }
    InlineArray_Free(&garage->hiddenEntities);
    if (garage->holdsTransition)
    {
        if (--g_transitionHolds == 0)
            Transitions_RestoreAfterHold();
        garage->holdsTransition = 0;
    }
    if (--g_garageCount == 0)
    {
        for (GarageBlock* entry = InlineArray_Begin<GarageBlock>(g_garageBlocks);
             entry < InlineArray_End<GarageBlock>(g_garageBlocks); ++entry)
        {
            if (entry->model)
            {
                DelayedRelease_Free(entry->model);
                entry->model = nullptr;
            }
        }
        if (g_garageSub1Groupings)
        {
            Asset_Release(g_garageSub1Groupings);
            g_garageSub1Groupings = nullptr;
        }
        if (g_garageSub2Groupings)
        {
            Asset_Release(g_garageSub2Groupings);
            g_garageSub2Groupings = nullptr;
        }
    }
    Mem_Free(garage);
}

// 0x824F0208
bool Class8215BD30_util_824F0208(Challenges* garage, Profile* player, int32_t hint)
{
    if (Slot(garage, player).tutorialAsset)
        return false;
    return SharedVf6_util_825138C0(Level(garage), player, &garage->hints[hint]);
}

// 0x824EB010
int32_t entityMindPlayer_util_824EB010(Challenges* garage, Profile* player)
{
    const Array* const vehicles = Slot(garage, player).otherVehicles;
    int32_t blocks = 0;
    for (Entity* const* it = reinterpret_cast<Entity* const*>(vehicles->begin);
         it < reinterpret_cast<Entity* const*>(vehicles->end); ++it)
    {
        VehicleBlockGrid* const grid = &(*it)->blockGrid;
        if (grid->sizesAreStale)
            VehicleBlockGrid_UpdateBounds(grid);
        blocks += static_cast<int32_t>(grid->blockCount);
    }
    return blocks;
}

// 0x824FAE98. Gives each of the vehicle's blocks back to the player, then takes the vehicle out with remove.
void Class8215BD30_shared(Profile* player, Entity* vehicle, int32_t remove)
{
    if (!vehicle)
        return;
    for (Entity_1498* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
        entityMindPlayer_util_824FAF08(&entry->block->asset, player, 1, 0);
    if (remove)
        Common_util_82384340(vehicle, 0);
}

// 0x824EC398
void EntityAvatarPitStop_SetGarageMode(Challenges* garage, Profile* player, int32_t mode, int32_t queue)
{
    ChallengesSlot& slot = Slot(garage, player);
    if (queue)
    {
        slot.queuedMode = mode;
        return;
    }
    if (mode == slot.mode)
        return;
    if (!slot.tutorialAsset)
    {
        WorldLevel* const level = Level(garage);
        level->previousHint.dialogId = 0;
        level->hint.dialogId = 0;
        Common_util_823F0CC0(level->dialogQueue, player);
    }
    slot.previousMode = slot.mode;
    bool hide = false;
    bool release = false;
    switch (slot.previousMode)
    {
    case 1:
        GaragePartsDisplay_util_824EAAF0(garage, player);
        GaragePartsDisplay_util_824EABA0(garage, player);
        slot.lastExitPage = slot.exitPage;
        break;
    case 2:
        release = true;
        break;
    case 3:
        release = true;
        hide = mode != 4;
        break;
    case 4:
        if (mode != 9)
            entityMindPlayer_util_8262D5F8(slot.editor, player);
        if (mode)
            GaragePartsDisplay_util_82555C80(player, 0, 1, 0);
        release = true;
        hide = mode != 3;
        break;
    case 5:
        release = true;
        if (mode != 6 && mode != 9)
        {
            IngameView_HideButtonMenu(player, 2, 0);
            hide = true;
        }
        break;
    case 6:
        GaragePartsDisplay_util_helper_824F0760(garage, player, mode);
        break;
    case 7:
        slot.modeTakesInput = 0;
        IngameView_HideGarage(player);
        IngameView_CloseLoadVehicle(player);
        IngameView_HideComponentInfo(Owner(), player);
        break;
    case 8:
        IngameView_HideGarage(player);
        break;
    case 9:
        if (mode)
            GaragePartsDisplay_util_82555C80(player, 1, 0, 0);
        if (mode == 1)
        {
            IngameView_HideGarage(player);
            IngameView_HidePreviewer(player);
        }
        entityMindPlayer_util_8262D5F8(slot.editor, player);
        Class8215BD30_util_824EAE58(garage, player, 0);
        slot.blockGroupsAreStale = 1;
        release = true;
        break;
    default:
        break;
    }
    if (hide)
    {
        IngameView_HideGarage(player);
        IngameView_HidePreviewer(player);
    }
    if (release)
        slot.modeTakesInput = 0;

    slot.mode = mode;
    switch (mode)
    {
    case 1:
        UsesStr_exit(garage, player, slot.previousMode);
        break;
    case 2:
        FullButtonMenu_ClearAllTexts(player);
        Common_util_82552510(player, "exit_garage");
        Common_util_82552580(player, "back");
        GaragePartsDisplay_util_82552788(player, "exit_garage");
        slot.cameraPitchStep = 3;
        slot.cameraYawStep = 1;
        slot.cameraDistanceStep = 1;
        slot.modeTakesInput = 1;
        GaragePartsDisplay_util_824EB910(garage, player, 0, 1);
        break;
    case 3:
        GaragePartsDisplay_util_helper_824F0340(garage, player, slot.previousMode);
        break;
    case 4:
        GaragePartsDisplay_util_helper(garage, player, slot.previousMode);
        break;
    case 5:
        GaragePartsDisplay_util_helper_824F0440(garage, player, slot.previousMode);
        break;
    case 6:
        UsesStr_modifymode(garage, player, slot.previousMode);
        break;
    case 7:
        IngameView_ShowGarage(garage, 63, player);
        GaragePartsDisplay_util_82555AF0(garage, player, 4, 1, 0);
        slot.modeTakesInput = 1;
        GaragePartsDisplay_util_824EB910(garage, player, 0, 1);
        Garage_SetMenuFaceButtons(player, 0);
        break;
    case 8:
        IngameView_ShowGarage(garage, 64, player);
        FullButtonMenu_ClearAllTexts(player);
        Common_util_82552580(player, "back");
        GaragePartsDisplay_util_82552788(player, "exit_garage");
        break;
    case 9:
        UsesStr_bench(garage, player, slot.previousMode);
        break;
    default:
        break;
    }
}

// 0x824F0AD0
void EntityAvatarPitStop_EndGarageTutorial(Challenges* garage, Profile* player, int32_t exit)
{
    ChallengesSlot& slot = Slot(garage, player);
    if (slot.tutorialFlag)
        Player_SetFlag(player, 0, slot.tutorialFlag, true);
    if (slot.tutorialAsset)
    {
        Asset_Release(slot.tutorialAsset);
        slot.tutorialAsset = nullptr;
        slot.tutorialStep = nullptr;
    }
    Common_util_823B9450(Owner(), player, 0);
    World_StopMovie(garage->world);
    slot.tutorialClass[0] = 0;
    slot.tutorialGrouping[0] = 0;
    slot.tutorialSubGrouping[0] = 0;
    slot.tutorialEditorBits = 0;
    slot.tutorialPage = 5;
    slot.tutorialCursor = 0;
    slot.hasTutorialCursor = 0;
    slot.tutorialBlocksInput = 0;
    Dialog_ClearAll(Level(garage)->dialogQueue);
    if (slot.tutorialEffect)
    {
        slot.tutorialEffect->isFinished = 1;
        slot.tutorialEffect = nullptr;
    }
    if (slot.tutorialRunsFromMode)
    {
        GaragePartsDisplay_util_82555C80(player, 0, 0, 1);
        GaragePartsDisplay_util_82555AF0(garage, player, 4, 1, 0);
    }
    else if (exit)
    {
        EntityAvatarPitStop_ExitGarage(garage, player);
    }
}

// 0x824EF2D8. False while a scene is open, blocksClosing is set or a player's mode 7 holds it.
bool EntityAvatarPitStop_ExitGarage(Challenges* garage, Profile* player)
{
    ChallengesSlot& slot = Slot(garage, player);
    bool busy = false;
    for (const ChallengesSlot& other : garage->slots)
    {
        if (other.mode == 7 && other.isSaving)
        {
            busy = true;
            break;
        }
    }
    if (garage->openScene != 0xFFFFFFFFu || garage->blocksClosing || busy)
        return false;
    if (g_isOnline)
    {
        EntityAvatarPitStop_util_824EE648(garage, player);
    }
    else if (Movie_SameAsset(&g_dlcTestTrackLevelId, garage->world))
    {
        EntityAvatarPitStop_util_helper(garage, player);
    }
    else if (!slot.isLeaving)
    {
        GaragePartsDisplay_util_82633D78(slot.editor, 26, nullptr);
        if (Slot(garage, player).tutorialAsset)
        {
            slot.hasUnsavedChanges = 0;
            EntityAvatarPitStop_EndGarageTutorial(garage, player, 0);
        }
        IngameView_HideGarage(player);
        IngameView_CloseLoadVehicle(player);
        IngameView_HideGarageModeDisplay(player);
        IngameView_HidePreviewer(player);
        IngameView_HideButtonMenu(player, -1, 0);
        Dialog_ClearAll(Level(garage)->dialogQueue);
        slot.isLeaving = 1;
        garage->holdsTransition = 1;
        Transitions_Begin(0, 1);
        XuiPackage_Unload(6);
    }
    return true;
}

// 0x824EE588
bool EntityAvatarPitStop_util_helper(Challenges* garage, Profile* player)
{
    ChallengesSlot& slot = Slot(garage, player);
    if (!slot.isLeavingToMultiplayer)
    {
        GaragePartsDisplay_util_82633D78(slot.editor, 26, nullptr);
        if (Slot(garage, player).tutorialAsset)
            EntityAvatarPitStop_EndGarageTutorial(garage, player, 0);
        IngameView_HideGarage(player);
        IngameView_CloseLoadVehicle(player);
        IngameView_HideGarageModeDisplay(player);
        IngameView_HidePreviewer(player);
        Dialog_ClearAll(Level(garage)->dialogQueue);
        slot.isLeavingToTestTrack = 1;
        garage->holdsTransition = 1;
        Transitions_Begin(0, 0);
    }
    return true;
}

// 0x824EE648
bool EntityAvatarPitStop_util_824EE648(Challenges* garage, Profile* player)
{
    ChallengesSlot& slot = Slot(garage, player);
    if (!slot.isLeavingToMultiplayer)
    {
        GaragePartsDisplay_util_82633D78(slot.editor, 26, nullptr);
        if (Slot(garage, player).tutorialAsset)
            EntityAvatarPitStop_EndGarageTutorial(garage, player, 0);
        IngameView_HideGarage(player);
        IngameView_CloseLoadVehicle(player);
        IngameView_HideGarageModeDisplay(player);
        IngameView_HidePreviewer(player);
        Dialog_ClearAll(Level(garage)->dialogQueue);
        slot.isLeavingToMultiplayer = 1;
        garage->holdsTransition = 1;
        Transitions_Begin(0, 0);
    }
    return true;
}

// 0x824EAAF0
void GaragePartsDisplay_util_824EAAF0(Challenges* garage, Profile* player)
{
    ChallengesSlot& slot = Slot(garage, player);
    slot.firstCutsceneDelay = RandomUnit() * 8.0f + 2.0f;
    if (slot.firstCutscene)
    {
        Cutscene_End(slot.firstCutscene, garage->world->cutscenePlayer);
        slot.firstCutscene = nullptr;
    }
}

// 0x824EABA0
void GaragePartsDisplay_util_824EABA0(Challenges* garage, Profile* player)
{
    ChallengesSlot& slot = Slot(garage, player);
    slot.secondCutsceneDelay = RandomUnit() * 8.0f + 2.0f;
    if (slot.secondCutscene)
    {
        Cutscene_End(slot.secondCutscene, garage->world->cutscenePlayer);
        slot.secondCutscene = nullptr;
    }
}

// 0x824EAE58
void Class8215BD30_util_824EAE58(Challenges* garage, Profile* player, int32_t which)
{
    ChallengesSlot& slot = Slot(garage, player);
    if (which == 0)
    {
        if (!slot.spawnedVehicle)
            return;
        Class8215BD30_shared(player, slot.spawnedVehicle, 1);
        if (garage->takeBackEffect)
        {
            const Vec4 position = slot.spawnedVehicle->position;
            World_SpawnEffect(garage->world, &garage->takeBackEffect, &position, kEffectTime, nullptr, nullptr, nullptr,
                              nullptr);
        }
        slot.spawnedVehicle = nullptr;
    }
    else if (which == 1 && slot.benchVehicle)
    {
        Class8215BD30_shared(player, slot.benchVehicle, 1);
        slot.benchVehicle = nullptr;
    }
}

// 0x824EAF38
void Class8215BD30_util_824EAF38(Challenges* garage, Profile* player)
{
    const Array* const vehicles = Slot(garage, player).otherVehicles;
    Entity* const* const end = reinterpret_cast<Entity* const*>(vehicles->end);
    for (Entity* const* it = reinterpret_cast<Entity* const*>(vehicles->begin); it < end; ++it)
        Class8215BD30_shared(player, *it, 1);
}

// 0x824EB088
void Class8215BD30_util_824EB088(Challenges* garage, Profile* player)
{
    ChallengesSlot& slot = Slot(garage, player);
    VehicleSpawner spawn(garage->world, &garage->garagePosition, &kIdentity);
    spawn.player = player;
    spawn.isRaised = 1;
    slot.benchVehicle = FnTable821007C8_util_8254CB50(&spawn);
    slot.hasUnsavedChanges = 0;
    Vehicle_util_825E7E90(slot.benchVehicle, 1);
    slot.blockGroupsAreStale = 1;
}

namespace
{
// Inlined into Group8221A350_824EB100 and 824EB2B8: spawns the blueprint at the garage, leaving each block the
// player lacks a model with garage hint 26.
Entity* SpawnBlueprint(Challenges* garage, Profile* player, const VehicleBlueprint* data)
{
    Array* models = Array_Create(sizeof(const VehicleBlueprintBlock*), 16); // 4-byte entries on the Xbox
    for (int32_t i = 0; i < data->blockCount; ++i)
    {
        const VehicleBlueprintBlock* const block = &data->blocks[i];
        if (!entityMindPlayer_util_824FAF08(&block->asset, player, 0, 0))
        {
            *static_cast<const VehicleBlueprintBlock**>(Array_Push(&models)) = block;
            Class8215BD30_util_824F0208(garage, player, 26);
        }
    }
    BlueprintSpawner spawn(garage->world, &garage->garagePosition, &kIdentity);
    spawn.blueprint = data;
    spawn.modelBlocks = models;
    spawn.makesLooseBlocks = 1;
    spawn.isRaised = 1;
    spawn.player = player;
    Entity* const vehicle = Common_util_8254CEF0(&spawn);
    Mem_Free(models);
    return vehicle;
}

// The tail both share once the vehicle is on the bench.
void PlaceOnBench(Challenges* garage, ChallengesSlot& slot)
{
    Vehicle_util_825E7E90(slot.benchVehicle, 1);
    slot.blockGroupsAreStale = 1;
    if (garage->blueprintSpawnEffect)
        World_SpawnEffect(garage->world, &garage->blueprintSpawnEffect, &garage->garagePosition, kEffectTime, nullptr, nullptr, nullptr,
                          nullptr);
}
} // namespace

// 0x824EB100. The Xbox makes the models array before checking the blueprint loaded, and leaks it when it didn't.
void Group8221A350_824EB100(Challenges* garage, Profile* player, const AssetId* id)
{
    constexpr AssetId kLastStorageId = 1000;
    ChallengesSlot& slot = Slot(garage, player);
    void* const asset = *id && *id <= kLastStorageId ? Storage_LoadAssetSync(id, player, 0, 0, 0) : Asset_Get(id, 1);
    if (!asset)
        return;
    slot.benchVehicle = SpawnBlueprint(garage, player, static_cast<const VehicleBlueprint*>(asset));
    Asset_Release(asset);
    GaragePartsDisplay_util_82633D78(slot.editor, 43, nullptr);
    slot.hasUnsavedChanges = 0;
    slot.blueprintId = *id;
    PlaceOnBench(garage, slot);
}

// 0x824EB2B8. The Xbox leaks the models array without a blueprint, as 0x824EB100 does.
void UsesStr_blueprintsdisplay_receiveconfirm_helper_824EB2B8(Challenges* garage, Profile* player,
                                                              const VehicleBlueprint* blueprint)
{
    ChallengesSlot& slot = Slot(garage, player);
    if (!blueprint)
        return;
    slot.benchVehicle = SpawnBlueprint(garage, player, blueprint);
    GaragePartsDisplay_util_82633D78(slot.editor, 43, nullptr);
    slot.hasUnsavedChanges = 1;
    PlaceOnBench(garage, slot);
}

// 0x824EB430
bool Group8221A350_824EB430(Challenges* garage, Profile* player, const AssetId* id, const char16_t* name,
                            void (*callback)(IoResult*, void*), void* userData)
{
    ChallengesSlot& slot = Slot(garage, player);
    slot.blueprintId = *id;
    if (slot.benchVehicle->missingBlocksFrames == -1)
        slot.benchVehicle->missingBlocksFrames = 2;
    slot.isSaving = 1;
    if (!Vehicle_SaveToStorage(slot.benchVehicle, id, name, player, 0, callback, userData))
        return false;
    slot.hasUnsavedChanges = 0;
    return true;
}

// 0x824EB4E0. Spawns an empty vehicle for the player and destroys it once the blueprint is gone.
void UsesStr_skip_to_workshop_helper(Challenges* garage, Profile* player, const AssetId* id)
{
    ChallengesSlot& slot = Slot(garage, player);
    const Vec4 position{}; // the Xbox passes whatever v77 holds
    VehicleSpawner spawn(garage->world, &position, nullptr);
    spawn.player = player;
    Entity* const vehicle = FnTable821007C8_util_8254CB50(&spawn);
    WorldLink& link = vehicle->insertLink;
    if (link.prev)
        link.prev->next = link.next;
    if (link.next)
        link.next->prev = link.prev;
    link.prev = nullptr;
    link.next = nullptr;
    Group8228F978(id, player);
    if (Movie_SameAsset(&slot.blueprintId, id))
        UsesStr_skip_to_workshop_helper_824EB5B0(garage, player, 1);
    Object_DestroyAndFree(vehicle);
}

// 0x824EB5B0
void UsesStr_skip_to_workshop_helper_824EB5B0(Challenges* garage, Profile* player, int32_t reset)
{
    const uint32_t index = Player_SlotFromController(player);
    ChallengesSlot& slot = garage->slots[index];
    if (reset && index < 2)
        slot.blueprintId = garage->fallbackBlueprints[index];
    slot.hasUnsavedChanges = 1;
}

// 0x824F0888. The shopping trolley tutorial runs its DLC script in its place.
bool EntityAvatarPitStop_StartGarageTutorial(Challenges* garage, Profile* player, uint32_t index, int32_t fromMode)
{
    ChallengesSlot& slot = Slot(garage, player);
    if (Movie_SameAsset(&garage->tutorials, &kNone))
        return false;
    if (auto* const table = static_cast<const GarageTutorialEntry*>(Asset_Get(&garage->tutorials, 0)))
    {
        const GarageTutorialEntry& entry = table[index];
        Class82150178_util_8255B868(player, "quit_tutorial");
        if (fromMode)
        {
            int32_t mode = 4;
            switch (index)
            {
            case 0: mode = 8; break;
            case 1: mode = 5; break;
            case 2: mode = 6; break;
            case 4: mode = 7; break;
            case 5: mode = 9; break;
            case 6: mode = 10; break;
            default: break;
            }
            GaragePartsDisplay_util_82555AF0(garage, player, mode, 1, 0);
        }
        else
        {
            Class8215BD30_util_824EAE58(garage, player, 1);
            Class8215BD30_util_824EAF38(garage, player);
            Class8215BD30_util_824EB088(garage, player);
        }
        const AssetId trolley = AssetId_FromName("aid_garagetutorial_banjox_buildshoppingtrolley", 0);
        const AssetId dlcTrolley = AssetId_FromName("aid_garagetutorial_banjoxdlc_buildshoppingtrolley", 0);
        const AssetId* const script = Movie_SameAsset(&entry.asset, &trolley) ? &dlcTrolley : &entry.asset;
        void* const asset = Asset_Get(script, 0);
        slot.tutorialAsset = asset;
        const int32_t flag = WorldChallenges_FindSortedName(static_cast<int32_t>(g_gameStateDefinition.flagCount) - 1,
                                                            g_gameStateDefinition.flagNames + 1, entry.flagName);
        slot.tutorialFlag = flag == -1 ? 0 : static_cast<uint32_t>(flag) + 1;
        if (asset)
            slot.tutorialStep = static_cast<int32_t*>(asset);
        slot.tutorialBlocksInput = 0;
        slot.tutorialPage = 5;
        slot.tutorialCursor = 0;
        slot.hasTutorialCursor = 0;
        slot.tutorialStepStarts = 1;
        slot.tutorialEditorBits = 0;
        slot.tutorialEffect = nullptr;
        WorldLevel* const level = Level(garage);
        Dialog_ClearAll(level->dialogQueue);
        level->previousHint.dialogId = 0;
        level->hint.dialogId = 0;
        Common_util_823F0CC0(level->dialogQueue, player);
        slot.spawnBlock = 0;
        Asset_Release(const_cast<GarageTutorialEntry*>(table));
    }
    slot.tutorialRunsFromMode = fromMode;
    return slot.tutorialAsset != nullptr;
}

// 0x824EB910
void GaragePartsDisplay_util_824EB910(Challenges* garage, Profile* player, int32_t input, int32_t snap)
{
    ChallengesSlot& slot = Slot(garage, player);
    VehicleEditor* const editor = slot.editor;
    Vec4 target;
    Vec4 rotation;
    if (EditorIdle(editor))
    {
        if (slot.benchVehicle)
        {
            target = slot.benchVehicle->position;
            rotation = slot.benchVehicle->rotation;
        }
        else
        {
            target = garage->garagePosition;
            rotation = kIdentity;
        }
    }
    else
    {
        // The Xbox reads the bench vehicle here without checking there is one.
        Vehicle_util_8262D6B0(editor, &target);
        rotation = slot.benchVehicle->rotation;
    }
    float pitch = 0.0f;
    float yaw = 0.0f;
    float roll = 0.0f;
    Euler_FromQuaternion(&rotation, 0, &pitch, &yaw, &roll);

    if (input && !slot.cameraIsMoving)
    {
        const PadState& pad = slot.pad->state;
        const PadSample& sample = pad.samples[pad.latestIndex];
        const float x = sample.rightX;
        const float y = sample.rightY;
        if (slot.stickHeldAcross == 0.0f && slot.stickHeldUpDown == 0.0f)
        {
            if (x > kStickPush)
            {
                if (++slot.cameraYawStep >= 4)
                    slot.cameraYawStep = 0;
                slot.stickHeldAcross = 1.0f;
            }
            else if (x < -kStickPush)
            {
                if (static_cast<int32_t>(--slot.cameraYawStep) < 0)
                    slot.cameraYawStep = 3;
                slot.stickHeldAcross = 1.0f;
            }
        }
        else
        {
            slot.stickHeldAcross = (x < -kStickPush || x >= kStickPush) ? 1.0f : 0.0f;
        }
        if (slot.stickHeldUpDown != 0.0f || slot.stickHeldAcross != 0.0f)
        {
            slot.stickHeldUpDown = (y < -kStickPush || y >= kStickPush) ? 1.0f : 0.0f;
        }
        else if (y > kStickPush || y < -kStickPush)
        {
            const int32_t step = y > kStickPush ? slot.cameraPitchStep + 1 : slot.cameraPitchStep - 1;
            slot.cameraPitchStep = std::min(std::max(step, 0), 4);
            slot.stickHeldUpDown = 1.0f;
        }
        if (slot.cameraPitchStep < 2 && slot.cameraTarget.y < garage->floorHeight + 3.0f)
            slot.cameraPitchStep = 2;
        if (sample.pressed & 0x80)
        {
            if (++slot.cameraDistanceStep >= 3)
                slot.cameraDistanceStep = 0;
            if (GameWorld* const world = garage->world)
            {
                const uint32_t* const cue = slot.cameraDistanceStep ? &garage->farCameraCue : &garage->nearCameraCue;
                if (*cue)
                {
                    Audio_PlayCueHash(cue, world->audioWorkspace, 1.0f);
                    Common_util_822617F0(nullptr, cue, nullptr, nullptr, world->audioWorkspace, false, nullptr, 1.0f);
                }
            }
        }
    }

    // The Xbox passes the base in a vector register it never set; taken as zero.
    const float distance = kDistances[slot.cameraDistanceStep];
    const Vec4 offset =
        cameraModeGame_util_8221EEB8(Vec4{}, kPitches[slot.cameraPitchStep], kYaws[slot.cameraYawStep] + yaw, distance);
    const Vec4 position{target.x + offset.x, target.y + offset.y, target.z + offset.z, target.w + offset.w};
    slot.cameraDistance = distance;
    MoveCamera(slot, target, position, snap);
}

// 0x824F0340
void GaragePartsDisplay_util_helper_824F0340(Challenges* garage, Profile* player, int32_t previous)
{
    bool shown = false;
    if (previous != 4)
    {
        IngameView_ShowGarage(garage, 62, player);
        IngameView_ShowPreviewer(player);
        Class8215BD30_util_824F0208(garage, player, 52);
        shown = true;
    }
    GaragePartsDisplay_util_82555AF0(garage, player, 3, 1, 0);
    IngameView_PreviewerSetBlockSize(player, &kNone, 1);
    IngameView_ShowButtonMenu(player, 2);
    FullButtonMenu_ClearAllTexts(player);
    Common_util_82552510(player, "select");
    Common_util_82552580(player, "garagemenu");
    GaragePartsDisplay_util_82552788(player, "exit_garage");
    Slot(garage, player).modeTakesInput = 1;
    if (!previous || shown)
        GaragePartsDisplay_util_824EB910(garage, player, 0, 1);
}

// 0x824F0268
void GaragePartsDisplay_util_helper(Challenges* garage, Profile* player, int32_t previous)
{
    ChallengesSlot& slot = Slot(garage, player);
    Class8215BD30_util_82555DE8(player, 0, 0);
    FullButtonMenu_ClearAllTexts(player);
    Common_util_82552580(player, "back");
    GaragePartsDisplay_util_82552788(player, "exit_garage");
    if (EditorIdle(slot.editor))
        Common_util_8262D4D8(slot.editor, slot.benchVehicle, nullptr, player, 1, nullptr, nullptr, 1);
    slot.modeTakesInput = 1;
    if (!previous)
        GaragePartsDisplay_util_824EB910(garage, player, 0, 1);
}

// 0x824F0440
void GaragePartsDisplay_util_helper_824F0440(Challenges* garage, Profile* player, int32_t previous)
{
    ChallengesSlot& slot = Slot(garage, player);
    bool shown = false;
    if (previous != 6 && previous != 9)
    {
        IngameView_ShowGarage(garage, 61, player);
        IngameView_ShowPreviewer(player);
        shown = true;
    }
    slot.buttonHoldoffFrames = 2;
    GaragePartsDisplay_util_82555AF0(garage, player, 1, 1, 0);
    GaragePartsDisplay_util_82556148(player, 0, 0xFFFFFFFFu, u"");
    IngameView_ShowButtonMenu(player, 2);
    UsesStr_closeinfo(garage, player, 0);
    slot.modeTakesInput = 1;
    if (!previous || shown)
        GaragePartsDisplay_util_824EB910(garage, player, 0, 1);
}

// 0x824F0760
void GaragePartsDisplay_util_helper_824F0760(Challenges* garage, Profile* player, int32_t mode)
{
    ChallengesSlot& slot = Slot(garage, player);
    if (mode != 9)
        entityMindPlayer_util_8262D5F8(slot.editor, player);
    Class8215BD30_util_824EAE58(garage, player, 0);
    if (mode != 9 && mode)
        GaragePartsDisplay_util_82555C80(player, 1, 0, 0);
    if (mode == 1)
    {
        IngameView_HideGarage(player);
        IngameView_HidePreviewer(player);
    }
    slot.blockGroupsAreStale = 1;
    slot.modeTakesInput = 0;
}

// 0x824F0650. Spawns the slot's block to fit, or goes back to the previous mode when the player has none.
void UsesStr_modifymode(Challenges* garage, Profile* player, int32_t previous)
{
    ChallengesSlot& slot = Slot(garage, player);
    slot.spawnedVehicle = nullptr;
    if (!Group8221A350_824EB610(garage, player))
    {
        EntityAvatarPitStop_SetGarageMode(garage, player, previous, 1);
        return;
    }
    Class8215BD30_util_82555DE8(player, 0, 0);
    FullButtonMenu_ClearAllTexts(player);
    Common_util_82552580(player, "back");
    if (slot.tutorialAsset)
    {
        GaragePartsDisplay_util_82552788(player, "exit");
    }
    else
    {
        Common_util_825525F0(player, "modifymode");
        GaragePartsDisplay_util_82552788(player, "exit_garage");
    }
    slot.unk22C = 0;
    slot.awaitsSpawnedVehicle = 1;
    slot.modeTakesInput = 1;
    if (!previous)
        GaragePartsDisplay_util_824EB910(garage, player, 0, 1);
}

// 0x824EA248
void UsesStr_exit(Challenges* garage, Profile* player, int32_t previous)
{
    ChallengesSlot& slot = Slot(garage, player);
    IngameView_ShowButtonMenu(player, 128);
    FullButtonMenu_ClearAllTexts(player);
    Common_util_82552510(player, "select");
    GaragePartsDisplay_util_82552788(player, "exit");
    slot.buttonHoldoffFrames = 2;
    if (slot.tutorialAsset)
    {
        Group8221A350_824EA778(garage, player, 0, 1);
        Common_util_82552510(player, slot.tutorialPage == 5 || slot.tutorialPage == 0 ? "select" : "");
    }
    else
    {
        const uint32_t page = !previous || slot.lastExitPage == 5 ? 3 : slot.lastExitPage;
        Group8221A350_824EA778(garage, player, page, 1);
    }
}

// 0x824F18E8
void UsesStr_bench(Challenges* garage, Profile* player, int32_t previous)
{
    ChallengesSlot& slot = Slot(garage, player);
    FullButtonMenu_ClearAllTexts(player);
    Common_util_82552580(player, "bench");
    GaragePartsDisplay_util_82552788(player, "exit_garage");
    Class8215BD30_util_82555DE8(player, 1, 0);
    if (EditorIdle(slot.editor))
        Common_util_8262D4D8(slot.editor, slot.benchVehicle, slot.spawnedVehicle, player, 1, nullptr, nullptr, 0);
    slot.modeTakesInput = 1;
    if (!previous || (previous != 6 && previous != 5))
        GaragePartsDisplay_util_824EB910(garage, player, 0, 1);
}

// 0x824F0538
void UsesStr_closeinfo(Challenges* garage, Profile* player, int32_t single)
{
    ChallengesSlot& slot = Slot(garage, player);
    UIScene* const scene = IngameView_GetComponentInfoScene(Owner(), player);
    FullButtonMenu_ClearAllTexts(player);
    Common_util_82552510(player, "select");
    Common_util_82552580(player, scene ? "closeinfo" : slot.tutorialAsset ? "" : "garagemenu");
    GaragePartsDisplay_util_82552788(player, "exit_garage");
    if (single)
        SharedVf1_util_825526D0(player);
    Entity* const vehicle = slot.benchVehicle;
    if (vehicle && vehicle->blocks != vehicle->blocksEnd && !slot.tutorialAsset)
        Common_util_825525F0(player, "modifymode");
}

// 0x824E9C20
void Garage_SetMenuFaceButtons(Profile* player, int32_t skip)
{
    IngameView_ShowButtonMenu(player, 2);
    FullButtonMenu_ClearAllTexts(player);
    Common_util_82552510(player, "select");
    Common_util_82552580(player, "garagemenu");
    GaragePartsDisplay_util_82552788(player, "exit_garage");
    if (skip)
        Common_util_825525F0(player, "skip_to_workshop");
}

// 0x824EA778
void Group8221A350_824EA778(Challenges* garage, Profile* player, uint32_t page, int32_t snap)
{
    ChallengesSlot& slot = Slot(garage, player);
    const bool lit = static_cast<int32_t>(page) == slot.tutorialPage || slot.tutorialPage == 5;
    bool has = false;
    if (Entity* const vehicle = slot.benchVehicle; vehicle && lit)
    {
        VehicleBlockGrid* const grid = &vehicle->blockGrid;
        if (grid->sizesAreStale)
            VehicleBlockGrid_UpdateBounds(grid);
        has = static_cast<int32_t>(grid->blockCount) > 0;
    }
    if (page < 5)
    {
        bool select = lit;
        switch (page)
        {
        case 0:
            GaragePartsDisplay_util_82555AF0(garage, player, 0, lit, 1);
            break;
        case 1:
            GaragePartsDisplay_util_82555AF0(garage, player, 3, has, 1);
            select = has;
            break;
        case 2:
            has = has && !g_isOnline && !Movie_SameAsset(&g_dlcTestTrackLevelId, garage->world);
            GaragePartsDisplay_util_82555AF0(garage, player, 2, has, 1);
            select = has;
            break;
        case 3:
            GaragePartsDisplay_util_82555AF0(garage, player, 1, lit, 1);
            break;
        default:
            GaragePartsDisplay_util_82555AF0(garage, player, 4, lit, 1);
            break;
        }
        Common_util_82552510(player, select ? "select" : "");
    }
    GaragePartsDisplay_util_824EAAF0(garage, player);
    GaragePartsDisplay_util_824EABA0(garage, player);
    if (slot.tutorialAsset)
        Common_util_82552510(player, static_cast<int32_t>(page) == slot.tutorialPage || slot.tutorialPage == 5 ? "select" : "");
    slot.exitPage = page;
    constexpr int32_t kHints[5] = {3, 5, 7, 4, 6};
    if (page < 5)
        Class8215BD30_util_824F0208(garage, player, kHints[page]);
    slot.waitsForStickCenter = 1;
    GaragePartsDisplay_util_82633D78(slot.editor, 29, nullptr);
    Vec4 target;
    Vec4 position;
    Group8221A350_824EAA50(garage, player, &target, &position);
    MoveCamera(slot, target, position, snap);
}

// 0x824EAA50. Where the camera goes for the slot's exit page, and what it looks at; nothing past page 4.
void Group8221A350_824EAA50(Challenges* garage, Profile* player, Vec4* target, Vec4* position)
{
    constexpr uint32_t kOrder[5] = {0, 2, 4, 1, 3};
    const uint32_t page = Slot(garage, player).exitPage;
    if (page >= 5)
        return;
    *target = garage->pageCameraTargets[kOrder[page]];
    *position = garage->pageCameraPositions[kOrder[page]];
}

// 0x824EB610
Entity* Group8221A350_824EB610(Challenges* garage, Profile* player)
{
    ChallengesSlot& slot = Slot(garage, player);
    if (!entityMindPlayer_util_824FAF08(&slot.spawnBlock, player, 0, 0))
        return nullptr;
    VehicleBlock* const block = VehicleBlock_CreateFromAsset(&slot.spawnBlock, nullptr, garage->world, 0, 0);
    VehicleEditor* const editor = slot.editor;
    Vec4 position;
    if (EditorIdle(editor))
    {
        position = slot.benchVehicle ? slot.benchVehicle->position : garage->garagePosition;
    }
    else
    {
        Vehicle_util_8262D6B0(editor, &position);
        const int32_t turn = block->ignoresTurn ? static_cast<int32_t>(RandomUnit() * 24.0f) : editor->placedTurn;
        editor->turn = turn;
        editor->placedTurn = turn;
    }
    Vec4 turn = kIdentity;
    for (const TurnedSpawnBlock& entry : s_turnedSpawnBlocks)
    {
        if (Movie_SameAsset(&slot.spawnBlock, &entry.blockParams))
        {
            turn = entry.turn;
            break;
        }
    }
    const int32_t turnIndex = entityStateDriveVehicle_util_82367D30(turn);
    Vec4 rotation = kIdentity;
    if (slot.benchVehicle)
        rotation = Quat_Multiply(kIdentity, slot.benchVehicle->rotation);
    slot.spawnBlend = 1.0f;
    slot.spawnPosition = position;
    // The Xbox reads the four rows past g_viewMatrix, which are its inverse.
    slot.spawnDrawPosition = Transform(g_inverseViewMatrix, 2.0f, -0.7f, -4.0f); // unk_82DA32E0
    SingleBlockSpawner spawn(garage->world, &position, &rotation);
    spawn.block = block;
    spawn.player = player;
    spawn.turn = turnIndex;
    slot.spawnedVehicle = FnTable82100A40_util_8254CD78(&spawn);
    if (garage->blockSpawnEffect)
        World_SpawnEffect(garage->world, &garage->blockSpawnEffect, &position, kEffectTime, nullptr, nullptr, nullptr, nullptr);
    return slot.spawnedVehicle;
}
