#include "game/script_commands.h"

#include <cmath>
#include <cstring>
#include <initializer_list>
#include <iterator>

#include "core/array.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/memory.h"
#include "core/texture_pools.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "game/asset_bundle.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/effect_manager.h"
#include "game/cutscene.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/achievements.h"
#include "game/actor_drone.h"
#include "game/anim_events.h"
#include "game/app.h"
#include "game/audio.h"
#include "game/audio_main.h"
#include "game/frontend.h"
#include "game/game_callback3.h"
#include "game/game_state.h"
#include "game/garage_block_sets.h"
#include "game/info_point_display.h"
#include "game/ingame_view.h"
#include "game/input.h"
#include "game/level_elements.h"
#include "game/level_load.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/model_instance.h"
#include "game/model_textures.h"
#include "game/movie.h"
#include "game/mp_level_game.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/object_grid.h"
#include "game/objects.h"
#include "game/player_camera.h"
#include "game/profiles.h"
#include "game/replay_recorder.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/tone_mapping.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/vehicle_spawn.h"
#include "game/volume_clouds.h"
#include "game/world_effects.h"
#include "game/world_part_fe8.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "libraries/xaudio.h"
#include "libraries/xmedia.h"

int32_t g_scriptCommandHandlerCount;                           // 0x82E0B5D4
ScriptCommand g_scriptCommandHandlers[kScriptCommandCapacity]; // 0x82E0B5D8

namespace
{
constexpr int32_t kCommandNone = 0;
constexpr int32_t kCommand12 = 12;
constexpr int32_t kCommandActivateObjects = 50;
constexpr int32_t kCommandExplode = 60;
constexpr int32_t kCommandBackgroundModelValue = 69;
constexpr int32_t kCommandMarker37 = 37;
constexpr int32_t kCommandMarker38 = 38;
constexpr int32_t kCommandFrontendE = 112;
constexpr int32_t kCommandSetFlagAndAddToCounter = 110;
constexpr int32_t kCommandAddNotes = 151;
constexpr uint32_t kFlagGruntyDefeated = 758;
constexpr int32_t kCommandIfFlag = 93;
constexpr int32_t kCommandElse = 94;
constexpr int32_t kCommandEnd = 95;
constexpr int32_t kCommandIfGameResult = 99;
constexpr int32_t kCommandIfDialogAnswer = 100;
constexpr int32_t kCommandIfFoundObjectCount = 118;
constexpr int32_t kCommandIfOnlyCutsceneVehicles = 142;
constexpr int32_t kCommandIfRandomChance = 149;
constexpr int32_t kCommandConditionBlockEnd = 27;
constexpr int32_t kCommandWhenPlayerEnteredRide = 89;
constexpr int32_t kCommandWhenVehicleUpright = 140;
constexpr int32_t kCommandWhenCounterReached = 144;
constexpr uint32_t kConditionPlayerEnteredRide = 17;
constexpr uint32_t kConditionVehicleUpright = 19;
constexpr uint32_t kConditionCounter = 21;
constexpr int32_t kCommandOpenInfoPoint = 129;
constexpr int32_t kCommandUnlockBlockSet = 156;
constexpr int32_t kCommandWaitForSceneStart = 113;
constexpr int32_t kCommandLeaveForScene = 134;
constexpr int32_t kCommandWaitForFlag = 137;
constexpr int32_t kCommandWaitForDisplayClosed = 138;
constexpr int32_t kCommandSoundPush = 25;
constexpr int32_t kCommandSoundPop = 26;
constexpr int32_t kCommandPushBackgroundMusic = 45;
constexpr int32_t kCommandSoundZones = 133;
constexpr int32_t kCommandSetAudioVariable = 161;
constexpr int32_t kCommandHoldAllGroups = 15;
constexpr int32_t kCommandActivateActors = 43;
constexpr int32_t kCommandSetActorStrategy = 46;
constexpr int32_t kCommandRemoveActors = 66;
constexpr int32_t kCommandSetActorDroneAction = 68;
constexpr int32_t kCommandSetActorModelValue = 73;
constexpr int32_t kCommandBeginScriptedAction = 87;
constexpr int32_t kCommandMoveActorsToElement = 109;
constexpr int32_t kCommandSetNpcChallenge = 111;
constexpr int32_t kCommandWalkActorsToElement = 139;
constexpr int32_t kCommandShowActors = 163;
} // namespace

const char* const kActorStrategyActionNames[kActorStrategyNames] = { // 0x82D9D474
    "actorStrategyId_ActionEnabledDelay", "actorStrategyId_Alert", "actorStrategyId_Angry",
    "actorStrategyId_Approach", "actorStrategyId_ApproachFly", "actorStrategyId_ApproachSwim",
    "actorStrategyId_ApproachWait", "actorStrategyId_Attack", "actorStrategyId_Attack_AttachToVehicle",
    "actorStrategyId_Attack_AttachedToVehicle", "actorStrategyId_Attack_DiveBomb",
    "actorStrategyId_Attack_FromVehicle", "actorStrategyId_Attack_GuardGoal", "actorStrategyId_Attack_Gunner",
    "actorStrategyId_Attack_KnockBack", "actorStrategyId_Attack_KnockDown", "actorStrategyId_Carried",
    "actorStrategyId_Celebrate", "actorStrategyId_CelebrateLoop", "actorStrategyId_Coward",
    "actorStrategyId_Crowd", "actorStrategyId_DetachedFromVehicle", "actorStrategyId_Director_FollowAvatar",
    "actorStrategyId_Director_FollowPlayer", "actorStrategyId_Dizzy", "actorStrategyId_Dodge",
    "actorStrategyId_DriveBuggy", "actorStrategyId_DriveBuggyRoundCourse", "actorStrategyId_DroneAction",
    "actorStrategyId_Dying", "actorStrategyId_Eat", "actorStrategyId_Emerge", "actorStrategyId_EnterBuggy",
    "actorStrategyId_EnterDriverSeat", "actorStrategyId_EnterGunnerSeat", "actorStrategyId_EnterPassengerSeat",
    "actorStrategyId_EnterVehicle", "actorStrategyId_Evade", "actorStrategyId_EvadeVehicle",
    "actorStrategyId_ExitExclusionRegion", "actorStrategyId_ExitVehicle", "actorStrategyId_Explode",
    "actorStrategyId_Explore", "actorStrategyId_ExploreDrive", "actorStrategyId_Far", "actorStrategyId_Follow",
    "actorStrategyId_GetHelp", "actorStrategyId_GetWeapon", "actorStrategyId_Help", "actorStrategyId_Home",
    "actorStrategyId_Idle", "actorStrategyId_Interactive", "actorStrategyId_KnockedDown",
    "actorStrategyId_Listen", "actorStrategyId_ManGunTurret", "actorStrategyId_Mutated",
    "actorStrategyId_NavigateCourse", "actorStrategyId_Near", "actorStrategyId_Observe",
    "actorStrategyId_Patrol", "actorStrategyId_PatrolWait", "actorStrategyId_PreIntro",
    "actorStrategyId_Retreat", "actorStrategyId_ReturnToCourse", "actorStrategyId_ReturnToSetupPosition",
    "actorStrategyId_Scared", "actorStrategyId_ScriptedAction", "actorStrategyId_Sit", "actorStrategyId_Sleep",
    "actorStrategyId_Spin", "actorStrategyId_Stall", "actorStrategyId_Suck", "actorStrategyId_Talking",
    "actorStrategyId_Wait", "actorStrategyId_WaitProxTrigger", "actorStrategyId_Wake",
    "actorStrategyId_Worried",
};

namespace
{
constexpr int32_t kCommandWhenTimerRunsOut = 28;
constexpr int32_t kCommandWhenLivingActorCount = 29;
constexpr int32_t kCommandObjects30 = 30;
constexpr int32_t kCommandObjects31 = 31;
constexpr int32_t kCommandObjects32 = 32;
constexpr int32_t kCommandWhenEntityInElementShape = 34;
constexpr int32_t kCommandWhenPlayerInShape = 35;
constexpr int32_t kCommandWhenPlayerOutsideShape = 36;
constexpr int32_t kCommandWhenLivingActorCountOfType = 48;
constexpr int32_t kCommandObjects49 = 49;
constexpr int32_t kCommandWhenObjectGone = 54;
constexpr int32_t kCommandObjects55 = 55;
constexpr int32_t kCommandObjects56 = 56;
constexpr int32_t kCommandWhenGhoulyTriggered = 57;
constexpr int32_t kCommandWhenDronesDone = 58;
constexpr int32_t kCommandWhenPlayerTalkedToNpc = 88;
constexpr int32_t kCommandWhenFlag = 103;
constexpr int32_t kCommandWhenObjectInShape = 143;
constexpr int32_t kCommandRemovePlayer = 20;
constexpr int32_t kCommandSpawnPlayer = 21;
constexpr int32_t kCommandSetPlayerTargetable = 22;
constexpr int32_t kCommandWaitForPlayerDrone = 59;
constexpr int32_t kCommandHoldPlayerInput = 63;
constexpr int32_t kCommandReleasePlayerInput = 64;
constexpr int32_t kCommandMovePlayerToSpawn = 67;
constexpr int32_t kCommandUi74 = 74;
constexpr int32_t kCommandPlayCutscene = 16;
constexpr int32_t kCommandPlayMovie = 18;
constexpr int32_t kCommandWaitForCutscene = 19;
constexpr int32_t kCommandPlayRumble = 70;
constexpr int32_t kCommandPlayCameraEffect = 71;
constexpr int32_t kCommandPlayCutCam = 106;
constexpr int32_t kCommandPreopenMovies = 162;
constexpr int32_t kCommandPlayLanguageMovie = 165;
constexpr int32_t kCommandPlayRandomMovie = 167;
constexpr uint32_t kCutsceneAssetType = 9;
constexpr uint32_t kCutCamKeySize = 60;  // a cutcam asset's key, which CutCam_Init reads
constexpr uint32_t kMovieSkipButton = 0x8000;
constexpr int32_t kCommandReplaceObject = 41;
constexpr int32_t kCommandSwapPlacements = 42;
constexpr int32_t kCommandRemoveObject = 51;
constexpr int32_t kCommandPlaceCamera = 53;
constexpr int32_t kCommandShufflePlacements = 61;
constexpr int32_t kCommandBroadcastActivate = 62;
constexpr int32_t kCommandSetFlag = 72;
constexpr int32_t kCommandMovement75 = 75;
constexpr int32_t kCommandMovement97 = 97;
constexpr int32_t kCommandMovement98 = 98;
constexpr int32_t kCommandRunGameElements = 101;
constexpr int32_t kCommandRemoveGameObjects = 102;
constexpr int32_t kCommandFindObjectsInShape = 117;
constexpr int32_t kCommandRegisterFoundObjects = 119;
constexpr int32_t kCommandSpawnBestGolfCart = 141;
constexpr int32_t kCommandShowFoundObjects = 164;

// 0x82E2B730: the zero position commands 70 and 71 hand over, made from v77 on first use.
const Vec4 kZeroPosition{0.0f, 0.0f, 0.0f, 0.0f};

// The argument word of command 165's movie for languages 2 to 18; the others use word 0.
constexpr uint8_t kLanguageMovieArg[17] = {3, 4, 11, 11, 5, 15, 14, 13, 10, 6, 0, 7, 0, 8, 0, 0, 9};

// The types with class 2 in the per-type table at 0x82111AF8: each opens a block a 27 closes.
bool OpensConditionBlock(int32_t type)
{
    switch (type)
    {
    case 28: case 29: case 30: case 31: case 32: case 34: case 35: case 36:
    case 48: case 49: case 54: case 55: case 56: case 57: case 58:
    case 88: case 89: case 103: case 140: case 143: case 144:
        return true;
    default:
        return false;
    }
}

ScriptCommandData* Command(void* command)
{
    return *static_cast<ScriptCommandData**>(command);
}

GameWorld* World(void* script)
{
    return static_cast<GameWorld*>(script);
}

// A byte or halfword of the command at its Xbox byte offset; the asset swap keeps each field in its place.
uint8_t CommandByte(const ScriptCommandData* data, size_t offset)
{
    return reinterpret_cast<const uint8_t*>(data)[offset];
}

uint16_t CommandHalf(const ScriptCommandData* data, size_t offset)
{
    uint16_t value;
    std::memcpy(&value, reinterpret_cast<const uint8_t*>(data) + offset, sizeof(value));
    return value;
}

float CommandFloat(const ScriptCommandData* data, size_t offset)
{
    float value;
    std::memcpy(&value, reinterpret_cast<const uint8_t*>(data) + offset, sizeof(value));
    return value;
}

uint32_t CommandWord(const ScriptCommandData* data, size_t offset)
{
    uint32_t value;
    std::memcpy(&value, reinterpret_cast<const uint8_t*>(data) + offset, sizeof(value));
    return value;
}

// The inlined load of an element's position: w comes from v77, zero.
Vec4 ElementPosition(const LevelElement* element)
{
    return Vec4{element->position[0], element->position[1], element->position[2], 0.0f};
}

// Sends the message to each 0x89C entry of the type.
void SendToType(GameWorld* world, int32_t type, void* message)
{
    WorldActorEntry* const end = world->actorsEnd;
    for (WorldActorEntry* it = world->actors; it < end; ++it)
    {
        if (it->type == type)
            it->actor->HandleMessage(message);
    }
}

// Commands 68 and 139: empties the entity's drone queue and clears droneKind before the message is made.
void ClearDroneQueue(Entity* entity)
{
    while (entity->droneActions)
        Entity_PopDroneAction(entity);
    entity->droneKind = 0;
}

// The inlined check commands 16 and 19 make on the cutscene player's cutscene.
bool CutsceneDone(const Cutscene* cutscene)
{
    return cutscene && !cutscene->isHeldByDialog && (cutscene->isSkipped || cutscene->time >= cutscene->length);
}

// The groups command 16 raises and drops in the world's 0x60 block, and hands the cutscene player.
uint32_t CutsceneGroups(const ScriptCommandData* data)
{
    return CommandWord(data, 0x10) ? 2 : 0xFFFF;
}

// The inlined walk over the type 4 elements for the one whose spawnId is the id; null if none.
LevelElementPlayerSpawn* FindPlayerSpawnElement(LevelElementLists* lists, int32_t id)
{
    constexpr uint16_t kElementPlayerSpawn = 4;
    for (uint16_t at = LevelElements_FindIdByType(lists, kElementPlayerSpawn, false, 0, false); at;
         at = LevelElements_FindNextIdByType(lists, at, kElementPlayerSpawn, false, 0))
    {
        auto* const element = static_cast<LevelElementPlayerSpawn*>(LevelElements_FindById(lists, at));
        if (element->spawnId == id)
            return element;
    }
    return nullptr;
}

// The inlined walk over the world's 0x7FC objects for the one whose elementId is the id; id 0 finds none.
WorldEntityObject* FindObject(const GameWorld* world, uint16_t id)
{
    if (!id)
        return nullptr;
    for (const WorldObjectEntry* entry = InlineArray_Begin<const WorldObjectEntry>(world->objects);
         entry < InlineArray_End<const WorldObjectEntry>(world->objects); ++entry)
    {
        if (entry->object->elementId == id)
            return entry->object;
    }
    return nullptr;
}

Entity* AsEntity(WorldEntityObject* object)
{
    return reinterpret_cast<Entity*>(object);
}

// A type 12 element, as command 53 reads it.
struct LevelElementCameraPlace : LevelElement
{
    int32_t cameraPlaceId; // 0x34, the id command 53 matches
};
} // namespace

// What ScriptCommand_CollectObjectOfType gets: the list it pushes onto, and the object type it takes, 0 for any.
struct ArrayPushQuery
{
    Array** entities;   // 0x00
    int32_t objectType; // 0x04
};

// 0x822BB800. Owns the empty command and type 12, which it only consumes.
int32_t ScriptCommand_Nop(void* command, void*, bool, bool)
{
    const int32_t type = Command(command)->type;
    if (type == kCommandNone)
        return kScriptCommandNop;
    return type == kCommand12 ? kScriptCommandDone : kScriptCommandNotMine;
}

// 0x8239A0D8. 50 activates every object of the named type; 60 makes the object with the id explode.
int32_t ScriptCommand_ActivateAndExplode(void* command, void* script, bool, bool)
{
    ScriptCommandData* const data = Command(command);
    GameWorld* const world = World(script);
    if (data->type == kCommandActivateObjects)
    {
        WorldMessage message;
        WorldMessage_Init(&message, kObjMsgGeneralActivate);
        World_SendToObjectsOfType(world, &message, ObjType_FindByName(reinterpret_cast<const char*>(data->args)));
        return kScriptCommandDone;
    }
    if (data->type != kCommandExplode)
        return kScriptCommandNotMine;

    const uint16_t id = static_cast<uint16_t>(data->args[0]);
    if (!id)
        return kScriptCommandDone;
    for (WorldObjectEntry* entry = InlineArray_Begin<WorldObjectEntry>(world->objects);
         entry < InlineArray_End<WorldObjectEntry>(world->objects); ++entry)
    {
        if (entry->object->elementId != id)
            continue;
        if (WorldEntityObject* const object = entry->object)
        {
            WorldMessage message;
            WorldMessage_Init(&message, kObjMsgAvatarExplode);
            object->HandleMessage(&message);
        }
        break;
    }
    return kScriptCommandDone;
}

// 0x8239A1C8. Type 69 sets a model value on the world's background, only when sceneHasBegun is set.
int32_t ScriptCommand_SetBackgroundModelValue(void* command, void* script, bool sceneHasBegun, bool)
{
    ScriptCommandData* const data = Command(command);
    if (data->type != kCommandBackgroundModelValue)
        return kScriptCommandNotMine;
    if (sceneHasBegun && World(script)->background)
        Entity_SetModelValue(static_cast<Entity*>(World(script)->background), static_cast<uint8_t>(data->args[0]),
                             static_cast<uint8_t>(data->args[1]), false);
    return kScriptCommandDone;
}

// 0x8239A6D0. Owns types 37 and 38, which it only consumes.
int32_t ScriptCommand_Marker(void* command, void*, bool, bool)
{
    const int32_t type = Command(command)->type;
    return type == kCommandMarker37 || type == kCommandMarker38 ? kScriptCommandDone : kScriptCommandNotMine;
}

// 0x8239A6F8. 113 returns 0 until sceneHasBegun is set; 134 loads the named scene; 137 returns 0 while the first
// player's flag differs from its argument; 138 returns 0 while the component info (0) or load vehicle (1) scene is up.
int32_t ScriptCommand_Flow(void* command, void* script, bool sceneHasBegun, bool)
{
    ScriptCommandData* const data = Command(command);
    GameWorld* const world = World(script);
    switch (data->type)
    {
    case kCommandWaitForSceneStart:
        return sceneHasBegun ? kScriptCommandDone : 0;
    case kCommandLeaveForScene:
    {
        const auto* const id = reinterpret_cast<const AssetId*>(data->args);
        Level_LeaveForScene(id, world, !Level_IsShowdownTown(id), nullptr);
        return kScriptCommandDone;
    }
    case kCommandWaitForFlag:
    {
        const int32_t index =
            WorldChallenges_FindSortedName(static_cast<int32_t>(g_gameStateDefinition.flagCount) - 1,
                                           g_gameStateDefinition.flagNames + 1, reinterpret_cast<const char*>(data->args));
        const uint32_t flag = index == -1 ? 0 : static_cast<uint32_t>(index) + 1;
        if (!flag)
            return kScriptCommandDone;
        const bool set = (g_session.players[0]->flags->data[flag >> 3] & (1 << (flag & 7))) != 0;
        return data->args[16] == static_cast<uint32_t>(set) ? kScriptCommandDone : 0;
    }
    case kCommandWaitForDisplayClosed:
        break;
    default:
        return kScriptCommandNotMine;
    }
    UIScene* scene;
    if (data->args[0] == 0)
        scene = IngameView_GetComponentInfoScene(g_app->layoutStack, g_session.players[0]);
    else if (data->args[0] == 1)
        scene = IngameView_GetLoadVehicleScene(g_app->layoutStack, g_session.players[0]);
    else
        return kScriptCommandDone;
    if (scene)
    {
        world->scriptRequests.waitsOnScene = 1;
        return 0;
    }
    if (world->scriptRequests.waitsOnScene)
    {
        world->scriptRequests.waitsOnScene = 0;
        return kScriptCommandDone;
    }
    return 0;
}

// 0x8239A898. The ifs: 93 tests the first player's flag, 118 the count of the world's scriptRequests.foundObjects, 142
// that no level entity has cutscene clear, 149 a random draw. A failed test or else skips to the block's else or end.
int32_t ScriptCommand_Progress(void* command, void* script, bool, bool)
{
    auto** const cursor = static_cast<ScriptCommandData**>(command);
    ScriptCommandData* const data = *cursor;
    GameWorld* const world = World(script);
    bool pass = false;
    switch (data->type)
    {
    case kCommandIfFlag:
    {
        const int32_t index =
            WorldChallenges_FindSortedName(static_cast<int32_t>(g_gameStateDefinition.flagCount) - 1,
                                           g_gameStateDefinition.flagNames + 1, reinterpret_cast<const char*>(data->args));
        const uint32_t flag = index == -1 ? 0 : static_cast<uint32_t>(index) + 1;
        if (flag)
        {
            const bool set = (g_session.players[0]->flags->data[flag >> 3] & (1 << (flag & 7))) != 0;
            pass = data->args[16] == static_cast<uint32_t>(set);
        }
        break;
    }
    case kCommandElse:
        break;
    case kCommandEnd:
        return kScriptCommandDone;
    case kCommandIfFoundObjectCount:
        pass = Array_Count(world->scriptRequests.foundObjects) > data->args[0];
        break;
    case kCommandIfOnlyCutsceneVehicles:
    {
        const WorldLevel* const level = world->level;
        int32_t clear = 0;
        for (Entity** entity = InlineArray_Begin<Entity*>(level->vehicles); entity < InlineArray_End<Entity*>(level->vehicles);
             ++entity)
        {
            if (!(*entity)->cutscene)
                ++clear;
        }
        pass = clear == 0;
        break;
    }
    case kCommandIfRandomChance:
    {
        g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
        const uint32_t bits = (g_randomSeed & 0x7FFFFF) | 0x3F800000;
        float draw;
        std::memcpy(&draw, &bits, sizeof(draw));
        float chance;
        std::memcpy(&chance, &data->args[0], sizeof(chance));
        pass = !(draw - 1.0f > chance);
        break;
    }
    default:
        return kScriptCommandNotMine;
    }
    if (!pass)
        *cursor = ScriptCommand_FindElseOrEnd(data);
    return kScriptCommandDone;
}

// 0x8239AA58. Spawning and removing objects, queues for the world's state steps, flags, and the world's
// scriptRequests.foundObjects list: 117 fills it from a shape, 119 registers its avatars, 164 shows or hides them.
int32_t ScriptCommand_ObjectsAndPlacements(void* command, void* script, bool, bool)
{
    ScriptCommandData* const data = Command(command);
    GameWorld* const world = World(script);
    switch (data->type)
    {
    case kCommandReplaceObject:
    case kCommandRemoveObject:
    {
        Entity* const entity = AsEntity(FindObject(world, static_cast<uint16_t>(data->args[0])));
        if (!entity)
            return kScriptCommandDone;
        if (data->type == kCommandReplaceObject)
        {
            constexpr float kDegreesToRadians = 0.017453292f; // flt_820FF5C0
            float angles[3];
            Entity_GetWorldAngles(entity, angles);
            angles[1] = CommandFloat(data, 0x10) * kDegreesToRadians + angles[1];
            const Vec4 position = entity->position;
            World_CreateObjectAt(world, reinterpret_cast<const AssetId*>(&data->args[1]), &position, angles,
                                 entity->scaleZ, 0, 0, 0);
        }
        Entity_RemoveWithChildren(entity, 0);
        return kScriptCommandDone;
    }
    case kCommandSwapPlacements:
    {
        const float chance = CommandFloat(data, 0x10) * 0.01f;
        g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
        const uint32_t bits = (g_randomSeed & 0x7FFFFF) | 0x3F800000;
        float draw;
        std::memcpy(&draw, &bits, sizeof(draw));
        if (draw - 1.0f <= chance)
        {
            PlacementSwap& entry = g_placementSwaps[g_placementSwapCount++];
            entry.firstElementId = static_cast<uint16_t>(data->args[0]);
            entry.secondElementId = static_cast<uint16_t>(data->args[1]);
        }
        return kScriptCommandDone;
    }
    case kCommandPlaceCamera:
    {
        constexpr uint16_t kElementCameraPlace = 12;
        LevelElementLists* const lists = world->elementLists;
        for (uint16_t at = LevelElements_FindIdByType(lists, kElementCameraPlace, true, 0, false); at;
             at = LevelElements_FindNextIdByType(lists, at, kElementCameraPlace, true, 0))
        {
            auto* const element = static_cast<const LevelElementCameraPlace*>(LevelElements_FindById(lists, at));
            if (element->cameraPlaceId != static_cast<int32_t>(data->args[0]))
                continue;
            const Vec4 position = ElementPosition(element);
            for (WorldPlayerActor* it = world->playerActors; it < world->playerActorsEnd; ++it)
            {
                if (PlayerCamera* const body = it->actor->camera)
                {
                    body->viewJumped = 1;
                    body->modeJumped = 1;
                    body->camera.position = position;
                    body->appliedView.position = position;
                    body->modeView.position = position;
                }
            }
            break;
        }
        return kScriptCommandDone;
    }
    case kCommandShufflePlacements:
    {
        PlacementShuffle& entry = g_placementShuffles[g_placementShuffleCount++];
        for (int32_t i = 0; i < 10; ++i)
            entry.elementIds[i] = static_cast<uint16_t>(data->args[i]);
        return kScriptCommandDone;
    }
    case kCommandBroadcastActivate:
    {
        WorldMessage message;
        WorldMessage_Init(&message, kObjMsgGeneralActivate);
        WorldMessages_Post(world, &message);
        return kScriptCommandDone;
    }
    case kCommandSetFlag:
    {
        const int32_t index =
            WorldChallenges_FindSortedName(static_cast<int32_t>(g_gameStateDefinition.flagCount) - 1,
                                           g_gameStateDefinition.flagNames + 1, reinterpret_cast<const char*>(data->args));
        const uint32_t flag = index == -1 ? 0 : static_cast<uint32_t>(index) + 1;
        if (flag)
        {
            if (data->args[16])
                Player_SetFlag(g_session.players[0], 0, flag, true);
            else
                Player_ClearProgressBit(g_session.players[0], 0, flag);
        }
        return kScriptCommandDone;
    }
    case kCommandMovement75:
    case kCommandMovement97:
    case kCommandMovement98:
        return kScriptCommandDone;
    case kCommandRunGameElements:
        World_RunElementLists(world, world->elementLists->lowIds, world->elementLists->highIds, data->args[0], 0, 0, false);
        return kScriptCommandDone;
    case kCommandRemoveGameObjects:
        World_RemoveMatchingObjects(world, data->args[0], 0, false);
        return kScriptCommandDone;
    case kCommandFindObjectsInShape:
    {
        Array* list = Array_Create(sizeof(Entity*), 1);
        ArrayPushQuery query{&list, ObjType_FindByName(reinterpret_cast<const char*>(&data->args[1]))};
        const LevelShape* found = nullptr;
        for (const LevelShape* shape = world->levelShapes.begin; shape < world->levelShapes.end; ++shape)
        {
            if (shape->id == data->args[0])
            {
                found = shape;
                break;
            }
        }
        if (found)
            ObjectGrid_QueryLevelShape(world, found, 0, ScriptCommand_CollectObjectOfType, &query);
        if (world->scriptRequests.foundObjects)
        {
            Mem_Free(world->scriptRequests.foundObjects);
            world->scriptRequests.foundObjects = nullptr;
        }
        world->scriptRequests.foundObjects = list;
        return kScriptCommandDone;
    }
    case kCommandRegisterFoundObjects:
    {
        WorldMessage message;
        WorldMessage_Init(&message, kObjMsgAvatarRegister);
        if (Array* const list = world->scriptRequests.foundObjects)
        {
            for (auto** it = reinterpret_cast<Entity**>(list->begin); it < reinterpret_cast<Entity**>(list->end); ++it)
                reinterpret_cast<WorldEntityObject*>(*it)->HandleMessage(&message);
        }
        return kScriptCommandDone;
    }
    case kCommandSpawnBestGolfCart:
    {
        // The first player's vehicle, when it has a pad of its own.
        Profile* const player = g_session.players[0];
        Entity* vehicle = nullptr;
        if (player && !player->isAI && static_cast<uint32_t>(player->padIndex) < 4)
            vehicle = world->players[player->padIndex].entity;
        Vec4 position;
        Vec4 rotation;
        if (const uint16_t id = static_cast<uint16_t>(data->args[0]))
        {
            const LevelElement* const element = LevelElements_FindById(world->elementLists, id);
            position = ElementPosition(element);
            rotation = Quat_Normalize(Quat_FromEuler(element->anglesAndScale));
        }
        else
        {
            position = vehicle->position;
            rotation = vehicle->rotation;
        }
        AssetId cart;
        Unlockables_GetBestGolfCart(&cart);
        BlueprintAssetSpawner spawn(world, &cart, &position, &rotation);
        spawn.isRaised = 1;
        if (data->args[1])
            spawn.driver = static_cast<int32_t>(Caff_Address(vehicle));
        BlueprintAssetSpawner_Spawn(&spawn);
        return kScriptCommandDone;
    }
    case kCommandShowFoundObjects:
        if (Array* const list = world->scriptRequests.foundObjects)
        {
            for (auto** it = reinterpret_cast<Entity**>(list->begin); it < reinterpret_cast<Entity**>(list->end); ++it)
            {
                if (data->args[0])
                    avatar_Show(*it, world);
                else
                    avatar_Hide(*it, 0);
            }
        }
        return kScriptCommandDone;
    default:
        return kScriptCommandNotMine;
    }
}

// 0x8239B5D0. Pushes the entry's owner onto the query's list when the type is 0 or the owner's tag.
int32_t ScriptCommand_CollectObjectOfType(void* entry, void* context)
{
    auto* const query = static_cast<ArrayPushQuery*>(context);
    Entity* const owner = static_cast<Entity*>(static_cast<ObjectGridEntry*>(entry)->owner);
    if (!query->objectType || owner->tag == query->objectType)
        *static_cast<Entity**>(Array_Push(query->entities)) = owner;
    return 1;
}

// 0x8239B620. The music and sound commands: they push and pop the world's music stacks.
int32_t ScriptCommand_Sound(void* command, void* script, bool, bool)
{
    ScriptCommandData* const data = Command(command);
    GameWorld* const world = World(script);
    WorldMusic* const block = world->music;
    const uint32_t* const cue = &data->args[0];
    float volume;
    std::memcpy(&volume, &data->args[1], sizeof(volume));
    switch (data->type)
    {
    case kCommandSoundPush:
    {
        // Bytes 0x12 and 0x13: play outright, and duck the backgroundStack stack.
        const uint8_t direct = CommandByte(data, 0x12);
        const uint8_t duck = CommandByte(data, 0x13);
        if (direct)
        {
            Audio_PlayCueHash(cue, world->audioWorkspace, volume);
            LevelScript_RecordCue(nullptr, cue, nullptr, nullptr, world->audioWorkspace, false, nullptr, volume);
        }
        else
        {
            WorldMusic_PushMusic(block, cue, volume, duck);
        }
        break;
    }
    case kCommandSoundPop:
        WorldMusic_PopTrack(block, block->musicStack, &block->musicDepth);
        break;
    case kCommandPushBackgroundMusic:
        WorldMusic_PushBackground(block, cue, volume);
        break;
    case kCommandSoundZones:
        for (int32_t i = 0; i < 6 && data->args[2 + i * 2]; ++i)
            WorldMusic_AddZoneCue(block, &data->args[2 + i * 2], data->args[1 + i * 2], data->args[0]);
        break;
    case kCommandSetAudioVariable:
    {
        float value;
        std::memcpy(&value, &data->args[8], sizeof(value));
        Audio_SetGlobalVariable(reinterpret_cast<const char*>(data->args), value);
        break;
    }
    default:
        return kScriptCommandNotMine;
    }
    return kScriptCommandDone;
}

// 0x82399AD8. Commands on the world's 0x89C entries of the object type the command names at byte 8.
// 15 lowers or raises every group of the 0x60 block; 111 adds or updates an entry of the 0x90 block.
int32_t ScriptCommand_ActorsByType(void* command, void* script, bool, bool)
{
    ScriptCommandData* const data = Command(command);
    GameWorld* const world = World(script);
    const char* const name = reinterpret_cast<const char*>(data->args);
    WorldActorEntry* const begin = world->actors;
    WorldActorEntry* const end = world->actorsEnd;
    const auto entity = [](const WorldActorEntry* it) { return reinterpret_cast<Entity*>(it->actor); };
    switch (data->type)
    {
    case kCommandHoldAllGroups:
        EntityGroupPauses_HoldOrRelease(&world->holds, 0xFFFF, data->args[0] != 0);
        break;
    case kCommandActivateActors:
    {
        WorldMessage message;
        WorldMessage_Init(&message, kObjMsgGeneralActivate);
        const int32_t type = ObjType_FindByName(name);
        for (WorldActorEntry* it = begin; it < end; ++it)
        {
            if (it->type != type)
                continue;
            const int32_t id = static_cast<int32_t>(data->args[16]);
            if (!id || id == entity(it)->elementId)
                it->actor->HandleMessage(&message);
        }
        break;
    }
    case kCommandSetActorStrategy:
    {
        WorldMessageStrategy message;
        WorldMessage_Init(&message, kObjMsgActorStrategySetStrategyId);
        const int32_t index = WorldChallenges_FindSortedName(static_cast<int32_t>(std::size(kActorStrategyActionNames)),
                                                             kActorStrategyActionNames,
                                                             reinterpret_cast<const char*>(&data->args[16]));
        message.strategyId = index == -1 ? 1000 : index + 1001;
        SendToType(world, ObjType_FindByName(name), &message);
        break;
    }
    case kCommandRemoveActors:
    {
        const int32_t type = ObjType_FindByName(name);
        for (WorldActorEntry* it = begin; it < end; ++it)
        {
            if (it->type == type)
                Entity_RemoveWithChildren(entity(it), 0);
        }
        break;
    }
    case kCommandSetActorDroneAction:
    {
        const int32_t type = ObjType_FindByName(name);
        for (WorldActorEntry* it = begin; it < end; ++it)
        {
            if (type > 1 && it->type != type)
                continue;
            Entity* const target = entity(it);
            ClearDroneQueue(target);
            WorldMessageDroneAction message;
            WorldMessage_Init(&message, kObjMsgActorSetDroneAction);
            message.action = static_cast<int32_t>(data->args[16]);
            message.position = target->position;
            Entity_GetWorldAngles(target, message.angles);
            it->actor->HandleMessage(&message);
        }
        break;
    }
    case kCommandSetActorModelValue:
    {
        const int32_t type = ObjType_FindByName(name);
        for (WorldActorEntry* it = begin; it < end; ++it)
        {
            if (it->type == type)
                Entity_SetModelValue(entity(it), static_cast<uint8_t>(data->args[16]),
                                     static_cast<uint8_t>(data->args[17]), false);
        }
        break;
    }
    case kCommandBeginScriptedAction:
    {
        const int32_t type = ObjType_FindByName(name);
        WorldMessageScriptedAction message;
        WorldMessage_Init(&message, kObjMsgActorScriptedActionBegin);
        message.arguments = &data->args[16];
        message.repeatsGoals = data->args[17];
        for (WorldActorEntry* it = begin; it < end; ++it)
        {
            if (it->type == type && !entity(it)->removalLink.prev)
                it->actor->HandleMessage(&message);
        }
        break;
    }
    case kCommandMoveActorsToElement:
    {
        LevelElement* const element = LevelElements_FindById(world->elementLists, static_cast<uint16_t>(data->args[16]));
        if (!element)
            break;
        const int32_t type = ObjType_FindByName(name);
        for (WorldActorEntry* it = begin; it < end; ++it)
        {
            if (it->type != type)
                continue;
            const Vec4 position = ElementPosition(element);
            Entity_MoveToPosition(entity(it), &position, element->anglesAndScale, 1, 0);
        }
        break;
    }
    case kCommandSetNpcChallenge:
    {
        const int32_t type = ObjType_FindByName(name);
        const int32_t index =
            WorldChallenges_FindSortedName(static_cast<int32_t>(g_gameStateDefinition.flagCount) - 1,
                                           g_gameStateDefinition.flagNames + 1,
                                           reinterpret_cast<const char*>(&data->args[16]));
        const int32_t flag = index == -1 ? 0 : index + 1;
        WorldTypeSettings& block = world->typeSettings;
        if (block.npcChallengeCount == 12)
            break;
        for (int32_t i = 0; i < block.npcChallengeCount; ++i)
        {
            if (block.npcChallenges[i].npcType == type)
            {
                block.npcChallenges[i].secondChallengeId = data->args[32];
                block.npcChallenges[i].secondChallengeFlag = flag;
                return kScriptCommandDone;
            }
        }
        ChallengeStartPlace& entry = block.npcChallenges[block.npcChallengeCount];
        entry.npcType = type;
        entry.challengeFlag = flag;
        entry.challengeId = data->args[32];
        entry.goalsId = data->args[33];
        entry.runningGoalsId = data->args[34];
        entry.doneGoalsId = data->args[35];
        ++block.npcChallengeCount;
        break;
    }
    case kCommandWalkActorsToElement:
    {
        const int32_t type = ObjType_FindByName(name);
        const auto id = static_cast<uint16_t>(data->args[16]);
        Vec4 position;
        float angles[3];
        LevelElements_GetPosition(world->elementLists, id, &position);
        LevelElements_GetAngles(world->elementLists, id, angles);
        for (WorldActorEntry* it = begin; it < end; ++it)
        {
            if (type > 1 && it->type != type)
                continue;
            ClearDroneQueue(entity(it));
            WorldMessageDroneAction message;
            WorldMessage_Init(&message, kObjMsgActorSetDroneAction);
            message.action = 1;
            message.position = position;
            message.angles[0] = angles[0];
            message.angles[1] = angles[1];
            message.angles[2] = angles[2];
            it->actor->HandleMessage(&message);
        }
        break;
    }
    case kCommandShowActors:
    {
        const int32_t type = ObjType_FindByName(name);
        for (WorldActorEntry* it = begin; it < end; ++it)
        {
            if (it->type != type)
                continue;
            if (data->args[16])
                avatar_Show(entity(it), world);
            else
                avatar_Hide(entity(it), 1);
        }
        break;
    }
    default:
        return kScriptCommandNotMine;
    }
    return kScriptCommandDone;
}

// 0x8239A230. Commands that queue a condition on the world's entry in use, after which the script skips to the
// block's 27; 27 itself is a no-op, and 103 queues nothing for an unknown flag name.
int32_t ScriptCommand_Conditions(void* command, void* script, bool, bool)
{
    ScriptCommandData* const data = Command(command);
    ScriptCommandData* const next =
        reinterpret_cast<ScriptCommandData*>(reinterpret_cast<uint8_t*>(data) + data->size);
    const char* const name = reinterpret_cast<const char*>(data->args);
    const char* const name2 = reinterpret_cast<const char*>(&data->args[1]);
    ScriptCondition condition;
    const auto begin = [&](uint32_t type) { ScriptCondition_Init(&condition, type, next); };
    bool queue = true;
    switch (data->type)
    {
    case kCommandConditionBlockEnd:
        return kScriptCommandNop;
    case kCommandWhenTimerRunsOut:
        begin(0);
        condition.firstArg.f = static_cast<float>(static_cast<int32_t>(data->args[0]));
        condition.secondArg.u = data->args[1];
        break;
    case kCommandWhenLivingActorCount:
        begin(1);
        condition.firstArg.u = data->args[0];
        condition.secondArg.u = data->args[1];
        break;
    case kCommandObjects30:
        begin(2);
        condition.firstArg.i = ObjType_FindByName(name);
        condition.secondArg.u = data->args[16];
        break;
    case kCommandObjects31:
        begin(3);
        condition.firstArg.u = data->args[0];
        condition.secondArg.u = data->args[1];
        break;
    case kCommandObjects32:
        begin(4);
        condition.firstArg.u = data->args[0];
        condition.secondArg.i = ObjType_FindByName(name2);
        condition.thirdArg.u = data->args[17];
        break;
    case kCommandWhenEntityInElementShape:
        begin(5);
        condition.firstArg.i = ObjType_FindByName(name);
        condition.secondArg.u = data->args[16];
        break;
    case kCommandWhenPlayerInShape:
        begin(6);
        condition.firstArg.u = data->args[0];
        break;
    case kCommandWhenPlayerOutsideShape:
        begin(7);
        condition.firstArg.u = data->args[0];
        break;
    case kCommandWhenLivingActorCountOfType:
    case kCommandObjects49:
        begin(data->type == kCommandWhenLivingActorCountOfType ? 9 : 8);
        condition.firstArg.u = data->args[0];
        condition.secondArg.i = ObjType_FindByName(name2);
        condition.thirdArg.u = data->args[17];
        break;
    case kCommandWhenObjectGone:
        begin(10);
        condition.firstArg.u = data->args[0];
        condition.secondArg.u = data->args[1];
        break;
    case kCommandObjects55:
    case kCommandObjects56:
    case kCommandWhenDronesDone:
        begin(data->type == kCommandObjects55 ? 11 : data->type == kCommandObjects56 ? 12 : 14);
        condition.firstArg.i = ObjType_FindByName(name);
        condition.secondArg.u = data->args[16];
        break;
    case kCommandWhenGhoulyTriggered:
        begin(13);
        condition.firstArg.i = ObjType_FindByName(name);
        condition.secondArg.u = data->args[16];
        condition.thirdArg.u = data->args[17];
        break;
    case kCommandWhenPlayerTalkedToNpc:
        begin(16);
        condition.firstArg.i = ObjType_FindByName(name);
        condition.isRemovedOnceMet = data->args[17];
        condition.thirdArg.u = data->args[18];
        break;
    case kCommandWhenFlag:
    {
        begin(18);
        const int32_t index =
            WorldChallenges_FindSortedName(static_cast<int32_t>(g_gameStateDefinition.flagCount) - 1,
                                           g_gameStateDefinition.flagNames + 1, name);
        condition.firstArg.i = index == -1 ? 0 : index + 1;
        queue = condition.firstArg.i != 0;
        condition.secondArg.u = data->args[16];
        break;
    }
    case kCommandWhenObjectInShape:
        begin(20);
        condition.firstArg.i = ObjType_FindByName(name);
        condition.secondArg.u = data->args[16];
        break;
    default:
        return kScriptCommandNotMine;
    }
    if (queue)
    {
        WorldScripts& block = World(script)->scripts;
        ScriptConditions_Add(&block.stacks[block.stackIndex].conditions, &condition);
    }
    *static_cast<ScriptCommandData**>(command) = ScriptCommand_FindConditionBlockEnd(data);
    return kScriptCommandDone;
}

// 0x8239B768. Cutscene, movie, camera effect and cutcam commands; 16 and 19 wait on the cutscene player while
// the world's scripts.waitsOnCutscene is set, 106 on its queued cutcam.
int32_t ScriptCommand_CutscenesAndMovies(void* command, void* script, bool, bool)
{
    ScriptCommandData* const data = Command(command);
    GameWorld* const world = World(script);
    const AssetId* const id = &data->args[0];
    switch (data->type)
    {
    case kCommandPlayCutscene:
    {
        CutscenePlayer* const player = world->cutscenePlayer;
        int32_t& waiting = world->scripts.waitsOnCutscene;
        if (!waiting)
        {
            CutscenePlayer_Play(player, id, 1, static_cast<int32_t>(data->args[3]), CommandFloat(data, 0x18) > 0.0f);
            if (!CommandByte(data, 0x0F))
                return kScriptCommandDone;
            waiting = 1;
            EntityGroupPauses_HoldOrRelease(&world->holds, CutsceneGroups(data), 0);
            return 0;
        }
        const Cutscene* const cutscene = player->current;
        if (CutsceneDone(cutscene))
        {
            bool ready = true;
            if (CommandByte(data, 0x0C))
            {
                if (!g_dropsNextTransition && !g_transitionHolds)
                {
                    Transitions_Begin(0, 0);
                    g_dropsNextTransition = 1;
                }
                ready = Game_IsLoading();
            }
            if (!ready)
                return 0;
            waiting = 0;
            CutscenePlayer_StopAll(player);
            EntityGroupPauses_HoldOrRelease(&world->holds, CutsceneGroups(data), 1);
            return kScriptCommandDone;
        }
        // The Xbox reads the length without checking for a cutscene.
        if (cutscene && cutscene->length - player->time < CommandFloat(data, 0x18))
        {
            waiting = 0;
            player->heldGroups = CutsceneGroups(data);
            return kScriptCommandDone;
        }
        return 0;
    }
    case kCommandPlayMovie:
        return ScriptCommand_RunMovie(world, id, CommandFloat(data, 0x18), CommandFloat(data, 0x1C),
                                 CommandFloat(data, 0x0C), static_cast<int32_t>(data->args[2]),
                                 static_cast<int32_t>(data->args[3]));
    case kCommandWaitForCutscene:
    {
        CutscenePlayer* const player = world->cutscenePlayer;
        int32_t& waiting = world->scripts.waitsOnCutscene;
        if (!waiting)
        {
            if (!CommandWord(data, 0x8C))
                return kScriptCommandDone;
            waiting = 1;
            return 0;
        }
        if (!CutsceneDone(player->current))
            return 0;
        waiting = 0;
        CutscenePlayer_StopAll(player);
        return kScriptCommandDone;
    }
    case kCommandPlayRumble:
        if (Profile* const player = g_session.players[0])
            RumbleEffects_Play(id, &kZeroPosition, 1.0f, static_cast<uint32_t>(player->padIndex));
        return kScriptCommandDone;
    case kCommandPlayCameraEffect:
        CameraEffects_StartFromAsset(id, &kZeroPosition);
        return kScriptCommandDone;
    case kCommandPlayCutCam:
    {
        CutCam*& queued = world->scriptRequests.cutCam;
        if (queued)
        {
            if (queued->keyIndex != -2)
                return 0;
            queued = nullptr;
            return kScriptCommandDone;
        }
        if (!*id)
            return kScriptCommandDone;
        CutCamQueue* const queue = world->cutCams;
        CutCam* cutCam = nullptr;
        if (void* const asset = Asset_Get(id, 0))
        {
            cutCam = reinterpret_cast<CutCam*>(RingQueue_PushBack(queue->queue));
            CutCam_Init(queue, cutCam, asset, static_cast<int32_t>(Asset_GetSize(asset) / kCutCamKeySize));
            Asset_Release(asset);
        }
        queued = cutCam;
        return 0;
    }
    case kCommandPreopenMovies:
        // The commands after this one, up to an empty one: start intro movies are opened, cutscenes readied.
        for (auto* sub = reinterpret_cast<ScriptCommandData*>(reinterpret_cast<uint8_t*>(data) + data->size);
             sub->type; sub = reinterpret_cast<ScriptCommandData*>(reinterpret_cast<uint8_t*>(sub) + sub->size))
        {
            if (sub->type == kCommandPlayMovie)
            {
                if (Movie_SameAsset(&g_startIntroLevelId, &world->assetId))
                    World_PreopenMovie(world, &sub->args[0]);
            }
            else if (sub->type == kCommandPlayCutscene)
            {
                AssetId cutscene = sub->args[0];
                if (cutscene)
                    AssetId_SetType(&cutscene, kCutsceneAssetType);
                Cutscene_PreopenMovies(world, &cutscene);
            }
        }
        return kScriptCommandDone;
    case kCommandPlayLanguageMovie:
    {
        const uint32_t language = static_cast<uint32_t>(g_languageIndex - 2);
        AssetId movie = language < std::size(kLanguageMovieArg) ? data->args[kLanguageMovieArg[language]]
                                                                 : data->args[0];
        if (!movie)
            movie = data->args[0];
        return ScriptCommand_RunMovie(world, &movie, CommandFloat(data, 0x54), CommandFloat(data, 0x58),
                                 CommandFloat(data, 0x48), static_cast<int32_t>(data->args[17]),
                                 static_cast<int32_t>(data->args[18]));
    }
    case kCommandPlayRandomMovie:
    {
        // Outside a running movie one of the six ids is picked at random, keeping the first when it's empty.
        const WorldMovie& playing = world->movie;
        AssetId movie = data->args[0];
        const bool running = playing.movie && !(playing.fadeOutStart > 0.0f) && playing.state;
        if (!running)
        {
            g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
            const uint32_t bits = (g_randomSeed & 0x7FFFFF) | 0x3F800000;
            float draw;
            std::memcpy(&draw, &bits, sizeof(draw));
            const int32_t pick = static_cast<int32_t>((draw - 1.0f) * 6.0f);
            if (data->args[pick])
                movie = data->args[pick];
        }
        return ScriptCommand_RunMovie(world, &movie, CommandFloat(data, 0x2C), CommandFloat(data, 0x30),
                                 CommandFloat(data, 0x20), static_cast<int32_t>(data->args[7]),
                                 static_cast<int32_t>(data->args[8]));
    }
    default:
        return kScriptCommandNotMine;
    }
}

// 0x8239BDD8. Starts the movie, or with one running waits on it; 3 once done, else 0. With a positive fadeOutTime it's
// done that long before the end and the movie fades out, otherwise at state 5 or the skip button.
int32_t ScriptCommand_RunMovie(GameWorld* world, const AssetId* id, float fadeInTime, float fadeOutTime,
                          float decibels, int32_t flag, int32_t intro)
{
    WorldMovie& movie = world->movie;
    WorldPad* const pad = world->scriptRequests.movieSkipPad;
    const bool running = movie.movie && !(movie.fadeOutStart > 0.0f) && movie.state;
    if (!running)
    {
        const bool loop = fadeOutTime > 0.0f;
        if (!World_PlayPreopenedMovie(world, flag, loop))
            World_PlayMovie(world, id, flag, loop);
        World_StartMoviePlayback(world, intro, 1);
        if (g_transitionModel)
        {
            movie.wantsPause = 1;
            movie.overridesPause = 1;
            World_PauseMovie(world);
        }
        movie.fadeInTime = fadeInTime;
        const float gain = static_cast<float>(std::pow(10.0, decibels * 0.05));
        if (movie.movie)
        {
            void* voice = nullptr;
            XMedia2Player_GetAudioVoice(movie.movie->player, &voice);
            XAudioSourceVoice_SetVolume(voice, gain);
        }
        World_AttachPad(world, pad, "movieskip", 0, 1);
        return 0;
    }
    if (movie.movie && movie.state == 4)
    {
        if (!g_transitionModel)
        {
            movie.wantsPause = 0;
            movie.overridesPause = 1;
            World_ResumeMovie(world);
        }
        return 0;
    }
    if (fadeOutTime > 0.0f)
    {
        const float timeLeft = movie.movie ? movie.movie->length - movie.time : 0.0f;
        if (timeLeft > fadeOutTime)
            return 0;
        World_DetachPad(world, pad);
        if (movie.fadeOutStart == 0.0f)
        {
            movie.fadeOutStart = movie.time;
            movie.fadeInTime = 0.0f;
        }
        return kScriptCommandDone;
    }
    const bool ended = movie.movie && movie.state == 5;
    if (!ended && !(pad->state.samples[pad->state.latestIndex].pressed & kMovieSkipButton))
        return 0;
    World_DetachPad(world, pad);
    World_StopMovie(world);
    return kScriptCommandDone;
}

// 0x8239C048. Commands on the world's local entity (World_GetLocalPlayerActor) and its type 4 elements.
// Command 59 returns 0, to wait, while there's no entity or its queue's front is set without isDroneDone.
int32_t ScriptCommand_LocalPlayer(void* command, void* script, bool sceneHasBegun, bool)
{
    ScriptCommandData* const data = Command(command);
    GameWorld* const world = World(script);
    switch (data->type)
    {
    case kCommandRemovePlayer:
        if (Entity* const entity = World_GetLocalPlayerActor(world))
            Entity_RemoveWithChildren(entity, 0);
        break;
    case kCommandSpawnPlayer:
    {
        const uint16_t id = CommandHalf(data, 8);
        if (sceneHasBegun)
        {
            if (LevelElementPlayerSpawn* const element = FindPlayerSpawnElement(world->elementLists, id))
                LevelElementType_bool(element, world, 1);
        }
        else if (world->queuedPlayerElementCount < 4)
        {
            world->queuedPlayerElementIds[world->queuedPlayerElementCount++] = id;
        }
        break;
    }
    case kCommandSetPlayerTargetable:
        if (Entity* const entity = World_GetLocalPlayerActor(world))
        {
            if (TargetBox* const box = entity->targetBox)
                box->untargetableCount += data->args[0] ? -1 : 1;
        }
        break;
    case kCommandWaitForPlayerDrone:
    {
        Entity* const entity = World_GetLocalPlayerActor(world);
        if (!entity || (Entity_GetDroneActionKind(entity) && !entity->isDroneDone))
            return 0;
        break;
    }
    case kCommandHoldPlayerInput:
        if (Entity* const entity = World_GetLocalPlayerActor(world))
            ++entity->body->noInputCount;
        break;
    case kCommandReleasePlayerInput:
        if (Entity* const entity = World_GetLocalPlayerActor(world))
            --entity->body->noInputCount;
        break;
    case kCommandMovePlayerToSpawn:
        if (Entity* const entity = World_GetLocalPlayerActor(world))
        {
            if (LevelElementPlayerSpawn* const element = FindPlayerSpawnElement(world->elementLists, static_cast<int32_t>(data->args[0])))
            {
                const Vec4 position = ElementPosition(element);
                Entity_MoveToPosition(entity, &position, element->anglesAndScale, 0, 0);
            }
        }
        break;
    case kCommandUi74:
        World_GetLocalPlayerActor(world);
        break;
    default:
        return kScriptCommandNotMine;
    }
    return kScriptCommandDone;
}

namespace
{
constexpr int32_t kCommandSetBackgroundAndNavigation = 1;
constexpr int32_t kCommandCreateObject = 2;
constexpr int32_t kCommandLoadBundles = 3;
constexpr int32_t kCommandSetWorldFlags = 4;
constexpr int32_t kCommandWorld5 = 5;
constexpr int32_t kCommandSetSearchRange = 7;
constexpr int32_t kCommandSetNoAttackTime = 8;
constexpr int32_t kCommandWorld11 = 11;
constexpr int32_t kCommandSetLighting = 39;
constexpr int32_t kCommandWorld40 = 40;
constexpr int32_t kCommandSetSkyModel = 44;
constexpr int32_t kCommandSetCameraDistance = 52;
constexpr int32_t kCommandWorld65 = 65;
constexpr int32_t kCommandCreateObjectFromSecondArg = 76;
constexpr int32_t kCommandSetBackgroundParams = 77;
constexpr int32_t kCommandSetLevelElements = 78;
constexpr int32_t kCommandWorld80 = 80;
constexpr int32_t kCommandWorld81 = 81;
constexpr int32_t kCommandRunScript = 82;
constexpr int32_t kCommandSetFog = 83;
constexpr int32_t kCommandSetDepthOfField = 84;
constexpr int32_t kCommandSetLightingByRotation = 85;
constexpr int32_t kCommandSetSceneId = 86;
constexpr int32_t kCommandRunScriptOnNewStack = 90;
constexpr int32_t kCommandPopScriptStack = 91;
constexpr int32_t kCommandWorld92 = 92;
constexpr int32_t kCommandAddClouds = 105;
constexpr int32_t kCommandWorld107 = 107;
constexpr int32_t kCommandSetBloom = 108;
constexpr int32_t kCommandAddPollen = 114;
constexpr int32_t kCommandAddButterflies = 115;
constexpr int32_t kCommandWorld116 = 116;
constexpr int32_t kCommandSetWind = 121;
constexpr int32_t kCommandAddWindSprites = 122;
constexpr int32_t kCommandRequestLevel = 123;
constexpr int32_t kCommandUnloadLevel = 124;
constexpr int32_t kCommandAddWaterSheet = 125;
constexpr int32_t kCommandSetSecondLight = 126;
constexpr int32_t kCommandTurnModel = 127;
constexpr int32_t kCommandSetSharedEnvMap = 128;
constexpr int32_t kCommandSetLevelNumber = 130;
constexpr int32_t kCommandSetCloudShadows = 131;
constexpr int32_t kCommandCreateTexturePools = 132;
constexpr int32_t kCommandSetShadowRanges = 135;
constexpr int32_t kCommandHideAttachment = 136;
constexpr int32_t kCommandSetToneMapping = 145;
constexpr int32_t kCommandSetReverb = 146;
constexpr int32_t kCommandSetScatterVariant = 148;
constexpr int32_t kCommandSetWaterLevel = 150;
constexpr int32_t kCommandSetHingeMotor = 152;
constexpr int32_t kCommandSetWaterSimulation = 153;
constexpr int32_t kCommandSetDigitModels = 154;
constexpr int32_t kCommandSetMembraneWind = 155;
constexpr int32_t kCommandStartAttachmentEffects = 157;
constexpr int32_t kCommandSetBlobColour = 158;
constexpr int32_t kCommandSetAttachmentModelValue = 159;
constexpr int32_t kCommandSetWaterColours = 160;
constexpr int32_t kCommandWorld166 = 166;

constexpr float kTwoPi = 6.2831855f;       // flt_8210987C
constexpr float kCloudHeight = 200.0f;     // flt_82102C38, command 105's second kind of cloud
constexpr float kByteScale = 1.0f / 255.0f; // flt_82109874
constexpr uint32_t kWaterEntryDataSize = 0x11C; // command 125's arguments, from a water entry's swellScale on

const uint8_t* CommandBytes(const ScriptCommandData* data, size_t offset)
{
    return reinterpret_cast<const uint8_t*>(data) + offset;
}

const AssetId* CommandId(const ScriptCommandData* data, size_t offset)
{
    return reinterpret_cast<const AssetId*>(CommandBytes(data, offset));
}

const char* CommandText(const ScriptCommandData* data, size_t offset)
{
    return reinterpret_cast<const char*>(CommandBytes(data, offset));
}

// The colour word at the offset as Color_UnpackArgb gives it; the Xbox unpacks it inline with vector ops.
Vec4 CommandColor(const ScriptCommandData* data, size_t offset)
{
    Vec4 color;
    Color_UnpackArgb(CommandWord(data, offset), &color.x);
    return color;
}

// A draw from g_randomSeed in [0, 1).
float RandomDraw()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    const uint32_t bits = (g_randomSeed & 0x7FFFFF) | 0x3F800000;
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value - 1.0f;
}

float Lerp(float from, float to, float t)
{
    return (to - from) * t + from;
}

// Commands 39 and 126's light direction, from the angles at 0x10 and 0x14.
Vec4 LightDirection(const ScriptCommandData* data)
{
    return Vector3_MoveAlongAngles(Vec4{0.0f, 0.0f, 0.0f, 0.0f}, CommandFloat(data, 0x10),
                                        CommandFloat(data, 0x14), 1.0f);
}

void PostLightingUpdated(WorldEnvironment* environment)
{
    WorldMessage message;
    WorldMessage_Init(&message, kObjMsgSceneLightingUpdated);
    World_SendToObjects(environment->world, &message);
}

// The inlined level script lookup: the world's, or with none the current slot's world's.
LevelScript* WorldScript(GameWorld* world)
{
    if (!world)
        world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    return world ? &world->level->script : nullptr;
}

// A cloud's transform: turned about y by the angle, then placed.
Matrix44 CloudTransform(float angle, float x, float y, float z)
{
    float s;
    float c;
    Math_SinCos(angle, &s, &c);
    return Matrix44{{Vec4{c, 0.0f, s, 0.0f}, Vec4{0.0f, 1.0f, 0.0f, 0.0f}, Vec4{-s, 0.0f, c, 0.0f},
                     Vec4{x, y, z, 1.0f}}};
}

// The attachment named at byte 8 on the avatar's model, null without an avatar, model or match.
ModelInstanceAttachment* AvatarAttachment(GameWorld* world, const ScriptCommandData* data, Entity** avatar)
{
    auto* const entity = static_cast<Entity*>(world->background);
    if (!entity || !entity->model)
        return nullptr;
    *avatar = entity;
    return ModelAttachments_FindByName(reinterpret_cast<ModelInstance*>(entity->model), CommandText(data, 8));
}

// Command 105: adds args[0] clouds with random turns, places and sizes, then with 0x68 set args[0x6C] of the second
// kind at height 200, and sets the clouds' colour and shadowRange once they're set up.
void AddClouds(GameWorld* world, const ScriptCommandData* data)
{
    VolumeClouds* const clouds = &world->volumeClouds;
    const float time = world->clock.time;
    const int32_t count = static_cast<int32_t>(CommandWord(data, 8));
    for (int32_t i = 0; i < count; ++i)
    {
        const float angle = RandomDraw() * kTwoPi;
        const float x = CommandFloat(data, 0x30) + Lerp(-CommandFloat(data, 0x38), CommandFloat(data, 0x38), RandomDraw());
        const float y = CommandFloat(data, 0x2C) + Lerp(-CommandFloat(data, 0x3C), CommandFloat(data, 0x3C), RandomDraw());
        const float z = CommandFloat(data, 0x34) + Lerp(-CommandFloat(data, 0x40), CommandFloat(data, 0x40), RandomDraw());
        const Matrix44 transform = CloudTransform(angle, x, y, z);
        const float t4 = RandomDraw();
        const float t3 = RandomDraw();
        const float t2 = RandomDraw();
        const float t1 = RandomDraw();
        VolumeClouds_AddCloud(clouds, CommandId(data, 0x10), CommandId(data, 0x14),
                              CommandWord(data, 0x18) ? CommandId(data, 0x1C) : nullptr, &transform,
                              Lerp(CommandFloat(data, 0x44), CommandFloat(data, 0x48), t1),
                              Lerp(CommandFloat(data, 0x4C), CommandFloat(data, 0x50), t2),
                              Lerp(CommandFloat(data, 0x54), CommandFloat(data, 0x58), t3),
                              Lerp(CommandFloat(data, 0x24), CommandFloat(data, 0x28), t4), CommandFloat(data, 0x30),
                              CommandFloat(data, 0x34), CommandFloat(data, 0x38), CommandFloat(data, 0x40),
                              CommandFloat(data, 0x5C), CommandFloat(data, 0x60), CommandFloat(data, 0x64), time);
    }
    if (CommandWord(data, 0x68))
    {
        const int32_t count2 = static_cast<int32_t>(CommandWord(data, 0x6C));
        for (int32_t i = 0; i < count2; ++i)
        {
            const float angle = RandomDraw() * kTwoPi;
            const float x =
                CommandFloat(data, 0x74) + Lerp(-CommandFloat(data, 0x7C), CommandFloat(data, 0x7C), RandomDraw());
            const float z =
                CommandFloat(data, 0x78) + Lerp(-CommandFloat(data, 0x80), CommandFloat(data, 0x80), RandomDraw());
            const Matrix44 transform = CloudTransform(angle, x, kCloudHeight, z);
            const float t2 = RandomDraw();
            const float t1 = RandomDraw();
            VolumeClouds_AddFlatCloud(clouds, CommandId(data, 0x70), &transform,
                                                Lerp(CommandFloat(data, 0x84), CommandFloat(data, 0x88), t1),
                                                Lerp(CommandFloat(data, 0x8C), CommandFloat(data, 0x90), t2),
                                                CommandFloat(data, 0x74), CommandFloat(data, 0x78),
                                                CommandFloat(data, 0x7C), CommandFloat(data, 0x80),
                                                CommandFloat(data, 0x94), CommandFloat(data, 0x98),
                                                CommandFloat(data, 0x9C), time);
        }
    }
    const Vec4 color{CommandByte(data, 0xC) * kByteScale, CommandByte(data, 0xD) * kByteScale,
                     CommandByte(data, 0xE) * kByteScale, 1.0f};
    if (clouds->isReady)
        clouds->color = color;
    if (clouds->isReady)
        clouds->shadowRange = CommandFloat(data, 0x20);
}

// Command 83: the fog of the environment's first record, the near kind while 0x28 isn't positive.
void SetFog(GameWorld* world, const ScriptCommandData* data)
{
    WorldEnvironmentRecord& record = world->environment->records[0];
    const Vec4 near = CommandColor(data, 0x24);
    const Vec4 far = CommandColor(data, 0x40);
    Vec4 scaled = CommandColor(data, 0x44);
    const float scale = CommandFloat(data, 0x48);
    scaled = Vec4{scaled.x * scale, scaled.y * scale, scaled.z * scale, scaled.w * scale};
    if (!(CommandFloat(data, 0x28) > 0.0f))
    {
        record.fogColor = near;
        record.fogAmount = CommandFloat(data, 0x14);
        record.fogStart = CommandFloat(data, 0x0C);
        record.fogEnd = CommandFloat(data, 0x10);
        record.unk70 = static_cast<int32_t>(CommandWord(data, 8));
        record.desaturateStart = CommandFloat(data, 0x1C);
        record.desaturateEnd = CommandFloat(data, 0x20);
        record.desaturation = CommandFloat(data, 0x18);
    }
    else
    {
        record.fogBlendTime = CommandFloat(data, 0x28);
        record.fogBlendBackTime = CommandFloat(data, 0x2C);
        record.fogBlendTimer = 0.0f;
        record.targetFogAmount = CommandFloat(data, 0x14);
        record.targetFogStart = CommandFloat(data, 0x0C);
        record.fogBlendMode = CommandFloat(data, 0x2C) > 0.0f ? 0 : 1;
        record.unkD0 = static_cast<int32_t>(CommandWord(data, 8));
        record.targetFogEnd = CommandFloat(data, 0x10);
        record.targetDesaturateStart = CommandFloat(data, 0x1C);
        record.targetDesaturateEnd = CommandFloat(data, 0x20);
        record.targetDesaturation = CommandFloat(data, 0x18);
        for (int i = 0; i < 4; ++i)
            record.targetWaterFogValues[i] = CommandFloat(data, 0x30 + 4 * i);
        record.targetFogColor = near;
        record.targetWaterFogColor = far;
        record.targetWaterEffectColor = scaled;
    }
    for (int i = 0; i < 4; ++i)
        record.waterFogValues[i] = CommandFloat(data, 0x30 + 4 * i);
    record.waterEffectColor = scaled;
    record.waterFogColor = far;
    if (!world->fog)
        FxFog_Create(world);
}

// Command 145: the tone mapping state, twenty words from byte 8.
void SetToneMapping(const ScriptCommandData* data)
{
    g_adaptsExposure = static_cast<int32_t>(CommandWord(data, 0x08));
    g_targetLuminance = CommandFloat(data, 0x0C);
    g_luminanceAdaptRate = CommandFloat(data, 0x10);
    g_luminancePower = CommandFloat(data, 0x14);
    g_neutralExposure = CommandFloat(data, 0x18);
    g_exposureStrength = CommandFloat(data, 0x1C);
    g_marksGlow = static_cast<int32_t>(CommandWord(data, 0x20));
    g_glowThreshold = CommandFloat(data, 0x24);
    g_glowAmount = CommandFloat(data, 0x28);
    g_usesToneShares = static_cast<int32_t>(CommandWord(data, 0x2C));
    for (int i = 0; i < 10; ++i)
        g_toneShares[i] = CommandFloat(data, 0x30 + 4 * i);
}

void PutWord(uint8_t* at, uint32_t value)
{
    std::memcpy(at, &value, sizeof(value));
}
} // namespace

// 0x8239C318. The world's settings: lighting, fog, clouds, water, its background, objects queued until it loads,
// level loads and the avatar's attachments. 82, 90 and 91 change the script stack and return 1.
int32_t ScriptCommand_World(void* command, void* script, bool sceneHasBegun, bool)
{
    auto** const cursor = static_cast<ScriptCommandData**>(command);
    ScriptCommandData* const data = *cursor;
    GameWorld* const world = World(script);
    switch (data->type)
    {
    case kCommandSetBackgroundAndNavigation:
    {
        WorldBackground* const background = world->setup.background;
        WorldLevel* const level = world->level;
        background->boundsAndTint[0] = CommandFloat(data, 0x1C);
        background->boundsAndTint[1] = CommandFloat(data, 0x20);
        background->boundsAndTint[2] = CommandFloat(data, 0x30);
        background->boundsAndTint[3] = CommandFloat(data, 0x34);
        background->boundsAndTint[4] = CommandFloat(data, 0x38);
        background->modelId = CommandWord(data, 8);
        background->animationId = 0;
        background->animationEventsId = 0;
        if (!background->paramsId)
            NamedAssets_Find("background_params", &background->paramsId);
        world->navigation.meshAsset = CommandWord(data, 0x10);
        world->navigation.preprocessedMeshAsset = CommandWord(data, 0x14);
        world->navigation.shapesAsset = CommandWord(data, 0x18);
        level->indicators.mapTexture = CommandWord(data, 0xC);
        world->textureGrid.grid.wantedCellSizeX = static_cast<int32_t>(CommandFloat(data, 0x24));
        world->textureGrid.grid.wantedCellSizeZ = static_cast<int32_t>(CommandFloat(data, 0x2C));
        world->textureGrid.grid.wantedCellSizeY = static_cast<int32_t>(CommandFloat(data, 0x28));
        break;
    }
    case kCommandCreateObject:
    case kCommandCreateObjectFromSecondArg:
    {
        const size_t offset = data->type == kCommandCreateObject ? 8 : 0xC;
        if (!sceneHasBegun)
        {
            QueuedObjectParams* const queue = world->setup.queuedObjects;
            queue->paramsIds[queue->paramsCount++] = CommandWord(data, offset);
        }
        else
        {
            World_CreateObjectFromParams(CommandId(data, offset), world);
        }
        break;
    }
    case kCommandLoadBundles:
    {
        BundleOwner* const owner = &world->bundles;
        if (CommandWord(data, 0xC))
        {
            const AssetId garage = AssetId_FromName("aid_bundle_banjoxdlc_garage", 0);
            if (Movie_SameAsset(CommandId(data, 0xC), &garage))
            {
                AssetBundle_Load(owner, CommandId(data, 0xC), true, true, false);
                AssetBundle_LoadLocalized(owner, "aid_bundle_banjoxdlc_loctext_garage", true, false);
            }
            else
            {
                AssetBundle_Load(owner, CommandId(data, 0xC), true, false, false);
            }
            LevelScript_NoteBundle(WorldScript(world), CommandId(data, 0xC));
        }
        if (CommandWord(data, 0x10))
        {
            AssetBundle_LoadStream(owner, CommandId(data, 0x10), true);
            LevelScript_NoteStreamBundle(WorldScript(world), CommandId(data, 0x10));
        }
        break;
    }
    case kCommandSetWorldFlags:
        world->flags = CommandWord(data, 8);
        break;
    case kCommandWorld5:
    case kCommandWorld11:
    case kCommandWorld40:
    case kCommandWorld65:
    case kCommandWorld80:
    case kCommandWorld81:
    case kCommandWorld92:
    case kCommandWorld107:
    case kCommandWorld116:
        break;
    case kCommandSetSearchRange:
    {
        const int32_t type = ObjType_FindByName(CommandText(data, 8));
        const float value = CommandFloat(data, 0x48);
        WorldTypeSettings& block = world->typeSettings;
        block.searchRanges[block.searchRangeCount].objectType = type;
        block.searchRanges[block.searchRangeCount].range = static_cast<uint16_t>(static_cast<int32_t>(value));
        ++block.searchRangeCount;
        for (WorldPlayerActor* it = world->playerActors; it < world->playerActorsEnd; ++it)
        {
            if (it->kind == 1 && it->type == type && it->actor->strategy)
                it->actor->strategy->searchRadius = value;
        }
        break;
    }
    case kCommandSetNoAttackTime:
    {
        const int32_t type = ObjType_FindByName(CommandText(data, 8));
        const float value = CommandFloat(data, 0x48);
        WorldTypeSettings& block = world->typeSettings;
        block.noAttackTimes[block.noAttackTimeCount].objectType = type;
        block.noAttackTimes[block.noAttackTimeCount].time = value;
        ++block.noAttackTimeCount;
        WorldMessageNoAttackTimer message;
        WorldMessage_Init(&message, kObjMsgActorSetNoAttackTimer);
        message.time = value;
        SendToType(world, type, &message);
        break;
    }
    case kCommandSetLighting:
    {
        WorldEnvironment* const environment = world->environment;
        const Vec4 glow = CommandColor(data, 0x20);
        const Vec4 light = CommandColor(data, 0xC);
        const Vec4 direction = LightDirection(data);
        environment->isApplied = 0;
        environment->records[0].ambientColor = CommandColor(data, 8);
        PostLightingUpdated(environment);
        environment->records[0].alternateAmbientColor = glow;
        if (glow.x != 0.0f || glow.y != 0.0f || glow.z != 0.0f)
            environment->hasAlternateAmbient = 1;
        environment->records[0].lightColor = light;
        environment->records[0].lightDirection = direction;
        environment->records[0].lightIntensity = CommandFloat(data, 0x1C);
        break;
    }
    case kCommandSetSecondLight:
    {
        WorldEnvironmentRecord& record = world->environment->records[0];
        const Vec4 direction = LightDirection(data);
        record.unk50 = static_cast<int32_t>(CommandWord(data, 8));
        record.secondLightColor = CommandColor(data, 0xC);
        record.secondLightDirection = direction;
        record.secondLightIntensity = CommandFloat(data, 0x1C);
        break;
    }
    case kCommandSetLightingByRotation:
    {
        WorldEnvironment* const environment = world->environment;
        const Vec4 ambient = CommandColor(data, 8);
        const Vec4 light = CommandColor(data, 0x10);
        // The Xbox makes unit z from v39 | v71, with v39 taken as zero as elsewhere.
        const Vec4 direction =
            Vector3_RotateByEulerXYZ(reinterpret_cast<const float*>(CommandBytes(data, 0x14)), Vec4{0.0f, 0.0f, 1.0f, 0.0f});
        environment->isApplied = 0;
        environment->records[0].ambientColor = ambient;
        PostLightingUpdated(environment);
        environment->records[0].lightColor = light;
        environment->records[0].lightDirection = direction;
        break;
    }
    case kCommandSetFog:
        SetFog(world, data);
        break;
    case kCommandSetSkyModel:
        if (CommandWord(data, 8))
        {
            SkyModels* const block = world->skyModels;
            const uint32_t marksStencil = CommandWord(data, 0x1C);
            for (SkyModel& entry : block->models)
            {
                if (entry.model)
                {
                    DelayedRelease_Free(entry.model);
                    entry.model = nullptr;
                }
            }
            SkyModels_SetModel(block, 0, CommandId(data, 8), 1.0f, static_cast<int32_t>(marksStencil));
            world->skyModels->models[0].staysAtOrigin = CommandWord(data, 0xC);
            SkyModels_SetSpinRates(world->skyModels, 0, reinterpret_cast<const float*>(CommandBytes(data, 0x10)));
        }
        break;
    case kCommandAddClouds:
        AddClouds(world, data);
        break;
    case kCommandSetCloudShadows:
        world->volumeClouds.shadowStrength = CommandFloat(data, 8);
        world->volumeClouds.hasShadowSettings = 1;
        world->volumeClouds.darkestShadow = CommandFloat(data, 0xC);
        break;
    case kCommandSetBloom:
        for (int i = 0; i < 5; ++i)
            world->environment->records[0].bloomValues[i] = CommandFloat(data, 8 + 4 * i);
        break;
    case kCommandAddWaterSheet:
        if (LevelWater* const water = world->water)
        {
            auto* const entry = static_cast<LevelWaterSheet*>(Array_Push(&water->sheets));
            std::memcpy(&entry->swellScale, CommandBytes(data, 8), kWaterEntryDataSize);
            auto* const built = reinterpret_cast<uint8_t*>(&entry->isBuilt);
            std::memset(built, 0, reinterpret_cast<uint8_t*>(&entry->swellScale) - built);
            entry->index = static_cast<int32_t>(Array_Count(water->sheets)) - 1;
        }
        break;
    case kCommandSetWaterSimulation:
        if (LevelWater* const water = world->water)
            std::memcpy(&water->simSizeShift, CommandBytes(data, 8), 0x34);
        break;
    case kCommandSetWaterLevel:
        if (LevelWater* const water = world->water)
            LevelWater_ApplyLevelRecord(water, reinterpret_cast<const uint32_t*>(CommandBytes(data, 8)));
        break;
    case kCommandSetWaterColours:
        if (LevelWater* const water = world->water)
        {
            if (Array_Count(water->sheets) > 0)
            {
                auto* const entry = static_cast<LevelWaterSheet*>(Array_At(water->sheets, 0));
                PutWord(entry->highlightColour, CommandWord(data, 0x08));
                PutWord(entry->secondHighlightColour, CommandWord(data, 0x0C));
                PutWord(entry->shoreColour, CommandWord(data, 0x10));
                PutWord(entry->swellColour, CommandWord(data, 0x14));
                PutWord(entry->waterColour, CommandWord(data, 0x18));
            }
        }
        break;
    case kCommandSetMembraneWind:
        g_membraneWindStrength = CommandFloat(data, 0x08);
        g_membraneWindJitter = CommandFloat(data, 0x0C);
        g_membraneGravity = CommandFloat(data, 0x10);
        break;
    case kCommandSetBlobColour:
        if (EffectManager* const manager = world->effectManager)
        {
            // The Xbox stores the word, then its low byte: 0x7F when any other byte is set.
            const uint32_t value = CommandWord(data, 8);
            manager->blobColour = (value & 0xFFFFFF00u) | ((value & 0xFFFFFF00u) ? 0x7Fu : 0u);
        }
        break;
    case kCommandSetLevelNumber:
        world->levelNumber = static_cast<int32_t>(CommandWord(data, 8));
        break;
    case kCommandSetWind:
    {
        const Vec4 low{CommandFloat(data, 0x0C), CommandFloat(data, 0x10), CommandFloat(data, 0x14), 1.0f};
        void* const image = Asset_Get(CommandId(data, 8), 0);
        D3DXCreateVolumeTextureFromFileInMemory(g_device, image, Asset_GetSize(image), &world->wind.windTexture);
        Asset_Release(image);
        world->wind.lowCorner = low;
        const Vec4 high{CommandFloat(data, 0x18), CommandFloat(data, 0x1C), CommandFloat(data, 0x20), 1.0f};
        world->wind.gustLow = CommandFloat(data, 0x24);
        world->wind.gustHigh = CommandFloat(data, 0x28);
        world->wind.gustChance = CommandFloat(data, 0x2C);
        // vrefp: w comes out as 1 / 0.
        world->wind.inverseSize = Vec4{1.0f / (high.x - low.x), 1.0f / (high.y - low.y), 1.0f / (high.z - low.z),
                              1.0f / (high.w - low.w)};
        break;
    }
    case kCommandAddWindSprites:
        WorldWind_AddSpriteSet(world, CommandId(data, 8), CommandId(data, 0xC),
                                            static_cast<uint32_t>(CommandWord(data, 0x10)),
                                            CommandFloat(data, 0x14), CommandFloat(data, 0x18));
        break;
    case kCommandSetCameraDistance:
    {
        const auto state = static_cast<uint32_t>(CommandWord(data, 0xC));
        if (state == 0 || state == 1 || !world)
            break;
        Entity* const entity = World_GetLocalPlayerActor(world);
        if (!entity || !entity->camera)
            break;
        PlayerCamera* const block = entity->camera;
        if (state != block->userDistance)
        {
            block->userDistance = state;
            block->targetIsNotBrawler = 1;
        }
        break;
    }
    case kCommandSetShadowRanges:
    {
        const float a = CommandFloat(data, 0xC);
        const float b = CommandFloat(data, 0x10);
        const float c = CommandFloat(data, 0x14);
        const float d = CommandFloat(data, 0x18);
        world->drawsFarShadowTile = CommandWord(data, 8);
        world->shadowDistanceLow = a - b >= 0.0f ? b : a;
        world->shadowDistanceHigh = a - b >= 0.0f ? a : b;
        world->shadowScaleLow = c - d >= 0.0f ? d : c;
        world->shadowScaleHigh = c - d >= 0.0f ? c : d;
        break;
    }
    case kCommandSetBackgroundParams:
        world->setup.background->paramsId = CommandWord(data, 8);
        break;
    case kCommandSetLevelElements:
        world->elementsId = CommandWord(data, 8);
        world->highElementsId = CommandWord(data, 0xC);
        break;
    case kCommandRunScript:
    {
        *cursor = reinterpret_cast<ScriptCommandData*>(reinterpret_cast<uint8_t*>(data) + data->size);
        if (void* const asset = Asset_Get(CommandId(data, 8), 0))
        {
            WorldScripts& stack = world->scripts;
            auto* const item =
                static_cast<ScriptStackItem*>(Array_Push(&stack.stacks[stack.stackIndex].scripts));
            item->nextCommand = asset;
            item->script = asset;
            WorldScriptRequests_NoteStartedScript(&world->scriptRequests, asset, CommandId(data, 8));
        }
        return kScriptCommandStackChanged;
    }
    case kCommandRunScriptOnNewStack:
    {
        void* const asset = Asset_Get(CommandId(data, 8), 0);
        *cursor = reinterpret_cast<ScriptCommandData*>(reinterpret_cast<uint8_t*>(data) + data->size);
        if (!asset)
            break;
        World_PushScriptOnNewStack(world, asset, static_cast<int32_t>(CommandWord(data, 0xC)));
        WorldScriptRequests_NoteStartedScript(&world->scriptRequests, asset, CommandId(data, 8));
        return kScriptCommandStackChanged;
    }
    case kCommandPopScriptStack:
    {
        WorldScripts& stack = world->scripts;
        if (stack.stackIndex > 0)
        {
            ScriptStack& top = stack.stacks[stack.stackIndex];
            if (top.scripts)
            {
                Mem_Free(top.scripts);
                top.scripts = nullptr;
            }
            if (top.conditions)
            {
                Mem_Free(top.conditions);
                top.conditions = nullptr;
            }
            --stack.stackIndex;
        }
        return kScriptCommandStackChanged;
    }
    case kCommandSetDepthOfField:
    {
        WorldDepthOfField* const effect = world->depthOfField;
        effect->usesOverride = 0;
        effect->ranges[2] = CommandFloat(data, 0x10);
        effect->ranges[3] = CommandFloat(data, 0x14);
        effect->ranges[0] = CommandFloat(data, 0x08);
        effect->ranges[1] = CommandFloat(data, 0x0C);
        effect->ranges[4] = CommandFloat(data, 0x18);
        effect->fadeEnd = CommandFloat(data, 0x1C);
        effect->fadeStart = CommandFloat(data, 0x20);
        break;
    }
    case kCommandSetScatterVariant:
        world->scatterVariant = CommandWord(data, 8);
        break;
    case kCommandSetSceneId:
        for (WorldSlot& slot : g_worldSlots)
        {
            if (slot.world == world)
            {
                slot.sceneId = CommandWord(data, 8);
                break;
            }
        }
        break;
    case kCommandAddPollen:
        new PollenEffect(world, CommandId(data, 8), static_cast<int32_t>(CommandWord(data, 0xC)),
                          CommandFloat(data, 0x10), CommandFloat(data, 0x14), CommandFloat(data, 0x18),
                          CommandFloat(data, 0x1C), static_cast<int32_t>(CommandWord(data, 0x20)));
        break;
    case kCommandAddButterflies:
        new ButterfliesEffect(world, CommandId(data, 8), static_cast<int32_t>(CommandWord(data, 0xC)),
                          CommandFloat(data, 0x10), CommandFloat(data, 0x14), CommandFloat(data, 0x18));
        break;
    case kCommandSetDigitModels:
    {
        AssetId ids[10];
        std::memcpy(ids, CommandBytes(data, 8), sizeof(ids));
        WorldObjectHolder_CreateDigitModels(world->objectHolder, ids);
        break;
    }
    case kCommandTurnModel:
        TurningParts_TurnModel(&world->turningParts, CommandId(data, 8), CommandFloat(data, 0xC),
                                            CommandWord(data, 0x10), CommandWord(data, 0x14), sceneHasBegun);
        break;
    case kCommandSetHingeMotor:
    {
        const float value = CommandFloat(data, 0x48);
        const float value2 = CommandFloat(data, 0x4C);
        if (sceneHasBegun)
        {
            World_ApplyVelocityMotorToNamedConstraints(world->turningParts.world, CommandText(data, 8), value, value2);
        }
        else
        {
            auto* const item = static_cast<QueuedPartMotion*>(InlineArray_Push(&world->turningParts.queuedMotions));
            item->speed = value;
            item->constraintName = CommandText(data, 8);
            item->motorForce = value2;
            item->kind = 0;
        }
        break;
    }
    case kCommandSetSharedEnvMap:
    {
        WorldObjectHolder* const objects = world->objectHolder;
        for (int i = 0; i < 6; ++i)
            objects->sharedEnvMapFaceIds[i] = CommandWord(data, 8 + 4 * i);
        if (objects->sharedEnvMapFaceIds[0])
            Render_DrawSharedEnvMapFaces(objects->sharedEnvMapFaceIds);
        break;
    }
    case kCommandRequestLevel:
        Level_Request(reinterpret_cast<intptr_t>(world), CommandId(data, 8), static_cast<int32_t>(CommandWord(data, 0xC)),
                      1, 0, 0);
        break;
    case kCommandUnloadLevel:
        Level_Unload(reinterpret_cast<uintptr_t>(world), 0);
        break;
    case kCommandSetReverb:
        world->reverbLevelsId = CommandWord(data, 8);
        world->reverb.defaultReverb = CommandWord(data, 0xC);
        break;
    case kCommandCreateTexturePools:
    {
        bool rebuild = false;
        if (!g_isOnline && !Movie_SameAsset(&g_mpFrontendLevelId, world))
            rebuild = !LevelScript_IsOnlineReplay(WorldScript(world));
        if (rebuild)
        {
            // Port only: levels ask for 8 to 64 MB, which left textures blurry for lack of room.
            constexpr uint32_t kMoreRoom = 8;
            const uint32_t blocks = CommandWord(data, 0xC) * kMoreRoom;
            Render_ResetDeviceState();
            World_PrepareForLoad();
            StreamedTextures_ReleaseTops();
            TexturePools_Create(CommandWord(data, 8) << 20, blocks);
        }
        else
        {
            TexturePools_Create(0, 0);
        }
        break;
    }
    case kCommandHideAttachment:
    {
        Entity* avatar = nullptr;
        if (ModelInstanceAttachment* const attachment = AvatarAttachment(world, data, &avatar))
        {
            constexpr uint32_t kFlag = 0x08000000;
            attachment->flags = (attachment->flags & ~kFlag) | ((CommandWord(data, 0x108) & 1) << 27);
            avatar_RemovePhysicsPartsById(avatar, attachment);
        }
        break;
    }
    case kCommandSetAttachmentModelValue:
    {
        Entity* avatar = nullptr;
        if (ModelInstanceAttachment* const attachment = AvatarAttachment(world, data, &avatar))
        {
            ModelObjectValues_Set(&attachment->instance->objectValues, static_cast<uint8_t>(CommandWord(data, 0x108)),
                                 static_cast<uint8_t>(CommandWord(data, 0x10C)));
        }
        break;
    }
    case kCommandSetToneMapping:
        SetToneMapping(data);
        break;
    case kCommandStartAttachmentEffects:
    {
        Entity* avatar = nullptr;
        ModelInstanceAttachment* const attachment = AvatarAttachment(world, data, &avatar);
        if (attachment && attachment->instance && CommandWord(data, 0x88))
            ModelEffects_StartByName(world, attachment->instance, CommandText(data, 0x48), 0.0f);
        break;
    }
    case kCommandWorld166:
        if (auto* const avatar = static_cast<Entity*>(world->background))
            avatar->unkAD4_i32 = 1;
        break;
    default:
        return kScriptCommandNotMine;
    }
    return kScriptCommandDone;
}

// 0x8238B130. Makes the world's ten model instances from the ids and hands the ids to its level script's
// recording.
void WorldObjectHolder_CreateDigitModels(WorldObjectHolder* objects, const AssetId* ids)
{
    for (int i = 0; i < 10; ++i)
        objects->digitModels[i] = ModelInstance_Create(&ids[i], 0, nullptr, 0);
    GameWorld* world = objects->world;
    if (!world && g_currentWorldSlot)
        world = g_currentWorldSlot->world;
    LevelScript_NoteDigitModels(world ? &world->level->script : nullptr, ids);
}

// 0x822D8380. The else (94) or end (95) that closes the block the command opens, or null at the list's end.
ScriptCommandData* ScriptCommand_FindElseOrEnd(ScriptCommandData* command)
{
    int32_t depth = 1;
    int32_t type;
    do
    {
        command = reinterpret_cast<ScriptCommandData*>(reinterpret_cast<uint8_t*>(command) + command->size);
        type = command->type;
        if (type == kCommandIfFlag || type == kCommandIfFoundObjectCount || type == kCommandIfGameResult ||
            type == kCommandIfDialogAnswer || type == kCommandIfOnlyCutsceneVehicles || type == kCommandIfRandomChance)
        {
            ++depth;
        }
        else if (depth == 1)
        {
            if (type == kCommandElse || type == kCommandEnd)
                return command;
        }
        else if (type == kCommandEnd)
        {
            --depth;
        }
    } while (type);
    return nullptr;
}

// 0x822D8400. The 27 that closes the block the command opens, or null at the list's end.
ScriptCommandData* ScriptCommand_FindConditionBlockEnd(ScriptCommandData* command)
{
    int32_t depth = 1;
    int32_t type;
    do
    {
        command = reinterpret_cast<ScriptCommandData*>(reinterpret_cast<uint8_t*>(command) + command->size);
        type = command->type;
        if (OpensConditionBlock(type))
        {
            ++depth;
        }
        else if (type == kCommandConditionBlockEnd)
        {
            if (depth == 1)
                return command;
            --depth;
        }
    } while (type);
    return nullptr;
}

// 0x824FB8C0. 89, 140 and 144 queue a condition of type 17, 19 or 21 on the world's entry in use.
// The script then skips to the block's 27.
int32_t ScriptCommand_FrontendA(void* command, void* script, bool, bool)
{
    ScriptCommandData* const data = Command(command);
    ScriptCommandData* const next =
        reinterpret_cast<ScriptCommandData*>(reinterpret_cast<uint8_t*>(data) + data->size);
    ScriptCondition condition;
    switch (data->type)
    {
    case kCommandWhenPlayerEnteredRide:
        ScriptCondition_Init(&condition, kConditionPlayerEnteredRide, next);
        condition.firstArg.u = data->args[0];
        break;
    case kCommandWhenVehicleUpright:
        ScriptCondition_Init(&condition, kConditionVehicleUpright, next);
        condition.firstArg.u = data->args[0];
        break;
    case kCommandWhenCounterReached:
        ScriptCondition_Init(&condition, kConditionCounter, next);
        condition.firstArg.i = WorldChallenges_FindGameCounter(reinterpret_cast<const char*>(data->args));
        condition.secondArg.u = data->args[16];
        break;
    default:
        return kScriptCommandNotMine;
    }
    WorldScripts& block = World(script)->scripts;
    ScriptConditions_Add(&block.stacks[block.stackIndex].conditions, &condition);
    *static_cast<ScriptCommandData**>(command) = ScriptCommand_FindConditionBlockEnd(data);
    return kScriptCommandDone;
}

// 0x824FB9A0. 99 and 100 open a block that runs when the argument matches g_lastGameResult or the flags.
// Otherwise the command jumps to the block's else or end.
int32_t ScriptCommand_FrontendC(void* command, void* script, bool, bool)
{
    ScriptCommandData* const data = Command(command);
    const uint32_t arg = data->args[0];
    bool run = false;
    if (data->type == kCommandIfGameResult)
    {
        const int32_t value = g_lastGameResult;
        run = (arg == 0 && value == 1) || (arg == 1 && (value == 2 || value == 0)) || (arg == 2 && value == 3);
    }
    else if (data->type == kCommandIfDialogAnswer)
    {
        const uint32_t flags = g_levelFlagsOverride ? g_levelFlagsOverride : World(script)->level->dialogAnswer;
        run = (arg == 0 && (flags & 0x1000)) || (arg == 1 && (flags & 0x2000)) || (arg == 2 && (flags & 0x4000)) ||
              (arg == 3 && (flags & 0x8000));
    }
    else
    {
        return kScriptCommandNotMine;
    }
    if (!run)
        *static_cast<ScriptCommandData**>(command) = ScriptCommand_FindElseOrEnd(data);
    return kScriptCommandDone;
}

// 0x824FBA98. 110 sets the named flag and adds to the named game counter; 151 adds notes, with no world.
// Flag 758 also awards achievement 13.
int32_t ScriptCommand_FrontendD(void* command, void*, bool, bool)
{
    ScriptCommandData* const data = Command(command);
    Profile* const player = g_session.players[0];
    if (data->type == kCommandSetFlagAndAddToCounter)
    {
        const int32_t counter = WorldChallenges_FindGameCounter(reinterpret_cast<const char*>(data->args + 16));
        const int32_t index =
            WorldChallenges_FindSortedName(static_cast<int32_t>(g_gameStateDefinition.flagCount) - 1,
                                           g_gameStateDefinition.flagNames + 1, reinterpret_cast<const char*>(data->args));
        const int32_t amount = static_cast<int32_t>(data->args[32]);
        const uint32_t flag = index == -1 ? 0 : static_cast<uint32_t>(index) + 1;
        Player_SetFlag(player, 0, flag, true);
        if (flag == kFlagGruntyDefeated)
            Player_AwardAchievement(player, 13);
        if (amount && counter)
            Player_AddToGameCounter(player, counter, amount, 0);
        return kScriptCommandDone;
    }
    if (data->type != kCommandAddNotes)
        return kScriptCommandNotMine;
    Player_AddNotes(player, static_cast<int32_t>(data->args[0]), 0, 0);
    return kScriptCommandDone;
}

namespace
{
constexpr int32_t kCommandPlayDialog = 17;
constexpr int32_t kCommandStartLevelGame = 96;
constexpr int32_t kCommandFrontendB104 = 104;
constexpr int32_t kCommandShowFullViewport = 120;
constexpr int32_t kCommandShowShop = 147;
constexpr int32_t kNoDialog = -1;
constexpr int32_t kDialogStopped = -3; // a dialog's lineIndex once its lines are done
constexpr uint32_t kAllGroups = 0xFFFF;
constexpr int32_t kCommonShopScene = 75;
constexpr uint32_t kCommonShopViewportIndex = 6;
constexpr int32_t kWaiting = 0;

int32_t QueueDialog(WorldLevel* level, const AssetId* id)
{
    return Dialog_QueueAsset(level->dialogQueue, id, 0, g_session.players[0], "", 0, nullptr, 0, 0, 0, 0, 0, 0);
}
} // namespace

// 0x824FBB90. 17 runs the dialog to its answer, 96 starts the level's multiplayer game, and 120 and 147 show a full
// viewport scene until it's gone, lowering the world's groups meanwhile.
int32_t ScriptCommand_FrontendB(void* command, void* script, bool, bool)
{
    ScriptCommandData* const data = Command(command);
    GameWorld* const world = World(script);
    switch (data->type)
    {
    case kCommandPlayDialog:
    case kCommandStartLevelGame:
    case kCommandShowFullViewport:
    case kCommandShowShop:
        break;
    case kCommandFrontendB104:
        return kScriptCommandDone;
    default:
        return kScriptCommandNotMine;
    }
    WorldLevel* const level = world->level;
    switch (data->type)
    {
    case kCommandPlayDialog:
    {
        const AssetId select = AssetId_FromName("aid_dialog_banjoxdlc_carpark_challengemodeselect", 0);
        const AssetId* const id = CommandId(data, 8);
        if (Movie_SameAsset(id, &select) && g_levelFlagsOverride)
            return kScriptCommandDone;
        if (level->waitedDialogId == kNoDialog)
        {
            if (!*id)
                return kScriptCommandDone;
            level->waitedDialogId = QueueDialog(level, id);
            level->dialogAnswer = 0;
            return kWaiting;
        }
        RingQueueHolder* const queue = level->dialogQueue;
        if (const Dialog* const dialog = Dialog_FindById(queue, level->waitedDialogId))
        {
            if (dialog->lineIndex != kDialogStopped)
                return kWaiting;
            Dialog_StopCurrent(queue, level->waitedDialogId);
            level->dialogAnswer = dialog->chosenButton;
        }
        else if (*id)
        {
            const int32_t queued = QueueDialog(level, id);
            level->dialogAnswer = 0;
            const Dialog* const again = Dialog_FindById(level->dialogQueue, queued);
            if (again && again->holdsWorld)
            {
                level->waitedDialogId = queued;
                return kWaiting;
            }
        }
        level->waitedDialogId = kNoDialog;
        return kScriptCommandDone;
    }
    case kCommandStartLevelGame:
        if (level->frontendStartedGame)
        {
            if (level->gameId)
                return kWaiting;
            level->frontendStartedGame = 0;
            return kScriptCommandDone;
        }
        if (!CommandWord(data, 0x48))
            return kScriptCommandDone;
        LevelGame_Start(level, CommandId(data, 0x48), static_cast<int32_t>(CommandWord(data, 0x4C)));
        level->frontendStartedGame = 1;
        return kWaiting;
    case kCommandShowFullViewport:
    {
        if (!level->viewportSceneShown)
        {
            if (IngameView_GetFullViewportScene(g_app->layoutStack, g_session.players[0]))
                return kWaiting;
            IngameView_ShowFullViewportByIndex(g_session.players[0], CommandWord(data, 8), nullptr);
            level->viewportSceneShown = 1;
            EntityGroupPauses_HoldOrRelease(&world->holds, kAllGroups, 0);
            return kWaiting;
        }
        const uint32_t index = CommandWord(data, 8);
        if (IngameView_FindFullViewportScene(IngameView_GetFullViewportSceneIndex(index)))
            return kWaiting;
        level->viewportSceneShown = 0;
        EntityGroupPauses_HoldOrRelease(&world->holds, kAllGroups, 1);
        return kScriptCommandDone;
    }
    case kCommandShowShop:
        if (!level->isShopShown)
        {
            if (IngameView_GetFullViewportScene(g_app->layoutStack, g_session.players[0]))
                return kWaiting;
            IngameView_ShowFullViewport(g_app->layoutStack, CommandBytes(data, 8), kCommonShopScene,
                                        g_session.players[0]);
            level->isShopShown = 1;
            EntityGroupPauses_HoldOrRelease(&world->holds, kAllGroups, 0);
            return kWaiting;
        }
        if (IngameView_FindFullViewportScene(IngameView_GetFullViewportSceneIndex(kCommonShopViewportIndex)))
            return kWaiting;
        level->isShopShown = 0;
        EntityGroupPauses_HoldOrRelease(&world->holds, kAllGroups, 1);
        return kScriptCommandDone;
    default:
        return kScriptCommandNotMine;
    }
}

// 0x824FBEF0. Type 112 stores a non-zero argument in the level's unk1DC0.
int32_t ScriptCommand_FrontendE(void* command, void* script, bool, bool)
{
    ScriptCommandData* const data = Command(command);
    if (data->type != kCommandFrontendE)
        return kScriptCommandNotMine;
    if (data->args[0])
        World(script)->level->unk1DC0 = data->args[0];
    return kScriptCommandDone;
}

// 0x824FBF38. 129 opens the first player's info point display; 156 unlocks the named block set, returning 0
// while the world's cutscenePlayer holds a cutscene.
int32_t ScriptCommand_FrontendF(void* command, void* script, bool, bool)
{
    ScriptCommandData* const data = Command(command);
    GameWorld* const world = World(script);
    if (data->type == kCommandOpenInfoPoint)
    {
        LevelDisplay* const block = world->level->display;
        EntityGroupPauses_HoldOrRelease(&world->holds, 0xFFFF, 0);
        InfoPointDisplay_Open(block->infoPointViews, g_session.players[0], static_cast<int32_t>(data->args[0]));
        return kScriptCommandDone;
    }
    if (data->type != kCommandUnlockBlockSet)
        return kScriptCommandNotMine;
    if (world->cutscenePlayer->current)
        return 0;
    const int32_t index =
        WorldChallenges_FindSortedName(static_cast<int32_t>(g_gameStateDefinition.flagCount) - 1,
                                       g_gameStateDefinition.flagNames + 1, reinterpret_cast<const char*>(data->args));
    Unlockables_UnlockBlockSet(&world->level->display->unlockedBlocks, index == -1 ? 0 : static_cast<uint32_t>(index) + 1, 1);
    return kScriptCommandDone;
}

// 0x822BB6A8
void Script_RegisterCameraFunctions()
{
    for (ScriptCommand command : {ScriptCommand_Nop, ScriptCommand_ActorsByType, ScriptCommand_ActivateAndExplode, ScriptCommand_SetBackgroundModelValue,
                                  ScriptCommand_Conditions, ScriptCommand_Marker, ScriptCommand_Flow,
                                  ScriptCommand_ObjectsAndPlacements, ScriptCommand_Sound, ScriptCommand_CutscenesAndMovies, ScriptCommand_LocalPlayer,
                                  ScriptCommand_World, ScriptCommand_Progress})
        g_scriptCommandHandlers[g_scriptCommandHandlerCount++] = command;
}
