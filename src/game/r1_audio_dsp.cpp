#include "game/r1_audio.h"

#include <algorithm>
#include <bit>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include "core/memory.h"
#include "libraries/xaudio.h"

namespace
{
// flt_82D85D28 and flt_82D85D40: the variable filter's settings and the cutoffs they map to.
constexpr float kFilterSettings[6] = {0.01f, 0.08f, 0.17f, 0.28f, 0.5f, 1.0f};
constexpr float kFilterCutoffs[6] = {5000.0f, 4000.0f, 3000.0f, 2000.0f, 1000.0f, 200.0f};

constexpr int32_t kEffectParamFail = static_cast<int32_t>(0x80004005);

// 0.000065449851 is pi / 48000.
float FilterCoefficient(float cutoff)
{
    return std::sin(cutoff * 0.000065449851f) * 2.0f;
}

XAudioEffectInit s_reverbEffectInit = {3, nullptr};              // 0x820B5818
XAudioEffectInit* s_reverbEffectInits[] = {&s_reverbEffectInit}; // 0x82D85C60
}                                                                // namespace

const XAudioVoiceEffectChain kReverbVoiceEffectChain = {1, s_reverbEffectInits};
const uint8_t kReverbEffectIndex = 0;

// 0x820B5060: 2 defaults, the 29 I3DL2 presets, then the defaults again.
const AudioReverbSettings kReverbPresets[kReverbPresetCount] = {
    {-10000, 0, 0.0f, 1.0f, 0.5f, -10000, 0.02f, -10000, 0.04f, 100.0f, 100.0f, 5000.0f},
    {-10000, 0, 0.0f, 1.0f, 0.5f, -10000, 0.02f, -10000, 0.04f, 100.0f, 100.0f, 5000.0f},
    {-1000, -100, 0.0f, 1.49f, 0.83f, -2602, 0.007f, 200, 0.011f, 100.0f, 100.0f, 5000.0f},
    {-1000, -6000, 0.0f, 0.17f, 0.1f, -1204, 0.001f, 207, 0.002f, 100.0f, 100.0f, 5000.0f},
    {-1000, -454, 0.0f, 0.4f, 0.83f, -1646, 0.002f, 53, 0.003f, 100.0f, 100.0f, 5000.0f},
    {-1000, -1200, 0.0f, 1.49f, 0.54f, -370, 0.007f, 1030, 0.011f, 100.0f, 60.0f, 5000.0f},
    {-1000, -6000, 0.0f, 0.5f, 0.1f, -1376, 0.003f, -1104, 0.004f, 100.0f, 100.0f, 5000.0f},
    {-1000, -300, 0.0f, 2.31f, 0.64f, -711, 0.012f, 83, 0.017f, 100.0f, 100.0f, 5000.0f},
    {-1000, -476, 0.0f, 4.32f, 0.59f, -789, 0.02f, -289, 0.03f, 100.0f, 100.0f, 5000.0f},
    {-1000, -500, 0.0f, 3.92f, 0.7f, -1230, 0.02f, -2, 0.029f, 100.0f, 100.0f, 5000.0f},
    {-1000, 0, 0.0f, 2.91f, 1.3f, -602, 0.015f, -302, 0.022f, 100.0f, 100.0f, 5000.0f},
    {-1000, -698, 0.0f, 7.24f, 0.33f, -1166, 0.02f, 16, 0.03f, 100.0f, 100.0f, 5000.0f},
    {-1000, -1000, 0.0f, 10.05f, 0.23f, -602, 0.02f, 198, 0.03f, 100.0f, 100.0f, 5000.0f},
    {-1000, -4000, 0.0f, 0.3f, 0.1f, -1831, 0.002f, -1630, 0.03f, 100.0f, 100.0f, 5000.0f},
    {-1000, -300, 0.0f, 1.49f, 0.59f, -1219, 0.007f, 441, 0.011f, 100.0f, 100.0f, 5000.0f},
    {-1000, -237, 0.0f, 2.7f, 0.79f, -1214, 0.013f, 395, 0.02f, 100.0f, 100.0f, 5000.0f},
    {-1000, -270, 0.0f, 1.49f, 0.86f, -1204, 0.007f, -4, 0.011f, 100.0f, 100.0f, 5000.0f},
    {-1000, -3300, 0.0f, 1.49f, 0.54f, -2560, 0.162f, -613, 0.088f, 79.0f, 100.0f, 5000.0f},
    {-1000, -800, 0.0f, 1.49f, 0.67f, -2273, 0.007f, -2217, 0.011f, 50.0f, 100.0f, 5000.0f},
    {-1000, -2500, 0.0f, 1.49f, 0.21f, -2780, 0.3f, -2014, 0.1f, 27.0f, 100.0f, 5000.0f},
    {-1000, -1000, 0.0f, 1.49f, 0.83f, -10000, 0.061f, 500, 0.025f, 100.0f, 100.0f, 5000.0f},
    {-1000, -2000, 0.0f, 1.49f, 0.5f, -2466, 0.179f, -2514, 0.1f, 21.0f, 100.0f, 5000.0f},
    {-1000, 0, 0.0f, 1.65f, 1.5f, -1363, 0.008f, -1153, 0.012f, 100.0f, 100.0f, 5000.0f},
    {-1000, -1000, 0.0f, 2.81f, 0.14f, 429, 0.014f, 648, 0.021f, 80.0f, 60.0f, 5000.0f},
    {-1000, -4000, 0.0f, 1.49f, 0.1f, -449, 0.007f, 1700, 0.011f, 100.0f, 100.0f, 5000.0f},
    {-1000, -600, 0.0f, 1.1f, 0.83f, -400, 0.005f, 500, 0.01f, 100.0f, 100.0f, 5000.0f},
    {-1000, -600, 0.0f, 1.3f, 0.83f, -1000, 0.01f, -200, 0.02f, 100.0f, 100.0f, 5000.0f},
    {-1000, -600, 0.0f, 1.5f, 0.83f, -1600, 0.02f, -1000, 0.04f, 100.0f, 100.0f, 5000.0f},
    {-1000, -600, 0.0f, 1.8f, 0.7f, -1300, 0.015f, -800, 0.03f, 100.0f, 100.0f, 5000.0f},
    {-1000, -600, 0.0f, 1.8f, 0.7f, -2000, 0.03f, -1400, 0.06f, 100.0f, 100.0f, 5000.0f},
    {-1000, -200, 0.0f, 1.3f, 0.9f, 0, 0.002f, 0, 0.01f, 100.0f, 75.0f, 5000.0f},
    {-10000, 0, 0.0f, 1.0f, 0.5f, -10000, 0.02f, -10000, 0.04f, 100.0f, 100.0f, 5000.0f},
    {-10000, 0, 0.0f, 1.0f, 0.5f, -10000, 0.02f, -10000, 0.04f, 100.0f, 100.0f, 5000.0f},
    {-10000, 0, 0.0f, 1.0f, 0.5f, -10000, 0.02f, -10000, 0.04f, 100.0f, 100.0f, 5000.0f},
    {-10000, 0, 0.0f, 1.0f, 0.5f, -10000, 0.02f, -10000, 0.04f, 100.0f, 100.0f, 5000.0f},
    {-10000, 0, 0.0f, 1.0f, 0.5f, -10000, 0.02f, -10000, 0.04f, 100.0f, 100.0f, 5000.0f},
    {-10000, 0, 0.0f, 1.0f, 0.5f, -10000, 0.02f, -10000, 0.04f, 100.0f, 100.0f, 5000.0f},
    {-10000, 0, 0.0f, 1.0f, 0.5f, -10000, 0.02f, -10000, 0.04f, 100.0f, 100.0f, 5000.0f},
    {-10000, 0, 0.0f, 1.0f, 0.5f, -10000, 0.02f, -10000, 0.04f, 100.0f, 100.0f, 5000.0f},
};

// 0x82B6CF70
void AudioDSPEffectParam_SetRange(AudioDSPEffectParam_c* param, float low, float high, float value)
{
    param->minValue = low;
    param->maxValue = high;
    param->defaultValue = value;
    param->hasRange = 1;
}

// 0x821F3BC0. Clamps the value and hands it to XAudio; the Xbox warns when the parameter isn't set up,
// the voice is null or XAudio refuses.
void R1_Audio_AudioDSPEffectParam_c_Update(AudioDSPEffectParam_c* param, IXAudioSubmixVoice* voice,
                                           uint32_t effect, uint32_t index, float value)
{
    if (!param->hasRange || !voice)
        return;
    if (value < param->minValue)
        value = param->minValue;
    else if (value > param->maxValue)
        value = param->maxValue;
    XAudioEffectParam xaudioParam;
    xaudioParam.value[0] = value;
    xaudioParam.value[1] = 0.0f;
    AudioDSP_SetEffectParam(voice, effect & 0xFF, index & 0xFF, 1, &xaudioParam);
    AudioDSP_GetEffectParam(voice, effect & 0xFF, index & 0xFF, 1, &xaudioParam);
}

// 0x82B6CFD0
void AudioDSPEffectParam_UpdateToDefault(AudioDSPEffectParam_c* param, IXAudioSubmixVoice* voice,
                                                 uint32_t effect, uint32_t index)
{
    R1_Audio_AudioDSPEffectParam_c_Update(param, voice, effect, index, param->defaultValue);
}

// 0x82B6BA38. The Xbox's vector carries the file allocator (dword_82DB7390).
AudioDSPEffect_c::AudioDSPEffect_c(uint32_t index, GetSize getSize, Create create)
    : chainIndex(index), params(nullptr), getSize(getSize), create(create)
{
    params = new (std::nothrow) std::vector<AudioDSPEffectParam_c*>();
    if (!params)
    {
        R1_Audio_OutOfMemory(AudioSystem_GetInstance(), nullptr);
        return;
    }
    params->reserve(5);
    R1_Audio_AudioDSPEffect_c_SetEffectRegistered(this, true);
}

// 0x82B6B858
AudioDSPEffect_c::~AudioDSPEffect_c()
{
    if (params)
    {
        for (AudioDSPEffectParam_c* param : *params)
            delete param;
        delete params;
        params = nullptr;
    }
    R1_Audio_AudioDSPEffect_c_SetEffectRegistered(this, false);
}

// 0x8223DB10. The Xbox warns when the index is out of range or its parameter is null.
void AudioDSPEffect_c::UpdateParam(IXAudioSubmixVoice* voice, int32_t index, float value)
{
    if (index < 0 || index >= static_cast<int32_t>(params->size()))
        return;
    if (AudioDSPEffectParam_c* param = (*params)[index])
        R1_Audio_AudioDSPEffectParam_c_Update(param, voice, chainIndex, index, value);
}

// 0x82B6B730. The Xbox warns when the index is out of range or its parameter is null.
void AudioDSPEffect_c::UpdateParamDefault(IXAudioSubmixVoice* voice, int32_t index)
{
    if (index < 0 || index >= static_cast<int32_t>(params->size()))
        return;
    if (AudioDSPEffectParam_c* param = (*params)[index])
        AudioDSPEffectParam_UpdateToDefault(param, voice, chainIndex, index);
}

// 0x82B6BB00
void R1_Audio_AudioDSPEffect_c_AddParam(AudioDSPEffect_c* effect, float low, float high, float value)
{
    void* memory = R1_Audio_Alloc(sizeof(AudioDSPEffectParam_c)); // 0x14 bytes on the Xbox
    AudioDSPEffectParam_c* param = memory ? new (memory) AudioDSPEffectParam_c() : nullptr;
    if (!param)
    {
        R1_Audio_OutOfMemory(AudioSystem_GetInstance(), nullptr);
        return;
    }
    AudioDSPEffectParam_SetRange(param, low, high, value);
    effect->params->push_back(param);
}

// 0x82B6B670. Registering hands XAudio the effect's callbacks and keeps the id it gives back.
void R1_Audio_AudioDSPEffect_c_SetEffectRegistered(AudioDSPEffect_c* effect, bool registered)
{
    if (effect->isRegistered == static_cast<uint8_t>(registered))
        return;
    XAudioEffectRegistration registration;
    if (registered)
    {
        XAudioEffectTableEntry entry = {0, effect->getSize, effect->create};
        registration.table = &entry;
        XAudioRegisterEffect(&registration);
        effect->effectId = entry.effectId;
    }
    else
    {
        uint8_t id = effect->effectId;
        registration.table = &id;
        XAudioUnregisterEffect(&registration);
    }
    effect->isRegistered = registered;
}

// 0x82B6B728
uint8_t AudioDSPEffect_GetEffectId(const AudioDSPEffect_c* effect)
{
    return effect->effectId;
}

// 0x82B6B7E0
void R1_Audio_AudioDSPEffect_c_UpdateAllParams(AudioDSPEffect_c* effect, IXAudioSubmixVoice* voice)
{
    for (int32_t i = 0; i < static_cast<int32_t>(effect->params->size()); ++i)
        effect->UpdateParamDefault(voice, i);
}

// 0x8223DC90. The Xbox warns when XAudio refuses.
bool R1_Audio_AudioDSPEffect_c_IsEnabled(const AudioDSPEffect_c* effect, IXAudioSubmixVoice* voice)
{
    uint8_t state = 0;
    if (AudioDSP_GetEffectState(voice, effect->chainIndex & 0xFF, &state) < 0)
        return false;
    return state == 1;
}

// 0x821B5AD0. The Xbox warns when XAudio refuses.
void R1_Audio_AudioDSPEffect_c_SetEnabled(const AudioDSPEffect_c* effect, IXAudioSubmixVoice* voice, bool enable)
{
    AudioDSP_SetEffectState(voice, effect->chainIndex & 0xFF, enable);
}

// 0x82B6BBA8
AudioVariableFilterEffect::AudioVariableFilterEffect(uint32_t index, GetSize getSize, Create create)
    : AudioDSPEffect_c(index, getSize, create)
{
}

// 0x8223DBC0. Parameter 0 is a 0 to 1 setting: it turns the effect on and maps to a cutoff.
void AudioVariableFilterEffect::UpdateParam(IXAudioSubmixVoice* voice, int32_t index, float value)
{
    if (index == 0)
    {
        if (value < 0.01f)
            value = 0.0f;
        else if (value > 1.0f)
            value = 1.0f;
        if (!R1_Audio_AudioDSPEffect_c_IsEnabled(this, voice))
            R1_Audio_AudioDSPEffect_c_SetEnabled(this, voice, true);
        value = AudioVariableFilterEffect_InterpolateFreqTable(value);
        if (value < 200.0f)
            value = 200.0f;
        else if (value > 5000.0f)
            value = 5000.0f;
    }
    AudioDSPEffect_c::UpdateParam(voice, index, value);
}

// 0x8223E778
float AudioVariableFilterEffect_InterpolateFreqTable(float setting)
{
    int i = 1;
    while (setting >= kFilterSettings[i])
    {
        if (++i >= 6)
            return 200.0f;
    }
    return (setting - kFilterSettings[i - 1]) / (kFilterSettings[i] - kFilterSettings[i - 1])
               * (kFilterCutoffs[i] - kFilterCutoffs[i - 1])
           + kFilterCutoffs[i - 1];
}

// 0x821BF748
AudioVariableFilter::AudioVariableFilter(void* owner) : context(owner)
{
    frequencyCoefficient = FilterCoefficient(cutoffFrequency);
}

// 0x82B6B4A8
int32_t AudioVariableFilter::AddRef()
{
    return ++refCount;
}

// 0x821BD578
int32_t AudioVariableFilter::Release()
{
    return --refCount;
}

// 0x821B4AB0
int32_t AudioVariableFilter::GetInfo(XAudioEffectInfo* info)
{
    info->flags = 1;
    info->tailFrames = 0;
    return 0;
}

// 0x821F3B18. Parameters 0, 1 and 2 are the cutoff, the resonance and the mode.
int32_t AudioVariableFilter::GetParam(uint8_t index, uint32_t, XAudioEffectParam* value)
{
    int32_t result = 0;
    float out = 0.0f;
    GlobalLock_Control(0x10001);
    if (index == 0)
        out = cutoffFrequency;
    else if (index == 1)
        out = resonance;
    else if (index == 2)
        out = static_cast<float>(filterType);
    else
        result = kEffectParamFail;
    value->value[0] = out;
    value->value[1] = 0.0f;
    GlobalLock_Control(0x10003);
    return result;
}

// 0x82234B28
int32_t AudioVariableFilter::SetFilterParameter(uint8_t index, uint32_t, const float* value)
{
    int32_t result = 0;
    GlobalLock_Control(0x10001);
    if (index == 0)
    {
        const float v = *value;
        if (v <= 16000.0f && v >= 0.0f)
        {
            cutoffFrequency = v;
            frequencyCoefficient = FilterCoefficient(v);
        }
        else
            result = kEffectParamFail;
    }
    else if (index == 1)
    {
        const float v = *value;
        if (v <= 10.0f && v >= 0.01f)
        {
            resonance = v;
            damping = 1.0f / v;
        }
        else
            result = kEffectParamFail;
    }
    else if (index < 3)
    {
        const float v = *value;
        if (v >= 0.0f)
            filterType = v <= 0.0f ? 0 : 1;
        else
            filterType = -1;
    }
    else
        result = kEffectParamFail;
    GlobalLock_Control(0x10003);
    return result;
}

// 0x82B6A658
int32_t AudioVariableFilter::GetContext(void** out)
{
    *out = context;
    return 0;
}

// 0x82B6B258
int32_t AudioVariableFilter::Process(void* context)
{
    XAudioEffectBuffer buffer;
    XAudioEffect_GetFrameBuffer(context, &buffer);
    if (resetsState)
    {
        for (int i = 0; i < 6; ++i)
        {
            lowPassState[i] = 0.0f;
            bandPassState[i] = 0.0f;
        }
    }
    for (int channel = 0; channel < buffer.channelCount; ++channel)
    {
        float* samples = buffer.samples + channel * 256;
        for (int i = 0; i < 256; ++i)
        {
            const float high = -(damping * bandPassState[channel] - (samples[i] - lowPassState[channel]));
            const float band = frequencyCoefficient * high + bandPassState[channel];
            bandPassState[channel] = band;
            const float low = frequencyCoefficient * band + lowPassState[channel];
            lowPassState[channel] = low;
            if (filterType > 0)
                samples[i] = high;
            else if (filterType == 0)
                samples[i] = band;
            else
                samples[i] = low;
        }
    }
    return 0;
}

// 0x82B6B5A0
AudioBitQuantiser::AudioBitQuantiser(void* owner) : context(owner)
{
    levelCount = Math_Exp2(32.0f);
}

// 0x82B6B4A8
int32_t AudioBitQuantiser::AddRef()
{
    return ++refCount;
}

// 0x821BD578
int32_t AudioBitQuantiser::Release()
{
    return --refCount;
}

// 0x82B6B350
int32_t AudioBitQuantiser::GetInfo(XAudioEffectInfo* info)
{
    info->flags = 1;
    info->tailFrames = 1;
    return 0;
}

// 0x82B6B368
int32_t AudioBitQuantiser::GetParam(uint8_t index, uint32_t, XAudioEffectParam* value)
{
    int32_t result = 0;
    float out = 0.0f;
    GlobalLock_Control(0x10001);
    if (index == 0)
        out = levelCount;
    else if (index == 1)
        out = holdSamples;
    else
        result = kEffectParamFail;
    value->value[0] = out;
    value->value[1] = 0.0f;
    GlobalLock_Control(0x10003);
    return result;
}

// 0x82B6B3F0. Parameter 0 is the bits, 1 to 32; parameter 1 the hold count, 0 to 256.
int32_t AudioBitQuantiser::SetParam(uint8_t index, uint32_t, const float* value)
{
    int32_t result = 0;
    GlobalLock_Control(0x10001);
    if (index == 0)
    {
        const float v = *value;
        if (v <= 32.0f && v >= 1.0f)
            levelCount = Math_Exp2(v);
        else
            result = kEffectParamFail;
    }
    else if (index == 1)
    {
        const float v = *value;
        if (v > 256.0f || v < 0.0f)
            result = kEffectParamFail;
        else
            holdSamples = v;
    }
    else
        result = kEffectParamFail;
    GlobalLock_Control(0x10003);
    return result;
}

// 0x82B6A658
int32_t AudioBitQuantiser::GetContext(void** out)
{
    *out = context;
    return 0;
}

// 0x82B6B4D0. Holds each quantised sample for holdSamples samples; the count carries over between channels.
int32_t AudioBitQuantiser::Process(void* context)
{
    XAudioEffectBuffer buffer;
    XAudioEffect_GetFrameBuffer(context, &buffer);
    float count = 0.0f;
    float held = 0.0f;
    for (int channel = 0; channel < buffer.channelCount; ++channel)
    {
        float* samples = buffer.samples + channel * 256;
        for (int i = 0; i < 256; ++i)
        {
            count += 1.0f;
            if (count >= holdSamples)
            {
                held = std::floor(samples[i] * levelCount + 0.5f) / levelCount;
                count = 0.0f;
            }
            samples[i] = held;
        }
    }
    return 0;
}

// 0x829FBBB0. 2 to the power x: a polynomial for the fraction, the integer part added to the exponent.
float Math_Exp2(float x)
{
    if (x < -127.0f)
        return 0.0f;
    if (x >= 128.0f)
        return FLT_MAX;
    int32_t whole = static_cast<int16_t>(static_cast<int32_t>(x));
    float fraction = x - static_cast<float>(whole);
    float power = 1.0f;
    if (fraction != 0.0f)
    {
        if (x < 0.0f)
        {
            --whole;
            fraction += 1.0f;
        }
        power = std::fmaf(fraction, 0.0018951073f, 0.0089462148f);
        power = std::fmaf(power, fraction, 0.055863284f);
        power = std::fmaf(power, fraction, 0.24014077f);
        power = std::fmaf(power, fraction, 0.69315463f);
        power = std::fmaf(power, fraction, 0.99999988f);
    }
    const uint32_t bits = std::bit_cast<uint32_t>(power) + (static_cast<uint32_t>(whole) << 23);
    return std::bit_cast<float>(bits);
}

// 0x821B56B8
int32_t AudioVariableFilter_GetSize(void*, uint32_t* size)
{
    *size = sizeof(AudioVariableFilter); // 84 on the Xbox
    return 0;
}

// 0x821C0FB0
int32_t AudioVariableFilter_Create(const XAudioEffectCreateInfo* info, XAudioEffectAllocator* allocator, void** effect)
{
    void* memory = allocator->Allocate(sizeof(AudioVariableFilter)); // 84 bytes on the Xbox
    *effect = memory ? new (memory) AudioVariableFilter(info->context) : nullptr;
    return 0;
}

// 0x82B6B4C0
int32_t AudioBitQuantiser_GetSize(void*, uint32_t* size)
{
    *size = sizeof(AudioBitQuantiser); // 20 on the Xbox
    return 0;
}

// 0x82B6B600
int32_t AudioBitQuantiser_Create(const XAudioEffectCreateInfo* info, XAudioEffectAllocator* allocator, void** effect)
{
    void* memory = allocator->Allocate(sizeof(AudioBitQuantiser)); // 20 bytes on the Xbox
    *effect = memory ? new (memory) AudioBitQuantiser(info->context) : nullptr;
    return 0;
}

// The compressor's limits, set by static initialisers 0x82CFE2E0 to 0x82CFE420: decibels made linear.
const float kMinLinearGain = static_cast<float>(std::pow(10.0, -96.0 * 0.05));          // 0x82DC1574
const float kMaxLinearGain = static_cast<float>(std::pow(10.0, 12.0 * 0.05));           // 0x82DC1578
const float kDefaultLinearGain = static_cast<float>(std::pow(10.0, 0.0));               // 0x82DC157C
const float kMinLinearThreshold = static_cast<float>(std::pow(10.0, -96.0 * 0.05));     // 0x82DC1580
const float kMaxLinearThreshold = static_cast<float>(std::pow(10.0, 0.0));              // 0x82DC1584
const float kDefaultLinearThreshold = static_cast<float>(std::pow(10.0, -32.0 * 0.05)); // 0x82DC1588

// 0x82B6ABC0. 0.000045833334 is 2.2 / 48000: the time constants are in seconds at 48 kHz.
AudioCompressor::AudioCompressor(void* owner) : context(owner), linearThreshold(kDefaultLinearThreshold), linearGain(kDefaultLinearGain)
{
    attackCoefficient = 1.0f - static_cast<float>(std::exp(static_cast<double>(-0.000045833334f / attack)));
    releaseCoefficient = 1.0f - static_cast<float>(std::exp(static_cast<double>(-0.000045833334f / release)));
    slope = 1.0f - 1.0f / ratio;
    windowSamples = window * 48000.0f;
    windowSamplesLessOne = window * 48000.0f - 1.0f;
}

// 0x82B6B4A8
int32_t AudioCompressor::AddRef()
{
    return ++refCount;
}

// 0x821BD578
int32_t AudioCompressor::Release()
{
    return --refCount;
}

// 0x82B6B350
int32_t AudioCompressor::GetInfo(XAudioEffectInfo* info)
{
    info->flags = 1;
    info->tailFrames = 1;
    return 0;
}

// 0x82B6A7E8. Reading parameter 0 or 1 also brings the other form of the threshold in line with it.
int32_t AudioCompressor::GetParam(uint8_t index, uint32_t, XAudioEffectParam* value)
{
    int32_t result = 0;
    float out = 0.0f;
    GlobalLock_Control(0x10001);
    switch (index)
    {
    case 0:
        out = linearThreshold;
        thresholdDecibels = static_cast<float>(std::log10(static_cast<double>(out)) * 20.0);
        break;
    case 1:
        out = thresholdDecibels;
        linearThreshold = static_cast<float>(std::pow(10.0, out * 0.05));
        break;
    case 2:
        out = ratio;
        break;
    case 3:
        out = attack;
        break;
    case 4:
        out = release;
        break;
    case 5:
        out = linearGain;
        break;
    case 6:
        out = gainDecibels;
        break;
    case 7:
        out = window;
        break;
    default:
        result = kEffectParamFail;
        break;
    }
    value->value[0] = out;
    value->value[1] = 0.0f;
    GlobalLock_Control(0x10003);
    return result;
}

// 0x82B6A900. A value outside its parameter's range fails and changes nothing.
int32_t AudioCompressor::SetParam(uint8_t index, uint32_t, const float* value)
{
    int32_t result = 0;
    GlobalLock_Control(0x10001);
    const float v = *value;
    switch (index)
    {
    case 0:
        if (v > kMaxLinearThreshold || v < kMinLinearThreshold)
            result = kEffectParamFail;
        else
        {
            linearThreshold = v;
            thresholdDecibels = static_cast<float>(std::log10(static_cast<double>(v)) * 20.0);
        }
        break;
    case 1:
        if (v <= 0.0f && v >= -96.0f)
        {
            thresholdDecibels = v;
            linearThreshold = static_cast<float>(std::pow(10.0, v * 0.05));
        }
        else
            result = kEffectParamFail;
        break;
    case 2:
        if (v <= 1000.0f && v >= 0.001f)
        {
            ratio = v;
            slope = 1.0f - 1.0f / v;
        }
        else
            result = kEffectParamFail;
        break;
    case 3:
        if (v <= 1.0f && v >= 0.001f)
        {
            attack = v;
            attackCoefficient = 1.0f - static_cast<float>(std::exp(static_cast<double>(-0.000045833334f / v)));
        }
        else
            result = kEffectParamFail;
        break;
    case 4:
        if (v <= 2.0f && v >= 0.001f)
        {
            release = v;
            releaseCoefficient = 1.0f - static_cast<float>(std::exp(static_cast<double>(-0.000045833334f / v)));
        }
        else
            result = kEffectParamFail;
        break;
    case 5:
        if (v <= kMaxLinearGain && v >= kMinLinearGain)
        {
            linearGain = v;
            gainDecibels = static_cast<float>(std::log10(static_cast<double>(v)) * 20.0);
        }
        else
            result = kEffectParamFail;
        break;
    case 6:
        if (v <= 12.0f && v >= -96.0f)
        {
            gainDecibels = v;
            linearGain = static_cast<float>(std::pow(10.0, v * 0.05));
        }
        else
            result = kEffectParamFail;
        break;
    case 7:
        if (v <= 1.0f && v >= 0.0000099999997f)
        {
            window = v;
            windowSamples = v * 48000.0f;
            windowSamplesLessOne = windowSamples - 1.0f;
        }
        else
            result = kEffectParamFail;
        break;
    default:
        result = kEffectParamFail;
        break;
    }
    GlobalLock_Control(0x10003);
    return result;
}

// 0x82B6A658
int32_t AudioCompressor::GetContext(void** out)
{
    *out = context;
    return 0;
}

// 0x82B6A678. Above the threshold the gain drops by the ratio, eased by the attack and release. The
// envelope's decibels are compared with the linear threshold (linearThreshold), as on the Xbox.
int32_t AudioCompressor::Process(void* context)
{
    XAudioEffectBuffer buffer;
    XAudioEffect_GetFrameBuffer(context, &buffer);
    if (restartsState)
    {
        lastEnvelope = 0.0f;
        lastGain = 0.0f;
        smoothedGain = 0.0f;
    }
    for (int channel = 0; channel < buffer.channelCount; ++channel)
    {
        float* samples = buffer.samples + channel * 256;
        for (int i = 0; i < 256; ++i)
        {
            const float envelope = (windowSamplesLessOne * lastEnvelope + std::fabs(samples[i])) / windowSamples;
            lastEnvelope = envelope;
            const float decibels = static_cast<float>(std::log10(static_cast<double>(envelope))) * 20.0f;
            float gain = 1.0f;
            if (envelope > linearThreshold)
                gain = static_cast<float>(std::pow(10.0, -((decibels - linearThreshold) * slope) * 0.05f));
            const float coefficient = gain > lastGain ? attackCoefficient : releaseCoefficient;
            const float smoothed = (gain - smoothedGain) * coefficient + smoothedGain;
            if (!restartsState || i > 1)
                samples[i] = linearGain * smoothed * samples[i];
            lastGain = gain;
            smoothedGain = smoothed;
        }
    }
    return 0;
}

// 0x82B6A668
int32_t AudioCompressor_GetSize(void*, uint32_t* size)
{
    *size = sizeof(AudioCompressor); // 80 on the Xbox
    return 0;
}

// 0x82B6ACE8
int32_t AudioCompressor_Create(const XAudioEffectCreateInfo* info, XAudioEffectAllocator* allocator, void** effect)
{
    void* memory = allocator->Allocate(sizeof(AudioCompressor)); // 80 bytes on the Xbox
    *effect = memory ? new (memory) AudioCompressor(info->context) : nullptr;
    return 0;
}

// 0x82702EF8
int32_t AudioPeakMeter::AddRef()
{
    return ++refCount;
}

// 0x82B6AEC0. The last reference drops the clipping and peak buffers without freeing them.
int32_t AudioPeakMeter::Release()
{
    if (--refCount == 0)
    {
        clippedSamples = nullptr;
        peaks = nullptr;
    }
    return refCount;
}

// 0x82B6B350
int32_t AudioPeakMeter::GetInfo(XAudioEffectInfo* info)
{
    info->flags = 1;
    info->tailFrames = 1;
    return 0;
}

// 0x82B6AD58. Parameter 0 fills the caller's levels: the ready flag, the frames, then per channel the
// clipped samples' average over the history (over 256), the highest peak and the highest RMS.
int32_t AudioPeakMeter::GetParam(uint8_t index, uint32_t, XAudioEffectParam* value)
{
    int32_t result = 0;
    GlobalLock_Control(0x10001);
    if (index)
        result = kEffectParamFail;
    else
    {
        auto* out = static_cast<uint8_t*>(value->data.buffer);
        auto* levels = reinterpret_cast<float*>(out);
        reinterpret_cast<uint32_t*>(out)[1] = framesProcessed;
        for (uint32_t channel = 0; channel < channelCount; ++channel)
        {
            float clipped = 0.0f;
            float peak = 0.0f;
            float rms = 0.0f;
            for (uint32_t frame = 0; frame < historyLength; ++frame)
            {
                const uint32_t slot = frame * channelCount + channel;
                clipped += clippedSamples[slot];
                if (peak <= peaks[slot])
                    peak = peaks[slot];
                if (rms <= rmsLevels[slot])
                    rms = rmsLevels[slot];
            }
            levels[8 + channel] = peak;
            levels[2 + channel] = clipped / static_cast<float>(historyLength) * 0.00390625f;
            levels[14 + channel] = rms;
        }
        out[0] = isReady;
    }
    GlobalLock_Control(0x10003);
    return result;
}

// 0x82B6B110. Parameter 1 clears the history; parameter 0 is accepted and does nothing.
int32_t AudioPeakMeter::SetParam(uint8_t index, uint32_t, const float*)
{
    int32_t result = 0;
    GlobalLock_Control(0x10001);
    if (index == 1)
    {
        const size_t size = sizeof(float) * historyLength * channelCount;
        std::memset(clippedSamples, 0, size);
        std::memset(peaks, 0, size);
        std::memset(rmsLevels, 0, size);
    }
    else if (index)
        result = kEffectParamFail;
    GlobalLock_Control(0x10003);
    return result;
}

// 0x82656BD8
int32_t AudioPeakMeter::GetContext(void** out)
{
    *out = context;
    return 0;
}

// 0x82B6AFB8. Channels past the buffer's record zeros. isReady is set when the frame count reaches the
// channel count (channelCount), as on the Xbox.
int32_t AudioPeakMeter::Process(void* context)
{
    XAudioEffectBuffer buffer;
    XAudioEffect_GetFrameBuffer(context, &buffer);
    const uint32_t channels = std::min<uint32_t>(buffer.channelCount, channelCount);
    uint16_t sample = 0;
    for (uint32_t channel = 0; channel < channelCount; channel = static_cast<uint8_t>(channel + 1))
    {
        float peak = 0.0f;
        float clipped = 0.0f;
        float rms = 0.0f;
        if (channel < channels)
        {
            float sum = 0.0f;
            for (int i = 0; i < 256; ++i)
            {
                const float s = buffer.samples[sample];
                sum = s * s + sum;
                if (peak <= std::fabs(s))
                    peak = std::fabs(s);
                ++sample;
                if (std::fabs(s) > 1.0f)
                    clipped += 1.0f;
            }
            rms = std::sqrt(sum * 0.00390625f);
        }
        const uint32_t slot = framesProcessed % historyLength * channelCount + channel;
        rmsLevels[slot] = rms;
        clippedSamples[slot] = clipped;
        peaks[slot] = peak;
    }
    if (++framesProcessed == channelCount)
        isReady = 1;
    return 0;
}

// 0x82B6AEE8. Takes the channels and history from the create info and allocates the three histories.
int32_t AudioPeakMeter::Init(const XAudioEffectCreateInfo* info, XAudioEffectAllocator* allocator)
{
    effectId = info->effectId;
    context = info->context;
    channelCount = info->channelCount;
    historyLength = info->historyLength;
    effectAllocator = allocator;
    const size_t size = sizeof(float) * historyLength * channelCount;
    clippedSamples = static_cast<float*>(allocator->Allocate(static_cast<uint32_t>(size)));
    std::memset(clippedSamples, 0, size);
    peaks = static_cast<float*>(allocator->Allocate(static_cast<uint32_t>(size)));
    std::memset(peaks, 0, size);
    rmsLevels = static_cast<float*>(allocator->Allocate(static_cast<uint32_t>(size)));
    std::memset(rmsLevels, 0, size);
    return 0;
}

// 0x82B6AE98. The meter and its three histories: 12 * (frames * channels + 4) bytes on the Xbox.
int32_t AudioPeakMeter_GetSize(void* info, uint32_t* size)
{
    const auto* createInfo = static_cast<const XAudioEffectCreateInfo*>(info);
    *size = static_cast<uint32_t>(sizeof(AudioPeakMeter) + 3 * sizeof(float) * createInfo->historyLength * createInfo->channelCount);
    return 0;
}

// 0x82B6B1A8. The Xbox calls Init through a null meter when the allocation fails.
int32_t AudioPeakMeter_Create(const XAudioEffectCreateInfo* info, XAudioEffectAllocator* allocator, void** effect)
{
    void* memory = allocator->Allocate(sizeof(AudioPeakMeter)); // 48 bytes on the Xbox
    if (!memory)
        std::abort();
    auto* meter = new (memory) AudioPeakMeter();
    meter->Init(info, allocator);
    *effect = meter;
    return 0;
}

namespace
{
// kAudioEffectTable: XAudio's built-in effects 0 to 3, the quantiser, the filter, the peak meter and the compressor.
const XAudioEffectTableEntry kAudioEffectTable[] = {
    {0, SourceEffect_GetSize, SourceEffect_Create},
    {1, OutputMatrixEffect_GetSize, OutputMatrixEffect_Create},
    {2, DriverEffect_GetSize, DriverEffect_Create},
    {3, ReverbEffect_GetSize, ReverbEffect_Create},
    {4, AudioBitQuantiser_GetSize, AudioBitQuantiser_Create},
    {5, AudioVariableFilter_GetSize, AudioVariableFilter_Create},
    {6, AudioPeakMeter_GetSize, AudioPeakMeter_Create},
    {7, AudioCompressor_GetSize, AudioCompressor_Create},
};

// The mastering voice's chain: the quantiser, the compressor, then the peak meter when it's wanted.
// The meter's init goes on with its channels and history, which XAudio passes on as the create info.
XAudioEffectCreateInfo s_peakMeterCreateInfo = {6, nullptr, 6, 24};                            // 0x820B5828
XAudioEffectInit s_quantiserEffectInit = {4, nullptr};                                         // 0x820B5838
XAudioEffectInit s_compressorEffectInit = {7, nullptr};                                        // 0x820B5840
XAudioEffectInit* s_masteringEffectInits[] = {&s_quantiserEffectInit, &s_compressorEffectInit, // 0x82D85C64
                                    reinterpret_cast<XAudioEffectInit*>(&s_peakMeterCreateInfo)};
const XAudioVoiceEffectChain kMeteredMasteringChain = {3, s_masteringEffectInits}; // 0x820B5848
const XAudioVoiceEffectChain kMasteringChain = {2, s_masteringEffectInits};        // 0x820B5850
}                                                                                  // namespace

// 0x82B5EE48
void R1_Audio_GetEffectTable(const XAudioEffectTableEntry** table, uint32_t* count)
{
    *table = kAudioEffectTable;
    *count = 8;
}

// 0x82B5EE60. The chain with the peak meter when AudioSystem_c::usesPeakMeter is set.
const XAudioVoiceEffectChain* R1_Audio_GetMasteringEffectChain(uint8_t meter)
{
    return meter ? &kMeteredMasteringChain : &kMasteringChain;
}

// 0x82B60468. Makes the variable filter (effect 0) and the quantiser (effect 1).
AudioDSPManager_c::AudioDSPManager_c(AudioWorkspace_c* workspace)
    : system(AudioSystem_GetInstance()), workspace(workspace)
{
    void* memory = R1_Audio_Alloc(sizeof(AudioVariableFilterEffect)); // 0x18 bytes on the Xbox
    AudioDSPEffect_c* filter =
        memory ? new (memory) AudioVariableFilterEffect(0, AudioVariableFilter_GetSize, AudioVariableFilter_Create) : nullptr;
    if (filter)
    {
        R1_Audio_AudioDSPEffect_c_AddParam(filter, 0.0f, 16000.0f, 5000.0f);
        R1_Audio_AudioDSPEffect_c_AddParam(filter, 0.01f, 10.0f, 1.0f);
        R1_Audio_AudioDSPEffect_c_AddParam(filter, -1.0f, 1.0f, -1.0f);
        dspEffects.push_back(filter);
    }
    else
        R1_Audio_OutOfMemory(system, nullptr);

    memory = R1_Audio_Alloc(sizeof(AudioDSPEffect_c)); // 0x18 bytes on the Xbox
    AudioDSPEffect_c* quantiser = memory ? new (memory) AudioDSPEffect_c(1, AudioBitQuantiser_GetSize,
                                                                          AudioBitQuantiser_Create)
                                         : nullptr;
    if (quantiser)
    {
        R1_Audio_AudioDSPEffect_c_AddParam(quantiser, 1.0f, 32.0f, 32.0f);
        R1_Audio_AudioDSPEffect_c_AddParam(quantiser, 0.0f, 256.0f, 0.0f);
        dspEffects.push_back(quantiser);
    }
    else
        R1_Audio_OutOfMemory(system, nullptr);
}

// 0x82B60138
AudioDSPManager_c::~AudioDSPManager_c()
{
    for (AudioSubmixVoiceReverb_c* voice : reverbVoices)
        delete voice;
    reverbVoices.clear();
    for (AudioDSPEffect_c* effect : dspEffects)
        delete effect;
    dspEffects.clear();
    for (AudioEffectChain* chain : chains)
    {
        if (chain->effects)
            Mem_Free(chain->effects);
        if (chain->effectPointers)
            Mem_Free(chain->effectPointers);
        AudioSpecialEffect_dtor(chain);
    }
    chains.clear();
}

// 0x82B5EFD0
void AudioDSPManager_c::ResetReverbParamsTable()
{
    reverbPresets = kReverbPresets;
}

// 0x82B5FDB8. Each voice gets a call that does nothing; the Xbox warns on a null voice.
void AudioDSPManager_c::RefreshReverbVoices()
{
}

// 0x82B607E0. Returns the chain's id, or -1 with no effects; the Xbox warns on a null effect.
int32_t AudioDSPManager_c::CreateDSPChain(const std::vector<uint32_t>* effects)
{
    const uint32_t count = static_cast<uint32_t>(effects->size());
    if (!count)
        return -1;
    void* memory = R1_Audio_Alloc(sizeof(AudioEffectChain)); // 0x14 bytes on the Xbox
    AudioEffectChain* chain = memory ? new (memory) AudioEffectChain() : nullptr;
    if (!chain)
    {
        R1_Audio_OutOfMemory(system, nullptr);
        return -1;
    }
    const int32_t id = nextChainId++;
    chain->id = id;
    chain->voiceChain.effectCount = static_cast<uint8_t>(count);
    chain->effects = static_cast<XAudioEffectInit*>(Mem_Alloc(sizeof(XAudioEffectInit) * count));
    if (!chain->effects)
        R1_Audio_OutOfMemory(system, nullptr);
    chain->effectPointers = static_cast<XAudioEffectInit**>(Mem_Alloc(sizeof(XAudioEffectInit*) * count));
    if (!chain->effectPointers)
        R1_Audio_OutOfMemory(system, nullptr);
    if (chain->effects && chain->effectPointers)
    {
        uint32_t next = 0;
        for (uint32_t index : *effects)
        {
            AudioDSPEffect_c* effect = dspEffects[index];
            if (!effect)
                continue;
            chain->effects[next].effectId = AudioDSPEffect_GetEffectId(effect);
            chain->effects[next].context = nullptr;
            chain->effectPointers[next] = &chain->effects[next];
            ++next;
        }
        chain->voiceChain.effectInit = chain->effectPointers;
    }
    chains.push_back(chain);
    return id;
}

// 0x82B5EF28
void AudioDSPManager_c::SetReverbParamsTable(const AudioReverbSettings* table)
{
    if (!table)
        return;
    std::memcpy(customReverbPresets, table, sizeof(customReverbPresets));
    reverbPresets = customReverbPresets;
}

// 0x82B5EF80
void AudioDSPManager_c::GetReverbParamsTable(AudioReverbSettings* out)
{
    if (out)
        std::memcpy(out, reverbPresets, sizeof(AudioReverbSettings) * kReverbPresetCount);
}

// 0x82B5FCA0. Voices whose GetReverb gives the type get a call that does nothing; the Xbox warns on a null voice.
void AudioDSPManager_c::RefreshReverbVoicesWithType(int32_t)
{
}

// 0x82B60698. Makes reverbVoiceCount reverb voices that feed the master voice; the Xbox warns when one fails.
void R1_Audio_AudioDSPManager_c_Init(AudioDSPManager_c* manager, uint8_t stage)
{
    if (manager->reverbVoiceCount <= 0)
        return;
    manager->reverbVoices.reserve(manager->reverbVoiceCount);
    for (int32_t i = 0; i < manager->reverbVoiceCount; ++i)
    {
        void* memory = R1_Audio_Alloc(sizeof(AudioSubmixVoiceReverb_c)); // 0xB4C bytes on the Xbox
        AudioSubmixVoiceReverb_c* voice = memory ? new (memory) AudioSubmixVoiceReverb_c(manager->workspace) : nullptr;
        if (!voice)
        {
            R1_Audio_OutOfMemory(manager->system, nullptr);
            continue;
        }
        std::vector<AudioSubmixVoice_c*> outputs = {nullptr};
        voice->Create(&outputs, stage);
        voice->SetReverb(0);
        manager->reverbVoices.push_back(voice);
    }
}

// 0x821E2908. The Xbox warns on a null effect.
void R1_Audio_AudioDSPManager_c_UpdateEffect(AudioDSPManager_c* manager, uint32_t effect, int32_t param, float value,
                                             IXAudioSubmixVoice* voice, bool defaults)
{
    AudioDSPEffect_c* dspEffect = manager->dspEffects[effect];
    if (!dspEffect)
        return;
    if (defaults)
        R1_Audio_AudioDSPEffect_c_UpdateAllParams(dspEffect, voice);
    else
        dspEffect->UpdateParam(voice, param, value);
}

// 0x821CAC90. The Xbox warns on a null voice.
void R1_Audio_AudioDSPManager_c_Update(AudioDSPManager_c* manager, float frameTime)
{
    for (AudioSubmixVoiceReverb_c* voice : manager->reverbVoices)
    {
        if (voice)
            voice->Update(frameTime);
    }
}

// 0x82B5FEA8. Returns false, and the Xbox warns, when every voice has another owner.
bool R1_Audio_AudioDSPManager_c_AssignReverbVoiceToOwner(AudioDSPManager_c* manager, int32_t owner)
{
    AudioSubmixVoiceReverb_c* unowned = nullptr;
    for (AudioSubmixVoiceReverb_c* voice : manager->reverbVoices)
    {
        if (!voice)
            continue;
        if (AudioSubmixVoice_IsOwned(voice))
        {
            if (R1_Audio_ReverbVoice_IsOwnedBy(voice, owner))
                return true;
        }
        else if (!unowned)
            unowned = voice;
    }
    if (!unowned)
        return false;
    R1_Audio_ReverbVoice_SetOwner(unowned, owner);
    return true;
}

// 0x821BEDD0. The Xbox warns on a null voice.
AudioSubmixVoiceReverb_c* R1_Audio_AudioDSPManager_c_GetOwnedReverbVoice(AudioDSPManager_c* manager, int32_t owner)
{
    for (AudioSubmixVoiceReverb_c* voice : manager->reverbVoices)
    {
        if (voice && R1_Audio_ReverbVoice_IsOwnedBy(voice, owner))
            return voice;
    }
    return nullptr;
}

// 0x821BEEE0. The Xbox warns when the owner has no voice.
void R1_Audio_AudioDSPManager_c_UpdateReverbVoice(AudioDSPManager_c* manager, int32_t owner, int32_t reverb,
                                                  float reverbLevel)
{
    AudioSubmixVoiceReverb_c* voice = R1_Audio_AudioDSPManager_c_GetOwnedReverbVoice(manager, owner);
    if (!voice)
        return;
    voice->SetReverb(reverb);
    voice->SetVolume(reverbLevel);
}

// 0x82B60028. The Xbox warns on a null voice.
void R1_Audio_AudioDSPManager_c_RemoveOwner(AudioDSPManager_c* manager, int32_t owner)
{
    for (AudioSubmixVoiceReverb_c* voice : manager->reverbVoices)
    {
        if (voice && R1_Audio_ReverbVoice_IsOwnedBy(voice, owner))
            R1_Audio_ReverbVoice_ClearOwner(voice);
    }
}

// 0x82264880. Chains usually sit at their id; the Xbox warns when one is null or the id isn't found.
XAudioVoiceEffectChain* R1_Audio_AudioDSPManager_c_GetEffectChain(AudioDSPManager_c* manager, int32_t id)
{
    if (id == -1)
        return nullptr;
    AudioEffectChain* chain = manager->chains[id];
    if (chain && chain->id == id)
        return &chain->voiceChain;
    for (AudioEffectChain* entry : manager->chains)
    {
        if (entry && entry->id == id)
            return &entry->voiceChain;
    }
    return nullptr;
}

// 0x82B5EE90. An index outside the table gives the first entry.
const AudioReverbSettings* R1_Audio_AudioDSPManager_c_GetReverbParams(const AudioDSPManager_c* manager,
                                                                      int32_t index)
{
    if (index >= 0 && index < kReverbPresetCount)
        return manager->reverbPresets + index;
    return manager->reverbPresets;
}

// off_82D85BA0: the reverb presets' names, by id.
constexpr const char* kReverbNames[kReverbPresetCount] = {
    "None", "Default", "Generic", "PaddedCell", "Room", "Bathroom", "LivingRoom", "StoneRoom", "Auditorium",
    "ConcertHall", "Cave", "Arena", "Hangar", "CarpetedHallway", "Hallway", "StoneCorridor", "Alley", "Forest",
    "City", "Mountains", "Quarry", "Plain", "ParkingLot", "SewerPipe", "Underwater", "SmallRoom", "MediumRoom",
    "LargeRoom", "MediumHall", "LargeHall", "Plate", "User1", "User2", "User3", "User4", "User5", "User6", "User7",
    "User8"};

// 0x82B5EEC8. An id outside the table gives off_82D85C3C's text, and the Xbox warns.
const char* R1_Audio_AudioDSPManager_c_GetReverbName(const AudioDSPManager_c*, int32_t id)
{
    if (id >= 0 && id < kReverbPresetCount)
        return kReverbNames[id];
    return "INVALID REVERB PARAM";
}

uint8_t g_printsReverb;

// 0x8226E740. Lists the reverb voices in use: owned ones in the simple model, ones with users in the complex.
void R1_Audio_AudioDSPManager_c_FormatReverbDebugText(AudioDSPManager_c* manager, char* text, uint32_t size)
{
    if (!g_printsReverb)
        return;
    char details[1024];
    std::snprintf(details, sizeof(details), "Reverb details:\n");
    const bool simple = AudioSystem_UsesListenerReverbOnly(manager->system) != 0;
    int32_t active = 0;
    for (AudioSubmixVoiceReverb_c* voice : manager->reverbVoices)
    {
        if (!voice)
            continue;
        if (simple ? !AudioSubmixVoice_IsOwned(voice) : !AudioSubmixVoice_GetRefCount(voice))
            continue;
        ++active;
        const size_t length = std::strlen(details);
        const float level = voice->GetVolume();
        const int32_t reverb = voice->GetReverb();
        std::snprintf(details + length, sizeof(details) - length, "%s (%d) - %f\n",
                      R1_Audio_AudioDSPManager_c_GetReverbName(manager, voice->GetReverb()), reverb,
                      static_cast<double>(level));
    }
    std::snprintf(text, size, "Reverb model: %s\nActive reverbs: %d\n", simple ? "Simple" : "Complex", active);
    if (active)
    {
        const size_t length = std::strlen(text);
        std::snprintf(text + length, size - length, "%s", details);
    }
}

// 0x82B5FAE8
void R1_Audio_AudioDSPManager_c_SetEffectEnabled(AudioDSPManager_c* manager, uint32_t effect,
                                                 IXAudioSubmixVoice* voice, bool enable)
{
    if (AudioDSPEffect_c* dspEffect = manager->dspEffects[effect])
        R1_Audio_AudioDSPEffect_c_SetEnabled(dspEffect, voice, enable);
}

// 0x82B5EE80
const XAudioVoiceEffectChain* AudioDSPManager_GetReverbVoiceChain(const AudioDSPManager_c*)
{
    return &kReverbVoiceEffectChain;
}
