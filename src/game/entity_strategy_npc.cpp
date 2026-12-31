#include <algorithm>
#include <cmath>
#include <iterator>

#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "game/actor_drone.h"
#include "game/anim_events.h"
#include "game/app.h"
#include "game/asset_handlers.h"
#include "game/avatar.h"
#include "game/avatar_effects.h"
#include "game/avatar_projectile.h"
#include "game/avatars_world_of_sport.h"
#include "game/billboards.h"
#include "game/challenge_info.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/entity_strategy_townsfolk.h"
#include "game/game_callback3.h"
#include "game/hud_indicators.h"
#include "game/level_elements.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/render_frame.h"
#include "game/ui.h"
#include "game/vehicle_spawn.h"
#include "game/world_challenges.h"
#include "game/world_effects.h"
#include "game/world_query.h"

using namespace entity_strategy;
using actor_state::Flag;

namespace
{
constexpr float kTalkTime = 5.0f;
constexpr float kPi = 3.1415927f;
constexpr float kTwoPi = 6.2831855f;
constexpr int32_t kCanNotTalkFlags[] = {kActorBodyFlagIsBeingHit, kActorBodyFlagIsFrozen,
                                        kActorBodyFlagIsGettingUp, kActorBodyFlagIsInKnockDown};

struct NPCStrategy : BanjoActorStrategy // 284 bytes on the Xbox
{
    float lookDelay;                 // 0xA0, the time until it looks around again
    float talkDelay;                 // 0xA4, above 0, no one can talk to it
    float unkA8;                     // 0xA8
    int32_t hasIdleAction;           // 0xAC, set when its mind has an "npc_idle"
    int32_t canBeTalkedTo;           // 0xB0, set by message 90 for one step: a player may talk to it
    StrategySetupReturn setupReturn; // 0xB4
    AssetId droneDialog;             // 0xC0, the dialog its sprite stays up in during a drone action
    TextureAsset* talkSprite;        // 0xC4, the sprite over it with nothing to offer while a player may talk to it
    TextureAsset* idleSprite;        // 0xC8, and otherwise
    TextureAsset* challengeSprite;   // 0xCC, the one while it has a challenge
    TextureAsset* doneSprite;        // 0xD0, and once that's done
    float spriteHeight;              // 0xD4, how far above it the sprite is, by its scale
    float boxHeight;                 // 0xD8, how far above that the challenge's box is
    float spriteHalfSize;            // 0xDC, the sprite's half size
    uint32_t boxScene;               // 0xE0, the challenge box's scene id
    int32_t undoneIndicator;         // 0xE4, its HUD indicator with nothing done, or nothing to do
    int32_t doneIndicator;           // 0xE8, the one once all is done
    int32_t flagIndicator;           // 0xEC, the one once recordFlag is set
    int32_t showsSpecialIndicator;   // 0xF0, set while it has HUD indicator 37
    int32_t leavesAsBingoCard;       // 0xF4, set, it leaves as a bingo card once it's done
    uint8_t unkF8[4];
    int32_t warpsToDestination;   // 0xFC, set until it has teleported to its destination
    uint32_t challengeFlag;       // 0x100, the progress flag of its challenge
    uint32_t secondChallengeFlag; // 0x104, and another
    uint32_t recordFlag;          // 0x108, the flag the challenge's record names at 0xD8
    int32_t boxHasNoRatings;      // 0x10C, set when the challenge's box shows no best score or jiggies
    int32_t wasDone;              // 0x110, whether either flag was set last step
    AssetId challenge;            // 0x114, the challenge
    AssetId dlcRecords;           // 0x118, its DLC records
};
struct NPCParams : BanjoActorStrategyParams
{
    AssetId challengeSprite;        // 0x278
    AssetId doneSprite;             // 0x27C
    AssetId droneDialog;            // 0x280
    AssetId talkSprite;             // 0x284
    AssetId idleSprite;             // 0x288
    float spriteHeight;             // 0x28C
    float boxHeight;                // 0x290
    float spriteHalfSize;           // 0x294
    char undoneIndicatorName[0x40]; // 0x298
    char doneIndicatorName[0x40];   // 0x2D8
    char flagIndicatorName[0x40];   // 0x318
    int32_t leavesAsBingoCard;      // 0x358
    float setupReturnRadius;        // 0x35C
    int32_t destinationId;          // 0x360, warpsToDestination, and its mind's destinationId
};
static_assert(sizeof(NPCParams) == 0x364);

NPCStrategy* Self(Object* object)
{
    return static_cast<NPCStrategy*>(object);
}

bool CanTalk(const ActorBody* body)
{
    return !actorBody_HasAnyFlag(body, kCanNotTalkFlags, static_cast<int32_t>(std::size(kCanNotTalkFlags)));
}

bool HasChallengeFlags(const NPCStrategy* self)
{
    return self->challengeFlag || self->secondChallengeFlag;
}
bool EitherDone(const NPCStrategy* self)
{
    return PlayerHasFlag(self->challengeFlag) || PlayerHasFlag(self->secondChallengeFlag);
}
bool AllDone(const NPCStrategy* self)
{
    return g_session.hasFirstPlayer && (!self->challengeFlag || PlayerHasFlag(self->challengeFlag)) &&
           (!self->secondChallengeFlag || PlayerHasFlag(self->secondChallengeFlag));
}

void CloseBox(NPCStrategy* self, int32_t destroy)
{
    if (self->boxScene == kNoScene)
        return;
    App_CloseScene(g_app, &self->boxScene, destroy);
    self->boxScene = kNoScene;
}

// Whether it stays put for vehicles: the running challenge is its own and has no flag.
bool IgnoresVehicles(const NPCStrategy* self, const GameWorld* world)
{
    const AssetId* const running = &world->level->gameId;
    return !self->challengeFlag && self->challenge && *running && Movie_SameAsset(&self->challenge, running);
}

// The world's record for its object type, or null.
ChallengeStartPlace* FindRecord(GameWorld* world, int32_t type)
{
    ChallengeStartPlace* const records = world->typeSettings.npcChallenges;
    ChallengeStartPlace* const end = records + std::max(world->typeSettings.npcChallengeCount, 0);
    ChallengeStartPlace* const found =
        std::find_if(records, end, [type](const ChallengeStartPlace& record) { return record.npcType == type; });
    return found == end ? nullptr : found;
}

// A challenge asset's first type 1 record, or null.
const ChallengeGameRecord* ChallengeRecord(const ChallengeGameRecord* records)
{
    while (records->type && records->type != 1)
        records = reinterpret_cast<const ChallengeGameRecord*>(reinterpret_cast<const uint8_t*>(records) +
                                                                    records->size);
    return records->type ? records : nullptr;
}
} // namespace

// 0x8226E628. Queues a camera-facing sprite unless there's no room for one.
static void Billboards_Add(const TextureAsset* texture, const Vec4* position,
                                                    const float* size, float angle, float growDistance, uint32_t color,
                                                    int16_t frame, int16_t viewport, int32_t raisesWhenGrown)
{
    if (g_billboardCount >= static_cast<int32_t>(std::size(g_billboards)))
        return;
    Billboard& sprite = g_billboards[g_billboardCount++];
    sprite.position = *position;
    sprite.texture = reinterpret_cast<const TextureRecord*>(texture);
    sprite.halfSize[0] = size[0];
    sprite.halfSize[1] = size[1];
    sprite.angle = angle;
    sprite.colour = color;
    sprite.frame = frame;
    sprite.viewport = viewport;
    sprite.isAdditive = 0;
    sprite.growDistance = growDistance;
    sprite.raisesByHeight = raisesWhenGrown;
}

// 0x82553368. Opens the challenge's box over the entity; its scene id, or kNoScene without a challenge.
static uint32_t entityStrategyNPC_OpenChallengeBox(const AssetId* game, const AssetId* dlc,
                                                        GameWorld* world, Entity* entity, float height,
                                                        int32_t skipRatings)
{
    constexpr int32_t kSceneChallengeInfo = 55; // and 56 for ChallengeInfoDLC
    if (!game || !*game)
        return kNoScene;
    const bool hasDlc = dlc && *dlc;
    const ChallengeInfoParams params{game, hasDlc ? dlc : nullptr, entity, height, skipRatings};
    const uint32_t layer = (skipRatings ? 1 : 0) + 1;
    return App_OpenScene(g_app, kSceneChallengeInfo + (hasDlc ? 1 : 0), &params, 0,
                         reinterpret_cast<uintptr_t>(world), layer, layer, 0, 0);
}

// 0x8248C858. Shows the sprite over it, or the challenge's box while a player may talk to it.
static void entityStrategyNPC_ShowSpriteOrChallengeBox(NPCStrategy* self, Entity* entity, GameWorld* world,
                                           int32_t spriteOnly)
{
    constexpr float kGrowDistance = 200.0f; // flt_82D9BC78
    constexpr float kNoRatingsDrop = 1.5f;
    constexpr uint32_t kWhite = 0xFFFFFFFF;
    const float lift = self->spriteHeight * entity->scaleZ;
    const float size[2] = {self->spriteHalfSize, self->spriteHalfSize};
    Vec4 position = entity->position;
    position.y += Height(entity->body->entity) + lift;
    const auto showSprite = [&](const TextureAsset* texture) {
        const uint8_t frame = static_cast<uint8_t>(TextureAsset_GetFrameAt(texture, world->clock.time));
        Billboards_Add(texture, &position, size, 0.0f, kGrowDistance, kWhite, frame, -1, 0);
    };
    if (!HasChallengeFlags(self) || !self->challenge)
    {
        if (self->talkSprite && self->idleSprite)
            showSprite(self->canBeTalkedTo ? self->talkSprite : self->idleSprite);
        return;
    }
    if (!spriteOnly && self->canBeTalkedTo)
    {
        if (self->boxScene != kNoScene)
            return;
        const float height = self->boxHeight + lift - (self->boxHasNoRatings ? kNoRatingsDrop : 0.0f);
        const AssetId* dlc = &self->dlcRecords;
        if (void* const records = Asset_Get(&self->challenge, 1))
        {
            const int32_t flag = WorldChallenges_FindJiggyFlag(static_cast<const ChallengeGameRecord*>(records));
            Asset_Release(records);
            if (flag && !scene_control::HasFlag(g_session.players[0], static_cast<uint32_t>(flag)))
                dlc = nullptr;
        }
        self->boxScene = entityStrategyNPC_OpenChallengeBox(&self->challenge, dlc, world, entity, height, self->boxHasNoRatings);
        return;
    }
    if (spriteOnly || !world->level->gameId)
        showSprite(AllDone(self) ? self->doneSprite : self->challengeSprite);
    CloseBox(self, 0);
}

// 0x8248CB68. Queues the goals the world's record has for it now, else its "npc_idle".
static void entityStrategyNPC_PlayIdleGoals(NPCStrategy* self, Entity* entity)
{
    ActorMind* const mind = entity->mind;
    if (const ChallengeStartPlace* const record = FindRecord(entity->world, entity->tag))
    {
        const AssetId* const running = &entity->world->level->gameId;
        const AssetId* goals = nullptr;
        if (*running && Movie_SameAsset(running, &self->challenge))
            goals = &record->runningGoalsId;
        else if (PlayerHasFlag(self->challengeFlag))
            goals = &record->doneGoalsId;
        else if (Entity_IsAwaitedByScript(entity))
            goals = &record->goalsId;
        if (goals && *goals && actorMind_AppendGoalsFromAsset(mind, goals))
            return;
    }
    if (self->hasIdleAction)
        PlayAction(mind, "npc_idle");
}

// 0x8248CCE0. Shows the HUD indicator for how far its challenge is.
static void entityStrategyNPC_ShowProgressIndicator(NPCStrategy* self)
{
    if (!HasChallengeFlags(self))
        return;
    int32_t indicator = self->undoneIndicator;
    if (AllDone(self))
        indicator = self->doneIndicator;
    else if (self->flagIndicator && PlayerHasFlag(self->recordFlag))
        indicator = self->flagIndicator;
    banjoactorStrategy_SetIndicator(self, indicator);
}

// 0x8248CE20. The floor 3 in front of the entity and the angles facing it.
static int32_t entityStrategyNPC_FindPlaceInFront(Entity* entity, GameWorld* world, Vec4* position,
                                                      float* angles)
{
    constexpr float kInFront = 3.0f;
    constexpr float kReach = 4.0f;
    constexpr float kLift = 0.5f;
    constexpr uint32_t kSolid = 4;
    float own[3];
    Entity_GetWorldAngles(entity, own);
    const Vec4 point = Vector3_MoveAlongYaw(entity->position, own[1], kInFront);
    const Vec4 from{point.x, point.y + kReach, point.z, point.w};
    Vec4 to{point.x, point.y - kReach, point.z, point.w};
    projectile::Query query(world);
    query.Ignore(entity);
    if (WorldQuery_CastRay(query.entry, &from, &to, kSolid, 0, 0) == 1)
        *position = to;
    else
        *position = Vec4{point.x, point.y + kLift, point.z, point.w};
    angles[0] = 0.0f;
    angles[1] = own[1] + kPi;
    angles[2] = 0.0f;
    return 1;
}

// 0x8248B6C0
static void entityStrategyNPC_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(NPCStrategy);
    sizes->paramsSize = sizeof(NPCParams);
}

// 0x8248B6D8
static int32_t entityStrategyNPC_Init(Object* object, const ObjCreateParams* params)
{
    constexpr uint32_t kGridTypeNPC = 0x20;
    NPCStrategy* const self = Self(object);
    const auto* const own = static_cast<const NPCParams*>(params);
    Entity* const entity = self->entity;
    entity->skipsTargetShape = 1;
    entity->targetShape = nullptr;
    entity->avoidedShape = nullptr;
    entity->typeShape = nullptr;
    self->lookDelay = actor_state::Random() + 1.0f;
    self->boxScene = kNoScene;
    self->droneDialog = own->droneDialog;
    self->talkSprite = static_cast<TextureAsset*>(Asset_Get(&own->talkSprite, 0));
    self->idleSprite = static_cast<TextureAsset*>(Asset_Get(&own->idleSprite, 0));
    self->challengeSprite = static_cast<TextureAsset*>(Asset_Get(&own->challengeSprite, 0));
    self->doneSprite = static_cast<TextureAsset*>(Asset_Get(&own->doneSprite, 0));
    self->spriteHeight = own->spriteHeight;
    self->boxHeight = own->boxHeight;
    self->spriteHalfSize = own->spriteHalfSize;
    self->undoneIndicator = HudIndicators_FindTypeByName(own->undoneIndicatorName);
    self->doneIndicator = HudIndicators_FindTypeByName(own->doneIndicatorName);
    self->flagIndicator = HudIndicators_FindTypeByName(own->flagIndicatorName);
    self->leavesAsBingoCard = own->leavesAsBingoCard;
    self->setupReturn = StrategySetupReturn{0.0f, own->setupReturnRadius, 0};
    self->warpsToDestination = own->destinationId;
    entity->mind->destinationId = own->destinationId;
    self->hasIdleAction = actorMind_FindActionGoals(entity->mind, "npc_idle") != nullptr;
    entity->gridEntry.typeBits |= kGridTypeNPC;
    return 1;
}

// 0x8248B848
static void entityStrategyNPC_Destroy(Object* object)
{
    NPCStrategy* const self = Self(object);
    banjoactorStrategy_RemoveIndicator(self);
    for (TextureAsset** const texture : {&self->talkSprite, &self->idleSprite, &self->challengeSprite, &self->doneSprite})
    {
        if (*texture)
            Asset_Release(*texture);
        *texture = nullptr;
    }
}

// 0x8248B8D0
static void entityStrategyNPC_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                    GameWorld* world)
{
    constexpr int32_t kSpecialType = 147; // the object type of the one HUD indicator 37 goes to
    constexpr int32_t kSpecialIndicator = 37;
    constexpr uint32_t kSpecialShowFlag = 1700;
    constexpr uint32_t kSpecialHideFlag = 1701;
    constexpr int32_t kShowdownTown = 1;
    constexpr float kNearDefault = -1.0f;
    NPCStrategy* const self = Self(object);
    bool offers = false;
    banjoactorStrategy_Step(object, mind, body, entity, world);
    const auto evade = [&] {
        entity->targetVehicle = self->threateningVehicle;
        actorStrategy_SetState(self, kActorStrategyEvadeVehicle);
    };
    switch (self->currentStrategy)
    {
    case kActorStrategyNull:
        if (Entity_IsAwaitedByScript(entity) && CanTalk(body) && self->challengeSprite && entity->isVisible)
            entityStrategyNPC_ShowSpriteOrChallengeBox(self, entity, world, 0);
        break;
    case kActorStrategyDroneAction:
        if (HasChallengeFlags(self) && self->droneDialog && Dialog_IsLinePlaying(world->level->dialogQueue))
        {
            const auto* const dialog =
                *reinterpret_cast<Dialog* const*>(RingQueue_Front(world->level->dialogQueue->queue));
            if (Movie_SameAsset(&dialog->assetId, &self->droneDialog))
                entityStrategyNPC_ShowSpriteOrChallengeBox(self, entity, world, 1);
        }
        break;
    case kActorStrategyEvadeVehicle:
        if (!self->threateningVehicle)
        {
            actorStrategy_SetState(self, kActorStrategyFar);
        }
        else if (!HasGoals(mind))
        {
            entity->targetVehicle = self->threateningVehicle;
            PlayAction(mind, "evadevehicle");
        }
        break;
    case kActorStrategyExplode:
        if (HasGoals(mind))
            break;
        if (AssetId card; NamedAssets_Find("bingocard_params", &card))
        {
            constexpr float kCardLift = 2.0f;
            constexpr float kCardScale = 2.0f;
            constexpr int32_t kTextureSize = 128;
            Vec4 position = entity->position;
            position.y += kCardLift;
            float angles[3];
            Entity_GetWorldAngles(entity, angles);
            auto* const made = reinterpret_cast<Entity*>(
                World_CreateObjectAt(world, &card, &position, angles, kCardScale, 0, 0, 0));
            new EntityGenerateEffect(world, made, nullptr, 0.5f, 0.5f, 0.0f, kTextureSize, 2.1f, 0);
            const uint32_t tint = kAvatarTints[entity->tintIndex];
            RenderGraphInstance_SetTint(reinterpret_cast<ModelInstance*>(made->model)->renderGraph, 0,
                                        static_cast<float>(tint >> 24) / 255.0f,
                                        static_cast<float>((tint >> 16) & 0xFF) / 255.0f,
                                        static_cast<float>((tint >> 8) & 0xFF) / 255.0f);
        }
        Entity_RemoveWithChildren(entity, 0);
        break;
    case kActorStrategyFar:
        if (self->leavesAsBingoCard && PlayerHasFlag(self->challengeFlag))
        {
            actorStrategy_SetState(self, kActorStrategyExplode);
            break;
        }
        actorStrategy_UpdatePlayerNear(self, kNearDefault);
        if (entity->isPlayerNear && CountDown(&self->lookDelay, entity->frameTime))
        {
            self->lookDelay = actor_state::Random() + 1.0f;
            if (TargetBox* const target = actorStrategy_FindTarget(self))
                actorMind_SetTarget(mind, target, 0);
            else
                DropTarget(mind);
        }
        CountDown(&self->talkDelay, entity->frameTime);
        CountDown(&self->unkA8, entity->frameTime);
        if (Entity_IsAwaitedByScript(entity) && CanTalk(body) && self->talkDelay == 0.0f)
        {
            if (self->challengeSprite && entity->isVisible)
                entityStrategyNPC_ShowSpriteOrChallengeBox(self, entity, world, 0);
            offers = true;
        }
        if (actorStrategy_ReturnToSetupWhenAway(self, &self->setupReturn))
            break;
        if (self->threateningVehicle && !IgnoresVehicles(self, world))
            evade();
        else if (entity->isPlayerNear && !HasGoals(mind))
            entityStrategyNPC_PlayIdleGoals(self, entity);
        break;
    case kActorStrategyKnockedDown:
        if (Flag(body, kActorBodyFlagIsStanding) && !banjoactorStrategy_QueueHitDialog(self))
            actorStrategy_SetState(self, kActorStrategyFar);
        break;
    case kActorStrategyReturnToSetupPosition:
        if (self->threateningVehicle && !IgnoresVehicles(self, world))
            evade();
        else
            actorStrategy_StepReturnToSetupPosition(self, &self->setupReturn);
        break;
    default:
        break;
    }
    self->threateningVehicle = nullptr;
    self->canBeTalkedTo = 0;
    if (!offers)
    {
        banjoactorStrategy_RemoveIndicator(self);
        CloseBox(self, 0);
    }
    else if (!self->hasIndicator)
    {
        entityStrategyNPC_ShowProgressIndicator(self);
    }
    if (entity->tag == kSpecialType && world->levelNumber == kShowdownTown)
    {
        const bool shows = Entity_IsGroupReleased(entity) && PlayerHasFlag(kSpecialShowFlag) &&
                           !PlayerHasFlag(kSpecialHideFlag);
        if (shows && !self->showsSpecialIndicator)
        {
            HudIndicators_AddForLocalPlayers(entity, nullptr, kSpecialIndicator, nullptr);
            self->showsSpecialIndicator = 1;
        }
        else if (!shows && self->showsSpecialIndicator)
        {
            HudIndicators_RemoveForLocalPlayers(entity, nullptr, nullptr);
            self->showsSpecialIndicator = 0;
        }
    }
    if (self->hasIndicator)
    {
        const int32_t done = EitherDone(self);
        if (self->wasDone != done)
        {
            banjoactorStrategy_RemoveIndicator(self);
            entityStrategyNPC_ShowProgressIndicator(self);
            self->wasDone = done;
        }
    }
}

// Message 121: gets the challenge the world's record gives it, or leaves when that is done.
static void SceneBegun(NPCStrategy* self, Entity* entity)
{
    GameWorld* const world = entity->world;
    Entity_EnsureHiddenTargetBox(self->entity);
    ChallengeStartPlace* const record = FindRecord(world, entity->tag);
    if (!record)
        return;
    if (record->challengeId)
    {
        Vec4 position;
        float angles[3];
        if (!record->hasPosition && entityStrategyNPC_FindPlaceInFront(entity, world, &position, angles))
        {
            record->position = position;
            std::copy(std::begin(angles), std::end(angles), record->angles);
            record->hasPosition = 1;
        }
        self->challenge = record->challengeId;
        self->dlcRecords = record->secondChallengeId;
        if (void* const asset = self->challenge ? Asset_Get(&self->challenge, 1) : nullptr)
        {
            const auto* const records = static_cast<const ChallengeGameRecord*>(asset);
            self->recordFlag = static_cast<uint32_t>(WorldChallenges_FindSkipIntroFlag(records));
            const ChallengeGameRecord* const challenge = ChallengeRecord(records);
            self->boxHasNoRatings = challenge && (challenge->awardsBingoCard || challenge->hidesBestScore);
            Asset_Release(asset);
        }
    }
    self->challengeFlag = static_cast<uint32_t>(record->challengeFlag);
    self->secondChallengeFlag = static_cast<uint32_t>(record->secondChallengeFlag);
    if (!HasChallengeFlags(self))
        return;
    self->wasDone = EitherDone(self);
    if (self->leavesAsBingoCard && self->wasDone && world->setup.hasLoaded)
        Entity_RemoveWithChildren(entity, 0);
}

// 0x8248C100
static void entityStrategyNPC_HandleMessage(Object* object, void* message)
{
    constexpr int32_t kGoalFlagInTheWay = 5;
    constexpr uint32_t kMaxInTheWay = 3;
    constexpr float kFacing = 0.17453292f; // 10 degrees
    NPCStrategy* const self = Self(object);
    Entity* const entity = self->entity;
    banjoactorStrategy_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgAvatarHitByActor:
        Entity_WasHitByPlayerInShowdownTown(entity, static_cast<const WorldMessageHitByActor*>(message)->attacker, nullptr);
        break;
    case kObjMsgAvatarMoveToPosition:
        if (self->warpsToDestination && Flag(entity->body, kActorBodyFlagIsTeleportingToDestination))
        {
            self->warpsToDestination = 0;
            self->setupReturn.radius = 0.0f;
        }
        break;
    case kObjMsgActorGoalFlagSet:
        if (static_cast<const WorldMessageGoalFlagSet*>(message)->goalFlag == kGoalFlagInTheWay)
        {
            if (self->setupReturn.blockedCount < kMaxInTheWay)
                ++self->setupReturn.blockedCount;
            self->setupReturn.timeLeft = kTalkTime;
        }
        break;
    case kMsgActorNPCAccept:
    {
        auto* const accept = static_cast<WorldMessageNPCAccept*>(message);
        self->canBeTalkedTo = 1;
        accept->acceptedBy = entity;
        accept->hasChallengeBox = self->boxScene != kNoScene;
        break;
    }
    case kMsgActorNPCPreTalkTo:
    {
        const Vec4* const point = &static_cast<const WorldMessageNPCPreTalkTo*>(message)->facePoint;
        if (std::fabs(avatar_YawDeltaToPoint(entity, point)) > kFacing)
        {
            ActorBody* const body = entity->body;
            ActorMind* const mind = entity->mind;
            if (const int32_t state = static_cast<const ActorBodyClass*>(body->objectClass)->getStandState(body))
                actorBody_ChangeState(body, state);
            actorMind_ClearGoals(mind, nullptr);
            SetDestination(mind, *point);
            ActorGoal* const goal = actorMind_AppendGoal(mind, kActorGoalTurnToFaceDestination);
            ActorGoal_Param<float>(goal, 0x18) = kTalkTime;
        }
        self->setupReturn.timeLeft = kTalkTime;
        self->unkA8 = kTalkTime;
        self->talkDelay = kTalkTime;
        break;
    }
    case kMsgActorPlayerTalkToQuery:
        if (self->currentStrategy == kActorStrategyFar && Entity_IsAwaitedByScript(entity) && CanTalk(entity->body))
        {
            auto* const query = static_cast<WorldMessagePlayerTalkToQuery*>(message);
            float yaw = entity->placedAngles[1];
            if (self->setupReturn.blockedCount)
                Vector3_ToYaw(&yaw, Sub(query->asker->position, entity->position));
            const float turns = yaw / kTwoPi;
            Entity_AnswerTalkQuery(entity, query, 1, self->warpsToDestination != 0, (turns - std::floor(turns)) * kTwoPi);
        }
        break;
    case kObjMsgSceneActorHit:
    {
        const auto* const hit = static_cast<const WorldMessageActorHit*>(message);
        if (hit->actor != entity)
            break;
        if (hit->attacker)
            Entity_WasHitByPlayerInShowdownTown(entity, hit->attacker, entity->body->attacker);
        if (actorStrategy_CanChangeStrategy(self))
            actorStrategy_SetState(self, kActorStrategyKnockedDown);
        break;
    }
    case kObjMsgSceneAvatarRemoved:
        if (static_cast<const WorldMessageObject*>(message)->object != entity)
            break;
        if (self->showsSpecialIndicator)
        {
            HudIndicators_RemoveForLocalPlayers(entity, nullptr, nullptr);
            self->showsSpecialIndicator = 0;
        }
        CloseBox(self, 1);
        break;
    case kObjMsgSceneBegin:
        SceneBegun(self, entity);
        break;
    case kObjMsgSceneEnd:
        CloseBox(self, 1);
        break;
    default:
        break;
    }
}

// 0x8248C730
static void entityStrategyNPC_OnEnter(Object* object, int32_t state, int32_t old)
{
    constexpr uint32_t kAllCounters = 63;
    constexpr float kFarTime = 0.5f;
    NPCStrategy* const self = Self(object);
    switch (state)
    {
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    case kActorStrategyExplode:
        ++self->busyCount;
        ++self->ignoresActionEnd;
        actorBody_AddInvulnerability(self->entity->body, kAllCounters);
        PlayAction(Mind(self), "transform");
        break;
    case kActorStrategyFar:
        self->talkDelay = kFarTime;
        self->unkA8 = 0.0f;
        break;
    case kActorStrategyReturnToSetupPosition:
        if (self->setupReturn.blockedCount)
            --self->setupReturn.blockedCount;
        break;
    default:
        actorStrategy_OnEnter(object, state, old);
        break;
    }
}

// 0x8248C818
static void entityStrategyNPC_OnLeave(Object* object, int32_t old, int32_t)
{
    NPCStrategy* const self = Self(object);
    if (old == kActorStrategyExplode)
        --self->ignoresActionEnd;
    else if (old == kActorStrategyDying || old == kActorStrategyExitExclusionRegion || old == kActorStrategyStall)
        --self->busyCount;
}

// 0x82231850
const ObjectClass* EntityStrategyNPC_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyNPC_GetSize, entityStrategyNPC_Init, entityStrategyNPC_Destroy, entityStrategyNPC_HandleMessage,
         nullptr},
        entityStrategyNPC_Step,
        ObjectClass_DoNothing,
        entityStrategyNPC_OnEnter,
        entityStrategyNPC_OnLeave,
    };
    return &objectClass;
}
