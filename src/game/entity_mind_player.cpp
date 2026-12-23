#include "game/entity_mind_player.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <iterator>

#include "core/asset_id.h"
#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/achievements.h"
#include "game/actor.h"
#include "game/actor_body.h"
#include "game/actor_body_physics.h"
#include "game/actor_body_reach.h"
#include "game/app.h"
#include "game/banjoactor_ride.h"
#include "game/banjoactor_ride.h"
#include "game/blueprint_save.h"
#include "game/camera.h"
#include "game/camera_modes.h"
#include "game/challenge_start.h"
#include "game/challenges.h"
#include "game/entity_math.h"
#include "game/entity_mind_common.h"
#include "game/entity_mind_navigation.h"
#include "game/entity_states.h"
#include "game/entity_strategy.h"
#include "game/game_callback3.h"
#include "game/game_mode.h"
#include "game/hud_indicators.h"
#include "game/ingame_view.h"
#include "game/input.h"
#include "game/level_elements.h"
#include "game/level_load.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/model_textures.h"
#include "game/mp_menu_stack.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/net_vehicle_fields.h"
#include "game/party_party.h"
#include "game/player_camera.h"
#include "game/player_stats.h"
#include "game/profiles.h"
#include "game/render_spatial.h"
#include "game/scene_control_common.h"
#include "game/select_effect.h"
#include "game/session.h"
#include "game/state_common.h"
#include "game/state_drive.h"
#include "game/state_ground.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_boat.h"
#include "game/vehicle_editor.h"
#include "game/vehicle_editor_modes.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_placement.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"
#include "game/world_step.h"
#include "libraries/xui.h"

using actor_state::Flag;
using camera_modes::Add;
using camera_modes::Scale;
using camera_modes::Sub;
using entity_mind::Destination;
using entity_mind::WalkByGoal;
using entity_mind::WriteSample;

namespace
{
constexpr int32_t kObjMsgAvatarSetEnclosedArea = 59; // objMsgId_Avatar_SetEnclosedArea
constexpr int32_t kVehicleType = 267;
constexpr int32_t kIndicatorSave = 119; // the indicator of a vehicle whose blueprint can be taken
constexpr int32_t kIndicatorSeat = 113; // and of a seat with flags' bit 1
constexpr float kButtonTimeMax = 5.0f;    // flt_82104B08
constexpr uint32_t kFlagEditSeen = 0x5AA;   // the player's progress flags of the two dialogs
constexpr uint32_t kFlagRepairSeen = 0x5AB;
constexpr uint32_t kFlagStats[3] = {0x591, 0x594, 0x597}; // unk_82123A4C, three levels each
constexpr uint32_t kEditGroups = 65533; // the world's groups held while it edits
constexpr uint32_t kSeatSeen = 1;       // EntityMindPlayer::seatFlags
constexpr uint32_t kSeatChecking = 2;
constexpr int32_t kEditCue = 6; // the editor's sounds as something is to be added to a vehicle, and no more
constexpr int32_t kEditEndCue = 7;
constexpr int32_t kJoinCue = 38;
constexpr uint32_t kFits = 1;   // ActorReachRecord::reattachAnswer: it can go back on, and join there
constexpr uint32_t kJoins = 2;
constexpr int32_t kCameraEdit = 4;    // the camera modes, EntityAC8::cameraMode
constexpr int32_t kCameraShape = 5;
constexpr int32_t kCameraFirstPerson = 10;
constexpr Vec4 kZero{0.0f, 0.0f, 0.0f, 0.0f};
constexpr Vec4 kIdentity{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation

struct SetEnclosedAreaMessage : WorldMessage // 8 bytes on the Xbox
{
    int32_t area; // 0x04
};
struct VehicleBreakUpMessage : WorldMessage // objMsgId_Banjo_Scene_Vehicle_BreakUp, 24 bytes on the Xbox
{
    Entity* vehicle; // 0x04
    uint32_t origin; // 0x08, how far the vehicle's blocks moved
    Entity* split;   // 0x0C
    uint32_t offset; // 0x10, the split vehicle's packed cell on the vehicle
    int32_t groups;  // 0x14
};

App_50* Owner()
{
    return g_app->layoutStack;
}

bool Editing(const VehicleEditor* editor)
{
    return editor->mode != 5 && editor->mode != 0;
}

// Whether something else has hold of its body.
bool BodyBusy(const EntityAC8* body)
{
    return body->noInputThisStep || body->noInputCount || body->noInputTime > 0.0f;
}

// Whether the game is online with the UI ready for it.
bool Online()
{
    return g_isOnline && UIManager_Get()->isInLobby;
}

bool SavingBlueprint()
{
    const BlueprintSaveState* const state = entityStateSaveBlueprint_GetState();
    return std::any_of(std::begin(state->blueprints), std::end(state->blueprints), [](const void* block) { return block; });
}

int32_t CameraMode(const EntityAC8* body)
{
    return body->placesCamera || body->cameraModeOverride ? body->cameraModeOverride : body->cameraMode;
}

void QueueDialog(const GameWorld* world, const AssetId* dialog, Profile* player, int32_t ownScene = 0)
{
    Common_util_823F0890(world->level->dialogQueue, dialog, nullptr, player, "", 1, nullptr, ownScene, nullptr, 0, 0, 0, 0);
}

void ShowIndicator(Entity* entity, int32_t type, Entity* on, const Vec4* position = nullptr)
{
    Common_util_823D06F8(entity, type, reinterpret_cast<Object*>(on), position, 0);
}

// Lets go of the vehicle something was to be added to.
void DropAddTo(EntityMindPlayer* mind)
{
    Entity* const vehicle = mind->addToVehicle;
    if (!vehicle)
        return;
    const Vec4 position = vehicle->position;
    if (--vehicle->addingCount == 0 && mind->editor)
        GaragePartsDisplay_util_82633D78(mind->editor, kEditEndCue, &position);
    mind->addToVehicle = nullptr;
}

void StopBeam(EntityMindPlayer* mind)
{
    if (!mind->editBeam)
        return;
    GravityGunBeam_Stop(mind->editBeam);
    mind->editBeam = nullptr;
}

void RemoveCamera(PlayerCamera* camera)
{
    if (!camera->isAdded)
        return;
    CameraSystem_RemoveCamera(&camera->camera);
    camera->isAdded = 0;
}

// The camera takes the box in, as well as any it has.
void GrowBox(PlayerCamera* camera, const Vec4& min, const Vec4& max)
{
    if (camera->hasFramedBox)
    {
        Vec4& low = camera->framedLow;
        Vec4& high = camera->framedHigh;
        low = Vec4{std::min(low.x, min.x), std::min(low.y, min.y), std::min(low.z, min.z), std::min(low.w, min.w)};
        high = Vec4{std::max(high.x, max.x), std::max(high.y, max.y), std::max(high.z, max.z), std::max(high.w, max.w)};
    }
    else
    {
        camera->framedLow = min;
        camera->framedHigh = max;
    }
    camera->hasFramedBox = 1;
}

// Goes back to the distance the camera was at before the view was held.
void RestoreDistance(PlayerCamera* camera)
{
    if (camera->userDistance != 2)
        return;
    const auto held = [](int32_t distance) { return distance >= 0 && distance <= 2; };
    int32_t distance = camera->distance;
    if (held(distance))
        distance = camera->previousDistance;
    if (!held(distance))
        camera->userDistance = static_cast<uint32_t>(distance);
}

bool ViewHeld(const PlayerCamera* camera)
{
    return camera->frameFlags & 0x100 || camera->distance == 2;
}

// Whether the vehicle is on water, by its boat.
float BoatOnWater(const Entity* vehicle)
{
    constexpr int32_t kBoat = 2; // 0x1068
    const Entity_1060* const boat = vehicle->controllers[kBoat];
    return boat ? boat->activity : 0.0f;
}

int32_t EnterState(EntityAC8* body, int32_t state)
{
    if (state)
        Common_util_822495A8(body, state);
    return kActorGoalDone;
}

const ActorBodyClass* BodyClass(const EntityAC8* body)
{
    return reinterpret_cast<const ActorBodyClass*>(body->objectClass);
}

// A walking goal is over once the mind is near enough, whatever the walk says.
int32_t EndWalk(Entity_AC4* mind, const Vec4* point, int32_t result)
{
    if (result != kActorGoalRunning)
        return result;
    return entityMindHuman_util_8224B558(mind, point) ? kActorGoalDone : result;
}

// Whether the last goal failed, for one that then doesn't try.
bool GivesUp(const Entity_AC4* mind, ActorGoal* goal)
{
    return ActorGoal_Param<int32_t>(goal, 0x60) && mind->lastGoalResult == kActorGoalFailed;
}

// Whether the vehicle's blueprint is held back, by its net object or its player's.
bool BlueprintLocked(const Entity* vehicle)
{
    constexpr uint32_t kPlayerClass = 1;
    if (vehicle->netObject)
        return static_cast<VehicleNetFields*>(vehicle->netObject->fields)->isBlueprintLocked.vf14() != 0;
    if (!vehicle->ownerPlayer)
        return false;
    for (const auto& [key, object] : Common_util_82266F78(g_partyParty->netObjects->objectsByClass, kPlayerClass))
    {
        if (object->profile == vehicle->ownerPlayer)
            return static_cast<PartyPlayerFieldBlock*>(object->fields)->isBlueprintLocked.vf14() != 0;
    }
    return false;
}

// Whether the player can take a copy of the vehicle's blueprint, a second after the last at the soonest.
bool CanTakeBlueprint(const EntityAC8* body, const Entity* vehicle, Profile* player)
{
    constexpr int32_t kWhile[5] = {kActorBodyFlagIntoStand, kActorBodyFlagIsStanding, kActorBodyFlagIsSwimming,
                                   kActorBodyFlagIsSwimmingSurface, kActorBodyFlagIsWaking}; // dword_8214B0DC
    if (!Common_util_821DE6D8(body, kWhile, static_cast<int32_t>(std::size(kWhile))))
        return false;
    if (BlueprintLocked(vehicle) || !player || player->isGuest)
        return false;
    const BlueprintSaveState* const state = entityStateSaveBlueprint_GetState();
    const uint32_t slot = Player_SlotFromController(player);
    return !state->blueprints[slot] && Time_SinceStartup() - state->freedTimes[slot] >= 1.0f;
}
} // namespace

// 0x8243C7A0
void entityMindPlayer_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityMindPlayer);
    sizes->paramsSize = sizeof(EntityMindPlayerParams);
}

// 0x8243C7B8
const ObjectClass* EntityMindPlayer_GetClass()
{
    static const ActorMindClass objectClass = {{entityMindPlayer_GetSize, entityMindPlayer_Init,
                                                entityMindPlayer_Destroy, entityMindPlayer_HandleMessage, nullptr},
                                               entityMindPlayer_Slot5,
                                               entityMindPlayer_Slot6,
                                               entityMindPlayer_Slot7,
                                               entityMindPlayer_Slot8,
                                               actorMind_Slot9};
    return &objectClass;
}

// 0x8243E080
int32_t entityMindPlayer_Init(Object* object, const ObjCreateParams* createParams)
{
    auto* const mind = static_cast<EntityMindPlayer*>(object);
    const auto* const params = static_cast<const EntityMindPlayerParams*>(createParams);
    Entity* const entity = mind->entity;
    EntityAC8* const body = entity->body;
    entity->noChangeDialogId = params->changeRefusedDialog;
    mind->firstEditDialog = params->firstEditDialog;
    mind->firstRepairDialog = params->firstRepairDialog;
    mind->editor = entityMindPlayer_util_8262D128(entity, nullptr, &params->editorParams, -1.0f);
    mind->stopsLevelClock = 0;
    if (params->cameraMode)
    {
        body->previousCameraMode = body->cameraMode;
        body->cameraMode = params->cameraMode;
    }

    Vec4 position = entity->position;
    position.y += body->entity->modelScale * body->height * body->entity->scaleY * 0.5f;
    float angles[3];
    Common_util_82217FD0(entity, angles);
    const Vec4 eye =
        cameraModeGame_util_8221EEB8(position, -0.78539819f, angles[1] + entity_mind::kPi, 10.0f);
    float pitch;
    float yaw;
    Vector3_ToPitchYaw(&pitch, &yaw, Sub(position, eye));
    const float cameraAngles[3] = {-pitch, yaw + entity_mind::kPi, 0.0f};
    entity->camera = PlayerCamera_Create("player_embedded", &params->cameraSettings, &eye, cameraAngles);

    mind->enterIndicator = WorldChallenges_FindSortedName_wrapper(params->enterIndicatorName);
    mind->editIndicator = WorldChallenges_FindSortedName_wrapper(params->editIndicatorName);
    mind->attachIndicator = WorldChallenges_FindSortedName_wrapper(params->attachIndicatorName);
    mind->climbPoleIndicator = WorldChallenges_FindSortedName_wrapper(params->climbPoleIndicatorName);
    mind->seatFlags = 0;
    mind->togglesGarage = 0;
    mind->spawnsPickedVehicle = 0;
    body->regenerationTime = 0.0f;
    body->regeneratesHealth = 1;
    entityMindPlayer_util_822D96B0(entity->model ? static_cast<ModelAsset*>(*entity->model) : nullptr, 1);
    return 1;
}

// 0x8243E268
void entityMindPlayer_Destroy(Object* object)
{
    auto* const mind = static_cast<EntityMindPlayer*>(object);
    if (mind->editor)
    {
        entityMindPlayer_util_8262D3B8(mind->editor);
        mind->editor = nullptr;
    }
    StopBeam(mind);
}

// 0x821C4720
void entityMindPlayer_HandleMessage(Object* object, void* data)
{
    auto* const mind = static_cast<EntityMindPlayer*>(object);
    Entity* const entity = mind->entity;
    PlayerCamera* const camera = entity->camera;
    VehicleEditor* const editor = mind->editor;
    const auto showHud = [mind, entity]
    {
        IngameView_ShowMap(entity->player);
        IngameView_ShowBanjoHealthIndicator(entity->player);
        mind->showsMapAndHealth = 1;
    };
    switch (static_cast<const WorldMessage*>(data)->type)
    {
    case kObjMsgAvatarMoveToPosition:
        if (camera)
        {
            entity->body->cameraModeOverride = 0;
            camera->viewJumped = 1;
            camera->modeJumped = 1;
        }
        break;
    case kObjMsgAvatarSceneInsert:
        entityMindPlayer_HandleMessage_helper_8243E2C8(mind, entity);
        break;
    case kMsgActorFallCrashLand:
        entityMindPlayer_HandleMessage_helper(mind, 3);
        break;
    case kObjMsgActorFlippedObject:
        entityMindPlayer_HandleMessage_helper(mind, 4);
        break;
    case kMsgActorHitConnectedNoReact:
        entityMindPlayer_HandleMessage_helper(mind, 1);
        break;
    case kObjMsgActorTranslateInputsToCamRelative:
    {
        const auto* const message = static_cast<const WorldMessageTranslateInputs*>(data);
        entityMindPlayer_shared(mind, message->inputs, message->angle);
        break;
    }
    case kMsgActorBodyHavokConstraintBroken:
        if (Editing(editor))
            UsesStr_return_to_garage(mind);
        break;
    case kObjMsgSceneActorHit:
    {
        const auto* const message = static_cast<const WorldMessageActorHit*>(data);
        if (message->actor == entity || (message->attacker == entity && message->unk18))
            entityMindPlayer_HandleMessage_helper(mind, message->unk10 ? 2 : 1);
        break;
    }
    case kObjMsgSceneActorHitInvulnerable:
    {
        const auto* const message = static_cast<const WorldMessageActorHit*>(data);
        if (message->attacker == entity && message->unk0C)
            entityMindPlayer_HandleMessage_helper(mind, 1);
        break;
    }
    case kObjMsgSceneAvatarRemoved:
    {
        const auto* const message = static_cast<const WorldMessageAvatarInserted*>(data);
        auto* const removed = static_cast<Entity*>(message->object);
        if (removed == mind->addToVehicle)
            mind->addToVehicle = nullptr;
        if (removed == mind->editedVehicle)
        {
            if (Editing(editor))
                UsesStr_return_to_garage(mind);
            mind->editedVehicle = nullptr;
        }
        if (editor)
            Common_util_8262DF50(editor, removed);
        if (removed == entity)
            message->world->players[entity->player->padIndex].entity = nullptr;
        break;
    }
    case kObjMsgSceneBegin:
        showHud();
        entityMindPlayer_util_8262DFC8(editor, entity->world, entity->player, 1);
        break;
    case kObjMsgSceneDisplayModeChanged:
        if (mind->showsMapAndHealth)
            showHud();
        break;
    case kObjMsgSceneEnd:
    {
        constexpr int32_t kMapScene = 19;    // IngameView::sceneIds, 0x10C
        constexpr int32_t kHealthScene = 23; // 0x11C
        Profile* const player = entity->player;
        IngameView_HideButtonMenu(player, -1, 1);
        SceneTable_ForEach(g_app->sceneTable, UIScene_CloseIfId, mind);
        editor->vehicle = nullptr;
        editor->held = nullptr;
        if (editor->marker)
        {
            editor->marker->isStopped = 1;
            editor->marker = nullptr;
        }
        for (const int32_t scene : {kMapScene, kHealthScene})
        {
            App_50_Entry* const top = App_50_Top(Owner());
            if (!player || !top)
                continue;
            if (IngameView* const view = IngameView_FromPlayer(Owner(), top, player))
                UIScene_CloseSceneHandle(view, &view->sceneIds[scene], 0);
        }
        mind->showsMapAndHealth = 0;
        RemoveCamera(camera);
        if (entity->outline)
        {
            entity->outline->isFinished = 1;
            entity->outline = nullptr;
        }
        break;
    }
    case kObjMsgSceneStackDemotion:
        if (camera)
            RemoveCamera(camera);
        break;
    case kObjMsgSceneStackPromotion:
        if (camera)
        {
            CameraSystem_AddCamera(Player_SlotFromController(entity->player), &camera->camera, 0);
            camera->isAdded = 1;
        }
        if (!g_isOnline || g_unknownWorldState.hasBuiltVehicle)
            Common_util_825424C8(entity->world, nullptr, entity->player);
        if (g_unknownWorldState.hasBuiltVehicle)
            mind->spawnsPickedVehicle = 1;
        break;
    case kMsgBanjoActorVehicleSeatChecking:
        mind->seatFlags |= kSeatChecking;
        break;
    case kVehicleMsgVehicleImpact:
    {
        Entity* const vehicle = entity->ride;
        if (static_cast<const VehicleMessageImpact*>(data)->vehicle == vehicle && vehicle->rumbleCooldown == 0.0f)
        {
            vehicle->rumbleTime += 1.0f;
            entityMindPlayer_HandleMessage_helper(mind, 1);
        }
        break;
    }
    case kObjMsgBanjoSceneVehicleBreakUp:
    {
        const auto* const message = static_cast<const VehicleBreakUpMessage*>(data);
        mind->editedVehicle = message->groups ? editor->vehicle
                                       : entityMindPlayer_util_8262E0A0(editor, message->vehicle, message->split,
                                                                        &message->origin, &message->offset);
        break;
    }
    case kObjMsgBanjoSceneVehicleMerge:
        entityMindPlayer_util_82633230(editor);
        break;
    }
    actorMind_HandleMessage(mind, data);
}

// 0x8243C858
void entityMindPlayer_HandleMessage_helper(EntityMindPlayer* mind, int32_t kind)
{
    constexpr int32_t kEffects[4] = {0x5B, 0x5C, 0x56, 0x57};
    Entity* const entity = mind->entity;
    const GameWorld* const world = entity->world;
    if (!world->padListCount)
        return;
    for (const WorldPad* pad = World_CurrentPadList(world)->pad; pad; pad = pad->next)
    {
        if (pad == entity->pad)
        {
            Common_util_823A5580(entity, kEffects[kind - 1], &entity->position);
            return;
        }
    }
}

// 0x8243E2C8
void entityMindPlayer_HandleMessage_helper_8243E2C8(EntityMindPlayer* mind, Entity* entity)
{
    constexpr uint16_t kStartElement = 12;
    constexpr float kNearSq = 2500.0f;
    constexpr int32_t kPlayerScene = 3;
    GameWorld* const world = entity->world;
    if (!entity->unkBEC[1])
    {
        auto* const entry = static_cast<WorldPlayerActor*>(InlineArray_Push(&world->playerActorArray));
        entry->actor = entity;
        entry->type = entity->tag;
        entry->kind = entity->entityKind;
        entity->unkBEC[1] = 1;
    }

    Profile* player;
    if (g_isOnline)
    {
        player = entity->player;
    }
    else
    {
        if (g_demoFlag[0] && !g_session.hasFirstPlayer)
            Common_util_82286B88(-1);
        player = g_session.players[0];
        Common_util_8227D818(entity, player);
    }
    actor_SetSceneMode(entity, kPlayerScene);
    world->players[player->padIndex].entity = entity;

    for (uint32_t kind = 0; kind < std::size(kFlagStats); ++kind)
    {
        int32_t level = 3;
        while (level > 0 && !scene_control::HasFlag(entity->player, kFlagStats[kind] + level - 1))
            --level;
        entityMindPlayer_util_823CEDC8(entity->body, kind, level);
    }

    PlayerCamera* const camera = entity->camera;
    const LevelElementLists* const lists = world->elementLists;
    uint16_t nearest = 0;
    float nearestSq = FLT_MAX;
    for (uint16_t id = LevelElements_FindIdByType(lists, kStartElement, true, 0, false); id;
         id = LevelElements_FindNextIdByType(lists, id, kStartElement, true, 0))
    {
        Vec4 position;
        Common_util_823936E0(lists, id, &position);
        const float distanceSq = entity_strategy::DistanceSq(entity->position, position);
        if (distanceSq < nearestSq)
        {
            nearestSq = distanceSq;
            nearest = id;
        }
    }
    if (nearest)
    {
        const LevelElement* const element = LevelElements_FindById(lists, nearest);
        const Vec4 position{element->position[0], element->position[1], element->position[2], 0.0f};
        if (entity_strategy::DistanceSq(entity->position, position) < kNearSq)
        {
            const float angles[3] = {-element->anglesAndScale[0], element->anglesAndScale[1] + entity_mind::kPi, element->anglesAndScale[2]};
            camera->camera.position = position;
            camera->appliedView.position = position;
            camera->modeView.position = position;
            entityMindPlayer_util_822C0A90(camera, angles);
            const Vec4 rotation = Quat_Normalize(Quat_FromEuler(angles));
            Common_util_821B8DF8(&camera->camera, &rotation);
            camera->appliedView.rotation = rotation;
        }
    }
    CameraSystem_AddCamera(Player_SlotFromController(player), &camera->camera, 0);
    camera->isAdded = 1;
    entity->outline = new SelectEffect(world);
}

// 0x8243DF80
void entityMindPlayer_shared(EntityMindPlayer* mind, float* stick, float angle)
{
    Vec4 way;
    entityMindPlayer_util_8221E908(&mind->entity->camera->camera, &way);
    const float length = std::min(std::sqrt(stick[0] * stick[0] + stick[1] * stick[1]), 1.0f);
    if (length == 0.0f)
        return;
    const float stickAngle = stick[0] == 0.0f && stick[1] == 0.0f ? 0.0f : Math_Atan2(stick[1], stick[0]);
    float yaw = 0.0f;
    Vector3_ToYaw(&yaw, way);
    way = Common_util_82208AE8(kZero, yaw - entity_mind::kHalfPi + stickAngle - angle, length);
    stick[0] = way.z;
    stick[1] = way.x;
}

// 0x821C4CC8
void entityMindPlayer_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld* world, WorldPad* pad)
{
    auto* const mind = static_cast<EntityMindPlayer*>(object);
    Profile* const player = entity->player;
    g_rumbleMotors[player->padIndex].position = entity->position;
    mind->ranInteractiveGoal = 0;
    actorMind_Slot5(mind, body, entity, world, pad);
    if (Common_util_822012A8(entity))
    {
        entityMindPlayer_Slot5_helper(mind, entity, body);
        entityMindPlayer_Slot5_helper_8243DCB8(mind, entity, body, world);
    }
    if (mind->togglesGarage)
    {
        entityMindPlayer_util_82547F10(world, entity, player);
        mind->togglesGarage = 0;
    }
    mind->seatFlags &= ~kSeatChecking;
}

// 0x8243D8F0. Points out the seat of the vehicle in reach while the seats are checked.
void entityMindPlayer_Slot5_helper(EntityMindPlayer* mind, Entity* entity, EntityAC8* body)
{
    if (!mind->enterIndicator)
        return;
    const Entity* const vehicle = entity->boardingVehicle;
    if (!vehicle)
    {
        mind->seatFlags &= ~kSeatSeen;
        return;
    }
    if (mind->seatFlags & kSeatChecking && !BodyBusy(body))
    {
        const Vec4 up = Common_util_82234CA8(entity->boardingAngles, Vec4{0.0f, 1.5f, 0.0f, 0.0f});
        const Vec4 point = camera_modes::TransformPoint(Add(entity->boardingPosition, up), vehicle->transform);
        const Entity_C40* const seat = entity->boardingSeat;
        const bool seatType = seat->firstPoint && seat->flags & 1;
        ShowIndicator(entity, seatType ? kIndicatorSeat : mind->enterIndicator, nullptr, &point);
    }
    mind->seatFlags |= kSeatSeen;
}

// 0x8243DCB8
void entityMindPlayer_Slot5_helper_8243DCB8(EntityMindPlayer* mind, Entity* entity, EntityAC8* body,
                                            GameWorld* world)
{
    if (!mind->climbPoleIndicator || Flag(body, kActorBodyFlagIsOnClimbPole) || Flag(body, kActorBodyFlagWrenchItActive))
        return;
    Vec4 point = entity->position;
    point.y += 2.5f;
    float fraction;
    const void* const pole = entityMindPlayer_util_821EE958(world->level, &point, 6.0f, &fraction);
    if (!pole)
        return;
    Vec4 position;
    float angles[3];
    Vec4 direction;
    Polyline_SampleAtFraction(static_cast<const ClimbPole*>(pole), fraction, &position, angles, &direction);
    ShowIndicator(entity, mind->climbPoleIndicator, nullptr, &position);
}

// 0x821EE958
void* entityMindPlayer_util_821EE958(WorldLevel* level, const Vec4* point, float radius, float* height)
{
    auto* const begin = InlineArray_Begin<LevelPole>(level->poles);
    auto* const end = InlineArray_End<LevelPole>(level->poles);
    LevelPole* best = nullptr;
    Vec4 bestPoint = kZero;
    float bestHeight = 0.0f;
    for (auto* pole = begin; pole < end; ++pole)
    {
        if (!Aabb_OverlapsSphere(point, radius, &pole->lowCorner, &pole->highCorner))
            continue;
        for (int32_t i = 1; i < pole->pointCount; ++i)
        {
            const LevelPolePoint& from = pole->points[i - 1];
            if (!World_util_8221C380(*point, radius, pole->radius, from.directionAndLength.w, from.position, from.directionAndLength))
                continue;
            const Vec4 way = Vec3_Normalize(from.directionAndLength);
            const float along = camera_modes::Dot3(Sub(*point, from.position), way);
            const Vec4 closest = Add(from.position, Scale(way, along));
            if (pole->kind == 1)
            {
                // One that stays on one side is only taken from the side it faces.
                const Vec4 facing = cameraModeGame_util_8221EEB8(kZero, from.angles.x, from.angles.y, 1.0f);
                if (camera_modes::Dot3(Vec3_Normalize(Sub(closest, *point)), facing) >= 0.0f)
                    break;
            }
            const float at = entityMindPlayer_util_helper_825103C8(pole, i, &closest);
            if (!best || entity_strategy::DistanceSq(*point, closest) < entity_strategy::DistanceSq(*point, bestPoint))
            {
                best = pole;
                bestPoint = closest;
                bestHeight = at;
                break;
            }
        }
    }
    if (best)
        *height = bestHeight;
    return best;
}

// 0x825103C8
float entityMindPlayer_util_helper_825103C8(const LevelPole* pole, int32_t index,
                                            const Vec4* point)
{
    const LevelPolePoint* const points = pole->points;
    float total = 0.0f;
    for (int32_t i = 1; i < pole->pointCount; ++i)
        total += entity_strategy::Distance(points[i].position, points[i - 1].position);
    float along = entity_strategy::Distance(*point, points[index - 1].position);
    for (int32_t i = index - 1; i > 0; --i)
        along += entity_strategy::Distance(points[i].position, points[i - 1].position);
    return std::min(along, total) / total;
}

// 0x821C4C60
void entityMindPlayer_Slot6(Object* object, EntityAC8* body, Entity* entity, GameWorld* world, WorldPad* pad)
{
    auto* const mind = static_cast<EntityMindPlayer*>(object);
    entityMindPlayer_Slot6_helper_82264C78(mind, world, pad);
    entityMindPlayer_Slot6_helper(mind, body, entity, world, pad);
    if (mind->spawnsPickedVehicle)
    {
        entityMindPlayer_Slot6_helper_8243D758(entity);
        mind->spawnsPickedVehicle = 0;
    }
}

// 0x82264C78
void entityMindPlayer_Slot6_helper_82264C78(EntityMindPlayer* mind, GameWorld* world, WorldPad* pad)
{
    constexpr uint32_t kTrigger = 0x20000;
    Entity* const entity = mind->entity;
    EntityAC8* const body = entity->body;
    if (mind->firstRepairDialog && Common_util_822012A8(entity) && Flag(body, kActorBodyFlagInVehicleRepairAvailable) &&
        !scene_control::HasFlag(entity->player, kFlagRepairSeen))
    {
        QueueDialog(world, &mind->firstRepairDialog, entity->player);
        Player_SetFlag(entity->player, 0, kFlagRepairSeen, true);
    }

    int32_t found = 0;
    if (!Flag(body, kActorBodyFlagIsInVehicle))
        entity->targetVehicle = entityMindPlayer_Slot6_helper_8243C8F8(mind, pad, &found);
    if (!found)
        DropAddTo(mind);
    if (mind->editDelay != 0.0f)
        mind->editDelay = std::max(mind->editDelay - entity->frameTime, 0.0f);

    VehicleEditor* const editor = mind->editor;
    const bool wasEditing = Editing(editor);
    Entity* const edited = editor->vehicle;
    Entity* const held = editor->held;
    entityMindPlayer_util(editor, pad, &entity->camera->camera, entity->frameTime);
    if (!wasEditing || Editing(mind->editor))
        return;
    UsesStr_return_to_garage(mind);
    Entity* const vehicle = held ? held : edited;
    if (vehicle && WriteSample(pad).buttons & kTrigger)
    {
        body->pickUpEntity = vehicle;
        body->pickUpBody = vehicle->rigidBody;
        Common_util_82205AF0(body);
    }
}

// 0x8243C8F8
Entity* entityMindPlayer_Slot6_helper_8243C8F8(EntityMindPlayer* mind, WorldPad* pad, int32_t* found)
{
    constexpr uint32_t kButtonB = 0x2000;
    constexpr uint32_t kButtonX = 0x4000;
    constexpr uint32_t kCarryFits = 0x10; // EntityAC8_6F8_180::flags
    constexpr uint32_t kCarryJoins = 0x20;
    constexpr uint32_t kCarryFlipped = 0x40;
    constexpr uint32_t kCarryReach = 0x80;
    constexpr uint32_t kCarryHeld = 0x100;
    constexpr int32_t kStateSaveBlueprint = 104;
    Entity* const entity = mind->entity;
    EntityAC8* const body = entity->body;
    VehicleEditor* const editor = mind->editor;
    Entity* const current = entity->targetVehicle;
    if (Editing(editor))
    {
        if (!entityMindPlayer_Slot6_helper_8243D148(mind, entity, body, current))
            return current;
        UsesStr_return_to_garage(mind);
        return nullptr;
    }
    if (Flag(body, kActorBodyFlagIsDying) || body->isRecovering || Flag(body, kActorBodyFlagWrenchItActive) ||
        Flag(body, kActorBodyFlagIsGettingUp) || BodyBusy(body) || mind->editDelay > 0.0f ||
        (current && current->vehicleFlags & 0x100))
        return nullptr;

    Entity* const held = entity->carriedEntity;
    const bool shared = Online();
    ActorReachRecord record;
    entityMindPlayer_Slot6_helper_823CF050(entity, shared, &record);
    Entity* const other = held && held->type == kVehicleType ? held : nullptr;
    Entity* const vehicle = record.entity && record.flags & kActorReachVehicle ? record.entity : nullptr;
    const bool busy = g_isOnline || (held && held->type != kVehicleType);
    EntityAC8_6F8_180* const carry = body->capsule->carry;

    uint32_t bits = 0;
    int32_t flipped = 0;
    uint32_t offset = 0;
    Vec4 rotation = kIdentity;
    Entity* on = nullptr;
    Entity* added = nullptr;
    if (other)
    {
        ActorReachRecord fit = record;
        if (vehicle && !record.reattachAnswer)
        {
            fit = ActorReachRecord{};
            const auto* const end = InlineArray_End<ActorReachRecord>(entity->reachableVehicles);
            for (const auto* it = InlineArray_Begin<ActorReachRecord>(entity->reachableVehicles); it < end; ++it)
            {
                if (it->reattachAnswer && !(it->flags & kActorReachHidden))
                {
                    fit = *it;
                    break;
                }
            }
        }
        if (fit.reattachAnswer)
        {
            bits = static_cast<uint32_t>(fit.reattachAnswer);
            flipped = fit.flags & kActorReachSmaller ? 1 : 0;
            offset = fit.reattachCell;
            rotation = fit.reattachRotation;
            on = flipped ? other : fit.entity;
            added = flipped ? fit.entity : other;
        }
    }
    const bool fits = bits & kFits;
    const bool joins = fits && bits & kJoins;
    if (on)
    {
        if (mind->attachIndicator && joins)
            ShowIndicator(entity, mind->attachIndicator, added);
        if (added && fits)
        {
            Vec4 position;
            Vec4 turn;
            entityMindPlayer_util_825E7C00(on, added, &offset, &rotation, &position, &turn);
            carry->vehicleRotation = turn;
            carry->ontoVehicle = added;
            carry->vehiclePosition = position;
            carry->vehicleOrigin = added->position;
            carry->flags = (carry->flags & ~(kCarryFits | kCarryJoins | kCarryFlipped)) | kCarryFits |
                           (bits & kJoins ? kCarryJoins : 0) | (flipped ? kCarryFlipped : 0);
        }
        if (!flipped && fits && !joins)
        {
            if (mind->addToVehicle != on)
            {
                DropAddTo(mind);
                const Vec4 position = on->position;
                if (!on->addingCount && editor)
                    GaragePartsDisplay_util_82633D78(editor, kEditCue, &position);
                ++on->addingCount;
                mind->addToVehicle = on;
            }
            *found = 1;
        }
        if (joins)
            on->keepsAdding = 1;
    }

    if (vehicle && !busy)
    {
        if (mind->editIndicator)
            ShowIndicator(entity, mind->editIndicator, vehicle);
        if (vehicle == other)
        {
            carry->flags |= kCarryHeld;
        }
        else
        {
            carry->vehicleBodyPosition = HavokEntity_CenterOfMass(record.body);
            carry->flags |= kCarryReach;
        }
    }

    Profile* const player = entity->player;
    const bool savable = vehicle && shared && CanTakeBlueprint(body, vehicle, player);
    if (savable)
        ShowIndicator(entity, kIndicatorSave, vehicle);

    const uint32_t pressed = WriteSample(pad).pressed;
    if (pressed & kButtonB)
    {
        if (savable)
        {
            BlueprintSaveState* const state = entityStateSaveBlueprint_GetState();
            const uint32_t slot = Player_SlotFromController(player);
            state->heldEntities[slot] = entity;
            VehicleBlueprint* blueprint = nullptr;
            Vehicle_BuildSaveRecord(vehicle, &blueprint);
            state->blueprints[slot] = blueprint;
            blueprint->isConnected = 1;
            ++body->noInputCount;
            const int32_t mode = body->bodyMode;
            Common_util_822495A8(body, kStateSaveBlueprint + (mode == 3 ? 2 : mode == 4 ? 1 : 0));
        }
        else if (!shared && !busy && !g_isOnline && vehicle && !vehicle->noEditBlockCount && !(vehicle->vehicleFlags & 0x400))
        {
            VehicleBlockGrid* const grid = &vehicle->blockGrid;
            if (grid->sizesAreStale)
                VehicleBlockGrid_UpdateBounds(grid);
            entityMindPlayer_Slot6_helper_8243D228(mind, vehicle, vehicle == other ? nullptr : other, grid->blockCount == 0,
                                                   fits ? &offset : nullptr, fits ? &rotation : nullptr);
        }
    }
    else if (pressed & kButtonX && on && added && joins)
    {
        GaragePartsDisplay_util_82633D78(editor, kJoinCue, nullptr);
        entityMindPlayer_Slot6_helper_8243D660(mind, on, added, &offset, &rotation, flipped);
        entity->blockedButtons |= kButtonX;
    }
    return vehicle;
}

// 0x8243D148
bool entityMindPlayer_Slot6_helper_8243D148(const EntityMindPlayer* mind, const Entity* entity, const EntityAC8* body,
                                            const Entity* vehicle)
{
    if (!vehicle || vehicle->vehicleFlags & 0x100 || body->noInputCount > 1 || Flag(body, kActorBodyFlagIsDying) || body->isRecovering)
        return true;
    const CastHit& ground = body->contacts[0];
    if (ground.isHit && ground.entity == vehicle)
        return true;
    return entity_strategy::Distance(entity->position, vehicle->position) > mind->editor->reach * 2.0f;
}

// 0x823CF050
int32_t entityMindPlayer_Slot6_helper_823CF050(Entity* entity, bool all, ActorReachRecord* out)
{
    InlineArray& vehicles = entity->reachableVehicles;
    auto* const begin = InlineArray_Begin<ActorReachRecord>(vehicles);
    auto* const end = InlineArray_End<ActorReachRecord>(vehicles);
    if (entity->pickedVehicle)
    {
        for (const auto* it = begin; it < end; ++it)
        {
            if (it->body == entity->pickedVehicle)
            {
                *out = *it;
                return 1;
            }
        }
        entity->pickedVehicle = nullptr;
        entity->pickedVehicleTime = 0.0f;
    }
    const ActorReachRecord* const first = std::find_if(
        begin, end, [all](const ActorReachRecord& it) { return all || !(it.flags & kActorReachHidden); });
    if (first == end || (vehicles.count == 1 && first->vehicleBlockCount == 1))
    {
        *out = ActorReachRecord{};
        return 0;
    }
    if (!entity->pickedVehicle)
    {
        entity->pickedVehicle = first->body;
        entity->pickedVehicleTime = 0.4f;
    }
    *out = *first;
    return 1;
}

// 0x8243D228
void entityMindPlayer_Slot6_helper_8243D228(EntityMindPlayer* mind, Entity* vehicle, Entity* other, int32_t bench,
                                            const uint32_t* offset, const Vec4* rotation)
{
    if (Editing(mind->editor))
        return;
    Entity* const entity = mind->entity;
    EntityAC8* const body = entity->body;
    GameWorld* const world = entity->world;
    Profile* const player = entity->player;
    if (mind->firstEditDialog && !scene_control::HasFlag(player, kFlagEditSeen))
    {
        QueueDialog(world, &mind->firstEditDialog, player);
        Player_SetFlag(player, 0, kFlagEditSeen, true);
    }
    if (EntityAC8_800* const pose = body->buddy; pose && pose->phase)
    {
        pose->wantedSet = 3;
        if (!pose->holdCount)
        {
            pose->hidesForCarry = 1;
            pose->fadesAfterStart = 0;
        }
        ++pose->holdCount;
    }
    mind->editBeam = new GravityGunBeam(world, entity, vehicle, 2, 1, 0, true, nullptr, false);
    mind->editedVehicle = vehicle;
    ++body->noInputCount;
    body->cameraModeOverride = kCameraEdit;
    std::fill(std::begin(entity->buttonTimes), std::end(entity->buttonTimes), kButtonTimeMax);
    actor_state::SetFlag(body, kActorBodyFlagIsEditingVehicle);

    int32_t handled = 0;
    if (other)
    {
        VehicleMessageActivateEditor message;
        WorldMessage_Init(&message, kVehicleMsgActivateEditorWithCarried);
        message.editor = mind->editor;
        message.vehicle = vehicle;
        message.player = player;
        message.bench = bench;
        message.carriedPosition = offset;
        message.carriedRotation = rotation;
        message.handled = 0;
        actor_state::Send(other, &message);
        handled = message.handled;
    }
    if (!g_isOnline && Movie_SameAsset(&g_garageLevelId, world))
        Common_util_823B9450(Owner(), player, 1);
    if (!handled)
        Common_util_8262D4D8(mind->editor, vehicle, nullptr, player, bench, offset, rotation, 0);
    if (world->level->gameId)
    {
        ++world->level->clockHolds;
        mind->stopsLevelClock = 1;
    }
    Common_util_82383B88(&world->holds, kEditGroups, 0);
}

// 0x8243D660
void entityMindPlayer_Slot6_helper_8243D660(EntityMindPlayer* mind, Entity* vehicle, Entity* other,
                                            const uint32_t* offset, const Vec4* rotation, int32_t flipped)
{
    Entity* const entity = mind->entity;
    if (mind->addToVehicle == vehicle || mind->addToVehicle == other)
        DropAddTo(mind);
    entityStateDriveVehicle_util_8254BCF0(vehicle, other, offset, rotation);
    if (!flipped || !vehicle->rigidBody)
        return;
    // The join took what it held; it goes on holding the vehicle the rest is on now.
    void* const havokBody = vehicle->rigidBody;
    EntityAC8_6F8* const physics = entity->body->capsule;
    Common_util_82343030(physics);
    physics->carry->heldEntity = static_cast<Entity*>(HavokEntity_UserData(havokBody));
    physics->carry->heldBody = havokBody;
    HavokEntity_SetQuality(havokBody, 5);
    UsesStr_Carry_MouseSpring(physics);
    entityMindPlayer_util_823D0A58(entity, havokBody, vehicle);
}

// 0x8243D4F8
void UsesStr_return_to_garage(EntityMindPlayer* mind)
{
    Entity* const entity = mind->entity;
    EntityAC8* const body = entity->body;
    GameWorld* const world = entity->world;
    WorldLevel* const level = world->level;
    if (EntityAC8_800* const pose = body->buddy; pose && pose->phase)
    {
        pose->wantedSet = 0;
        --pose->holdCount;
    }
    StopBeam(mind);
    body->cameraModeOverride = 0;
    body->noInputThisStep = 1;
    --body->noInputCount;
    actor_state::ClearFlag(body, kActorBodyFlagIsEditingVehicle);
    if (!g_isOnline && Movie_SameAsset(&g_garageLevelId, world))
        Class82150178_util_8255B868(entity->player, "return_to_garage");
    entityMindPlayer_util_8262D5F8(mind->editor, entity->player);
    mind->editedVehicle = nullptr;
    mind->editDelay = level->gameId ? 2.5f : 0.8f;
    if (mind->stopsLevelClock && level->gameId)
        --level->clockHolds;
    mind->stopsLevelClock = 0;
    Common_util_82383B88(&world->holds, kEditGroups, 1);
}

// 0x8243D758
void entityMindPlayer_Slot6_helper_8243D758(Entity* entity)
{
    constexpr int32_t kFoundInShape = 2;
    if (!g_unknownWorldState.hasBuiltVehicle)
        return;
    GameWorld* const world = entity->world;
    const bool game = world->level->gameId != 0;
    const AssetId blueprint = static_cast<AssetId>(g_unknownWorldState.builtBlueprint);
    LevelElement4_util(entity, game ? nullptr : &blueprint, game ? &blueprint : nullptr);
    if (!blueprint)
        return;
    Profile* const player = entity->player;
    if (game)
    {
        if (!player)
            return;
        if (UIScene* const scene = IngameView_GetChallengeStartScene(Owner(), player))
            ChallengeStartDisplay_c_SetSelectedVehicle(static_cast<ChallengeStartDisplay*>(scene), &entity->fallbackBlueprintId, 0,
                                                       1);
        return;
    }

    float angles[3];
    Common_util_82217FD0(entity, angles);
    Vec4 position;
    Vec4 rotation;
    const int32_t place = Common_util_8254ED80(world, &blueprint, nullptr, nullptr, angles[1], 1, entity, &position,
                                               entity->position, &rotation);
    if (!place)
        return;
    if (place == kFoundInShape)
    {
        SetEnclosedAreaMessage message;
        WorldMessage_Init(&message, kObjMsgAvatarSetEnclosedArea);
        message.area = 0;
        actor_state::Send(entity, &message);
        Common_util_8238B2E8(&world->enclosedAreas, entity);
    }
    PlayerBlueprintSpawner spawn(world, &position, &rotation);
    spawn.blueprintId = blueprint;
    spawn.player = player;
    spawn.isRaised = 1;
    spawn.driver = static_cast<int32_t>(Caff_Address(entity));
    Common_util_8254D428(&spawn);
}

// 0x821CD438
void entityMindPlayer_Slot6_helper(EntityMindPlayer* mind, EntityAC8* body, Entity* entity, GameWorld* world,
                                   WorldPad* pad)
{
    constexpr float kMoving = 0.5f;
    constexpr float kStickMovesSq = 0.010000001f;            // flt_82109CC8
    constexpr int32_t kStillFlags[2] = {kActorBodyFlagIsStanding, kActorBodyFlagIntoStand}; // dword_82123A58
    PlayerCamera* const camera = entity->camera;
    if (const CutscenePlayer* const cutscenes = entity->world->cutscenePlayer; cutscenes && cutscenes->current)
        pad = nullptr;
    if (!Common_util_822012A8(entity))
        pad = nullptr;

    if (void* const havokBody = body->physicsKind ? entity->rigidBody : body->capsule->characterBody->rigidBody)
    {
        camera->lookPoint = Common_util_8234ABB0(havokBody);
    }
    else
    {
        camera->lookPoint = entity->position;
        camera->lookPoint.y += entity->modelScale * entity->capsuleHeight * entity->scaleZ * 0.5f;
    }
    if (entity->carriedBody)
    {
        Vec4 min;
        Vec4 max;
        Common_util_82216F80(entity->carriedBody, &min, &max);
        GrowBox(camera, min, max);
    }
    Entity* const vehicle = entity->ride;
    if (entity->bodyFlags & 4 || (vehicle && vehicle->bodyFlags & 4))
    {
        camera->viewJumped = 1;
        camera->modeJumped = 1;
    }

    // What holds the view: it isn't let go again until the player moves.
    bool still = vehicle != nullptr;
    if (!vehicle)
    {
        still = Common_util_821DE6D8(body, kStillFlags, static_cast<int32_t>(std::size(kStillFlags)));
        if (pad && !entity->ignoresStick[0])
        {
            const PadSample& sample = WriteSample(pad);
            if (sample.leftX * sample.leftX + sample.leftY * sample.leftY >= kStickMovesSq)
                still = false;
        }
    }
    if (ViewHeld(camera) && !still)
        RestoreDistance(camera);
    // The Xbox's 0x1000 needs a bit of actorFlags both set and clear, so it's never given.
    uint32_t flags = still ? 0 : 0x40;
    camera->probeSkipped = entity;

    Entity* follow = entity;
    int32_t arm = 0;
    int32_t level = 0;
    int32_t levelFlip = 0;
    float height = 0.0f;
    Vec4 current;
    Vec4 push;
    LevelWaterHit hit{};
    if (Editing(mind->editor) && CameraMode(body) == kCameraEdit)
    {
        follow = mind->editedVehicle;
        Vec4 cursor;
        Vehicle_util_8262D6B0(mind->editor, &cursor);
        camera->modeView.lookAt = cursor;
        flags |= 0xC0;
        RestoreDistance(camera);
    }
    else
    {
        flags |= entityMindPlayer_Slot6_helper_8243EA10(mind, camera, entity, vehicle, world);
        if (vehicle)
        {
            follow = vehicle;
            const float onWater = BoatOnWater(vehicle);
            if (!(vehicle->vehicleState & 8) && onWater < kMoving)
                flags |= 0x200;
            if (vehicle->hasGyroscopePower)
                flags |= 0x800;
            if (vehicle->isAttached && vehicle->hasAttachedBox && vehicle->hasVehicleBox)
                GrowBox(camera, vehicle->attachedBoxMin, vehicle->attachedBoxMax);
            if (vehicle->vehicleState & 1)
            {
                flags |= vehicle->vehicleState & 4 ? 2 : 1;
                Common_util_821F4EF8(world, &vehicle->position, &height, &current, &push, &hit);
            }
            else if (onWater >= kMoving)
            {
                flags |= 2;
            }
            if (const Entity_C40* const seat = entity->seat)
            {
                QuaternionToAngles(Quat_FromMatrix(seat->transform), camera->seatAngles);
                camera->takesSeatAngles = 1;
                flags |= 0x20;
                if (!seat->isDriverSeat && Flag(body, kActorBodyFlagIsInVehicleSeat))
                {
                    flags |= 0x500;
                    follow = entity;
                }
            }
            arm = vehicle->vehicleState >> 10 & 1;
            level = vehicle->isFlyingLevel;
            levelFlip = vehicle->isFlyingLevelFlipped;
        }
    }

    const Vec4 followed = follow->position;
    const Vec4 eye = camera->camera.position;
    float eyeHeight = 0.0f;
    const int32_t overWater = Common_util_821F4EF8(world, &followed, &height, &current, &push, &hit);
    camera->cameraOverWater = Common_util_821F4EF8(world, &eye, &eyeHeight, &current, &push, &hit);
    camera->cameraWaterHeight = eyeHeight;
    camera->targetWaterHeight = height;
    camera->targetOverWater = overWater;
    camera->cameraWaterHitKind = hit.waterKind == 1;
    camera->targetIsDeep =
        overWater && (height > followed.y + 3.0f || (camera->targetIsDeep && height > followed.y + 1.0f));

    entityMindPlayer_Slot6_helper_821C0940(entity, &camera->heldPosition, &camera->heldRotation);
    camera->usesArm = arm;
    camera->levelsArm = level;
    camera->levelsArmForFlip = levelFlip;
    camera->hasHeldView = 1;
    camera->frameFlags |= flags;
    if (CameraMode(body) == kCameraEdit)
        body->firstPersonCamera = 0;
    if (body->firstPersonCamera)
    {
        body->firstPersonCamera = 1;
        body->cameraModeOverride = kCameraFirstPerson;
    }
    entityMindPlayer_util_822C0448(camera, pad, CameraMode(body), world, follow, nullptr,
                                   world->clock.timeScale * g_previousFrameTime);

    // While the view is held, neither is drawn in the viewport of this camera.
    if (ViewHeld(camera))
    {
        entity->onlyCamera = &camera->camera;
        const Entity_C40* const seat = entity->seat;
        if (vehicle && seat && seat->firstPoint && seat->flags & 0x80)
            vehicle->onlyCamera = &camera->camera;
    }
    else
    {
        entity->onlyCamera = nullptr;
        if (vehicle)
            vehicle->onlyCamera = nullptr;
    }
}

// 0x821C0940
void entityMindPlayer_Slot6_helper_821C0940(Entity* entity, Vec4* position, Vec4* rotation)
{
    if (entity->ride && entity->seat)
    {
        Common_util_8225BCE8(entity->ride, entity->seat, 0, position, rotation, nullptr, nullptr);
        return;
    }
    Vec4 eye = entity->position;
    eye.y += entity->modelScale * entity->body->height * entity->scaleY * 0.85f;
    float angles[3];
    Common_util_82217FD0(entity, angles);
    *position = Common_util_82208AE8(eye, angles[1], -0.1f);
    *rotation = camera_modes::RotationFrom(-angles[0], angles[1] + entity_mind::kPi, angles[2]);
}

// 0x8243EA10
uint32_t entityMindPlayer_Slot6_helper_8243EA10(EntityMindPlayer* mind, PlayerCamera* camera, Entity* entity,
                                                Entity* vehicle, GameWorld* world)
{
    constexpr uint32_t kCameraShapes = 16;
    EntityAC8* const body = entity->body;
    const WorldLevel* const level = world->level;
    const bool placed = body->placesCamera != 0;
    if (body->releasesCamera)
    {
        body->placesCamera = 0;
        body->releasesCamera = 0;
    }
    if (placed)
    {
        camera->forcesPosition = 1;
        camera->forcesRotation = 1;
        camera->forcedPosition = body->cameraPosition;
        camera->forcedRotation = body->cameraRotation;
    }
    if (body->cameraJumps)
    {
        camera->viewJumped = 1;
        camera->modeJumped = 1;
        body->cameraJumps = 0;
    }
    if (entity->actorFlags & 2)
    {
        camera->requestedDistance = level->gameId ? 16 : 8;
        return 0;
    }
    const int32_t state = level->gameState;
    if (!mind->ranInteractiveGoal && (!level->gameId || state < 10 || (state > 13 && state != 18)))
    {
        camera->forcedDistance = 19;
        return 0;
    }

    int32_t mode = 0;
    uint32_t flags = 0;
    if (!vehicle)
    {
        const LevelShape* shape = Common_util_82206B70(&world->levelShapes, &entity->position, kCameraShapes, 0);
        if (shape)
        {
            mind->cameraShape = shape;
        }
        else if (mind->cameraShape)
        {
            // Out of the last one, it stays in force until the camera is out too.
            if (LevelShape_ContainsPoint(&camera->camera.position, mind->cameraShape))
                shape = mind->cameraShape;
            else
                mind->cameraShape = nullptr;
        }
        if (shape)
        {
            mode = shape->cameraMode;
            camera->requestedDistance = shape->cameraDistanceKind ? shape->cameraDistanceKind : 1;
            // With the last shape the Xbox hands on null here.
            if (mode == kCameraShape)
                flags = entityMindPlayer_Slot6_helper_8243EC10(camera, world, shape);
        }
    }
    body->cameraModeOverride = mode;
    return flags;
}

// 0x8243EC10
uint32_t entityMindPlayer_Slot6_helper_8243EC10(PlayerCamera* camera, GameWorld* world, const LevelShape* shape)
{
    constexpr uint32_t kLooksAtPoint = 0x80;
    Vec4 point = kZero; // the Xbox leaves it unset for a type past 2 without an element
    if (shape->type <= 2)
        point = shape->center;
    if (shape->elementId)
    {
        const LevelElement* const element = LevelElements_FindById(world->elementLists, shape->elementId);
        if (element && element->linkedElementId)
            Common_util_823936E0(world->elementLists, element->linkedElementId, &point);
    }
    camera->modeView.lookAt = point;
    return kLooksAtPoint;
}

// 0x821BF970
int32_t entityMindPlayer_Slot7(Object* object, ActorGoal* goal, EntityAC8* body, Entity* entity, WorldPad* pad,
                               GameWorld* world)
{
    auto* const mind = static_cast<EntityMindPlayer*>(object);
    switch (goal->type)
    {
    case kActorGoalCelebrate:
        return EnterState(body, BodyClass(body)->getCheerState(body));
    case kActorGoalCelebrateIfFlag:
        if (!Flag(body, actor_state::FlagByName(&ActorGoal_Param<char>(goal, 0x18))))
            return kActorGoalDone;
        return EnterState(body, BodyClass(body)->getCheerState(body));
    case kActorGoalInteractive:
        entityMindPlayer_Slot7_helper(mind);
        return kActorGoalRunning;
    case kActorGoalSwimToDestination:
        return entityMindPlayer_Slot7_helper_8243C618(mind, goal);
    case kActorGoalWalkToDestination:
        return entityMindPlayer_util_8224B468(mind, goal);
    case kActorGoalWalkToPoint:
        return entityMindPlayer_util_823A3E00(mind, goal, entity->pad);
    case kActorGoalWorried:
        return EnterState(body, BodyClass(body)->getCringeState(body));
    default:
        return actorMind_Slot7(mind, goal, body, entity, pad, world);
    }
}

// 0x8243DD88
int32_t entityMindPlayer_Slot8(Object* object, ActorGoal* goal, EntityAC8* body, Entity* entity,
                               GameWorld* world)
{
    const int32_t result = actorMind_Slot8(object, goal, body, entity, world);
    if (result != kActorGoalRunning)
        return result;
    // The speed it walks at, picked between two parameters.
    const auto pickSpeed = [goal](uint32_t speed, uint32_t range)
    {
        ActorGoal_Param<float>(goal, speed) = entity_strategy::RandomBetween(ActorGoal_Param<float>(goal, range),
                                                                             ActorGoal_Param<float>(goal, range + 4));
        return static_cast<int32_t>(kActorGoalDone);
    };
    switch (goal->type)
    {
    case kActorGoalInteractive:
        std::fill(std::begin(entity->buttonTimes), std::end(entity->buttonTimes), kButtonTimeMax);
        return kActorGoalDone;
    case kActorGoalWalkToDestination:
        return pickSpeed(0x64, 0x18);
    case kActorGoalWalkToPoint:
        return pickSpeed(0x6C, 0x24);
    case kActorGoalWalkToTarget:
        return pickSpeed(0xF0, 0x18);
    case kActorGoalWalkToVehicle:
        return pickSpeed(0x60, 0x18);
    default:
        return result;
    }
}

// 0x821C1020
void entityMindPlayer_Slot7_helper(EntityMindPlayer* mind)
{
    Entity* const entity = mind->entity;
    EntityAC8* const body = entity->body;
    GameWorld* const world = entity->world;
    WorldPad* const pad = entity->pad;
    mind->focusEntity = nullptr;
    mind->ranInteractiveGoal = 1;
    entityMindPlayer_Slot7_helper_821B48A8(pad, mind);
    if (BodyBusy(body))
    {
        std::fill(std::begin(entity->buttonTimes), std::end(entity->buttonTimes), kButtonTimeMax);
    }
    else
    {
        const uint32_t pressed = actor_state::Pressed(pad, entity);
        for (uint32_t button = 0; button < std::size(entity->buttonTimes); ++button)
        {
            float& time = entity->buttonTimes[button];
            time = pressed >> button & 1 ? 0.0f : std::min(time + entity->frameTime, kButtonTimeMax);
        }
    }

    const Entity* const vehicle = entity->ride;
    const int32_t shows = vehicle && vehicle->specospyCount[0];
    MapScene* const scene = Common_util_822289D8(Owner(), entity->player);
    if (scene && scene->specOSpyActive != shows)
    {
        scene->specOSpyActive = shows;
        for (MapIcon& icon : scene->icons)
        {
            if (icon.needsSpecOSpy)
                entityMindPlayer_util_825C8A20(scene, &icon);
        }
    }
    entityMindPlayer_Slot7_helper_8243C148(mind, pad, world);
    UsesStr_dialog_testtrack_garagenonownedvehicle(mind, pad, entity, body, world);
}

// 0x821B48A8. The body says which sticks are to go by the camera.
void entityMindPlayer_Slot7_helper_821B48A8(WorldPad* pad, EntityMindPlayer* mind)
{
    if (Editing(mind->editor))
        return;
    const EntityAC8* const body = mind->entity->body;
    PadSample& sample = WriteSample(pad);
    if (body->leftStickByCamera == 1)
        entityMindPlayer_shared(mind, &sample.leftX, 0.0f);
    if (body->rightStickByCamera == 1)
        entityMindPlayer_shared(mind, &sample.rightX, 0.0f);
}

// 0x8243C148
void entityMindPlayer_Slot7_helper_8243C148(EntityMindPlayer* mind, WorldPad* pad, GameWorld* world)
{
    constexpr uint32_t kButtonStart = 0x10;
    constexpr uint32_t kButtonBack = 0x20;
    WorldLevel* const level = world->level;
    if (level->gameId || !Transitions_IsIdle())
        return;
    const uint32_t pressed = WriteSample(pad).pressed;
    if (level->menuStack.sceneCount && pressed & kButtonBack)
    {
        if ((!g_isOnline || !SavingBlueprint()) && g_pauseScene == kNoScene)
            Common_util_824FC460(&level->menuStack);
        return;
    }
    if (pressed & kButtonStart)
        PauseMenu_Open(mind, pad->getProfile(pad));
}

// 0x8243C3A0
void UsesStr_dialog_testtrack_garagenonownedvehicle(EntityMindPlayer* mind, WorldPad* pad, Entity* entity,
                                                    EntityAC8* body, GameWorld* world)
{
    constexpr int32_t kGarageAbility = 1;
    WorldLevel* const level = world->level;
    Challenges* const garage = level->challenges;
    if (BodyBusy(body) || !Character_util_8253FDE0(entity, kGarageAbility) ||
        !UsesStr_dialog_testtrack_garagenonownedvehicle_helper(pad, garage, world))
        return;
    if (g_isOnline)
    {
        const UIManager_B4* const menu = UIManager_Get()->menu;
        if (!Online() || !Transitions_IsIdle() || !menu || !menu->hasWorld || XuiElementIsShown(menu->object))
            return;
        if (!UsesStr_dialog_testtrack_garagenonownedvehicle_helper_8253D8E0(entity))
        {
            AssetId dialog;
            NamedAssets_Find("dialog_testtrack_garagenonownedvehicle", &dialog);
            QueueDialog(world, &dialog, entity->player, 1);
            return;
        }
    }
    if (level->gameId || SavingBlueprint() || (garage && Challenges_Includes(garage, entity->player)))
        return;
    mind->togglesGarage = 1;
    Common_util_823B9450(Owner(), entity->player, 0);
    banjoactor_util_8253D990(body, 0);
    if (pad)
        pad->reset(pad);
}

// 0x8243C280. A second of the up button, or back with a garage; the demo takes five with a shoulder button.
bool UsesStr_dialog_testtrack_garagenonownedvehicle_helper(const WorldPad* pad, const Challenges* garage,
                                                           const GameWorld* world)
{
    constexpr uint32_t kShoulders = 0x300;
    constexpr uint32_t kButtonBack = 0x20;
    const PadSample& sample = actor_state::Sample(pad);
    const float held = pad->state.heldTimes[0];
    if (g_demoFlag[0])
        return sample.held & kShoulders && held >= 5.0f;
    if (garage && !g_isOnline && !Movie_SameAsset(&g_dlcTestTrackLevelId, world) && sample.pressed & kButtonBack)
        return true;
    return held >= 1.0f;
}

// 0x8253D8E0
bool UsesStr_dialog_testtrack_garagenonownedvehicle_helper_8253D8E0(const Entity* entity)
{
    if (!Online())
        return false;
    const Entity* const vehicle = entity->ride;
    if (!vehicle)
        return true;
    const bool local = vehicle->netObject ? NetObj_IsLocal(vehicle->netObject) : vehicle->isLocal != 0;
    return local && vehicle->ownerPlayer == entity->player;
}

// 0x8243C618
int32_t entityMindPlayer_Slot7_helper_8243C618(Entity_AC4* mind, ActorGoal* goal)
{
    constexpr int32_t kUnderWater = 4;
    constexpr float kQuarterTurn = 0.7853982f; // flt_82DA32F4
    constexpr float kFacing = 0.34906584f;
    constexpr uint32_t kButtonA = 0x1000;
    Entity* const entity = mind->entity;
    WorldPad* const pad = entity->pad;
    if (GivesUp(mind, goal) || entity->body->bodyMode != kUnderWater)
        return kActorGoalFailed;
    const Vec4 point = Destination(mind);
    const int32_t result = WalkByGoal(mind, goal, 0x30, &point, ActorGoal_Param<float>(goal, 0x20) + 0.1f,
                                      ActorGoal_Param<float>(goal, 0x24), ActorGoal_Param<float>(goal, 0x64));
    if (result != kActorGoalRunning)
        return result;
    // It turns with the stick, and swims on once it about faces the point.
    const float yaw = avatar_YawDeltaToPoint(entity, &point);
    const float turn = Math_Remap(std::fabs(yaw), 0.0f, kQuarterTurn, 0.0f, 1.0f);
    PadSample& sample = WriteSample(pad);
    sample.leftX = yaw >= 0.0f ? -turn : turn;
    sample.leftY = 0.0f;
    if (std::fabs(yaw) < kFacing)
        PadState_OrButtons(pad, kButtonA);
    return EndWalk(mind, &point, result);
}

// 0x8224B468
int32_t entityMindPlayer_util_8224B468(Entity_AC4* mind, ActorGoal* goal)
{
    if (GivesUp(mind, goal))
        return kActorGoalFailed;
    const Vec4 point = Destination(mind);
    const int32_t result = WalkByGoal(mind, goal, 0x30, &point, ActorGoal_Param<float>(goal, 0x20) + 0.1f,
                                      ActorGoal_Param<float>(goal, 0x24), ActorGoal_Param<float>(goal, 0x64));
    return EndWalk(mind, &point, result);
}

// 0x823A3E00
int32_t entityMindPlayer_util_823A3E00(Entity_AC4* mind, ActorGoal* goal, WorldPad* pad)
{
    const float* const to = &ActorGoal_Param<float>(goal, 0x18);
    const Vec4 point{to[0], to[1], to[2], 0.0f};
    const int32_t result = WalkByGoal(mind, goal, 0x3C, &point, ActorGoal_Param<float>(goal, 0x2C) + 0.2f,
                                      ActorGoal_Param<float>(goal, 0x30), ActorGoal_Param<float>(goal, 0x6C));
    return EndWalk(mind, &point, result);
}
