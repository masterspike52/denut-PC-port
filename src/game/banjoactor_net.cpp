#include "game/banjoactor.h"

#include "core/inline_array.h"
#include "game/actor_net_object.h"
#include "game/actor_strategy.h"
#include "game/avatar_step.h"
#include "game/challenges.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/multiplayer.h"
#include "game/net_actor_fields.h"
#include "game/net_message.h"
#include "game/net_object_links.h"
#include "game/profiles.h"
#include "game/replay_saving.h"
#include "game/session.h"
#include "game/state_common.h"
#include "game/ui.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/worlds.h"

using actor_state::IsLocal;
using actor_state::Send;

namespace
{
constexpr int32_t kStrategyOver = 1000;
constexpr uint32_t kFades = 0x20; // Entity::drawFlags

BanjoactorNetFields* BanjoFields(const MultiplayerObject* net)
{
    return static_cast<BanjoactorNetFields*>(net->fields);
}

bool IsSet(NetField& field)
{
    return static_cast<uint8_t>(field.vf14()) != 0;
}

bool InOnlineLobby()
{
    return g_isOnline && UIManager_Get()->isInLobby;
}

bool Drives(const Entity_C40* seat)
{
    return seat && seat->firstPoint && seat->isDriverSeat;
}

// Whether its position is left out of the fields: getting in, driving or getting out, or appearing.
bool KeepsPosition(int32_t state)
{
    constexpr int32_t kFirst = 34;
    constexpr int32_t kLast = 38;
    constexpr int32_t kAppear = 69;
    return (state >= kFirst && state <= kLast) || state == kAppear;
}

// Looks for its player's net object while it's without one.
void FindPlayer(MultiplayerObject* net, const Entity* entity)
{
    BanjoactorNetFields* const fields = BanjoFields(net);
    if (!IsSet(fields->isLiveChallengeParticipant))
        return;
    MultiplayerObject* player;
    if (NetObj_IsLocal(net))
    {
        if (!entity->player)
            return;
        player = NetPlayer_FindByProfile(entity->player);
    }
    else
    {
        NetObjKey key;
        Common_util_82356E58(&key, &fields->groupUserKey);
        if (!key.isValid)
            return;
        player = Class821638AC_FindNetObj(net->party->netObjects, &key);
    }
    if (player)
    {
        net->player = player;
        banjoactor_Slot5_helper_823D2A98(net);
    }
}

void TakePlayer(MultiplayerObject* net, Entity* entity)
{
    const MultiplayerObject* const player = net->player;
    if (entity->pad)
    {
        Entity* const ride = entity->ride;
        if (ride && Drives(entity->seat) && (!InOnlineLobby() || (!NetObj_IsLocal(net) && !ride->ownerPlayer)))
            ride->ownerPlayer = entity->player;
    }
    if (!InOnlineLobby())
        entity->netPlayerIndex = player->playerValue;
    const int32_t kind = 1 << (player->side + 1);
    if (entity->targetBox)
        entity->targetBox->allegiance = kind;
    entity->targetKind = kind;
}

void StepRemote(MultiplayerObject* net, Entity* entity, GameWorld* world)
{
    if (entity->strategy && world)
    {
        actorStrategy_SetState(entity->strategy, kStrategyOver);
        banjoactor_util_8227D720(entity, nullptr, world);
        banjoactor_util_8227D5F0(entity, nullptr);
    }
    BanjoactorNetFields* const fields = BanjoFields(net);
    net->actorFlags[2] = static_cast<uint8_t>(fields->isInGarage.vf14());
    NetObjKey key;
    Common_util_82356E58(&key, &fields->carryAvatarKey);
    EntityAC8* const body = entity->body;
    if (!key.isValid)
    {
        if (net->actorFlags[1])
        {
            banjoactor_util_8253D990(body, 0);
            net->actorFlags[1] = 0;
        }
        return;
    }
    if (net->actorFlags[1])
        return;
    const MultiplayerObject* const carried = Class821638AC_FindNetObj(g_slaveParty->netObjects, &key);
    if (carried && carried->linkedObject)
    {
        body->pickUpBody = nullptr;
        body->pickUpEntity = reinterpret_cast<Entity*>(carried->linkedObject);
        net->actorFlags[1] = 1;
    }
}

// Gives the ride its player's colour once, and lets its blocks count by the player's place in a category 3 challenge;
// the ride's net object when it's this machine's, else null.
MultiplayerObject* StepRide(MultiplayerObject* net, Entity* entity, GameWorld* world)
{
    constexpr int32_t kPlaceCategory = 3;
    constexpr uint8_t kColourDiffers = 0x80; // VehicleBlock::drawFlags
    Entity* const ride = entity->ride;
    Entity_C40* const seat = entity->seat;
    if (!ride)
        return nullptr;
    const bool drives = Drives(seat);
    if (!IsLocal(ride) && drives)
        seat->ejectsRider = 1;
    const bool challenge = Multiplayer_Get() != nullptr;
    MultiplayerObject* const rideNet = ride->netObject;
    if (!rideNet || !drives)
        return nullptr;

    if (!rideNet->vehicleFlags[1] && !net->actorFlags[0])
    {
        if (challenge)
        {
            for (const Entity_1498* entry = ride->blocks; entry < ride->blocksEnd; ++entry)
            {
                uint32_t colour;
                Common_util_824B2B48(&colour, net->player);
                VehicleBlock* const block = entry->block;
                block->colour = colour;
                block->drawFlags = static_cast<uint8_t>((block->assetColour != colour ? kColourDiffers : 0) |
                                                     (block->drawFlags & ~kColourDiffers));
                Color_UnpackArgb(colour, block->unpackedColour);
            }
        }
        net->actorFlags[0] = 1;
        rideNet->vehicleFlags[1] = 1;
    }
    if (!NetObj_IsLocal(rideNet))
        return nullptr;
    if (world)
    {
        const CurrentLiveChallenge* const game = Multiplayer_Get();
        if (game && game->category == kPlaceCategory)
        {
            const uint32_t value = Session_LookupPlayerValue(net->player->profile);
            ride->usesCountScale = 1;
            ride->countScalePower = world->level->players[value].place;
        }
    }
    return rideNet;
}

// Its player's replay entry records while it drives in a game of the level's, and is empty at any other time.
void StepReplayEntry(MultiplayerObject* net, const Entity* entity, const GameWorld* world,
                     MultiplayerObject* rideNet)
{
    constexpr int32_t kRunning = 18; // the game's state
    if (!net->player || !IsSet(BanjoFields(net)->isLiveChallengeParticipant))
        return;
    Profile* const profile = net->player->profile;
    if (!profile || profile->isAI || !world || InOnlineLobby())
        return;
    if (rideNet)
    {
        const WorldLevel* const level = world->level;
        const uint32_t value = Session_LookupPlayerValue(profile);
        const bool runs = level->gameId && level->gameState == kRunning && !level->players[value].hasFinished[0];
        const Entity* const ride = entity->ride;
        if (runs && ride && ride->health != 0.0f)
        {
            banjoactor_Slot5_helper_824DB7B0(Common_util_82261A88(), profile, net, rideNet);
            return;
        }
    }
    banjoactor_util_824DC028(&Common_util_82261A88()->entries[profile->padIndex]);
}

void StepLocal(MultiplayerObject* net, Entity* entity, GameWorld* world)
{
    if (!net->tellsLinks)
        banjoactor_util_8236A890(reinterpret_cast<Entity*>(net->linkedObject));
    bool inGarage = false;
    if (InOnlineLobby() && world)
    {
        Challenges* const garage = world->level->challenges;
        inGarage = garage && Challenges_Includes(garage, entity->player);
    }
    BanjoactorNetFields* const fields = BanjoFields(net);
    NetField_SetBool(&fields->isEnabled, !inGarage);
    NetField_SetBool(&fields->isInGarage, inGarage);
    if (!inGarage && !KeepsPosition(entity->body->state) && !g_slaveParty->isMatchOver)
    {
        const Vec4 position = entity->position;
        const Vec4 rotation = entity->rotation;
        NetField_WritePosition(&fields->position, &position.x);
        NetField_WriteRotation(&fields->rotation, &rotation);
    }

    MultiplayerObject* const rideNet = StepRide(net, entity, world);
    StepReplayEntry(net, entity, world, rideNet);

    NetObjKey key = kNoNetObjKey;
    if (const Entity* const carried = entity->carriedEntity)
    {
        if (!carried->netObject)
            return;
        key = carried->netObject->key;
    }
    Common_util_82356EC0(&fields->carryAvatarKey, &key);
}

// Starts it fading to 0.3 of its colour, keeping what it had.
void StartFading(Entity* entity, bool capsuleLayer)
{
    entity->ghostTimeLeft = 0.0f;
    entity->isGhost = 1;
    entity->savedOpacity = entity->colour.w;
    if (capsuleLayer)
    {
        constexpr uint32_t kGame = 12; // the challenge's id
        const CurrentLiveChallenge* const game = Multiplayer_Get();
        entity->usesLayerSix = game && game->id == kGame;
    }
    entity->colour.w = 0.3f;
    entity->colourWeight = 1.0f;
    entity->drawFlags |= kFades;
    banjoactor_Slot5_helper_825286B0(entity);
}
} // namespace

// 0x823D2A98
void banjoactor_Slot5_helper_823D2A98(MultiplayerObject* net)
{
    if (NetObj_IsLocal(net))
    {
        const NetObjKey key = net->player->key;
        Common_util_82356EC0(&BanjoFields(net)->groupUserKey, &key);
    }
    net->player->entityObject = net;
    Common_util_8227D818(reinterpret_cast<Entity*>(net->linkedObject), net->player->profile);
}

// 0x825286B0
void banjoactor_Slot5_helper_825286B0(Entity* entity)
{
    constexpr int32_t kEvent = 115;
    struct // 8 bytes
    {
        uint32_t handleId; // 0x00
        float unk04;
    } event;
    LevelScript* const script = entity->world ? &entity->world->level->script : Level_CurrentScript();
    if (!script || !script->keepsHandles || script->isReplay || !script->isRecording)
        return;
    if (const ScriptHandle* const handle = ScriptHandles_Find(&script->handles, entity, 0))
    {
        event.handleId = handle->id;
        event.unk04 = entity->colour.w;
        script->recorder->vf4(script, kEvent, &event);
    }
}

// 0x824DB7B0
void banjoactor_Slot5_helper_824DB7B0(ReplayPlayerStreams* list, Profile* profile, MultiplayerObject* player,
                                      MultiplayerObject* ride)
{
    NetObjLinkList* const playerLinks =
        player ? &static_cast<ObjNetObj*>(player)->links : nullptr;
    NetObjLinkList* const rideLinks = ride ? &static_cast<ObjNetObj*>(ride)->links : nullptr;
    PlayerRewind* const entry = &list->entries[profile->padIndex];
    if (entry->isActive && (entry->playerLink.list != playerLinks || entry->rideLink.list != rideLinks))
        banjoactor_util_824DC028(entry);
    if (entry->isActive)
        return;
    const uint32_t slot = Player_SlotFromController(profile);
    entry->isActive = 1;
    VehicleNetObj_util_824DB620(&entry->rideLink, rideLinks);
    VehicleNetObj_util_824DB620(&entry->playerLink, playerLinks);
    entry->playerSlot = slot;
}

// 0x823D2068
void banjoactor_Slot5_helper_823D2068(MultiplayerObject* net)
{
    auto* const entity = reinterpret_cast<Entity*>(net->linkedObject);
    if (!entity)
        return;
    if (net->player)
        TakePlayer(net, entity);
    else
        FindPlayer(net, entity);

    GameWorld* const world = entity->world;
    if (NetObj_IsLocal(net))
        StepLocal(net, entity, world);
    else
        StepRemote(net, entity, world);

    if (net->isFrozen && net->linkedObject)
    {
        VehicleMessageFreeze message{};
        WorldMessage_Init(&message, kVehicleMsgFreeze);
        message.duration = net->freeze.playerFreeze.duration;
        message.refreezeDelay = net->freeze.playerFreeze.refreezeDelay;
        Send(reinterpret_cast<Entity*>(net->linkedObject), &message);
        net->isFrozen = 0;
    }

    if (InOnlineLobby() || !entity->player || Common_util_8226D180())
        return;
    const uint32_t value = Session_LookupPlayerValue(entity->player);
    Entity* ride = entity->ride;
    if (ride && Common_util_82200AA0(ride) != entity)
        ride = nullptr;
    if (!world->level->players[value].hasFinished[0])
        return;
    if (!entity->isGhost)
        StartFading(entity, true);
    if (ride && !ride->isGhost)
    {
        Vehicle_util_825D8B80(ride);
        StartFading(ride, false);
    }
}
