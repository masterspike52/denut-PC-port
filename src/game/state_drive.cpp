#include "game/state_drive.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/caff.h"
#include "core/inline_array.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/actor_body.h"
#include "game/actor_drone.h"
#include "game/actor_mind.h"
#include "game/actor_net_states.h"
#include "game/actuator.h"
#include "game/app.h"
#include "game/avatar.h"
#include "game/avatar_buggy.h"
#include "game/avatar_messages.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/challenges.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/entity_strategy.h"
#include "game/info_point_display.h"
#include "game/ingame_view.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/multiplayer.h"
#include "game/object_grid.h"
#include "game/player_camera.h"
#include "game/profiles.h"
#include "game/script_conditions.h"
#include "game/state_air.h"
#include "game/state_common.h"
#include "game/state_ground.h"
#include "game/state_util.h"
#include "game/ui.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_seats.h"
#include "game/vehicle_join.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/worlds.h"

using namespace actor_state;

namespace
{
constexpr uint32_t kFloorCounters = 63;
constexpr float kNoAngles[3] = {0.0f, 0.0f, 0.0f}; // kDefaultAngles
constexpr int kRewindDial = 4;                     // of an IngameView's sceneIds

enum DriveBuggyPhase : int32_t
{
    kBuggyLeft = 0,
    kBuggyWaits = 1, // for the buggy to be in the world
    kBuggyHopsOn = 2,
    kBuggyDrives = 3,
    kBuggyHopsOff = 4,
};
// What it plays while it drives.
enum DriveBuggyMode : int32_t
{
    kBuggyNone = 0,
    kBuggySteers = 1,
    kBuggyReacts = 2,
    kBuggyFidgets = 3,
};

struct EntityStateDriveBuggy : ActorState
{
    int32_t phase;         // 0x60, a DriveBuggyPhase
    int32_t mode;          // 0x64, a DriveBuggyMode
    float hopTimeLeft;     // 0x68, the time left of the hop
    float triggerTimer;    // 0x6C, half a second after the triggers were last pulled
    float idleTime;        // 0x70, how long it has been idle
    float fidgetDelay;     // 0x74, how long until it fidgets
    int32_t wantsReorient; // 0x78, set by objMsgId_Banjo_Actor_ReorientDrivenVehicle
    int32_t dialsShown;    // 0x7C, set while its player's crosshair and dials show
    int32_t cursorShown;   // 0x80, set while the crosshair's cursor does
    const EntityAnimEntry* hopOnAnimation;  // 0x84, hopping on
    const EntityAnimEntry* steerAnimation;  // 0x88, steering, from left to right
    float steerPosition;                    // 0x8C, where in that it is
    const EntityAnimEntry* hopOffAnimation; // 0x90, hopping off
    char steerAnimationName[0x40];          // 0x94, steerAnimation's name
    uint8_t unkD4[4];
    const EntityAnimEntry* moodAnimations[3]; // 0xD8, its moods
    // The buggy's own animations: 0xE4 steering, 0xE8 with its idle one, then hit on the right, left, front and rear.
    AssetId buggySteerAnimation;    // 0xE4
    AssetId buggyIdleAnimation;     // 0xE8
    AssetId buggyHitRightAnimation; // 0xEC
    AssetId buggyHitLeftAnimation;  // 0xF0
    AssetId buggyHitFrontAnimation; // 0xF4
    AssetId buggyHitRearAnimation;  // 0xF8
    float hopOffTime;               // 0xFC, how long hopping off takes
    float hopOnTime;                // 0x100, and hopping on
    float hopHeight;                // 0x104, how high it goes there
    char hitAnimationPrefix[0x40];  // 0x108, what the animations of being hit start with
    char idleAnimation[0x40];       // 0x148, its idle animation
    float minFidgetDelay;           // 0x188, the least and most it waits for that
    float maxFidgetDelay;           // 0x18C
    float driveScale;               // 0x190, its scale while it drives
    float scaleBefore;              // 0x194, its entity's own
    AvatarBuggy* buggy; // 0x198
    uint8_t unk19C[4];
    Vec4 seatPosition;   // 0x1A0, its seat on the buggy
    float seatAngles[3]; // 0x1B0, and the angles there
    uint8_t unk1BC[8];
    WorldPad* pad; // 0x1C4
    Entity* rider; // 0x1C8
    uint8_t unk1CC[8];
    int32_t isDriver; // 0x1D4, set while it's the buggy's driver
    uint8_t unk1D8[8];
    Vec4 hopFrom;           // 0x1E0, where it hops from
    float hopFromAngles[3]; // 0x1F0
    uint8_t unk1FC[4];
    Vec4 hopTo;              // 0x200, and to
    float hopToAngles[3];    // 0x210
    int32_t afterState;      // 0x21C, the state after
    uint32_t hopOffButtons;  // 0x220, the buttons to hop off
    int32_t waterAfterState; // 0x224, the state after in the water
    int32_t unk228;          // 0x228
    int32_t thrownState;     // 0x22C, the state it's thrown off into
    int32_t skipsCollision;  // 0x230, set while it has raised its body's noCollisionCount
    int32_t skipsHop;        // 0x234, set, it doesn't hop on but is there at once
    int32_t unk238;          // 0x238
};
struct EntityStateDriveBuggyParams : ActorStateParams
{
    AssetId carMove;                // 0xA8, how its body moves in a car, a plane and a boat
    AssetId planeMove;              // 0xAC
    AssetId boatMove;               // 0xB0
    char hopOnAnimation[0x40];      // 0xB4
    char steerAnimation[0x40];      // 0xF4
    char hopOffAnimation[0x40];     // 0x134
    float hopOffTime;               // 0x174
    float hopOnTime;                // 0x178
    float hopHeight;                // 0x17C
    float driveScale;               // 0x180
    char hitAnimationPrefix[0x40];  // 0x184
    char moodAnimations[3][0x40];   // 0x1C4
    char idleAnimation[0x40];       // 0x284
    float minFidgetDelay;           // 0x2C4
    float maxFidgetDelay;           // 0x2C8
    AssetId buggySteerAnimation;    // 0x2CC
    AssetId buggyIdleAnimation;     // 0x2D0
    AssetId buggyHitRightAnimation; // 0x2D4
    AssetId buggyHitLeftAnimation;  // 0x2D8
    AssetId buggyHitFrontAnimation; // 0x2DC
    AssetId buggyHitRearAnimation;  // 0x2E0
    char afterState[0x40];          // 0x2E4
    uint32_t hopOffButtons;         // 0x324
    char waterAfterState[0x40];     // 0x328
    int32_t unk368;
    char thrownState[0x40]; // 0x36C
    uint8_t unk3AC[8];
};
static_assert(sizeof(EntityStateDriveBuggyParams) == 0x3B4);

struct MoodReactionMessage : WorldMessage // objMsgId_Actor_MoodReaction
{
    int32_t mood; // 0x04, which
};

const char* Suffix(const ActorBody* body)
{
    return body->hasAnimationSuffix ? body->animationSuffix : nullptr;
}

Vec4 Mix(const Vec4& from, const Vec4& to, float t)
{
    return Add(from, Times(Minus(to, from), t));
}

float TotalScale(const Entity* entity)
{
    return entity->modelScale * entity->scaleZ;
}

// Takes the driver off the buggy, which stops.
void Release(AvatarBuggy* buggy)
{
    buggy->driver = nullptr;
    buggy->driverPad = nullptr;
    buggy->intendedDriver = nullptr;
    if (buggy->holdsNoCarry)
    {
        buggy->holdsNoCarry = 0;
        --buggy->noCarryCount;
    }
    entityAvatarBuggy_SetActiveState(buggy, 0);
}

void HideDials(EntityStateDriveBuggy* self, Entity* entity)
{
    if (self->dialsShown)
    {
        IngameView_SetCrossHairVisible(entity->player, 0, 0);
        IngameView_HideVehicleDials(entity->player);
        self->dialsShown = 0;
    }
    if (self->cursorShown)
    {
        Entity_ShowCrosshairCursor(entity, 0);
        IngameView_HideVehicleDials(entity->player);
        self->cursorShown = 0;
    }
}
} // namespace

// 0x82459380
void entityStateDriveBuggy_SetMode(EntityStateDriveBuggy* self, ActorBody* body, int32_t mode)
{
    self->mode = mode;
    const AssetId* own = nullptr;
    if (mode == kBuggySteers)
    {
        self->steerPosition = 0.5f;
        if (self->steerAnimation)
            Entity_PlayAnimEntry(body->entity, self->steerAnimation);
        Avatar_SetAnimLayerTime(body->entity, 0, self->steerPosition);
        own = &self->buggySteerAnimation;
    }
    else if (mode == kBuggyFidgets)
    {
        Entity_PlayAnimByName(body->entity, self->idleAnimation, Suffix(body));
        own = &self->buggyIdleAnimation;
    }
    if (own && self->buggy && *own)
    {
        avatar_PlayLoopedAnim(self->buggy, own, nullptr);
        Avatar_SetAnimLayerTime(self->buggy, 0, self->steerPosition);
    }
}

// 0x82458DA0
void entityStateDriveBuggy_SetPhase(EntityStateDriveBuggy* self, int32_t phase)
{
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    if (self->phase == kBuggyDrives)
    {
        if (self->buggy)
        {
            if (self->isDriver)
            {
                Release(self->buggy);
                self->isDriver = 0;
            }
            Entity_LeaveParent(entity, 0);
            Entity_SetRideAndSeat(entity, nullptr, nullptr);
        }
        actorBody_RemoveInvulnerability(body, kFloorCounters);
        self->mode = kBuggyNone;
    }

    self->phase = phase;
    AvatarBuggy* const buggy = self->buggy;
    switch (phase)
    {
    case kBuggyHopsOn:
        self->hopFrom = entity->position;
        Entity_GetWorldAngles(entity, self->hopFromAngles);
        if (self->hopOnAnimation)
            Entity_PlayAnimEntry(entity, self->hopOnAnimation);
        self->hopTimeLeft = self->hopOnTime;
        break;
    case kBuggyDrives:
        entity->rejectedBody = Caff_Address(buggy->rigidBody);
        if (self->skipsCollision && body->physicsKind == 1)
        {
            actorBody_EndNoCollision(body);
            self->skipsCollision = 0;
        }
        Entity_AttachToParent(entity, buggy);
        Entity_SetLocalPositionAndAngles(entity, &self->seatPosition, self->seatAngles);
        actorBody_AddInvulnerability(body, kFloorCounters);
        buggy->driver = entity;
        buggy->intendedDriver = nullptr;
        buggy->driverPad = self->pad;
        if (!buggy->holdsNoCarry)
        {
            buggy->holdsNoCarry = 1;
            ++buggy->noCarryCount;
        }
        entityAvatarBuggy_SetActiveState(buggy, 1);
        self->isDriver = 1;
        entityStateDriveBuggy_SetMode(self, body, kBuggySteers);
        break;
    case kBuggyHopsOff:
    {
        self->hopFrom = entity->position;
        Entity_GetWorldAngles(entity, self->hopFromAngles);
        self->hopTo = self->hopFrom;
        self->hopTo.y =
            Vec3_TransformNormal(buggy->capsuleBase, buggy->transform).y + buggy->transform.r[3].y +
            buggy->modelScale * buggy->capsuleHeight * buggy->scaleZ;
        Vector3_ToYaw(&self->hopToAngles[1], buggy->transform.r[2]);
        if (self->hopOffAnimation)
            Entity_PlayAnimEntry(entity, self->hopOffAnimation);
        self->hopTimeLeft = self->hopOffTime;
        HideDials(self, entity);
        break;
    }
    default:
        break;
    }
    LevelScript_MarkTransformUnsent(entity);
}

// 0x82457FA8. The Xbox gives its own 576 bytes.
void entityStateDriveBuggy_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateDriveBuggy);
    sizes->paramsSize = sizeof(EntityStateDriveBuggyParams);
}

// 0x824596F8. Makes what moves its body, in place of its state entry's own.
void actorBody_CreateMoveFromAsset(ActorBody* body, const AssetId* move)
{
    if (!*move)
        return;
    auto* const params = static_cast<ActorMoveParams*>(Asset_AllocCopy(move));
    params->body = Caff_Address(body);
    body->move = Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, nullptr);
    Mem_Free(params);
}

// 0x82457FC0
int32_t entityStateDriveBuggy_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateDriveBuggy*>(object);
    const auto* const own = static_cast<const EntityStateDriveBuggyParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    self->hopOffButtons = own->hopOffButtons;
    self->afterState = StateByName(own->afterState);
    self->unk228 = own->unk368;
    self->waterAfterState = StateByName(own->waterAfterState);
    self->thrownState = StateByName(own->thrownState);
    if (own->hopOnAnimation[0])
        self->hopOnAnimation = FindAnimation(body, own->hopOnAnimation);
    if (own->steerAnimation[0])
        self->steerAnimation = FindAnimation(body, own->steerAnimation);
    if (own->hopOffAnimation[0])
        self->hopOffAnimation = FindAnimation(body, own->hopOffAnimation);
    String_CopyTruncated(self->steerAnimationName, sizeof(self->steerAnimationName), own->steerAnimation);
    self->buggySteerAnimation = own->buggySteerAnimation;
    self->buggyIdleAnimation = own->buggyIdleAnimation;
    self->buggyHitLeftAnimation = own->buggyHitLeftAnimation;
    self->buggyHitRightAnimation = own->buggyHitRightAnimation;
    self->buggyHitFrontAnimation = own->buggyHitFrontAnimation;
    self->buggyHitRearAnimation = own->buggyHitRearAnimation;
    for (int i = 0; i < 3; ++i)
        self->moodAnimations[i] = FindAnimation(body, own->moodAnimations[i]);
    self->hopOffTime = own->hopOffTime;
    self->hopOnTime = own->hopOnTime;
    self->hopHeight = own->hopHeight;
    self->driveScale = own->driveScale;
    String_CopyTruncated(self->hitAnimationPrefix, sizeof(self->hitAnimationPrefix), own->hitAnimationPrefix);
    String_CopyTruncated(self->idleAnimation, sizeof(self->idleAnimation), own->idleAnimation);
    self->minFidgetDelay = own->minFidgetDelay;
    self->maxFidgetDelay = own->maxFidgetDelay;
    self->fidgetDelay = (self->maxFidgetDelay - self->minFidgetDelay) * Random() + self->minFidgetDelay;
    self->scaleBefore = entity->scaleZ;
    self->triggerTimer = 0.5f;

    body->leftStickByCamera = 1;
    entity->rejectedBody = Caff_Address(self->buggy);
    ++body->noCollisionCount;
    self->skipsCollision = 1;
    body->turnsByRecords = 0;
    body->slideAmount = 0.0f;
    body->slideRestarted = 1;
    actorBody_ApplySlideAmount(body);
    self->rider = entity;
    self->pad = entity->pad;
    self->skipsHop = entity->boardsAtOnce || entity->age == 0.0f || Flag(body, kActorBodyFlagIsPolice);
    self->unk238 = 0;
    ++entity->noCarryCount;
    if (entity->camera && self->skipsHop)
    {
        entity->camera->viewJumped = 1;
        entity->camera->modeJumped = 1;
    }

    entityStateDriveBuggy_SetPhase(self, kBuggyWaits);
    self->buggy = AsBuggy(entity->buggy);
    if (self->buggy && self->buggy->world)
    {
        entityAvatarBuggy_GetDriverSeat(self->buggy, &self->seatPosition, self->seatAngles);
        entityStateDriveBuggy_SetPhase(self, self->skipsHop ? kBuggyDrives : kBuggyHopsOn);
    }
    if (self->buggy)
    {
        entity->radiusScale *= TotalScale(self->buggy);
        switch (self->buggy->buggyKind)
        {
        case kBuggyCar:
        case kBuggyPolice:
            actorBody_CreateMoveFromAsset(body, &own->carMove);
            break;
        case kBuggyPlane:
            actorBody_SetAvoidsObstacles(body, 1);
            actorBody_CreateMoveFromAsset(body, &own->planeMove);
            break;
        case kBuggyBoat:
            actorBody_CreateMoveFromAsset(body, &own->boatMove);
            break;
        default:
            break;
        }
    }
    SetFlag(body, kActorBodyFlagIsInBuggy);
    return 1;
}

// 0x82458490
void entityStateDriveBuggy_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateDriveBuggy*>(object);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    entityStateDriveBuggy_SetPhase(self, kBuggyLeft);
    Entity_SetScale(entity, self->scaleBefore, 0);
    if (self->buggy)
    {
        entity->radiusScale *= 1.0f / TotalScale(self->buggy);
        if (self->isDriver)
        {
            Release(self->buggy);
            self->isDriver = 0;
        }
        Release(self->buggy);
        Entity_LeaveParent(entity, 0);
        self->buggy = nullptr;
        entity->buggy = nullptr;
    }
    if (self->skipsCollision)
    {
        actorBody_EndNoCollision(body);
        self->skipsCollision = 1;
    }
    entity->rejectedBody = 0;
    body->turnsByRecords = 1;
    HideDials(self, entity);
    entity->bodyFlags &= ~4u;
    --entity->noCarryCount;
    ClearFlag(body, kActorBodyFlagIsInBuggy);
    actorBody_SetAvoidsObstacles(body, 0);
}

// 0x82459268. Fidgets once it has been idle long enough.
void entityStateDriveBuggy_UpdateFidget(EntityStateDriveBuggy* self, ActorBody* body, Entity* entity)
{
    if (!self->idleAnimation[0])
        return;
    if (!Flag(body, kActorBodyFlagIsIdle) || self->mode != kBuggySteers)
    {
        self->idleTime = 0.0f;
        return;
    }
    self->idleTime += entity->frameTime;
    if (self->idleTime < self->fidgetDelay)
        return;
    self->fidgetDelay = (self->maxFidgetDelay - self->minFidgetDelay) * Random() + self->minFidgetDelay;
    if (Entity_PlayAnimByName(body->entity, self->idleAnimation, Suffix(body)))
        entityStateDriveBuggy_SetMode(self, body, kBuggyFidgets);
}

// 0x82459468. Leans it, and the buggy the other way, by how far round from the way it faces it's to go.
void entityStateDriveBuggy_UpdateLean(EntityStateDriveBuggy* self, ActorBody* body, const WorldPad* pad)
{
    constexpr float kLeanSpeed = 0.60000002f;
    Entity* const entity = body->entity;
    float target = 0.5f;
    const PadSample& sample = Sample(pad);
    if (sample.leftX * sample.leftX + sample.leftY * sample.leftY > 0.0f)
    {
        const Vec4 forward = Vec3_Normalize(Vector3_MoveAlongYaw(Vec4{0.0f, 0.0f, 0.0f, 0.0f}, Facing(entity), 1.0f));
        const Vec4 aim = Vec3_Normalize(Vec4{body->targetVelocity[0], 0.0f, body->targetVelocity[2], 0.0f});
        if (Dot(aim, aim) != 0.0f)
        {
            float side = Dot(Vec3_Cross(forward, Vec4{0.0f, 1.0f, 0.0f, 0.0f}), aim) * 0.5f;
            if (Dot(forward, aim) < 0.0f)
                side = side / std::fabs(side) * 0.5f;
            target = std::clamp(side + 0.5f, 0.0f, 1.0f);
        }
    }
    else if (self->buggy && self->buggySteerAnimation)
    {
        Avatar_SetAnimLayerTime(self->buggy, 0, 0.5f);
    }
    const float step = entity->frameTime * kLeanSpeed;
    self->steerPosition += std::clamp(target - self->steerPosition, -step, step);
    Avatar_SetAnimLayerTime(entity, 0, self->steerPosition);
    if (self->buggy && self->buggySteerAnimation)
    {
        const float scale = Math_Remap(Length3(self->buggy->velocity), 5.0f, 20.0f, 0.0f, 1.0f);
        Avatar_SetAnimLayerTime(self->buggy, 0, 1.0f - (scale * (self->steerPosition - 0.5f) + 0.5f));
    }
}

// 0x82458638
void entityStateDriveBuggy_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateDriveBuggy*>(object);
    self->runTime += entity->frameTime;
    Entity_SetWantedAngles(entity, kNoAngles);
    if (self->phase == kBuggyHopsOff)
    {
        bool done = false;
        if (self->hopTimeLeft != 0.0f)
        {
            self->hopTimeLeft = CountDown(self->hopTimeLeft, entity->frameTime);
            done = self->hopTimeLeft == 0.0f;
        }
        const float t = 1.0f - self->hopTimeLeft / self->hopOffTime;
        float angles[3];
        EulerAngles_LerpWrapped(self->hopFromAngles, self->hopToAngles, t, angles);
        entity->wantedPosition = Mix(self->hopFrom, self->hopTo, t);
        Entity_SetAngles(entity, angles, 1);
        const float seated = self->driveScale * self->scaleBefore;
        Entity_SetScale(entity, (self->scaleBefore - seated) * t + seated, 0);
        entity->bodyFlags |= 4;
        if (done)
            self->nextState = !body->isUnderwater || Flag(body, kActorBodyFlagSupressWater) ? self->afterState : self->waterAfterState;
        return;
    }
    if (self->phase != kBuggyDrives)
        return;

    const uint32_t kind = self->buggy->buggyKind;
    if (kind == kBuggyPlane || kind > kBuggyBoat)
    {
        actorBody_TurnWithBothSticks(body, pad, 0.75f);
        actorBody_FlyByPitch(body, pad, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f);
    }
    else
    {
        actorBody_MoveByStick(body, pad, 1.0f, 0, 0, 1, 1, 0.0f, 0);
    }
    entityStateDriveBuggy_UpdateFidget(self, body, entity);
    if (self->mode == kBuggySteers)
    {
        entityStateDriveBuggy_UpdateLean(self, body, pad);
    }
    else if (self->mode == kBuggyReacts)
    {
        if (AnimationDone(entity))
            entityStateDriveBuggy_SetMode(self, body, kBuggySteers);
    }
    else if (self->mode == kBuggyFidgets)
    {
        float stick[2];
        Entity_GetStick(entity, pad, stick, 0);
        const Animation* const animation = PrimaryAnimation(entity);
        if (std::fabs(stick[0]) >= 0.1f)
            entityStateDriveBuggy_SetMode(self, body, kBuggySteers);
        else if (animation && AnimClip_GetWrapMode(&animation->clip) == 1 &&
                 Animation_IsFinished(animation))
            entityStateDriveBuggy_SetMode(self, body, kBuggyFidgets);
    }

    if (self->buggy && Entity_IsLocalHumanPlayer(entity))
    {
        const PadSample& sample = Sample(pad);
        if (sample.leftTrigger != 0.0f || sample.rightTrigger != 0.0f)
            self->triggerTimer = 0.5f;
        else if (self->triggerTimer != 0.0f)
            self->triggerTimer = CountDown(self->triggerTimer, entity->frameTime);
    }
    if (Pressed(pad, entity) & self->hopOffButtons)
        entityStateDriveBuggy_SetPhase(self, kBuggyHopsOff);
}

// 0x824590D8. Where its seat is now.
void entityStateDriveBuggy_GetSeatPlace(const EntityStateDriveBuggy* self, Vec4* position, float* angles)
{
    const AvatarBuggy* const buggy = self->buggy;
    *position = Add(Vec3_TransformNormal(self->seatPosition, buggy->transform), buggy->transform.r[3]);
    QuaternionToAngles(buggy->rotation, angles);
}

// 0x82458A38
void entityStateDriveBuggy_LateStep(Object* object, ActorBody*, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityStateDriveBuggy*>(object);
    if (self->phase == kBuggyWaits)
    {
        self->buggy = AsBuggy(self->body->entity->buggy);
        if (self->buggy && self->buggy->world)
        {
            entityAvatarBuggy_GetDriverSeat(self->buggy, &self->seatPosition, self->seatAngles);
            entityStateDriveBuggy_SetPhase(self, self->skipsHop ? kBuggyDrives : kBuggyHopsOn);
        }
        return;
    }
    if (self->phase != kBuggyHopsOn)
        return;
    Vec4 position;
    float seat[3];
    entityStateDriveBuggy_GetSeatPlace(self, &position, seat);
    bool done = false;
    if (self->hopTimeLeft != 0.0f)
    {
        self->hopTimeLeft = CountDown(self->hopTimeLeft, entity->frameTime);
        done = self->hopTimeLeft == 0.0f;
    }
    const float t = 1.0f - self->hopTimeLeft / self->hopOnTime;
    position = Mix(self->hopFrom, position, t);
    float angles[3];
    EulerAngles_LerpWrapped(self->hopFromAngles, seat, t, angles);
    position.y += Math_PolynomialSin(t * kPi) * self->hopHeight;
    Entity_SetScale(entity, (self->driveScale * self->scaleBefore - self->scaleBefore) * t + self->scaleBefore, 1);
    Entity_SetPositionAndAngles(entity, &position, angles);
    entity->bodyFlags |= 4;
    if (done)
        entityStateDriveBuggy_SetPhase(self, kBuggyDrives);
}

// 0x82459768. Plays the animations of being hit on a side, its own and the buggy's.
void entityStateDriveBuggy_PlayHitAnimation(EntityStateDriveBuggy* self, const VehicleMessageImpact* message)
{
    ActorBody* const body = self->body;
    if (self->phase != kBuggyDrives || self->mode == kBuggyReacts || !self->hitAnimationPrefix[0])
        return;
    const char* side = "front";
    if (message->side == 1)
        side = "left";
    else if (message->side == 2)
        side = "right";
    else if (message->side == 3)
        side = "rear";
    char name[64];
    String_Printf(name, sizeof(name), "%s%s", self->hitAnimationPrefix, side);
    if (!Entity_PlayAnimByName(body->entity, name, Suffix(body)))
        return;
    const AssetId* const own[] = {&self->buggyHitFrontAnimation, &self->buggyHitLeftAnimation, &self->buggyHitRightAnimation, &self->buggyHitRearAnimation};
    if (static_cast<uint32_t>(message->side) < 4 && self->buggy)
        avatar_PlayLoopedAnim(self->buggy, own[message->side], nullptr);
    self->mode = kBuggyReacts;
}

// 0x82458BD0
void entityStateDriveBuggy_HandleMessage(Object* object, void* message)
{
    constexpr float kThrownTime = 10.0f;
    auto* const self = static_cast<EntityStateDriveBuggy*>(object);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgActorMoodReaction:
        if (self->phase == kBuggyDrives && self->mode != kBuggyReacts)
        {
            const int32_t mood = static_cast<const MoodReactionMessage*>(message)->mood;
            if (mood >= 1 && mood <= 3 && self->moodAnimations[mood - 1])
            {
                Entity_PlayAnimEntry(entity, self->moodAnimations[mood - 1]);
                self->mode = kBuggyReacts;
            }
        }
        break;
    case kObjMsgActorStateCreateNetSyncData:
        static_cast<WorldMessageStateNetSync*>(message)->syncData = BanjoactorNetObjVDTStateDriveBuggy_Create();
        return;
    case kObjMsgSceneAvatarRemoved:
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object == self->buggy)
        {
            self->buggy = nullptr;
            entity->buggy = nullptr;
            self->nextState = self->afterState;
        }
        break;
    case kObjMsgSceneEnd:
        if (self->buggy)
        {
            Entity_RemoveWithChildren(self->buggy, 0);
            entity->buggy = nullptr;
        }
        break;
    case kMsgBanjoActorDetachFromBuggy:
        body->dizzyTime = kThrownTime;
        if (self->thrownState)
            actorBody_ChangeState(body, self->thrownState);
        break;
    case kMsgBanjoActorReorientDrivenVehicle:
        self->wantsReorient = 1;
        break;
    case kMsgBanjoActorVehicleImpact:
        if (static_cast<const VehicleMessageImpact*>(message)->vehicle == entity->ride)
            entityStateDriveBuggy_PlayHitAnimation(self, static_cast<const VehicleMessageImpact*>(message));
        break;
    default:
        break;
    }
    actorState_HandleMessage(object, message);
}

// 0x82206C40
const ObjectClass* EntityStateDriveBuggy_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateDriveBuggy_GetSize, entityStateDriveBuggy_Init,
                                                entityStateDriveBuggy_Destroy, entityStateDriveBuggy_HandleMessage,
                                                nullptr},
                                               entityStateDriveBuggy_Step,
                                               entityStateDriveBuggy_LateStep};
    return &objectClass;
}

// 0x8255A648
bool Entity_ShowCrosshairCursor(Entity* entity, int32_t shown)
{
    constexpr float kMiddleY = 320.0f;
    GameWorld* const world = entity->world;
    if (!world || !world->level || !world->level->display)
        return false;
    CrosshairCursor& cursor =
        world->level->display->cursors[Player_SlotFromController(entity->player)];
    if (!cursor.isShown)
        cursor = CrosshairCursor{};
    cursor.x = Layout_Width() * 0.5f;
    cursor.y = kMiddleY;
    cursor.isShown = shown;
    cursor.player = entity;
    return true;
}

// 0x8229C240
EntityAttachment* Entity_GetOrCreateAttachment(Entity* entity)
{
    if (!entity->attachment)
    {
        auto* const link = static_cast<EntityAttachment*>(Mem_Alloc(sizeof(EntityAttachment)));
        entity->attachment = link;
        if (link)
        {
            std::memset(static_cast<void*>(link), 0, sizeof(*link));
            link->parentFrame = *Matrix4_GetIdentity();
            link->inverseParentFrame = *Matrix4_GetIdentity();
        }
    }
    return entity->attachment;
}

// 0x8229C048
int32_t Entity_AttachToParent(Entity* entity, Entity* parent)
{
    if (parent && Entity_GetOrCreateAttachment(entity))
    {
        entity->attachment->parentedAttachMode = 1;
        entity->attachment->parent = parent;
        entity->attachment->unk02[0] = 0;
    }
    Entity_JoinAttachmentParent(entity);
    return 1;
}

// 0x8223CB18
int32_t Entity_SetLocalPositionAndAngles(Entity* entity, const Vec4* position, const float* angles)
{
    Entity_SetAngles(entity, angles, 1);
    entity->hasTransform = 0;
    entity->translation = *position;
    entity->wantedPosition = *position;
    return Entity_UpdateTransform(entity);
}

// 0x823D0AF0. Leaving a ride online closes the pause menu, which was about it.
void Entity_SetRideAndSeat(Entity* entity, Entity* vehicle, VehicleSeat* seat)
{
    if (vehicle)
        entity->wantedVehicle = vehicle;
    else if (g_isOnline && IsLocal(entity) && entity->ride && g_pauseScene != 0xFFFFFFFFu && !g_pauseMenuClosing)
        PauseMenu_Close(PauseMenu_GetPlayer(), 1);
    const VehicleSeat* const old = entity->seat;
    entity->ride = vehicle;
    entity->seat = seat;
    if (seat != old && Entity_IsLocalHumanPlayer(entity))
        IngameView_UpdateFaceButtonMenu(entity);
}

// 0x821EE548
void VehicleSeat_GetRiderPlacement(const VehicleSeat* seat, const ModelNode* point, Vec4* position,
                                  float* angles)
{
    const Vec4& turn = kBlockTurns[seat->turn];
    *position = seat->localTransform.r[3];
    QuaternionToAngles(turn, angles);
    if (!point)
        return;
    const EntityBones* const bones = Block_Bones(seat);
    Vec4 offset;
    float turned[3];
    ModelNode_GetPosition(point, nullptr, bones, &offset);
    ModelNode_GetAngles(point, Matrix4_GetIdentity(), bones, turned);
    *position = Add(*position, Quat_Rotate(turn, Vec4{offset.x, offset.y, offset.z, 0.0f}));
    for (int i = 0; i < 3; ++i)
        angles[i] += turned[i];
}

namespace
{
constexpr int32_t kSeatDrives = 2; // what Seat_GetRole gives
constexpr int32_t kSeatGunner = 4;
constexpr int32_t kSeatRides = 8;
constexpr int32_t kSeatGrenadeGunner = 16;
constexpr uint32_t kVehicleRidersChanged = 0x1000; // in its vehicleFlags

VehicleBlockClass* Class(VehicleBlock* block)
{
    return reinterpret_cast<VehicleBlockClass*>(block);
}

Entity** SeatPlace(VehicleSeat* seat, uint32_t place)
{
    Entity** const places[] = {&seat->firstRider, &seat->secondRider, &seat->thirdRider};
    return places[place];
}

// The counts of who's in the first place, and in the others.
void CountRider(VehicleSeat* seat, uint32_t place, int32_t by)
{
    if (place == 0)
    {
        seat->secondClaims += by;
        seat->thirdClaims += by;
    }
    else if (place < 3)
    {
        seat->firstClaims += by;
    }
}

void StopSeat(Entity* vehicle, VehicleBlock* block)
{
    const auto count = static_cast<int32_t>(block->buttonEntryCount);
    for (int32_t i = 0; i < count; ++i)
        vehicleBlock_StopFireEntry(block, vehicle, i);
}

// The player's view with the top entry of the app's stack; checked, none without an entry.
IngameView* PlayerView(Profile* player, bool checked)
{
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = ViewportLayoutStack_GetTop(owner);
    if (!player || (checked && !top))
        return nullptr;
    return IngameView_FromPlayer(owner, top, player);
}
} // namespace

// 0x82552CB8. The Xbox goes on with a null block when it isn't in any.
void Vehicle_ShowSeatIconOnButtons(const Entity* vehicle, const Entity* entity)
{
    constexpr uint32_t kButtons[] = {0x1000, 0x2000, 0x4000};
    const VehicleSeat* block = nullptr;
    for (const VehiclePart* part = vehicle->parts; part < vehicle->partsEnd; ++part)
    {
        if (part->block->firstRider == entity || part->block->secondRider == entity || part->block->thirdRider == entity)
        {
            block = part->block;
            break;
        }
    }
    for (const uint32_t button : kButtons)
        IngameView_SetFaceButtonAsset(entity->player, button, block ? &block->icon : nullptr, 0);
}

// 0x825F6988. Every block is told of a driver getting in, those of attached vehicles too.
int32_t Vehicle_PutRiderInSeat(Entity* vehicle, VehicleSeat* seat, uint32_t place, Entity* rider)
{
    const int32_t way = Seat_GetRole(seat);
    if (way == kSeatDrives)
    {
        VehicleBlockEntry* const end = vehicle->blocksEnd;
        for (VehicleBlockEntry* entry = vehicle->blocks; entry < end; ++entry)
            Class(entry->block)->OnDriverEntered(vehicle);
        Entity** const attachedEnd = vehicle->attachedEnd;
        for (Entity** attached = vehicle->attached; attached < attachedEnd; ++attached)
        {
            VehicleBlockEntry* const last = (*attached)->blocksEnd;
            for (VehicleBlockEntry* entry = (*attached)->blocks; entry < last; ++entry)
                Class(entry->block)->OnDriverEntered(*attached);
        }
        vehicle->vehicleFlags |= kVehicleRidersChanged;
    }
    else if (way == kSeatRides && static_cast<const VehicleBlockSeat*>(seat)->isPassengerSeat && !seat->firstRider &&
             !seat->secondRider && !seat->thirdRider)
    {
        constexpr uint8_t kRiderValue = 20;
        vehicleBlock_SetModelValue(seat, kRiderValue, 0);
        vehicleBlockSeat_ShowTaken(seat, 1);
    }
    CountRider(seat, place, rider ? 1 : -1);
    *SeatPlace(seat, place) = rider;
    return Vehicle_CountRiders(vehicle, way);
}

// 0x825F6B40
int32_t Vehicle_TakeRiderOutOfSeat(Entity* vehicle, VehicleSeat* seat, uint32_t place, Entity* rider)
{
    const int32_t way = Seat_GetRole(seat);
    if (way == kSeatDrives)
    {
        VehicleBlockEntry* const end = vehicle->blocksEnd;
        for (VehicleBlockEntry* entry = vehicle->blocks; entry < end; ++entry)
        {
            Class(entry->block)->OnDriverLeft(vehicle);
            StopSeat(vehicle, entry->block);
        }
        Entity** const attachedEnd = vehicle->attachedEnd;
        for (Entity** attached = vehicle->attached; attached < attachedEnd; ++attached)
        {
            VehicleBlockEntry* const last = (*attached)->blocksEnd;
            for (VehicleBlockEntry* entry = (*attached)->blocks; entry < last; ++entry)
                Class(entry->block)->OnDriverLeft(*attached);
        }
        vehicle->vehicleFlags |= kVehicleRidersChanged;
    }
    else if (way == kSeatGunner || way == kSeatGrenadeGunner)
    {
        StopSeat(vehicle, seat);
    }
    else if (way == kSeatRides && static_cast<const VehicleBlockSeat*>(seat)->isPassengerSeat)
    {
        vehicleBlockSeat_ShowRiderChange(seat, 0);
    }
    CountRider(seat, place, -1);
    *SeatPlace(seat, place) = nullptr;

    Entity_SetFaded(rider, 0);
    rider->firstOpacity = 1.0f;
    rider->secondOpacity = 1.0f;
    if (Flag(rider->body, kActorBodyFlagIsCloaked) && rider->targetBox)
    {
        --rider->targetBox->removedCount;
        ClearFlag(rider->body, kActorBodyFlagIsCloaked);
    }
    return Vehicle_CountRiders(vehicle, way);
}

// 0x825EE120
void Vehicle_AddRiderPad(Entity* vehicle, const VehicleSeat* seat, VehicleRiderEntry* entry)
{
    if (seat->isDriverSeat)
    {
        ++vehicle->noCarryCount;
        entry->isCounted = 1;
    }
    if (!entry->pad)
        return;
    VehicleRiderPad** link = &vehicle->riderPads;
    while (*link)
        link = &(*link)->next;
    *link = entry;
    entry->previousLink = link;
    entry->next = nullptr;
    if (entry->isDriver && Entity_IsLocalHumanPlayer(entry->rider))
        Vehicle_ShowDialsForPlayer(vehicle, entry->rider->player);
}

// 0x825EE1C0
void Vehicle_RemoveRiderPad(Entity* vehicle, VehicleRiderEntry* entry)
{
    if (entry->isCounted)
    {
        --vehicle->noCarryCount;
        entry->isCounted = 0;
    }
    if (entry->previousLink)
        *entry->previousLink = entry->next;
    if (entry->next)
        entry->next->previousLink = entry->previousLink;
    entry->previousLink = nullptr;
    entry->next = nullptr;
    if (!entry->isDriver || !Entity_IsLocalHumanPlayer(entry->rider))
        return;
    Profile* const player = entry->rider->player;
    IngameView_HideVehicleDials(player);
    if (!Multiplayer_CanRewind())
        return;
    if (IngameView* const view = PlayerView(player, true))
    {
        IngameView_GetRewindDialScene(g_app->layoutStack, player);
        UIScene_CloseSceneHandle(view, &view->sceneIds[kRewindDial], 0);
    }
}

// 0x825FA828. Fuel and ammo that don't run out have no dial; an online challenge that can be rewound adds one.
void Vehicle_ShowDialsForPlayer(const Entity* vehicle, Profile* player)
{
    constexpr int32_t kSceneIndex = 91;
    IngameView_ShowVehicleDials(player);
    const bool fuel = !vehicle->hasUnlimitedFuel && vehicle->fuelBlockCount;
    if (UIScene* const dials = IngameView_GetVehicleDialsScene(g_app->layoutStack, player))
        VehicleDials_SetFuelVisible(static_cast<VehicleDials*>(dials), fuel);
    const bool ammo = !vehicle->hasUnlimitedAmmo && vehicle->ammoBlockCount;
    if (UIScene* const dials = IngameView_GetVehicleDialsScene(g_app->layoutStack, player))
        VehicleDials_SetAmmoVisible(static_cast<VehicleDials*>(dials), ammo);
    if (!Multiplayer_CanRewind())
        return;
    if (IngameView* const view = PlayerView(player, false))
        UIScene_LoadChildSceneIfNeeded(view, u"Container_MPRewindDial", kSceneIndex, &view->sceneIds[kRewindDial],
                                       player, view->rewindDialHideCount, nullptr, 0, 0);
}

// 0x8254D7B0
void VehicleBlockEntry_GetCentreOfMass(const VehicleBlockEntry* begin, const VehicleBlockEntry* end,
                                                  const Vec4* centroid, const Vec4* position, const Vec4* rotation,
                                                  Vec4* out)
{
    Vec4 middle{0.0f, 0.0f, 0.0f, 0.0f};
    float total = 0.0f;
    for (const VehicleBlockEntry* entry = begin; entry < end; ++entry)
    {
        const VehicleBlock* const block = entry->block;
        const Vec4& own = block->massProperties.centerOfMass;
        const Vec4 centre = Quat_Rotate(kBlockTurns[block->turn], Vec4{own.x, own.y, own.z, 0.0f});
        const uint32_t cell = block->cell;
        middle = Add(middle, Times(Minus(Add(PackedGridPos_ToVector(&cell), centre), *centroid), block->massProperties.mass));
        total += block->massProperties.mass;
    }
    middle = total > 0.0f ? Times(middle, 1.0f / total) : Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    *out = Add(*position, Quat_Rotate(*rotation, Vec4{middle.x, middle.y, middle.z, 0.0f}));
}

// 0x8254B9E0. The vehicle moves so its own blocks stay where they are as its middle changes.
int32_t Vehicle_JoinInPlace(Entity* vehicle, Entity* held, const uint32_t* cell, int32_t turn,
                                              uint32_t* shift, int32_t hold, int32_t extra)
{
    constexpr uint32_t kOneCell = 0x00200801; // unk_82105F0C: 1 along x, y and z
    const Vec4 position = vehicle->position;
    const Vec4 rotation = vehicle->rotation;
    VehicleBlockGrid* const grid = &vehicle->blockGrid;
    if (grid->centreIsStale)
        VehicleBlockGrid_UpdateWeightedCentroid(grid);
    const Vec4 centroid = grid->centre;
    const bool hadBlocks = held->blocksEnd != held->blocks;
    if (!Vehicle_MergeFrom(vehicle, held, cell, turn, shift, extra, 1))
        return 0;

    Vec4 middle;
    VehicleBlockEntry_GetCentreOfMass(vehicle->blocks, vehicle->blocksEnd, &centroid, &position, &rotation,
                                                 &middle);
    const Vec4 moved = PackedGridPos_ToVector(shift);
    const Vec4 place = Minus(middle, Quat_Rotate(rotation, Vec4{moved.x, moved.y, moved.z, 0.0f}));
    if (hold)
        vehicle->liftHeight = 0.0f;
    if (vehicle->isOnBench)
    {
        uint32_t size;
        VehicleBlockGrid_GetSizePacked(grid, &size);
        const Vec4 half = Times(PackedGridPos_GetDifferenceVector(&size, &kOneCell), 0.5f);
        if (grid->centreIsStale)
            VehicleBlockGrid_UpdateWeightedCentroid(grid);
        vehicle->heldOffset = Minus(grid->centre, half);
        vehicle->heldOffset.y = 0.0f;
    }
    else
    {
        Vec4 by = Minus(place, position);
        if (hold)
            by.y = 0.0f;
        vehicle->editorCuePosition = Add(vehicle->editorCuePosition, by);
    }
    if (vehicle->rigidBody)
        hkpRigidBody_setPositionAndRotation(vehicle->rigidBody, &place, &rotation);
    Entity_SetPositionAndRotation(vehicle, place, rotation);
    if (hold)
    {
        Vec4 heldPosition;
        Vec4 heldRotation;
        Vehicle_UpdateHeldPose(vehicle, &heldPosition, &heldRotation);
        if (!vehicle->actuator)
            Entity_MakeActuator(vehicle);
        auto* const actuator = static_cast<Actuator*>(vehicle->actuator);
        if (actuator && actuator->isActive)
            Actuator_SetTargets(actuator, heldPosition, heldRotation);
    }
    return hadBlocks;
}

// 0x8254BCF0
int32_t Vehicle_JoinWithRotation(Entity* vehicle, Entity* other, const uint32_t* offset,
                                              const Vec4* rotation)
{
    const int32_t hold =
        vehicle->addingCount || (vehicle->lastAddingCount && vehicle->keepsAdding) || vehicle->editorCount > 0;
    const int32_t turn = BlockTurn_FindNearest(*rotation);
    if (!IsLocal(vehicle))
        return 0;
    uint32_t shift;
    return Vehicle_JoinInPlace(vehicle, other, offset, turn, &shift, hold, 0);
}
