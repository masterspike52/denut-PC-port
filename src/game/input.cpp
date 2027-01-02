#include "game/input.h"

#include <cmath>
#include <cstring>
#include <utility>

#include "core/array.h"
#include "core/frame_timer.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/engine.h"
#include "game/entity_math.h"
#include "game/game_globals.h"
#include "game/game_mode.h"
#include "game/level_shapes.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/worlds.h"
#include "platform/platform.h"

namespace
{
// 0x821051D8: the g_connectedPads bit of each controller.
constexpr uint32_t kConnectedPadBits[kPadCount] = {1, 2, 4, 8};

// The Xbox's two fsel: NaN and negatives give 0, anything from 1 up gives 1.
float Saturate(float x)
{
    const float clamped = x >= 0.0f ? x : 0.0f;
    return clamped - 1.0f >= 0.0f ? 1.0f : clamped;
}

// One controller's input as it was read for this step.
struct PadReading
{
    uint32_t result;
    platform::PadInput input;
};

// Only index 0 has a profile with saves, so that's whoever starts the game, whatever number the system gives their
// controller. One that comes back with another number, or is used in place of a lost one, gets it as well.
void GiveFirstPadToItsPlayer(PadReading (&pads)[kPadCount])
{
    const PadReading& first = pads[0];
    if (first.result == 0 && (g_session.hasFirstPlayer || first.input.buttons))
        return;
    for (uint32_t i = 1; i < kPadCount; ++i)
    {
        if (pads[i].result != 0 || !pads[i].input.buttons || Profile_FindLocal(static_cast<int32_t>(i)))
            continue;
        platform::SwapPads(0, i);
        std::swap(pads[0], pads[i]);
        return;
    }
}
} // namespace

// 0x8236C930
bool RumbleEffect_Advance(RumbleEffect* effect, float step)
{
    constexpr float kDegreesToRadians = 0x1.1DF46Ap-6f; // flt_820FF5C0
    int32_t done = 0;
    for (int32_t i = 0; i < 2; ++i)
    {
        const RumbleAsset* asset = effect->asset;
        if (effect->elapsedTime >= asset->duration)
        {
            ++done;
            continue;
        }
        const RumbleAssetChannel& source = asset->channels[i];
        RumbleChannel& channel = effect->channels[i];
        channel.level = Saturate(CatmullRom_SampleFloatArray(10, source.levelCurve, false, effect->elapsedTime / asset->duration));
        channel.wavePhase = source.waveSpeed * kDegreesToRadians * step + channel.wavePhase;
        channel.frontDistance = source.frontSpeed * step + channel.frontDistance;
    }
    return done == 2;
}

// 0x821CB3B0. Starts the rumble asset playing from the position on the pad (4 or more for all of them), at the
// strength held to 0..1. With no list or 16 playing, the asset is let go.
void RumbleEffects_Play(const uint32_t* asset, const Vec4* position, float strength, uint32_t pad)
{
    auto* const data = static_cast<RumbleAsset*>(Asset_Get(asset, 0));
    if (!data)
        return;
    RumbleEffect* effect = nullptr;
    if (g_rumbleEffects && Array_Count(g_rumbleEffects) < 16)
        effect = static_cast<RumbleEffect*>(Array_Push(&g_rumbleEffects));
    if (!effect)
    {
        Asset_Release(data);
        return;
    }
    effect->padIndex = pad;
    effect->position = *position;
    effect->asset = data;
    effect->strength = Saturate(strength);
    for (int32_t i = 0; i < 2; ++i)
    {
        const RumbleAssetChannel& source = data->channels[i];
        RumbleChannel& channel = effect->channels[i];
        channel.waveOffset = (source.waveHigh - source.waveLow) * 0.5f + source.waveLow;
        channel.waveAmplitude = (source.waveHigh - source.waveLow) * 0.5f;
        channel.frontDistance = 0.0f;
        channel.wavePhase = source.startPhase;
        channel.level = Saturate(CatmullRom_SampleFloatArray(10, source.levelCurve, false, 0.0f / data->duration));
        effect->elapsedTime = 0.0f;
    }
}

// 0x8236CA08. Raises the pad's motor requests to what the effect asks of them.
void RumbleEffect_Apply(RumbleEffect* effect, uint8_t pad)
{
    RumbleMotors& motors = g_rumbleMotors[pad];
    for (int32_t i = 0; i < 2; ++i)
    {
        const RumbleChannel& channel = effect->channels[i];
        const RumbleAssetChannel& source = effect->asset->channels[i];
        const float wave = Math_PolynomialSin(channel.wavePhase) * channel.waveAmplitude + channel.waveOffset;

        float falloff;
        if (source.falloffNear == 0.0f && source.falloffFar == 0.0f)
        {
            falloff = 1.0f;
        }
        else
        {
            const float dx = effect->position.x - motors.position.x;
            const float dy = effect->position.y - motors.position.y;
            const float dz = effect->position.z - motors.position.z;
            const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (distance > channel.frontDistance + source.falloffFar || !(distance >= channel.frontDistance + source.falloffNear))
                falloff = 0.0f;
            else
                falloff = Saturate(CatmullRom_SampleFloatArray(
                    10, source.falloffCurve, false, Math_Remap(distance - channel.frontDistance, source.falloffNear, source.falloffFar, 1.0f, 0.0f)));
        }

        const float level = channel.level * wave * (effect->strength * falloff);
        if (level > motors.requestedLevels[i])
            motors.requestedLevels[i] = level;
    }
}

// 0x8226BC78. Steps the playing effects with the world's clock and drops the finished ones.
void RumbleEffects_Update()
{
    Array* effects = g_rumbleEffects;
    if (g_isGameplayPaused || !effects)
        return;

    float step = 0.0f;
    if (GameWorld* world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr)
    {
        if (world->clock.stopTime <= 0.0f)
            step = world->clock.timeScale * g_frameTime;
    }

    auto* begin = reinterpret_cast<RumbleEffect*>(effects->begin);
    int32_t count = static_cast<int32_t>(reinterpret_cast<RumbleEffect*>(effects->end) - begin);
    for (int32_t i = 0; i < count; ++i)
    {
        RumbleEffect* effect = &begin[i];
        if (!effect->asset)
            continue;
        effect->elapsedTime += step;
        if (RumbleEffect_Advance(effect, step))
        {
            Asset_Release(effect->asset);
            Array_RemoveElement(effects, effect);
            --i;
            --count;
        }
        else if (effect->padIndex < 4)
        {
            RumbleEffect_Apply(effect, static_cast<uint8_t>(effect->padIndex));
        }
        else
        {
            for (int32_t pad = 0; pad < 4; ++pad)
                RumbleEffect_Apply(effect, static_cast<uint8_t>(pad));
        }
    }
}

// 0x82252640. Sends the pad the motor levels asked for this frame; zero while g_isGameplayPaused is set.
void Rumble_Update(int32_t pad)
{
    if (!(kConnectedPadBits[pad] & g_connectedPads))
        return;

    RumbleMotors& motors = g_rumbleMotors[pad];
    if (motors.isEnabled)
    {
        if (g_isGameplayPaused)
        {
            motors.sentLevels[0] = 0.0f;
            motors.sentLevels[1] = 0.0f;
        }
        else
        {
            motors.sentLevels[0] = motors.requestedLevels[0];
            motors.sentLevels[1] = motors.requestedLevels[1];
        }
    }
    motors.requestedLevels[0] = 0.0f;
    motors.requestedLevels[1] = 0.0f;
    motors.isEnabled = 1;
    motors.motorSpeeds[0] = static_cast<uint16_t>(static_cast<int64_t>(motors.sentLevels[0] * 65535.0f));
    motors.motorSpeeds[1] = static_cast<uint16_t>(static_cast<int64_t>(motors.sentLevels[1] * 65535.0f));

    // g_vibrationOffFlag is a profile flag that turns the vibration off.
    if (const uint32_t flag = static_cast<uint32_t>(g_vibrationOffFlag))
    {
        const Profile* profile = pad == 255 ? g_session.players[0] : Profile_FindLocal(pad);
        if (profile && (profile->globalFlags->data[flag >> 3] & (1 << (flag & 7))))
        {
            motors.motorSpeeds[0] = 0;
            motors.motorSpeeds[1] = 0;
        }
    }
    platform::SetPadVibration(static_cast<uint32_t>(pad), motors.motorSpeeds[0], motors.motorSpeeds[1]);
}

// 0x8236C818. A pad that's unplugged gets an empty sample, so its buttons read as released.
void Input_Update()
{
    PadReading pads[kPadCount];
    for (uint32_t i = 0; i < kPadCount; ++i)
        pads[i].result = platform::GetPadInput(i, &pads[i].input);
    GiveFirstPadToItsPlayer(pads);

    g_connectedPads = 0;
    for (uint32_t i = 0; i < kPadCount; ++i)
    {
        if (pads[i].result == 0)
            g_connectedPads |= kConnectedPadBits[i];
    }
    RumbleEffects_Update();

    for (ControllerPad* pad : g_controllerPads)
    {
        PadReading& reading = pads[pad->index];
        if (reading.result == 0)
        {
            Pad_ProcessState(pad, &reading.input);
        }
        else if (reading.result == platform::kPadNotConnected)
        {
            const PadSample empty = {};
            PadState_Push(&pad->padState, &empty);
        }
        Rumble_Update(pad->index);
    }
}

// 0x8236CF20
void PadState_Reset(PadState* state)
{
    state->latestIndex = 0;
    state->activityFlags = 0;
    state->idleTime = 0.0f;
    for (auto& record : state->samples)
    {
        record.pressed = 0;
        record.released = 0;
        record.held = 0;
        record.buttons = 0;
        record.leftX = 0.0f;
        record.leftY = 0.0f;
        record.rightX = 0.0f;
        record.rightY = 0.0f;
        record.leftTrigger = 0;
        record.rightTrigger = 0;
    }
    for (int i = 0; i < 32; ++i)
    {
        state->heldTimes[i] = 0.0f;
        state->previousHeldTimes[i] = 0.0f;
    }
}

// 0x821CB510. Despite the name, true when the latest sample's buttons, triggers or sticks moved by more than 0.001.
bool PadState_SameAsPrevious(const PadState* state)
{
    constexpr float kTolerance = 0.001f; // flt_820FEFEC
    const PadSample& latest = state->samples[state->latestIndex];
    const PadSample& previous = state->samples[(state->latestIndex + 1) % 2];
    if (latest.buttons != previous.buttons)
        return true;

    const float triggers[2][2] = {{latest.leftTrigger, latest.rightTrigger}, {previous.leftTrigger, previous.rightTrigger}};
    for (int32_t i = 0; i < 2; ++i)
    {
        if (triggers[0][i] < triggers[1][i] - kTolerance || triggers[0][i] > triggers[1][i] + kTolerance)
            return true;
    }

    const float sticks[2][4] = {{latest.leftX, latest.leftY, latest.rightX, latest.rightY},
                                {previous.leftX, previous.leftY, previous.rightX, previous.rightY}};
    for (int32_t i = 0; i < 4; ++i)
    {
        const float delta = sticks[0][i] - sticks[1][i];
        if (delta < -kTolerance || delta > kTolerance)
            return true;
    }
    return false;
}

// 0x821CB628. Makes the sample the latest, times the held buttons and sets the flags in activityFlags.
bool PadState_Push(PadState* state, const PadSample* sample)
{
    constexpr float kMaxIdleTime = 999999.875f; // flt_82109B38
    const uint32_t oldFlags = state->activityFlags;
    state->latestIndex = (state->latestIndex + 1) % 2;
    PadSample& latest = state->samples[state->latestIndex];
    latest = *sample;

    for (int32_t i = 0; i < 32; ++i)
    {
        state->previousHeldTimes[i] = state->heldTimes[i];
        state->heldTimes[i] = (latest.buttons & (1u << i)) ? state->heldTimes[i] + g_frameTime : 0.0f;
    }

    const bool changed = PadState_SameAsPrevious(state);
    uint32_t& flags = state->activityFlags;
    flags = changed ? flags | 0x2 : flags & ~0x2u;

    // 4 and 8: a stick is off centre; 0x100 and 0x200: it came back this sample.
    const bool leftStick = latest.leftX != 0.0f || latest.leftY != 0.0f;
    flags = leftStick ? flags | 0x4 : flags & ~0x4u;
    flags = (oldFlags & 0x4) && !leftStick ? flags | 0x100 : flags & ~0x100u;
    const bool rightStick = latest.rightX != 0.0f || latest.rightY != 0.0f;
    flags = rightStick ? flags | 0x8 : flags & ~0x8u;
    flags = (oldFlags & 0x8) && !rightStick ? flags | 0x200 : flags & ~0x200u;

    flags = latest.buttons ? flags | 0x80 : flags & ~0x80u;
    flags = latest.buttons ? flags | 0x40 : flags & ~0x40u;
    flags = latest.pressed ? flags | 0x10 : flags & ~0x10u;
    flags = latest.released ? flags | 0x20 : flags & ~0x20u;

    // 0x400: a trigger is down; 0x800: they came back this sample.
    const bool triggers = 0.0f + latest.leftTrigger + latest.rightTrigger > 0.0f;
    flags = triggers ? flags | 0x400 : flags & ~0x400u;
    flags = (oldFlags & 0x400) && !triggers ? flags | 0x800 : flags & ~0x800u;

    if (flags)
    {
        state->idleTime = 0.0f;
    }
    else if (state->idleTime < kMaxIdleTime)
    {
        state->idleTime += g_frameTime;
        if (!(state->idleTime < kMaxIdleTime))
            state->idleTime = kMaxIdleTime;
    }
    return changed;
}

// 0x8236CD10. Maps a raw stick past its dead zone to -1..1, re-centring the zone where the stick rests.
void Pad_UpdateStick(ControllerPad* pad, PadSample* sample, float x, float y, int32_t stick)
{
    constexpr float kRestRange = 0x1.999666p+12f; // flt_82109D98, about 6553.4
    auto& zone = pad->sticks[stick];
    if (!(std::fabs(x) > kRestRange) && !(std::fabs(y) > kRestRange) && x == zone.lastX && y == zone.lastY)
    {
        zone.restTime += g_frameTime;
        if (!(zone.restTime < 0.3f))
        {
            zone.centreX = x;
            zone.centreY = y;
            zone.deadZone = 0.2f;
        }
    }
    else
    {
        zone.restTime = 0.0f;
    }

    const float low = zone.deadZone * -32768.0f;
    const float high = zone.deadZone * 32767.0f;
    zone.lastX = x;
    zone.lastY = y;

    // Outside the zone, each axis runs from its edge to the stick's end.
    const auto axis = [&](float value, float centre) {
        const float lowEdge = centre + low;
        const float highEdge = high + centre;
        if (!(value >= lowEdge))
            return Math_Remap(value, -32768.0f, lowEdge, -1.0f, 0.0f);
        if (value > highEdge)
            return Math_Remap(value, highEdge, 32767.0f, 0.0f, 1.0f);
        return 0.0f;
    };
    float outX = axis(x, zone.centreX);
    float outY = axis(y, zone.centreY);

    const float length = std::sqrt(outY * outY + outX * outX);
    if (length != 0.0f)
    {
        const float above = length - -1.0f >= 0.0f ? length : -1.0f;
        const float clamped = above - 1.0f >= 0.0f ? 1.0f : above;
        const float angle = outX == 0.0f && outY == 0.0f ? 0.0f : Math_Atan2(outY, outX);
        const Vec4 direction = Vector3_MoveAlongYaw(Vec4{}, angle, clamped);
        outX = direction.z;
        outY = direction.x;
    }

    float* out = stick ? &sample->rightX : &sample->leftX;
    out[0] = outX;
    out[1] = outY;
}

// 0x8236CB80. Turns an XInput state into a sample: button edges, sticks, and triggers as 0..1.
bool Pad_ProcessState(ControllerPad* pad, const platform::PadInput* input)
{
    PadSample sample = {};
    const uint32_t previous = pad->padState.samples[pad->padState.latestIndex].buttons;
    uint32_t buttons = input->buttons;
    if (static_cast<float>(input->leftTrigger) > 32.0f)
        buttons |= 0x10000;
    if (static_cast<float>(input->rightTrigger) > 32.0f)
        buttons |= 0x20000;
    sample.pressed = buttons & ~previous;
    sample.released = previous & ~buttons;
    sample.held = buttons & previous;
    sample.buttons = buttons;

    Pad_UpdateStick(pad, &sample, static_cast<float>(input->thumbLX), static_cast<float>(input->thumbLY), 0);
    Pad_UpdateStick(pad, &sample, static_cast<float>(input->thumbRX), static_cast<float>(input->thumbRY), 1);

    constexpr float kTriggerScale = 0x1.010102p-8f; // flt_82109874, 1/255
    sample.leftTrigger = static_cast<float>(input->leftTrigger) * kTriggerScale;
    sample.rightTrigger = static_cast<float>(input->rightTrigger) * kTriggerScale;
    return PadState_Push(&pad->padState, &sample);
}

namespace
{
// The Xbox's two fsel: NaN gives -1, and the value is held to -1..1.
float ClampUnit(float x)
{
    const float low = x - -1.0f >= 0.0f ? x : -1.0f;
    return low - 1.0f >= 0.0f ? 1.0f : low;
}

const PadSample& Latest(const PadState& state)
{
    return state.samples[state.latestIndex];
}

// 0x826B9BC8, 0x826B9BD0 and 0x824E3AD0 as the pads use them.
Profile* NoUser(WorldPad*) // 0x826B9BC8
{
    return nullptr;
}
Profile* NoUserForButtons(WorldPad*, uint32_t) // 0x826B9BC8
{
    return nullptr;
}
uint32_t AlwaysConnected(WorldPad*) // 0x826B9BD0
{
    return 1;
}
void IgnoreUser(WorldPad*, Profile*) // 0x824E3AD0
{
}
void IgnoreMask(WorldPad*, uint32_t) // 0x824E3AD0
{
}

// What every maker does first: a zeroed pad of the kind, alone in its chain, with fresh samples.
WorldPad* NewPad(int32_t kind, bool flagged)
{
    auto* const pad = static_cast<WorldPad*>(Mem_Alloc(sizeof(WorldPad))); // 412 bytes on the Xbox
    std::memset(pad, 0, sizeof(WorldPad));
    pad->flags = flagged ? 1 : 0;
    pad->kind = kind;
    pad->profile = nullptr;
    pad->previous = 0;
    pad->next = nullptr;
    PadState_Reset(&pad->state);
    pad->destroy = Pad_Destroy;
    pad->reset = Pad_Reset;
    return pad;
}

Profile* UserWithButtons(uint32_t buttons, bool released)
{
    for (int32_t i = 0; i < kPadCount; ++i)
    {
        const PadSample& latest = Latest(g_controllerPads[i]->padState);
        if ((released ? latest.released : latest.pressed) & buttons)
            return Profile_FindLocal(i); // the Xbox gives dword_82E1B280[0] for an index of 255
    }
    return nullptr;
}
} // namespace

// 0x8226BC18. Resets each pad of the chain, or only the first.
void WorldPad_ResetChain(WorldPad* pad, int32_t onlyFirst)
{
    for (; pad; pad = pad->next)
    {
        pad->reset(pad);
        if (onlyFirst)
            break;
    }
}

// 0x8236D018. Pushes one sample summing every connected pad: buttons or'd, sticks and triggers added and held to
// -1..1. The Xbox skips every pad while mask is set.
bool PadState_PushMerged(PadState* state, uint32_t mask)
{
    PadSample sample = {};
    float sticks[4] = {};
    float triggers[2] = {};
    const uint32_t previous = Latest(*state).buttons;
    uint32_t buttons = 0;
    uint32_t bit = 1;
    for (int32_t i = 0; i < kPadCount; ++i, bit <<= 1)
    {
        if (!(kConnectedPadBits[i] & g_connectedPads) || (mask && bit))
            continue;
        const PadSample& latest = Latest(g_controllerPads[i]->padState);
        buttons |= latest.buttons;
        sticks[0] += latest.leftX;
        sticks[1] += latest.leftY;
        sticks[2] += latest.rightX;
        sticks[3] += latest.rightY;
        triggers[0] += latest.leftTrigger;
        triggers[1] += latest.rightTrigger;
    }
    sample.buttons = buttons;
    sample.pressed = buttons & ~previous;
    sample.released = previous & ~buttons;
    sample.held = buttons & previous;
    sample.leftTrigger = ClampUnit(triggers[0]);
    sample.rightTrigger = ClampUnit(triggers[1]);
    sample.leftX = ClampUnit(sticks[0]);
    sample.leftY = ClampUnit(sticks[1]);
    sample.rightX = ClampUnit(sticks[2]);
    sample.rightY = ClampUnit(sticks[3]);
    return PadState_Push(state, &sample);
}

// 0x8236D220. The d-pad of the latest sample as x (left -1, right 1) and y (up 1, down -1).
void PadState_GetDpadAxes(const WorldPad* pad, float* axes)
{
    const uint32_t buttons = Latest(pad->state).buttons;
    float x = 0.0f;
    float y = 0.0f;
    if (buttons & 4)
        x = -1.0f;
    else if (buttons & 8)
        x = 1.0f;
    if (buttons & 1)
        y = 1.0f;
    else if (buttons & 2)
        y = -1.0f;
    axes[0] = x;
    axes[1] = y;
}

// 0x8236D298. Adds buttons to the latest sample and redoes its edges against the one before.
void PadState_OrButtons(WorldPad* pad, uint32_t buttons)
{
    PadState& state = pad->state;
    const int32_t before = ((state.latestIndex - 1) % 2 + 2) % 2;
    PadSample& latest = state.samples[state.latestIndex];
    const uint32_t now = latest.buttons | buttons;
    const uint32_t previous = state.samples[before].buttons;
    latest.buttons = now;
    latest.pressed = now & ~previous;
    latest.released = previous & ~now;
    latest.held = now;
}

// 0x8236D330. A pad that never has input.
void WorldPad_CreateScene(WorldPad** out)
{
    WorldPad* const pad = NewPad(1, false);
    *out = pad;
    pad->sample = WorldPad_UpdateEmpty;
    pad->getProfile = NoUser;
    pad->bindProfile = IgnoreUser;
    pad->setMask = IgnoreMask;
    pad->isConnected = AlwaysConnected;
    pad->releasedBy = NoUserForButtons;
    pad->pressedBy = NoUserForButtons;
    WorldPad_ResetChain(pad, 0);
}

// 0x8236D438. A pad an actor drives: each sample keeps the sticks and triggers set on the latest.
void WorldPad_CreateForActor(WorldPad** out)
{
    WorldPad* const pad = NewPad(2, false);
    *out = pad;
    pad->sample = WorldPad_UpdateActor;
    pad->getProfile = NoUser;
    pad->bindProfile = IgnoreUser;
    pad->setMask = IgnoreMask;
    pad->isConnected = AlwaysConnected;
    pad->releasedBy = NoUserForButtons;
    pad->pressedBy = NoUserForButtons;
    WorldPad_ResetChain(pad, 0);
}

// 0x8236D540. Pushes a sample with no buttons and the latest sample's sticks and triggers.
bool WorldPad_UpdateActor(WorldPad* pad)
{
    PadState& state = pad->state;
    const PadSample& latest = Latest(state);
    PadSample sample = {};
    sample.leftX = latest.leftX;
    sample.leftY = latest.leftY;
    sample.rightX = latest.rightX;
    sample.rightY = latest.rightY;
    sample.leftTrigger = latest.leftTrigger;
    sample.rightTrigger = latest.rightTrigger;
    return PadState_Push(&state, &sample);
}

// 0x8236D618. A pad following the controller of the user bound to it.
void WorldPad_CreateForUser(WorldPad** out)
{
    WorldPad* const pad = NewPad(3, true);
    *out = pad;
    pad->sample = PadState_Push_g_connectedPads;
    pad->getProfile = WorldPad_GetProfile;
    pad->bindProfile = WorldPad_BindProfile;
    pad->setMask = IgnoreMask;
    pad->isConnected = WorldPad_IsUserConnected;
    pad->releasedBy = Pad_BoundUserReleasing;
    pad->pressedBy = Pad_BoundUserPressing;
    WorldPad_ResetChain(pad, 0);
}

// 0x8236D728
Profile* WorldPad_GetProfile(WorldPad* pad)
{
    return pad->profile;
}

// 0x8236D730
void WorldPad_BindProfile(WorldPad* pad, Profile* user)
{
    pad->profile = user;
}

// 0x8236D738. The bound user when the latest sample released any of the buttons.
Profile* Pad_BoundUserReleasing(WorldPad* pad, uint32_t buttons)
{
    return Latest(pad->state).released & buttons ? pad->profile : nullptr;
}

// 0x8236D768. The bound user when the latest sample pressed any of the buttons.
Profile* Pad_BoundUserPressing(WorldPad* pad, uint32_t buttons)
{
    return Latest(pad->state).pressed & buttons ? pad->profile : nullptr;
}

// 0x8236D798. A pad merging every connected controller.
void WorldPad_CreateMerged(WorldPad** out)
{
    WorldPad* const pad = NewPad(4, true);
    *out = pad;
    pad->sample = WorldPad_UpdateMerged;
    pad->getProfile = NoUser;
    pad->bindProfile = IgnoreUser;
    pad->setMask = Pad_SetController;
    pad->isConnected = Pad_Connected;
    pad->releasedBy = WorldPad_UserReleasing;
    pad->pressedBy = WorldPad_UserPressing;
    WorldPad_ResetChain(pad, 0);
}

// 0x8236D8A8
void Pad_Destroy(WorldPad* pad)
{
    pad->flags &= ~1u;
    Mem_Free(pad);
}

// 0x8236D8B8. PadState_Reset's tail on the Xbox: the samples and hold times, keeping the index and flags.
void Pad_Reset(WorldPad* pad)
{
    PadState& state = pad->state;
    for (PadSample& sample : state.samples)
        sample = {};
    for (int32_t i = 0; i < 32; ++i)
    {
        state.heldTimes[i] = 0.0f;
        state.previousHeldTimes[i] = 0.0f;
    }
}

// 0x8236D8C0
bool WorldPad_UpdateMerged(WorldPad* pad)
{
    return PadState_PushMerged(&pad->state, pad->mask);
}

// 0x8236D8D0
void Pad_SetController(WorldPad* pad, uint32_t mask)
{
    pad->mask = mask;
}

// 0x8236D8D8
uint32_t Pad_Connected(WorldPad*)
{
    return g_connectedPads;
}

// 0x8236D8E8. The first local user whose controller released any of the buttons.
Profile* WorldPad_UserReleasing(WorldPad*, uint32_t buttons)
{
    return UserWithButtons(buttons, true);
}

// 0x8236D950. The first local user whose controller pressed any of the buttons.
Profile* WorldPad_UserPressing(WorldPad*, uint32_t buttons)
{
    return UserWithButtons(buttons, false);
}

// 0x82205A10. Pushes an empty sample.
bool WorldPad_UpdateEmpty(WorldPad* pad)
{
    const PadSample sample = {};
    return PadState_Push(&pad->state, &sample);
}

// 0x82272550. Pushes the bound user's controller's latest sample.
bool PadState_Push_g_connectedPads(WorldPad* pad)
{
    return PadState_Push(&pad->state, &Latest(g_controllerPads[pad->profile->padIndex]->padState));
}

// 0x821B5018. Whether the bound user's controller is connected.
uint32_t WorldPad_IsUserConnected(WorldPad* pad)
{
    return kConnectedPadBits[pad->profile->padIndex] & g_connectedPads;
}
