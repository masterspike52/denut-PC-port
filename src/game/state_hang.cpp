#include "game/state_hang.h"

#include <algorithm>
#include <cmath>

#include "core/frame_timer.h"
#include "core/string_util.h"
#include "game/actor_body_carry.h"
#include "game/actor_mind.h"
#include "game/avatar_callouts.h"
#include "game/body_actions.h"
#include "game/engine.h"
#include "game/game_mode.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/profiles.h"
#include "game/script_conditions.h"
#include "game/state_attack.h"
#include "game/state_common.h"
#include "game/state_util.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"

using namespace actor_state;

namespace
{
constexpr float kDegrees = 0.017453292f;

struct EntityStateLedgeGrab : ActorState
{
    int32_t phase;       // 0x60, 1 as it grabs, 2 hanging
    int32_t dropState;   // 0x64, the state as it drops
    float stickAwayTime; // 0x68, how long the stick has pointed away from the ledge
    float hangDistance;  // 0x6C, how far off the ledge it hangs
    float hangHeight;    // 0x70, and how far up
    float bodyBack;      // 0x74, how far back its body goes
    float bodyUp;        // 0x78, and how far up
    float reachPart;     // 0x7C, the part of its animation it takes to get there
    float stickDelay;    // 0x80, how far into its animation the stick counts
    const EntityAnimEntry* grabAnimation; // 0x84
    const EntityAnimEntry* hangAnimation; // 0x88
    void* ledgeBody;                      // 0x8C, the ledge's hkpRigidBody
    void* ledgeOwner;                     // 0x90, its owner
    uint8_t unk94[0xC];
    Vec4 localPoint;            // 0xA0, the point it holds in that body's space
    Vec4 localNormal;           // 0xB0, the normal there
    Vec4 localEdge;             // 0xC0, another direction that's to stay level
    Vec4 worldPoint;            // 0xD0, that point in the world
    Vec4 worldNormal;           // 0xE0, and the normal
    float maxLedgeSpeedSquared; // 0xF0, the fastest that point may go, squared, 0 for any
    uint8_t unkF4[0xC];
    Vec4 startPosition;    // 0x100, where it was
    float startAngles[3]; // 0x110, its angles there
    float reachTime;      // 0x11C, how long it takes to get to the ledge
    StateButtons climbState;        // 0x120, the climb
    StateCallout waterState;        // 0x128
    StateInteractions interactions; // 0x134
    uint32_t dropButtons;           // 0x160, the buttons to drop with
};
struct EntityStateLedgeGrabParams : ActorStateParams
{
    char dropState[0x40];                 // 0xA8
    char grabAnimation[0x40];             // 0xE8
    char hangAnimation[0x40];             // 0x128
    float hangDistance;                   // 0x168
    float hangHeight;                     // 0x16C
    float bodyBack;                       // 0x170
    float bodyUp;                         // 0x174
    float reachPart;                      // 0x178
    float stickDelay;                     // 0x17C
    float maxLedgeSpeed;                  // 0x180
    char climbState[0x40];                // 0x184
    uint32_t climbButtons;                // 0x1C4
    StateCalloutParams waterState;        // 0x1C8
    StateInteractionsParams interactions; // 0x24C
    uint8_t unk358[4];
    uint32_t dropButtons; // 0x35C
};
static_assert(sizeof(EntityStateLedgeGrabParams) == 0x360);
} // namespace

// 0x8253FF58
bool entityStateLedgeGrab_util(const ActorState* state, const WorldPad* pad, const StateButtons* record)
{
    constexpr float kRecent = 0.15000001f;
    const uint32_t buttons = record->buttons;
    Entity* const entity = state->body->entity;
    if (!(Pressed(pad, entity) & buttons))
    {
        const EntityAC8* const body = entity->body;
        if (body->noInputThisStep || body->noInputCount || body->noInputTime > 0.0f)
            return false;
        const uint32_t allowed = buttons & ~entity->blockedButtons;
        bool recent = false;
        for (uint32_t i = 0; i < 32 && !recent; ++i)
            recent = (allowed & (1u << i)) && entity->buttonTimes[i] <= kRecent;
        if (!recent)
            return false;
    }
    for (uint32_t i = 0; i < 32; ++i)
    {
        if (buttons & (1u << i))
            entity->buttonTimes[i] = 5.0f;
    }
    return true;
}

// 0x82469AE8. The Xbox gives its own 368 bytes.
void entityStateLedgeGrab_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateLedgeGrab);
    sizes->paramsSize = sizeof(EntityStateLedgeGrabParams);
}

// 0x8246A030
void entityStateLedgeGrab_SetPhase(ActorState* state, EntityAC8* body, int32_t phase)
{
    auto* const self = static_cast<EntityStateLedgeGrab*>(state);
    self->phase = phase;
    if (phase == 1)
    {
        const Vec4 still{};
        Actor_SetVelocity(body, &still, false);
        SetTarget(body, still);
        if (self->grabAnimation)
            Common_util_821C5848(body->entity, self->grabAnimation);
        const Vec4 place{0.0f, self->bodyUp, -self->bodyBack, 0.0f};
        body->capsule->targetOffset = place;
        body->capsule->offset = place;
        Common_util_82223698(body->entity, 191, nullptr);
    }
    else if (phase == 2 && self->hangAnimation)
    {
        Common_util_821C5848(body->entity, self->hangAnimation);
    }
}

// 0x82469B70
int32_t entityStateLedgeGrab_Init(Object* object, const ObjCreateParams* params)
{
    constexpr float kUsualTime = 0.2f;
    auto* const self = static_cast<EntityStateLedgeGrab*>(object);
    const auto* const own = static_cast<const EntityStateLedgeGrabParams*>(params);
    EntityAC8* const body = self->body;
    Entity* const entity = body->entity;
    self->dropState = StateByName(own->dropState);
    self->grabAnimation = FindAnimation(body, own->grabAnimation);
    self->hangAnimation = FindAnimation(body, own->hangAnimation);
    self->hangDistance = own->hangDistance;
    self->hangHeight = own->hangHeight;
    self->bodyBack = own->bodyBack;
    self->bodyUp = own->bodyUp;
    self->reachPart = own->reachPart;
    self->stickDelay = own->stickDelay;
    self->maxLedgeSpeedSquared = own->maxLedgeSpeed * own->maxLedgeSpeed;
    self->dropButtons = own->dropButtons;
    self->climbState = {StateByName(own->climbState), own->climbButtons};
    Common_util_8253FED8(&self->waterState, &own->waterState);
    Common_util_821D3438(&self->interactions, &own->interactions);
    SetFlag(body, kActorBodyFlagIsGrabbingLedge);
    body->isUnpushed = 1;
    body->leftStickByCamera = 1;
    body->rightStickByCamera = 0;
    const bool found = body->ledgeFound != 0;
    if (found)
    {
        self->localPoint = body->ledgePoint;
        self->localNormal = body->ledgeNormal;
        self->localEdge = body->ledgeEdge;
        self->ledgeBody = body->ledgeBody;
    }
    self->startPosition = entity->position;
    Common_util_82217FD0(entity, self->startAngles);
    self->reachTime = self->grabAnimation ? self->grabAnimation->playFadeTime : kUsualTime;
    entity->wantedPosition = entity->position;
    const Vec4 still{};
    Actor_SetVelocity(body, &still, false);
    SetTarget(body, still);
    if (found)
    {
        self->ledgeOwner = HavokEntity_UserData(self->ledgeBody);
        entityStateLedgeGrab_SetPhase(self, body, 1);
        self->reachTime = self->reachPart * GetF32_8_wrapper_wrapper(entity, 0);
    }
    return 1;
}

// 0x82469DF8
void entityStateLedgeGrab_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateLedgeGrab*>(object);
    EntityAC8* const body = self->body;
    self->phase = 0;
    body->ledgeFound = 0;
    if (body->capsule)
    {
        body->capsule->targetOffset = Vec4{};
        body->capsule->offset = Vec4{};
    }
    body->isUnpushed = 0;
    ClearFlag(body, kActorBodyFlagIsGrabbingLedge);
}

// 0x8246A550. Has it climb or drop as its pad asks; whether it did.
bool entityStateLedgeGrab_Slot5_helper(ActorState* state, Entity* entity, EntityAC8* body, WorldPad* pad)
{
    constexpr float kNoGrab = 0.30000001f; // how long it can't grab again
    constexpr float kAwayTime = 0.25f;
    auto* const self = static_cast<EntityStateLedgeGrab*>(state);
    if (!IsLocal(entity))
        return false;
    const auto leave = [&](int32_t next)
    {
        body->timersRun = 1;
        body->abilityDelays[1] = kNoGrab;
        self->nextState = next;
        return true;
    };
    if (entity->carriedBody == self->ledgeBody)
        return leave(self->dropState);
    if (entityStateLedgeGrab_util(self, pad, &self->climbState))
    {
        const Vec4& normal = self->worldNormal;
        if (StickIdle(pad, entity) && (normal.x != 0.0f || normal.y != 0.0f || normal.z != 0.0f))
        {
            const float in = -(body->entity->modelScale * body->radius * body->entity->scaleZ);
            const Vec4 point = Add(self->worldPoint, Times(normal, in));
            body->jumpGoal[0] = point.x;
            body->jumpGoal[1] = point.y;
            body->jumpGoal[2] = point.z;
            body->hasJumpGoal = 1;
        }
        return leave(self->climbState.state);
    }
    if (!self->dropState)
    {
        self->stickAwayTime = 0.0f;
        return false;
    }
    if (Pressed(pad, entity) & self->dropButtons)
        return leave(self->dropState);
    float stick[2];
    Common_util_82230888(entity, pad, stick, 0);
    if (stick[1] * stick[1] + stick[0] * stick[0] <= 0.25f ||
        Dot(Vec3_Normalize(Vec4{stick[1], 0.0f, stick[0], 0.0f}), self->worldNormal) <= 0.5f)
    {
        self->stickAwayTime = 0.0f;
        return false;
    }
    self->stickAwayTime += entity->frameTime;
    return self->stickAwayTime > kAwayTime && leave(self->dropState);
}

// 0x82469E40
void entityStateLedgeGrab_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateLedgeGrab*>(object);
    self->runTime += entity->frameTime;
    if (Common_util_821F3368(entity, self, pad, &self->interactions) || Common_util_821F31D0(self, &self->waterState))
        return;
    switch (self->phase)
    {
    case 0:
        self->nextState = ClassState28(body);
        break;
    case 1:
        if ((Actor_GetPrimaryAnimTime(entity) < self->stickDelay ||
             !entityStateLedgeGrab_Slot5_helper(self, entity, body, pad)) &&
            AnimationDone(entity))
        {
            self->phase = 2;
            if (self->hangAnimation)
                Common_util_821C5848(body->entity, self->hangAnimation);
        }
        break;
    case 2:
        entityStateLedgeGrab_Slot5_helper(self, entity, body, pad);
        break;
    default:
        break;
    }
}

// 0x8246A1A0. Moves it to the ledge and hangs its weight on it, or drops it once that goes too fast or tilts.
void entityStateLedgeGrab_Slot6_helper(ActorState* state, EntityAC8* body, float time)
{
    constexpr float kNoGrab = 0.30000001f;
    constexpr float kMostTilt = 0.2f;
    auto* const self = static_cast<EntityStateLedgeGrab*>(state);
    Entity* const entity = body->entity;
    void* const ledge = self->ledgeBody;
    const auto drop = [&]
    {
        body->timersRun = 1;
        body->abilityDelays[1] = kNoGrab;
        self->nextState = self->dropState;
    };
    if (self->maxLedgeSpeedSquared > 0.0f)
    {
        const Vec4 arm = Minus(self->localPoint, HavokEntity_CenterOfMass(ledge));
        const Vec4 velocity =
            Add(HavokRigidBody_LinearVelocity(ledge), Vec3_Cross(HavokRigidBody_AngularVelocity(ledge), arm));
        if (Dot(velocity, velocity) > self->maxLedgeSpeedSquared)
        {
            drop();
            return;
        }
    }
    const Matrix44 transform = HavokRigidBody_Transform(ledge);
    // The Xbox takes the difference of the direction transformed as a point, once and twice as long.
    const Vec4 normal = Vec3_Normalize(Vec3_TransformNormal(self->localNormal, transform));
    if (std::fabs(normal.y) > kMostTilt ||
        std::fabs(Vec3_Normalize(Vec3_TransformNormal(self->localEdge, transform)).y) > kMostTilt)
    {
        drop();
        return;
    }
    const Vec4 held = self->localPoint;
    Vec4 point;
    hkVector4_setTransformedPos(&point, &transform, &held);
    Vec4 place = Add(point, Times(normal, self->hangDistance));
    place.y += self->hangHeight;
    const float along = Math_Remap(time, 0.0f, self->reachTime, 0.0f, 1.0f);
    entity->wantedPosition = Add(self->startPosition, Times(Minus(place, self->startPosition), along));
    float yaw;
    if (Vector3_ToYaw(&yaw, normal))
    {
        const float angles[3] = {0.0f, yaw + kPi, 0.0f};
        Common_util_82224670(entity, angles, 0);
    }
    else
    {
        Common_util_822302C8(body);
    }
    self->worldPoint = point;
    self->worldNormal = normal;
    const Vec4 weight{0.0f, entity->world->gravityScale * body->gravityScale * entity->mass, 0.0f, 0.0f};
    Common_util_8234ADF0(ledge, &point, &weight, entity->frameTime);
}

// 0x82469F68
void entityStateLedgeGrab_Slot6(Object* object, EntityAC8* body, Entity*, GameWorld*)
{
    auto* const self = static_cast<EntityStateLedgeGrab*>(object);
    if (self->phase > 0 && self->phase <= 2)
        entityStateLedgeGrab_Slot6_helper(self, body, self->runTime);
}

// 0x82469F88
void entityStateLedgeGrab_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntityStateLedgeGrab*>(object);
    bool gone = false;
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgSceneAvatarRemoved)
    {
        gone = static_cast<const WorldMessageAvatarInserted*>(message)->object == self->ledgeOwner;
        if (gone)
            self->ledgeOwner = nullptr;
    }
    else if (type == kObjMsgSceneRigidBodyRemoved && self->ledgeBody)
    {
        const void* const removed = static_cast<const WorldMessageRigidBody*>(message)->body;
        gone = !removed || removed == self->ledgeBody;
        if (gone)
            self->ledgeBody = nullptr;
    }
    if (gone)
    {
        EntityAC8* const body = self->body;
        if (const int32_t next = ClassState28(body))
            Common_util_822495A8(body, next);
    }
    actorState_HandleMessage(self, message);
}

// 0x82469B00
const ObjectClass* EntityStateLedgeGrab_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateLedgeGrab_GetSize, entityStateLedgeGrab_Init,
                                                entityStateLedgeGrab_Destroy, entityStateLedgeGrab_HandleMessage,
                                                nullptr},
                                               entityStateLedgeGrab_Slot5,
                                               entityStateLedgeGrab_Slot6};
    return &objectClass;
}

namespace
{
constexpr float kStickCounts = 0.1f;
constexpr float kWalkSpeed = 3.0f;

struct EntityStateTightRope : ActorState
{
    // An animation, and the one of what it carries with it, "_buddy".
    struct Animations
    {
        const EntityAnimEntry* animation;      // 0x00
        const EntityAnimEntry* buddyAnimation; // 0x04
    };
    int32_t phase; // 0x60, 1 standing, 2 walking, 3 and 4 about to fall off either side
    LevelTube* tightrope; // 0x64, the tightrope
    uint8_t unk68[8];
    Vec4 startPoint;         // 0x70, its start
    Vec4 endPoint;           // 0x80, its end
    float ropeYaw;           // 0x90, its yaw
    float along;             // 0x94, how far along it is, 0 to 1
    int32_t facesEnd;        // 0x98, set, it faces the end
    float turnStickAmount;   // 0x9C, how far the stick must go to turn it
    float lean;              // 0xA0, how far it leans
    float maxLean;           // 0xA4, how far it can
    float minStickLeanSpeed; // 0xA8, how fast the stick leans it, at the least
    float maxStickLeanSpeed; // 0xAC, and at the most
    int32_t leansBack;       // 0xB0, set, it leans the other way by itself
    float swayTimer;         // 0xB4, how long until that's picked again
    float minSwayTime;       // 0xB8, the least time between
    float maxSwayTime;       // 0xBC, and the most
    float minSwaySpeed;      // 0xC0, how fast it leans by itself, at the least
    float maxSwaySpeed;      // 0xC4, and at the most
    float saveTime;          // 0xC8, how long it can keep from falling
    float saveTimeLeft;      // 0xCC, what's left of that
    float savedLeanPart;     // 0xD0, the part of maxLean it must get back to
    float secondRumble;      // 0xD4, the motor levels then
    float firstRumble;       // 0xD8
    float fallSpeed;         // 0xDC, how fast it's off as it falls
    int32_t buddyHoldsCarry; // 0xE0, set while its buddy holds a carry
    int32_t holdsEntity;     // 0xE4, set while it holds an entity
    Animations phaseAnimations[4]; // 0xE8, by phase less 1
    AssetId wobbleSound;           // 0x108, the sound as it's about to fall
    StateButtons pressState;       // 0x10C
    uint8_t unk114[4];
    int32_t endState;  // 0x118, the state at either end
    int32_t fallState; // 0x11C, the state as it falls
    StateInteractions interactions; // 0x120
};
struct EntityStateTightRopeParams : ActorStateParams
{
    char standAnimation[0x40]; // 0xA8
    char walkAnimation[0x40]; // 0xE8
    char wobbleAnimation3[0x40]; // 0x128
    char wobbleAnimation4[0x40]; // 0x168
    float turnStickAmount; // 0x1A8
    float maxLean; // 0x1AC, degrees, as are minStickLeanSpeed, maxStickLeanSpeed, minSwaySpeed and maxSwaySpeed
    float minStickLeanSpeed; // 0x1B0
    float maxStickLeanSpeed; // 0x1B4
    float minSwayTime; // 0x1B8
    float maxSwayTime; // 0x1BC
    float minSwaySpeed; // 0x1C0
    float maxSwaySpeed; // 0x1C4
    float saveTime; // 0x1C8
    float savedLeanPart; // 0x1CC
    float secondRumble; // 0x1D0
    float firstRumble; // 0x1D4
    AssetId wobbleSound; // 0x1D8
    float fallSpeed; // 0x1DC
    char pressState[0x40]; // 0x1E0
    uint32_t pressButtons; // 0x220
    char endState[0x40]; // 0x224
    char fallState[0x40]; // 0x264
    StateInteractionsParams interactions; // 0x2A4
    uint8_t unk3B0[4];
};
static_assert(sizeof(EntityStateTightRopeParams) == 0x3B4);

bool HoldsCarry(const EntityAC8* body)
{
    return body->buddy && body->buddy->phase == 3;
}
// Whether the next random number is over 0.
int32_t RandomSide()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    return static_cast<int32_t>(g_randomSeed) > 0;
}
} // namespace

// 0x824763B0. The Xbox gives its own 336 bytes.
void entityStateTightRope_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateTightRope);
    sizes->paramsSize = sizeof(EntityStateTightRopeParams);
}

// 0x824775B0
void entityStateTightRope_Init_helper(EntityAC8* body, const char* name, const EntityAnimEntry** animation,
                                      const EntityAnimEntry** buddy)
{
    *animation = FindAnimation(body, name);
    char buddyName[0x40];
    String_Printf(buddyName, sizeof(buddyName), "%s_buddy", name);
    *buddy = FindAnimation(body, buddyName);
}

// 0x82476EF8
void entityStateTightRope_SetPhase(ActorState* state, EntityAC8* body, int32_t phase)
{
    auto* const self = static_cast<EntityStateTightRope*>(state);
    Entity* const entity = body->entity;
    if (self->phase == 2)
        ClearFlag(body, kActorBodyFlagIsWalking);
    else if (self->phase > 2 && self->phase <= 4 && self->wobbleSound)
        Common_util_8239F790(&entity->soundSlots[1].handle, true, 0);
    self->phase = phase;
    if (phase < 1 || phase > 4)
        return;
    if (phase == 2)
        SetFlag(body, kActorBodyFlagIsWalking);
    else if (phase > 2)
        self->saveTimeLeft = self->saveTime;
    const EntityStateTightRope::Animations& animations = self->phaseAnimations[phase - 1];
    Common_util_821C5848(entity, animations.animation);
    if (!entity->carriedEntity && self->buddyHoldsCarry)
        Common_util_821C5848(entity, animations.buddyAnimation);
    if (phase > 2 && self->wobbleSound)
        avatar_PlaySlotSound(entity, 1, &self->wobbleSound, nullptr, nullptr, 0);
}

// 0x82477540
bool entityStateTightRope_CheckLimitReached(ActorState* state, EntityAC8* body)
{
    const auto* const self = static_cast<const EntityStateTightRope*>(state);
    if (self->lean <= -self->maxLean)
        entityStateTightRope_SetPhase(state, body, self->facesEnd ? 3 : 4);
    else if (self->lean >= self->maxLean)
        entityStateTightRope_SetPhase(state, body, self->facesEnd ? 4 : 3);
    else
        return false;
    return true;
}

// 0x82476438
int32_t entityStateTightRope_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateTightRope*>(object);
    const auto* const own = static_cast<const EntityStateTightRopeParams*>(params);
    EntityAC8* const body = self->body;
    Entity* const entity = body->entity;
    entityStateTightRope_Init_helper(body, own->standAnimation, &self->phaseAnimations[0].animation, &self->phaseAnimations[0].buddyAnimation);
    entityStateTightRope_Init_helper(body, own->walkAnimation, &self->phaseAnimations[1].animation, &self->phaseAnimations[1].buddyAnimation);
    entityStateTightRope_Init_helper(body, own->wobbleAnimation4, &self->phaseAnimations[3].animation, &self->phaseAnimations[3].buddyAnimation);
    entityStateTightRope_Init_helper(body, own->wobbleAnimation3, &self->phaseAnimations[2].animation, &self->phaseAnimations[2].buddyAnimation);
    self->wobbleSound = own->wobbleSound;
    self->turnStickAmount = own->turnStickAmount;
    self->maxLean = own->maxLean * kDegrees;
    self->minStickLeanSpeed = own->minStickLeanSpeed * kDegrees;
    self->maxStickLeanSpeed = own->maxStickLeanSpeed * kDegrees;
    self->leansBack = RandomSide();
    self->swayTimer = (own->maxSwayTime - own->minSwayTime) * Random() + own->minSwayTime;
    self->minSwayTime = own->minSwayTime;
    self->maxSwayTime = own->maxSwayTime;
    self->minSwaySpeed = own->minSwaySpeed * kDegrees;
    self->maxSwaySpeed = own->maxSwaySpeed * kDegrees;
    self->saveTime = own->saveTime;
    self->savedLeanPart = own->savedLeanPart;
    self->secondRumble = own->secondRumble;
    self->firstRumble = own->firstRumble;
    self->fallSpeed = own->fallSpeed;
    self->pressState = {StateByName(own->pressState), own->pressButtons};
    self->endState = StateByName(own->endState);
    self->fallState = StateByName(own->fallState);
    Common_util_821D3438(&self->interactions, &own->interactions);
    body->leftStickByCamera = 1;
    SetFlag(body, kActorBodyFlagIsOnTightRope);
    body->isUnpushed = 1;
    body->slideAmount = 0.0f;
    body->slideRestarted = 1;
    Common_util_823CE4F8(body);
    const Vec4 still{};
    Actor_SetVelocity(body, &still, false);
    SetTarget(body, still);
    self->tightrope = body->tightrope;
    self->along = body->alongTightrope;
    const bool jumped = body->jumpedOntoTightrope != 0;
    if (!self->tightrope)
        return 1;

    self->startPoint = self->tightrope->from;
    self->endPoint = self->tightrope->to;
    const float toStart = avatar_YawDeltaToPoint(entity, &self->startPoint);
    const float toEnd = avatar_YawDeltaToPoint(entity, &self->endPoint);
    if (std::fabs(toStart) > std::fabs(toEnd))
        self->facesEnd = 1;
    Vector3_ToYaw(&self->ropeYaw, Minus(self->endPoint, self->startPoint));
    if (entity->carriedEntity)
        self->holdsEntity = 1;
    if (EntityAC8_800* const carried = body->buddy)
    {
        if (!carried->holdCount)
        {
            carried->hidesForCarry = 1;
            carried->fadesAfterStart = 0;
        }
        ++carried->holdCount;
    }
    self->buddyHoldsCarry = HoldsCarry(body);
    if (jumped)
    {
        self->lean = Random() <= 0.5f ? -self->maxLean : self->maxLean;
        entityStateTightRope_CheckLimitReached(self, body);
    }
    else
    {
        entityStateTightRope_SetPhase(self, body, 1);
    }
    return 1;
}

// 0x82476868
void entityStateTightRope_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateTightRope*>(object);
    EntityAC8* const body = self->body;
    entityStateTightRope_SetPhase(self, body, 0);
    body->isUnpushed = 0;
    ClearFlag(body, kActorBodyFlagIsOnTightRope);
    body->abilityDelays[5] = 0.25f;
    body->timersRun = 1;
    ReleaseCarried(body);
}

// 0x823CC588
void entityStateTightRope_Slot5_helper(EntityAC8* body)
{
    static constexpr int32_t kFlags[] = {kActorBodyFlagIsCarrying, kActorBodyFlagIsPickingUp,
                                         kActorBodyFlagWrenchItActive}; // kCarryingFlags
    EntityAC8_800* const carried = body->buddy;
    if (!carried || carried->phase <= 1)
        return;
    if (carried->wantedSet == 3 || Common_util_821DE6D8(body, kFlags, 3))
        carried->playedSet = 3;
    if (HoldsCarry(body))
        banjoactorBody_util_823CC880(body, carried);
}

// 0x824770C0
void entityStateTightRope_Slot5_helper_824770C0(ActorState* state, EntityAC8* body, const EntityAnimEntry* animation,
                                                int32_t seek)
{
    const auto* const self = static_cast<const EntityStateTightRope*>(state);
    Entity* const entity = body->entity;
    if (entity->carriedEntity || !self->buddyHoldsCarry)
        return;
    Common_util_821C5848(entity, animation);
    if (seek)
        Common_util_822084C8(entity, self->phaseAnimations[0].buddyAnimation->slot, Actor_GetPrimaryAnimTime(entity));
}

// 0x82477450. How far the stick points along the tightrope, and to its side.
void entityStateTightRope_Slot5_helper_82477450(ActorState* state, Entity* entity, const WorldPad* pad, float* along,
                                                float* side)
{
    const auto* const self = static_cast<const EntityStateTightRope*>(state);
    float values[2];
    Common_util_82230888(entity, pad, values, 0);
    const Vec4 stick{values[1], 0.0f, values[0], 0.0f};
    const Vec4 way = Vec3_Normalize(Minus(self->endPoint, self->startPoint));
    *along = Dot(stick, way);
    *side = Dot(stick, Vec3_Cross(way, Vec4{0.0f, 1.0f, 0.0f, 0.0f}));
}

// 0x823167D0. Bends the tube under what stands at along, its joints 0.2 ahead and 0.4 behind; gives how far it sags.
float entityStateTightRope_Slot5_helper_823167D0(TightropeEffect* tube, float along, bool forward, bool moving)
{
    const WorldClock& clock = tube->world->clock;
    const float dt = clock.stopTime > 0.0f ? 0.0f : clock.timeScale * g_frameTime;
    const float ahead = 1.0f / tube->ropeLength * 0.2f;
    const float behind = 1.0f / tube->ropeLength * 0.40000001f;
    const auto clamp = [](float value)
    {
        return std::clamp(value, 0.0f, 1.0f);
    };
    TightropeEffect::Joint& first = tube->joints[1];
    TightropeEffect::Joint& second = tube->joints[2];
    first.along = clamp(along - (forward ? behind : ahead));
    second.along = clamp(along + (forward ? ahead : behind));
    const Vec4 span = Minus(tube->ropeEnd, tube->ropeStart);
    const float firstY = tube->ropeStart.y + span.y * first.along;
    const float secondY = tube->ropeStart.y + span.y * second.along;
    const float sag = Math_Remap(tube->sway, -1.0f, 1.0f, -0.07f, -0.082000002f) * tube->ropeLength;
    float firstTo;
    float secondTo;
    if (along >= 0.5f)
    {
        const float bend = Math_Sin_8221C130(clamp(along + ahead) * kPi) * sag;
        firstTo = (secondY - firstY) * 0.5f + bend;
        secondTo = bend;
    }
    else
    {
        const float bend = Math_Sin_8221C130(clamp(along - ahead) * kPi) * sag;
        firstTo = bend;
        secondTo = (firstY - secondY) * 0.5f + bend;
    }
    tube->isSwayRising = moving;
    tube->wantsKick = 1;
    const float most = dt * 7.0f;
    first.height += std::clamp(firstTo - first.height, -most, most);
    second.height += std::clamp(secondTo - second.height, -most, most);
    tube->bendError = std::max(std::fabs(first.height - firstTo), std::fabs(second.height - secondTo));
    return (first.height + second.height) * 0.5f;
}

// 0x82477128. Moves it along the tightrope; whether it's still on it.
bool entityStateTightRope_Slot5_helper_82477128(ActorState* state, EntityAC8* body, Entity* entity, float along,
                                                float dt)
{
    auto* const self = static_cast<EntityStateTightRope*>(state);
    self->along += kWalkSpeed / Length3(Minus(self->startPoint, self->endPoint)) * along * dt;
    const int32_t forward = along > 0.0f;
    if (std::fabs(along) >= self->turnStickAmount)
        self->facesEnd = forward;
    Vec4 position = Add(self->startPoint, Times(Minus(self->endPoint, self->startPoint), self->along));
    if (TightropeEffect* const tube = self->tightrope->tube)
    {
        position.y += entityStateTightRope_Slot5_helper_823167D0(tube, self->along, self->facesEnd != 0,
                                                                 std::fabs(along) > kStickCounts);
    }
    body->entity->wantedPosition = position;
    float rate;
    if (Common_util_821EACB0(body, std::fabs(along) * kWalkSpeed, &rate))
        Actor_SetAnimSlotSpeed(entity, 0, rate);
    Avatar_SetAnimLayerDirection(entity, 0, self->facesEnd != forward);
    return self->along >= 0.0f && self->along <= 1.0f;
}

// 0x824772F8. Leans it by the stick and by itself, and turns it to that.
void entityStateTightRope_Slot5_helper_824772F8(ActorState* state, EntityAC8* body, float along, float side, float dt)
{
    auto* const self = static_cast<EntityStateTightRope*>(state);
    Entity* const entity = body->entity;
    if (std::fabs(side) >= kStickCounts)
    {
        const float rate = Math_Remap(std::fabs(side), kStickCounts, 1.0f, self->minStickLeanSpeed, self->maxStickLeanSpeed);
        self->lean += rate * (side >= 0.0f ? 1.0f : -1.0f) * dt;
    }
    const float rate = std::fabs(along) < kStickCounts
                           ? Math_Remap(std::fabs(self->lean), 0.0f, self->maxLean, self->minSwaySpeed, self->maxSwaySpeed)
                           : Math_Remap(std::fabs(along), kStickCounts, 1.0f, self->minSwaySpeed, self->maxSwaySpeed);
    self->lean += (self->leansBack ? -1.0f : 1.0f) * rate * dt;
    float angles[3];
    angles[1] = self->facesEnd ? self->ropeYaw : self->ropeYaw + kPi;
    const Vec4 up = cameraModeGame_util_8221EEB8(Vec4{}, self->lean - kHalfPi, self->ropeYaw - kHalfPi, 1.0f);
    entityStateTightRope_util(up, Facing(entity), &angles[0], &angles[2]);
    Common_util_822276F0(entity, angles);
}

// 0x824768E8
void entityStateTightRope_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateTightRope*>(object);
    const float dt = entity->frameTime;
    self->runTime += dt;
    body->fallStartPosition[0] = body->entity->position.x;
    body->fallStartPosition[1] = body->entity->position.y;
    body->fallStartPosition[2] = body->entity->position.z;

    const bool holds = entity->carriedEntity != nullptr;
    if (!HoldsCarry(body))
        self->buddyHoldsCarry = 0;
    if (holds && !self->holdsEntity)
        entityStateTightRope_Slot5_helper(body);
    else if (!holds && self->holdsEntity)
        self->buddyHoldsCarry = 0;
    self->holdsEntity = holds;
    if (!self->buddyHoldsCarry && HoldsCarry(body))
    {
        self->buddyHoldsCarry = 1;
        if (self->phase >= 1 && self->phase <= 4)
            entityStateTightRope_Slot5_helper_824770C0(self, body, self->phaseAnimations[self->phase - 1].buddyAnimation, 1);
    }

    const auto fall = [&]
    {
        banjoactor_util_8253D990(body, 0);
        self->nextState = self->fallState;
    };
    float along = 0.0f;
    float side = 0.0f;
    bool falling = false;
    bool spent = false;
    switch (self->phase)
    {
    case 0:
        fall();
        return;
    case 1:
        entityStateTightRope_Slot5_helper_82477450(self, entity, pad, &along, &side);
        entityStateTightRope_Slot5_helper_82477128(self, body, entity, along, dt);
        entityStateTightRope_Slot5_helper_824772F8(self, body, along, side, dt);
        if (entityStateTightRope_CheckLimitReached(self, body))
            break;
        if (std::fabs(along) < kStickCounts)
            self->leansBack = self->lean < 0.0f;
        else
            entityStateTightRope_SetPhase(self, body, 2);
        break;
    case 2:
    {
        entityStateTightRope_Slot5_helper_82477450(self, entity, pad, &along, &side);
        if (std::fabs(along) < kStickCounts)
        {
            entityStateTightRope_Slot5_helper_824772F8(self, body, along, side, dt);
            entityStateTightRope_SetPhase(self, body, 1);
            break;
        }
        const bool on = entityStateTightRope_Slot5_helper_82477128(self, body, entity, along, dt);
        entityStateTightRope_Slot5_helper_824772F8(self, body, along, side, dt);
        if (entityStateTightRope_CheckLimitReached(self, body))
            break;
        if (!on)
        {
            self->nextState = self->endState;
            return;
        }
        if (self->swayTimer != 0.0f)
        {
            self->swayTimer = CountDown(self->swayTimer, dt);
            if (self->swayTimer == 0.0f)
            {
                self->swayTimer = (self->maxSwayTime - self->minSwayTime) * Random() + self->minSwayTime;
                self->leansBack = RandomSide();
            }
        }
        break;
    }
    case 3:
    case 4:
        if (self->saveTimeLeft != 0.0f)
            self->saveTimeLeft = CountDown(self->saveTimeLeft, dt);
        spent = self->saveTimeLeft == 0.0f;
        falling = true;
        entityStateTightRope_Slot5_helper_82477450(self, entity, pad, &along, &side);
        entityStateTightRope_Slot5_helper_82477128(self, body, entity, 0.0f, dt);
        entityStateTightRope_Slot5_helper_824772F8(self, body, 0.0f, side, dt);
        if (std::fabs(self->lean) < self->savedLeanPart * self->maxLean)
            entityStateTightRope_SetPhase(self, body, 1);
        if (Common_util_82206CB0(entity) && Common_util_822012A8(entity))
        {
            RumbleMotors& motors = g_rumbleMotors[entity->player->padIndex];
            motors.requestedLevels[0] = std::max(motors.requestedLevels[0], self->firstRumble);
            motors.requestedLevels[1] = std::max(motors.requestedLevels[1], self->secondRumble);
        }
        self->leansBack = self->lean < 0.0f;
        break;
    default:
        break;
    }

    if (Common_util_821F3368(entity, self, pad, &self->interactions))
        return;
    bool off = false;
    if (falling)
        off = entityStateLedgeGrab_util(self, pad, &self->pressState);
    else if (Common_util_821F2EC0(self, pad, &self->pressState, 1, 1))
        return;
    if (std::fabs(self->lean) > self->maxLean)
    {
        if (spent)
            off = true;
        else
            self->lean = std::clamp(self->lean, -self->maxLean, self->maxLean);
    }
    if (!off)
        return;
    float angle = self->ropeYaw - kHalfPi;
    Vector3_ToYaw(&angle, cameraModeGame_util_8221EEB8(Vec4{}, self->lean - kHalfPi, angle, 3.0f));
    const Vec4 velocity = Common_util_82208AE8(Vec4{}, angle, self->fallSpeed);
    Actor_SetVelocity(body, &velocity, false);
    fall();
}

// 0x82476ED0
void entityStateTightRope_Slot6(Object* object, EntityAC8*, Entity*, GameWorld*)
{
    auto* const self = static_cast<EntityStateTightRope*>(object);
    StepFlip(self, &self->interactions);
}

// 0x824763C8
const ObjectClass* EntityStateTightRope_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateTightRope_GetSize, entityStateTightRope_Init,
                                                entityStateTightRope_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateTightRope_Slot5,
                                               entityStateTightRope_Slot6};
    return &objectClass;
}

namespace
{
constexpr uint32_t kButtonLeaveSeat = 0x1000;

struct EntityStateSit : ActorState
{
    int32_t phase; // 0x60, 1 getting on, 2 sitting, 3 getting off, 0 over
    const EntityAnimEntry* getOnAnimation;  // 0x64
    const EntityAnimEntry* sitAnimation;    // 0x68
    const EntityAnimEntry* getOffAnimation; // 0x6C
    int32_t outOfReachState;  // 0x70, the state when the seat is out of reach
    int32_t afterState;       // 0x74, the state after it
    float bodyUp;             // 0x78, how far up its body goes
    float unk7C;              // 0x7C
    float sitDepth;           // 0x80, how far under the seat's point it sits
    float getOnTimeLimit;     // 0x84, how long it has to get there, 0 for no limit
    float maxSeatDistance;    // 0x88, how far off the seat may be
    float maxSeatHeight;      // 0x8C, and how far up or down
    float gravityScaleBefore; // 0x90, the body's gravityScale from before
    int32_t gravityIsOff;     // 0x94, set while that's 0
    uint8_t unk98[8];
    Vec4 seatPosition;    // 0xA0, the seat
    Vec4 startPosition;   // 0xB0, where it was
    float startAngles[3]; // 0xC0, its angles there
    float getOnTime;      // 0xCC, how long getting on takes
    float hopStartTime;   // 0xD0, when it left the ground, negative before
};
struct EntityStateSitParams : ActorStateParams
{
    char outOfReachState[0x40]; // 0xA8
    char afterState[0x40];      // 0xE8
    float bodyUp;               // 0x128
    float unk12C;
    float sitDepth;             // 0x130
    float getOnTimeLimit;       // 0x134
    float maxSeatDistance;      // 0x138
    float maxSeatHeight;        // 0x13C
    char getOnAnimation[0x40];  // 0x140
    char sitAnimation[0x40];    // 0x180
    char getOffAnimation[0x40]; // 0x1C0
};
static_assert(sizeof(EntityStateSitParams) == 0x200);

void LeaveSeat(EntityStateSit* self, int32_t next)
{
    self->phase = 0;
    self->nextState = next ? next : ClassState28(self->body);
}
} // namespace

// 0x8246EB08. The Xbox gives its own 224 bytes.
void entityStateSit_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateSit);
    sizes->paramsSize = sizeof(EntityStateSitParams);
}

// 0x8246EB20
int32_t entityStateSit_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateSit*>(object);
    const auto* const own = static_cast<const EntityStateSitParams*>(params);
    EntityAC8* const body = self->body;
    Entity* const entity = body->entity;
    self->outOfReachState = StateByName(own->outOfReachState);
    self->afterState = StateByName(own->afterState);
    self->bodyUp = own->bodyUp;
    self->unk7C = own->unk12C;
    self->sitDepth = own->sitDepth;
    self->getOnTimeLimit = own->getOnTimeLimit;
    self->maxSeatDistance = own->maxSeatDistance;
    self->maxSeatHeight = own->maxSeatHeight;
    self->gravityScaleBefore = body->gravityScale;
    self->gravityIsOff = 0;
    self->hopStartTime = -1.0f;
    if (body->hasJumpGoal)
        self->seatPosition = Vec4{body->jumpGoal[0], body->jumpGoal[1], body->jumpGoal[2], 0.0f};
    self->seatPosition.y -= self->sitDepth;
    self->startPosition = entity->position;
    Common_util_82217FD0(entity, self->startAngles);
    const Vec4 way = Minus(self->seatPosition, self->startPosition);
    if (std::fabs(way.y) > self->maxSeatHeight || Dot(way, way) > own->maxSeatDistance * own->maxSeatDistance)
    {
        LeaveSeat(self, self->outOfReachState);
        return 1;
    }
    SetFlag(body, kActorBodyFlagIsSitting);
    self->getOnAnimation = FindAnimation(body, own->getOnAnimation);
    self->sitAnimation = FindAnimation(body, own->sitAnimation);
    self->getOffAnimation = FindAnimation(body, own->getOffAnimation);
    body->isUnpushed = 1;
    Common_util_821C5848(entity, self->getOnAnimation);
    body->ignoresRootMotion = 1;
    self->phase = 1;
    self->getOnTime = GetF32_8_wrapper_wrapper(entity, 0);
    return 1;
}

// 0x8246ED78
void entityStateSit_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateSit*>(object);
    EntityAC8* const body = self->body;
    ClearFlag(body, kActorBodyFlagIsSitting);
    ClearFlag(body, kActorBodyFlagIsHoppingOnOrOffSeat);
    body->ignoresRootMotion = 0;
    body->isUnpushed = 0;
    if (body->capsule)
        body->capsule->targetOffset = Vec4{};
    body->gravityScale = self->gravityScaleBefore;
}

// 0x8246F030
void entityStateSit_Slot5_helper(ActorState* state, EntityAC8* body, float time)
{
    auto* const self = static_cast<EntityStateSit*>(state);
    const Vec4 still{};
    Actor_SetVelocity(body, &still, false);
    SetTarget(body, still);
    if (self->phase == 1)
    {
        if (!Flag(body, kActorBodyFlagIsHoppingOnOrOffSeat))
            return;
        if (!self->gravityIsOff)
        {
            if (body->capsule)
                body->capsule->targetOffset = Vec4{0.0f, self->bodyUp, 0.0f, 0.0f};
            body->gravityScale = 0.0f;
            self->gravityIsOff = 1;
        }
        if (self->hopStartTime < 0.0f)
            self->hopStartTime = time;
        const float along = Math_Remap(time, self->hopStartTime, self->getOnTime, 0.0f, 1.0f);
        body->entity->wantedPosition = Add(self->startPosition, Times(Minus(self->seatPosition, self->startPosition), along));
    }
    else if (self->phase == 2)
    {
        body->entity->wantedPosition = self->seatPosition;
    }
}

// 0x8246EDC8
void entityStateSit_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateSit*>(object);
    const float time = self->runTime;
    self->runTime += entity->frameTime;
    if (self->getOnTimeLimit > 0.0f && time > self->getOnTimeLimit)
    {
        const Vec4 off = Minus(self->seatPosition, entity->position);
        if (std::fabs(off.x) > 1.0f || std::fabs(off.y) > 1.0f || std::fabs(off.z) > 1.0f)
            LeaveSeat(self, self->afterState);
        self->getOnTimeLimit = 0.0f;
    }
    switch (self->phase)
    {
    case 1:
        entityStateSit_Slot5_helper(self, body, time);
        if (!AnimationDone(entity))
            return;
        ClearFlag(body, kActorBodyFlagIsHoppingOnOrOffSeat);
        Common_util_821C5848(body->entity, self->sitAnimation);
        self->phase = 2;
        break;
    case 2:
        entityStateSit_Slot5_helper(self, body, time);
        if (StickIdle(pad, entity) && !(Pressed(pad, entity) & kButtonLeaveSeat))
            return;
        body->ignoresRootMotion = 0;
        body->isUnpushed = 0;
        Common_util_821C5848(body->entity, self->getOffAnimation);
        self->phase = 3;
        break;
    case 3:
        if (Flag(body, kActorBodyFlagIsHoppingOnOrOffSeat) && self->gravityIsOff)
        {
            if (body->capsule)
                body->capsule->targetOffset = Vec4{};
            body->gravityScale = self->gravityScaleBefore;
            self->gravityIsOff = 0;
        }
        if (AnimationDone(entity))
            LeaveSeat(self, self->afterState);
        break;
    default:
        break;
    }
}

// 0x821BAED0
const ObjectClass* EntityStateSit_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateSit_GetSize, entityStateSit_Init, entityStateSit_Destroy,
                                                actorState_HandleMessage, nullptr},
                                               entityStateSit_Slot5,
                                               ObjectClass_DoNothing};
    return &objectClass;
}
