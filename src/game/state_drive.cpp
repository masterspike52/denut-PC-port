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

const char* Suffix(const EntityAC8* body)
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
        entityStateDriveBuggy_util_8255A648(entity, 0);
        IngameView_HideVehicleDials(entity->player);
        self->cursorShown = 0;
    }
}
} // namespace

// 0x82459380
void entityStateDriveBuggy_shared_82459380(EntityStateDriveBuggy* self, EntityAC8* body, int32_t mode)
{
    self->mode = mode;
    const AssetId* own = nullptr;
    if (mode == kBuggySteers)
    {
        self->steerPosition = 0.5f;
        if (self->steerAnimation)
            Common_util_821C5848(body->entity, self->steerAnimation);
        Common_util_822084C8(body->entity, 0, self->steerPosition);
        own = &self->buggySteerAnimation;
    }
    else if (mode == kBuggyFidgets)
    {
        entityStateDriveVehicle_util_82265BD0(body->entity, self->idleAnimation, Suffix(body));
        own = &self->buggyIdleAnimation;
    }
    if (own && self->buggy && *own)
    {
        Common_util_8229AFD0(self->buggy, own, nullptr);
        Common_util_822084C8(self->buggy, 0, self->steerPosition);
    }
}

// 0x82458DA0
void entityStateDriveBuggy_SetPhase(EntityStateDriveBuggy* self, int32_t phase)
{
    EntityAC8* const body = self->body;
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
            Common_util_8229C0B8(entity, 0);
            entityStateDriveVehicle_util_823D0AF0(entity, nullptr, nullptr);
        }
        Common_util_8227B060(body, kFloorCounters);
        self->mode = kBuggyNone;
    }

    self->phase = phase;
    AvatarBuggy* const buggy = self->buggy;
    switch (phase)
    {
    case kBuggyHopsOn:
        self->hopFrom = entity->position;
        Common_util_82217FD0(entity, self->hopFromAngles);
        if (self->hopOnAnimation)
            Common_util_821C5848(entity, self->hopOnAnimation);
        self->hopTimeLeft = self->hopOnTime;
        break;
    case kBuggyDrives:
        entity->rejectedBody = Caff_Address(buggy->rigidBody);
        if (self->skipsCollision && body->physicsKind == 1)
        {
            Common_util_8227ACE8(body);
            self->skipsCollision = 0;
        }
        entityStateDriveVehicle_util_8229C048(entity, buggy);
        entityStateDriveVehicle_util_8223CB18(entity, &self->seatPosition, self->seatAngles);
        Common_util_8227B178(body, kFloorCounters);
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
        entityStateDriveBuggy_shared_82459380(self, body, kBuggySteers);
        break;
    case kBuggyHopsOff:
    {
        self->hopFrom = entity->position;
        Common_util_82217FD0(entity, self->hopFromAngles);
        self->hopTo = self->hopFrom;
        self->hopTo.y =
            Vec3_TransformNormal(buggy->capsuleBase, buggy->transform).y + buggy->transform.r[3].y +
            buggy->modelScale * buggy->capsuleHeight * buggy->scaleZ;
        Vector3_ToYaw(&self->hopToAngles[1], buggy->transform.r[2]);
        if (self->hopOffAnimation)
            Common_util_821C5848(entity, self->hopOffAnimation);
        self->hopTimeLeft = self->hopOffTime;
        HideDials(self, entity);
        break;
    }
    default:
        break;
    }
    entityStateDriveBuggy_util(entity);
}

// 0x82457FA8. The Xbox gives its own 576 bytes.
void entityStateDriveBuggy_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateDriveBuggy);
    sizes->paramsSize = sizeof(EntityStateDriveBuggyParams);
}

// 0x824596F8. Makes what moves its body, in place of its state entry's own.
void entityStateDriveBuggy_Init_helper(EntityAC8* body, const AssetId* move)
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
    EntityAC8* const body = self->body;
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
    Common_util_823CE4F8(body);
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
        Common_util_823FB140(self->buggy, &self->seatPosition, self->seatAngles);
        entityStateDriveBuggy_SetPhase(self, self->skipsHop ? kBuggyDrives : kBuggyHopsOn);
    }
    if (self->buggy)
    {
        entity->radiusScale *= TotalScale(self->buggy);
        switch (self->buggy->buggyKind)
        {
        case kBuggyCar:
        case kBuggyPolice:
            entityStateDriveBuggy_Init_helper(body, &own->carMove);
            break;
        case kBuggyPlane:
            entityStateFly_util(body, 1);
            entityStateDriveBuggy_Init_helper(body, &own->planeMove);
            break;
        case kBuggyBoat:
            entityStateDriveBuggy_Init_helper(body, &own->boatMove);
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
    EntityAC8* const body = self->body;
    Entity* const entity = body->entity;
    entityStateDriveBuggy_SetPhase(self, kBuggyLeft);
    Common_util_822BA900(entity, self->scaleBefore, 0);
    if (self->buggy)
    {
        entity->radiusScale *= 1.0f / TotalScale(self->buggy);
        if (self->isDriver)
        {
            Release(self->buggy);
            self->isDriver = 0;
        }
        Release(self->buggy);
        Common_util_8229C0B8(entity, 0);
        self->buggy = nullptr;
        entity->buggy = nullptr;
    }
    if (self->skipsCollision)
    {
        Common_util_8227ACE8(body);
        self->skipsCollision = 1;
    }
    entity->rejectedBody = 0;
    body->turnsByRecords = 1;
    HideDials(self, entity);
    entity->bodyFlags &= ~4u;
    --entity->noCarryCount;
    ClearFlag(body, kActorBodyFlagIsInBuggy);
    entityStateFly_util(body, 0);
}

// 0x82459268. Fidgets once it has been idle long enough.
void entityStateDriveBuggy_Slot5_helper(EntityStateDriveBuggy* self, EntityAC8* body, Entity* entity)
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
    if (entityStateDriveVehicle_util_82265BD0(body->entity, self->idleAnimation, Suffix(body)))
        entityStateDriveBuggy_shared_82459380(self, body, kBuggyFidgets);
}

// 0x82459468. Leans it, and the buggy the other way, by how far round from the way it faces it's to go.
void entityStateDriveBuggy_Slot5_helper_82459468(EntityStateDriveBuggy* self, EntityAC8* body, const WorldPad* pad)
{
    constexpr float kLeanSpeed = 0.60000002f;
    Entity* const entity = body->entity;
    float target = 0.5f;
    const PadSample& sample = Sample(pad);
    if (sample.leftX * sample.leftX + sample.leftY * sample.leftY > 0.0f)
    {
        const Vec4 forward = Vec3_Normalize(Common_util_82208AE8(Vec4{0.0f, 0.0f, 0.0f, 0.0f}, Facing(entity), 1.0f));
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
        Common_util_822084C8(self->buggy, 0, 0.5f);
    }
    const float step = entity->frameTime * kLeanSpeed;
    self->steerPosition += std::clamp(target - self->steerPosition, -step, step);
    Common_util_822084C8(entity, 0, self->steerPosition);
    if (self->buggy && self->buggySteerAnimation)
    {
        const float scale = Math_Remap(Length3(self->buggy->velocity), 5.0f, 20.0f, 0.0f, 1.0f);
        Common_util_822084C8(self->buggy, 0, 1.0f - (scale * (self->steerPosition - 0.5f) + 0.5f));
    }
}

// 0x82458638
void entityStateDriveBuggy_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateDriveBuggy*>(object);
    self->runTime += entity->frameTime;
    Common_util_822276F0(entity, kNoAngles);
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
        Common_util_82224670(entity, angles, 1);
        const float seated = self->driveScale * self->scaleBefore;
        Common_util_822BA900(entity, (self->scaleBefore - seated) * t + seated, 0);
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
        entityStateDriveBuggy_util_8253E4A0(body, pad, 0.75f);
        entityStateDriveBuggy_util_8253E5A8(body, pad, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f);
    }
    else
    {
        Common_util_82230808(body, pad, 1.0f, 0, 0, 1, 1, 0.0f, 0);
    }
    entityStateDriveBuggy_Slot5_helper(self, body, entity);
    if (self->mode == kBuggySteers)
    {
        entityStateDriveBuggy_Slot5_helper_82459468(self, body, pad);
    }
    else if (self->mode == kBuggyReacts)
    {
        if (AnimationDone(entity))
            entityStateDriveBuggy_shared_82459380(self, body, kBuggySteers);
    }
    else if (self->mode == kBuggyFidgets)
    {
        float stick[2];
        Common_util_82230888(entity, pad, stick, 0);
        const Animation* const animation = PrimaryAnimation(entity);
        if (std::fabs(stick[0]) >= 0.1f)
            entityStateDriveBuggy_shared_82459380(self, body, kBuggySteers);
        else if (animation && XuiAssetProtocol_GetTotalSize_thunk(&animation->clip) == 1 &&
                 Animation_IsFinished(animation))
            entityStateDriveBuggy_shared_82459380(self, body, kBuggyFidgets);
    }

    if (self->buggy && Common_util_82206CB0(entity))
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
void entityStateDriveBuggy_Slot6_helper(const EntityStateDriveBuggy* self, Vec4* position, float* angles)
{
    const AvatarBuggy* const buggy = self->buggy;
    *position = Add(Vec3_TransformNormal(self->seatPosition, buggy->transform), buggy->transform.r[3]);
    QuaternionToAngles(buggy->rotation, angles);
}

// 0x82458A38
void entityStateDriveBuggy_Slot6(Object* object, EntityAC8*, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityStateDriveBuggy*>(object);
    if (self->phase == kBuggyWaits)
    {
        self->buggy = AsBuggy(self->body->entity->buggy);
        if (self->buggy && self->buggy->world)
        {
            Common_util_823FB140(self->buggy, &self->seatPosition, self->seatAngles);
            entityStateDriveBuggy_SetPhase(self, self->skipsHop ? kBuggyDrives : kBuggyHopsOn);
        }
        return;
    }
    if (self->phase != kBuggyHopsOn)
        return;
    Vec4 position;
    float seat[3];
    entityStateDriveBuggy_Slot6_helper(self, &position, seat);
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
    position.y += Math_Sin_8221C130(t * kPi) * self->hopHeight;
    Common_util_822BA900(entity, (self->driveScale * self->scaleBefore - self->scaleBefore) * t + self->scaleBefore, 1);
    Common_util_821CD310(entity, &position, angles);
    entity->bodyFlags |= 4;
    if (done)
        entityStateDriveBuggy_SetPhase(self, kBuggyDrives);
}

// 0x82459768. Plays the animations of being hit on a side, its own and the buggy's.
void UsesStr_rear(EntityStateDriveBuggy* self, const VehicleMessageImpact* message)
{
    EntityAC8* const body = self->body;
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
    if (!entityStateDriveVehicle_util_82265BD0(body->entity, name, Suffix(body)))
        return;
    const AssetId* const own[] = {&self->buggyHitFrontAnimation, &self->buggyHitLeftAnimation, &self->buggyHitRightAnimation, &self->buggyHitRearAnimation};
    if (static_cast<uint32_t>(message->side) < 4 && self->buggy)
        Common_util_8229AFD0(self->buggy, own[message->side], nullptr);
    self->mode = kBuggyReacts;
}

// 0x82458BD0
void entityStateDriveBuggy_HandleMessage(Object* object, void* message)
{
    constexpr float kThrownTime = 10.0f;
    auto* const self = static_cast<EntityStateDriveBuggy*>(object);
    EntityAC8* const body = self->body;
    Entity* const entity = body->entity;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgActorMoodReaction:
        if (self->phase == kBuggyDrives && self->mode != kBuggyReacts)
        {
            const int32_t mood = static_cast<const MoodReactionMessage*>(message)->mood;
            if (mood >= 1 && mood <= 3 && self->moodAnimations[mood - 1])
            {
                Common_util_821C5848(entity, self->moodAnimations[mood - 1]);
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
            Common_util_82384340(self->buggy, 0);
            entity->buggy = nullptr;
        }
        break;
    case kMsgBanjoActorDetachFromBuggy:
        body->dizzyTime = kThrownTime;
        if (self->thrownState)
            Common_util_822495A8(body, self->thrownState);
        break;
    case kMsgBanjoActorReorientDrivenVehicle:
        self->wantsReorient = 1;
        break;
    case kMsgBanjoActorVehicleImpact:
        if (static_cast<const VehicleMessageImpact*>(message)->vehicle == entity->ride)
            UsesStr_rear(self, static_cast<const VehicleMessageImpact*>(message));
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
                                               entityStateDriveBuggy_Slot5,
                                               entityStateDriveBuggy_Slot6};
    return &objectClass;
}

// 0x8255A648
bool entityStateDriveBuggy_util_8255A648(Entity* entity, int32_t shown)
{
    constexpr float kMiddleX = 640.0f;
    constexpr float kMiddleY = 320.0f;
    GameWorld* const world = entity->world;
    if (!world || !world->level || !world->level->display)
        return false;
    CrosshairCursor& cursor =
        world->level->display->cursors[Player_SlotFromController(entity->player)];
    if (!cursor.isShown)
        cursor = CrosshairCursor{};
    cursor.x = kMiddleX;
    cursor.y = kMiddleY;
    cursor.isShown = shown;
    cursor.player = entity;
    return true;
}

// 0x8229C240
Entity_1A0* entityStateDriveVehicle_util_helper_8229C240(Entity* entity)
{
    if (!entity->attachment)
    {
        auto* const link = static_cast<Entity_1A0*>(Mem_Alloc(sizeof(Entity_1A0)));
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
int32_t entityStateDriveVehicle_util_8229C048(Entity* entity, Entity* parent)
{
    if (parent && entityStateDriveVehicle_util_helper_8229C240(entity))
    {
        entity->attachment->parentedAttachMode = 1;
        entity->attachment->parent = parent;
        entity->attachment->unk02[0] = 0;
    }
    avatar_util_8229C1C8(entity);
    return 1;
}

// 0x8223CB18
int32_t entityStateDriveVehicle_util_8223CB18(Entity* entity, const Vec4* position, const float* angles)
{
    Common_util_82224670(entity, angles, 1);
    entity->hasTransform = 0;
    entity->translation = *position;
    entity->wantedPosition = *position;
    return Common_util_82217AC8(entity);
}

// 0x823D0AF0. Leaving a ride online closes the pause menu, which was about it.
void entityStateDriveVehicle_util_823D0AF0(Entity* entity, Entity* vehicle, Entity_C40* seat)
{
    if (vehicle)
        entity->wantedVehicle = vehicle;
    else if (g_isOnline && IsLocal(entity) && entity->ride && g_pauseScene != 0xFFFFFFFFu && !g_pauseMenuClosing)
        PauseMenu_Close(WorldHook4_util_8255B7E8(), 1);
    const Entity_C40* const old = entity->seat;
    entity->ride = vehicle;
    entity->seat = seat;
    if (seat != old && Common_util_82206CB0(entity))
        entityStateDriveVehicle_util_82552D70(entity);
}

// 0x821EE548
void entityStateDriveVehicle_util(const Entity_C40* seat, const EntityAudioPoint10* point, Vec4* position,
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
    Common_util_821EE470(point, nullptr, bones, &offset);
    actorBody_util(point, Matrix4_GetIdentity(), bones, turned);
    *position = Add(*position, Quat_Rotate(turn, Vec4{offset.x, offset.y, offset.z, 0.0f}));
    for (int i = 0; i < 3; ++i)
        angles[i] += turned[i];
}

namespace
{
constexpr int32_t kSeatDrives = 2; // what Common_util_82617388 gives
constexpr int32_t kSeatWay4 = 4;
constexpr int32_t kSeatRides = 8;
constexpr int32_t kSeatGuns = 16;
constexpr uint32_t kVehicleRidersChanged = 0x1000; // in its vehicleFlags

VehicleBlockClass* Class(VehicleBlock* block)
{
    return reinterpret_cast<VehicleBlockClass*>(block);
}

Entity** SeatPlace(Entity_C40* seat, uint32_t place)
{
    Entity** const places[] = {&seat->firstRider, &seat->secondRider, &seat->thirdRider};
    return places[place];
}

// The counts of who's in the first place, and in the others.
void CountRider(Entity_C40* seat, uint32_t place, int32_t by)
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
        Vehicle_util_8260FD50(block, vehicle, i);
}

// The player's view with the top entry of the app's stack; checked, none without an entry.
IngameView* PlayerView(Profile* player, bool checked)
{
    App_50* const owner = g_app->layoutStack;
    App_50_Entry* const top = App_50_Top(owner);
    if (!player || (checked && !top))
        return nullptr;
    return IngameView_FromPlayer(owner, top, player);
}
} // namespace

// 0x82552CB8. The Xbox goes on with a null block when it isn't in any.
void entityStateDriveVehicle_shared_helper_82552CB8(const Entity* vehicle, const Entity* entity)
{
    constexpr uint32_t kButtons[] = {0x1000, 0x2000, 0x4000};
    const Entity_C40* block = nullptr;
    for (const Entity_1220* part = vehicle->parts; part < vehicle->partsEnd; ++part)
    {
        if (part->block->firstRider == entity || part->block->secondRider == entity || part->block->thirdRider == entity)
        {
            block = part->block;
            break;
        }
    }
    for (const uint32_t button : kButtons)
        ComponentSelection_util_825529E0(entity->player, button, block ? &block->icon : nullptr, 0);
}

// 0x825F6988. Every block is told of a driver getting in, those of attached vehicles too.
int32_t entityStateDriveVehicle_shared_825F6988(Entity* vehicle, Entity_C40* seat, uint32_t place, Entity* rider)
{
    const int32_t way = Common_util_82617388(seat);
    if (way == kSeatDrives)
    {
        Entity_1498* const end = vehicle->blocksEnd;
        for (Entity_1498* entry = vehicle->blocks; entry < end; ++entry)
            Class(entry->block)->vf13(vehicle);
        Entity** const attachedEnd = vehicle->attachedEnd;
        for (Entity** attached = vehicle->attached; attached < attachedEnd; ++attached)
        {
            Entity_1498* const last = (*attached)->blocksEnd;
            for (Entity_1498* entry = (*attached)->blocks; entry < last; ++entry)
                Class(entry->block)->vf13(*attached);
        }
        vehicle->vehicleFlags |= kVehicleRidersChanged;
    }
    else if (way == kSeatRides && static_cast<const VehicleBlockSeat*>(seat)->isPassengerSeat && !seat->firstRider &&
             !seat->secondRider && !seat->thirdRider)
    {
        constexpr uint8_t kRiderValue = 20;
        Common_util_8260FDC8(seat, kRiderValue, 0);
        vehicleBlockSeat_util(seat, 1);
    }
    CountRider(seat, place, rider ? 1 : -1);
    *SeatPlace(seat, place) = rider;
    return Common_util_8223EBF0(vehicle, way);
}

// 0x825F6B40
int32_t entityStateDriveVehicle_shared_825F6B40(Entity* vehicle, Entity_C40* seat, uint32_t place, Entity* rider)
{
    const int32_t way = Common_util_82617388(seat);
    if (way == kSeatDrives)
    {
        Entity_1498* const end = vehicle->blocksEnd;
        for (Entity_1498* entry = vehicle->blocks; entry < end; ++entry)
        {
            Class(entry->block)->vf14(vehicle);
            StopSeat(vehicle, entry->block);
        }
        Entity** const attachedEnd = vehicle->attachedEnd;
        for (Entity** attached = vehicle->attached; attached < attachedEnd; ++attached)
        {
            Entity_1498* const last = (*attached)->blocksEnd;
            for (Entity_1498* entry = (*attached)->blocks; entry < last; ++entry)
                Class(entry->block)->vf14(*attached);
        }
        vehicle->vehicleFlags |= kVehicleRidersChanged;
    }
    else if (way == kSeatWay4 || way == kSeatGuns)
    {
        StopSeat(vehicle, seat);
    }
    else if (way == kSeatRides && static_cast<const VehicleBlockSeat*>(seat)->isPassengerSeat)
    {
        entityStateDriveVehicle_util_8261BA20(seat, 0);
    }
    CountRider(seat, place, -1);
    *SeatPlace(seat, place) = nullptr;

    Common_util_8229D778(rider, 0);
    rider->firstOpacity = 1.0f;
    rider->secondOpacity = 1.0f;
    if (Flag(rider->body, kActorBodyFlagIsCloaked) && rider->targetBox)
    {
        --rider->targetBox->removedCount;
        ClearFlag(rider->body, kActorBodyFlagIsCloaked);
    }
    return Common_util_8223EBF0(vehicle, way);
}

// 0x825EE120
void entityStateDriveVehicle_shared_825EE120(Entity* vehicle, const Entity_C40* seat, VehicleRiderEntry* entry)
{
    if (seat->isDriverSeat)
    {
        ++vehicle->noCarryCount;
        entry->isCounted = 1;
    }
    if (!entry->pad)
        return;
    Entity_18E8** link = &vehicle->riderPads;
    while (*link)
        link = &(*link)->next;
    *link = entry;
    entry->previousLink = link;
    entry->next = nullptr;
    if (entry->isDriver && Common_util_82206CB0(entry->rider))
        UsesStr_Container_MPRewindDial(vehicle, entry->rider->player);
}

// 0x825EE1C0
void entityStateDriveVehicle_shared_825EE1C0(Entity* vehicle, VehicleRiderEntry* entry)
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
    if (!entry->isDriver || !Common_util_82206CB0(entry->rider))
        return;
    Profile* const player = entry->rider->player;
    IngameView_HideVehicleDials(player);
    if (!Common_util_821B4CD0())
        return;
    if (IngameView* const view = PlayerView(player, true))
    {
        Common_util_821C7E68(g_app->layoutStack, player);
        UIScene_CloseSceneHandle(view, &view->sceneIds[kRewindDial], 0);
    }
}

// 0x825FA828. Fuel and ammo that don't run out have no dial; an online challenge that can be rewound adds one.
void UsesStr_Container_MPRewindDial(const Entity* vehicle, Profile* player)
{
    constexpr int32_t kSceneIndex = 91;
    IngameView_ShowVehicleDials(player);
    const bool fuel = !vehicle->hasUnlimitedFuel && vehicle->fuelBlockCount;
    if (UIScene* const dials = Vehicle_util_82256990(g_app->layoutStack, player))
        Vehicle_util_825D7688(static_cast<VehicleDials*>(dials), fuel);
    const bool ammo = !vehicle->hasUnlimitedAmmo && vehicle->ammoBlockCount;
    if (UIScene* const dials = Vehicle_util_82256990(g_app->layoutStack, player))
        Vehicle_util_825D76F0(static_cast<VehicleDials*>(dials), ammo);
    if (!Common_util_821B4CD0())
        return;
    if (IngameView* const view = PlayerView(player, false))
        UIScene_LoadChildSceneIfNeeded(view, u"Container_MPRewindDial", kSceneIndex, &view->sceneIds[kRewindDial],
                                       player, view->rewindDialHideCount, nullptr, 0, 0);
}

// 0x8254D7B0
void entityStateDriveVehicle_util_helper_8254D7B0(const Entity_1498* begin, const Entity_1498* end,
                                                  const Vec4* centroid, const Vec4* position, const Vec4* rotation,
                                                  Vec4* out)
{
    Vec4 middle{0.0f, 0.0f, 0.0f, 0.0f};
    float total = 0.0f;
    for (const Entity_1498* entry = begin; entry < end; ++entry)
    {
        const VehicleBlock* const block = entry->block;
        const Vec4& own = block->massProperties.centerOfMass;
        const Vec4 centre = Quat_Rotate(kBlockTurns[block->turn], Vec4{own.x, own.y, own.z, 0.0f});
        const uint32_t cell = block->cell;
        middle = Add(middle, Times(Minus(Add(Common_util_82366DC0(&cell), centre), *centroid), block->massProperties.mass));
        total += block->massProperties.mass;
    }
    middle = total > 0.0f ? Times(middle, 1.0f / total) : Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    *out = Add(*position, Quat_Rotate(*rotation, Vec4{middle.x, middle.y, middle.z, 0.0f}));
}

// 0x8254B9E0. The vehicle moves so its own blocks stay where they are as its middle changes.
int32_t entityStateDriveVehicle_util_8254B9E0(Entity* vehicle, Entity* held, const uint32_t* cell, int32_t turn,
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
    if (!FnTable821007C8_util_825ECD28(vehicle, held, cell, turn, shift, extra, 1))
        return 0;

    Vec4 middle;
    entityStateDriveVehicle_util_helper_8254D7B0(vehicle->blocks, vehicle->blocksEnd, &centroid, &position, &rotation,
                                                 &middle);
    const Vec4 moved = Common_util_82366DC0(shift);
    const Vec4 place = Minus(middle, Quat_Rotate(rotation, Vec4{moved.x, moved.y, moved.z, 0.0f}));
    if (hold)
        vehicle->liftHeight = 0.0f;
    if (vehicle->isOnBench)
    {
        uint32_t size;
        VehicleBlockGrid_GetSizePacked(grid, &size);
        const Vec4 half = Times(entityMindPlayer_util_82367020(&size, &kOneCell), 0.5f);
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
        Common_util_8296B108(vehicle->rigidBody, &place, &rotation);
    Common_util_82217510(vehicle, place, rotation);
    if (hold)
    {
        Vec4 heldPosition;
        Vec4 heldRotation;
        Vehicle_util_825E86C0(vehicle, &heldPosition, &heldRotation);
        if (!vehicle->actuator)
            Vehicle_util_8229F1C8(vehicle);
        auto* const actuator = static_cast<Actuator*>(vehicle->actuator);
        if (actuator && actuator->isActive)
            Vehicle_util_82334750(actuator, heldPosition, heldRotation);
    }
    return hadBlocks;
}

// 0x8254BCF0
int32_t entityStateDriveVehicle_util_8254BCF0(Entity* vehicle, Entity* other, const uint32_t* offset,
                                              const Vec4* rotation)
{
    const int32_t hold =
        vehicle->addingCount || (vehicle->lastAddingCount && vehicle->keepsAdding) || vehicle->editorCount > 0;
    const int32_t turn = entityStateDriveVehicle_util_82367D30(*rotation);
    if (!IsLocal(vehicle))
        return 0;
    uint32_t shift;
    return entityStateDriveVehicle_util_8254B9E0(vehicle, other, offset, turn, &shift, hold, 0);
}
