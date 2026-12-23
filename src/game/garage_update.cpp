#include "game/garage_update.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

#include "core/array.h"
#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/achievements.h"
#include "game/anim_events.h"
#include "game/animation.h"
#include "game/app.h"
#include "game/blueprint_preview.h"
#include "game/camera.h"
#include "game/challenges.h"
#include "game/cutscene.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/game_callback3.h"
#include "game/garage_block_sets.h"
#include "game/garage_ui.h"
#include "game/ingame_view.h"
#include "game/input.h"
#include "game/level_load.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/scene_control_common.h"
#include "game/session.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_editor.h"
#include "game/vehicle_editor_modes.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_placement.h"
#include "game/world_query.h"
#include "game/worlds.h"
#include "libraries/xui.h"

using BlockMath::Add;
using BlockMath::Dot3;
using BlockMath::Length3;
using BlockMath::MulAdd;
using BlockMath::Scale;
using BlockMath::Sub;
using scene_control::HasFlag;
using scene_control::WorldStep;

int32_t s_savedLightProbeSetting; // 0x82E101FC, the light probes' isOn as the garage opened

namespace
{
constexpr Vec4 kIdentity{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation
constexpr float kPi = 3.1415927f;
constexpr float kTwoPi = 6.2831855f;
constexpr int32_t kNoMode = 10;
constexpr uint32_t kButtonA = 0x1000;
constexpr uint32_t kButtonB = 0x2000;
constexpr uint32_t kButtonX = 0x4000;
constexpr uint32_t kButtonY = 0x8000;
constexpr uint32_t kButtonBack = 0x20;
constexpr int32_t kRefusedCue = 27;

ChallengesSlot& Slot(Challenges* garage, Profile* player)
{
    return garage->slots[Player_SlotFromController(player)];
}

App_50* Owner()
{
    return g_app->layoutStack;
}

WorldLevel* Level(Challenges* garage)
{
    return garage->world->level;
}

const PadSample& Pad(const ChallengesSlot& slot)
{
    const PadState& pad = slot.pad->state;
    return pad.samples[pad.latestIndex];
}

bool HasBlocks(const Entity* vehicle)
{
    return vehicle && vehicle->blocks != vehicle->blocksEnd;
}

uint32_t BlockCount(Entity* vehicle)
{
    VehicleBlockGrid& grid = vehicle->blockGrid;
    if (grid.sizesAreStale)
        VehicleBlockGrid_UpdateBounds(&grid);
    return grid.blockCount;
}

// Drops the level's hints and the player's front dialog.
void ClearHints(Challenges* garage, Profile* player)
{
    WorldLevel* const level = Level(garage);
    level->previousHint.dialogId = 0;
    level->hint.dialogId = 0;
    Common_util_823F0CC0(level->dialogQueue, player);
}

// Whether each of the vector's x, y and z is at most the limit either way.
bool Within(const Vec4& v, float limit)
{
    return std::fabs(v.x) <= limit && std::fabs(v.y) <= limit && std::fabs(v.z) <= limit;
}

// Four times the way there a second.
Vec4 EaseTowards(const Vec4& from, const Vec4& to, float time)
{
    const Vec4 way = Sub(to, from);
    const float step = Length3(way) * time * 4.0f;
    return Within(way, step) ? to : MulAdd(Vec3_Normalize(way), step, from);
}

void ReleaseQuery(WorldQuery* entry)
{
    entry->ignored.count = 0;
    entry->ignored.end = entry->ignored.data;
    entry->world->objectGrid.slotsInUse[entry->slot] = 0;
}

bool IsLocal(const Entity* entity)
{
    return entity->netObject ? NetObj_IsLocal(entity->netObject) : entity->isLocal != 0;
}

// The packed size less a cell each way, at least 0.
uint32_t LastCell(VehicleBlockGrid* grid)
{
    constexpr uint32_t kZero = 0; // dword_82105E4C
    uint32_t size;
    VehicleBlockGrid_GetSizePacked(grid, &size);
    size = PackedGridPos_Sub(size, PackedGridPos_Make(1, 1, 1));
    PackedGridPos_Max(&size, &size, &kZero);
    return size;
}

struct AvatarMessage : WorldMessage // objMsgId_Scene_AvatarInserted and _AvatarRemoved
{
    void* object;
};
struct VehicleBreakUpMessage : WorldMessage // objMsgId_Banjo_Scene_Vehicle_BreakUp, 24 bytes on the Xbox
{
    Entity* vehicle; // 0x04
    uint32_t origin; // 0x08, how far the vehicle's blocks moved
    Entity* split;   // 0x0C
    uint32_t offset; // 0x10, the split vehicle's packed cell on the vehicle
    int32_t groups;  // 0x14
};
struct VehicleMergeMessage : WorldMessage // objMsgId_Banjo_Scene_Vehicle_Merge
{
    Entity* vehicle; // 0x04
};

// Raises or lowers what keeps the player's mode display and button menu from being drawn.
void HoldMenus(Profile* player, int32_t change)
{
    if (UIScene* const scene = IngameView_GetGarageModeDisplayScene(Owner(), player))
        scene->hideCount += change;
    if (UIScene* const scene = IngameView_GetFullButtonMenuScene(Owner(), player))
        scene->hideCount += change;
}
} // namespace

// 0x824E9CB0
void UsesStr_blueprintsdisplay_newconfirm_helper(Challenges* garage, Profile* player, GameWorld* world)
{
    constexpr float kArrived = 6.5f; // 0x821018BC
    constexpr float kStill = 0.01f;  // flt_821051C0
    const float time = WorldStep(world);
    ChallengesSlot& slot = Slot(garage, player);
    Camera& camera = slot.camera;
    const Vec4 previous = camera.position;
    Vec4 position = EaseTowards(previous, slot.cameraPosition, time);
    const Vec4 look = EaseTowards(camera.lookAt, slot.cameraTarget, time);
    const Vec4 away = Vec3_Normalize(Sub(position, look));
    if (slot.modeTakesInput)
    {
        position = MulAdd(away, slot.cameraDistance, look);
    }
    else if (!slot.wasThereAtStart && slot.benchVehicle)
    {
        const Entity* const vehicle = slot.benchVehicle;
        const Vec4 delta = Sub(vehicle->position, position);
        const float radius = vehicle->modelScale * vehicle->capsuleRadius * vehicle->scaleZ;
        const float distance = std::sqrt(delta.x * delta.x + delta.z * delta.z);
        if (distance < radius)
        {
            const Vec4 flat = Vec3_Normalize(Vec4{away.x, 0.0f, away.z, away.w});
            float push = distance - radius;
            if (Dot3(flat, delta) < 0.0f)
                push = -push;
            position = MulAdd(flat, push, position);
        }
    }
    camera.position = position;
    if (slot.usesCameraAngles)
    {
        const float pitch = Common_util_823665E0(camera.pitch, slot.cameraAngles[0], kTwoPi, time);
        const float yaw = Common_util_823665E0(camera.yaw, slot.cameraAngles[1], kTwoPi, time);
        const float roll = Common_util_823665E0(camera.roll, slot.cameraAngles[2], kTwoPi, time);
        camera.pitch = pitch;
        camera.yaw = yaw;
        camera.roll = roll;
    }
    else
    {
        WorldHook7_util_822BD840(&camera, &look);
    }
    if (garage->floorWasLookedFor && position.y < garage->floorHeight)
    {
        const float angles[3] = {camera.pitch, camera.yaw, camera.roll};
        const Vec4 ahead = Vector3_RotateByEuler(angles, Vec4{0.0f, 0.0f, -1.0f, 0.0f});
        if (std::fabs(ahead.y) < kStill)
            return;
        const float along = (garage->floorHeight - position.y) / ahead.y;
        if (along < 0.0f)
            return;
        position = MulAdd(ahead, along, position);
        camera.position = position;
    }
    const bool settled = Within(Sub(look, slot.cameraTarget), kArrived) &&
                         (Within(Sub(position, slot.cameraPosition), kArrived) || Within(Sub(position, previous), kStill));
    slot.cameraIsMoving = !settled;
}

// 0x824EA158
void EntityAvatarPitStop_GetClass_callback_helper_824EA158(Challenges* garage, Profile* player,
                                                           GameWorld* world)
{
    constexpr float kDepth = 20.0f;
    if (garage->floorWasLookedFor)
        return;
    const Vec4 from = Slot(garage, player).benchVehicle->position;
    Vec4 to = from;
    to.y -= kDepth;
    WorldQuery* const query = Common_util_8223A330(world->queries);
    query->collisionLayers = 2;
    if (Common_util_82241C30(query, &from, &to, 4, 0, 0) == 1)
        garage->floorHeight = to.y + 0.5f;
    ReleaseQuery(query);
    garage->floorWasLookedFor = 1;
}

// 0x824EA360
void UsesStr_blueprintsdisplay_newconfirm_helper_824EA360(Challenges* garage, Profile* player,
                                                          GameWorld* world)
{
    constexpr float kPush = 0.60000002f;
    constexpr uint32_t kPages = 5;
    constexpr uint32_t kNoPage = 5;
    ChallengesSlot& slot = Slot(garage, player);
    if (slot.tutorialBlocksInput)
    {
        Common_util_82552510(player, "");
        return;
    }
    UsesStr_blueprintsdisplay_newconfirm_helper_824EAC50(garage, player, WorldStep(world));
    const float stick = Pad(slot).leftX;
    if (slot.waitsForStickCenter)
    {
        slot.waitsForStickCenter = stick < -kPush || stick >= kPush;
    }
    else if (stick > kPush || stick < -kPush)
    {
        const uint32_t page = slot.exitPage + (stick > kPush ? 1 : kPages - 1);
        Group8221A350_824EA778(garage, player, page % kPages, 0);
    }
    const PadSample& pad = Pad(slot);
    if (!(pad.pressed & kButtonA))
    {
        if (!slot.buttonHoldoffFrames && (pad.pressed & kButtonB))
            Group8221A350_824EA778(garage, player, 0, 0);
        return;
    }
    if (slot.exitPage != static_cast<uint32_t>(slot.tutorialPage) && slot.tutorialPage != static_cast<int32_t>(kNoPage))
    {
        GaragePartsDisplay_util_82633D78(slot.editor, kRefusedCue, nullptr);
        return;
    }
    ClearHints(garage, player);
    switch (slot.exitPage)
    {
    case 0:
    {
        const bool busy = std::any_of(std::begin(garage->slots), std::end(garage->slots),
                                      [](const ChallengesSlot& other) { return other.mode == 7 && other.isSaving; });
        if (garage->openScene != kNoScene || garage->blocksClosing || busy)
            break;
        if (slot.tutorialAsset)
            EntityAvatarPitStop_ExitGarage(garage, player);
        else
            EntityAvatarPitStop_PromptLeaveDiscardVehicleNoSeat(garage, player);
        break;
    }
    case 1:
        if (BlockCount(slot.benchVehicle))
        {
            EntityAvatarPitStop_SetGarageMode(garage, player, 3, 0);
            break;
        }
        GaragePartsDisplay_util_82633D78(slot.editor, kRefusedCue, nullptr);
        Class8215BD30_util_824F0208(garage, player, 0);
        break;
    case 2:
        if (BlockCount(slot.benchVehicle) && !g_isOnline && !Movie_SameAsset(&g_dlcTestTrackLevelId, garage->world))
        {
            ClearHints(garage, player);
            EntityAvatarPitStop_util_824EE648(garage, player);
            break;
        }
        GaragePartsDisplay_util_82633D78(slot.editor, kRefusedCue, nullptr);
        if (!g_isOnline && !Movie_SameAsset(&g_dlcTestTrackLevelId, garage->world))
            Class8215BD30_util_824F0208(garage, player, 2);
        break;
    case 3:
        EntityAvatarPitStop_SetGarageMode(garage, player, 5, 0);
        break;
    case 4:
        EntityAvatarPitStop_SetGarageMode(garage, player, 7, 0);
        break;
    default:
        break;
    }
}

namespace
{
// Whether the cutscene has played, with no dialog holding it.
bool CutsceneDone(const Cutscene* cutscene)
{
    return !cutscene->isHeldByDialog && (cutscene->isSkipped || cutscene->time >= cutscene->length);
}

// Starts a page's cutscene where the camera looks for it.
Cutscene* BeginPageCutscene(Challenges* garage, Profile* player, const AssetId* id)
{
    Vec4 target;
    Vec4 position;
    Cutscene* const cutscene = Cutscene_Begin(garage->world->cutscenePlayer, id, 0, nullptr);
    Group8221A350_824EAA50(garage, player, &target, &position);
    UsesStr_blueprintsdisplay_newconfirm_helper_822D5AB8(cutscene, &target);
    return cutscene;
}
} // namespace

// 0x824EAC50
void UsesStr_blueprintsdisplay_newconfirm_helper_824EAC50(Challenges* garage, Profile* player, float time)
{
    ChallengesSlot& slot = Slot(garage, player);
    if (slot.tutorialAsset)
        return;
    if (slot.secondCutscene)
    {
        WorldHook4_util_82264F38(slot.secondCutscene, nullptr, time);
        if (CutsceneDone(slot.secondCutscene))
            GaragePartsDisplay_util_824EABA0(garage, player);
    }
    else
    {
        slot.secondCutsceneDelay -= time;
        if (slot.secondCutsceneDelay < 0.0f)
            slot.secondCutscene = BeginPageCutscene(garage, player, &garage->pageCutscenes[slot.exitPage].secondCutscene);
    }
    if (slot.firstCutscene)
    {
        WorldHook4_util_82264F38(slot.firstCutscene, nullptr, time);
        if (CutsceneDone(slot.firstCutscene))
            GaragePartsDisplay_util_824EAAF0(garage, player);
    }
    else
    {
        slot.firstCutsceneDelay -= time;
        if (slot.firstCutsceneDelay < 0.0f)
            slot.firstCutscene = BeginPageCutscene(garage, player, &garage->pageCutscenes[slot.exitPage].firstCutscene);
    }
}

// 0x824EAF98
bool EntityAvatarPitStop_util_824EAF98(Challenges* garage, Profile* player, const Entity* vehicle)
{
    Array* const vehicles = Slot(garage, player).otherVehicles;
    Entity** const end = reinterpret_cast<Entity**>(vehicles->end);
    for (Entity** it = reinterpret_cast<Entity**>(vehicles->begin); it < end; ++it)
    {
        if (*it == vehicle)
        {
            Array_RemoveElement(vehicles, it);
            return true;
        }
    }
    return false;
}

// 0x824EBCF0
Challenges* EntityAvatarPitStop_CreateGarage(const ChallengesParams* params, const VehicleEditorParams* editorParams,
                                             Entity* pitStop)
{
    constexpr uint16_t kRecordSize = 40;
    constexpr float kEditorValue = 20.0f;
    constexpr uint32_t kTutorialEntrySize = 144;
    static_assert(sizeof(GarageTutorialEntry) == kTutorialEntrySize);
    auto* const garage = static_cast<Challenges*>(Mem_AllocZeroed(sizeof(Challenges)));
    LocTextReader_Open(&garage->locText, &params->locText, "garage");
    garage->pitStop = pitStop;
    garage->enteringPlayerSlot = 0;
    garage->pulse = 1.0f;
    garage->pulseBase = 1.0f;
    garage->pulseAmount = -0.5f;
    garage->pulseTimeLeft = 0.0f;
    garage->pulseLength = 0.5f;
    garage->nextPulseTime = 0.0f;
    garage->pulsesPerSecond = 1.5f;
    garage->fallbackBlueprints[0] = params->fallbackBlueprints[0];
    garage->fallbackBlueprints[1] = params->fallbackBlueprints[1];
    garage->cueVolume = params->cueVolume;
    garage->openCue = params->cues[0];
    garage->secondOpenCue = params->cues[1];
    garage->nearCameraCue = params->cues[2];
    garage->farCameraCue = params->cues[3];
    garage->hints = static_cast<LevelDialogHint*>(Asset_Get(&params->hints, 0));
    UsesStr_garage_player_d_helper(garage);

    InlineArray_Init(&garage->paintSets, kRecordSize, 4, 0);
    auto* const paintSets = static_cast<GarageTutorialEntry*>(Asset_Get(&params->paintSets, 0));
    const uint32_t paintSetCount = Asset_GetSize(paintSets) / kTutorialEntrySize;
    for (uint32_t i = 0; i < paintSetCount; ++i)
    {
        if (!paintSets[i].asset)
            continue;
        auto* const records = static_cast<uint8_t*>(Asset_Get(&paintSets[i].asset, 0));
        if (!records)
            continue;
        const uint32_t recordCount = Asset_GetSize(records) / kRecordSize;
        for (uint32_t j = 0; j < recordCount; ++j)
            std::memcpy(InlineArray_Push(&garage->paintSets), records + j * kRecordSize, kRecordSize);
        Asset_Release(records);
    }
    Asset_Release(paintSets);

    garage->packedSize = PackedGridPos_Make(params->unk24[0], params->unk24[1], params->unk24[2]);
    garage->blockSpawnEffect = params->blockSpawnEffect;
    garage->takeBackEffect = params->takeBackEffect;
    garage->showsBlockGoal = params->showsBlockGoal;
    garage->visitDialogId = -1;
    garage->blueprintSpawnEffect = params->blueprintSpawnEffect;
    garage->firstVisitDialog = params->firstVisitDialog;
    garage->secondVisitDialog = params->secondVisitDialog;
    garage->tutorials = params->tutorials;
    constexpr int kPageOrder[5] = {0, 4, 3, 1, 2};
    for (int i = 0; i < 5; ++i)
    {
        garage->pageCutscenes[kPageOrder[i]].firstCutscene = params->firstPageCutscenes[i];
        garage->pageCutscenes[kPageOrder[i]].secondCutscene = params->secondPageCutscenes[i];
    }

    for (uint32_t i = 0; i < 2; ++i)
    {
        ChallengesSlot& slot = garage->slots[i];
        char name[128];
        String_Printf(name, sizeof(name), "garage_player_%d", i);
        Camera_Init(&slot.camera, name, kCameraFlag1);
        if (Profile* const player = Session_GetLocalPlayerInSlot(i, false))
            Slot(garage, player).wasThereAtStart = 1;
        slot.nextFlashTime = 0.0f;
        slot.mode = 0;
        slot.isEntering = 0;
        slot.blockGroupsAreJoined = 0;
        slot.queuedMode = kNoMode;
        slot.tutorialEditorBits = 0;
        slot.tutorialCursor = 0;
        slot.hasTutorialCursor = 0;
        slot.isLeaving = 0;
        slot.isLeavingToMultiplayer = 0;
        slot.isLeavingToTestTrack = 0;
        slot.placesBenchVehicle = 0;
        slot.blockGroupsAreStale = 0;
        slot.blockGroupCount = 0;
        slot.flashingGroup = 0;
        slot.tutorialPage = 5;
        slot.clearBenchHoldTime = 0.0f;
        slot.packedSize = garage->packedSize;
        slot.otherVehicles = Array_Create(sizeof(Entity*), 1);
        slot.editor = entityMindPlayer_util_8262D128(nullptr, garage, editorParams, kEditorValue);
        slot.cameraPitchStep = 3;
        slot.cameraYawStep = 1;
        slot.cameraDistanceStep = 1;
    }
    for (int i = 0; i < 2; ++i)
    {
        InlineArray_Init(&garage->removedCameras[i], sizeof(Camera*), 1, 0);
        garage->removedCameraPlayers[i] = nullptr;
    }
    InlineArray_Init(&garage->hiddenEntities, sizeof(Entity*), 32, 0);

    if (auto* const model = reinterpret_cast<ModelInstance*>(pitStop->model))
    {
        ModelAttachments_Reset(model, &pitStop->transform, false, 0);
        Common_util_822E7848(model, &pitStop->transform);
        Common_util_822E7910(model);
    }
    if (++g_garageCount == 1)
        Group824FB820();
    garage->leavesVehicleBehind = 0;
    garage->saveBackPointer = nullptr;
    garage->sponsorScene = kNoScene;
    garage->savingPlayer = nullptr;
    garage->leaveSaveIsDone = 0;
    garage->leaveSaveWorked = 0;
    garage->openScene = kNoScene;
    garage->blocksClosing = 0;
    return garage;
}

namespace
{
// Tells the player who saved on leaving how it went.
void ShowSaveResult(Challenges* garage)
{
    char16_t text[0x800] = {};
    if (garage->openScene != kNoScene)
    {
        const uint32_t scene = garage->openScene;
        App_CloseScene(g_app, &scene, 1);
        garage->openScene = kNoScene;
    }
    GameText_GetIngame(garage->leaveSaveWorked ? "blueprints_saved" : "saving_failed_title", text, 0x800, 1);
    garage->blocksClosing = 1;
    Common_util_8255A9D8(garage->savingPlayer, text, "ok",
                         GarageCallback<UsesStr_blueprintsdisplay_newconfirm_callback>, garage, 0, nullptr, nullptr);
    garage->leaveSaveWorked = 0;
    garage->leaveSaveIsDone = 0;
    garage->savingPlayer = nullptr;
}

// The player's mode's step; whether the garage's own light should be on rather than the exit mode's.
bool StepMode(Challenges* garage, Profile* player, GameWorld* world, int32_t mode)
{
    const ChallengesSlot& own = Slot(garage, player);
    switch (mode)
    {
    case 1:
        UsesStr_blueprintsdisplay_newconfirm_helper_824EA360(garage, player, world);
        return false;
    case 2:
        UsesStr_blueprintsdisplay_newconfirm_helper_824F1838(garage, player);
        break;
    case 5:
        GaragePartsDisplay_util_824EB910(garage, player, 1, 0);
        if (!own.buttonHoldoffFrames && !own.partsDisplayIsBusy && (Pad(own).pressed & kButtonX) && HasBlocks(own.benchVehicle))
            UsesStr_blueprintsdisplay_newconfirm_helper_824ED498(garage, player);
        break;
    case 6:
        if ((Pad(own).pressed & kButtonX) && HasBlocks(own.benchVehicle))
            UsesStr_blueprintsdisplay_newconfirm_helper_824ED498(garage, player);
        GaragePartsDisplay_util_824EB910(garage, player, 1, 0);
        break;
    case 3:
    case 4:
    case 7:
    case 8:
    case 9:
        GaragePartsDisplay_util_824EB910(garage, player, 1, 0);
        break;
    default:
        break;
    }
    return true;
}

// Holding Y in the workshop's modes asks whether to clear the bench.
void StepClearBench(Challenges* garage, Profile* player, ChallengesSlot& slot, float time)
{
    constexpr float kHoldTime = 1.3f;
    const ChallengesSlot& own = Slot(garage, player);
    if (!own.benchVehicle || (!HasBlocks(own.benchVehicle) && own.otherVehicles->end == own.otherVehicles->begin))
        return;
    if (own.mode != 5 && own.mode != 6 && own.mode != 9)
        return;
    if (!(Pad(slot).held & kButtonY))
    {
        slot.clearBenchHoldTime = 0.0f;
        return;
    }
    slot.clearBenchHoldTime += time;
    if (slot.clearBenchHoldTime < kHoldTime)
        return;
    char16_t text[256];
    LocTextReader_Get(&garage->locText, "blueprintsdisplay_newconfirm", text, 256, 1);
    IngameView_ShowMsgBoxTwoButtons(player, text, "confirm",
                                    GarageCallback<UsesStr_blueprintsdisplay_newconfirm_callback_824EFAE8>, garage,
                                    "cancel", nullptr, nullptr);
}
} // namespace

// 0x824EC7C0
void UsesStr_blueprintsdisplay_newconfirm(Challenges* garage, GameWorld* world)
{
    constexpr float kReleaseSpeed = 4.0f;
    const float time = WorldStep(world);
    garage->nextPulseTime -= time;
    if (garage->nextPulseTime <= 0.0f)
    {
        garage->nextPulseTime += 1.0f / garage->pulsesPerSecond;
        garage->pulseTimeLeft = garage->pulseLength;
    }
    garage->pulse = garage->pulseBase;
    if (garage->pulseTimeLeft > 0.0f)
    {
        float sin;
        float cos;
        Math_SinCos(garage->pulseTimeLeft / garage->pulseLength * kPi, &sin, &cos);
        garage->pulse += garage->pulseAmount * garage->pulseBase * sin;
    }
    garage->pulseTimeLeft = std::max(garage->pulseTimeLeft - time, 0.0f);
    if (garage->leaveSaveIsDone)
        ShowSaveResult(garage);

    if (garage->visitDialogId != -1)
    {
        const Dialog* const dialog = Dialog_FindById(world->level->dialogQueue, garage->visitDialogId);
        if (dialog && dialog->lineIndex != -3)
            return;
        Dialog_StopCurrent(world->level->dialogQueue, garage->visitDialogId);
        garage->visitDialogId = -1;
        for (uint32_t i = 0; i < 2; ++i)
            HoldMenus(Session_GetLocalPlayerInSlot(i, false), -1);
        return;
    }

    for (uint32_t i = 0; i < 2; ++i)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(i, false);
        ChallengesSlot& slot = garage->slots[i];
        if (slot.mode && slot.queuedMode != kNoMode)
        {
            EntityAvatarPitStop_SetGarageMode(garage, player, slot.queuedMode, 0);
            slot.queuedMode = kNoMode;
        }
        if (slot.isEntering)
        {
            if (!Game_IsLoading())
                continue;
            UsesStr_Container_GarageModeDisplay(garage, player);
        }
        if (slot.isLeaving || slot.isLeavingToMultiplayer || slot.isLeavingToTestTrack)
        {
            if (!Game_IsLoading())
                continue;
            if (slot.isLeavingToMultiplayer)
                UsesStr_mpfrontend_showmenu(garage, player);
            else if (slot.isLeavingToTestTrack)
                UsesStr_custom_824EEC60(garage, player);
            else
                UsesStr_custom(garage, player);
        }
        if (IngameView_GetLoadVehicleScene(Owner(), player))
            return;
        if (!slot.entity)
            continue;
        if (!Slot(garage, player).tutorialAsset && (Pad(slot).pressed & kButtonBack))
        {
            EntityAvatarPitStop_SetGarageMode(garage, player, 1, 0);
            Group8221A350_824EA778(garage, player, 0, 0);
            continue;
        }
        if (slot.isLeaving)
        {
            if (!Game_IsLoading())
                continue;
            UsesStr_custom(garage, player);
        }
        if (Transitions_IsIdle())
            EntityAvatarPitStop_UpdateGarageTutorial(garage, player, world);
        const bool lit = StepMode(garage, player, world, slot.mode);
        if (i == 0)
        {
            WorldEnvironment* const environment = world->environment;
            EntitySceneControlRegionalLightsAnims_util(environment, lit ? 1 : 2, 0);
            EntitySceneControlRegionalLightsAnims_util(environment, lit ? 2 : 1, 1);
        }
        UsesStr_blueprintsdisplay_newconfirm_helper_824EFB68(garage, player, WorldStep(world));
        const ChallengesSlot& own = Slot(garage, player);
        const Vec4 turn = own.spawnedVehicle ? kBlockTurns[own.editor->turn] : kIdentity;
        // The Xbox doesn't look whether there is a bench vehicle.
        if (own.benchVehicle)
            UsesStr_blueprintsdisplay_newconfirm_helper_825E8008(own.benchVehicle, own.spawnedVehicle, &own.editor->heldOrigin, &turn);
        UsesStr_blueprintsdisplay_newconfirm_helper(garage, player, world);
        StepClearBench(garage, player, slot, WorldStep(world));
        if (slot.buttonHoldoffFrames)
            --slot.buttonHoldoffFrames;
    }
    const float release = WorldStep(world) * kReleaseSpeed;
    for (ChallengesSlot& slot : garage->slots)
        slot.spawnBlend = std::max(slot.spawnBlend - release, 0.0f);
}

// 0x824ECFB0
void EntityAvatarPitStop_GetClass_callback_helper(Challenges* garage, GameWorld* world)
{
    for (uint32_t i = 0; i < 2; ++i)
    {
        ChallengesSlot& slot = garage->slots[i];
        if (slot.mode && !slot.isEntering && !slot.isLeaving && !slot.isLeavingToMultiplayer && !slot.isLeavingToTestTrack)
        {
            Profile* const player = Session_GetLocalPlayerInSlot(i, false);
            if (!slot.packedSize)
                slot.packedSize = garage->packedSize;
            EntityAvatarPitStop_GetClass_callback_helper_824EA158(garage, player, world);
            if (slot.editor)
                entityMindPlayer_util(slot.editor, slot.pad, &slot.camera, WorldStep(world));
        }
        else if (slot.placesBenchVehicle)
        {
            Vec4 position;
            Vec4 rotation;
            float angles[3];
            Common_util_8254ED80(garage->world, nullptr, nullptr, slot.benchVehicle, slot.entityAngles[1], 1, slot.entity, &position,
                                 slot.entityPosition, &rotation);
            Euler_FromQuaternion(&rotation, 0, &angles[0], &angles[1], &angles[2]);
            Common_util_821D23E0(slot.benchVehicle, &position, angles, 0, 0);
            slot.placesBenchVehicle = 0;
            slot.benchVehicle = nullptr;
        }
    }
}

// 0x824ED498
void UsesStr_blueprintsdisplay_newconfirm_helper_824ED498(Challenges* garage, Profile* player)
{
    const ChallengesSlot& slot = Slot(garage, player);
    if (slot.tutorialAsset || Group8221A350_82555F50(player))
        return;
    GaragePartsDisplay_util_82633D78(slot.editor, 30, nullptr);
    EntityAvatarPitStop_SetGarageMode(garage, player, 9, 0);
    Class8215BD30_util_824F0208(garage, player, 28);
}

// 0x824ED540
void UsesStr_garage_player_d_helper(Challenges* garage)
{
    const auto point = [garage](uint16_t id)
    {
        const EntityAudioPoint10* const node = avatar_FindModelNodeById(garage->pitStop, id);
        return Add(garage->pitStop->position, Vec4{node->x, node->y, node->z, 0.0f});
    };
    garage->avatarPosition = point(37);
    garage->garagePosition = point(38);
    garage->pageCameraPositions[0] = point(27);
    garage->pageCameraPositions[2] = point(28);
    garage->pageCameraPositions[1] = point(29);
    garage->pageCameraPositions[3] = point(30);
    garage->pageCameraPositions[4] = point(31);
    garage->pageCameraTargets[0] = point(32);
    garage->pageCameraTargets[2] = point(33);
    garage->pageCameraTargets[1] = point(34);
    garage->pageCameraTargets[3] = point(35);
    garage->pageCameraTargets[4] = point(36);
}

// 0x824ED9B0
void EntityAvatarPitStop_util_824ED9B0(Challenges* garage, Profile* player)
{
    ChallengesSlot& slot = Slot(garage, player);
    EntityAvatarPitStop_SetGarageMode(garage, player, 0, 0);
    CameraSystem_RemoveCamera(&slot.camera);
    if (WorldPad* const pad = slot.pad)
    {
        World_DetachPad(garage->world, pad);
        pad->destroy(pad);
        slot.pad = nullptr;
    }
    if (Slot(garage, player).tutorialAsset)
        EntityAvatarPitStop_EndGarageTutorial(garage, player, 0);
    slot.spawnBlock = 0;
    if (slot.editor && slot.editor->player == player)
        slot.editor->player = nullptr;
    slot.entity = nullptr;
}

// 0x824EDA88
void EntityAvatarPitStop_GetClass_callback_helper_824EDA88(Challenges* garage, Profile* player, Entity* entity)
{
    ChallengesSlot& slot = Slot(garage, player);
    EntityAvatarPitStop_util_824EAF98(garage, player, entity);
    if (entity == slot.benchVehicle)
    {
        slot.benchVehicle = nullptr;
        EntityAvatarPitStop_SetGarageMode(garage, player, 1, 0);
    }
    if (entity == slot.spawnedVehicle)
    {
        slot.spawnedVehicle = nullptr;
        if (slot.mode == 6 && !Slot(garage, player).tutorialAsset)
            EntityAvatarPitStop_SetGarageMode(garage, player, 5, 0);
    }
    if (entity == slot.entity)
    {
        const bool inside = Challenges_Includes(garage, player);
        IngameView_HideGarage(player);
        IngameView_CloseLoadVehicle(player);
        IngameView_HideGarageModeDisplay(player);
        IngameView_HidePreviewer(player);
        Dialog_ClearAll(Level(garage)->dialogQueue);
        EntityAvatarPitStop_util_824ED9B0(garage, player);
        if (garage->holdsTransition)
        {
            if (--g_transitionHolds == 0)
                Transitions_RestoreAfterHold();
            garage->holdsTransition = 0;
        }
        slot.isEntering = 0;
        slot.isLeaving = 0;
        slot.isLeavingToMultiplayer = 0;
        slot.isLeavingToTestTrack = 0;
        slot.placesBenchVehicle = 0;
        if (inside)
            EntityAvatarPitStop_ExitGarage(garage, player);
    }
    for (Entity** it = InlineArray_Begin<Entity*>(garage->hiddenEntities); it < InlineArray_End<Entity*>(garage->hiddenEntities); ++it)
    {
        if (*it == entity)
        {
            InlineArray_Remove(&garage->hiddenEntities, it);
            return;
        }
    }
}

// 0x824EDC10
void EntityAvatarPitStop_HandleGarageMessage(Challenges* garage, const void* message, Profile* player)
{
    ChallengesSlot& slot = Slot(garage, player);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneAvatarInserted:
        if (slot.mode != 6 || !slot.awaitsSpawnedVehicle)
            break;
        if (slot.spawnedVehicle == static_cast<const AvatarMessage*>(message)->object)
            slot.awaitsSpawnedVehicle = 0;
        if (!slot.awaitsSpawnedVehicle && (slot.editor->mode == 5 || slot.editor->mode == 0))
            Common_util_8262D4D8(slot.editor, slot.benchVehicle, slot.spawnedVehicle, player, 1, nullptr, nullptr, 0);
        break;
    case kObjMsgSceneAvatarRemoved:
    {
        auto* const entity = static_cast<Entity*>(static_cast<const AvatarMessage*>(message)->object);
        if (slot.editor)
            Common_util_8262DF50(slot.editor, entity);
        EntityAvatarPitStop_GetClass_callback_helper_824EDA88(garage, player, entity);
        break;
    }
    case kObjMsgSceneCutsceneFree:
    {
        const void* const cutscene = static_cast<const WorldMessageObject*>(message)->object;
        if (slot.firstCutscene == cutscene)
            slot.firstCutscene = nullptr;
        if (slot.secondCutscene == cutscene)
            slot.secondCutscene = nullptr;
        break;
    }
    case kObjMsgBanjoSceneVehicleBreakUp:
    {
        const auto& breakUp = *static_cast<const VehicleBreakUpMessage*>(message);
        const uint32_t count = Array_Count(slot.otherVehicles);
        for (uint32_t i = 0; i < count; ++i)
        {
            if (reinterpret_cast<Entity* const*>(slot.otherVehicles->begin)[i] != breakUp.vehicle)
                continue;
            *static_cast<Entity**>(Array_Push(&slot.otherVehicles)) = breakUp.split;
            if (slot.spawnedVehicle == breakUp.split)
                slot.spawnedVehicle = nullptr;
        }
        if (slot.editor && !breakUp.groups)
            entityMindPlayer_util_8262E0A0(slot.editor, breakUp.vehicle, breakUp.split, &breakUp.origin,
                                           &breakUp.offset);
        break;
    }
    case kObjMsgBanjoSceneVehicleMerge:
        EntityAvatarPitStop_util_824EAF98(garage, player, static_cast<const VehicleMergeMessage*>(message)->vehicle);
        if (slot.editor)
            entityMindPlayer_util_82633230(slot.editor);
        break;
    default:
        break;
    }
}

// 0x824EDE38. The other viewport's cameras go, the player's avatar stands in the garage and what else is there hides.
void UsesStr_Container_GarageModeDisplay(Challenges* garage, Profile* player)
{
    constexpr float kFacing[3] = {0.0f, kPi, 0.0f}; // flt_82105EF4
    constexpr int32_t kModeDisplayScene = 66;
    constexpr int32_t kGarageState = 69;
    const uint32_t index = Player_SlotFromController(player);
    ChallengesSlot& slot = garage->slots[index];
    GameWorld* const world = garage->world;
    for (uint32_t i = 0; i < 2; ++i)
    {
        if (i == index)
            continue;
        garage->removedCameraPlayers[i] = Session_GetLocalPlayerInSlot(i, false);
        while (Camera* const camera = g_viewportCameraLists[i].first)
        {
            *static_cast<Camera**>(InlineArray_Push(&garage->removedCameras[i])) = camera;
            CameraSystem_RemoveCamera(camera);
        }
    }
    UsesStr_Container_GarageModeDisplay_helper(UIManager_Get());
    for (uint32_t i = 0; i < 2; ++i)
    {
        if (Profile* const other = Session_GetLocalPlayerInSlot(i, false))
            Common_util_823B9450(Owner(), other, 1);
    }
    if (garage->openCue)
        ScriptCommand_util(world->music, &garage->openCue, garage->cueVolume, 1);
    if (garage->secondOpenCue)
        ScriptCommand_util_8239FF98(world->music, &garage->secondOpenCue, garage->cueVolume);
    IngameView* const view = player ? IngameView_FromPlayer(Owner(), App_50_Top(Owner()), player) : nullptr;
    if (view)
        UIScene_LoadChildSceneIfNeeded(view, u"Container_GarageModeDisplay", kModeDisplayScene, &view->sceneIds[20],
                                       player, view->garageModeHideCount, nullptr, 0, 0);

    EntityAC8* const ac8 = slot.entity->body;
    ac8->flags->flags96 |= 0x10;
    Common_util_825424C8(world, nullptr, g_isOnline ? player : nullptr);
    if (g_isOnline)
    {
        const int32_t garages = g_garageCount;
        GarageBlockSets_Unload();
        if (!g_garageBlockSetsLoaded)
            GarageBlockSets_Load();
        if (garages)
            Group824FB820();
    }
    slot.isSaving = 0;
    slot.spawnedVehicle = nullptr;
    slot.benchVehicle = nullptr;
    slot.otherVehicles->end = slot.otherVehicles->begin;
    if (const AssetId blueprint = static_cast<AssetId>(g_unknownWorldState.garageBlueprint))
    {
        Group8221A350_824EB100(garage, player, &blueprint);
        slot.openedWithBlueprint = 1;
        if (index < 2 && Movie_SameAsset(&blueprint, &garage->fallbackBlueprints[index]))
            slot.hasUnsavedChanges = 1;
    }
    else
    {
        slot.openedWithBlueprint = 0;
    }
    Common_util_821D23E0(slot.entity, &garage->avatarPosition, kFacing, 0, 0);
    Common_util_822495A8(ac8, kGarageState);
    if (!slot.benchVehicle)
        Class8215BD30_util_824EB088(garage, player);
    slot.editor->player = player;
    slot.editor->world = world;
    entityMindPlayer_util_8262D5F8(slot.editor, player);
    EntityAvatarPitStop_SetGarageMode(garage, player, 1, 0);

    char name[128];
    String_Printf(name, sizeof(name), "garage_player_%d", index);
    WorldPad_CreateForUser(&slot.pad);
    slot.pad->bindProfile(slot.pad, player);
    World_AttachPad(world, slot.pad, name, 0, 0);
    CameraSystem_AddCamera(index, &slot.camera, 0);
    CameraList_SelectByName(index, name);

    const auto* const end = InlineArray_End<WorldObjectEntry>(world->objects);
    for (const auto* it = InlineArray_Begin<WorldObjectEntry>(world->objects); it < end; ++it)
    {
        auto* const entity = reinterpret_cast<Entity*>(it->object);
        const bool ours = !g_isOnline || !entity || IsLocal(entity);
        if (entity != slot.entity && entity != slot.benchVehicle && ours && EntityAvatarPitStop_util(entity, index, 1))
            *static_cast<Entity**>(InlineArray_Push(&garage->hiddenEntities)) = entity;
    }
    Group8221A350_8229D500(garage->pitStop, world, index);
    if (auto* const avatar = static_cast<Entity*>(world->background))
        avatar->isGarageOpen = 1;
    world->water->skipsDrawing[index] = 1;
    world->objectHolder->hidesAmbientEffects = 1;
    Group8221EEB8_824F00B0(garage, 1);
    if (!g_isOnline)
        UsesStr_Container_GarageModeDisplay_helper_824EFD70(garage, player);
    if (--g_transitionHolds == 0)
        Transitions_RestoreAfterHold();
    garage->holdsTransition = 0;
    slot.packedSize = 0;
    slot.isEntering = 0;
    slot.lastExitPage = 5;
    g_environmentConstants.lightColor = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
}

// 0x824EFAE8
bool UsesStr_blueprintsdisplay_newconfirm_callback_824EFAE8(Challenges* garage, Profile* player)
{
    Class8215BD30_util_824EAE58(garage, player, 1);
    Class8215BD30_util_824EAE58(garage, player, 0);
    Class8215BD30_util_824EAF38(garage, player);
    Class8215BD30_util_824EB088(garage, player);
    EntityAvatarPitStop_SetGarageMode(garage, player, 5, 0);
    return true;
}

// 0x824EFB68
void UsesStr_blueprintsdisplay_newconfirm_helper_824EFB68(Challenges* garage, Profile* player, float time)
{
    constexpr uint8_t kFlash = 0x40;
    constexpr float kFlashTime = 1.0f;
    ChallengesSlot& slot = Slot(garage, player);
    Entity* const vehicle = slot.benchVehicle;
    const int32_t groups = slot.blockGroupCount;
    const int32_t joined = slot.blockGroupsAreJoined;
    slot.blockGroupsAreStale = 1;
    // The Xbox doesn't look whether there is a bench vehicle here, though it does below.
    if (vehicle && vehicle->world)
    {
        slot.blockGroupCount = Vehicle_BuildBlockGroups(vehicle);
        slot.blockGroupsAreStale = 0;
        slot.blockGroupsAreJoined = UsesStr_blueprintsdisplay_newconfirm_helper_825D99E0(vehicle);
    }
    const bool apart = slot.blockGroupCount > 1 && !slot.blockGroupsAreJoined;
    if (groups != slot.blockGroupCount || joined != slot.blockGroupsAreJoined)
    {
        slot.nextFlashTime = kFlashTime;
        slot.flashingGroup = 0;
        if (UIScene* const scene = IngameView_GetGarageModeDisplayScene(Owner(), player))
            XuiElementSetShow(static_cast<GarageModeDisplay*>(scene)->disconnectedWarningIcon, apart);
    }
    if (!apart)
    {
        slot.nextFlashTime = kFlashTime;
    }
    else
    {
        slot.nextFlashTime -= time;
        if (slot.nextFlashTime < 0.0f)
        {
            slot.flashingGroup = (slot.flashingGroup + 1) % slot.blockGroupCount;
            slot.nextFlashTime = kFlashTime;
        }
    }
    if (!vehicle)
        return;
    const InlineArray& lists = vehicle->blockGroups;
    for (int32_t group = 0; group < slot.blockGroupCount; ++group)
    {
        const Array* const blocks = lists.end != lists.data ? InlineArray_Begin<Array*>(lists)[group] : nullptr;
        if (!blocks)
            continue;
        for (auto* it = reinterpret_cast<VehicleBlock* const*>(blocks->begin);
             it < reinterpret_cast<VehicleBlock* const*>(blocks->end); ++it)
        {
            if (apart && group == slot.flashingGroup)
                (*it)->drawFlags |= kFlash;
            else
                (*it)->drawFlags &= static_cast<uint8_t>(~kFlash);
        }
    }
}

// 0x824EFD70. The first two visits each show a dialog, which hides the player's menus until it ends.
void UsesStr_Container_GarageModeDisplay_helper_824EFD70(Challenges* garage, Profile* player)
{
    constexpr uint32_t kFirstVisitFlag = 1047;
    constexpr uint32_t kSecondVisitFlag = 1048;
    const bool second = HasFlag(player, kFirstVisitFlag);
    if (second && HasFlag(player, kSecondVisitFlag))
        return;
    garage->visitDialogId = Common_util_823F0890(Level(garage)->dialogQueue, second ? &garage->secondVisitDialog : &garage->firstVisitDialog, nullptr,
                                          player, "", 0, nullptr, 0, nullptr, 0, 0, 0, 0);
    Player_SetFlag(player, 0, second ? kSecondVisitFlag : kFirstVisitFlag, true);
    HoldMenus(player, 1);
}

// 0x824F00B0
void Group8221EEB8_824F00B0(Challenges* garage, int32_t on)
{
    constexpr float kAngles[3] = {0.7853982f, -kPi, 1.0f};
    GameWorld* const world = garage->world;
    WorldEnvironment* const environment = world->environment;
    LightProbes* const probes = world->lightProbes;
    if (on)
    {
        s_savedLightProbeSetting = probes->isOn;
        Group8221EEB8(environment, 0x464646FF, 0xFFFFFFFF, kAngles, 0xFFFF80FF, world, 0x000000FF, 1.0f, 0.33000001f,
                      1.0f, 100.0f, 0.0f, 0.0f, 1.0f, 100.0f, 0.05f, 1.0f, 1.018f, 2.0f, 0.4f);
        if (!probes->isOn)
            return;
        probes->isOn = 0;
    }
    else
    {
        environment->recordIndex = 0;
        if (probes->isOn == s_savedLightProbeSetting)
            return;
        probes->isOn = s_savedLightProbeSetting;
    }
    WorldMessage message{};
    WorldMessage_Init(&message, kObjMsgSceneLightingUpdated);
    Common_util_8220B828(probes->world, &message);
}

// 0x824F0810
void Group8221A350_824F0810(Challenges* garage, Profile* player)
{
    if (Group8221A350_82555F50(player))
        return;
    GaragePartsDisplay_util_82633D78(Slot(garage, player).editor, 28, nullptr);
    EntityAvatarPitStop_SetGarageMode(garage, player, 5, 0);
}

// 0x824F1838
void UsesStr_blueprintsdisplay_newconfirm_helper_824F1838(Challenges* garage, Profile* player)
{
    const ChallengesSlot& slot = Slot(garage, player);
    const uint32_t pressed = Pad(slot).pressed;
    if (pressed & kButtonA)
    {
        EntityAvatarPitStop_PromptLeaveDiscardVehicleNoSeat(garage, player);
        return;
    }
    if (pressed & kButtonB)
        EntityAvatarPitStop_SetGarageMode(garage, player, slot.previousMode, 0);
    GaragePartsDisplay_util_824EB910(garage, player, 1, 0);
}

// 0x824FB820. A block without a model leaves the list.
void Group824FB820()
{
    auto* entry = InlineArray_Begin<GarageBlock>(g_garageBlocks);
    while (entry < InlineArray_End<GarageBlock>(g_garageBlocks))
    {
        Vec4 centre;
        float radius;
        entry->model = ComponentSelection_util(reinterpret_cast<const ObjCreateParams*>(entry->asset), 1, &centre,
                                               &radius, 0);
        if (entry->model)
        {
            entry->modelRadius = radius;
            entry->modelCentre = centre;
            ++entry;
        }
        else
        {
            Asset_Release(entry->asset);
            InlineArray_Remove(&g_garageBlocks, entry);
        }
    }
}

// 0x82555F50
bool Group8221A350_82555F50(Profile* player)
{
    const auto* const scene = static_cast<const GaragePartsDisplay*>(IngameView_GetGarageScene(Owner(), player));
    if (!scene)
        return false;
    return scene->mainState == 1 || scene->mainState == 3 || scene->pageState == 1 || scene->pageState == 3;
}

namespace
{
// Two block groups a connecting block joins.
struct GroupPair
{
    int32_t first;  // 0x00
    int32_t second; // 0x04
};
} // namespace

// 0x825D99E0
bool UsesStr_blueprintsdisplay_newconfirm_helper_825D99E0(Entity* vehicle)
{
    constexpr uint32_t kConnects = 0x800;
    const int32_t groups = vehicle->blockGroups.count;
    if (groups <= 1)
        return true;
    InlineArray pairs;
    InlineArray_Init(&pairs, sizeof(GroupPair), 10, 0);
    for (const Entity_1498* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        if (!(entry->flags & kConnects))
            continue;
        VehicleMessageConnectedVehicle message{};
        WorldMessage_Init(&message, kVehicleMsgGetConnectedVehicle);
        reinterpret_cast<WorldActorObject*>(entry->block)->vf3(&message);
        if (message.vehicle == vehicle && message.block)
            *static_cast<GroupPair*>(InlineArray_Push(&pairs)) = {entry->block->group, message.block->group};
    }
    InlineArray visited;
    InlineArray_Init(&visited, sizeof(int32_t), 40, 0);
    bool joined = true;
    for (int32_t group = 1; joined && group < groups; ++group)
    {
        visited.count = 0;
        visited.end = visited.data;
        *static_cast<int32_t*>(InlineArray_Push(&visited)) = 0;
        joined = UsesStr_blueprintsdisplay_newconfirm_helper_825D9B30(0, group, &pairs, &visited);
    }
    InlineArray_Free(&visited);
    InlineArray_Free(&pairs);
    return joined;
}

// 0x825D9B30. Whether the pairs lead from the one group to the other past none in visited.
bool UsesStr_blueprintsdisplay_newconfirm_helper_825D9B30(int32_t from, int32_t to, const InlineArray* pairs,
                                                          InlineArray* visited)
{
    for (const GroupPair* pair = InlineArray_Begin<GroupPair>(*pairs); pair < InlineArray_End<GroupPair>(*pairs);
         ++pair)
    {
        if (pair->first == pair->second || (pair->first != from && pair->second != from))
            continue;
        const int32_t next = pair->first == from ? pair->second : pair->first;
        if (next == to)
            return true;
        const int32_t* const end = InlineArray_End<int32_t>(*visited);
        if (std::find(InlineArray_Begin<int32_t>(*visited), InlineArray_End<int32_t>(*visited), next) != end)
            continue;
        *static_cast<int32_t*>(InlineArray_Push(visited)) = next;
        if (UsesStr_blueprintsdisplay_newconfirm_helper_825D9B30(next, to, pairs, visited))
            return true;
    }
    return false;
}

// 0x825E8008
void UsesStr_blueprintsdisplay_newconfirm_helper_825E8008(Entity* vehicle, Entity* held, const uint32_t* cell,
                                                          const Vec4* turn)
{
    VehicleBlockGrid& grid = vehicle->blockGrid;
    uint32_t low = 0;
    uint32_t high = LastCell(&grid);
    if (held)
    {
        const uint32_t first = *cell;
        uint32_t last = LastCell(&held->blockGrid);
        vehicleBlock_util_82367368(&last, turn, &last);
        last = PackedGridPos_Add(last, first);
        PackedGridPos_Min(&low, &low, &first);
        PackedGridPos_Min(&low, &low, &last);
        PackedGridPos_Max(&high, &high, &first);
        PackedGridPos_Max(&high, &high, &last);
    }
    const Vec4 middle = Scale(vehicleBlock_util_82367190(&low, &high), 0.5f);
    if (grid.centreIsStale)
        VehicleBlockGrid_UpdateWeightedCentroid(&grid);
    vehicle->heldOffset = Sub(grid.centre, middle);
    vehicle->heldOffset.y = 0.0f;
}

// 0x822D5AB8. Places the cutscene's path at the point, with its actors and the avatar where its time has them.
void UsesStr_blueprintsdisplay_newconfirm_helper_822D5AB8(Cutscene* cutscene, const Vec4* position)
{
    cutscene->cameraOrigin = *position;
    const float time = (cutscene->isCameraCut ? cutscene->cameraCutTime : cutscene->time) / cutscene->length;
    Cutscene_UpdateActors(cutscene, cutscene->player->world, time);
    if (cutscene->avatar)
    {
        Common_util_821B8AD0(cutscene->avatar, &cutscene->cameraScale, 0);
        Common_util_822084C8(cutscene->avatar, 0, time);
    }
}

// 0x824D0C48
void UsesStr_Container_GarageModeDisplay_helper(UIManager* manager)
{
    constexpr uint32_t kFirstClass = 9;
    constexpr uint32_t kLastClass = 11;
    if (!g_isOnline)
        return;
    for (uint32_t index = kFirstClass; index <= kLastClass; ++index)
    {
        MultiplayerObjectMap& objects = Common_util_82266F78(manager->slaveParty->netObjects->localObjectsByClass, index);
        for (auto it = objects.begin(); it != objects.end();)
        {
            MultiplayerObject* const object = it->second;
            ++it;
            if (object)
                object->vf0(1);
        }
    }
}
