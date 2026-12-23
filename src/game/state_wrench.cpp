#include "game/state_wrench.h"

#include <algorithm>
#include <cmath>

#include "core/string_util.h"
#include "game/avatar_callouts.h"
#include "game/avatars_showdown_town.h"
#include "game/avatars_world_of_sport.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/game_mode.h"
#include "game/profiles.h"
#include "game/script_conditions.h"
#include "game/state_common.h"
#include "game/state_util.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"
#include "game/worlds.h"

using namespace actor_state;

namespace
{
constexpr int32_t kStateDrop = 43;
constexpr int32_t kWrenchMissed = 1;
constexpr int32_t kWrenchTurns = 2;
constexpr int32_t kCallout68 = 68; // as it takes hold
constexpr int32_t kCallout69 = 69; // as it lets go
constexpr float kDegree = 0.017453292f;
constexpr float kTurn = 6.2831855f;
constexpr float kOverTurn = 0.15915494f;
constexpr float kStickOut = 0.6f;

struct EntityStateWrenchIt : ActorState
{
    int32_t afterState;      // 0x60, the state after
    uint32_t releaseButtons; // 0x64, the buttons that end it
    uint8_t unk68[8];
    int32_t phase;               // 0x70, the phase
    int32_t hasSteering;         // 0x74, set while steering is
    StickSteering steering;      // 0x78
    SteeredSpeed steeredSpeed;   // 0xB0
    int32_t fallState;           // 0xB8, the state over a drop
    float stepDelay;             // 0xBC, how long the stick waits between steps
    int32_t playsFirstAnimation; // 0xC0, set when firstAnimation is next, clear when secondAnimation is
    char firstAnimation[0x40];   // 0xC4, an animation
    char secondAnimation[0x40];  // 0x104, the other
    Entity* boltHead;            // 0x144, the bolt head
    int32_t turnsInSteps;        // 0x148, set for one turned a step at a time
    int32_t stickIsOut;          // 0x14C, set while the stick is out
    int32_t turnDirection;       // 0x150, the way it's turned, 0 until that's known
    float startTurnedAngle;      // 0x154, how far it had turned as startStickAngle was set
    float startStickAngle;       // 0x158, the stick's angle as it started
    float lastStickAngle;        // 0x15C, and the last
    int32_t fullTurns;           // 0x160, the full turns
    uint8_t unk164[4];
    int32_t holdsBoltHead;    // 0x168, set while it holds the bolt head
    int32_t ignoresStick;     // 0x16C, set, the stick is left alone
    int32_t isOver;           // 0x170, set, it's over
    int32_t hasStandPosition; // 0x174, set with the two below
    Vec4 standPosition;       // 0x180, where it goes to turn it
    Vec4 standRotation;       // 0x190, and its rotation there
    GravityGunBeam* lightning; // 0x1A0, its bolts of light to the bolt head
    int32_t holdsCarried; // 0x1A4, set while it holds what it carries
    float turnedAngle;    // 0x1A8, how far it has turned
    float targetAngle;    // 0x1AC, and is to
};
struct EntityStateWrenchItParams : ActorStateParams
{
    char firstAnimation[0x40];  // 0xA8
    char secondAnimation[0x40]; // 0xE8
    char afterState[0x40];      // 0x128
    uint32_t releaseButtons;    // 0x168
    AssetId steering;           // 0x16C
};
static_assert(sizeof(EntityStateWrenchItParams) == 0x170);

// The angle from 0 up to a full turn.
float FullAngle(float angle)
{
    const float turns = angle * kOverTurn;
    return (turns - static_cast<float>(std::nearbyint(turns - 0.4999999))) * kTurn;
}

// Asks the rumble of the entity's player for at least these levels.
void Rumble(const Entity* entity, float first, float second)
{
    if (!Common_util_82206CB0(entity) || !Common_util_822012A8(entity))
        return;
    RumbleMotors& pad = g_rumbleMotors[entity->player->padIndex];
    pad.requestedLevels[0] = std::max(pad.requestedLevels[0], first);
    pad.requestedLevels[1] = std::max(pad.requestedLevels[1], second);
}

bool IsSwimming(const EntityAC8* body)
{
    return body->bodyMode >= 3 && body->bodyMode <= 4;
}

// Lets go of the stick's angle.
void ForgetStick(EntityStateWrenchIt* self)
{
    self->stickIsOut = 0;
    self->turnDirection = 0;
    self->startStickAngle = 0.0f;
    self->fullTurns = 0;
    self->targetAngle = 0.0f;
}
} // namespace

// 0x8247A8C8. The Xbox gives its own 432 bytes.
void entityStateWrenchIt_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateWrenchIt);
    sizes->paramsSize = sizeof(EntityStateWrenchItParams);
}

// 0x8247A950
int32_t entityStateWrenchIt_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateWrenchIt*>(object);
    const auto* const own = static_cast<const EntityStateWrenchItParams*>(params);
    EntityAC8* const body = self->body;
    Entity* const entity = body->entity;
    String_CopyTruncated(self->firstAnimation, sizeof(self->firstAnimation), own->firstAnimation);
    String_CopyTruncated(self->secondAnimation, sizeof(self->secondAnimation), own->secondAnimation);
    self->afterState = StateByName(own->afterState);
    self->releaseButtons = own->releaseButtons;
    self->ignoresStick = 0;
    self->isOver = 0;
    self->hasSteering = Common_util_82540DF0(&self->steering, &own->steering);
    Common_util_825410B0(&self->steeredSpeed, body);
    if (!IsSwimming(body))
        self->fallState = kStateDrop;
    else if (body->capsule)
        body->capsule->targetTurn = Vec4{0.70710701f, 0.0f, 0.0f, 0.70710701f};
    SetFlag(body, kActorBodyFlagWrenchItActive);
    body->leftStickByCamera = 0;
    body->rightStickByCamera = 0;
    PutStepAssist(body, true);

    self->boltHead = static_cast<Entity*>(entity->talkTarget);
    WorldMessageBoltHeadLockOn message;
    WorldMessage_Init(&message, kObjMsgBanjoBoltHeadLockOn);
    message.turner = self;
    Send(self->boltHead, &message);
    if (message.canBeTurned)
    {
        entityStateDriveVehicle_util_82265BD0(entity, self->playsFirstAnimation ? self->firstAnimation : self->secondAnimation,
                                              body->hasAnimationSuffix ? body->animationSuffix : nullptr);
        self->phase = kWrenchTurns;
        self->holdsBoltHead = 1;
        self->playsFirstAnimation ^= 1;
        self->hasStandPosition = message.hasStandPosition;
        self->turnsInSteps = message.turnsInSteps;
        if (message.hasStandPosition)
        {
            self->standPosition = message.standPosition;
            self->standRotation = message.standRotation;
        }
        self->lightning = new GravityGunBeam(entity->world, entity, self->boltHead, 0, 1, 0, true, nullptr, false);
        Common_util_82223698(entity, kCallout68, nullptr);
        if (EntityAC8_800* const carried = body->buddy)
        {
            if (!carried->holdCount)
            {
                carried->hidesForCarry = 1;
                carried->fadesAfterStart = 0;
            }
            ++carried->holdCount;
        }
        self->holdsCarried = 1;
    }
    else
    {
        self->phase = kWrenchMissed;
    }
    if (self->hasStandPosition)
        Common_util_82279770(body, &self->standPosition, &self->standRotation);
    ++entity->world->scriptRequests.holdCount;
    return 1;
}

// 0x8247AC88
void entityStateWrenchIt_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateWrenchIt*>(object);
    EntityAC8* const body = self->body;
    Entity* const entity = body->entity;
    --entity->world->scriptRequests.holdCount;
    if (self->holdsBoltHead)
    {
        WorldMessage message;
        WorldMessage_Init(&message, kObjMsgBanjoBoltHeadRelease);
        Send(self->boltHead, &message);
        self->holdsBoltHead = 0;
    }
    if (IsSwimming(body) && body->capsule)
        body->capsule->targetTurn = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    if (self->lightning)
    {
        GravityGunBeam_Stop(self->lightning);
        self->lightning = nullptr;
        Common_util_82223698(entity, kCallout69, nullptr);
    }
    if (self->holdsCarried)
    {
        ReleaseCarried(body);
        self->holdsCarried = 0;
    }
    ClearFlag(body, kActorBodyFlagWrenchItActive);
    if (body->placesCamera)
    {
        body->cameraJumps = 1;
        body->releasesCamera = 1;
    }
    ClearStepAssist(body);
}

// 0x8247B0E0. Lets go and goes on to the state after.
void entityStateWrenchIt_shared(EntityStateWrenchIt* self, EntityAC8* body)
{
    Entity* const entity = body->entity;
    if (self->lightning)
    {
        GravityGunBeam_Stop(self->lightning);
        self->lightning = nullptr;
        Common_util_82223698(entity, kCallout69, nullptr);
    }
    if (self->holdsCarried)
    {
        ReleaseCarried(body);
        self->holdsCarried = 0;
    }
    self->nextState = self->afterState;
}

// 0x8247AFB8
void entityStateWrenchIt_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntityStateWrenchIt*>(object);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgBanjoBoltHeadActivated)
    {
        const auto* const activated = static_cast<const WorldMessageBoltHeadActivated*>(message);
        self->ignoresStick = activated->keepsHold;
        if ((!activated->canTurnAgain || activated->releasesTurner) && !activated->keepsHold)
        {
            self->stickIsOut = 0;
            self->isOver = 1;
        }
    }
    else if (type == kObjMsgBanjoBoltHeadRelease)
    {
        if (self->holdsBoltHead)
        {
            self->holdsBoltHead = 0;
            entityStateWrenchIt_shared(self, self->body);
        }
    }
    else
    {
        actorState_HandleMessage(object, message);
    }
}

// 0x8247B708. Tells the bolt head how far it has turned; false once that's over.
bool entityStateWrenchIt_Slot5_helper_8247B708(EntityStateWrenchIt* self, float turned, int32_t step)
{
    WorldMessageBoltHeadProgress message;
    WorldMessage_Init(&message, kObjMsgBanjoBoltHeadProgress);
    message.turns = static_cast<float>(self->fullTurns) + turned;
    message.isStep = step;
    message.isReversed = self->turnDirection < 0;
    Send(self->boltHead, &message);
    return !message.isOver;
}

// 0x8247B158. Turns one that goes a step at a time; true once that's over.
bool entityStateWrenchIt_Slot5_helper_8247B158(EntityStateWrenchIt* self, const WorldPad* pad, EntityAC8* body,
                                               Entity* entity)
{
    constexpr float kBetweenSteps = 0.4f;
    if (std::fabs(WrapAngle(self->turnedAngle - self->targetAngle)) > kDegree)
        Rumble(entity, 0.2f, 0.3f);
    if (self->stepDelay != 0.0f)
        self->stepDelay = CountDown(self->stepDelay, entity->frameTime);
    float stick[2];
    Common_util_82230888(body->entity, pad, stick, 0);
    if (self->stepDelay > 0.0f)
        return false;
    if (std::fabs(stick[0]) >= kStickOut)
    {
        self->stepDelay = kBetweenSteps;
        WorldMessageBoltHeadCombo message;
        WorldMessage_Init(&message, kObjMsgBanjoBoltHeadNextComboDigit);
        message.direction = stick[0] >= 0.0f ? 1 : -1;
        Send(self->boltHead, &message);
        if (message.isOver)
            return true;
    }
    if (std::fabs(stick[1]) < kStickOut)
        return false;
    self->stepDelay = kBetweenSteps;
    WorldMessageBoltHeadCombo message;
    WorldMessage_Init(&message, kObjMsgBanjoBoltHeadNextComboIndex);
    message.direction = stick[1] >= 0.0f ? 1 : -1;
    Send(self->boltHead, &message);
    self->targetAngle += (stick[1] >= 0.0f ? 1.0f : -1.0f) * kHalfPi;
    return message.isOver != 0;
}

// 0x8247B370. Turns it with the stick going round, and never ends it.
bool entityStateWrenchIt_Slot5_helper_8247B370(EntityStateWrenchIt* self, const WorldPad* pad, Entity* entity)
{
    float stick[2];
    Common_util_82230888(entity, pad, stick, 0);
    if (std::sqrt(stick[0] * stick[0] + stick[1] * stick[1]) < kStickOut)
    {
        ForgetStick(self);
        entityStateWrenchIt_Slot5_helper_8247B708(self, 0.0f, 0);
        return false;
    }
    const bool idle = stick[0] == 0.0f && stick[1] == 0.0f;
    const float angle = FullAngle(idle ? 0.0f : Math_Atan2(stick[1], stick[0]));
    if (!self->stickIsOut)
    {
        self->startTurnedAngle = 0.0f;
        self->startStickAngle = angle;
        self->turnDirection = 0;
        self->lastStickAngle = angle;
        self->stickIsOut = 1;
        self->targetAngle = 0.0f;
        self->fullTurns = 0;
    }
    if (!self->turnDirection)
    {
        const float turned = WrapAngle(angle - self->startStickAngle);
        if (std::fabs(turned) >= kDegree)
        {
            self->lastStickAngle = angle;
            self->turnDirection = turned >= 0.0f ? 1 : -1;
        }
    }
    if (self->turnDirection)
    {
        const float step = WrapAngle(angle - self->lastStickAngle);
        if (std::fabs(step) >= kDegree)
        {
            Rumble(entity, 0.1f, 0.2f);
            if ((step >= 0.0f ? 1 : -1) == self->turnDirection)
            {
                const bool past = WrapAngle(angle - self->startStickAngle) >= 0.0f;
                const bool wasPast = WrapAngle(self->lastStickAngle - self->startStickAngle) >= 0.0f;
                const bool forward = self->turnDirection >= 0;
                self->lastStickAngle = angle;
                if (past == forward && wasPast != forward)
                {
                    entityStateWrenchIt_Slot5_helper_8247B708(self, 1.0f, 1);
                    ++self->fullTurns;
                }
            }
            else
            {
                self->turnDirection = 0;
                self->startTurnedAngle = self->turnedAngle;
                self->startStickAngle = angle;
                self->lastStickAngle = angle;
            }
        }
        self->targetAngle = self->startStickAngle - angle + self->startTurnedAngle;
        self->turnedAngle = self->targetAngle;
    }
    float turned = FullAngle(WrapAngle(angle - self->startStickAngle));
    if (self->turnDirection < 0)
        turned = kTurn - turned;
    else if (!self->turnDirection)
        turned = 0.0f;
    if (!entityStateWrenchIt_Slot5_helper_8247B708(self, turned * kOverTurn, 0))
        ForgetStick(self);
    return false;
}

// 0x8247B028
bool entityStateWrenchIt_Slot5_helper(EntityStateWrenchIt* self, const WorldPad* pad, EntityAC8* body,
                                      Entity* entity)
{
    if (self->holdsBoltHead && !(Sample(pad).pressed & self->releaseButtons))
    {
        bool over = false;
        if (self->isOver)
        {
            self->isOver = 0;
            over = true;
        }
        else if (self->turnsInSteps)
        {
            over = entityStateWrenchIt_Slot5_helper_8247B158(self, pad, body, entity);
        }
        else if (!self->ignoresStick)
        {
            over = entityStateWrenchIt_Slot5_helper_8247B370(self, pad, entity);
        }
        if (!over)
            return false;
        self->holdsBoltHead = 0;
    }
    entityStateWrenchIt_shared(self, body);
    return true;
}

// 0x8247ADB8
void entityStateWrenchIt_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateWrenchIt*>(object);
    constexpr float kFurthest = 10.0f;
    constexpr float kIndicatorHeight = 1.5f;
    constexpr float kTurnSpeed = 10.471975f;
    constexpr int32_t kIndicatorBoltHead = 110;
    constexpr int32_t kIndicatorStick = 111;
    self->runTime += entity->frameTime;
    if (!IsSwimming(body) && self->fallState && Common_util_821E8B38(self->body, 1.0f))
    {
        self->nextState = self->fallState;
        return;
    }
    if (self->holdsBoltHead)
    {
        if (Length3(Minus(entity->position, self->boltHead->position)) > kFurthest)
        {
            entityStateWrenchIt_shared(self, body);
            return;
        }
        Common_util_823D06F8(entity, kIndicatorBoltHead, reinterpret_cast<Object*>(self->boltHead), nullptr, 0);
        const Entity* const own = body->entity;
        Vec4 above = entity->position;
        above.y += own->modelScale * body->height * own->scaleY + kIndicatorHeight;
        Common_util_823D06F8(entity, kIndicatorStick, nullptr, &above, 0);
    }
    if (self->phase == kWrenchMissed)
    {
        self->nextState = self->afterState;
        return;
    }
    if (self->phase == kWrenchTurns)
    {
        if (Common_util_82230320(self, self->playsFirstAnimation ? self->firstAnimation : self->secondAnimation))
            self->playsFirstAnimation ^= 1;
        entityStateWrenchIt_Slot5_helper(self, pad, body, entity);
    }
    if (self->boltHead)
    {
        const Vec4 point = self->boltHead->position;
        Common_util_823A28E0(body, &point);
    }
    self->turnedAngle = Common_util_823665E0(self->turnedAngle, self->targetAngle, kTurnSpeed, entity->frameTime);
}

// 0x8247A8E0
const ObjectClass* EntityStateWrenchIt_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateWrenchIt_GetSize, entityStateWrenchIt_Init,
                                                entityStateWrenchIt_Destroy, entityStateWrenchIt_HandleMessage,
                                                nullptr},
                                               entityStateWrenchIt_Slot5,
                                               ObjectClass_DoNothing};
    return &objectClass;
}
