#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "game/achievements.h"
#include "game/entity_math.h"
#include "game/entity_strategy_townsfolk.h"
#include "game/game_callback3.h"
#include "game/mp_level_game.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/scene_control_common.h"
#include "game/vehicle_messages.h"
#include "game/world_info.h"

using namespace entity_strategy;
using actor_state::Flag;

// entityStrategyGrunty: Gruntilda in Showdown Town, who comments on what the player has done.
namespace
{
constexpr int32_t kProgressSet = 4; // what she has yet to comment on
constexpr int32_t kProgressSetSaid = 5;
constexpr uint32_t kProgressHit = 9;
constexpr uint32_t kGridTypeNPC = 0x20;
constexpr uint32_t kAchievementGruntyOnFire = 31;

struct GruntyComment // a record of her asset, 12 bytes
{
    uint32_t progressFlag; // 0x00, the flag of kProgressSet it's for
    AssetId dialog;        // 0x04, its dialog
    int32_t marksAsSaid;   // 0x08, set to put the flag in kProgressSetSaid too
};
static_assert(sizeof(GruntyComment) == 0xC);

struct GruntyStrategy : BanjoActorStrategy // 184 bytes on the Xbox
{
    GruntyComment* comments; // 0xA0, the asset's records
    int32_t commentCount;    // 0xA4, how many
    float maxCommentDelay;   // 0xA8, the most time between two comments
    float minCommentDelay;   // 0xAC, and the least
    float commentDelay;      // 0xB0, what is left of it
    float playerRange;       // 0xB4, how near the player has to be
};

struct GruntyParams : BanjoActorStrategyParams
{
    float maxCommentDelay; // 0x278
    float minCommentDelay; // 0x27C
    float playerRange;     // 0x280
    AssetId commentsAsset; // 0x284
};
static_assert(sizeof(GruntyParams) == 0x288);

GruntyStrategy* Self(Object* object)
{
    return static_cast<GruntyStrategy*>(object);
}
} // namespace

// 0x824AC380. Clears the progress flag she commented on, keeping it in the other set when asked to.
static void entityStrategyGrunty_ClearProgressFlag(uint32_t index, int32_t keep)
{
    Profile* const player = g_session.players[0];
    if (keep)
        Player_SetProgressFlag(player, kProgressSetSaid, index, true);
    const uint32_t bit = kProgressSetSizes[1] + kProgressSetSizes[2] + kProgressSetSizes[3] + index;
    uint8_t& bits = player->progressFlags->data[bit >> 3];
    const uint8_t mask = static_cast<uint8_t>(1u << (bit & 7));
    const bool was = (bits & mask) != 0;
    bits &= static_cast<uint8_t>(~mask);
    if (was)
        Player_NoteProgressTime(player);
    g_hasNewProgress = 0;
}

// 0x824871A0
static void entityStrategyGrunty_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(GruntyStrategy);
    sizes->paramsSize = sizeof(GruntyParams);
}

// 0x824871B8
static int32_t entityStrategyGrunty_Init(Object* object, const ObjCreateParams* objParams)
{
    GruntyStrategy* const self = Self(object);
    const auto* const params = static_cast<const GruntyParams*>(objParams);
    self->comments = static_cast<GruntyComment*>(Asset_Get(&params->commentsAsset, 0));
    self->commentCount = static_cast<int32_t>(Asset_GetSize(self->comments) / sizeof(GruntyComment));
    self->maxCommentDelay = params->maxCommentDelay;
    self->minCommentDelay = params->minCommentDelay;
    self->commentDelay = RandomBetween(self->minCommentDelay, self->maxCommentDelay);
    self->playerRange = params->playerRange;
    self->entity->gridEntry.typeBits |= kGridTypeNPC;
    return 1;
}

// 0x82487270
static void entityStrategyGrunty_Destroy(Object* object)
{
    GruntyStrategy* const self = Self(object);
    if (!self->comments)
        return;
    Asset_Release(self->comments);
    self->comments = nullptr;
}

// 0x824876C0. Comments on what is new; with nothing new, taunts the player by one of their counters.
static void entityStrategyGrunty_UpdateComments(GruntyStrategy* self)
{
    constexpr uint32_t kFlagTaunts = 1699;
    constexpr int kCounterJiggies = 57;
    constexpr uint32_t kFirstTaunt = 25;
    Entity* const entity = self->entity;
    GameWorld* const world = entity->world;
    Profile* const player = g_session.players[0];
    if (g_hasNewProgress)
    {
        for (int32_t i = 0; i < self->commentCount; ++i)
        {
            const GruntyComment& comment = self->comments[i];
            if (!Player_IsProgressFlagSet(player, kProgressSet, comment.progressFlag) || !comment.dialog)
                continue;
            scene_control::QueueDialog(world, &comment.dialog);
            entityStrategyGrunty_ClearProgressFlag(comment.progressFlag, comment.marksAsSaid);
        }
        self->commentDelay = RandomBetween(self->minCommentDelay, self->maxCommentDelay);
        return;
    }
    if (!scene_control::HasFlag(player, kFlagTaunts))
        return;
    const Entity* const nearest = World_GetNearestPlayerActor(world, entity, nullptr);
    if (!nearest)
        return;
    CountDown(&self->commentDelay, entity->frameTime);
    if (self->commentDelay != 0.0f || !(Distance(nearest->position, entity->position) < self->playerRange))
        return;
    const int32_t count = player->counters[kCounterJiggies];
    const uint32_t taunt = kFirstTaunt + (count >= 25 ? 1 : 0) + (count >= 50 ? 1 : 0) + (count >= 75 ? 1 : 0);
    Player_SetProgressFlag(player, kProgressSet, taunt, false);
    g_hasNewProgress = 1;
}

// 0x824872B0
static void entityStrategyGrunty_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                       GameWorld* world)
{
    GruntyStrategy* const self = Self(object);
    banjoactorStrategy_Step(object, mind, body, entity, world);
    switch (self->currentStrategy)
    {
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
    case kActorStrategyFar:
        if (self->threateningVehicle)
        {
            entity->targetVehicle = self->threateningVehicle;
            actorMind_ClearGoals(mind, nullptr);
            actorStrategy_SetState(self, kActorStrategyEvadeVehicle);
            break;
        }
        if (!HasGoals(mind))
            PlayAction(mind, "idle");
        entityStrategyGrunty_UpdateComments(self);
        break;
    case kActorStrategyKnockedDown:
        if (Flag(body, kActorBodyFlagIsStanding) && !banjoactorStrategy_QueueHitDialog(self))
            actorStrategy_SetState(self, kActorStrategyFar);
        break;
    default:
        break;
    }
    self->threateningVehicle = nullptr;
}

// 0x824873D0
static void entityStrategyGrunty_HandleMessage(Object* object, void* message)
{
    constexpr int32_t kCanNotTalkFlags[] = {kActorBodyFlagIsBeingHit, kActorBodyFlagIsGettingUp,
                                            kActorBodyFlagIsInKnockDown}; // dword_82124940
    GruntyStrategy* const self = Self(object);
    Entity* const entity = self->entity;
    banjoactorStrategy_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgActorFindAttackReaction:
        Player_SetProgressFlag(g_session.players[0], kProgressSet, kProgressHit, false);
        g_hasNewProgress = 1;
        break;
    case kMsgActorNPCAccept:
        static_cast<WorldMessageNPCAccept*>(message)->acceptedBy = entity;
        break;
    case kMsgActorNPCPreTalkTo:
        self->commentDelay = RandomBetween(self->minCommentDelay, self->maxCommentDelay);
        break;
    case kMsgActorPlayerTalkToQuery:
        if (self->currentStrategy == kActorStrategyFar && !actorBody_HasAnyFlag(entity->body, kCanNotTalkFlags, 3))
            Entity_AnswerTalkQuery(entity, static_cast<WorldMessagePlayerTalkToQuery*>(message), 0, 0, -1.0f);
        break;
    case kObjMsgSceneActorHit:
        if (static_cast<const WorldMessageActorHit*>(message)->actor == entity && actorStrategy_CanChangeStrategy(self))
            actorStrategy_SetState(self, kActorStrategyKnockedDown);
        break;
    case kObjMsgSceneBegin:
        Entity_EnsureHiddenTargetBox(entity);
        break;
    case kVehicleMsgHitByFire:
    {
        if (!Level_IsShowdownTown(&entity->world->assetId))
            break;
        const Entity* const player = World_GetLocalPlayerActor(entity->world);
        if (player && player->player)
            Player_AwardAchievement(player->player, kAchievementGruntyOnFire);
        break;
    }
    default:
        break;
    }
}

// 0x824875D0
static void entityStrategyGrunty_OnEnter(Object* object, int32_t state, int32_t old)
{
    constexpr float kIdleAnimations = 5.0f;
    GruntyStrategy* const self = Self(object);
    switch (state)
    {
    case kActorStrategyFar:
        self->entity->idleAnimation = static_cast<int32_t>(actor_state::Random() * kIdleAnimations);
        PlayAction(Mind(self), "idle");
        break;
    case kActorStrategyAttackKnockDown:
    case kActorStrategyEvade:
        PlayAction(Mind(self), "idle");
        break;
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    default:
        actorStrategy_OnEnter(object, state, old);
        break;
    }
}

// 0x821D2900
const ObjectClass* EntityStrategyGrunty_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyGrunty_GetSize, entityStrategyGrunty_Init, entityStrategyGrunty_Destroy,
         entityStrategyGrunty_HandleMessage, nullptr},
        entityStrategyGrunty_Step,
        ObjectClass_DoNothing,
        entityStrategyGrunty_OnEnter,
        actorStrategy_OnLeave};
    return &objectClass;
}
