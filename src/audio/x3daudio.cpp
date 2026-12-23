#include "game/r1_audio.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

// X3DAudio, as linked into the game. Angles are in radians, and a matrix is indexed [destination][source].
namespace
{
constexpr float kPi = 3.14159274f;
constexpr float kTwoPi = 6.28318548f; // the azimuth that marks a channel as the LFE
constexpr float kHalfPi = 1.57079637f;
constexpr float kEpsilon = 1.1920929e-07f;
constexpr uint32_t kNoLfe = 0xFFFFFFFF;

// X3DAudioCalculate's flags.
constexpr uint32_t kMatrix = 1;
constexpr uint32_t kDelay = 2;
constexpr uint32_t kLpfDirect = 4;
constexpr uint32_t kLpfReverb = 8;
constexpr uint32_t kReverb = 0x10;
constexpr uint32_t kDoppler = 0x20;
constexpr uint32_t kEmitterAngle = 0x40;
constexpr uint32_t kZeroCentre = 0x10000;
constexpr uint32_t kRedirectToLfe = 0x20000;

struct X3DAudioInstance
{
    uint32_t speakerMask;
    uint32_t speakerCount;
    uint32_t lfeIndex;
    float speedOfSound;
    float speedLimit; // the float just below it
};
static_assert(sizeof(X3DAudioInstance) == 0x14);

struct Vector
{
    float x, y, z;
};

Vector Load(const float* v)
{
    return Vector{v[0], v[1], v[2]};
}

Vector Subtract(const Vector& a, const Vector& b)
{
    return Vector{a.x - b.x, a.y - b.y, a.z - b.z};
}

float Dot(const Vector& a, const Vector& b)
{
    return a.x * b.x + (a.z * b.z + a.y * b.y);
}

Vector Cross(const Vector& a, const Vector& b)
{
    return Vector{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

// 0x821EC1D0
float X3DAudio_EvaluateCurve(const X3DAudioDistanceCurvePoint* points, uint32_t count, float distance)
{
    uint32_t i = 1;
    while (i < count && points[i].distance <= distance)
        ++i;
    if (i >= count)
        return points[count - 1].dspSetting;
    const X3DAudioDistanceCurvePoint& from = points[i - 1];
    const X3DAudioDistanceCurvePoint& to = points[i];
    return (to.dspSetting - from.dspSetting) / (to.distance - from.distance) * (distance - from.distance)
           + from.dspSetting;
}

float EvaluateOr(const X3DAudioDistanceCurve* curve, float distance, float defaultNear, float defaultFar)
{
    if (curve)
        return X3DAudio_EvaluateCurve(curve->points, curve->pointCount, distance);
    const X3DAudioDistanceCurvePoint points[2] = {{0.0f, defaultNear}, {1.0f, defaultFar}};
    return X3DAudio_EvaluateCurve(points, 2, distance);
}

// Without a curve the level falls with the distance past 1.
float EvaluateLevel(const X3DAudioDistanceCurve* curve, float distance)
{
    if (curve)
        return X3DAudio_EvaluateCurve(curve->points, curve->pointCount, distance);
    return distance > 1.0f ? 1.0f / distance : 1.0f;
}

bool IsLfeChannel(const X3DAudioEmitter& emitter, uint32_t channel)
{
    return emitter.channelCount > 1 && emitter.channelAzimuths[channel] == kTwoPi;
}

// 0x821EC330
void X3DAudio_CalculateCurves(const X3DAudioInstance& instance, const X3DAudioEmitter& emitter, uint32_t flags,
                              X3DAudioDspSettings* settings)
{
    const float distance = settings->emitterToListenerDistance / emitter.curveDistanceScaler;
    if (flags & kLpfDirect)
        settings->lpfDirectCoefficient = EvaluateOr(emitter.lpfDirectCurve, distance, 1.0f, 0.75f);
    if (flags & kLpfReverb)
        settings->lpfReverbCoefficient = EvaluateOr(emitter.lpfReverbCurve, distance, 0.75f, 0.75f);
    if (flags & kReverb)
        settings->reverbLevel = EvaluateOr(emitter.reverbCurve, distance, 1.0f, 0.0f);
    if (!(flags & kMatrix))
        return;

    // Levels go to the first row for now, which the panning spreads, and to the LFE's.
    float* const matrix = settings->matrixCoefficients;
    const uint32_t sources = settings->srcChannelCount;
    const float level = EvaluateLevel(emitter.volumeCurve, distance);
    if (emitter.channelCount == 1)
    {
        matrix[0] = level;
        for (uint32_t i = 1; i < settings->dstChannelCount; ++i)
            matrix[sources * i] = 0.0f;
        if (flags & kRedirectToLfe)
            matrix[instance.lfeIndex] = EvaluateLevel(emitter.lfeCurve, distance);
        return;
    }

    bool hasLfe = false;
    for (uint32_t channel = 0; channel < emitter.channelCount; ++channel)
    {
        for (uint32_t i = 0; i < settings->dstChannelCount; ++i)
            matrix[sources * i + channel] = 0.0f;
        if (!IsLfeChannel(emitter, channel))
            matrix[channel] = level;
        else if (instance.lfeIndex != kNoLfe)
        {
            matrix[sources * instance.lfeIndex + channel] = EvaluateLevel(emitter.lfeCurve, distance);
            hasLfe = true;
        }
    }
    if (!hasLfe && (flags & kRedirectToLfe))
    {
        const float lfeLevel = EvaluateLevel(emitter.lfeCurve, distance) / static_cast<float>(sources);
        for (uint32_t i = 0; i < sources; ++i)
            matrix[sources * instance.lfeIndex + i] = lfeLevel;
    }
}

struct ConeLevels
{
    float volume;
    float lpf;
    float reverb;
};

// The levels in the direction whose dot product with the cone's axis, times the distance, is along.
ConeLevels EvaluateCone(const X3DAudioCone& cone, float along, float distance)
{
    const ConeLevels inner = {cone.innerVolume, cone.innerLpf, cone.innerReverb};
    const ConeLevels outer = {cone.outerVolume, cone.outerLpf, cone.outerReverb};
    if (cone.outerAngle == 0.0f)
        return outer;
    if (cone.innerAngle == kTwoPi || distance <= kEpsilon)
        return inner;
    const float cosine = along / distance;
    const float innerCosine = std::cos(cone.innerAngle * 0.5f);
    if (cosine >= innerCosine)
        return inner;
    const float outerCosine = std::cos(cone.outerAngle * 0.5f);
    if (cosine <= outerCosine)
        return outer;
    const float t = (cosine - innerCosine) / (outerCosine - innerCosine);
    return ConeLevels{(outer.volume - inner.volume) * t + inner.volume, (outer.lpf - inner.lpf) * t + inner.lpf,
                      (outer.reverb - inner.reverb) * t + inner.reverb};
}

// 0x82237970. For emitters of one channel.
void X3DAudio_ApplyEmitterCone(const X3DAudioInstance& instance, const X3DAudioListener& listener,
                               const X3DAudioEmitter& emitter, uint32_t flags, X3DAudioDspSettings* settings)
{
    const Vector toListener = Subtract(Load(listener.position), Load(emitter.position));
    const ConeLevels levels =
        EvaluateCone(*emitter.cone, Dot(Load(emitter.orientFront), toListener), settings->emitterToListenerDistance);
    if (flags & kMatrix)
    {
        settings->matrixCoefficients[0] *= levels.volume;
        if (instance.lfeIndex != kNoLfe)
            settings->matrixCoefficients[instance.lfeIndex] *= levels.volume;
    }
    if (flags & kLpfDirect)
        settings->lpfDirectCoefficient *= levels.lpf;
    if (flags & kLpfReverb)
        settings->lpfReverbCoefficient *= levels.lpf;
    if (flags & kReverb)
        settings->reverbLevel *= levels.reverb;
}

// 0x822373E0. The low-pass coefficients are lowered by the cone's rather than scaled.
void X3DAudio_ApplyListenerCone(const X3DAudioInstance& instance, const X3DAudioListener& listener,
                                const X3DAudioEmitter& emitter, uint32_t flags, X3DAudioDspSettings* settings)
{
    const Vector toEmitter = Subtract(Load(emitter.position), Load(listener.position));
    const ConeLevels levels =
        EvaluateCone(*listener.cone, Dot(Load(listener.orientFront), toEmitter), settings->emitterToListenerDistance);
    if (flags & kMatrix)
    {
        float* const matrix = settings->matrixCoefficients;
        for (uint32_t channel = 0; channel < emitter.channelCount; ++channel)
            matrix[channel] *= levels.volume;
        if (instance.lfeIndex != kNoLfe)
        {
            for (uint32_t channel = 0; channel < emitter.channelCount; ++channel)
                if (emitter.channelCount == 1 || IsLfeChannel(emitter, channel))
                    matrix[settings->srcChannelCount * instance.lfeIndex + channel] *= levels.volume;
        }
    }
    if (flags & kLpfDirect)
        settings->lpfDirectCoefficient = std::max(settings->lpfDirectCoefficient - levels.lpf, 0.0f);
    if (flags & kLpfReverb)
        settings->lpfReverbCoefficient = std::max(settings->lpfReverbCoefficient - levels.lpf, 0.0f);
    if (flags & kReverb)
        settings->reverbLevel *= levels.reverb;
}

// The speakers' azimuths, clockwise from the front, in channel order without the LFE.
struct SpeakerLayout
{
    uint32_t mask;
    int32_t count;
    float azimuths[7];
    int32_t countNoCentre;
    float azimuthsNoCentre[6];
};
constexpr float kFront = 0.785398185f;
constexpr float kBack = 2.3561945f;
constexpr float kFrontOfCentre = 0.392699093f;
constexpr SpeakerLayout kSpeakerLayouts[] = {
    {0x3, 2, {-kHalfPi, kHalfPi}, 2, {-kHalfPi, kHalfPi}},
    {0xB, 2, {-kHalfPi, kHalfPi}, 2, {-kHalfPi, kHalfPi}},
    {0x33, 4, {-kFront, kFront, -kBack, kBack}, 4, {-kFront, kFront, -kBack, kBack}},
    {0x3B, 4, {-kFront, kFront, -kBack, kBack}, 4, {-kFront, kFront, -kBack, kBack}},
    {0x3F, 5, {-kFront, kFront, 0.0f, -kBack, kBack}, 4, {-kFront, kFront, -kBack, kBack}},
    {0xFF, 7, {-kFront, kFront, 0.0f, -kBack, kBack, -kFrontOfCentre, kFrontOfCentre}, 6,
     {-kFront, kFront, -kBack, kBack, -kFrontOfCentre, kFrontOfCentre}},
    {0x107, 4, {-kFront, kFront, 0.0f, kPi}, 3, {-kFront, kFront, kPi}},
    {0x60F, 5, {-kFront, kFront, 0.0f, -kHalfPi, kHalfPi}, 4, {-kFront, kFront, -kHalfPi, kHalfPi}},
    {0x63F, 7, {-kFront, kFront, 0.0f, -kBack, kBack, -kHalfPi, kHalfPi}, 6,
     {-kFront, kFront, -kBack, kBack, -kHalfPi, kHalfPi}},
};
constexpr uint32_t kSpeakerCentre = 4;

// 0x821EAF70. Shares the volume between the two speakers on either side of the azimuth.
void Common_util_helper_821EAF70(const X3DAudioInstance& instance, float volume, float azimuth, uint32_t flags,
                                 X3DAudioDspSettings* settings, uint32_t channel)
{
    float* const matrix = settings->matrixCoefficients;
    if (instance.speakerMask == kSpeakerCentre)
    {
        matrix[channel] += volume;
        return;
    }
    const bool zeroCentre = (flags & kZeroCentre) != 0;
    const float* azimuths = nullptr;
    int32_t count = 0;
    for (const SpeakerLayout& layout : kSpeakerLayouts)
    {
        if (layout.mask == instance.speakerMask)
        {
            azimuths = zeroCentre ? layout.azimuthsNoCentre : layout.azimuths;
            count = zeroCentre ? layout.countNoCentre : layout.count;
        }
    }

    int32_t after = -1;
    int32_t before = -1;
    float afterAngle = -4.0f;
    float beforeAngle = 4.0f;
    for (int32_t i = 0; i < count; ++i)
    {
        float angle = azimuth - azimuths[i];
        if (angle > kPi)
            angle -= kTwoPi;
        else if (angle < -kPi)
            angle += kTwoPi;
        if (angle <= 0.0f && angle > afterAngle)
        {
            after = i;
            afterAngle = angle;
        }
        else if (angle >= 0.0f && angle < beforeAngle)
        {
            before = i;
            beforeAngle = angle;
        }
    }
    afterAngle = std::fabs(afterAngle);
    beforeAngle = std::fabs(beforeAngle);
    if (after == -1 || before == -1)
    {
        after = 0;
        before = 0;
    }

    // From places in the table to channels: the centre and the LFE aren't in it.
    const auto toChannel = [&](int32_t speaker)
    {
        if (zeroCentre && speaker > 1)
            ++speaker;
        if (instance.lfeIndex != kNoLfe && speaker > ((instance.speakerMask & kSpeakerCentre) ? 2 : 1))
            ++speaker;
        return static_cast<uint32_t>(speaker) * settings->srcChannelCount + channel;
    };
    if (afterAngle < kEpsilon)
        matrix[toChannel(after)] += volume;
    else if (beforeAngle < kEpsilon)
        matrix[toChannel(before)] += volume;
    else
    {
        const float ratio = std::tan(afterAngle * kHalfPi / (beforeAngle + afterAngle));
        const float share = volume / (ratio + 1.0f);
        matrix[toChannel(after)] += share;
        matrix[toChannel(before)] += ratio * share;
    }
}

// 0x821EB8D8. Pans each channel of the emitter that isn't the LFE.
void Common_util_helper_821EB8D8(const X3DAudioInstance& instance, const X3DAudioListener& listener,
                                 const X3DAudioEmitter& emitter, uint32_t flags, X3DAudioDspSettings* settings)
{
    float* const matrix = settings->matrixCoefficients;
    const uint32_t sources = settings->srcChannelCount;
    const Vector front = Load(listener.orientFront);
    const Vector right = Cross(Load(listener.orientTop), front);
    const Vector up = Cross(front, right);

    // The rows a sound that comes from nowhere in particular is spread over.
    const auto isSpread = [&](uint32_t row)
    { return row != instance.lfeIndex && (row != 2 || !(flags & kZeroCentre)); };
    uint32_t spreadCount = settings->dstChannelCount;
    if (instance.lfeIndex != kNoLfe)
        --spreadCount;
    if (flags & kZeroCentre)
        --spreadCount;

    for (uint32_t channel = 0; channel < emitter.channelCount; ++channel)
    {
        if (IsLfeChannel(emitter, channel))
            continue;
        Vector position = Load(emitter.position);
        if (emitter.channelCount > 1)
        {
            // The front, turned about the top by the channel's azimuth.
            const Vector top = Load(emitter.orientTop);
            const Vector arm = {emitter.orientFront[0] * emitter.channelRadius,
                                emitter.orientFront[1] * emitter.channelRadius,
                                emitter.orientFront[2] * emitter.channelRadius};
            const float cosine = std::cos(emitter.channelAzimuths[channel]);
            const float sine = std::sin(emitter.channelAzimuths[channel]);
            const float rest = 1.0f - cosine;
            position.x += (top.x * top.x * rest + cosine) * arm.x + (top.x * top.y * rest - top.z * sine) * arm.y
                          + (top.x * top.z * rest + top.y * sine) * arm.z;
            position.y += (top.x * top.y * rest + top.z * sine) * arm.x + (top.y * top.y * rest + cosine) * arm.y
                          + (top.y * top.z * rest - top.x * sine) * arm.z;
            position.z += (top.x * top.z * rest - top.y * sine) * arm.x
                          + (top.y * top.z * rest + top.x * sine) * arm.y + (top.z * top.z * rest + cosine) * arm.z;
        }

        const Vector offset = Subtract(position, Load(listener.position));
        const float volume = matrix[channel];
        matrix[channel] = 0.0f;
        const float toRight = Dot(right, offset);
        const float toFront = Dot(front, offset);
        const float toUp = Dot(up, offset);
        const float distance = std::sqrt(toFront * toFront + toRight * toRight);
        if (distance <= kEpsilon)
        {
            for (uint32_t row = 0; row < settings->dstChannelCount; ++row)
                if (isSpread(row))
                    matrix[sources * row + channel] = volume / static_cast<float>(spreadCount);
            continue;
        }

        const float azimuth = std::atan2(toRight, toFront);
        const float radius = std::sin(emitter.innerRadiusAngle) * toUp + emitter.innerRadius;
        if (distance < radius)
        {
            // Inside the inner radius the opposite side gets some of it too.
            const float ratio = std::tan((radius - distance) * kHalfPi / (radius * 2.0f));
            const float share = volume / (ratio + 1.0f);
            Common_util_helper_821EAF70(instance, share, azimuth, flags, settings, channel);
            Common_util_helper_821EAF70(instance, share * ratio, azimuth + kPi, flags, settings, channel);
        }
        else
            Common_util_helper_821EAF70(instance, volume, azimuth, flags, settings, channel);

        const float centre = std::max(emitter.innerRadius * 0.5f, 3.57627869e-07f);
        if (distance > centre)
            continue;
        const float panned = (distance - kEpsilon) / centre;
        for (uint32_t row = 0; row < settings->dstChannelCount; ++row)
        {
            float& level = matrix[sources * row + channel];
            if (isSpread(row))
                level = level * panned + (1.0f - panned) * (volume / static_cast<float>(spreadCount));
        }
    }
}

// 0x826D90A0. The far ear's delay, as the sine of the emitter's azimuth.
void Common_util_helper_826D90A0(const X3DAudioListener& listener, const X3DAudioEmitter& emitter,
                                 X3DAudioDspSettings* settings)
{
    const Vector front = Load(listener.orientFront);
    const Vector right = Cross(Load(listener.orientTop), front);
    const Vector offset = Subtract(Load(emitter.position), Load(listener.position));
    const float toRight = Dot(right, offset);
    const float toFront = Dot(front, offset);
    settings->delayTimes[0] = 0.0f;
    settings->delayTimes[1] = 0.0f;
    if (std::fabs(toRight) <= kEpsilon && std::fabs(toFront) <= kEpsilon)
        return;
    const float azimuth = std::atan2(toRight, toFront);
    if (toRight > 0.0f)
        settings->delayTimes[0] = std::sin(azimuth);
    else
        settings->delayTimes[1] = std::sin(-azimuth);
}

// 0x821ED730
void X3DAudio_CalculateDoppler(const X3DAudioInstance& instance, const X3DAudioListener& listener,
                               const X3DAudioEmitter& emitter, X3DAudioDspSettings* settings)
{
    float factor = 1.0f;
    float listenerSpeed = 0.0f;
    float emitterSpeed = 0.0f;
    if (settings->emitterToListenerDistance > kEpsilon)
    {
        const Vector toListener = Subtract(Load(listener.position), Load(emitter.position));
        const float inverse = 1.0f / settings->emitterToListenerDistance;
        listenerSpeed = Dot(Load(listener.velocity), toListener) * inverse;
        emitterSpeed = Dot(Load(emitter.velocity), toListener) * inverse;
        const float limit = instance.speedLimit;
        const float listenerScaled = std::clamp(emitter.dopplerScaler * listenerSpeed, -limit, limit);
        const float emitterScaled = std::clamp(emitter.dopplerScaler * emitterSpeed, -limit, limit);
        factor = (instance.speedOfSound - listenerScaled) / (instance.speedOfSound - emitterScaled);
    }
    settings->dopplerFactor = factor;
    settings->listenerVelocityComponent = listenerSpeed;
    settings->emitterVelocityComponent = emitterSpeed;
}
} // namespace

// 0x826D9028
int32_t X3DAudio_Initialize(uint32_t speakerMask, float speedOfSound, void* instance)
{
    X3DAudioInstance out;
    out.speakerMask = speakerMask;
    out.speakerCount = static_cast<uint32_t>(std::popcount(speakerMask));
    out.lfeIndex = kNoLfe;
    if (speakerMask & 8)
        out.lfeIndex = ((speakerMask >> 2) & 1) + ((speakerMask >> 1) & 1) + (speakerMask & 1);
    out.speedOfSound = speedOfSound;
    out.speedLimit = std::bit_cast<float>(std::bit_cast<uint32_t>(speedOfSound) - 1);
    std::memcpy(instance, &out, sizeof(out));
    return 0;
}

// 0x82203550
void X3DAudio_Calculate(const void* instance, const X3DAudioListener* listener, const X3DAudioEmitter* emitter,
                        uint32_t flags, X3DAudioDspSettings* settings)
{
    X3DAudioInstance setup;
    std::memcpy(&setup, instance, sizeof(setup));
    const Vector toListener = Subtract(Load(listener->position), Load(emitter->position));
    const float distance = std::sqrt(Dot(toListener, toListener));
    settings->emitterToListenerDistance = distance;
    if (flags & kEmitterAngle)
    {
        float cosine = 0.0f;
        if (distance > kEpsilon)
            cosine = Dot(Load(emitter->orientFront), toListener) / distance;
        settings->emitterToListenerAngle = std::acos(cosine);
    }
    if (flags & (kMatrix | kLpfDirect | kLpfReverb | kReverb))
    {
        X3DAudio_CalculateCurves(setup, *emitter, flags, settings);
        if (emitter->channelCount == 1 && emitter->cone)
            X3DAudio_ApplyEmitterCone(setup, *listener, *emitter, flags, settings);
        if (listener->cone)
            X3DAudio_ApplyListenerCone(setup, *listener, *emitter, flags, settings);
        if (flags & kMatrix)
            Common_util_helper_821EB8D8(setup, *listener, *emitter, flags, settings);
    }
    if (flags & kDelay)
        Common_util_helper_826D90A0(*listener, *emitter, settings);
    if (flags & kDoppler)
        X3DAudio_CalculateDoppler(setup, *listener, *emitter, settings);
}
