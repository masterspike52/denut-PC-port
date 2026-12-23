#include "game/state_water.h"

#include <algorithm>
#include <cmath>

#include "core/frame_timer.h"
#include "game/actor_mind.h"
#include "game/avatar_callouts.h"
#include "game/effect_manager.h"
#include "game/entity_math.h"
#include "game/entity_strategy.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/object_grid.h"
#include "game/state_attack.h"
#include "game/state_common.h"
#include "game/world_part_fe8.h"

using namespace actor_state;

namespace
{
struct EntityStateDive : ActorState
{
    int32_t endsOnPress;  // 0x60, set, pressing diveButtons ends it; clear, letting go of it does
    uint32_t diveButtons; // 0x64, the buttons
    const EntityAnimEntry* loopAnimation; // 0x68, the animation it goes on with
    int32_t afterState;     // 0x6C, the state after it
    int32_t activeFlag;     // 0x70, a flag it sets
    float maxStickAmount;   // 0x74, the most the stick steers it
    float targetYaw;        // 0x78, the yaw it turns to
    float sinkSpeed;        // 0x7C, how fast it goes down
    int32_t holdsCarried;   // 0x80, set, it holds what it carries
    int32_t resumesCarried; // 0x84, set, that starts again after it
    int32_t callout;        // 0x88, a callout
    CalloutEffects calloutEffects;  // 0x8C, what that started
    StateOffFloor offFloorState;    // 0xF4
    StateInteractions interactions; // 0x100
    float gravityScaleBefore;       // 0x12C, the body's gravityScale from before
};
struct EntityStateDiveParams : ActorStateParams
{
    char loopAnimation[0x40];             // 0xA8
    char afterState[0x40];                // 0xE8
    char activeFlag[0x40];                // 0x128
    float maxStickAmount;                 // 0x168
    float accelerationScale;              // 0x16C, how much its acceleration is scaled
    float sinkSpeed;                      // 0x170
    int32_t holdsCarried;                 // 0x174
    int32_t resumesCarried;               // 0x178
    char callout[0x40];                   // 0x17C
    int32_t endsOnPress;                  // 0x1BC
    uint32_t diveButtons;                 // 0x1C0
    char offFloorState[0x40];             // 0x1C4
    int32_t offFloorIgnoresMovable;       // 0x204
    int32_t offFloorIgnoresTarget;        // 0x208
    StateInteractionsParams interactions; // 0x20C
    uint8_t unk318[4];
};
static_assert(sizeof(EntityStateDiveParams) == 0x31C);
} // namespace

// 0x82457098. The Xbox gives its own 308 bytes.
void entityStateDive_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateDive);
    sizes->paramsSize = sizeof(EntityStateDiveParams);
}

// 0x82457120
int32_t entityStateDive_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateDive*>(object);
    const auto* const own = static_cast<const EntityStateDiveParams*>(params);
    EntityAC8* const body = self->body;
    Entity* const entity = body->entity;
    self->loopAnimation = Common_util_8229BE40(entity, own->loopAnimation, body->hasAnimationSuffix ? body->animationSuffix : nullptr);
    self->afterState = StateByName(own->afterState);
    self->activeFlag = FlagByName(own->activeFlag);
    self->sinkSpeed = own->sinkSpeed;
    self->holdsCarried = own->holdsCarried;
    self->resumesCarried = own->resumesCarried;
    self->callout = Common_util_82223760(own->callout);
    self->endsOnPress = own->endsOnPress;
    self->diveButtons = own->diveButtons;
    self->maxStickAmount = own->maxStickAmount;
    self->offFloorState = {StateByName(own->offFloorState), own->offFloorIgnoresMovable, own->offFloorIgnoresTarget};
    Common_util_821D3438(&self->interactions, &own->interactions);
    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    float facing[3];
    Common_util_82217FD0(entity, facing);
    self->targetYaw = facing[1];
    SetFlag(body, kActorBodyFlagIsWaterBased);
    self->gravityScaleBefore = body->gravityScale;
    body->gravityScale = 0.0f;
    body->leftStickByCamera = 1;
    body->rightStickByCamera = 0;
    PushAcceleration(body, own->accelerationScale);
    PushTurnRecords(body);
    if (self->holdsCarried)
        HoldCarried(body);
    return 1;
}

// 0x82457398
void entityStateDive_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateDive*>(object);
    EntityAC8* const body = self->body;
    Common_util_821B6020(body->entity, &self->calloutEffects);
    if (self->holdsCarried)
    {
        ReleaseCarried(body);
    }
    else if (self->resumesCarried)
    {
        EntityAC8_800* const held = body->buddy;
        if (held && held->phase <= 1 && Common_util_822B0D58(body->entity, held->hideValue))
            held->phase = 3;
    }
    if (self->activeFlag)
        ClearFlag(body, self->activeFlag);
    ClearFlag(body, kActorBodyFlagIsWaterBased);
    body->gravityScale = self->gravityScaleBefore;
    PopAcceleration(body);
    PopTurnRecords(body);
}

// 0x824574D0
void entityStateDive_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateDive*>(object);
    self->runTime += entity->frameTime;
    if (Common_util_821F3368(entity, self, pad, &self->interactions))
        return;
    if (self->offFloorState.state && Common_util_82540248(self, &self->offFloorState))
        return;
    const bool over = self->endsOnPress ? (Sample(pad).pressed & self->diveButtons) != 0 : !(Sample(pad).buttons & self->diveButtons);
    if (over || Flag(body, kActorBodyFlagIsOnTheFloor))
    {
        entity->velocity.y = 0.0f;
        self->nextState = self->afterState;
        return;
    }
    if (self->loopAnimation)
    {
        const Animation* const animation = PrimaryAnimation(entity);
        if (!animation || Animation_IsFinished(animation))
        {
            Common_util_821C5848(body->entity, self->loopAnimation);
            self->loopAnimation = nullptr;
        }
    }
    Common_util_82230808(body, pad, self->maxStickAmount, 0, 0, 0, 0, 0.0f, 0);
    body->targetVelocity[1] = -self->sinkSpeed;
    const Vec4 way = Vec3_Normalize(Vec4{body->targetVelocity[0], body->targetVelocity[1], body->targetVelocity[2], 0.0f});
    const float pitch = Math_Acos(-way.y);
    Common_util_8222E370(body, entity, pad, 0, &self->targetYaw);
    float angles[3];
    Common_util_82218850(body->entity, angles);
    angles[0] = -pitch;
    Common_util_822276F0(body->entity, angles);
}

// 0x82457710
void entityStateDive_Slot6(Object* object, EntityAC8*, Entity*, GameWorld*)
{
    auto* const self = static_cast<EntityStateDive*>(object);
    StepFlip(self, &self->interactions);
}

// 0x824570B0
const ObjectClass* EntityStateDive_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateDive_GetSize, entityStateDive_Init,
                                                entityStateDive_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateDive_Slot5,
                                               entityStateDive_Slot6};
    return &objectClass;
}

namespace
{
constexpr Vec4 kOnItsFront{0.70710701f, 0.0f, 0.0f, 0.70710701f}; // unk_82105F30
constexpr Vec4 kUpright{0.0f, 0.0f, 0.0f, 1.0f};                  // kDefaultRotation
constexpr uint32_t kStepAssist = 0x80;
constexpr float kSixthPi = 0.52359879f;

struct EntityStateIntoWater : ActorState
{
    int32_t afterState;             // 0x60, the state once it rises
    int32_t movingAfterState;       // 0x64, that with the stick held
    int32_t heldAfterState;         // 0x68, and with heldButtons
    uint32_t heldButtons;           // 0x6C, the buttons
    int32_t activeFlag;             // 0x70, a flag it sets
    int32_t unk74;                  // 0x74
    int32_t pressWhileSinking;      // 0x78, set, ceilingPressState counts on the way down too
    StateOffFloor offFloorState;    // 0x7C
    StateButtons ceilingPressState; // 0x88
    int32_t deadState;              // 0x90, the state with its health run out
    CalloutEffects calloutEffects;  // 0x94, what its callout started
    int32_t mediumBefore;           // 0xFC, the body's medium from before
    float gravityScaleBefore;       // 0x100, its gravityScale
    float speedScaleBefore;         // 0x104, and its speedScale
};
struct EntityStateIntoWaterParams : ActorStateParams
{
    char afterState[0x40];       // 0xA8
    char movingAfterState[0x40]; // 0xE8
    char heldAfterState[0x40];   // 0x128
    uint32_t heldButtons;        // 0x168
    char callout[0x40];          // 0x16C, a callout
    float gravityScale;          // 0x1AC
    float speedScale;            // 0x1B0
    float shortFall;          // 0x1B4, from this far a fall
    float longFall;           // 0x1B8, to this
    float shortFallSinkSpeed; // 0x1BC, it sinks this fast
    float longFallSinkSpeed;  // 0x1C0, to this
    char activeFlag[0x40];    // 0x1C4
    int32_t unk204;
    int32_t pressWhileSinking;      // 0x208
    char offFloorState[0x40];       // 0x20C
    int32_t offFloorIgnoresMovable; // 0x24C
    int32_t offFloorIgnoresTarget;  // 0x250
    char ceilingPressState[0x40];   // 0x254
    uint32_t ceilingPressButtons;   // 0x294
    char deadState[0x40];           // 0x298
};
static_assert(sizeof(EntityStateIntoWaterParams) == 0x2D8);
} // namespace

// 0x824643C8. The Xbox gives its own 264 bytes.
void entityStateIntoWater_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateIntoWater);
    sizes->paramsSize = sizeof(EntityStateIntoWaterParams);
}

// 0x82464450
int32_t entityStateIntoWater_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateIntoWater*>(object);
    const auto* const own = static_cast<const EntityStateIntoWaterParams*>(params);
    EntityAC8* const body = self->body;
    Entity* const entity = body->entity;
    self->afterState = StateByName(own->afterState);
    self->movingAfterState = StateByName(own->movingAfterState);
    self->heldAfterState = StateByName(own->heldAfterState);
    self->heldButtons = own->heldButtons;
    self->activeFlag = FlagByName(own->activeFlag);
    Vec4 velocity = entity->velocity;
    velocity.y = -Math_Remap(body->fallStartPosition[1] - entity->position.y, own->shortFall, own->longFall, own->shortFallSinkSpeed, own->longFallSinkSpeed);
    Actor_SetVelocity(body, &velocity, false);
    self->speedScaleBefore = body->speedScale;
    body->speedScale = own->speedScale;
    self->mediumBefore = body->medium;
    body->medium = 1;
    self->gravityScaleBefore = body->gravityScale;
    body->gravityScale = own->gravityScale;
    self->offFloorState = {StateByName(own->offFloorState), own->offFloorIgnoresMovable, own->offFloorIgnoresTarget};
    self->ceilingPressState = {StateByName(own->ceilingPressState), own->ceilingPressButtons};
    self->deadState = StateByName(own->deadState);
    body->rightStickByCamera = 0;
    body->leftStickByCamera = 1;
    self->pressWhileSinking = own->pressWhileSinking;
    SetFlag(body, kActorBodyFlagIsWaterBased);
    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    const int32_t callout = Common_util_82223760(own->callout);
    if (callout && entity->world)
        Common_util_8229C850(entity->callouts, callout, Group822755D0_823A8098, nullptr, entity, &self->calloutEffects);
    Common_util_82223698(entity, 160, nullptr);
    self->unk74 = own->unk204 ? 1 : body->unk3D0;
    return 1;
}

// 0x82464720
void entityStateIntoWater_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateIntoWater*>(object);
    EntityAC8* const body = self->body;
    Common_util_821B6020(body->entity, &self->calloutEffects);
    ClearFlag(body, kActorBodyFlagIsWaterBased);
    if (self->activeFlag)
        ClearFlag(body, self->activeFlag);
    body->medium = self->mediumBefore;
    body->gravityScale = self->gravityScaleBefore;
    body->speedScale = self->speedScaleBefore;
}

// 0x82464948. Heads where the stick points.
void entityStateIntoWater_Slot5_helper(EntityAC8* body, const WorldPad* pad)
{
    float angle;
    float amount;
    Common_util_82230748(body, pad, &angle, &amount);
    Vec4 velocity{};
    if (amount > 0.0f)
    {
        body->rootMotionAngles[1] = angle;
        velocity = cameraModeGame_util_8221EEB8(Vec4{}, 0.0f, angle, body->entity->scaleZ * (TopSpeed(body) * amount));
    }
    Vector3_Store(body->targetVelocity, velocity);
}

// 0x824647B8
void entityStateIntoWater_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateIntoWater*>(object);
    self->runTime += entity->frameTime;
    Common_util_822302C8(body);
    if (!Flag(body, kActorBodyFlagIsDying) && !body->isRecovering)
    {
        if (self->offFloorState.state && Common_util_82540248(self, &self->offFloorState))
            return;
        if ((self->pressWhileSinking || body->entity->velocity.y >= 0.0f) && Common_util_825403D8(self, pad, &self->ceilingPressState))
            return;
    }
    entityStateIntoWater_Slot5_helper(body, pad);
    if (body->entity->velocity.y < 0.0f)
        return;
    if (Sample(pad).buttons & self->heldButtons)
        self->nextState = self->heldAfterState;
    else if (self->deadState && body->health == 0.0f && body->maxHealth != 0.0f)
        self->nextState = self->deadState;
    else if (self->movingAfterState && !StickIdle(pad, entity))
        self->nextState = self->movingAfterState;
    else if (self->afterState)
        self->nextState = self->afterState;
}

// 0x824643E0
const ObjectClass* EntityStateIntoWater_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateIntoWater_GetSize, entityStateIntoWater_Init,
                                                entityStateIntoWater_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateIntoWater_Slot5,
                                               ObjectClass_DoNothing};
    return &objectClass;
}

namespace
{
// Starts or stops its model's "underWaterAirBubbles" effects.
void ShowAirBubbles(const Entity* entity, bool shown)
{
    if (!entity->world->effectManager || !entity->model)
        return;
    const auto* const model = reinterpret_cast<const ModelInstance*>(entity->model);
    for (EffectInstance* effect = Common_util_82235610(&model->effects, "underWaterAirBubbles"); effect;)
    {
        effect->vf1(0, shown);
        const Effect* const next = LocatorList_FindNextByName(&model->effects, "underWaterAirBubbles", effect->ownerEffect);
        effect = next ? next->instance : nullptr;
    }
}

void SetOffset(Entity* entity, const Vec4& offset)
{
    entity->swimOriginOffset = offset;
    entity->hasTransform = 0;
}

struct EntityStateSwim : ActorState
{
    int32_t releaseState;                 // 0x60, the state letting go of the button changes to
    int32_t pushState;                    // 0x64, and running into a wall
    const EntityAnimEntry* swimAnimation; // 0x68
    int32_t unk6C;                        // 0x6C, not read by the state
    float releaseAnimationTime;           // 0x70, when in its animation letting go starts to count
    int32_t activeFlag;                   // 0x74, a flag it sets
    StickSteering steering;               // 0x78, how it steers
    SteeredSpeed steeredSpeed;            // 0xB0
    StateFlagButtons flagPressState;      // 0xB8
    StateButtons boltHeadState;           // 0xC4
    int32_t waterTopState;                // 0xCC
    StateOffFloor offFloorState;          // 0xD0
    StateInteractions interactions;       // 0xDC
    int32_t holdsCarried;                 // 0x108, set, it holds what it carries
    int32_t canRelease;                   // 0x10C, set once releaseAnimationTime has passed
    int32_t mediumBefore;                 // 0x110, the body's medium from before
    float gravityScaleBefore;             // 0x114, and its gravityScale
};
struct EntityStateSwimParams : ActorStateParams
{
    char swimAnimation[0x40]; // 0xA8
    int32_t unkE8;
    float releaseAnimationTime; // 0xEC
    char releaseState[0x40];    // 0xF0
    char pushState[0x40];       // 0x130
    char activeFlag[0x40];      // 0x170
    float offsetUp;             // 0x1B0, its offset's y
    float offsetForward;        // 0x1B4, and z
    uint8_t unk1B8[4];
    int32_t holdsCarried;                  // 0x1BC
    AssetId steering;                      // 0x1C0
    StateFlagButtonsParams flagPressState; // 0x1C4
    char boltHeadState[0x40];              // 0x248
    uint32_t boltHeadButtons;              // 0x288
    char offFloorState[0x40];              // 0x28C
    int32_t offFloorIgnoresMovable;        // 0x2CC
    int32_t offFloorIgnoresTarget;         // 0x2D0
    char waterTopState[0x40];              // 0x2D4
    StateInteractionsParams interactions;  // 0x314
    uint8_t unk420[4];
};
static_assert(sizeof(EntityStateSwimParams) == 0x424);
} // namespace

// 0x82473FF8. The Xbox gives its own 280 bytes.
void entityStateSwim_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateSwim);
    sizes->paramsSize = sizeof(EntityStateSwimParams);
}

// 0x82474080
int32_t entityStateSwim_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateSwim*>(object);
    const auto* const own = static_cast<const EntityStateSwimParams*>(params);
    EntityAC8* const body = self->body;
    Entity* const entity = body->entity;
    self->swimAnimation = Common_util_8229BE40(entity, own->swimAnimation, body->hasAnimationSuffix ? body->animationSuffix : nullptr);
    self->unk6C = own->unkE8;
    self->releaseAnimationTime = own->releaseAnimationTime;
    self->releaseState = StateByName(own->releaseState);
    self->pushState = StateByName(own->pushState);
    self->activeFlag = FlagByName(own->activeFlag);
    self->holdsCarried = own->holdsCarried;
    Common_util_82540DF0(&self->steering, &own->steering);
    Common_util_825410B0(&self->steeredSpeed, body);
    Common_util_8253FE40(&self->flagPressState, &own->flagPressState);
    self->boltHeadState = {StateByName(own->boltHeadState), own->boltHeadButtons};
    self->waterTopState = StateByName(own->waterTopState);
    self->offFloorState = {StateByName(own->offFloorState), own->offFloorIgnoresMovable, own->offFloorIgnoresTarget};
    Common_util_821D3438(&self->interactions, &own->interactions);
    SetFlag(body, kActorBodyFlagIsSwimming);
    SetFlag(body, kActorBodyFlagIsWaterBased);
    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    self->mediumBefore = body->medium;
    body->medium = 1;
    self->gravityScaleBefore = body->gravityScale;
    body->gravityScale = 0.0f;
    Common_util_821C5848(body->entity, self->swimAnimation);
    body->rightStickByCamera = 0;
    body->leftStickByCamera = 0;
    PushTurnRecords(body);
    if (body->capsule)
        body->capsule->targetTurn = kOnItsFront;
    if (self->holdsCarried)
        HoldCarried(body);
    SetOffset(entity, Vec4{0.0f, own->offsetUp, own->offsetForward, 0.0f});
    Common_util_821C5848(body->entity, self->swimAnimation);
    ShowAirBubbles(entity, true);
    return 1;
}

// 0x82474440
void entityStateSwim_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateSwim*>(object);
    EntityAC8* const body = self->body;
    Entity* const entity = body->entity;
    SetOffset(entity, Vec4{});
    if (self->holdsCarried)
        ReleaseCarried(body);
    if (self->activeFlag)
        ClearFlag(body, self->activeFlag);
    ClearFlag(body, kActorBodyFlagIsSwimming);
    ClearFlag(body, kActorBodyFlagIsWaterBased);
    if (body->capsule)
        body->capsule->targetTurn = kUpright;
    body->medium = self->mediumBefore;
    body->gravityScale = self->gravityScaleBefore;
    PopTurnRecords(body);
    ShowAirBubbles(entity, false);
}

// 0x824745A8
void entityStateSwim_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateSwim*>(object);
    self->runTime += entity->frameTime;
    float stick[2];
    Common_util_82230888(entity, pad, stick, 0);
    Common_util_82540E68(body, stick, &self->steering);
    Common_util_82540F98(body, stick, &self->steering);
    if (Common_util_821F3368(self->body->entity, self, pad, &self->interactions))
        return;
    if (self->offFloorState.state && Common_util_82540248(self, &self->offFloorState))
        return;
    if (Common_util_82540360(self, &self->waterTopState))
        return;
    int32_t found = 0;
    if (Common_util_821F3260(self, pad, &self->boltHeadState, &found))
        return;
    if (!found && Common_util_821F2E00(self, pad, &self->flagPressState))
        return;
    Common_util_82541138(&self->steeredSpeed, body, pad, self->steering.boostButtons);
    if (self->canRelease)
    {
        if (!(Sample(pad).buttons & self->steering.boostButtons))
            self->nextState = self->releaseState;
    }
    else if (PrimaryCrossed(entity, self->releaseAnimationTime))
    {
        self->canRelease = 1;
    }
}

// 0x82474738
void entityStateSwim_Slot6(Object* object, EntityAC8*, Entity*, GameWorld*)
{
    auto* const self = static_cast<EntityStateSwim*>(object);
    if (!StepFlip(self, &self->interactions) && self->pushState && Common_util_825407A0(self, 0))
        self->nextState = self->pushState;
}

// 0x82474010
const ObjectClass* EntityStateSwim_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateSwim_GetSize, entityStateSwim_Init,
                                                entityStateSwim_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateSwim_Slot5,
                                               entityStateSwim_Slot6};
    return &objectClass;
}

namespace
{
struct EntityStateSwimStill : ActorState
{
    int32_t animationIndex;               // 0x60, which of animations it plays
    const EntityAnimEntry* animations[5]; // 0x64, still, and with the stick one way of x, the other, and so for y
    int32_t interruptsAnimations;         // 0x78, set, it changes them at any time
    int32_t swimState;                    // 0x7C, the state its button changes to
    int32_t activeFlag;                   // 0x80, a flag it sets
    int32_t holdsCarried;                 // 0x84, set, it holds what it carries
    StickSteering steering;               // 0x88, how it steers
    SteeredSpeed steeredSpeed;            // 0xC0
    StateFlagButtons flagPressState;      // 0xC8
    StateButtons boltHeadState;           // 0xD4
    StateOffFloor offFloorState;          // 0xDC
    int32_t waterTopState;                // 0xE8
    StateInteractions interactions;       // 0xEC
    int32_t mediumBefore;                 // 0x118, the body's medium from before
    float gravityScaleBefore;             // 0x11C, and its gravityScale
};
struct EntityStateSwimStillParams : ActorStateParams
{
    char swimState[0x40];                  // 0xA8
    char activeFlag[0x40];                 // 0xE8
    char stickAnimations[4][0x40];         // 0x128
    int32_t interruptsAnimations;          // 0x228
    float accelerationScale;               // 0x22C, how much its acceleration is scaled
    float offsetUp;                        // 0x230, its offset's y
    float turnScale;                       // 0x234, how much its turning is scaled
    int32_t holdsCarried;                  // 0x238
    AssetId steering;                      // 0x23C
    StateFlagButtonsParams flagPressState; // 0x240
    char boltHeadState[0x40];              // 0x2C4
    uint32_t boltHeadButtons;              // 0x304
    char offFloorState[0x40];              // 0x308
    int32_t offFloorIgnoresMovable;        // 0x348
    int32_t offFloorIgnoresTarget;         // 0x34C
    char waterTopState[0x40];              // 0x350
    StateInteractionsParams interactions;  // 0x390
    uint8_t unk49C[4];
};
static_assert(sizeof(EntityStateSwimStillParams) == 0x4A0);
} // namespace

// 0x824747C0. The Xbox gives its own 288 bytes.
void entityStateSwimStill_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateSwimStill);
    sizes->paramsSize = sizeof(EntityStateSwimStillParams);
}

// 0x82474848
int32_t entityStateSwimStill_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateSwimStill*>(object);
    const auto* const own = static_cast<const EntityStateSwimStillParams*>(params);
    EntityAC8* const body = self->body;
    Entity* const entity = body->entity;
    const char* const suffix = body->hasAnimationSuffix ? body->animationSuffix : nullptr;
    self->animations[0] =
        Common_util_8229BE40(entity, body->stateEntry->animationName[0] ? body->stateEntry->animationName : nullptr, suffix);
    for (int i = 0; i < 4; ++i)
        self->animations[1 + i] = Common_util_8229BE40(entity, own->stickAnimations[i], suffix);
    self->interruptsAnimations = own->interruptsAnimations;
    self->swimState = StateByName(own->swimState);
    self->activeFlag = FlagByName(own->activeFlag);
    self->holdsCarried = own->holdsCarried;
    self->mediumBefore = body->medium;
    body->medium = 1;
    self->gravityScaleBefore = body->gravityScale;
    body->gravityScale = 0.0f;
    Common_util_82540DF0(&self->steering, &own->steering);
    Common_util_825410B0(&self->steeredSpeed, body);
    Common_util_8253FE40(&self->flagPressState, &own->flagPressState);
    self->boltHeadState = {StateByName(own->boltHeadState), own->boltHeadButtons};
    self->offFloorState = {StateByName(own->offFloorState), own->offFloorIgnoresMovable, own->offFloorIgnoresTarget};
    self->waterTopState = StateByName(own->waterTopState);
    Common_util_821D3438(&self->interactions, &own->interactions);
    SetFlag(body, kActorBodyFlagIsStanding);
    SetFlag(body, kActorBodyFlagIsWaterBased);
    body->leftStickByCamera = 0;
    body->rightStickByCamera = 0;
    PushAcceleration(body, own->accelerationScale);
    PushTurnRecords(body);
    Common_util_8227C5C0(body, own->turnScale);
    if (body->capsule)
        body->capsule->targetTurn = kOnItsFront;
    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    SetOffset(entity, Vec4{0.0f, own->offsetUp, 0.0f, 0.0f});
    if (self->holdsCarried)
        HoldCarried(body);
    ShowAirBubbles(entity, true);
    return 1;
}

// 0x82474CA0
void entityStateSwimStill_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateSwimStill*>(object);
    EntityAC8* const body = self->body;
    Entity* const entity = body->entity;
    SetOffset(entity, Vec4{});
    ClearFlag(body, kActorBodyFlagIsStanding);
    ClearFlag(body, kActorBodyFlagIsWaterBased);
    if (self->holdsCarried)
        ReleaseCarried(body);
    if (self->activeFlag)
        ClearFlag(body, self->activeFlag);
    if (body->capsule)
        body->capsule->targetTurn = kUpright;
    body->medium = self->mediumBefore;
    body->gravityScale = self->gravityScaleBefore;
    PopTurnRecords(body);
    PopAcceleration(body);
    ShowAirBubbles(entity, false);
}

// 0x82475110. Which animation goes with the stick, 0 for the still one.
int32_t entityStateSwimStill_Slot5_helper(const ActorState* state, const float* stick)
{
    const auto* const self = static_cast<const EntityStateSwimStill*>(state);
    if (self->animations[2] && stick[0] >= 0.1f)
        return 2;
    if (self->animations[1] && stick[0] <= -0.1f)
        return 1;
    if (self->animations[3] && stick[1] >= 0.1f)
        return 3;
    return self->animations[4] && stick[1] <= -0.1f ? 4 : 0;
}

// 0x82474E20. Editing a vehicle, it turns toward it by itself.
void entityStateSwimStill_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateSwimStill*>(object);
    self->runTime += entity->frameTime;
    Common_util_822302C8(body);
    float stick[2];
    Common_util_82230888(entity, pad, stick, 0);
    if (Flag(body, kActorBodyFlagIsEditingVehicle) && body->entity->targetVehicle)
    {
        constexpr float kEnough = 0.17453292f;
        const float yaw = avatar_YawDeltaToAvatar(entity, body->entity->targetVehicle);
        if (yaw > kEnough)
            stick[0] = -Math_Remap(yaw, 0.0f, kPi, 0.60000002f, 1.0f);
        else if (yaw < -kEnough)
            stick[0] = Math_Remap(-yaw, 0.0f, kPi, 0.60000002f, 1.0f);
    }
    Common_util_82540E68(body, stick, &self->steering);
    Common_util_82540F98(body, stick, &self->steering);
    Common_util_82541138(&self->steeredSpeed, body, pad, 0);
    Common_util_82230320(self, nullptr);
    if (Common_util_821F3368(entity, self, pad, &self->interactions))
        return;
    if (self->offFloorState.state && Common_util_82540248(self, &self->offFloorState))
        return;
    int32_t found = 0;
    if (Common_util_821F3260(self, pad, &self->boltHeadState, &found))
        return;
    if (!found && Common_util_821F2E00(self, pad, &self->flagPressState))
        return;
    if (Common_util_82540360(self, &self->waterTopState))
        return;
    if (self->swimState && (Sample(pad).buttons & self->steering.boostButtons))
    {
        self->nextState = self->swimState;
        return;
    }
    if (self->animationIndex && !self->interruptsAnimations && !PrimaryCrossed(entity, 1.0f))
        return;
    const int32_t next = entityStateSwimStill_Slot5_helper(self, stick);
    if (next == self->animationIndex)
        return;
    Common_util_821C5848(body->entity, self->animations[next]);
    self->animationIndex = next;
}

// 0x824750E8
void entityStateSwimStill_Slot6(Object* object, EntityAC8*, Entity*, GameWorld*)
{
    auto* const self = static_cast<EntityStateSwimStill*>(object);
    StepFlip(self, &self->interactions);
}

// 0x824747D8
const ObjectClass* EntityStateSwimStill_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateSwimStill_GetSize, entityStateSwimStill_Init,
                                                entityStateSwimStill_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateSwimStill_Slot5,
                                               entityStateSwimStill_Slot6};
    return &objectClass;
}

namespace
{
struct EntityStateSwimSurface : ActorState
{
    struct Band
    {
        const EntityAnimEntry* animation; // 0x00
        float slowAnimationSpeed;         // 0x04, how fast it plays at the band's slowest
        float fastAnimationSpeed;         // 0x08, and at its fastest
        float fastestSpeed;               // 0x0C, how fast that is
    };

    int32_t stopState;              // 0x60, the state stopping changes to
    int32_t pushState;              // 0x64, and running into a wall
    float maxStickAmount;           // 0x68, the most the stick steers it
    int32_t bandCount;              // 0x6C, how many bands it has
    int32_t bandIndex;              // 0x70, the one it's in
    Band bands[2];                  // 0x74
    int32_t stopsAtAnySpeed;        // 0x94, set, it stops however fast it still is
    int32_t goesForward;            // 0x98, set, it goes the way it faces past forwardStickAmount
    float forwardStickAmount;       // 0x9C
    int32_t activeFlag;             // 0xA0, a flag it sets
    StateButtons leaveWaterState;   // 0xA4
    StateButtons ceilingPressState; // 0xAC
    StateOffFloor offFloorState;    // 0xB4
    StateInteractions interactions; // 0xC0
    int32_t mediumBefore;           // 0xEC, the body's medium from before
    float minVelocityYBefore;       // 0xF0, its minVelocityY
    float gravityScaleBefore;       // 0xF4, and its gravityScale
};
struct EntityStateSwimSurfaceParams : ActorStateParams
{
    struct Band
    {
        char animation[0x40];     // 0x00
        float fastAnimationSpeed; // 0x40
        float slowAnimationSpeed; // 0x44
        float fastestSpeed;       // 0x48
    };

    Band bands[2];                        // 0xA8
    char stopState[0x40];                 // 0x140
    char pushState[0x40];                 // 0x180
    char activeFlag[0x40];                // 0x1C0
    float gravityScale;                   // 0x200
    float minVelocityY;                   // 0x204
    int32_t stopsAtAnySpeed;              // 0x208
    int32_t hasStepAssist;                // 0x20C
    float maxStickAmount;                 // 0x210
    int32_t goesForward;                  // 0x214
    float forwardStickAmount;             // 0x218
    float bodyUp;                         // 0x21C, how high its body sits
    char leaveWaterState[0x40];           // 0x220
    uint32_t leaveWaterButtons;           // 0x260
    char ceilingPressState[0x40];         // 0x264
    uint32_t ceilingPressButtons;         // 0x2A4
    char offFloorState[0x40];             // 0x2A8
    int32_t offFloorIgnoresMovable;       // 0x2E8
    int32_t offFloorIgnoresTarget;        // 0x2EC
    StateInteractionsParams interactions; // 0x2F0
    uint8_t unk3FC[4];
};
static_assert(sizeof(EntityStateSwimSurfaceParams) == 0x400);

void SetStepAssist(EntityAC8_6F8* physics, bool on)
{
    if (on)
        physics->flags |= kStepAssist;
    else
        physics->flags &= ~kStepAssist;
}
} // namespace

// 0x824751A8. The Xbox gives its own 248 bytes.
void entityStateSwimSurface_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateSwimSurface);
    sizes->paramsSize = sizeof(EntityStateSwimSurfaceParams);
}

// 0x82475798. Plays the animation of the band its speed is in, as fast as it goes.
void entityStateSwimSurface_UpdateSpeedBandAnim(ActorState* state, EntityAC8* body)
{
    auto* const self = static_cast<EntityStateSwimSurface*>(state);
    Entity* const entity = body->entity;
    const float speed = LengthXZ(entity->velocity);
    int32_t band = 0;
    while (band < self->bandCount && speed >= self->bands[band].fastestSpeed)
        ++band;
    if (band >= self->bandCount)
        band = self->bandCount - 1;
    if (band != self->bandIndex)
    {
        entity->keepsAnimTime = 1;
        Common_util_821C5848(entity, self->bands[band].animation);
        self->bandIndex = band;
    }
    const EntityStateSwimSurface::Band& now = self->bands[self->bandIndex];
    const float from = self->bandIndex ? self->bands[self->bandIndex - 1].fastestSpeed : 0.0f;
    const float to = std::min(now.fastestSpeed, body->carrySpeedScale * body->speedLimitScale * body->speedScale * body->surfaceSwimSpeed);
    Actor_SetAnimSlotSpeed(entity, 0,
                           Math_Remap(speed, from, to, now.slowAnimationSpeed, now.fastAnimationSpeed) * (body->baseRunSpeed / TopSpeed(body)));
}

// 0x82475230
int32_t entityStateSwimSurface_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateSwimSurface*>(object);
    const auto* const own = static_cast<const EntityStateSwimSurfaceParams*>(params);
    EntityAC8* const body = self->body;
    Entity* const entity = body->entity;
    self->bandCount = 0;
    while (self->bandCount < 2 && own->bands[self->bandCount].animation[0])
        ++self->bandCount;
    for (int32_t i = 0; i < self->bandCount; ++i)
    {
        const EntityStateSwimSurfaceParams::Band& band = own->bands[i];
        self->bands[i] = {Common_util_8229BE40(entity, band.animation, body->hasAnimationSuffix ? body->animationSuffix : nullptr), band.slowAnimationSpeed,
                          band.fastAnimationSpeed, band.fastestSpeed};
    }
    self->bandIndex = 0;
    self->stopState = StateByName(own->stopState);
    self->pushState = StateByName(own->pushState);
    self->stopsAtAnySpeed = IsLocal(entity) ? own->stopsAtAnySpeed : 0;
    self->maxStickAmount = own->maxStickAmount;
    self->goesForward = own->goesForward;
    self->forwardStickAmount = own->forwardStickAmount;
    self->activeFlag = FlagByName(own->activeFlag);
    self->leaveWaterState = {StateByName(own->leaveWaterState), own->leaveWaterButtons};
    self->ceilingPressState = {StateByName(own->ceilingPressState), own->ceilingPressButtons};
    self->offFloorState = {StateByName(own->offFloorState), own->offFloorIgnoresMovable, own->offFloorIgnoresTarget};
    Common_util_821D3438(&self->interactions, &own->interactions);
    SetFlag(body, kActorBodyFlagIsSwimming);
    SetFlag(body, kActorBodyFlagIsSwimmingSurface);
    SetFlag(body, kActorBodyFlagIsWaterBased);
    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    self->mediumBefore = body->medium;
    body->medium = 1;
    self->minVelocityYBefore = body->minVelocityY;
    body->minVelocityY = own->minVelocityY;
    self->gravityScaleBefore = body->gravityScale;
    body->gravityScale = own->gravityScale;
    if (EntityAC8_6F8* const physics = body->capsule)
    {
        SetStepAssist(physics, own->hasStepAssist != 0);
        physics->targetTurn = kOnItsFront;
        physics->targetOffset = Vec4{0.0f, own->bodyUp, 0.0f, 0.0f};
    }
    Common_util_821C5848(entity, self->bands[self->bandIndex].animation);
    body->ignoresRootMotion = 1;
    body->leftStickByCamera = 1;
    body->rightStickByCamera = 0;
    entityStateSwimSurface_UpdateSpeedBandAnim(self, body);
    return 1;
}

// 0x824755B8
void entityStateSwimSurface_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateSwimSurface*>(object);
    EntityAC8* const body = self->body;
    if (EntityAC8_6F8* const physics = body->capsule)
    {
        physics->targetTurn = kUpright;
        physics->targetOffset = Vec4{};
        SetStepAssist(physics, false);
    }
    if (self->activeFlag)
        ClearFlag(body, self->activeFlag);
    ClearFlag(body, kActorBodyFlagIsSwimming);
    ClearFlag(body, kActorBodyFlagIsSwimmingSurface);
    ClearFlag(body, kActorBodyFlagIsWaterBased);
    body->medium = self->mediumBefore;
    body->minVelocityY = self->minVelocityYBefore;
    body->ignoresRootMotion = 0;
    body->gravityScale = self->gravityScaleBefore;
}

// 0x82475908. Whether it changes state.
bool entityStateSwimSurface_Slot5_helper(ActorState* state, const WorldPad* pad)
{
    auto* const self = static_cast<EntityStateSwimSurface*>(state);
    EntityAC8* const body = self->body;
    Entity* const entity = body->entity;
    if ((self->offFloorState.state && Common_util_82540248(self, &self->offFloorState)) ||
        Common_util_82540040(self, pad, &self->leaveWaterState) || Common_util_825403D8(self, pad, &self->ceilingPressState) ||
        Common_util_821F3368(entity, self, pad, &self->interactions))
        return true;
    if (!self->stopState || body->targetVelocity[0] * body->targetVelocity[0] + body->targetVelocity[2] * body->targetVelocity[2] != 0.0f)
        return false;
    const Vec4& velocity = entity->velocity;
    if (velocity.x * velocity.x + velocity.z * velocity.z > 1.0f && !self->stopsAtAnySpeed)
        return false;
    self->nextState = self->stopState;
    return true;
}

// 0x82541660
void entityStateTreadWater_util(Entity* entity, bool still, bool always)
{
    if (!entity->isPlayerNear)
        return;
    GameWorld* const world = entity->world;
    const float time = world->clock.time;
    WorldPartFE8_Entry* const decals = FnTable821007C8_80_helper(world, 1);
    Matrix44 matrix = *Matrix4_GetIdentity();
    const Vec4 position = entity->position;
    const float chance = still ? 0.02f : 0.60000002f;
    if (Random() > chance * (entity->frameTime * kXboxFrameRate) && !always)
        return;
    if (still)
    {
        TargetShape shape;
        Common_util_82237268(entity, &shape);
        const float least = shape.radius * 1.8f;
        const float size = (shape.radius * 2.2f - least) * Random() + least;
        const float x = Random() * 0.40000001f + position.x - 0.2f;
        const float z = Random() * 0.40000001f + position.z - 0.2f;
        const float life = Random() * 2.0f + 6.0f;
        matrix.r[3] = Vec4{x, position.y, z, 1.0f};
        FnTable821007C8_util_821CE068(decals, &matrix.r[0].x, size, 2.0f, size, 0.60000002f, time, life, 0.2f, 0.0f,
                                      0);
        return;
    }
    const float size = Random() * 0.64999998f + 0.34999999f;
    const float x = Random() * 2.0f + position.x - 1.0f;
    const float z = Random() * 2.0f + position.z - 1.0f;
    const float life = Random() + 2.0f;
    const float start = Random() * 0.15000001f + time;
    matrix.r[3] = Vec4{x, position.y, z, 1.0f};
    FnTable821007C8_util_821CE068(decals, &matrix.r[0].x, size, 1.5f, size, 0.60000002f, start, life, 0.0f, 0.5f, 1);
}

// 0x82475680
void entityStateSwimSurface_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateSwimSurface*>(object);
    self->runTime += entity->frameTime;
    Common_util_82230808(body, pad, self->maxStickAmount, 0, 0, 0, 0, self->forwardStickAmount, self->goesForward);
    entityStateSwimSurface_UpdateSpeedBandAnim(self, body);
    if (!entityStateSwimSurface_Slot5_helper(self, pad))
        entityStateTreadWater_util(entity, false, false);
}

// 0x82475710
void entityStateSwimSurface_Slot6(Object* object, EntityAC8*, Entity*, GameWorld*)
{
    auto* const self = static_cast<EntityStateSwimSurface*>(object);
    if (!StepFlip(self, &self->interactions) && self->pushState && Common_util_825407A0(self, 0))
        self->nextState = self->pushState;
}

// 0x824751C0
const ObjectClass* EntityStateSwimSurface_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateSwimSurface_GetSize, entityStateSwimSurface_Init,
                                                entityStateSwimSurface_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateSwimSurface_Slot5,
                                               entityStateSwimSurface_Slot6};
    return &objectClass;
}

namespace
{
struct EntityStateTreadWater : ActorState
{
    int32_t moveState;              // 0x60, the state the stick changes to
    float targetYaw;                // 0x64, the yaw it turns to
    int32_t activeFlag;             // 0x68, a flag it sets
    int32_t unk6C;                  // 0x6C
    int32_t turnState;              // 0x70, the state it turns with
    StateButtons leaveWaterState;   // 0x74
    StateButtons ceilingPressState; // 0x7C
    StateOffFloor offFloorState;    // 0x84
    StateInteractions interactions; // 0x90
    int32_t mediumBefore;           // 0xBC, the body's medium from before
    float gravityScaleBefore;       // 0xC0, and its gravityScale
};
struct EntityStateTreadWaterParams : ActorStateParams
{
    char moveState[0x40];  // 0xA8
    float gravityScale;    // 0xE8
    float bodyUp;          // 0xEC, how high its body sits
    int32_t hasStepAssist; // 0xF0
    char activeFlag[0x40]; // 0xF4
    int32_t unk134;
    char turnState[0x40];                 // 0x138
    char leaveWaterState[0x40];           // 0x178
    uint32_t leaveWaterButtons;           // 0x1B8
    char ceilingPressState[0x40];         // 0x1BC
    uint32_t ceilingPressButtons;         // 0x1FC
    char offFloorState[0x40];             // 0x200
    int32_t offFloorIgnoresMovable;       // 0x240
    int32_t offFloorIgnoresTarget;        // 0x244
    StateInteractionsParams interactions; // 0x248
    uint8_t unk354[4];
};
static_assert(sizeof(EntityStateTreadWaterParams) == 0x358);
} // namespace

// 0x82477638. The Xbox gives its own 196 bytes.
void entityStateTreadWater_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateTreadWater);
    sizes->paramsSize = sizeof(EntityStateTreadWaterParams);
}

// 0x824776C0
int32_t entityStateTreadWater_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateTreadWater*>(object);
    const auto* const own = static_cast<const EntityStateTreadWaterParams*>(params);
    EntityAC8* const body = self->body;
    Entity* const entity = body->entity;
    self->moveState = StateByName(own->moveState);
    self->activeFlag = FlagByName(own->activeFlag);
    self->mediumBefore = body->medium;
    body->medium = 1;
    self->gravityScaleBefore = body->gravityScale;
    body->gravityScale = own->gravityScale;
    self->turnState = StateByName(own->turnState);
    self->leaveWaterState = {StateByName(own->leaveWaterState), own->leaveWaterButtons};
    self->ceilingPressState = {StateByName(own->ceilingPressState), own->ceilingPressButtons};
    self->offFloorState = {StateByName(own->offFloorState), own->offFloorIgnoresMovable, own->offFloorIgnoresTarget};
    Common_util_821D3438(&self->interactions, &own->interactions);
    SetFlag(body, kActorBodyFlagIsStanding);
    SetFlag(body, kActorBodyFlagIsWaterBased);
    body->leftStickByCamera = 1;
    body->rightStickByCamera = 0;
    body->knockDownCount = 0;
    if (EntityAC8_6F8* const physics = body->capsule)
    {
        physics->targetOffset = Vec4{0.0f, own->bodyUp, 0.0f, 0.0f};
        SetStepAssist(physics, own->hasStepAssist != 0);
    }
    float facing[3];
    Common_util_82217FD0(entity, facing);
    self->targetYaw = facing[1];
    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    self->unk6C = own->unk134 ? 1 : body->unk3D0;
    if (body->physicsKind == 1)
    {
        const float angles[3] = {0.0f, facing[1], 0.0f};
        body->mover->goalRotation = Quat_Normalize(Quat_FromEuler(angles));
        body->mover->hasGoalRotation = 1;
    }
    entityStateTreadWater_util(entity, true, true);
    return 1;
}

// 0x82477DE8
void entityStateTreadWater_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateTreadWater*>(object);
    EntityAC8* const body = self->body;
    ClearFlag(body, kActorBodyFlagIsStanding);
    ClearFlag(body, kActorBodyFlagIsWaterBased);
    if (self->activeFlag)
        ClearFlag(body, self->activeFlag);
    body->medium = self->mediumBefore;
    body->gravityScale = self->gravityScaleBefore;
    if (EntityAC8_6F8* const physics = body->capsule)
    {
        physics->targetOffset = Vec4{};
        SetStepAssist(physics, false);
    }
    if (body->physicsKind == 1 && body->mover)
        body->mover->hasGoalRotation = 0;
}

// 0x82477EB8
void entityStateTreadWater_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateTreadWater*>(object);
    self->runTime += entity->frameTime;
    Common_util_82230320(self, nullptr);
    if (Common_util_821F3368(entity, self, pad, &self->interactions))
        return;
    if (self->offFloorState.state && Common_util_82540248(self, &self->offFloorState))
        return;
    if (Common_util_82540040(self, pad, &self->leaveWaterState) || Common_util_825403D8(self, pad, &self->ceilingPressState))
        return;
    const float turn = std::fabs(Common_util_8222E370(body, entity, pad, 0, &self->targetYaw));
    if (self->moveState && !StickIdle(pad, entity) && turn < kSixthPi)
        self->nextState = self->moveState;
    else if (self->turnState && turn > kSixthPi)
        self->nextState = self->turnState;
    else
        entityStateTreadWater_util(entity, true, false);
}

// 0x82478018
void entityStateTreadWater_Slot6(Object* object, EntityAC8*, Entity*, GameWorld*)
{
    auto* const self = static_cast<EntityStateTreadWater*>(object);
    StepFlip(self, &self->interactions);
}

// 0x82477650
const ObjectClass* EntityStateTreadWater_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateTreadWater_GetSize, entityStateTreadWater_Init,
                                                entityStateTreadWater_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateTreadWater_Slot5,
                                               entityStateTreadWater_Slot6};
    return &objectClass;
}
