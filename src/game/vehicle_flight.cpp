#include "game/vehicle_flight.h"

#include <cmath>

#include "core/inline_array.h"
#include "game/actuator.h"
#include "game/entity_math.h"
#include "game/game_hooks.h"
#include "game/level_elements.h"
#include "game/multiplayer.h"
#include "game/profiles.h"
#include "game/r1_audio.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_spawn.h"
#include "game/vehicle_surfaces.h"

namespace
{
constexpr int32_t kArrayMemoryClass = 23;
constexpr Vec4 kZero{0.0f, 0.0f, 0.0f, 0.0f};
constexpr Vec4 kIdentityQuat{0.0f, 0.0f, 0.0f, 1.0f}; // unk_8204F930
constexpr Vec4 kDown{0.0f, -1.0f, 0.0f, 0.0f};        // dword_82E1B9A0
Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

Vec4 Mul(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w};
}

Vec4 Scale(const Vec4& v, float s)
{
    return Vec4{v.x * s, v.y * s, v.z * s, v.w * s};
}

Vec4 Abs(const Vec4& v)
{
    return Vec4{std::fabs(v.x), std::fabs(v.y), std::fabs(v.z), std::fabs(v.w)};
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

float Length3(const Vec4& v)
{
    return std::sqrt(Dot3(v, v));
}

float Clamp(float v, float lo, float hi)
{
    if (v < lo)
        return lo;
    return v > hi ? hi : v;
}

// The inlined quaternion turn: 2((w*w - 0.5)v + (q.v)q + w(q x v)), the cross product reversed for the inverse turn.
Vec4 RotateLanes(const Vec4& q, const Vec4& v, bool inverse)
{
    const float k = q.w * q.w - 0.5f;
    const float d = Dot3(q, v);
    Vec4 cross{q.y * v.z - q.z * v.y, q.z * v.x - q.x * v.z, q.x * v.y - q.y * v.x, 0.0f};
    if (inverse)
        cross = Scale(cross, -1.0f);
    const Vec4 r = Add(Scale(cross, q.w), Add(Scale(q, d), Scale(v, k)));
    return Add(r, r);
}

// The xyz over their length with w 0; all zero when the length is.
Vec4 NormalizeOrZero(const Vec4& v)
{
    const float lengthSq = Dot3(v, v);
    if (lengthSq == 0.0f)
        return kZero;
    const float inverse = 1.0f / std::sqrt(lengthSq);
    return Vec4{v.x * inverse, v.y * inverse, v.z * inverse, 0.0f};
}

// to - from and from - to, each brought to within half a turn by fctid's round to nearest; the first when it is the
// smaller, else the second.
float ShortestTurn(float to, float from)
{
    auto wrap = [](float turns) {
        return static_cast<float>((static_cast<double>(turns) - std::nearbyint(static_cast<double>(turns))) *
                                  6.283185482025146);
    };
    const float ahead = wrap((to - from) * 0.15915494f);
    const float behind = wrap((from - to) * 0.15915494f);
    return std::fabs(ahead) < std::fabs(behind) ? ahead : behind;
}

// The Hamilton product a*b.
Vec4 QuatMul(const Vec4& a, const Vec4& b)
{
    return Vec4{a.w * b.x + b.w * a.x + a.y * b.z - a.z * b.y, a.w * b.y + b.w * a.y + a.z * b.x - a.x * b.z,
                a.w * b.z + b.w * a.z + a.x * b.y - a.y * b.x, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

// q * (v.xyz, 0) * conj(q): v turned by q.
Vec4 Sandwich(const Vec4& q, const Vec4& v)
{
    return QuatMul(q, QuatMul(Vec4{v.x, v.y, v.z, 0.0f}, Vec4{-q.x, -q.y, -q.z, q.w}));
}

Vec4 RotatedDir(const Matrix44* transform, const Vec4& v)
{
    Vec4 out;
    hkVector4_setRotatedDir(&out, transform, &v);
    return out;
}

VehicleSurface82160ACC* Surface(const VehicleFlight1064* flight, int32_t index)
{
    return static_cast<VehicleSurface82160ACC**>(flight->surfaces.data)[index];
}

InlineArray* ProbeList(RigidBodyProbe* probe, uint32_t which)
{
    return probe->vf7(which);
}
} // namespace

// ---- The flight ----

// 0x825DE718
VehicleFlight1064::VehicleFlight1064(Entity* vehicle)
{
    this->vehicle = vehicle;
    defaultForward = g_axisZ;
    defaultUp = g_axisY;
    defaultRight = g_axisX;
    frameRotation = kIdentityQuat;
    inverseFrameRotation = kIdentityQuat;
    localForward = defaultForward;
    localUp = defaultUp;
    localRight = defaultRight;
    worldForward = defaultForward;
    worldUp = defaultUp;
    worldRight = defaultRight;
    gravity = kDown;
    gravityDirection = kDown;
    modeForward = defaultForward;
    levelForward = defaultForward;
    pitchAxis = g_axisX;
    unk590 = g_axisY;
    unk5A0 = g_axisZ;
    Class82003518_ResetState(this);
}

// 0x825DEB48
VehicleFlight1064::~VehicleFlight1064()
{
    Class82003518_FreeEntries(this);
    if (surfaces.capacityAndFlags >= 0)
        hkThreadMemory_deallocateChunk(t_havokThreadMemory, surfaces.data,
                                       (surfaces.capacityAndFlags & kHavokArrayCapacityMask) * 4, kArrayMemoryClass);
}

// 0x825DEBE8
void VehicleFlight1064::vf1()
{
    Class82003518_ResetState(this);
    if (!listener)
        listener = new VehicleFlightListener(vehicle->rigidBody, vehicle->flightExtraMass, this);
    if (listener)
        Common_util_825F75C0(vehicle, listener);
}

// 0x825DEC68
void VehicleFlight1064::vf2(bool on)
{
    if (listener)
        listener->isEnabled = on;
}

// 0x825DEC80
void VehicleFlight1064::vf3()
{
    Common_util_8239F790(&windSound, true, 0);
    windPlays = 0;
    unk5CC = 0.0f;
    unk5D0 = 0.0f;
    Class82003518_FreeEntries(this);
    if (listener)
    {
        Common_util_825F7620(vehicle, listener);
        delete listener;
        listener = nullptr;
    }
    flightKind = 0;
    frameRotation = kIdentityQuat;
    inverseFrameRotation = kIdentityQuat;
}

// 0x825DF310
void VehicleFlight1064::vf10(int32_t id)
{
    VehicleSurface82160ACC* const surface = Class82003518_FindEntryById(this, id, 0);
    if (surface && surface->isEnabled)
    {
        surface->push = 0.0f;
        surface->pushDirection = kZero;
    }
}

// 0x821EDE08. Flags the vehicle once wasFlying has held half a second, then plays the wind cue while a steered player
// flies it, its speed, bank and pitch sliders sent when they move past 0.05.
void VehicleFlight1064::vf5(float deltaTime)
{
    int32_t active = wasFlying;
    if (active)
    {
        steadyFlyingTime = deltaTime + steadyFlyingTime;
        if (!(steadyFlyingTime >= 0.5f))
            active = 0;
    }
    else
    {
        steadyFlyingTime = 0.0f;
    }
    Entity* const vehicle = this->vehicle;
    vehicle->vehicleState = active ? (vehicle->vehicleState | 0x400) : (vehicle->vehicleState & ~0x400u);
    vehicle->isFlyingLevel = 0;
    vehicle->isFlyingLevelFlipped = std::fabs(unbalancedTurn.z) > 1.0f;

    auto shouldPlay = [&]() {
        const Entity* const rider = Common_util_82200AA0(vehicle);
        if (!rider || (rider->entityKind != 2 && !Common_util_82206CB0(rider)) || !active || !flightKind)
            return false;
        if (vehicle->disabledCount > 0)
            return false;
        for (Entity* const* other = vehicle->attached; other < vehicle->attachedEnd; ++other)
        {
            if ((*other)->disabledCount > 0)
                return false;
        }
        return Common_util_82201350(vehicle, false) != nullptr;
    };
    if (!shouldPlay())
    {
        if (windPlays)
            Common_util_8239F790(&windSound, true, 0);
        lastWindSpeed = 0.0f;
        windPlays = 0;
        unk5D0 = 0.0f;
        unk5CC = 0.0f;
        return;
    }

    if (!windPlays)
    {
        Common_util_82261608(&vehicle->world->audioWorkspace, &windSound, &params.windCue, vehicle, 4, &vehicle->position, nullptr,
                             1.0f);
        windPlays = 1;
    }
    Common_util_82204B98(&windSound, &vehicle->position);
    auto send = [this](float value, float* last, const char* slider) {
        if (value < *last - 0.05f || value > *last + 0.05f)
        {
            AudioEmitter_SetSliderValue(windSound.emitter, slider, value);
            VehicleEngine_util(windSound.emitter, slider);
            *last = value;
        }
    };

    const float wind = Math_Remap(Length3(vehicle->velocity), 0.0f, 100.0f, 0.0f, 100.0f);
    send(wind, &lastWindSpeed, "engine_wind_speed");

    float angles[3];
    Common_util_82217FD0(vehicle, angles);
    const float roll = std::fabs(angles[2]);
    float bank = 0.0f;
    if (roll > 0.19634955f)
    {
        bank = roll > 1.5707964f ? Math_Remap(roll, 1.5707964f, 3.1415927f, 90.0f, 0.0f)
                                 : Math_Remap(roll, 0.0f, 1.5707964f, 0.0f, 90.0f);
    }
    send(bank, &lastBankAngle, "engine_prop_bankangle");

    Common_util_82217FD0(vehicle, angles);
    const float pitch = Math_Remap(std::fabs(angles[0]), 1.5707964f, 0.0f, 90.0f, 0.0f);
    send(pitch, &lastPitchAngle, "engine_prop_pitchangle");
}

// 0x822562D0. Hands the steering entry's inputs to the mode, the stick turned to the camera by the rider, and eases
// throttle toward throttleTarget.
void VehicleFlight1064::vf6(float deltaTime)
{
    constexpr Vec4 kAlongZ{0.0f, 0.0f, 1.0f, 0.0f}; // v71
    Entity* const vehicle = this->vehicle;
    bool ridden = vehicle->disabledCount > 0;
    for (Entity* const* rider = vehicle->attached; rider < vehicle->attachedEnd && !ridden; ++rider)
        ridden = (*rider)->disabledCount > 0;
    const Entity_18E8_08* const steering = ridden ? nullptr : Common_util_82201350(vehicle, false);
    const Entity_18E8_08* const other = ridden ? nullptr : Common_util_82201350(vehicle, true);

    throttleTarget = steering ? Common_util_825DC468(vehicle, steering, 1) - Common_util_825DC468(vehicle, steering, 0) : 0.0f;
    brakeInput = steering ? Common_util_825DC468(vehicle, steering, 0) : 0.0f;
    if (activity == 0.0f)
    {
        throttle = 0.0f;
        return;
    }

    uint8_t blocked = 0;
    if (other)
    {
        Profile* const player = vehicle->ownerPlayer;
        if (player && player->isLocal)
        {
            const WorldLevel* const level = vehicle->world->level;
            blocked = level->gameState ? level->playerFlightBlocked[Session_LookupPlayerValue(player)] : level->flightBlocked;
        }
    }

    float high = 0.0f;
    float low = 0.0f;
    float values[2] = {0.0f, 0.0f};
    float stick[2] = {0.0f, 0.0f};
    float ahead[2] = {0.0f, 0.0f};
    float first = 0.0f;
    float second = 0.0f;
    if (steering)
    {
        high = Common_util_825DC468(vehicle, steering, 1);
        low = Common_util_825DC468(vehicle, steering, 0);
        Common_util_825DC418(vehicle, steering, values);
        first = values[0];
        second = values[1];
        stick[0] = first;
        stick[1] = second;
        WorldMessageTranslateInputs message;
        WorldMessage_Init(&message, kObjMsgActorTranslateInputsToCamRelative);
        Vector3_ToYaw(&values[0], Sandwich(vehicle->rotation, kAlongZ));
        message.angle = values[0] - 1.5707964f;
        message.inputs = stick;
        reinterpret_cast<WorldEntityObject*>(Common_util_82200AA0(vehicle))->vf3(&message);
        ahead[1] = -1.0f;
        message.inputs = ahead;
        reinterpret_cast<WorldEntityObject*>(Common_util_82200AA0(vehicle))->vf3(&message);
    }

    VehicleFlightMode* const mode = this->mode;
    mode->cameraAheadX = ahead[0];
    mode->unk34 = 0;
    mode->rollStick = first;
    mode->leftShoulderHeld = steering && (steering->samples[steering->latestIndex].pressed & 0x100) ? 1 : 0;
    mode->pitchStick = -second;
    mode->hasControl = other && !blocked ? 1 : 0;
    mode->cameraStickX = stick[0];
    mode->cameraStickY = -stick[1];
    mode->cameraAheadY = ahead[1];
    mode->brakeInput = low;
    mode->throttleInput = high;

    const double base =
        throttle * throttleTarget < 0.0f || std::fabs(throttleTarget) >= std::fabs(throttle) ? 0x1.F333333p-1 : 0x1.E041894p-1;
    const float keep = static_cast<float>(std::pow(base, static_cast<double>(deltaTime * 60.0f)));
    throttle = (throttleTarget - throttle) * (1.0f - keep) + throttle;
    if (std::fabs(throttle) < 0.01f)
        throttle = 0.0f;
}

// 0x82249858. Refreshes the vehicle's flags and gravity, then flies in whichever mode has a surface it takes,
// preferring mode unless it isn't a helicopter's and otherMode is.
void VehicleFlight1064::vf8(float)
{
    const Entity* const vehicle = this->vehicle;
    isLocal = !g_isOnline || (vehicle->netObject ? NetObj_IsLocal(vehicle->netObject) : vehicle->isLocal != 0);
    const uint32_t flags = vehicle->vehicleState;
    isOffGround = !(flags & 0x40) && !(flags & 8);
    isInWater = flags & 1;
    steeringIsOff = vehicle->hasGyroscopePower || Vehicle_util_822497B8(vehicle);
    const Vec4 gravity = vehicle->world->gravity;
    this->gravity = gravity;
    gravityDirection = Scale(gravity, 1.0f / std::sqrt(Dot3(gravity, gravity)));

    if (!listener)
        return;
    wasFlying = isFlying;
    if (!this->mode)
    {
        canFly = 0;
        flightKind = 0;
        activity = 0.0f;
        return;
    }

    auto takes = [this](VehicleFlightMode* mode) {
        for (int32_t i = 0; i < surfaces.size; ++i)
        {
            VehicleSurface82160ACC* const surface = Surface(this, i);
            if (mode->vf7(surface) && surface->isEnabled)
                return true;
        }
        return false;
    };
    auto swap = [this]() {
        VehicleFlightMode* const mode = this->mode;
        this->mode = otherMode;
        otherMode = mode;
        flightKind = this->mode->vf22() ? 2 : 1;
    };

    const bool other = otherMode && takes(otherMode);
    if (!takes(this->mode))
    {
        if (otherMode && other)
        {
            swap();
            activity = 1.0f;
            canFly = 1;
            frameRotation = kIdentityQuat; // unk_82DA49B0
            inverseFrameRotation = kIdentityQuat;
            return;
        }
        canFly = 0;
        flightKind = 0;
        activity = 0.0f;
        return;
    }

    activity = 1.0f;
    canFly = 1;
    if (this->mode->vf22())
    {
        flightKind = 2;
        return;
    }
    if (otherMode && otherMode->vf22() && other)
    {
        swap();
        frameRotation = kIdentityQuat;
        inverseFrameRotation = kIdentityQuat;
        return;
    }
    flightKind = 1;
}

// 0x825DED38. out is a turned by c, moved by d and placed on the vehicle; out2 is b's direction turned the same way
// times a lift from throttle, which the surface for id takes as its push too.
float VehicleFlight1064::vf9(int32_t id, const Vec4* a, const Vec4* b, const Vec4* c, const Vec4* d, int32_t e,
                             int32_t f, int32_t g, float h, Vec4* out, Vec4* out2, Vec4* out3, Vec4* out4)
{
    const Entity* const vehicle = this->vehicle;
    const Vec4 rotation = vehicle->rotation;
    const Vec4 position = vehicle->position;
    *out = Add(Sandwich(rotation, Add(Sandwich(*c, *a), *d)), position);
    const Vec4 direction = Sandwich(rotation, Sandwich(*c, NormalizeOrZero(*b)));
    const float length = Length3(*b);

    float result = throttle;
    float speed = throttle;
    if (!g)
    {
        const float most = vehicle->fuelShare;
        if (speed > 0.0f)
            speed = speed - most >= 0.0f ? most : speed;
        else
            speed = speed + most >= 0.0f ? speed : -most;
    }

    float value = length;
    if (!e)
    {
        if (f)
        {
            value = std::fabs(speed) * length;
            if (throttleTarget < 0.01f)
                value = throttleTarget <= -0.01f ? value * -1.0f : 0.0f;
        }
        else if (std::fabs(h) > 0.01f)
        {
            value = std::fabs(speed * h) * length;
        }
        else
        {
            value = std::fabs(speed) * length;
            if (throttleTarget < -0.01f)
                value *= -1.0f;
        }
    }

    int32_t found = 0;
    if (!lacksWingFrame)
    {
        VehicleSurface82160ACC* const entry = Class82003518_FindEntryById(this, id, 0);
        if (entry)
        {
            found = entry->isUsed;
            // Both kinds keep a float at 0xA0: the wing's strength and the block's spanDirection.x.
            if (entry->vf2())
                static_cast<VehicleSurface82003DA0*>(entry)->strength = length;
            else
                static_cast<VehicleSurface82003CF8*>(entry)->spanDirection.x = length;
            if (found && mode && mode->vf22())
            {
                const Entity* const rider = Common_util_82200AA0(vehicle);
                if (isOffGround && rider && (rider->entityKind == 2 || Common_util_82206CB0(rider)))
                {
                    const VehicleSurface82160ACC* const again = Class82003518_FindEntryById(this, id, 0);
                    const float lift = again ? again->liftShare : 0.0f;
                    value = length;
                    result = lift / length;
                }
            }
            if (entry->isEnabled)
            {
                entry->push = value;
                entry->pushDirection = direction;
            }
        }
    }

    *out3 = kZero;
    *out4 = kZero;
    if (found)
    {
        *out2 = kZero;
    }
    else
    {
        *out2 = Scale(direction, value);
        if (!mode->vf22())
            *out = position;
    }
    return result;
}

// 0x825DF4F8
void Class82003518_ResetState(VehicleFlight1064* flight)
{
    flight->flightKind = 0;
    flight->listener = nullptr;
    flight->wingsDisagree = 0;
    flight->hasForward = 0;
    flight->hasUp = 0;
    flight->isGliding = 0;
    flight->lacksWingFrame = 0;
    flight->localForward = flight->defaultForward;
    flight->localUp = flight->defaultUp;
    flight->localRight = flight->defaultRight;
    flight->worldForward = flight->defaultForward;
    flight->worldUp = flight->defaultUp;
    flight->worldRight = flight->defaultRight;
    flight->levelForward = flight->defaultForward;
    flight->pitch = 0.0f;
    flight->roll = 0.0f;
    flight->heading = 0.0f;
    flight->unbalancedTurn = kZero;
    flight->isUnbalanced = 0;
    flight->isTooWeakToLift = 0;
    flight->liftFactor = 1.0f;
    flight->liftToWeight = 1.0f;
    flight->pushScale = 0.0f;
    flight->wingPush = kZero;
    flight->rotorPush = kZero;
    flight->rotorDirection = kZero;
    flight->unk4C0 = 0.0f;
    flight->forwardThrust = 0.0f;
    flight->thrust = 0.0f;
    flight->rotorThrust = 0.0f;
    flight->thrustImpulse = kZero;
    for (int32_t i = 0; i < 6; ++i)
        flight->turnState[i] = 0.0f;
    flight->unk560 = 0.0f;
    flight->unk564 = 0.0f;
    flight->unk568 = 0.0f;
    flight->unk56C = 0.0f;
    flight->rollControlKind = 0;
    flight->pitchControlKind = 0;
    flight->pitchAxis = g_axisX;
    flight->unk590 = g_axisY;
    flight->unk5A0 = g_axisZ;
    flight->headingTurn = 0.0f;
    flight->yawEaseTime = 0.0f;
    flight->easesYaw = 0;
}

// 0x825DF680
void Class82003518_FreeEntries(VehicleFlight1064* flight)
{
    for (int32_t i = 0; i < flight->surfaces.size; ++i)
    {
        if (VehicleSurface82160ACC* const surface = Surface(flight, i))
            Mem_Free(surface);
    }
    HavokArray& array = flight->surfaces;
    if (array.capacityAndFlags >= 0)
        hkThreadMemory_deallocateChunk(t_havokThreadMemory, array.data,
                                       (array.capacityAndFlags & kHavokArrayCapacityMask) * 4, kArrayMemoryClass);
    array.data = nullptr;
    array.size = 0;
    array.capacityAndFlags = kHavokArrayDontDeallocate | (array.capacityAndFlags & kHavokArrayLocked);
}

// 0x82272E40
VehicleSurface82160ACC* Class82003518_FindEntryById(const VehicleFlight1064* flight, int32_t id, int32_t onlyVf12)
{
    for (int32_t i = 0; i < flight->surfaces.size; ++i)
    {
        VehicleSurface82160ACC* const surface = Surface(flight, i);
        if ((!onlyVf12 || surface->vf12()) && surface->blockId == id)
            return surface;
    }
    return nullptr;
}

// 0x825DF490
int32_t VehicleFlightListener_util_825DF490(const VehicleFlight1064* flight)
{
    return flight->listener && flight->mode->vf21() && flight->isFlying;
}

// ---- The helicopter mode ----

// 0x825E0BA0
void VehicleFlightHeliMode::vf1()
{
    isHovering = 0;
    wasHovering = 0;
}

// 0x825E0BB0. Sets isUsed on each surface whose vf2 is set when its facing, turned by inverseFrameRotation, has any y.
int32_t VehicleFlightHeliMode::vf2(void*, const Matrix44*, int32_t)
{
    for (int32_t i = 0; i < flight->surfaces.size; ++i)
    {
        VehicleSurface82160ACC* const surface = Surface(flight, i);
        if (!surface->vf2())
            continue;
        const Vec4 turned = RotateLanes(flight->inverseFrameRotation, surface->facing, false);
        surface->isUsed = std::fabs(turned.y) >= 0.001f;
    }
    return 0;
}

// 0x825E0CD0
const Vec4* VehicleFlightHeliMode::vf4()
{
    return &flight->levelForward;
}

// 0x825E0CE0
int32_t VehicleFlightHeliMode::vf6(const Matrix44* transform, Vec4*, Vec4* b, Vec4* c)
{
    *b = flight->defaultForward;
    hkVector4_setRotatedDir(c, transform, b);
    return 1;
}

// 0x825E0D20
int32_t VehicleFlightHeliMode::vf7(VehicleSurface82160ACC* surface)
{
    return surface->vf2() && surface->isUsed;
}

// 0x825E0D78
int32_t VehicleFlightHeliMode::vf8(VehicleSurface82160ACC* surface)
{
    return surface->vf2();
}

// 0x825E0D90
void VehicleFlightHeliMode::vf9(float* a, float* b, float* c, float* d, float* e, float* f, float* g, float* h,
                                float* i, float* j, float* k)
{
    *a = params[7];
    *b = params[8];
    *c = params[9];
    *d = params[10];
    *e = params[11];
    *f = params[12];
    *g = params[13];
    *h = params[14];
    *i = params[15];
    *j = params[16];
    *k = params[17];
}

// 0x825E0E08. Takes a heading (targetHeading) from the stick once its direction has held for params[45] seconds and
// gives the turn there in *a, else cameraStickX or nothing; 2 when *a and *b are set.
int32_t VehicleFlightHeliMode::vf10(void*, float* a, float* b, float deltaTime)
{
    VehicleFlight1064* const flight = this->flight;
    const Entity* const vehicle = flight->vehicle;
    const float dead = isHovering ? 0.1f : 0.01f;
    const bool twisting = cameraStickX < -dead || cameraStickX > dead;

    Vector3_ToYaw(&cameraYaw, RotateLanes(vehicle->rotation, NormalizeOrZero(Vec4{cameraAheadX, 0.0f, -cameraAheadY, 0.0f}), false));
    Vec4 flat = vehicle->velocity;
    flat.y = 0.0f;
    bool follow = false;
    if (!isHovering)
        follow = Math_AngleDiffWithin(flight->heading, cameraYaw, 0.4f) || Length3(flat) > 13.0f;

    const Vec4 stick{rollStick, 0.0f, pitchStick, 0.0f};
    const bool pushed = std::fabs(rollStick) > 0.9f || std::fabs(pitchStick) > 0.9f || Length3(stick) > 0.9f;
    bool steering = false;
    if (Dot3(flight->unbalancedTurn, flight->unbalancedTurn) < 0.1f && !isHovering && pushed)
    {
        if (holdsHeading || turnsToHeading)
            stickHoldTime = params[45];
        steering = true;
    }
    else
    {
        if (holdsHeading || turnsToHeading)
        {
            stickHoldTime -= deltaTime;
            steering = stickHoldTime >= 0.0f && follow && (std::fabs(rollStick) >= 0.05f || std::fabs(pitchStick) >= 0.05f) &&
                       !isHovering;
        }
        if (!steering)
        {
            stickHoldTime = 0.0f;
            liftEaseTime = 0.0f;
        }
    }

    if (steering)
    {
        float want = 0.0f;
        Vector3_ToYaw(&want, RotateLanes(vehicle->rotation, NormalizeOrZero(Vec4{-cameraStickX, 0.0f, -cameraStickY, 0.0f}), false));
        float stickYaw = 0.0f;
        Vector3_ToYaw(&stickYaw, NormalizeOrZero(stick));
        bool retarget = true;
        if (holdsHeading)
        {
            if (Math_AngleDiffWithin(stickYaw, lastStickYaw, 0.1f) && !followsCamera && !follow)
            {
                retarget = false;
            }
            else
            {
                holdsHeading = 0;
                turnsToHeading = 1;
                followsCamera = follow;
            }
        }
        else if (turnsToHeading)
        {
            if (Math_AngleDiffWithin(flight->heading, targetHeading, 0.1f) && !followsCamera)
            {
                holdsHeading = 1;
                turnsToHeading = 0;
                retarget = false;
            }
            else if (Math_AngleDiffWithin(stickYaw, lastStickYaw, 0.1f))
            {
                retarget = false;
            }
            else
            {
                followsCamera = follow;
            }
        }
        else if (stickHoldTime >= 0.001f && !Math_AngleDiffWithin(stickYaw, lastStickYaw, 0.1f))
        {
            stickHoldTime = 0.0f;
        }
        else
        {
            stickHoldTime += deltaTime;
            if (stickHoldTime > params[45])
            {
                stickHoldTime = params[45];
                turnsToHeading = 1;
                followsCamera = follow;
            }
        }
        if (retarget)
            targetHeading = want;
        lastStickYaw = stickYaw;
    }
    else
    {
        stickHoldTime = 0.0f;
        turnsToHeading = 0;
        unk14C = 0.0f;
        holdsHeading = 0;
        followsCamera = 0;
    }

    if (turnsToHeading && !followsCamera)
    {
        *a = ShortestTurn(targetHeading, flight->heading) * 0.31830987f;
    }
    else if (holdsHeading)
    {
        *a = 0.0f;
    }
    else if (followsCamera || twisting)
    {
        *a = cameraStickX;
    }
    else
    {
        rollRestTime += deltaTime;
        *a = 0.0f;
        if (rollRestTime <= params[3])
            return 0;
        *b = params[5];
        return 2;
    }
    rollRestTime = 0.0f;
    *b = params[5];
    return 2;
}

// 0x825E1540. *a from cameraStickY, or, after it has rested past params[2] seconds, 0; while a heading is held, how far
// off it the flight still is.
int32_t VehicleFlightHeliMode::vf11(void*, float* a, float* b, float deltaTime)
{
    float value = cameraStickY;
    if (value >= -0.1f && value <= 0.1f)
    {
        pitchRestTime += deltaTime;
        if (pitchRestTime <= params[2])
        {
            *a = 0.0f;
            return 0;
        }
        value = 0.0f;
    }
    else
    {
        pitchRestTime = 0.0f;
        if (turnsToHeading && !followsCamera)
            value = std::fabs(ShortestTurn(targetHeading, flight->heading)) * 0.31830987f - 1.0f;
        else if (holdsHeading)
            value = -1.0f;
    }
    *a = value;
    *b = params[4];
    return 2;
}

// 0x825E1678
float VehicleFlightHeliMode::vf12()
{
    return Math_Remap(flight->listener->mass, params[27], params[25], params[32] * 0.017453292f,
                      params[30] * 0.017453292f);
}

// 0x825E16A8
float VehicleFlightHeliMode::vf13()
{
    return Math_Remap(flight->listener->mass, params[31], params[29], params[32] * 0.017453292f,
                      params[30] * 0.017453292f);
}

// 0x825E1738
int32_t VehicleFlightHeliMode::vf16()
{
    if (isHovering)
        return 0;
    if (turnsToHeading && !followsCamera)
        return holdsHeading != 0;
    return 1;
}

// 0x825E16E0
int32_t VehicleFlightHeliMode::vf17(float* a, float* b)
{
    if (!turnsToHeading || holdsHeading || followsCamera || isHovering)
        return 0;
    *a = targetHeading;
    *b = params[6];
    return 1;
}

// 0x825E1798
float VehicleFlightHeliMode::vf24(void*, float)
{
    return Math_Remap(flight->listener->mass, params[40], params[42], params[41], params[43]);
}

// 0x825E17B8. Scales the part of the probe's list 1 pushes across the flight's worldUp by params[0] while the stick is
// pushed, else by params[1].
void VehicleFlightHeliMode::vf25(void*, const Matrix44*, RigidBodyProbe* probe, Vec4*, Vec4*)
{
    const float x = std::fabs(rollStick);
    const float z = std::fabs(pitchStick);
    const float keep = (x - z >= 0.0f ? x : z) >= 0.05f ? params[0] : params[1];
    const Vec4 axis = flight->worldUp;
    for (int32_t i = 0;; ++i)
    {
        InlineArray* list = ProbeList(probe, 1);
        int32_t id = 0;
        float length = 0.0f;
        Vec4 point;
        Vec4 impulse;
        uint32_t flags = 0;
        if (!list || !Common_util_8234C330(i, &id, &length, &point, &impulse, &flags, list))
            break;
        const Vec4 along = Scale(axis, Dot3(impulse, axis));
        impulse = Add(Scale(Sub(impulse, along), keep), along);
        list = ProbeList(probe, 1);
        if (list)
            FnTable82004F20_util(i, id, &point, &impulse, flags, list);
    }
}

// 0x825E1918. Flips isHovering once the wings stayed open (or not) for hoverSwitchDelay, then sets the lift d: held
// against a while hovering, else eased by the wing spread and capped by the vehicle's speeds. Surfaces take its share.
void VehicleFlightHeliMode::vf26(void* body, Vec4* a, Vec4*, Vec4*, Vec4* d, Vec4*, Vec4*, float deltaTime)
{
    VehicleFlight1064* const flight = this->flight;
    const float spread = throttleInput - brakeInput;
    const float mass = flight->listener->mass;
    const float lift = d->y;
    const bool open = throttleInput > 0.9f && brakeInput > 0.9f;
    const bool shut = throttleInput < 0.9f || brakeInput < 0.9f;
    if ((open && !isHovering) || (shut && isHovering))
    {
        const float left = hoverSwitchDelay - deltaTime;
        hoverSwitchDelay = left <= 0.0f ? 0.0f : left;
    }
    if (hoverSwitchDelay == 0.0f)
    {
        hoverSwitchDelay = 0.15f;
        isHovering = !isHovering;
    }
    if (std::fabs(spread) < 0.1f)
    {
        speedRampTimer = 2.0f;
    }
    else
    {
        const float left = speedRampTimer - deltaTime;
        speedRampTimer = left >= 0.0f ? left : 0.0f;
    }

    const float x = std::fabs(rollStick);
    const float z = std::fabs(pitchStick);
    const float most = x - z >= 0.0f ? x : z;
    Vec4 velocity = HavokRigidBody_LinearVelocity(body);
    float share = 0.01f;
    if (isHovering && std::fabs(lift) > 0.01f && Dot3(flight->unbalancedTurn, flight->unbalancedTurn) < 0.1f && !flight->isUnbalanced)
    {
        if (!wasHovering)
            arrestsFall = 1;
        float push;
        if (arrestsFall)
        {
            push = -a->y;
            if (std::fabs(a->y / mass) < 2.0f)
            {
                arrestsFall = 0;
                hoverHeight = HavokEntity_Position(body).y;
            }
            else
            {
                push = -flight->gravity.y * mass * deltaTime + push;
            }
        }
        else
        {
            const float hold = -flight->gravity.y - (HavokEntity_Position(body).y - hoverHeight) * params[20];
            push = (hold - velocity.y * 0.15f) * mass * deltaTime;
        }
        velocity.y = 0.0f;
        velocity.w = 0.0f;
        const Vec4 drag = Scale(velocity, -(mass * params[21]));
        push = push > lift ? lift : (push < 0.0f ? 0.0f : push);
        share = push / lift;
        *d = Scale(*d, share);
        d->x *= most;
        d->z *= most;
        *d = Add(*d, drag);
    }
    else
    {
        const float settle = Math_Remap(speedRampTimer, 0.0f, 2.0f, 1.0f, 0.1f);
        const Entity* const vehicle = flight->vehicle;
        const float limitB = vehicle->driveSummary.wingTopSpeed * settle;
        const float limitA = vehicle->driveSummary.topSpeed * settle;
        float push;
        if (spread > -0.01f && lift > 0.0f && flight->isOffGround && !flight->isInWater && !flight->steeringIsOff &&
            Dot3(flight->unbalancedTurn, flight->unbalancedTurn) < 0.1f && !flight->isUnbalanced)
        {
            const float base = (-params[44] - flight->gravity.y) * mass * deltaTime;
            push = (lift - base) * spread + base;
            if (holdsHeading || turnsToHeading)
            {
                liftEaseTime += deltaTime;
                const float target =
                    liftEaseTime > 2.0f ? -a->y : (-(a->y * deltaTime) - push) * (liftEaseTime * 0.5f) + push;
                push = push - target >= 0.0f ? target : push;
            }
        }
        else
        {
            push = lift * spread;
        }

        if (lift > 0.0f)
        {
            const float ratio = push / lift;
            share = ratio < params[46] ? params[46] : (ratio > 1.0f ? 1.0f : ratio);
        }
        else if (spread <= -0.01f)
        {
            share = 0.0f;
        }

        if (!holdsHeading && (!turnsToHeading || !followsCamera))
        {
            *d = Scale(*d, share);
            d->x *= most;
            d->z *= most;
        }
        else
        {
            d->y = share * d->y;
            const float opened = spread <= 0.0f ? 0.0f : spread;
            d->x = opened * d->x * 0.7f;
            d->z = opened * d->z * 0.7f;
        }
        if (turnsToHeading && !followsCamera)
        {
            d->x = 0.0f;
            d->z = 0.0f;
        }
        const float size = Length3(*d);
        if (size > 0.0f)
        {
            const Vec4 direction = Scale(*d, 1.0f / size);
            *d = Scale(*d, Common_util_8224A180(body, &direction, limitA, limitB));
        }
    }

    for (int32_t i = 0; i < flight->surfaces.size; ++i)
    {
        VehicleSurface82160ACC* const surface = Surface(flight, i);
        if (surface->vf2() && surface->isUsed)
            surface->liftShare = surface->push * share;
    }
    wasHovering = isHovering;
}

// ---- The plane mode ----

// 0x825E3438. Takes the turn from the first wing lying flat, into frameRotation with takesRotation set, and sets
// wingsDisagree when another disagrees; then, with that set, keeps only wings meeting the air fast enough.
int32_t VehicleFlightPlaneMode::vf2(void* body, const Matrix44* transform, int32_t takesRotation)
{
    VehicleFlight1064* const flight = this->flight;
    flight->wingsDisagree = 0;
    for (int32_t i = 0; i < flight->surfaces.size; ++i)
    {
        VehicleSurface82160ACC* const surface = Surface(flight, i);
        if (!surface->vf2())
            surface->isUsed = 0;
    }

    bool found = false;
    bool tilted = false;
    Vec4 forward = kZero;
    Vec4 side = kZero;
    for (int32_t i = 0; i < flight->surfaces.size; ++i)
    {
        VehicleSurface82160ACC* const base = Surface(flight, i);
        if (base->vf2() || !base->isEnabled)
            continue;
        auto* const surface = static_cast<VehicleSurface82003CF8*>(base);
        if (std::fabs(surface->liftDirection.y) > 0.9f)
        {
            if (!found)
            {
                side = surface->liftDirection;
                forward = surface->facing;
                found = true;
            }
            else if (Dot3(forward, surface->facing) < 0.9f || std::fabs(Dot3(side, surface->liftDirection)) < 0.9f)
            {
                flight->wingsDisagree = 1;
            }
            surface->isUsed = 1;
        }
        else
        {
            tilted = true;
            surface->isUsed = 0;
        }
    }
    if (!found)
        return 1;

    const float threshold = tilted ? 12.0f : 4.0f;
    if (flight->wingsDisagree)
    {
        bool second = false;
        for (int32_t i = 0; i < flight->surfaces.size; ++i)
        {
            VehicleSurface82160ACC* const base = Surface(flight, i);
            if (base->vf2() || !base->isEnabled || !base->isUsed)
                continue;
            auto* const surface = static_cast<VehicleSurface82003CF8*>(base);
            const Matrix44& m = *transform;
            const Vec4 point = Add(Add(Add(Scale(m.r[0], surface->position.x), Scale(m.r[1], surface->position.y)),
                                       Scale(m.r[2], surface->position.z)),
                                   m.r[3]);
            const Vec4 normal = RotatedDir(transform, surface->facing);
            const Vec4 angular = HavokRigidBody_AngularVelocity(body);
            const Vec4 offset = Sub(point, HavokEntity_CenterOfMass(body));
            const Vec4 turn{angular.y * offset.z - angular.z * offset.y, angular.z * offset.x - angular.x * offset.z,
                            angular.x * offset.y - angular.y * offset.x, 0.0f};
            Vec4 velocity = Add(turn, HavokRigidBody_LinearVelocity(body));
            velocity.w = 0.0f;
            if (Dot3(velocity, normal) > threshold)
            {
                surface->isUsed = 1;
                if (!second)
                {
                    forward = surface->facing;
                    second = true;
                    side = surface->liftDirection;
                }
                else if (Dot3(forward, surface->facing) < 0.9f || std::fabs(Dot3(side, surface->liftDirection)) < 0.9f)
                {
                    return 1;
                }
            }
            else
            {
                surface->isUsed = 0;
            }
        }
    }

    if (takesRotation)
    {
        // The Xbox reads before the table when no turn matches (-1); the port skips that.
        const int32_t index = FnTable82004F20_util_82367C40(forward, side);
        if (index >= 0)
        {
            const Vec4& rotation = kBlockTurns[index];
            flight->frameRotation = rotation;
            flight->inverseFrameRotation = Vec4{-rotation.x, -rotation.y, -rotation.z, rotation.w};
        }
    }
    return 0;
}

// 0x825E3838
const Vec4* VehicleFlightPlaneMode::vf4()
{
    return &flight->worldForward;
}

// 0x825E3848
int32_t VehicleFlightPlaneMode::vf5()
{
    return flight->thrust < 0.1f;
}

// 0x821D5390
int32_t VehicleFlightPlaneMode::vf7(VehicleSurface82160ACC* surface)
{
    return !surface->vf2() && surface->isUsed;
}

// 0x825E3870
int32_t VehicleFlightPlaneMode::vf8(VehicleSurface82160ACC* surface)
{
    return !surface->vf2();
}

// 0x825E38A8
void VehicleFlightPlaneMode::vf9(float* a, float* b, float* c, float* d, float* e, float* f, float* g, float* h,
                                 float* i, float* j, float* k)
{
    *a = params[10];
    *b = params[11];
    *c = params[12];
    *d = params[13];
    *e = params[14];
    *f = params[15];
    *g = params[16];
    *h = params[17];
    *i = params[18];
    *j = params[19];
    *k = params[20];
}

// 0x825E3920. With both sticks centred and the pitch off the vertical, counts rollRestTime up and gives 2 past
// params[23]; else a is rollStick and b params[25] eased by pitchStick, and 1 or 2 by the pitch and roll.
int32_t VehicleFlightPlaneMode::vf10(void*, float* a, float* b, float deltaTime)
{
    const float pitch = std::fabs(flight->pitch);
    if (pitchStick > -0.1f && pitchStick < 0.1f && (pitch < 1.0207963f || pitch > 2.1207964f) && rollStick > -0.1f &&
        rollStick < 0.1f)
    {
        rollRestTime += deltaTime;
        *a = 0.0f;
        if (rollRestTime > params[23])
        {
            *b = params[25];
            return 2;
        }
        return 0;
    }

    *b = params[25] * Clamp(1.0f - std::fabs(pitchStick), 0.1f, 1.0f);
    rollRestTime = 0.0f;
    *a = rollStick;
    if (unk34 || (pitch >= 1.4707963f && pitch <= 1.6707964f))
        return 1;
    if (std::fabs(rollStick) < 0.25f && std::fabs(flight->roll) > 1.6707964f)
        return 1;
    return 2;
}

// 0x825E3A90
int32_t VehicleFlightPlaneMode::vf11(void*, float* a, float*, float)
{
    if (pitchStick > -0.1f && pitchStick < 0.1f)
    {
        *a = 0.0f;
        return 0;
    }
    pitchRestTime = 0.0f;
    *a = (1.0f - std::fabs(rollStick) * 0.0f) * pitchStick; // the Xbox scales rollStick by 0 here
    return 1;
}

// 0x825E3B58
int32_t VehicleFlightPlaneMode::vf15(float* out)
{
    if (rollStick > -0.1f && rollStick < 0.1f)
        return 0;
    *out = rollStick;
    return 1;
}

// 0x825E3B98
void VehicleFlightPlaneMode::vf18(float* c, float b)
{
    if (unk34)
        *c = params[38] * b + *c;
}

// 0x825E3BB8
int32_t VehicleFlightPlaneMode::vf19()
{
    if (std::fabs(rollStick) > 0.1f)
        return 1;
    const float roll = std::fabs(flight->roll);
    return roll > 0.2f && roll < 1.7707964f;
}

// 0x825E3C18
int32_t VehicleFlightPlaneMode::vf21()
{
    return flight->hasUp && hasControl;
}

// 0x825E3C40. fastTime counts the time going faster than 3 along worldForward; until it passes 2 this gives params[3].
float VehicleFlightPlaneMode::vf24(void* body, float deltaTime)
{
    if (!hasControl)
        return params[7];
    VehicleFlight1064* const flight = this->flight;
    if (flight->wingsDisagree)
        return params[6];
    if (flight->isOffGround && !flight->isInWater)
    {
        fastTime = 0.0f;
    }
    else
    {
        fastTime = Dot3(HavokRigidBody_LinearVelocity(body), flight->worldForward) > 3.0f ? fastTime + deltaTime : 0.0f;
        if (!(fastTime > 2.0f))
            return params[3];
    }
    return flight->isGliding ? glideParams[6] : params[4];
}

// 0x825E3D10. Moves the probe's list 1 pushes to the transform's origin, scaling their part against worldForward by
// keep and the rest by params[2]; list 2's pushes across worldUp go into a and are taken off the list.
void VehicleFlightPlaneMode::vf25(void* body, const Matrix44* transform, RigidBodyProbe* probe, Vec4* a, Vec4*)
{
    VehicleFlight1064* const flight = this->flight;
    float keep;
    if (flight->isInWater)
        keep = params[1];
    else if (flight->isGliding)
        keep = Math_Remap(std::fabs(flight->worldForward.y), 0.0f, 1.0f, glideParams[0], params[0]);
    else
        keep = params[0];
    Vec4 axis = flight->worldForward;
    const float scale = CountScale_Get(static_cast<const Entity*>(HavokEntity_UserData(body)), flight->isLocal);

    int32_t id = 0;
    float length = 0.0f;
    Vec4 point = kZero;
    Vec4 impulse = kZero;
    uint32_t flags = 0;
    for (int32_t i = 0;; ++i)
    {
        InlineArray* list = ProbeList(probe, 1);
        if (!list || !Common_util_8234C330(i, &id, &length, &point, &impulse, &flags, list))
            break;
        point = transform->r[3];
        const float against = -Dot3(impulse, axis);
        const float held = against < 0.0f ? 0.0f : (against > length ? length : against);
        const Vec4 part = Scale(axis, -held);
        impulse = Scale(Add(Scale(Sub(impulse, part), params[2]), Scale(part, keep)), scale);
        list = ProbeList(probe, 1);
        if (list)
            FnTable82004F20_util(i, id, &point, &impulse, flags, list);
    }

    InlineArray* list = ProbeList(probe, 2);
    int32_t index = list ? list->count : 0;
    axis = flight->worldUp;
    while (index != 0)
    {
        --index;
        list = ProbeList(probe, 2);
        if (list)
            Common_util_8234C330(index, &id, &length, &point, &impulse, &flags, list);
        const float across = std::fabs(Dot3(impulse, axis));
        if (across > 0.0f)
            *a = Add(*a, Scale(axis, (flight->isOffGround ? params[4] : params[3]) * across));
        list = ProbeList(probe, 2);
        if (list && index < list->count)
            InlineArray_Remove(list, list->data + list->elementSize * index);
    }
}

// 0x825E4020. Sets e to the flight's up (-gravityDirection) times a lift from e, a and b turned into its frame, held
// through liftLimit and lastLift; with wingsDisagree set it only drops e's small x and z.
void VehicleFlightPlaneMode::vf26(void* body, Vec4* a, Vec4* b, Vec4*, Vec4*, Vec4* e, Vec4*, float deltaTime)
{
    VehicleFlight1064* const flight = this->flight;
    if (!flight->isOffGround && pitchStick < 0.2f && !flight->wingsDisagree)
    {
        *e = kZero;
        return;
    }

    const Vec4 up = Scale(flight->gravityDirection, -1.0f);
    Vec4 turn;
    Quaternion_FromTwoVectors(&turn, g_axisY, up);
    const Vec4 lift = RotateLanes(turn, *e, false);
    const Vec4 turnedB = RotateLanes(turn, *b, false);
    const Vec4 turnedA = RotateLanes(turn, *a, false);
    const float size = Length3(lift);

    if (flight->wingsDisagree)
    {
        if (std::fabs(e->x) < std::fabs(e->y) * 0.1f)
            e->x = 0.0f;
        if (std::fabs(e->z) < std::fabs(e->y) * 0.1f)
            e->z = 0.0f;
        return;
    }

    const bool gliding = flight->isGliding != 0;
    float k = gliding ? glideParams[7] : params[8];
    if (flight->pitch < 0.0f)
        k = Math_Remap(flight->pitch, 0.0f, -1.5707964f, k, params[9]);
    float amount = (size - lift.y) * k + lift.y;
    if (amount < 0.0f)
        amount = 0.0f;
    const float cap = ((turnedB.y - turnedA.y) - flight->thrustImpulse.y) * params[21];

    const float speed = flight->worldForward.y;
    float factor;
    if (speed < 0.0f)
        factor = glideParams[3] * speed + 1.0f;
    else if (speed < glideParams[1])
        factor = glideParams[2] * speed + 1.0f;
    else
        factor = 1.0f - (speed - glideParams[1]) * (gliding ? glideParams[4] : params[37]);

    float value = factor * amount;
    if (value < 0.0f)
        value = 0.0f;
    if (value > lastLift)
        liftLimit = (value - lastLift) + liftLimit;
    if (liftLimit > cap)
        liftLimit = glideParams[5] * deltaTime * (cap - liftLimit) + liftLimit;
    else
        liftLimit = cap;
    lastLift = value;

    if (!gliding)
    {
        if (value > cap)
            value = cap;
    }
    else
    {
        liftLimit = liftLimit - 500.0f >= 0.0f ? 500.0f : liftLimit;
        if (HavokRigidBody_LinearVelocity(body).y > 50.0f)
            liftLimit = 0.0f;
        if (value > liftLimit)
            value = liftLimit;
    }
    if (value < 0.0f)
        value = 0.0f;
    *e = Scale(up, value);
}

// 0x825E43F8. sqrt(|thrust| / (params[0] * g_airDensity * g_probeDragScale * area / 2)), the area being the probe's
// faces with no neighbour facing along direction; 0 with none.
float VehicleFlightPlaneMode::vf28(RigidBodyProbe* probe, const Vec4* direction)
{
    float area = 0.0f;
    const InlineArray& entries = probe->shapeEntries;
    for (int32_t i = 0; i < entries.count; ++i)
    {
        const auto* const entry = reinterpret_cast<const RigidBodyProbeEntry*>(entries.data + entries.elementSize * i);
        for (int32_t j = 0; j < entry->faceCount; ++j)
        {
            const ProbeFace& face = entry->faces[j];
            if ((face.flags & 0x80) && face.dragCoefficient > 0.0f && Dot3(face.normal, *direction) > 0.9f)
                area = face.area * face.dragCoefficient + area;
        }
    }
    if (!(area > 0.0f))
        return 0.0f;

    const float speed = flight->thrust;
    const float falloff = static_cast<float>(std::exp(static_cast<double>(g_airDensityFalloff * -0.0f)));
    return std::sqrt(std::fabs(speed) / (params[0] * g_airDensity * falloff * g_probeDragScale * area * 0.5f));
}

// ---- The controller ----

// 0x825DF7A0
VehicleFlightListener::VehicleFlightListener(void* body, float extraMass, VehicleFlight1064* flight) : flight(flight)
{
    if (!body)
        return;
    const uint8_t motionType = HavokEntity_MotionType(body);
    if (motionType == 7 || motionType == 6)
        return;
    void* const motion = HavokEntity_Motion(body);
    Matrix44 inertia;
    HavokMotion_Vf5(motion, &inertia);
    inertiaX = inertia.r[0].x;
    inertiaY = inertia.r[1].y;
    inertiaZ = inertia.r[2].z;
    mass = hkpRigidBody_getMass(motion) + extraMass;
}

// 0x825DF8A0
void VehicleFlightListener::vf0(void* body, const Matrix44* transform, RigidBodyProbe* probe, float deltaTime)
{
    if (!isEnabled)
        return;
    VehicleFlightListener_vf0_helper(this, probe);
    VehicleFlightListener_vf0_helper_825DFCD8(this, body, transform, probe, deltaTime);
}

// 0x825DF900. Sums each surface's pushes from the probe's list 2 into its pushDirection and push, taking them off it.
void VehicleFlightListener_vf0_helper(VehicleFlightListener* controller, RigidBodyProbe* probe)
{
    VehicleFlight1064* const flight = controller->flight;
    for (int32_t i = 0; i < flight->surfaces.size; ++i)
    {
        VehicleSurface82160ACC* const surface = Surface(flight, i);
        if (surface->takesProbePushes && surface->isEnabled)
        {
            surface->push = 0.0f;
            surface->pushDirection = kZero;
        }
    }

    InlineArray* list = ProbeList(probe, 2);
    int32_t index = list ? list->count : 0;
    int32_t id = 0;
    float length = 0.0f;
    while (index)
    {
        --index;
        Vec4 point;
        Vec4 impulse{};
        uint32_t flags;
        if (InlineArray* const entries = ProbeList(probe, 2))
            Common_util_8234C330(index, &id, &length, &point, &impulse, &flags, entries);
        VehicleSurface82160ACC* const surface = Class82003518_FindEntryById(flight, id, 1);
        if (!surface)
            continue;
        const Vec4 direction = Scale(impulse, 1.0f / length);
        if (surface->isEnabled && length > 0.01f)
        {
            if (surface->push <= 0.0f)
            {
                surface->push = length;
                surface->pushDirection = direction;
            }
            else
            {
                surface->pushDirection = Add(Scale(surface->pushDirection, surface->push), Scale(direction, length));
                const float total = Length3(surface->pushDirection);
                surface->push = total;
                if (total > 0.01f)
                    surface->pushDirection = Scale(surface->pushDirection, 1.0f / total);
            }
        }
        list = ProbeList(probe, 2);
        if (list && index < list->count)
            InlineArray_Remove(list, list->data + list->elementSize * index);
    }
}

// 0x825DFB60. Pushes each block surface along its summed push, a tenth as hard while the flight's isInWater is set.
void VehicleFlightListener_vf0_helper_825DFB60(VehicleFlightListener* controller, const Matrix44* transform, RigidBodyProbe* probe)
{
    VehicleFlight1064* const flight = controller->flight;
    for (int32_t i = 0; i < flight->surfaces.size; ++i)
    {
        VehicleSurface82160ACC* const surface = Surface(flight, i);
        if (!surface->vf12() || surface->isUsed || flight->mode->vf22())
            continue;
        Vec4 point;
        hkVector4_setTransformedPos(&point, transform, &surface->position);
        const float scale = flight->isInWater ? 0.1f : 1.0f;
        const Vec4 impulse = Scale(surface->pushDirection, surface->push * scale);
        if (InlineArray* const list = ProbeList(probe, 2))
            SphereBodyProbe_util(list, surface->blockId, &point, &impulse, 0);
    }
}

// 0x825DFCD8
void VehicleFlightListener_vf0_helper_825DFCD8(VehicleFlightListener* controller, void* body, const Matrix44* transform,
                                       RigidBodyProbe* probe, float deltaTime)
{
    VehicleFlight1064* const flight = controller->flight;
    if (flight->mode)
        flight->mode->vf2(body, transform, 0);
    if (flight->otherMode)
        flight->otherMode->vf2(body, transform, 0);
    if (!flight->canFly || !flight->mode)
    {
        flight->isFlying = 0;
        flight->canFly = 0;
        return;
    }
    flight->isGliding = flight->isInWater ? 0 : flight->mode->vf5();
    VehicleFlightListener_vf0_helper_825E0090(controller, body, transform, deltaTime);
    VehicleFlightListener_vf0_helper_825DFB60(controller, transform, probe);
    VehicleFlightListener_vf0_helper_825E0818(controller, &flight->worldForward, &flight->worldUp, &flight->worldRight);
    VehicleFlightListener_vf0_helper_825E20A0(controller, deltaTime);
    VehicleFlightListener_vf0_helper_825E2250(controller, body, transform, probe, deltaTime);
    const int32_t flying = VehicleFlightListener_vf0_helper_825E2DA0(controller, body, deltaTime);
    if (flying)
    {
        if (!flight->isFlying)
        {
            flight->mode->rollRestTime = 0.0f;
            flight->mode->pitchRestTime = 0.0f;
            flight->turnState[5] = 0.0f;
            flight->turnState[4] = 0.0f;
            flight->turnState[3] = 0.0f;
            flight->lastPitchSpin = kZero;
            flight->lastRollSpin = kZero;
            flight->lastYawSpin = kZero;
        }
        flight->flyingTime += deltaTime;
    }
    else
    {
        if (flight->isFlying)
        {
            flight->mode->vf1();
            flight->notFlyingTime = 0.0f;
        }
        flight->flyingTime = 0.0f;
        flight->notFlyingTime += deltaTime;
    }
    flight->isFlying = flying;

    if (flight->steeringIsOff || flight->wingsDisagree)
    {
        // unk_82168910 and unk_82168900.
        const float damping = flight->steeringIsOff ? 0.93f : 0.96f;
        probe->spinScale = Vec4{probe->spinScale.x * damping, probe->spinScale.y * damping, probe->spinScale.z * damping, 0.0f};
        probe->dampsSpin = 1;
    }
    else
    {
        VehicleFlightListener_vf0_helper_825E4890(controller, body, transform, probe, deltaTime);
    }
    VehicleFlightListener_vf0_helper_825E1EF8(controller, body, probe, deltaTime);
    for (int32_t i = 0; i < flight->surfaces.size; ++i)
        Surface(flight, i)->vf13();
    flight->modeForward = *flight->mode->vf4();
}

// 0x825E0090. Works out the flight's axes from its surfaces: localForward to localRight turned by inverseFrameRotation,
// worldForward to worldRight in the world.
void VehicleFlightListener_vf0_helper_825E0090(VehicleFlightListener* controller, void* body, const Matrix44* transform,
                                       float deltaTime)
{
    VehicleFlight1064* const flight = controller->flight;
    float most = 0.0f;
    float best = 0.0f;
    float bestSoFar = 0.0f;
    flight->localForward = kZero;
    flight->localUp = kZero;
    flight->localRight = kZero;
    flight->worldForward = kZero;
    flight->worldUp = kZero;
    flight->lacksWingFrame = 0;
    if (flight->mode->vf2(body, transform, 1))
        flight->lacksWingFrame = 1;

    for (int32_t i = 0; i < flight->surfaces.size; ++i)
    {
        if (!flight->mode->vf7(Surface(flight, i)))
            continue;
        Vec4 out{};
        Vec4 out2{};
        if (Surface(flight, i)->vf4(flight, body, transform, &out, &out2, &most))
        {
            flight->localForward = Add(flight->localForward, RotateLanes(flight->inverseFrameRotation, out, false));
            flight->worldForward = Add(flight->worldForward, out2);
        }
        Vec4 out3{};
        Vec4 out4{};
        Surface(flight, i)->vf5(flight, body, transform, &flight->gravityDirection, &out3, &out4, &best);
        if (best > bestSoFar)
        {
            flight->worldUp = out4;
            flight->localUp = RotateLanes(flight->inverseFrameRotation, out3, false);
            bestSoFar = best;
        }
    }

    float target = 0.35f;
    if (flight->isOffGround)
        target = most < 0.5f ? 0.5f : (most > 1.0f ? 1.0f : most);
    const float step = deltaTime * 0.2f;
    flight->controlStrength += Clamp(target - flight->controlStrength, -step, step);
    flight->hasForward = 1;
    flight->hasUp = 1;

    if (Dot3(flight->localForward, flight->localForward) <= 0.5f || Dot3(flight->worldForward, flight->worldForward) <= 0.5f)
    {
        flight->hasForward = flight->mode->vf6(transform, &flight->localUp, &flight->localForward, &flight->worldForward);
        if (!flight->hasForward)
        {
            flight->localForward = RotateLanes(flight->inverseFrameRotation, flight->defaultForward, false);
            flight->worldForward = RotatedDir(transform, flight->defaultForward);
        }
        else
        {
            flight->localForward = RotateLanes(flight->frameRotation, flight->localForward, true);
        }
    }
    else
    {
        flight->localForward = Scale(flight->localForward, 1.0f / Length3(flight->localForward));
        flight->worldForward = Scale(flight->worldForward, 1.0f / Length3(flight->worldForward));
    }

    if (Dot3(flight->worldUp, flight->worldUp) <= 0.0001f)
    {
        flight->hasUp = 0;
        flight->localUp = RotateLanes(flight->inverseFrameRotation, flight->defaultUp, false);
        flight->worldUp = RotatedDir(transform, flight->defaultUp);
    }
    else
    {
        flight->worldUp = Scale(flight->worldUp, 1.0f / Length3(flight->worldUp));
        flight->localUp = Scale(flight->localUp, 1.0f / Length3(flight->localUp));
    }

    flight->worldRight = Vec3_Cross(flight->worldUp, flight->worldForward);
    const Vec4& a = flight->localUp;
    const Vec4& b = flight->localForward;
    if (a.x >= b.x - 0.001f && a.x <= b.x + 0.001f && a.y >= b.y - 0.001f && a.y <= b.y + 0.001f &&
        a.z >= b.z - 0.001f && a.z <= b.z + 0.001f)
        flight->localForward = flight->defaultForward;
    flight->localRight = Vec3_Cross(flight->localUp, flight->localForward);
}

// 0x825E0818. a to c are the flight's worldForward, worldUp and worldRight; sets the angles pitch to heading.
void VehicleFlightListener_vf0_helper_825E0818(VehicleFlightListener* controller, const Vec4* a, const Vec4* b, const Vec4* c)
{
    VehicleFlight1064* const flight = controller->flight;
    const Vec4& up = flight->localUp;
    const float facing = Dot3(*a, up);
    if (facing > 0.98f)
    {
        const Vec4 down = Scale(*b, -1.0f);
        const float s = Dot3(up, down) / Dot3(up, up);
        flight->levelForward = Sub(down, Scale(up, s));
    }
    else if (facing >= -0.98f)
    {
        const float s = Dot3(up, *a) / Dot3(up, up);
        flight->levelForward = Sub(*a, Scale(up, s));
    }
    else
    {
        const float s = Dot3(up, *b) / Dot3(up, up);
        flight->levelForward = Sub(*b, Scale(up, s));
    }
    const float length = Length3(flight->levelForward);
    if (length <= 0.0f)
        flight->levelForward = up;
    else
        flight->levelForward = Scale(flight->levelForward, 1.0f / length);

    flight->heading = Math_AcosClamped(Dot3(flight->localForward, flight->levelForward));
    if (flight->levelForward.x < 0.0f)
        flight->heading *= -1.0f;
    Vec4 turn;
    hkQuaternion_setAxisAngle(&turn, &flight->localUp, -flight->heading);
    const Vec4 turnedC = RotateLanes(turn, *c, false);
    const Vec4 turnedA = RotateLanes(turn, *a, false);
    flight->roll = Math_AcosClamped(Dot3(flight->localRight, turnedC));
    if (turnedC.y < 0.0f)
        flight->roll *= -1.0f;
    flight->pitch = Math_AcosClamped(Dot3(flight->localForward, turnedA));
    if (turnedA.y < 0.0f)
        flight->pitch *= -1.0f;
}

// 0x825E1EF8
void VehicleFlightListener_vf0_helper_825E1EF8(VehicleFlightListener* controller, void* body, RigidBodyProbe* probe, float deltaTime)
{
    VehicleFlight1064* const flight = controller->flight;
    Vec4 a{};
    Vec4 b{};
    Vec4 c{};
    if (flight->isFlying)
    {
        VehicleFlightListener_vf0_helper_825E2FA0(controller, body, probe, &a, &b, &c, deltaTime);
        flight->mode->vf26(body, &a, &b, &c, &flight->rotorPush, &flight->wingPush, &flight->rotorDirection, deltaTime);
        if (flight->mode->vf27())
        {
            const Vec4 push = c;
            VehicleFlightListener_vf0_helper_825E3358(controller, probe, &push, flight->mode->vf22(), deltaTime);
        }
    }
    const float perSecond = 1.0f / deltaTime;
    const Vec4 linear = Scale(flight->wingPush, perSecond);
    const Vec4 angular = Scale(flight->rotorPush, perSecond);
    VehicleFlightListener_util(probe, 2, -1, &linear);
    VehicleFlightListener_util(probe, 2, -1, &angular);
}

// 0x825E20A0. Adds up the surfaces' pushes: forwardThrust those along worldForward, thrust and rotorThrust their vf11.
void VehicleFlightListener_vf0_helper_825E20A0(VehicleFlightListener* controller, float deltaTime)
{
    VehicleFlight1064* const flight = controller->flight;
    flight->thrust = 0.0f;
    flight->rotorThrust = 0.0f;
    flight->forwardThrust = 0.0f;
    flight->thrustImpulse = kZero;
    for (int32_t i = 0; i < flight->surfaces.size; ++i)
    {
        VehicleSurface82160ACC* const surface = Surface(flight, i);
        Vec4 direction = surface->pushDirection;
        const float length = surface->push;
        if (surface->isUsed || !surface->isEnabled)
        {
            flight->rotorThrust += surface->vf11();
            continue;
        }
        flight->thrustImpulse = Add(Scale(direction, length * deltaTime), flight->thrustImpulse);
        if (length < -0.1f)
            direction = Scale(direction, -1.0f);
        if (Dot3(direction, flight->worldForward) > 0.01f)
            flight->forwardThrust += length;
        flight->thrust += surface->vf11();
    }
}

// 0x825E2250. The mode's pushes for the step into wingPush and rotorPush, then the surfaces' turn into rotorDirection.
void VehicleFlightListener_vf0_helper_825E2250(VehicleFlightListener* controller, void* body, const Matrix44* transform,
                                       RigidBodyProbe* probe, float deltaTime)
{
    VehicleFlight1064* const flight = controller->flight;
    flight->wingPush = kZero;
    flight->rotorPush = kZero;
    flight->rotorDirection = kZero;
    flight->unk4C0 = 0.0f;
    flight->mode->vf25(body, transform, probe, &flight->wingPush, &flight->rotorPush);
    flight->wingPush = Scale(flight->wingPush, deltaTime);
    flight->rotorPush = Scale(flight->rotorPush, deltaTime);
    VehicleFlightListener_vf0_helper_825E2460(controller, body, deltaTime);
    if (flight->mode->vf22())
    {
        const float mass = hkpRigidBody_getMass(HavokEntity_Motion(body));
        const float length = Length3(flight->rotorPush);
        if (length > 0.1f)
        {
            const float scale = (1.2f - flight->gravity.y) * mass * deltaTime / length;
            if (scale > 1.0f)
                flight->rotorPush = Scale(flight->rotorPush, scale);
        }
    }
    if (Dot3(flight->rotorDirection, flight->rotorDirection) > 0.01f)
        flight->rotorDirection = Scale(flight->rotorDirection, 1.0f / Length3(flight->rotorDirection));
}

// 0x825E2DA0. Whether the flight flies this step: its pushes against the weight, with a surface that took one in.
int32_t VehicleFlightListener_vf0_helper_825E2DA0(VehicleFlightListener* controller, void* body, float deltaTime)
{
    VehicleFlight1064* const flight = controller->flight;
    int32_t i = 0;
    for (; i < flight->surfaces.size; ++i)
    {
        const VehicleSurface82160ACC* const surface = Surface(flight, i);
        if (surface->isUsed && !surface->givesNoPush)
            break;
    }
    if (i >= flight->surfaces.size)
        return 0;

    const float weight = -(flight->gravity.y * controller->mass * deltaTime);
    const float lift = Length3(flight->wingPush) / weight;
    const float turn = Length3(flight->rotorPush) / weight;
    flight->liftToWeight = lift;
    flight->isTooWeakToLift = !(lift > 1.0f || turn > 1.0f);
    if (flight->isInWater)
    {
        flight->liftFactor = 1.0f;
    }
    else
    {
        const float value = flight->mode->vf22() ? turn * turn : lift * lift;
        flight->liftFactor = value < 0.08f ? 0.08f : (value > 1.0f ? 1.0f : value);
    }
    const int32_t flying = (!flight->isInWater && flight->isOffGround) || !flight->isTooWeakToLift;
    hkpEntity_IsActive(body);
    return flying;
}

// 0x825E2FA0. a is the body's momentum, b and c what the mode's vf26 steers from; pushes the body toward the
// momentum along modeForward, then holds it up while most of the push is along worldForward.
void VehicleFlightListener_vf0_helper_825E2FA0(VehicleFlightListener* controller, void* body, RigidBodyProbe* probe, Vec4* a,
                                       Vec4* b, Vec4* c, float deltaTime)
{
    VehicleFlight1064* const flight = controller->flight;
    Vec4 velocity = HavokRigidBody_LinearVelocity(body);
    velocity.w = 0.0f;
    float along = 0.0001f;
    const float speedSq = Dot3(velocity, velocity);
    if (speedSq > 0.0f)
        along = Dot3(Scale(velocity, 1.0f / std::sqrt(speedSq)), flight->modeForward);
    along = Clamp(along, 0.0001f, 1.0f);

    void* const motion = HavokEntity_Motion(body);
    *a = Scale(velocity, hkpRigidBody_getMass(motion));
    const Vec4 forward = Scale(flight->modeForward, Length3(*a) * along);
    *b = Scale(*flight->mode->vf4(), Length3(forward));
    const Vec4 gravity = Abs(flight->gravityDirection); // unk_82000ED0 masks the sign
    const Vec4 forwardDown = Mul(forward, gravity);
    const Vec4 rest = Sub(*a, Sub(forward, forwardDown));
    *c = Sub(rest, forwardDown);

    const float s = flight->mode->vf3() * flight->controlStrength;
    const Vec4 steer = Scale(*b, s);
    const Vec4 steerDown = Mul(steer, gravity);
    const Vec4 steerAcross = Sub(steer, steerDown);
    const Vec4 blended = Add(Scale(forwardDown, s - 1.0f), Scale(forward, 1.0f - s));
    *b = Add(steerAcross, steerDown);
    const Vec4 target = Add(Add(rest, blended), steerAcross);
    const Vec4 impulse = Scale(Sub(target, *a), 1.0f / deltaTime);
    VehicleFlightListener_util(probe, 2, -1, &impulse);

    const float hold = flight->params.climbSpeed * flight->worldForward.y;
    if (flight->mode->vf22() || flight->worldForward.y <= 0.1f || flight->thrust <= 0.1f ||
        flight->forwardThrust / flight->thrust <= 0.5f)
    {
        flight->turnState[0] = 0.0f;
        return;
    }
    flight->turnState[0] += deltaTime;
    if (flight->turnState[0] > 1.0f)
    {
        const float lift =
            (hold - HavokRigidBody_LinearVelocity(body).y) * hkpRigidBody_getMass(motion) * (1.0f / deltaTime);
        if (lift > 0.1f)
        {
            const Vec4 up{0.0f, lift, 0.0f, 0.0f};
            VehicleFlightListener_util(probe, 2, -1, &up);
        }
    }
}

// 0x825E3358. Pushes the body toward push, less the step's pushes; with levelOnly set, not up or down.
void VehicleFlightListener_vf0_helper_825E3358(VehicleFlightListener* controller, RigidBodyProbe* probe, const Vec4* push,
                                       int32_t levelOnly, float deltaTime)
{
    VehicleFlight1064* const flight = controller->flight;
    const float scale = flight->params.tuning[0] * deltaTime;
    const Vec4 lift{0.0f, flight->thrustImpulse.y, 0.0f, 0.0f};
    Vec4 v = Scale(Sub(Sub(Sub(*push, flight->wingPush), flight->rotorPush), lift), -scale);
    if (levelOnly)
        v.y = 0.0f;
    const Vec4 impulse = Scale(v, 1.0f / deltaTime);
    VehicleFlightListener_util(probe, 2, -1, &impulse);
}

// 0x825E2460. Steps the surfaces and takes in their pushes, then the turn (unbalancedTurn) from surfaces facing each
// axis that no surface on the other side balances.
void VehicleFlightListener_vf0_helper_825E2460(VehicleFlightListener* controller, void* body, float deltaTime)
{
    // unk_82E2DB40, filled once from unk_82105E60 to unk_82105E80, and unk_82DA32F8.
    static constexpr Vec4 kAxes[3] = {{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}};
    static constexpr int32_t kAcross[3][3] = {{0, 1, 1}, {1, 0, 0}, {0, 0, 0}};
    constexpr int32_t kMost = 32;

    VehicleFlight1064* const flight = controller->flight;
    VehicleFlightMode* const mode = flight->mode;
    const float step = deltaTime * 10.0f;
    flight->pushScale += Clamp(mode->vf24(body, deltaTime) - flight->pushScale, -step, step);
    for (int32_t i = 0; i < flight->surfaces.size; ++i)
    {
        VehicleSurface82160ACC* const surface = Surface(flight, i);
        if (!surface->isEnabled)
            continue;
        surface->vf8(flight->pushScale, deltaTime);
        if (surface->isUsed && (surface->vf2() || !flight->mode->vf22()))
            surface->vf9(&flight->wingPush, &flight->rotorPush, &flight->rotorDirection, &flight->unk4C0);
    }

    flight->unbalancedTurn = kZero;
    flight->isUnbalanced = 0;
    const float spread = flight->mode->throttleInput - flight->mode->brakeInput;
    auto scaled = [&](VehicleSurface82160ACC* surface, float value) {
        if (surface->vf2() && flight->mode->vf22() && surface->isUsed)
            return value * spread;
        return value;
    };

    for (int32_t axis = 0; axis < 3; ++axis)
    {
        int32_t pushing[kMost] = {};
        int32_t idle[kMost] = {};
        for (int32_t i = 0; i < flight->surfaces.size && i < kMost; ++i)
        {
            VehicleSurface82160ACC* const surface = Surface(flight, i);
            if (std::fabs(Dot3(surface->pushAxis, kAxes[axis])) <= 0.9f || !surface->isEnabled)
                continue;
            if (!surface->vf2() && (flight->mode->vf22() || !Surface(flight, i)->isUsed))
                continue;
            if (std::fabs(Surface(flight, i)->stepPush) > 0.0f)
                pushing[i] = 1;
            else
                idle[i] = 1;
        }
        auto marked = [&](int32_t i) { return i < kMost && (pushing[i] || idle[i]); };

        int32_t paired[kMost * 3] = {};
        for (int32_t i = 0; i < flight->surfaces.size; ++i)
        {
            if (!marked(i))
                continue;
            for (int32_t j = 0; j < 3; ++j)
            {
                if (axis == j || !kAcross[axis][j] || paired[i * 3 + j])
                    continue;
                VehicleSurface82160ACC* const surface = Surface(flight, i);
                const float side = (&surface->centredPosition.x)[j];
                if (std::fabs(side) < 0.6f)
                    continue;
                for (int32_t k = 0; k < flight->surfaces.size; ++k)
                {
                    if (k == i || !marked(k) || paired[k * 3 + j])
                        continue;
                    VehicleSurface82160ACC* const other = Surface(flight, k);
                    const float otherSide = (&other->centredPosition.x)[j];
                    if (std::fabs(otherSide) < 0.6f || surface->vf2() != other->vf2())
                        continue;
                    if ((side >= 0.0f ? 1.0f : -1.0f) == (otherSide >= 0.0f ? 1.0f : -1.0f))
                        continue;
                    if (surface->vf2())
                    {
                        const float a = scaled(surface, pushing[i] ? (&surface->pushAxis.x)[axis] * surface->stepPush
                                                                   : surface->vf11() * (&surface->pushAxis.x)[axis]);
                        const float b = scaled(other, pushing[k] ? (&other->pushAxis.x)[axis] * other->stepPush
                                                                 : other->vf11() * (&other->pushAxis.x)[axis]);
                        const float most = surface->vf2() ? 100.0f : 300.0f;
                        if (std::fabs(a - b) >= most)
                            continue;
                    }
                    paired[i * 3 + j] = 1;
                    paired[k * 3 + j] = 1;
                    break;
                }
                if (paired[i * 3 + j])
                    continue;
                if (pushing[i])
                {
                    Vec4 lever = kZero;
                    (&lever.x)[j] = side;
                    const Vec4 force = Scale(surface->pushAxis, scaled(surface, surface->stepPush));
                    flight->unbalancedTurn = Add(flight->unbalancedTurn, Vec3_Cross(lever, force));
                }
                flight->isUnbalanced = 1;
            }
        }
    }

    flight->unbalancedTurn.x = flight->unbalancedTurn.x / controller->mass;
    flight->unbalancedTurn.y = flight->unbalancedTurn.y / controller->mass * -1.0f;
    flight->unbalancedTurn.z = flight->unbalancedTurn.z / controller->mass;
    if (std::fabs(flight->unbalancedTurn.x) > 2.0f)
        flight->unbalancedTurn.x = (flight->unbalancedTurn.x >= 0.0f ? 1.0f : -1.0f) * 2.0f;
    if (std::fabs(flight->unbalancedTurn.y) > 2.0f)
        flight->unbalancedTurn.y = (flight->unbalancedTurn.y >= 0.0f ? 1.0f : -1.0f) * 2.0f;
    if (std::fabs(flight->unbalancedTurn.z) > 4.0f)
        flight->unbalancedTurn.z = (flight->unbalancedTurn.z >= 0.0f ? 1.0f : -1.0f) * 4.0f;
}

// 0x825E4890. Gathers the surfaces' turn inputs, scales them by the mass into the mode's vf9 ranges and turns the
// body by them: through 825E5898 while the controller flies, else straight through the probe while isFlying is set.
void VehicleFlightListener_vf0_helper_825E4890(VehicleFlightListener* controller, void* body, const Matrix44* transform,
                                       RigidBodyProbe* probe, float deltaTime)
{
    VehicleFlight1064* const flight = controller->flight;
    float sa = 0.0f;
    float sb = 0.0f;
    float sc = 0.0f;
    float sd = 0.0f;
    float se = 0.0f;
    for (int32_t i = 0; i < flight->surfaces.size; ++i)
    {
        if (!flight->mode->vf8(Surface(flight, i)))
            continue;
        VehicleSurface82160ACC* const surface = Surface(flight, i);
        if (surface->vf6() && surface->isEnabled)
            surface->vf7(body, controller, transform, &sa, &sb, &sc, &sd, &se);
    }

    float turnX = 0.0f;
    float turnY = 0.0f;
    float turnZ = 0.0f;
    if (Dot3(flight->unbalancedTurn, flight->unbalancedTurn) > 0.001f)
    {
        turnX = flight->unbalancedTurn.x;
        turnY = flight->unbalancedTurn.y;
        turnZ = flight->unbalancedTurn.z;
    }

    float minA = 0.0f, minB = 0.0f, minC = 0.0f, d = 0.0f, minE = 0.0f;
    float maxA = 0.0f, maxB = 0.0f, maxC = 0.0f, unused = 0.0f, maxE = 0.0f, k = 0.0f;
    flight->mode->vf9(&minA, &minB, &minC, &d, &minE, &maxA, &maxB, &maxC, &unused, &maxE, &k);
    if (!VehicleFlightListener_util_825DF490(flight))
    {
        k = 0.0f;
        turnX = 0.0f;
        turnY = 0.0f;
        turnZ = 0.0f;
    }

    float a = 0.0f;
    float b = 0.0f;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    if (flight->hasForward || VehicleFlightListener_util_825DF490(flight))
    {
        const float inverse = 1.0f / controller->mass;
        a = Clamp(inverse * sa, minA, maxA);
        b = Clamp(inverse * sb, minB, maxB);
        float c = Clamp(inverse * sc, minC, maxC);
        const float e = Clamp(inverse * se, minE, maxE);
        flight->mode->vf18(&c, b);
        z = VehicleFlightListener_vf0_helper_825E4D78(controller, b, turnZ, deltaTime);
        x = VehicleFlightListener_vf0_helper_825E4FD8(controller, a, d, turnX, deltaTime);
        y = VehicleFlightListener_vf0_helper_825E5378(controller, k, c, e, turnY, deltaTime);
    }

    for (int32_t i = 0; i < flight->surfaces.size; ++i)
        Surface(flight, i)->vf10(controller, x - turnX, a, z - turnZ, b);

    if (VehicleFlightListener_util_825DF490(flight))
    {
        VehicleFlightListener_vf0_helper_825E5898(controller, body, transform, probe, deltaTime);
    }
    else if (flight->isFlying)
    {
        const Vec4 spin{controller->inertiaX * x * -0.3f, controller->inertiaY * y * -0.3f, controller->inertiaZ * z * 0.3f,
                        0.0f};
        const Vec4 impulse = RotatedDir(transform, RotateLanes(flight->frameRotation, Scale(spin, deltaTime), false));
        VehicleFlightListener_util_8234C4F8(probe, -1, &impulse);
    }
}

// 0x825E4D78. The turn from b toward the mode's vf10 angle (or its rollStick) plus torque; while the controller
// flies, turnState[5] takes it in and decays by the mode's vf14.
float VehicleFlightListener_vf0_helper_825E4D78(VehicleFlightListener* controller, float b, float torque, float deltaTime)
{
    VehicleFlight1064* const flight = controller->flight;
    const VehicleFlightParams& params = flight->params;
    flight->turnState[1] = flight->mode->vf12();
    if (b < 0.001f && std::fabs(torque) < 0.001f)
        return 0.0f;

    float target = 0.0f;
    float limit = 0.1f;
    if (VehicleFlightListener_util_825DF490(flight) && std::fabs(torque) <= 0.1f)
    {
        flight->rollControlKind = flight->mode->vf10(nullptr, &target, &limit, deltaTime);
    }
    else
    {
        flight->rollControlKind = 1;
        const float stick = flight->mode->rollStick;
        target = (stick < -0.1f || stick > 0.1f) ? stick : 0.0f;
    }

    float result = 0.0f;
    const float half = params.tuning[10] * 0.5f;
    if (flight->rollControlKind == 2)
    {
        const float d = (flight->turnState[1] * target - flight->roll) / flight->turnState[1] * 0.5f;
        if (b > 0.001f)
        {
            result = Clamp(half * d * d / (half / (flight->controlStrength * limit * b)), -params.tuning[14], params.tuning[14]);
            if (d < 0.0f)
                result *= -1.0f;
        }
    }
    else if (b > 0.001f)
    {
        result = half * target * target / (half / b);
        if (target < 0.0f)
            result *= -1.0f;
    }
    result += torque;

    if (VehicleFlightListener_util_825DF490(flight))
    {
        flight->turnState[5] += result * deltaTime;
        float decay = flight->mode->vf14() * deltaTime;
        if (flight->isInWater)
            decay *= 1.4f;
        flight->turnState[5] *= 1.0f - decay;
    }
    return result;
}

// 0x825E4FD8. The turn from a toward the mode's vf11 angle (or its pitchStick, eased through turnState[7] and scaled
// by c) into turnState[4]; while the controller flies, that also takes torque and decays by the mode's pitchDecay.
float VehicleFlightListener_vf0_helper_825E4FD8(VehicleFlightListener* controller, float a, float c, float torque, float deltaTime)
{
    VehicleFlight1064* const flight = controller->flight;
    const VehicleFlightParams& params = flight->params;
    flight->turnState[2] = flight->mode->vf13();
    if (a < 0.001f && std::fabs(torque) < 0.001f && c < 0.001f)
        return 0.0f;

    float target = 0.0f;
    float limit = 0.1f;
    if (VehicleFlightListener_util_825DF490(flight) && std::fabs(torque) <= 0.01f)
    {
        flight->pitchControlKind = flight->mode->vf11(nullptr, &target, &limit, deltaTime);
    }
    else
    {
        flight->pitchControlKind = 1;
        const float stick = flight->mode->pitchStick;
        target = (stick < -0.1f || stick > 0.1f) ? stick : 0.0f;
    }

    float result = 0.0f;
    flight->turnState[8] = 0.0f;
    if (flight->pitchControlKind == 2)
    {
        const float d = (flight->turnState[2] * target - flight->pitch) / flight->turnState[2] * 0.5f;
        if (a > 0.001f)
        {
            const float half = params.tuning[9] * 0.5f;
            result = Clamp(half * d * d / (half / (flight->controlStrength * limit * a)), -params.tuning[15], params.tuning[15]);
            if (d < 0.0f)
                result *= -1.0f;
        }
        flight->turnState[4] += result * deltaTime;
    }
    else if (a > 0.001f && c > 0.001f && std::fabs(target) > 0.1f)
    {
        result = target * a;
        const float half = params.tuning[11] * 0.5f;
        float turn = half * target * target / half * flight->controlStrength;
        if (target < 0.0f)
            turn *= -1.0f;
        const float sign = turn >= 0.0f ? 1.0f : -1.0f;
        float& eased = flight->turnState[7];
        if (std::fabs(turn) >= 0.01f && (eased >= 0.0f ? 1.0f : -1.0f) == sign)
            eased = Clamp(sign * deltaTime + eased, -1.0f, 1.0f);
        else
            eased = sign * 0.1f;
        if (std::fabs(turn) > 0.01f)
        {
            const bool past = eased - turn >= 0.0f;
            if (sign > 0.0f)
                turn = past ? turn : eased;
            else
                turn = past ? eased : turn;
        }
        flight->turnState[4] = turn * c;
        flight->turnState[8] = flight->turnState[4];
    }

    if (VehicleFlightListener_util_825DF490(flight))
    {
        flight->turnState[4] += torque * deltaTime;
        float decay = flight->mode->pitchDecay * deltaTime;
        if (flight->isInWater)
            decay *= 1.4f;
        flight->turnState[4] *= 1.0f - decay;
    }
    return result;
}

// 0x825E5378. Gives the mode's vf15 rate times c; while the controller flies, sets turnState[3] from k and roll (mode
// vf16) or toward the mode's vf17 heading, then adds the rate and decays it by the mode's yawDecay.
float VehicleFlightListener_vf0_helper_825E5378(VehicleFlightListener* controller, float k, float c, float e, float torque,
                                        float deltaTime)
{
    VehicleFlight1064* const flight = controller->flight;
    const VehicleFlightParams& params = flight->params;
    if (k < 0.001f && c < 0.001f && std::fabs(torque) < 0.001f && e < 0.001f)
        return 0.0f;

    flight->turnState[9] = 0.0f;
    float rate = 0.0f;
    float result = 0.0f;
    if (flight->mode->vf15(&rate) && c > 0.001f)
        result = rate * c;
    if (!VehicleFlightListener_util_825DF490(flight))
        return result;

    const int32_t steered = flight->mode->vf16();
    flight->headingTurn = 0.0f;
    if (steered)
    {
        const float angle = flight->roll;
        float push = 0.0f;
        bool hold = true;
        if ((angle < -0.05f || angle > 0.05f || std::fabs(rate) > 0.01f) && std::fabs(angle) < 2.3561945f &&
            k > 0.01f)
        {
            const float t = Clamp(std::fabs(angle) / flight->turnState[1], 0.0f, 1.0f);
            const float half = params.tuning[11] * 0.5f;
            float turn = half * t * t / half;
            if (angle < 0.0f)
                turn *= -1.0f;
            const float sign = turn >= 0.0f ? 1.0f : -1.0f;
            float& eased = flight->turnState[6];
            if (std::fabs(turn) >= 0.01f && (eased >= 0.0f ? 1.0f : -1.0f) == sign)
                eased = Clamp(sign * deltaTime * 0.5f + eased, -1.0f, 1.0f);
            else
                eased = sign * 0.05f;
            if (std::fabs(turn) > 0.01f)
            {
                const bool past = eased - turn >= 0.0f;
                if (sign > 0.0f)
                    turn = past ? turn : eased;
                else
                    turn = past ? eased : turn;
            }
            push = turn * k;
            hold = false;
        }
        else if (std::fabs(angle) >= 2.3561945f)
        {
            flight->easesYaw = 1;
            flight->yawEaseTime = 1.8f;
        }
        else if (std::fabs(torque) > 0.01f)
        {
            flight->easesYaw = 1;
            flight->yawEaseTime = 0.9f;
            hold = false;
        }

        const float target = torque * deltaTime * 123.3f + push;
        if (!hold)
        {
            if (!flight->easesYaw)
            {
                flight->turnState[3] = target;
            }
            else
            {
                const float step = deltaTime * 2.0f;
                flight->yawEaseTime -= deltaTime;
                flight->turnState[3] += Clamp(target - flight->turnState[3], -step, step);
                const bool reached = target >= flight->turnState[3] - 0.01f && target <= flight->turnState[3] + 0.01f;
                if (reached || flight->yawEaseTime < 0.01f)
                    flight->easesYaw = 0;
            }
        }
        flight->turnState[9] = flight->turnState[3];
    }
    else
    {
        float heading = 0.0f;
        float limit = 0.0f;
        if (flight->mode->vf17(&heading, &limit) && c > 0.001f)
        {
            const float wrapped = ShortestTurn(heading, flight->heading);
            const float share = wrapped * 0.31830987f;
            const float size = Clamp(std::fabs(share), 0.35f, 1.0f);
            const float turn = (share >= 0.0f ? 1.0f : -1.0f) * size;
            flight->headingTurn = turn;
            const float half = params.tuning[10] * 0.5f;
            float push = Clamp(half * turn * turn / (half / (limit * c)), -params.tuning[14], params.tuning[14]);
            if (wrapped < 0.0f)
                push *= -1.0f;
            flight->turnState[3] += push * deltaTime;
            flight->easesYaw = 1;
            flight->yawEaseTime = 1.8f;
        }
    }

    flight->turnState[3] += result * deltaTime;
    float decay = flight->mode->yawDecay * deltaTime;
    if (flight->isInWater)
        decay *= 1.4f;
    flight->turnState[3] *= 1.0f - decay;
    return result;
}

// 0x825E5898. Damps the spin the body has beyond the last step's turns, then turns it by turnState[5] about
// localForward, turnState[4] about the heading's axis and turnState[3] about localUp, as an impulse through the probe.
void VehicleFlightListener_vf0_helper_825E5898(VehicleFlightListener* controller, void* body, const Matrix44* transform,
                                       RigidBodyProbe* probe, float deltaTime)
{
    static constexpr Vec4 kNegX{-1.0f, 0.0f, 0.0f, 0.0f}; // unk_82E1B990, from unk_821689C0
    VehicleFlight1064* const flight = controller->flight;
    const Vec4 angular = HavokRigidBody_AngularVelocity(body);
    Vec4 spin = Sub(Sub(Sub(angular, flight->lastPitchSpin), flight->lastRollSpin), flight->lastYawSpin);
    Vec4 turn = kZero;
    const float length = Length3(spin);
    if (length >= 1.0f)
    {
        if (length > 10.0f)
            spin = Scale(Scale(spin, 1.0f / Length3(spin)), 10.0f);
        turn = Scale(spin, 1.0f - flight->params.tuning[1] * flight->controlStrength * deltaTime);
    }

    const Vec4 about330 = Scale(RotatedDir(transform, RotateLanes(flight->frameRotation, flight->localForward, false)),
                                flight->turnState[5]);
    turn = Add(turn, about330);
    Vec4 axis;
    if (flight->mode->vf19())
    {
        Vec4 heading;
        hkQuaternion_setAxisAngle(&heading, &g_axisY, flight->heading);
        axis = RotateLanes(heading, kNegX, false);
    }
    else
    {
        axis = RotatedDir(transform, RotateLanes(flight->frameRotation, Scale(flight->localRight, -1.0f), false));
        flight->pitchAxis = axis;
    }
    const Vec4 aboutAxis = Scale(axis, flight->turnState[4]);
    flight->lastPitchSpin = aboutAxis;
    flight->lastRollSpin = about330;
    flight->lastYawSpin = Scale(Scale(flight->localUp, -1.0f), flight->turnState[3]);
    const Vec4 total = Add(Add(turn, aboutAxis), flight->lastYawSpin);

    if (g_probeLiftEnabled && (probe->isEnabled || g_probeLiftForced))
    {
        const Vec4 change = Sub(total, angular);
        Matrix44 inertia{};
        HavokMotion_Vf6(HavokEntity_Motion(body), &inertia);
        Vec4 impulse;
        hkVector4_setRotatedDir_8291BCF0(&impulse, &inertia, &change);
        const float size = Length3(impulse);
        if (size > 13000.0f)
            impulse = Scale(Scale(impulse, 1.0f / size), 13000.0f);
        VehicleFlightListener_util_8234C4F8(probe, -1, &impulse);
    }
}

// ---- Shared helpers ----

// 0x825DC558
float Entity_1060::vf9(int32_t, const Vec4*, const Vec4*, const Vec4*, const Vec4*, int32_t, int32_t, int32_t, float,
                       Vec4*, Vec4* out2, Vec4* out3, Vec4* out4)
{
    *out2 = kZero;
    *out3 = kZero;
    *out4 = kZero;
    return 0.0f;
}

// 0x8234C330
int32_t Common_util_8234C330(int32_t index, int32_t* id, float* length, Vec4* point, Vec4* impulse, uint32_t* flags,
                             InlineArray* list)
{
    if (index < 0 || index >= list->count)
        return 0;
    const auto* const entry = reinterpret_cast<const ProbeImpulse*>(list->data + list->elementSize * index);
    *point = entry->point;
    *length = entry->length;
    *id = entry->id;
    *impulse = entry->impulse;
    *flags = entry->flags;
    return 1;
}

// 0x8234C3A8
void FnTable82004F20_util(int32_t index, int32_t id, const Vec4* point, const Vec4* impulse, uint32_t flags,
                          InlineArray* list)
{
    if (index < 0 || index >= list->count)
        return;
    auto* const entry = reinterpret_cast<ProbeImpulse*>(list->data + list->elementSize * index);
    entry->id = id;
    entry->flags = flags;
    entry->length = Length3(*impulse);
    entry->point = *point;
    entry->impulse = *impulse;
}

// 0x8224A180
float Common_util_8224A180(void* body, const Vec4* direction, float a, float b)
{
    const Vec4 velocity = HavokRigidBody_LinearVelocity(body);
    const float speed = direction ? Dot3(velocity, *direction) : Length3(velocity);
    const float mph = speed * 2.2369974f;
    const float most = a - b >= 0.0f ? a : b;
    return Math_Remap(-mph >= 0.0f ? 0.0f : mph, most * 0.83f, most, 1.0f, 0.0f);
}

// 0x825DC468
float Common_util_825DC468(const Entity* vehicle, const Entity_18E8_08* entry, int32_t which)
{
    const WorldLevel* const level = vehicle->world->level;
    uint8_t flag;
    if (level->gameState && vehicle->ownerPlayer)
        flag = level->playerEndlessResources[Session_LookupPlayerValue(vehicle->ownerPlayer)];
    else
        flag = level->endlessResources;
    if (flag)
        return 0.0f;
    return entry->samples[entry->latestIndex].triggers[which];
}

// 0x821F5068
float Math_AcosClamped(float x)
{
    if (std::fabs(x) < 1.0f)
        return std::acos(x);
    return x > 0.0f ? 0.0f : 3.1415927f;
}

// 0x825EC650
float CountScale_Get(const Entity* entity, int32_t isLocal)
{
    if (!entity || !g_isOnline || !isLocal || !g_countScale || !entity->usesCountScale)
        return 1.0f;
    const int32_t power = g_countScalePowerOverride != -1 ? g_countScalePowerOverride : entity->countScalePower;
    float base = g_countScaleStep;
    uint32_t bits = static_cast<uint32_t>(power < 0 ? -power : power);
    float scale = 1.0f;
    while (true)
    {
        if (bits & 1)
            scale *= base;
        bits >>= 1;
        if (!bits)
            break;
        base *= base;
    }
    if (power < 0)
        scale = 1.0f / scale;
    return g_maxCountScale * scale;
}

// 0x822497B8. Whether the first rider's held, hurt or off its seat, or the vehicle's disabledCount is up.
int32_t Vehicle_util_822497B8(const Entity* vehicle)
{
    const Entity_18E8* entry = vehicle->riderPads;
    while (entry && !entry->isDriver)
        entry = entry->next;
    if (!entry)
        return 0;
    const Entity* const rider = entry->rider;
    const EntityAC8* const mind = rider->body;
    if (mind->noInputThisStep || mind->noInputCount || mind->noInputTime > 0.0f || !Common_util_822012A8(rider))
        return 1;
    return vehicle->disabledCount > 0;
}
