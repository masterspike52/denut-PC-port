#include "game/entity_sight.h"

#include <cmath>
#include <cstring>

#include "core/inline_array.h"
#include "game/app.h"
#include "game/camera.h"
#include "game/challenges.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/ingame_view.h"
#include "game/level_script.h"
#include "game/loading_screen.h"
#include "game/mp_player_text.h"
#include "game/multiplayer.h"
#include "game/profiles.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/world_query.h"
#include "game/worlds.h"
#include "libraries/havok.h"
#include "libraries/xui.h"

std::map<Entity*, PlayerSight> g_playerSights; // 0x82E28C18

namespace
{
constexpr float kSightRange = 90.0f; // flt_821080C0
constexpr uint32_t kSightMask = 4;
constexpr int32_t kBlockingKind = 8; // a hit object with this tag blocks the sight line

// An entry of the skip list PlayerSights_CanSee builds, 8 bytes on the Xbox.
struct SkippedEntity
{
    Entity* entity; // 0x00
    float unk04;
};

bool IsLocal(Entity* entity)
{
    return entity->netObject ? NetObj_IsLocal(entity->netObject) : entity->isLocal != 0;
}

// Adds the entity to the list unless it's already there.
void AddSkipped(InlineArray* skipped, Entity* entity)
{
    for (const SkippedEntity* it = InlineArray_Begin<SkippedEntity>(*skipped);
         it < InlineArray_End<SkippedEntity>(*skipped); ++it)
    {
        if (it->entity == entity)
            return;
    }
    auto* const entry = static_cast<SkippedEntity*>(InlineArray_Push(skipped));
    entry->unk04 = 0.0f;
    entry->entity = entity;
}

// Adds the entity's ride to the list unless it's the world's avatar or already there.
void SkipRide(InlineArray* skipped, Entity* entity)
{
    Entity* const ride = entity->ride;
    if (!ride || reinterpret_cast<GameWorld*>(ride->world)->background == ride)
        return;
    AddSkipped(skipped, ride);
}

// Casts the sight ray past the skipped entities; true when nothing of kBlockingKind is hit. Resets the entry after.
bool SightClear(WorldQuery* entry, InlineArray* skipped, const Vec4* from, Vec4* to)
{
    for (const SkippedEntity* it = InlineArray_Begin<SkippedEntity>(*skipped);
         it < InlineArray_End<SkippedEntity>(*skipped); ++it)
        *static_cast<Entity**>(InlineArray_Push(&entry->ignored)) = it->entity;

    bool blocked = false;
    if (WorldQuery_CastRay(entry, from, to, kSightMask, 0, 0))
    {
        for (int32_t i = 0; i < entry->resultCount; ++i)
        {
            if (static_cast<const Entity*>(HavokEntity_UserData(entry->results[i].body))->tag == kBlockingKind)
                blocked = true;
        }
    }
    InlineArray_Free(skipped);
    entry->ignored.count = 0;
    entry->ignored.end = entry->ignored.data;
    entry->world->objectGrid.slotsInUse[entry->slot] = 0;
    return !blocked;
}

constexpr uint32_t kNameTagSlots = 2;
constexpr int32_t kNameTagScene = 23; // MPPlayerText_c
} // namespace

// 0x824DA0F8
void PlayerSights_Add(Entity* entity)
{
    PlayerSight value{};
    for (uint32_t slot = 0; slot < kNameTagSlots; ++slot)
    {
        value.nameTagScenes[slot] = kNoScene;
        const ViewportLayoutEntry* const top = ViewportLayoutStack_GetTop(g_app->layoutStack);
        if (slot >= (top ? top->viewportCount : 0))
            continue;
        Profile* const player = Session_GetLocalPlayerInSlot(top->playerSlots[slot], false);
        if (!player)
            continue;
        const MPPlayerTextParams params{entity, Player_SlotFromController(player), nullptr};
        const uint32_t scene = App_OpenScene(g_app, kNameTagScene, &params,
                                             static_cast<uint32_t>(player->padIndex), reinterpret_cast<uintptr_t>(entity),
                                             0, 0, 0, 0);
        value.nameTagScenes[slot] = scene;
        if (scene != kNoScene)
            XuiElementSetShow(App_FindSceneInstance(g_app->sceneTable, scene)->object, 0);
    }
    g_playerSights[entity] = value;
}

// 0x824DA290
void PlayerSights_Remove(Entity* entity)
{
    const auto found = g_playerSights.find(entity);
    if (found == g_playerSights.end())
        return;
    for (const uint32_t id : found->second.nameTagScenes)
    {
        if (id == kNoScene)
            continue;
        auto* const text = static_cast<MPPlayerText*>(App_FindSceneInstance(g_app->sceneTable, id));
        text->params.entity = nullptr;
        text->params.replayEntity = nullptr;
        App_CloseScene(g_app, &id, 1);
    }
    g_playerSights.erase(found);
}

// 0x821BCC00. In a game, records for each local player entity in the map which of the others it can see.
void PlayerSights_Update()
{
    if (!g_session.hasFirstPlayer)
        return;
    for (const auto& viewerEntry : g_playerSights)
    {
        Entity* const viewer = viewerEntry.first;
        if (!IsLocal(viewer) || !Entity_IsLocalHumanPlayer(viewer))
            continue;
        for (auto& [target, value] : g_playerSights)
        {
            if (target == viewer)
                continue;
            const uint32_t slot = Player_SlotFromController(viewer->player);
            value.isSeen[slot] = PlayerSights_CanSee(viewer, target);
        }
    }
}

// 0x824DA400. Whether the viewer's player sees the target: in a split-screen game or one with two or more
// players, with no blocking scene up, the target within 90 of the player's camera and nothing of kind 8 between.
bool PlayerSights_CanSee(Entity* viewer, Entity* target)
{
    auto* const world = reinterpret_cast<GameWorld*>(viewer->world);
    if (!world || !target->isEnabled || !viewer->isEnabled)
        return false;
    const int32_t state = world->level->gameState;
    const bool split = g_isOnline && UIManager_Get()->isInLobby;
    if (!split && state < 2)
        return false;
    Profile* const player = viewer->player;
    if (IngameView_GetCountdownScene(g_app->layoutStack, player) ||
        IngameView_GetLoadVehicleScene(g_app->layoutStack, player))
        return false;
    UIManager_Get();
    if (Garage_FindIncludedLocalPlayer(nullptr, nullptr))
        return false;
    const UIScene* const msgBox = IngameView_GetMsgBoxScene(g_app->layoutStack, player);
    if (msgBox && msgBox->isInitialised)
        return false;
    if (!Transitions_IsIdle())
        return false;
    const Camera* const camera = g_viewportCameras[Player_SlotFromController(player)];
    if (!camera)
        return false;

    // The target's position raised by the viewer's height, and the camera's position.
    const ActorBody* const body = viewer->body;
    Vec4 to = target->position;
    Vec4 from = camera->position;
    to.y += body->entity->modelScale * body->entity->scaleY * body->height;
    const float dx = from.x - to.x;
    const float dy = from.y - to.y;
    const float dz = from.z - to.z;
    if (std::sqrt(dx * dx + dy * dy + dz * dz) > kSightRange)
        return false;

    WorldQuery* const entry = WorldQueries_ClaimQuery(world->queries);
    InlineArray skipped;
    InlineArray_Init(&skipped, sizeof(SkippedEntity), 0, 0);
    SkipRide(&skipped, viewer);
    SkipRide(&skipped, target);
    return SightClear(entry, &skipped, &from, &to);
}

// 0x82523E08. Whether player 1's camera sees the target from the replay: the target raised by its height within 90
// of it, with nothing of kind 8 between past the focus and the script's ride (unless either is the avatar).
bool LevelScript_CanCameraSeeEntity(LevelScript* script, Entity* focus, Entity* target)
{
    const Camera* const camera = g_viewportCameras[0];
    if (!camera || target == focus || !focus)
        return false;
    Vec4 to = target->position;
    Vec4 from = camera->position;
    to.y += target->modelScale * target->capsuleHeight * target->scaleZ;
    const float dx = to.x - from.x;
    const float dy = to.y - from.y;
    const float dz = to.z - from.z;
    if (std::sqrt(dx * dx + dy * dy + dz * dz) > kSightRange)
        return false;

    GameWorld* const world = script->world;
    WorldQuery* const entry = WorldQueries_ClaimQuery(world->queries);
    InlineArray skipped;
    InlineArray_Init(&skipped, sizeof(SkippedEntity), 0, 0);
    if (world->background != focus)
        AddSkipped(&skipped, focus);
    if (script->isRiding && script->ride && world->background != script->ride)
        AddSkipped(&skipped, script->ride);
    return SightClear(entry, &skipped, &from, &to);
}

// 0x824D0E80. Whether a local player in slot 0 or 1 is in the active world's garage, giving the player and the garage.
bool Garage_FindIncludedLocalPlayer(Profile** player, PitStopGarage** garage)
{
    GameWorld* world = nullptr;
    for (WorldSlot& slot : g_worldSlots)
    {
        if (!slot.sceneId)
        {
            world = slot.world;
            break;
        }
    }
    // The Xbox reads through a null world when every slot has sceneId set.
    if (!world || !world->level || !world->level->garage)
        return false;
    PitStopGarage* const found = world->level->garage;
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        Profile* const local = Session_GetLocalPlayerInSlot(slot, false);
        if (local && Garage_IncludesPlayer(found, local))
        {
            if (player)
                *player = local;
            if (garage)
                *garage = found;
            return true;
        }
    }
    return false;
}
