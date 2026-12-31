#include "game/state_attack.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

#include "core/array.h"
#include "core/inline_array.h"
#include "core/string_util.h"
#include "game/actor_body_points.h"
#include "game/actor_mind.h"
#include "game/anim_clip.h"
#include "game/anim_layers.h"
#include "game/animation.h"
#include "game/avatar_callouts.h"
#include "game/avatar_effects.h"
#include "game/collision_info.h"
#include "game/effect_manager.h"
#include "game/entity_math.h"
#include "game/gruntbot_constraint.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/object_grid.h"
#include "game/script_conditions.h"
#include "game/state_common.h"
#include "game/world_effects.h"

using namespace actor_state;

extern ParticleSpawnParams g_attachedFxSpawnParams; // avatar_callouts.cpp

namespace
{
constexpr int32_t kStateDie = 27;
constexpr int32_t kCalloutExplode = 77; // avatarCalloutId_Explode
constexpr uint32_t kSpawnPosition = 1;
constexpr uint32_t kSpawnDirection = 0x20;
constexpr int kRecordLimit = 8;
constexpr uint32_t kEmitterFlagEndWhenDone = 8;

// The callout ids of what an attack hits, by its sound material.
constexpr int32_t kHitCallouts[25] = {11, 15, 23, 29, 10, 24, 16, 33, 12, 34, 31, 32, 18, // 0x82D99040
                                        19, 14, 17, 30, 25, 26, 13, 20, 21, 28, 27, 22};

struct EntityStateAttack : ActorState
{
    int32_t hitTarget;             // 0x60, set once it has hit its mind's target
    int32_t activeEventCount;      // 0x64, its events of type 1 that are on
    int32_t hitCallout;            // 0x68, the callout of what it hits
    int32_t hitCalloutNoReact;     // 0x6C, and without a reaction
    int32_t ownCallout;            // 0x70, its own callout then
    int32_t ownCalloutNoReact;     // 0x74, and without a reaction
    float hitHoldTime;             // 0x78, how long a hit holds its animation
    float holdTimeLeft;            // 0x7C, how long is left of that
    float hitSpeedScale;           // 0x80, scales its animation's speed after a hit
    int32_t hitSpeedChanges;       // 0x84, how many times it does
    int32_t hasScaledSpeed;        // 0x88, set once it has this time round
    float horizontalSpeedScale;    // 0x8C, scales its velocity's x and z, y starting at 0
    float gravityReturnTime;       // 0x90, the time its gravity comes back at
    float gravityScaleBefore;      // 0x94, the body's gravityScale from before
    float moveOnTime;              // 0x98, the time it can move on from
    float noStickSpeed;            // 0x9C, how fast it goes without the stick
    float speedScaleBefore;        // 0xA0, the body's speedScale from before
    float speedScalePerStep;       // 0xA4, scales that each step
    uint8_t velocityFollowsFacing; // 0xA8, set, its velocity swings round with it
    uint8_t stopsAtEnd;            // 0xA9, set, it stops as it ends
    uint8_t tiltsWithGround;       // 0xAA, set, it tilts with the ground
    uint8_t resumesCarried;        // 0xAB, set, what it carries goes on after it
    uint8_t endsOnOthersCarry;     // 0xAC, set, another taking up a carry ends it
    uint8_t unkAD;                 // 0xAD
    uint8_t endsAfterHold;         // 0xAE, set, it ends once nothing holds its animation
    uint8_t canRehit;              // 0xAF, set, each time round can hit the same things again
    uint32_t repeatButtons;        // 0xB0, the buttons that repeat it while held
    int32_t repeatsLeft;           // 0xB4, how many times it still can
    int32_t repeatCount;           // 0xB8, how many it has
    float noAttackTime;            // 0xBC, how long it can't attack for after it
    int32_t afterState;            // 0xC0, the state after it
    int32_t movingAfterState;      // 0xC4, and with the stick pushed
    StateButtons pressState;        // 0xC8
    float pressTime;                // 0xD0, the time pressState counts from
    int32_t pressNeedsFloor;        // 0xD4
    int32_t fallState;              // 0xD8, the state to fall with
    StateCallout waterState;        // 0xDC
    int32_t hasSteering;            // 0xE8, set, steering steers it
    StickSteering steering;         // 0xEC
    SteeredSpeed steeredSpeed;      // 0x124
    StateInteractions interactions; // 0x12C
    float flagTime;                 // 0x158, the time it sets timedFlag at
    int32_t timedFlag;              // 0x15C, a flag
    CalloutEffects calloutEffects;  // 0x160, what its callout started
    uint8_t usesHitPoints;          // 0x1C8, set, hitPointKind's hit points are active
    uint16_t hitPointKind;          // 0x1CA, their kind
    char attackName[0x60];          // 0x1CC, the attack's name
    float lowMass;                  // 0x230, how hard it pushes what it hits: between these masses,
    float highMass;                 // 0x234
    float lowMassPush;              // 0x238, from this
    float highMassPush;             // 0x23C, to this
};
struct EntityStateAttackParams : ActorStateParams
{
    char hitCallout[0x40];         // 0xA8
    char hitCalloutNoReact[0x40];  // 0xE8
    char ownCallout[0x40];         // 0x128
    char ownCalloutNoReact[0x40];  // 0x168
    float hitHoldTime;             // 0x1A8
    float hitSpeedScale;           // 0x1AC
    int32_t hitSpeedChanges;       // 0x1B0
    float horizontalSpeedScale;    // 0x1B4
    float gravityReturnTime;       // 0x1B8
    float accelerationScale;       // 0x1BC, how much its acceleration is scaled
    float moveOnTime;              // 0x1C0
    float noStickSpeed;            // 0x1C4
    float turnScale;               // 0x1C8, and its turning
    float noAttackTime;            // 0x1CC
    uint8_t tiltsWithGround;       // 0x1D0
    uint8_t velocityFollowsFacing; // 0x1D1
    uint8_t stopsAtEnd;            // 0x1D2
    uint8_t resumesCarried;        // 0x1D3
    uint8_t endsOnOthersCarry;     // 0x1D4
    uint8_t unk1D5;
    uint8_t canRehit;        // 0x1D6
    uint8_t usesGymLevel;    // 0x1D7, set, a level bought at Boggy's gym adds to repeatCount
    int32_t gymStat;         // 0x1D8, which
    int32_t repeatsPerLevel; // 0x1DC, how much each is worth
    int32_t repeatCount;     // 0x1E0, how many times it can go round
    uint32_t repeatButtons;  // 0x1E4
    float maxTopSpeed;       // 0x1E8, the most its top speed can be
    float speedScalePerStep; // 0x1EC
    uint8_t unk1F0[4];
    char afterState[0x40];                // 0x1F4
    char movingAfterState[0x40];          // 0x234
    char pressState[0x40];                // 0x274
    uint32_t pressButtons;                // 0x2B4
    float pressTime;                      // 0x2B8
    int32_t pressNeedsFloor;              // 0x2BC
    char fallState[0x40];                 // 0x2C0
    StateCalloutParams waterState;        // 0x300
    AssetId steering;                     // 0x384
    StateInteractionsParams interactions; // 0x388
    uint8_t unk494[4];
    char timedFlag[0x40];  // 0x498
    float flagTime;        // 0x4D8
    char callout[0x40];    // 0x4DC, the callout that lasts as long as it does
    int32_t usesHitPoints; // 0x51C
    uint16_t hitPointKind; // 0x520
    uint16_t hitPointFlags;
    float hitPointScale;   // 0x524
    char attackName[0x60]; // 0x528
    float lowMass;         // 0x588
    float highMass;        // 0x58C
    float lowMassPush;     // 0x590
    float highMassPush;    // 0x594
};
static_assert(sizeof(EntityStateAttackParams) == 0x598);

struct EntityStateAttackVehicle : ActorState
{
    int32_t afterState;        // 0x60, the state after it
    int32_t phase;             // 0x64, 1 to 4: about to take hold, taking hold, holding, let go
    Vec4 holdPoint;            // 0x70, where it takes hold
    int32_t isBreakable;       // 0x80, these four for the constraint
    float breakRampTime;       // 0x84
    float startBreakStrength;  // 0x88
    float breakStrength;       // 0x8C
    int32_t turnsWhileHolding; // 0x90, set, it turns while it holds
    Entity* heldTo;            // 0x94, what it holds on to
    int32_t sendsRustBall;     // 0x98, set, that's told
    float damageInterval;      // 0x9C, with this and damageRow
    int32_t damageRow;         // 0xA0, an entry of the world's 0xEA0 table
    int32_t rustBallSent;      // 0xA4, set once it has been
    AssetId loopCue;           // 0xA8, the sound it makes all along
    AudioEmitterHandle loopEmitter; // 0xAC, that sound
    AssetId startCue; // 0xB8, the one it starts with
    AssetId endCue;   // 0xBC, and ends with
};
struct EntityStateAttackVehicleParams : ActorStateParams
{
    char afterState[0x40];     // 0xA8
    int32_t isBreakable;       // 0xE8
    int32_t turnsWhileHolding; // 0xEC
    struct
    {
        float breakRampTime;      // 0x00
        float startBreakStrength; // 0x04
        float breakStrength;      // 0x08
        int32_t sendsRustBall;    // 0x0C
        float damageInterval;     // 0x10
        char damageRow[0x40];     // 0x14
    } kinds[5];                   // 0xF0, by the body's sizeKind
    AssetId loopCue;              // 0x294
    AssetId startCue;             // 0x298
    AssetId endCue;               // 0x29C
};
static_assert(sizeof(EntityStateAttackVehicleParams) == 0x2A0);

struct EntityStateExplode : ActorState
{
    Explosion explosion;    // 0x60
    int32_t isOutOfPhysics; // 0x100, set, its entity is out of the physics world
};
struct EntityStateExplodeParams : ActorStateParams
{
    struct
    {
        float duration;       // 0x00
        float extraRadius;    // 0x04
        float endStrength;    // 0x08
        float startStrength;  // 0x0C
        char damageRow[0x40]; // 0x10
    } kinds[5];               // 0xA8, by the body's sizeKind
};
static_assert(sizeof(EntityStateExplodeParams) == 0x238);

struct RustBallMessage : WorldMessage
{
    Entity* ball;         // 0x04, who does it
    float damageInterval; // 0x08
    float damageRow;      // 0x0C
    uint8_t unk10[8];
};

struct SceneActorHitMessage : WorldMessage
{
    Entity* target;   // 0x04, who was hit
    Entity* attacker; // 0x08, and by whom
};

// Whether the body's mode is one it can walk off in.
bool CanWalkOff(const ActorBody* body)
{
    return body->bodyMode < 3 || body->bodyMode > 4;
}

// Tells what it holds on to that it has let go.
void SendDetached(EntityStateAttackVehicle* self, Entity* entity)
{
    StateEntityMessage message;
    WorldMessage_Init(&message, kMsgBanjoAvatarRustBallDetached);
    message.entity = entity;
    Send(self->heldTo, &message);
    self->rustBallSent = 0;
}

// Keeps an id a callout gave, when it gave one and there's room.
void KeepId(CalloutEffects* record, int32_t id)
{
    if (record->attachedFxCount < kRecordLimit && id)
        record->attachedFxIds[record->attachedFxCount++] = id;
}
} // namespace

// 0x82275998
float AnimClip_GetDuration(const AnimClip* clip)
{
    return AnimClip_GetLength(clip) / AnimPlayhead_GetSpeed(&clip->playhead);
}

// 0x82275940
float Actor_GetAnimSlotDuration(const Entity* entity, int32_t slot)
{
    if (!entity->animSlots)
        return 0.0f;
    const Animation* const animation = entity->animSlots->slots[slot]->animation;
    return animation ? AnimClip_GetDuration(&animation->clip) : 0.0f;
}

// 0x8229C850
int32_t AvatarCallout_RunWithId(AvatarCallout* first, int32_t id,
                             int32_t (*callback)(AvatarCallout*, ParticleSpawnParams*, Entity*, void*),
                             ParticleSpawnParams* params, Entity* entity, void* context)
{
    int32_t ran = 0;
    bool goOn = false;
    AvatarCallout* callout = first;
    while (callout)
    {
        if (AvatarCallout_FindId(callout->name) == id)
        {
            if (callback)
                callback(callout, params, entity, context);
            else
                AvatarCallout_Run(callout, params, entity);
            ran = 1;
            if (callout->continuesToNextBlock)
                goOn = true;
        }
        if (callout->kind)
        {
            callout = reinterpret_cast<AvatarCallout*>(reinterpret_cast<uint8_t*>(callout) + callout->size);
            continue;
        }
        if (ran && !goOn)
            return ran;
        callout = callout->nextBlock;
        goOn = false;
    }
    return ran;
}

// 0x823A8098
int32_t AvatarCallout_RunKeepingEffects(AvatarCallout* callout, ParticleSpawnParams* params, Entity* entity, void* context)
{
    auto* const record = static_cast<CalloutEffects*>(context);
    const uint8_t* const data = reinterpret_cast<const uint8_t*>(callout);
    int32_t id = 0;
    switch (callout->kind)
    {
    case 1:
        AvatarCallout_PlayCueAndParticles(callout, params, entity, &id);
        KeepId(record, id);
        return id;
    case 4:
    {
        const int16_t bone = *reinterpret_cast<const int32_t*>(data + 0x4C)
                                 ? static_cast<int16_t>(*reinterpret_cast<const int32_t*>(data + 0x50))
                                 : int16_t{-1};
        id = avatar_PlayAttachedFx(entity, reinterpret_cast<const AssetId*>(data + 0x48), bone,
                                   *reinterpret_cast<const uint32_t*>(data + 0x54), params);
        KeepId(record, id);
        return id;
    }
    case 5:
        id = avatar_AttachFxToModelNode(callout, params, entity);
        KeepId(record, id);
        return id;
    case 6:
        id = avatar_AttachFxToEntity(callout, params, entity);
        KeepId(record, id);
        return id;
    case 10:
    {
        Effect* effect = nullptr;
        const ModelNode* node = nullptr;
        const int32_t result = AvatarCallout_PlayCueAndEffect(callout, params, entity, &id, &effect, &node);
        if (record->effectCount < kRecordLimit && effect)
            record->effects[record->effectCount++] = {effect, node};
        return result;
    }
    default:
        AvatarCallout_Run(callout, params, entity);
        return 0;
    }
}

// 0x821B6020
void CalloutEffects_Stop(Entity* entity, CalloutEffects* effects)
{
    GameWorld* const world = entity->world;
    for (int32_t i = 0; i < effects->effectCount; ++i)
    {
        if (effects->effects[i].effect)
        {
            EffectManager_RemoveEffect(world->effectManager, effects->effects[i].effect);
            effects->effects[i].effect = nullptr;
        }
    }
    effects->effectCount = 0;
    for (int32_t i = 0; i < effects->attachedFxCount; ++i)
    {
        auto* const end = InlineArray_End<AvatarAttachedFx>(entity->attachedEffects);
        auto* const fx = std::find_if(InlineArray_Begin<AvatarAttachedFx>(entity->attachedEffects), end,
                                      [&](const AvatarAttachedFx& item) { return item.id == effects->attachedFxIds[i]; });
        if (fx == end)
            continue;
        if (fx->emitterHandle != -1)
        {
            ParticleEmitter* const emitter =
                world->particles.tables[(fx->emitterHandle >> 8) & 0xFF]->entries[fx->emitterHandle & 0xFF];
            emitter->spawnInterval = -1.0f;
            emitter->flags |= kEmitterFlagEndWhenDone;
        }
        InlineArray_Remove(&entity->attachedEffects, fx);
    }
    effects->attachedFxCount = 0;
}

// 0x823A2A80
void actorState_ChangeToDieWalkOrStand(ActorState* state, ActorBody* body, int32_t walking)
{
    if (!body->regeneratesHealth && body->health == 0.0f && body->maxHealth != 0.0f && body->states.states &&
        actorBody_FindState(&body->states, kStateDie))
    {
        state->nextState = kStateDie;
        return;
    }
    body->hasRecoveredFromHit = 1;
    body->holdsRegeneration = 0;
    state->nextState = walking ? actorState_GetWalkState(body) : actorState_GetStandState(body);
}

// 0x82454000
void entityStateAttack_SetSwordTrailActive(Entity* entity, int32_t active)
{
    GameWorld* const world = entity->world;
    auto* const model = reinterpret_cast<ModelInstance*>(entity->model);
    if (!world->effectManager || !model)
        return;
    EffectInstance* effect = LocatorList_FindInstanceByName(&model->effects, "swordTrail");
    if (!effect)
        effect = LocatorList_FindInstanceByName(&model->effects, "swordTrailElectric");
    if (effect)
        effect->SetParameter(active ? 7 : 13, 0);
    if (active)
        ModelEffects_StartByName(world, model, "wrenchmagic1", 0.0f);
    else
        ModelEffects_StopByName(world, model, "wrenchmagic1");
}

// 0x82452CB8. The Xbox gives its own 576 bytes.
void entityStateAttack_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateAttack);
    sizes->paramsSize = sizeof(EntityStateAttackParams);
}

// 0x82452D40
int32_t entityStateAttack_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateAttack*>(object);
    const auto* const own = static_cast<const EntityStateAttackParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    PushAcceleration(body, own->accelerationScale);
    std::memcpy(self->attackName, own->attackName, sizeof(self->attackName));
    body->currentAttack = self->attackName;
    self->lowMass = own->lowMass;
    self->highMass = own->highMass;
    self->lowMassPush = own->lowMassPush;
    self->highMassPush = own->highMassPush;
    if (body->gymLevels[2] > 0)
        String_AppendInt(self->attackName, 0x40, body->gymLevels[2]);
    body->attackDamageRow = CollisionDamageTable_FindRow(&entity->world->collisionEffects, self->attackName);
    ++body->attackingCount;
    self->hitHoldTime = own->hitHoldTime;
    self->hitSpeedScale = own->hitSpeedScale;
    self->hitSpeedChanges = own->hitSpeedChanges;
    self->hitCallout = AvatarCallout_FindId(own->hitCallout);
    self->hitCalloutNoReact = AvatarCallout_FindId(own->hitCalloutNoReact);
    self->ownCallout = AvatarCallout_FindId(own->ownCallout);
    self->ownCalloutNoReact = AvatarCallout_FindId(own->ownCalloutNoReact);
    self->horizontalSpeedScale = own->horizontalSpeedScale;
    self->gravityReturnTime = own->gravityReturnTime;
    self->moveOnTime = own->moveOnTime;
    self->afterState = StateByName(own->afterState);
    self->movingAfterState = StateByName(own->movingAfterState);
    self->tiltsWithGround = own->tiltsWithGround;
    self->velocityFollowsFacing = own->velocityFollowsFacing;
    self->stopsAtEnd = own->stopsAtEnd;
    self->resumesCarried = own->resumesCarried;
    self->endsOnOthersCarry = own->endsOnOthersCarry;
    self->unkAD = own->unk1D5;
    self->canRehit = own->canRehit;
    self->repeatButtons = own->repeatButtons;
    self->repeatCount = 0;
    self->repeatsLeft = own->repeatCount - 1;
    if (own->usesGymLevel)
        self->repeatsLeft += body->gymLevels[own->gymStat] * own->repeatsPerLevel;
    self->noAttackTime = own->noAttackTime;
    self->pressState = {StateByName(own->pressState), own->pressButtons};
    self->pressTime = own->pressTime;
    self->pressNeedsFloor = own->pressNeedsFloor;
    self->fallState = StateByName(own->fallState);
    StateCallout_ReadParams(&self->waterState, &own->waterState);
    StateInteractions_ReadParams(&self->interactions, &own->interactions);
    self->hasSteering = StickSteering_LoadAsset(&self->steering, &own->steering);
    SteeredSpeed_Init(&self->steeredSpeed, body);
    body->leftStickByCamera = self->hasSteering == 0;
    self->flagTime = own->flagTime;
    self->timedFlag = FlagByName(own->timedFlag);
    self->usesHitPoints = static_cast<uint8_t>(own->usesHitPoints);
    self->hitPointKind = own->hitPointKind;
    self->noStickSpeed = own->noStickSpeed;
    self->speedScaleBefore = body->speedScale;
    self->speedScalePerStep = own->speedScalePerStep;
    if (own->maxTopSpeed > 0.0f)
        body->speedScale = std::min(own->maxTopSpeed / TopSpeed(body), 1.0f);
    PushTurnRecords(body);
    actorBody_ScaleTurnRecords(body, own->turnScale);
    self->gravityScaleBefore = body->gravityScale;
    if (self->gravityReturnTime > 0.0f)
    {
        Vec4 velocity = body->entity->velocity;
        velocity.y = 0.0f;
        Actor_SetVelocity(body, &velocity, false);
        body->gravityScale = 0.0f;
    }
    if (self->horizontalSpeedScale > 0.0f)
    {
        Vec4 velocity = body->entity->velocity;
        velocity.y = 0.0f;
        Actor_SetVelocity(body, &velocity, false);
    }
    SetFlag(body, kActorBodyFlagIsAttacking);
    body->isInAttackState = 1;
    PutStepAssist(body);
    if (body->capsule && body->isTilted)
        body->capsule->targetTurn = Vec4{0.70710701f, 0.0f, 0.0f, 0.70710701f};
    const int32_t callout = AvatarCallout_FindId(own->callout);
    if (callout && entity->world)
        AvatarCallout_RunWithId(entity->callouts, callout, AvatarCallout_RunKeepingEffects, nullptr, entity, &self->calloutEffects);
    entityStateAttack_SetSwordTrailActive(entity, 1);
    if (own->usesHitPoints && body->attackPoints)
    {
        actorBody_StartAttackPoints(body->attackPoints, body->entity, static_cast<int16_t>(own->hitPointKind), own->hitPointFlags,
                                own->hitPointScale);
        body->attackPointHits = 0;
    }
    return 1;
}

// 0x824532B0
void entityStateAttack_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateAttack*>(object);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    if (self->holdTimeLeft > 0.0f)
        Avatar_ReleaseAnimLayer(entity, 0);
    if (self->resumesCarried)
    {
        if (Flag(body, kActorBodyFlagIsFrozen))
            body->buddyRestartsAfterThaw = 1;
        else
            actorBody_RestartBuddy(body);
    }
    if (self->usesHitPoints)
        actorBody_EndAttackPoints(body, static_cast<int16_t>(self->hitPointKind));
    PopAcceleration(body);
    body->gravityScale = self->gravityScaleBefore;
    body->speedScale = self->speedScaleBefore;
    PopTurnRecords(body);
    ClearStepAssist(body);
    if (body->capsule)
        body->capsule->targetTurn = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    --body->attackingCount;
    body->currentAttack = nullptr;
    body->attackDamageRow = -1;
    if (self->noAttackTime > 0.0f)
    {
        SetFlag(body, kActorBodyFlagNoAttackUntilLanded);
        body->abilityDelays[7] = self->noAttackTime;
        body->timersRun = 1;
    }
    if (self->timedFlag)
        ClearFlag(body, self->timedFlag);
    ClearFlag(body, kActorBodyFlagIsAttacking);
    CalloutEffects_Stop(entity, &self->calloutEffects);
    entityStateAttack_SetSwordTrailActive(entity, 0);
    body->isInAttackState = 0;
}

// 0x82453D18
void entityStateAttack_Finish(EntityStateAttack* self, Entity* entity, bool walking)
{
    self->resumesCarried = 0;
    if (walking && self->movingAfterState)
        self->nextState = self->movingAfterState;
    else if (self->afterState)
        self->nextState = self->afterState;
    else
        actorState_ChangeToDieWalkOrStand(self, entity->body, walking);
    if (self->stopsAtEnd)
    {
        ActorBody* const body = self->body;
        Vec4 velocity = entity->velocity;
        velocity.x = 0.0f;
        velocity.z = 0.0f;
        Actor_SetVelocity(body, &velocity, false);
        Vector3_Store(body->targetVelocity, velocity);
    }
}

// 0x82453DF8. Turns with the stick and heads the way it faces.
void entityStateAttack_MoveByStick(EntityStateAttack* self, Entity* entity, ActorBody* body,
                                             const WorldPad* pad)
{
    float angle = 0.0f;
    float amount = 0.0f;
    actorBody_GetStickAngleAndAmount(body, pad, &angle, &amount);
    const Vec4 velocity = body->entity->velocity;
    Vec4 goal{};
    if (amount > 0.0f)
    {
        const float angles[3] = {0.0f, angle, 0.0f};
        Entity_SetWantedAngles(entity, angles);
        body->rootMotionAngles[1] = angle;
        goal = Vector3_MoveAlongAngles(Vec4{}, 0.0f, angle, entity->scaleZ * TopSpeed(body) * amount);
    }
    else
    {
        actorBody_StandUpright(body);
        if (self->noStickSpeed > 0.0f)
        {
            float facing[3];
            Entity_GetWorldAngles(entity, facing);
            goal = Vector3_MoveAlongAngles(Vec4{}, 0.0f, facing[1],
                                                entity->scaleZ * TopSpeed(body) * self->noStickSpeed);
        }
    }
    if (self->tiltsWithGround)
        actorBody_TiltWithGround(body);
    if (self->horizontalSpeedScale > 0.0f)
    {
        goal.x *= self->horizontalSpeedScale;
        goal.z *= self->horizontalSpeedScale;
    }
    if (self->velocityFollowsFacing)
    {
        float facing[3];
        Entity_GetWorldAngles(entity, facing);
        Vec4 turned = Vector3_MoveAlongYaw(Vec4{}, facing[1], LengthXZ(velocity));
        turned.y = goal.y;
        Actor_SetVelocity(body, &turned, false);
        body->rootMotionAngles[1] = facing[1];
    }
    Vector3_Store(body->targetVelocity, goal);
}

// 0x824534C8
void entityStateAttack_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateAttack*>(object);
    self->runTime += entity->frameTime;
    if (self->holdTimeLeft != 0.0f)
    {
        self->holdTimeLeft = CountDown(self->holdTimeLeft, entity->frameTime);
        if (self->holdTimeLeft == 0.0f)
            Avatar_ReleaseAnimLayer(entity, 0);
    }
    if (self->timedFlag && PrimaryCrossed(entity, self->flagTime))
        SetFlag(body, self->timedFlag);
    if (!self->repeatsLeft && self->gravityReturnTime > 0.0f && PrimaryCrossed(entity, self->gravityReturnTime))
        body->gravityScale = self->gravityScaleBefore;
    if (self->speedScalePerStep > 0.0f)
        body->speedScale *= self->speedScalePerStep;
    if (self->hasSteering)
    {
        float stick[2];
        actorBody_StandUpright(body);
        Entity_GetStick(entity, pad, stick, 0);
        actorBody_SteerYawAndRoll(body, stick, &self->steering);
        actorBody_SteerPitch(body, stick, &self->steering);
        SteeredSpeed_Step(&self->steeredSpeed, body, pad, self->steering.boostButtons);
    }
    else
    {
        entityStateAttack_MoveByStick(self, entity, body, pad);
    }
    if (actorState_ChangeOnEnteringWater(self, &self->waterState) || actorState_UpdateInteractions(entity, self, pad, &self->interactions))
        return;
    if (Actor_GetPrimaryAnimTime(entity) >= self->pressTime &&
        actorState_ChangeOnRecentPress(self, pad, &self->pressState, self->pressNeedsFloor == 0, 1))
        return;

    if (self->moveOnTime != 0.0f && Actor_GetPrimaryAnimTime(entity) >= self->moveOnTime && !self->activeEventCount)
    {
        if (!StickIdle(pad, entity))
        {
            entityStateAttack_Finish(self, entity, CanWalkOff(body));
            return;
        }
        if (self->fallState && actorBody_IsOverDrop(self->body, 1.0f))
        {
            self->nextState = self->fallState;
            return;
        }
    }
    if (Avatar_IsBaseAnimFinished(entity))
    {
        if (!self->repeatsLeft || !self->repeatButtons || !(Sample(pad).buttons & self->repeatButtons))
        {
            entityStateAttack_Finish(self, entity, !StickIdle(pad, entity) && CanWalkOff(body));
            return;
        }
        if (self->canRehit && body->attackPoints)
        {
            body->attackPoints->hits.count = 0;
            body->attackPoints->hits.end = body->attackPoints->hits.data;
        }
        self->hasScaledSpeed = 0;
        ++self->repeatCount;
        --self->repeatsLeft;
    }
    if (self->endsAfterHold && self->holdTimeLeft == 0.0f)
        entityStateAttack_Finish(self, entity, false);
}

// 0x824538B8
void entityStateAttack_LateStep(Object* object, ActorBody*, Entity*, GameWorld*)
{
    auto* const self = static_cast<EntityStateAttack*>(object);
    StepFlip(self, &self->interactions);
}

// 0x82453AD8. What it hit is hit, at the point with the normal; target plays the reaction. Without a point the Xbox
// reads address 0.
void entityStateAttack_ReactToHit(EntityStateAttack* self, const Vec4* point, const Vec4* normal,
                                            const Entity* hit, int32_t reacts, Entity* target, int32_t callout,
                                            int32_t calloutNoReact, uint8_t material)
{
    Entity* const entity = self->body->entity;
    ParticleSpawnParams& params = g_attachedFxSpawnParams;
    params.flags = 0;
    if (point)
    {
        Vector3_Store(params.position, *point);
        params.flags |= kSpawnPosition;
    }
    if (normal)
    {
        Vector3_Store(params.direction, *normal);
        params.flags |= kSpawnDirection;
    }
    Entity_RunCallouts(target, reacts ? callout : calloutNoReact, &params);
    Entity_RunCallouts(entity, reacts ? self->ownCallout : self->ownCalloutNoReact, &params);
    if (point)
        Vector3_Store(params.position, *point);
    params.flags = kSpawnPosition;
    if (!Entity_RunCallouts(entity, kHitCallouts[material], &params))
        Entity_RunCallouts(entity, kHitCallouts[0], &params);

    const ActorMind* const mind = entity->mind;
    if (mind && mind->secondTarget && mind->secondTarget->entity == hit)
        self->hitTarget = 1;
    if (!self->hasScaledSpeed && self->hitSpeedChanges > 0)
    {
        Actor_SetAnimSlotDuration(entity, 0, self->hitSpeedScale * Actor_GetAnimSlotDuration(entity, 0));
        self->hasScaledSpeed = 1;
        --self->hitSpeedChanges;
    }
    if (self->hitHoldTime > 0.0f)
    {
        if (self->holdTimeLeft == 0.0f)
            Avatar_HoldAnimLayer(entity, 0);
        self->holdTimeLeft = self->hitHoldTime;
    }
}

// 0x824538E0
void entityStateAttack_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntityStateAttack*>(object);
    ActorBody* const body = self->body;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgAvatarCarryActionAdded:
        if (self->endsOnOthersCarry && IsOthersCarry(body, message))
            self->nextState = actorState_GetStandState(body);
        break;
    case kObjMsgAvatarAnimationEvent:
        self->activeEventCount = entityStateAttack_CountHoldEvents(message, self->activeEventCount);
        break;
    case kMsgActorHitConnected:
    {
        const auto* const hit = static_cast<const ActorHitConnectedMessage*>(message);
        if (hit->targetBody)
        {
            const float mass = hkpRigidBody_getMass(HavokEntity_Motion(hit->targetBody));
            const float push = mass == 0.0f
                                   ? self->highMassPush
                                   : Math_Remap(mass, self->lowMass, self->highMass, self->lowMassPush, self->highMassPush);
            if (push > 0.0f)
            {
                const Vec4 way = Vec3_Normalize(hit->direction);
                const Vec4 impulse{way.x * push, way.y * push, way.z * push, way.w * push};
                const Vec4 point = hit->pushPoint;
                hkpEntity_Activate(hit->targetBody);
                HavokEntity_ApplyPointImpulse(hit->targetBody, &impulse, &point);
            }
        }
        const Vec4* const at = reinterpret_cast<const Vec4*>(hit->hits->begin); // where, and the normal there
        entityStateAttack_ReactToHit(self, at, at + 1, hit->target, hit->reacts, hit->target, self->hitCallout,
                                               self->hitCalloutNoReact, hit->material);
        break;
    }
    case kObjMsgSceneActorHitInvulnerable:
    {
        const auto* const hit = static_cast<const SceneActorHitMessage*>(message);
        if (hit->attacker == body->entity)
            entityStateAttack_ReactToHit(self, nullptr, nullptr, hit->target, 0, hit->target, self->hitCallout,
                                                   self->hitCalloutNoReact, 0);
        break;
    }
    default:
        actorState_HandleMessage(object, message);
        break;
    }
}

// 0x82452CD0
const ObjectClass* EntityStateAttack_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateAttack_GetSize, entityStateAttack_Init,
                                                entityStateAttack_Destroy, entityStateAttack_HandleMessage, nullptr},
                                               entityStateAttack_Step,
                                               entityStateAttack_LateStep};
    return &objectClass;
}

// 0x82548628
int32_t actorBody_GetSizeIndex(const ActorBody* body)
{
    return body->sizeKind >= 1 && body->sizeKind <= 5 ? body->sizeKind - 1 : -1;
}

// 0x823A2B30
int32_t actorBody_FindDamageRowForSize(ActorBody* body, const char* name1, const char* name2, const char* name3,
                             const char* name4, const char* name5)
{
    const char* const names[5] = {name1, name2, name3, name4, name5};
    const int32_t kind = actorBody_GetSizeIndex(body);
    Entity* const entity = body->entity;
    const int32_t found = CollisionDamageTable_FindRow(&entity->world->collisionEffects, kind == -1 ? "" : names[kind]);
    return found == -1 ? Entity_GetDamageRow(entity, nullptr, nullptr, nullptr) : found;
}

// 0x824540C8. The Xbox gives its own 192 bytes.
void entityStateAttackVehicle_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateAttackVehicle);
    sizes->paramsSize = sizeof(EntityStateAttackVehicleParams);
}

// 0x82454150. A body of no kind reads before the params' five entries, as on the Xbox.
int32_t entityStateAttackVehicle_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateAttackVehicle*>(object);
    const auto* const own = static_cast<const EntityStateAttackVehicleParams*>(params);
    ActorBody* const body = self->body;
    const int32_t kind = actorBody_GetSizeIndex(body);
    if (body->physicsKind != 1)
        return 0;
    self->afterState = StateByName(own->afterState);
    self->isBreakable = own->isBreakable;
    self->turnsWhileHolding = own->turnsWhileHolding;
    const auto& entry = own->kinds[kind];
    self->breakRampTime = entry.breakRampTime;
    self->startBreakStrength = entry.startBreakStrength;
    self->breakStrength = entry.breakStrength;
    self->loopCue = own->loopCue;
    self->startCue = own->startCue;
    self->endCue = own->endCue;
    self->sendsRustBall = entry.sendsRustBall;
    if (self->sendsRustBall)
    {
        self->damageRow = CollisionDamageTable_FindRow(&body->entity->world->collisionEffects, entry.damageRow);
        self->damageInterval = entry.damageInterval;
    }
    SetFlag(body, kActorBodyFlagIsAttackingAttachAvatar);
    SetFlag(body, kActorBodyFlagIsAttachedToAttachAvatar);
    ++body->attackingCount;
    self->phase = 1;
    return 1;
}

// 0x82454280
void entityStateAttackVehicle_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateAttackVehicle*>(object);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    if (self->sendsRustBall && self->heldTo && self->rustBallSent)
        SendDetached(self, entity);
    body->mover->constraint.isDone = 1;
    ClearFlag(body, kActorBodyFlagIsAttackingAttachAvatar);
    ClearFlag(body, kActorBodyFlagIsAttachedToAttachAvatar);
    --body->attackingCount;
    body->mover->hasGoalRotation = 0;
    if (AudioEmitter_IsPlaying(&self->loopEmitter))
        AudioEmitter_Release(&self->loopEmitter, true, 0);
    if (self->endCue)
        World_PlayCue(entity->world, &self->endCue, &entity->position, nullptr, 1.0f);
}

// 0x82454730. Turns the body to the side of what it holds on to.
void entityStateAttackVehicle_TurnToHeldSide(EntityStateAttackVehicle* self)
{
    ActorBody* const body = self->body;
    ActorRigidMover* const turning = body->mover;
    const Vec4 point = GruntbotConstraint_GetWorldPoint(&turning->constraint);
    const Vec4& position = turning->constraint.heldEntity->position;
    const Vec4 toPoint{point.x - position.x, point.y - position.y, point.z - position.z, 0.0f};
    const Vec4 axis = Vec3_Normalize(Vec3_Cross(Vec4{0.0f, 1.0f, 0.0f, 0.0f}, toPoint));
    float facing[3];
    Entity_GetWorldAngles(body->entity, facing);
    float sine;
    float cosine;
    Math_SinCos(facing[1] * 0.5f, &sine, &cosine);
    turning->goalRotation = Vec4{axis.x * sine, axis.y * sine, axis.z * sine, cosine};
    turning->hasGoalRotation = 1;
}

// 0x824543A8
void entityStateAttackVehicle_LateStep(Object* object, ActorBody* body, Entity* entity, GameWorld* world)
{
    auto* const self = static_cast<EntityStateAttackVehicle*>(object);
    ActorRigidMover* const turning = body->mover;
    if (self->phase == 1)
    {
        self->heldTo = turning->followedEntity;
        if (!self->heldTo)
        {
            self->phase = 4;
            static_cast<ActorState*>(self->body->stateObject)->nextState = self->afterState;
            return;
        }
        const Vec4& position = self->heldTo->position;
        self->holdPoint = Vec4{position.x + turning->followPoint.x, position.y + turning->followPoint.y,
                           position.z + turning->followPoint.z, position.w + turning->followPoint.w};
        GruntbotConstraint_Attach(&turning->constraint, entity, entity, self->heldTo, &self->holdPoint, self->isBreakable,
                                           self->startBreakStrength, self->breakStrength, self->breakRampTime);
        if (self->sendsRustBall)
        {
            RustBallMessage message{};
            WorldMessage_Init(&message, kMsgBanjoAvatarRustBallAttached);
            message.ball = entity;
            message.damageInterval = self->damageInterval;
            message.damageRow = static_cast<float>(self->damageRow);
            Send(self->heldTo, &message);
            self->rustBallSent = 1;
        }
        if (self->startCue)
            World_PlayCue(world, &self->startCue, &entity->position, nullptr, 1.0f);
        if (self->loopCue && !AudioEmitter_IsPlaying(&self->loopEmitter))
            AudioEmitter_PlayCue(&world->audioWorkspace, &self->loopEmitter, &self->loopCue, entity, 4, nullptr, nullptr, 1.0f);
        self->phase = 2;
    }
    else if (self->phase == 2)
    {
        if (GruntbotConstraint_IsHolding(&turning->constraint))
        {
            if (self->turnsWhileHolding && !turning->constraint.needsRemake)
                entityStateAttackVehicle_TurnToHeldSide(self);
        }
        else if (!turning->constraint.needsRemake)
        {
            self->phase = 3;
        }
    }
    else if (self->phase == 3)
    {
        if (GruntbotConstraint_IsHolding(&turning->constraint))
        {
            self->phase = 2;
            return;
        }
        if (self->sendsRustBall && self->heldTo && self->rustBallSent)
            SendDetached(self, entity);
        turning->constraint.isDone = 1;
        self->phase = 4;
        static_cast<ActorState*>(self->body->stateObject)->nextState = self->afterState;
    }
}

// 0x82454640
void entityStateAttackVehicle_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntityStateAttackVehicle*>(object);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    const bool removed = type == kObjMsgSceneAvatarRemoved && self->heldTo &&
                         static_cast<const StateEntityMessage*>(message)->entity == self->heldTo;
    if (removed || type == kMsgBanjoAvatarRustBallShouldExplode)
    {
        if (self->sendsRustBall && self->heldTo && self->rustBallSent)
            SendDetached(self, self->body->entity);
        self->heldTo = nullptr;
        self->phase = 3;
    }
    actorState_HandleMessage(object, message);
}

// 0x824540E0
const ObjectClass* EntityStateAttackVehicle_GetClass()
{
    static const ActorPartClass objectClass = {
        {entityStateAttackVehicle_GetSize, entityStateAttackVehicle_Init, entityStateAttackVehicle_Destroy,
         entityStateAttackVehicle_HandleMessage, nullptr},
        ObjectClass_DoNothing,
        entityStateAttackVehicle_LateStep};
    return &objectClass;
}

// 0x825425F0
void Explosion_Init(Explosion* explosion, Entity* entity, float duration, float startRadius, float endRadius, float endStrength,
                          float startStrength, int32_t damageRow, uint32_t flags)
{
    explosion->duration = duration;
    explosion->startRadius = startRadius;
    explosion->endRadius = endRadius;
    explosion->reachOverride = nullptr;
    explosion->endStrength = endStrength;
    explosion->damageRow = damageRow;
    explosion->onReach = nullptr;
    explosion->startStrength = startStrength;
    explosion->queryFlags = 0;
    explosion->strengthShare = 1.0f;
    explosion->contactFlags = flags | 0x40000;
    InlineArray_Init(&explosion->reachedEntities, sizeof(IgnoredEntity), 0, 0);
    InlineArray_Init(&explosion->unk64, sizeof(IgnoredEntity), 0, 0);
    InlineArray_Init(&explosion->reachedBlocks, sizeof(void*), 0, 0);
    explosion->owner = entity;
    explosion->isRunning = 0;
}

// 0x823A5E70. Entity_RemoveFromPhysicalList undone.
bool Entity_ReturnToPhysicalList(Entity* entity, int32_t unk)
{
    entity->queryMask = unk;
    if (entity->queriesOffCount)
    {
        --entity->queriesOffCount;
        --entity->keyframedCount;
    }
    ++entity->collidesCount;
    entity->queryMask = 2;
    TargetBox* const box = entity->targetBox;
    if (box && entity->physicalBoxRemovedCount)
    {
        if (--entity->visibleBoxRemovedCount)
            TargetBox_RaiseRemovedCount(box);
        else
            --box->removedCount;
    }
    return true;
}

// 0x8245EC40. The Xbox gives its own 272 bytes.
void entityStateExplode_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateExplode);
    sizes->paramsSize = sizeof(EntityStateExplodeParams);
}

// 0x8245ECC8. A body of no kind reads before the params' five entries, as on the Xbox.
int32_t entityStateExplode_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateExplode*>(object);
    const auto* const own = static_cast<const EntityStateExplodeParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    const int32_t kind = actorBody_GetSizeIndex(body);
    float radius = entity->modelScale * entity->capsuleRadius * entity->scaleZ;
    const int32_t name = actorBody_FindDamageRowForSize(body, own->kinds[0].damageRow, own->kinds[1].damageRow, own->kinds[2].damageRow,
                                              own->kinds[3].damageRow, own->kinds[4].damageRow);
    if (!own->kinds[(kind + 1) % 4].damageRow[0])
        radius *= 2.0f;
    const auto& entry = own->kinds[kind];
    Explosion_Init(&self->explosion, entity, entry.duration, radius, entry.extraRadius + radius, entry.endStrength, entry.startStrength,
                         name, 0x90);
    if (entity->collidesCount)
    {
        Entity_RemoveFromPhysicalList(entity, true);
        self->isOutOfPhysics = 1;
    }
    Entity_RemoveFromVisibleList(entity);
    if (entity->buggy)
        Entity_RemoveWithChildren(entity->buggy, 0);
    Entity_RunCallouts(entity, kCalloutExplode, nullptr);
    SetFlag(body, kActorBodyFlagIsDying);
    return 1;
}

// 0x8245EE08
void entityStateExplode_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateExplode*>(object);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    InlineArray_Free(&self->explosion.reachedEntities);
    InlineArray_Free(&self->explosion.unk64);
    InlineArray_Free(&self->explosion.reachedBlocks);
    if (self->isOutOfPhysics == 1)
        Entity_ReturnToPhysicalList(entity, entity->savedQueryMask);
    Entity_ReturnToVisibleList(entity);
    ClearFlag(body, kActorBodyFlagIsDying);
}

// 0x8245EE70
void entityStateExplode_LateStep(Object* object, ActorBody*, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityStateExplode*>(object);
    Explosion* const explosion = &self->explosion;
    if (!explosion->isRunning)
    {
        explosion->timeLeft = explosion->duration;
        explosion->isRunning = 1;
        explosion->position = entity->position;
        explosion->reachedBlocks.end = explosion->reachedBlocks.data;
        explosion->reachedBlocks.count = 0;
        Explosion_Step(explosion);
    }
    if (!explosion->isRunning || Explosion_Step(explosion))
        Entity_RemoveWithChildren(entity, 0);
}

// 0x8245EC58
const ObjectClass* EntityStateExplode_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateExplode_GetSize, entityStateExplode_Init,
                                                entityStateExplode_Destroy, actorState_HandleMessage, nullptr},
                                               actorState_Step,
                                               entityStateExplode_LateStep};
    return &objectClass;
}
