#include "game/state_anim2.h"

#include <algorithm>
#include <cmath>

#include "game/actor_mind.h"
#include "game/entity_math.h"
#include "game/level_script.h"

using namespace actor_state;

namespace
{
constexpr int32_t kStateDrop = 43;
constexpr int32_t kStateLedgeGrab = 92;

struct EntityStateAnim2Stand : ActorState
{
    int32_t afterState;        // 0x60, the state after it
    int32_t deadState;         // 0x64, the one after it once the body's health has run out
    int32_t activeFlag;        // 0x68, the flag set while it lasts
    float breakOutTime;        // 0x6C, the stick breaks out of it from this time on
    float loopTime;            // 0x70, how long a looping animation still plays, 0 for no end
    uint8_t playsSound;        // 0x74, set while its sound plays
    uint8_t stickPicksState;   // 0x75, set, the stick picks the body's own state over afterState
    uint8_t facesTarget;       // 0x76, set, it turns to whoever its mind is after
    uint8_t stickMoves;        // 0x77, set, the stick moves it
    uint8_t ignoresRootMotion; // 0x78, set, its root doesn't move it
    uint8_t holdsRotation;     // 0x79, set, its body holds the rotation rootRotation
    uint8_t collisionsQuiet;   // 0x7A, set while its impacts are quiet
    uint8_t unk7B;
    uint8_t keepsVelocity;       // 0x7C, set, it keeps its velocity
    uint8_t tiltsWithGround;     // 0x7D, set, it tilts with the ground
    uint8_t resumesCarried;      // 0x7E, set, what it carries starts over or goes on as it ends
    uint8_t resumesCarriedAtEnd; // 0x7F, what resumesCarried becomes
    uint8_t animationEventEnded; // 0x80, set once an event of type 1 ends
    uint8_t endsOnOthersCarry;   // 0x81, set, another taking up a carry ends it
    uint8_t hasNoGravity;        // 0x82, set, it stands still without gravity
    uint8_t endsOnStickRelease;  // 0x83, set, letting the stick go ends it
    float gravityScaleBefore;    // 0x84, the body's gravityScale from before
    StateFlagButtons flagPressState; // 0x88
    StateButtons boltHeadState;      // 0x94
    StateCallout waterState;         // 0x9C
    StateButtons pressState;         // 0xA8
    int32_t slideState;              // 0xB0, the state it slides with
    int32_t fallState;               // 0xB4, the one it falls with
    StateInteractions interactions;  // 0xB8
    int32_t touchedState;            // 0xE4
    int32_t grabsLedges;             // 0xE8, set, it can grab ledges
    Vec4 rootPosition;               // 0xF0, where its root has got to
    Vec4 rootRotation;               // 0x100, and its rotation
};
struct EntityStateAnim2StandParams : ActorStateParams
{
    char afterState[0x40];       // 0xA8
    uint32_t stickPicksState;    // 0xE8
    char deadState[0x40];        // 0xEC
    char activeFlag[0x40];       // 0x12C
    float breakOutTime;          // 0x16C
    float accelerationScale;     // 0x170, how much its acceleration is scaled
    uint8_t tiltsWithGround;     // 0x174
    uint8_t keepsVelocity;       // 0x175
    uint8_t facesTarget;         // 0x176
    uint8_t stickMoves;          // 0x177
    uint8_t ignoresRootMotion;   // 0x178
    uint8_t grabsLedges;         // 0x179
    uint8_t resumesCarried;      // 0x17A
    uint8_t resumesCarriedAtEnd; // 0x17B
    uint8_t stopsCarried;        // 0x17C
    uint8_t endsOnOthersCarry;   // 0x17D
    uint8_t hasNoGravity;        // 0x17E
    uint8_t endsOnStickRelease;  // 0x17F
    uint8_t holdsRotation;       // 0x180
    uint8_t unk181[3];
    float loopTime;                        // 0x184
    AssetId soundCue;                      // 0x188, a sound cue
    StateFlagButtonsParams flagPressState; // 0x18C
    char boltHeadState[0x40];              // 0x210
    uint32_t boltHeadButtons;              // 0x250
    char pressState[0x40];                 // 0x254
    uint32_t pressButtons;                 // 0x294
    char slideState[0x40];                 // 0x298
    char fallState[0x40];                  // 0x2D8
    StateCalloutParams waterState;         // 0x318
    uint8_t unk39C[0x48];
    StateInteractionsParams interactions; // 0x3E4
    uint8_t unk4F0[4];
    char touchedState[0x40]; // 0x4F4
};
static_assert(sizeof(EntityStateAnim2StandParams) == 0x534);

struct EntityStateAnim2TreadWater : ActorState
{
    int32_t afterState;        // 0x60, the state after it
    int32_t breakOutState;     // 0x64, the one the stick breaks out to
    int32_t turnState;         // 0x68, and that when it isn't facing the way it's going yet
    int32_t boostState;        // 0x6C, the one its asset's buttons go to
    int32_t activeFlag;        // 0x70, the flag set while it lasts
    int32_t holdsCarried;      // 0x74, set, it holds what it carries
    int32_t endsOnOthersCarry; // 0x78, set, another taking up a carry ends it
    float breakOutTime;        // 0x7C, the stick breaks out of it from this time on
    float turnTime;            // 0x80, and the body's isTilted is cleared at this one
    int32_t hasSteering;       // 0x84, set, steering steers it
    StickSteering steering;          // 0x88
    SteeredSpeed steeredSpeed;       // 0xC0
    StateFlagButtons flagPressState; // 0xC8
    StateOnFloor onFloorState;     // 0xD4
    StateButtons leaveWaterState;    // 0xE0
    StateButtons pressState;         // 0xE8
    StateInteractions interactions;  // 0xF0
    float yaw;                       // 0x11C, the yaw it turns to
    float gravityScaleBefore;        // 0x120, the body's gravityScale and medium from before
    int32_t mediumBefore;            // 0x124
};
struct EntityStateAnim2TreadWaterParams : ActorStateParams
{
    char afterState[0x40];    // 0xA8
    char breakOutState[0x40]; // 0xE8
    char turnState[0x40];     // 0x128
    char boostState[0x40];    // 0x168
    char activeFlag[0x40];    // 0x1A8
    float gravityScale;       // 0x1E8, the gravity's scale
    float bodyHeight;         // 0x1EC, how high its body goes
    float turnScale;          // 0x1F0, how much its turning is scaled
    float breakOutTime;       // 0x1F4
    float turnTime;           // 0x1F8
    int32_t stepsUp;                       // 0x1FC, set, it steps up
    int32_t holdsCarried;                  // 0x200
    int32_t stopsCarried;                  // 0x204, set, what it carries starts over
    int32_t endsOnOthersCarry;             // 0x208
    int32_t liesDown;                      // 0x20C, set, its body lies down
    AssetId steering;                      // 0x210
    StateFlagButtonsParams flagPressState; // 0x214
    char onFloorState[0x40];              // 0x298
    int32_t onFloorIgnoresMovable;        // 0x2D8
    int32_t onFloorIgnoresTarget;         // 0x2DC
    char leaveWaterState[0x40];            // 0x2E0
    uint32_t leaveWaterButtons;            // 0x320
    char pressState[0x40];                 // 0x324
    uint32_t pressButtons;                 // 0x364
    StateInteractionsParams interactions;  // 0x368
    uint8_t unk474[4];
};
static_assert(sizeof(EntityStateAnim2TreadWaterParams) == 0x478);
} // namespace

// 0x821E8C10
bool actorState_ChangeOverDrop(ActorState* state, const int32_t* next, const WorldPad* pad, int32_t keepGoing,
                                float scale)
{
    ActorBody* const body = state->body;
    if (!*next || !actorBody_IsOverDrop(body, scale))
        return false;
    if (keepGoing)
    {
        float stick[2];
        Entity_GetStick(body->entity, pad, stick, 0);
        if (std::sqrt(stick[0] * stick[0] + stick[1] * stick[1]) > 0.60000002f)
        {
            body->abilityDelays[1] = 0.30000001f;
            body->timersRun = 1;
        }
    }
    state->nextState = *next;
    return true;
}

// 0x82450FB0. The Xbox gives its own 272 bytes.
void entityStateAnim2Stand_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateAnim2Stand);
    sizes->paramsSize = sizeof(EntityStateAnim2StandParams);
}

// 0x82450FC8
int32_t entityStateAnim2Stand_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateAnim2Stand*>(object);
    const auto* const own = static_cast<const EntityStateAnim2StandParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    self->afterState = StateByName(own->afterState);
    self->stickPicksState = static_cast<uint8_t>(own->stickPicksState);
    self->deadState = StateByName(own->deadState);
    self->facesTarget = own->facesTarget;
    self->stickMoves = own->stickMoves;
    self->ignoresRootMotion = own->ignoresRootMotion;
    if (self->ignoresRootMotion)
        body->ignoresRootMotion = 1;
    self->holdsRotation = own->holdsRotation;
    self->breakOutTime = own->breakOutTime;
    self->keepsVelocity = own->keepsVelocity;
    self->tiltsWithGround = own->tiltsWithGround;
    self->resumesCarried = own->resumesCarried;
    self->resumesCarriedAtEnd = own->resumesCarriedAtEnd;
    self->endsOnOthersCarry = own->endsOnOthersCarry;
    self->hasNoGravity = own->hasNoGravity;
    self->endsOnStickRelease = own->endsOnStickRelease;
    self->collisionsQuiet = 0;
    if (own->stopsCarried)
        actorBody_StopBuddy(body);
    StateFlagButtons_ReadParams(&self->flagPressState, &own->flagPressState);
    self->boltHeadState = {StateByName(own->boltHeadState), own->boltHeadButtons};
    StateCallout_ReadParams(&self->waterState, &own->waterState);
    self->pressState = {StateByName(own->pressState), own->pressButtons};
    self->slideState = StateByName(own->slideState);
    self->fallState = StateByName(own->fallState);
    StateInteractions_ReadParams(&self->interactions, &own->interactions);
    self->touchedState = StateByName(own->touchedState);
    if (own->grabsLedges)
        self->grabsLedges = body->states.states && actorBody_FindState(&body->states, kStateLedgeGrab) != nullptr;
    self->activeFlag = FlagByName(own->activeFlag);
    PushAcceleration(body, own->accelerationScale);

    self->gravityScaleBefore = body->gravityScale;
    if (self->hasNoGravity)
    {
        Vec4 velocity = entity->velocity;
        velocity.y = 0.0f;
        Actor_SetVelocity(body, &velocity, false);
        body->gravityScale = 0.0f;
    }
    if (own->loopTime > 0.0f)
    {
        SetFlag(body, kActorBodyFlagIntoStandTimedLoopAnim);
        self->loopTime = own->loopTime;
    }
    if (own->soundCue)
    {
        self->playsSound = 1;
        avatar_PlaySlotSound(entity, 4, &own->soundCue, nullptr, nullptr, 0);
    }
    if (self->breakOutTime > 0.0f)
        SetFlag(body, kActorBodyFlagIgnorePathFinding);
    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    SetFlag(body, kActorBodyFlagIntoStand);
    body->leftStickByCamera = 1;
    body->rightStickByCamera = 0;
    PutStepAssist(body);
    if (body->physicsKind == 1)
    {
        self->rootPosition = entity->position;
        self->rootRotation = actorBody_GetRotationOnGround(body, nullptr);
        self->collisionsQuiet = QuietCollisions(body);
    }
    return 1;
}

// 0x824514C8
void entityStateAnim2Stand_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateAnim2Stand*>(object);
    ActorBody* const body = self->body;
    if (self->resumesCarried)
    {
        if (self->animationEventEnded)
            actorBody_StopBuddy(body);
        else
            actorBody_RestartBuddy(body);
    }
    if (self->ignoresRootMotion)
        body->ignoresRootMotion = 0;
    if (self->activeFlag)
        ClearFlag(body, self->activeFlag);
    ClearFlag(body, kActorBodyFlagIgnorePathFinding);
    ClearFlag(body, kActorBodyFlagIntoStand);
    ClearFlag(body, kActorBodyFlagIntoStandCanBreakOut);
    ClearFlag(body, kActorBodyFlagIntoStandTimedLoopAnim);
    ClearFlag(body, kActorBodyFlagIsStanding);
    ClearFlag(body, kActorBodyFlagIsWaterBased);
    if (self->playsSound)
        AudioEmitter_Release(&body->entity->soundSlots[4].handle, true, 0);
    PopAcceleration(body);
    body->gravityScale = self->gravityScaleBefore;
    ClearStepAssist(body);
    if (body->physicsKind == 1)
    {
        ReleaseRotation(body);
        if (self->collisionsQuiet)
            RestoreCollisions(body);
    }
}

// 0x824522D8. Picks the state after it: its own, else the body's for the stick.
void entityStateAnim2Stand_PickNextState(EntityStateAnim2Stand* self, const WorldPad* pad)
{
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    self->resumesCarried = self->resumesCarriedAtEnd;
    if (self->deadState && body->health == 0.0f && body->maxHealth != 0.0f)
    {
        self->nextState = self->deadState;
        return;
    }
    const bool stickIdle = StickIdle(pad, entity);
    if (self->afterState && !(self->stickPicksState && (!stickIdle || actorState_GetStandState(body) == kStateDrop)))
    {
        self->nextState = self->afterState;
        return;
    }
    if (!stickIdle)
    {
        entity->usesFirstMixFlag = 1;
        self->nextState = actorState_GetWalkState(body);
        return;
    }
    if (body->awaitsSafeChange)
    {
        SetFlag(body, kActorBodyFlagIsStanding);
        return;
    }
    ClearFlag(body, kActorBodyFlagIsStanding);
    self->nextState = actorState_GetStandState(body);
}

// 0x82451680
void entityStateAnim2Stand_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateAnim2Stand*>(object);
    self->runTime += entity->frameTime;
    if (self->stickMoves)
    {
        actorBody_MoveByStick(body, pad, 1.0f, self->tiltsWithGround, 0, 1, 1, 0.0f, 0);
        const float speed = std::max(LengthXZ(body->entity->velocity), TopSpeed(body) * 0.5f);
        float length;
        if (actorBody_GetAnimDurationForSpeed(body, speed, &length))
            Actor_SetAnimSlotDuration(entity, 0, length);
    }
    else
    {
        const Entity* const after = self->facesTarget && entity->mind ? entity->mind->focusEntity : nullptr;
        if (after)
        {
            float angles[3] = {0.0f, 0.0f, 0.0f};
            Vector3_ToYaw(&angles[1], Vec4{after->position.x - entity->position.x, after->position.y - entity->position.y,
                                           after->position.z - entity->position.z, 0.0f});
            Entity_SetWantedAngles(body->entity, angles);
        }
        else
        {
            actorBody_StandUpright(body);
        }
        if (self->tiltsWithGround)
            actorBody_TiltWithGround(body);
    }
    if (self->keepsVelocity)
        Vector3_Store(body->targetVelocity, body->entity->velocity);

    if (actorState_ChangeOnTouchingVehicle(self, &self->touchedState) || actorState_UpdateInteractions(entity, self, pad, &self->interactions) ||
        actorState_ChangeOnEnteringWater(self, &self->waterState) ||
        actorState_ChangeOnSliding(self, &self->slideState, StickIdle(pad, entity)))
        return;

    bool finished;
    const Animation* const animation = PrimaryAnimation(entity);
    if (animation && AnimClip_GetWrapMode(&animation->clip))
    {
        finished = Animation_IsFinished(animation);
    }
    else if (entity->animSlots)
    {
        finished = false;
        if (self->loopTime != 0.0f)
        {
            self->loopTime = std::max(self->loopTime - body->entity->frameTime, 0.0f);
            finished = self->loopTime == 0.0f;
        }
    }
    else
    {
        self->loopTime -= entity->frameTime;
        finished = self->loopTime < 0.0f;
    }
    if (actorState_ChangeOnRecentPress(self, pad, &self->pressState, 0, 1))
        return;
    int32_t found = 0;
    if (actorState_ChangeOnBoltHeadPress(self, pad, &self->boltHeadState, &found) ||
        (!found && actorState_ChangeOnPressUnlessFlagged(self, pad, &self->flagPressState)) ||
        actorState_ChangeOverDrop(self, &self->fallState, pad, self->stickMoves, 1.0f))
        return;

    bool breaksOut = false;
    if (Actor_GetPrimaryAnimTime(entity) >= self->breakOutTime)
    {
        ClearFlag(body, kActorBodyFlagIgnorePathFinding);
        SetFlag(body, kActorBodyFlagIntoStandCanBreakOut);
        breaksOut = !StickIdle(pad, entity);
    }
    if (breaksOut || finished || (self->endsOnStickRelease && StickIdle(pad, entity)))
        entityStateAnim2Stand_PickNextState(self, pad);
}

// 0x82451B40
void entityStateAnim2Stand_LateStep(Object* object, ActorBody* body, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityStateAnim2Stand*>(object);
    if (StepFlip(self, &self->interactions) || (self->grabsLedges && actorState_ChangeOnReachingLedge(self)) || body->physicsKind != 1)
        return;

    self->rootRotation = actorBody_GetRotationOnGround(body, nullptr);
    float turned[3];
    if (Entity_GetRootTurn(entity, turned))
    {
        float angles[3];
        QuaternionToAngles(self->rootRotation, angles);
        for (int i = 0; i < 3; ++i)
            angles[i] += turned[i];
        self->rootRotation = Quat_Normalize(Quat_FromEuler(angles));
    }
    Vec4 moved;
    if (Entity_GetRootTranslation(entity, &moved))
        self->rootPosition = Vec4{self->rootPosition.x + moved.x, self->rootPosition.y + moved.y, self->rootPosition.z + moved.z,
                           self->rootPosition.w + moved.w};
    if (self->holdsRotation)
    {
        HoldRotation(body, self->rootRotation);
    }
    else if (body->mover)
    {
        body->mover->hasGoalRotation = 0;
        body->mover->hasGoalPosition = 0;
    }
}

// 0x82452228
void entityStateAnim2Stand_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntityStateAnim2Stand*>(object);
    if (self->endsOnOthersCarry && IsOthersCarry(self->body, message))
        self->nextState = actorState_GetStandState(self->body);
    if (IsAnimationEvent(message))
    {
        const auto* const event = static_cast<const StateAnimationEventMessage*>(message);
        if (event->event->type == 1 && event->phase == 1)
            self->animationEventEnded = 1;
    }
    actorState_HandleMessage(object, message);
}

// 0x822301A0
const ObjectClass* EntityStateAnim2Stand_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateAnim2Stand_GetSize, entityStateAnim2Stand_Init,
                                                entityStateAnim2Stand_Destroy, entityStateAnim2Stand_HandleMessage,
                                                nullptr},
                                               entityStateAnim2Stand_Step,
                                               entityStateAnim2Stand_LateStep};
    return &objectClass;
}

// 0x82452450. The Xbox gives its own 296 bytes.
void entityStateAnim2TreadWater_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateAnim2TreadWater);
    sizes->paramsSize = sizeof(EntityStateAnim2TreadWaterParams);
}

// 0x824524D8
int32_t entityStateAnim2TreadWater_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateAnim2TreadWater*>(object);
    const auto* const own = static_cast<const EntityStateAnim2TreadWaterParams*>(params);
    ActorBody* const body = self->body;
    self->afterState = StateByName(own->afterState);
    self->breakOutState = StateByName(own->breakOutState);
    self->turnState = StateByName(own->turnState);
    self->boostState = StateByName(own->boostState);
    self->breakOutTime = own->breakOutTime;
    self->turnTime = own->turnTime;
    self->hasSteering = StickSteering_LoadAsset(&self->steering, &own->steering);
    SteeredSpeed_Init(&self->steeredSpeed, body);
    StateFlagButtons_ReadParams(&self->flagPressState, &own->flagPressState);
    self->onFloorState = {StateByName(own->onFloorState), own->onFloorIgnoresMovable, own->onFloorIgnoresTarget};
    self->leaveWaterState = {StateByName(own->leaveWaterState), own->leaveWaterButtons};
    self->pressState = {StateByName(own->pressState), own->pressButtons};
    StateInteractions_ReadParams(&self->interactions, &own->interactions);
    self->activeFlag = FlagByName(own->activeFlag);
    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    if (own->stopsCarried)
        actorBody_StopBuddy(body);
    self->endsOnOthersCarry = own->endsOnOthersCarry;
    self->holdsCarried = own->holdsCarried;
    if (self->holdsCarried)
        HoldCarried(body);
    SetFlag(body, kActorBodyFlagIntoStand);
    SetFlag(body, kActorBodyFlagIsWaterBased);
    body->rightStickByCamera = 0;
    body->leftStickByCamera = self->hasSteering == 0;
    PushTurnRecords(body);
    actorBody_ScaleTurnRecords(body, own->turnScale);
    if (ActorCapsule* const physics = body->capsule)
    {
        if (own->liesDown)
            physics->targetTurn = Vec4{0.70710701f, 0.0f, 0.0f, 0.70710701f};
        physics->targetOffset = Vec4{0.0f, own->bodyHeight, 0.0f, 0.0f};
        if (own->stepsUp)
            physics->flags |= 0x80u;
        else
            physics->flags &= ~0x80u;
    }
    float angles[3];
    Entity_GetWorldAngles(body->entity, angles);
    self->yaw = angles[1];
    self->gravityScaleBefore = body->gravityScale;
    body->gravityScale = own->gravityScale;
    self->mediumBefore = body->medium;
    body->medium = 1;
    return 1;
}

// 0x824528A8
void entityStateAnim2TreadWater_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateAnim2TreadWater*>(object);
    ActorBody* const body = self->body;
    if (self->holdsCarried)
        ReleaseCarried(body);
    if (self->activeFlag)
        ClearFlag(body, self->activeFlag);
    ClearFlag(body, kActorBodyFlagIsWaterBased);
    ClearFlag(body, kActorBodyFlagIntoStand);
    PopTurnRecords(body);
    body->gravityScale = self->gravityScaleBefore;
    body->medium = self->mediumBefore;
    if (ActorCapsule* const physics = body->capsule)
    {
        physics->targetTurn = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
        physics->targetOffset = Vec4{};
    }
    ClearStepAssist(body);
}

// 0x82452988
void entityStateAnim2TreadWater_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*,
                                      WorldPad* pad)
{
    auto* const self = static_cast<EntityStateAnim2TreadWater*>(object);
    self->runTime += entity->frameTime;
    float offBy = 0.0f;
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
        offBy = actorBody_TurnWithStick(body, entity, pad, 0, &self->yaw);
    }
    if (actorState_UpdateInteractions(entity, self, pad, &self->interactions) ||
        (self->onFloorState.state && actorState_ChangeOnDryFloor(self, &self->onFloorState)) ||
        actorState_ChangeOnPressToLeaveWater(self, pad, &self->leaveWaterState) || actorState_ChangeOnPressOrCeilingHit(self, pad, &self->pressState) ||
        actorState_ChangeOnPressUnlessFlagged(self, pad, &self->flagPressState))
        return;
    if (self->steering.boostButtons && self->boostState && (Sample(pad).buttons & self->steering.boostButtons))
    {
        self->nextState = self->boostState;
        return;
    }
    const float time = Actor_GetPrimaryAnimTime(entity);
    if (PrimaryCrossed(entity, self->turnTime))
        body->isTilted = 0;
    if (self->turnState && time >= self->turnTime && std::fabs(offBy) > 0.52359879f)
    {
        self->nextState = self->turnState;
        return;
    }
    if (time >= self->breakOutTime && !StickIdle(pad, entity))
    {
        self->nextState = self->breakOutState ? self->breakOutState : self->afterState;
        return;
    }
    const Animation* const animation = PrimaryAnimation(entity);
    if (!animation || Animation_IsFinished(animation))
        self->nextState = self->afterState;
}

// 0x82452C10
void entityStateAnim2TreadWater_LateStep(Object* object, ActorBody*, Entity*, GameWorld*)
{
    auto* const self = static_cast<EntityStateAnim2TreadWater*>(object);
    StepFlip(self, &self->interactions);
}

// 0x82452C38
void entityStateAnim2TreadWater_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntityStateAnim2TreadWater*>(object);
    if (self->endsOnOthersCarry && IsOthersCarry(self->body, message))
        self->nextState = actorState_GetStandState(self->body);
    actorState_HandleMessage(object, message);
}

// 0x82452468
const ObjectClass* EntityStateAnim2TreadWater_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateAnim2TreadWater_GetSize, entityStateAnim2TreadWater_Init,
                                                entityStateAnim2TreadWater_Destroy,
                                                entityStateAnim2TreadWater_HandleMessage, nullptr},
                                               entityStateAnim2TreadWater_Step,
                                               entityStateAnim2TreadWater_LateStep};
    return &objectClass;
}
