#include "game/r1_audio.h"

#include <cmath>
#include <cstring>
#include <iterator>
#include <new>

#include "core/frame_timer.h"
#include "game/r1_random.h"
#include "libraries/xaudio.h"

namespace
{
constexpr float kTwoPi = 6.2831855f;

// 0x82D85DC8: each channel count's speakers {input channel, volume}; -1 none, -2 and -3 from the system.
constexpr AudioSubmixVoice_c_638 kChannelSpeakers[6][6] = {
    {{0, 1.0f}, {0, 1.0f}, {-1, -1.0f}, {-1, -1.0f}, {0, 0.0f}, {0, 0.0f}},
    {{0, 1.0f}, {1, 1.0f}, {-1, -1.0f}, {-1, -1.0f}, {0, -2.0f}, {1, -3.0f}},
    {{-1, -1.0f}, {-1, -1.0f}, {-1, -1.0f}, {-1, -1.0f}, {-1, -1.0f}, {-1, -1.0f}},
    {{0, 1.0f}, {1, 1.0f}, {-1, -1.0f}, {-1, -1.0f}, {2, 1.0f}, {3, 1.0f}},
    {{-1, -1.0f}, {-1, -1.0f}, {-1, -1.0f}, {-1, -1.0f}, {-1, -1.0f}, {-1, -1.0f}},
    {{0, 1.0f}, {1, 1.0f}, {2, 1.0f}, {3, 1.0f}, {4, 1.0f}, {5, 1.0f}},
};

// 0x820B9B2C and kVolumeCurve: X3DAudio's volume curve, full until the curve distance, then silent.
constexpr X3DAudioDistanceCurvePoint kVolumeCurvePoints[3] = {{0.0f, 1.0f}, {0.9999f, 1.0f}, {1.0f, 0.0f}};
constexpr X3DAudioDistanceCurve kVolumeCurve = {kVolumeCurvePoints, 3};

// kNearSpeakerVolumes: the volume each speaker fades in from, near a 3d voice with a fade distance.
constexpr float kNearSpeakerVolumes[6] = {0.4f, 0.4f, 0.0f, 0.0f, 0.1f, 0.1f};

// kLinePassSpeakers: the speakers around the listener, in the order of the system's speaker angles.
constexpr int32_t kLinePassSpeakers[6] = {2, 0, 4, 5, 1, 2};

// kEffectSpeakers: the speaker each UseSpeaker index picks.
constexpr int32_t kEffectSpeakers[10] = {0, 1, 2, 3, 4, 5, -1, -2, -3, 0};

// The Xbox's 0 to 1 clamps: anything below 0, NaN included, gives 0.
float Clamp01(float value)
{
    if (value > 1.0f)
        return 1.0f;
    return value >= 0.0f ? value : 0.0f;
}

// The volume of the first of the effect's speakers on this one, or 0.
template <typename Field>
float SpeakerVolume(const AudioSpecialEffect* effect, int32_t speaker, Field field)
{
    for (const AudioSpecialEffectSpeaker& record : effect->speakers)
        if (record.speaker == speaker)
            return record.*field;
    return 0.0f;
}

// Records the voices it outputs to: other voices get voiceMap's map, the master voice masterMap's.
uint8_t ConnectOutputs(AudioSubmixVoice_c* voice, const std::vector<AudioSubmixVoice_c*>* outputs,
                       XAudioVoiceOutputEntry* entries)
{
    const uint8_t count = static_cast<uint8_t>(outputs->size());
    for (uint8_t i = 0; i < count; ++i)
    {
        AudioSubmixVoice_c* output = (*outputs)[i];
        if (output)
        {
            entries[i] = {output->xaudioVoice, &voice->voiceMap};
            R1_Audio_AudioSubmixVoice_c_AddRef(output);
        }
        else
            entries[i] = {nullptr, &voice->masterMap};
        voice->outputVoices.push_back(output);
    }
    return count;
}

// Hands XAudio each output's volumes: reverb voices get reverbVolumeMap, other voices voiceVolumeMap, the master
// voice masterMap's. The Xbox reports XAudio refusing.
template <typename MasterMap>
void SetOutputVolumes(AudioSubmixVoice_c* voice, MasterMap masterMap)
{
    XAudioVoiceOutputVolumeEntry entries[3];
    const uint8_t count = static_cast<uint8_t>(voice->outputVoices.size());
    for (uint8_t i = 0; i < count; ++i)
    {
        AudioSubmixVoice_c* output = voice->outputVoices[i];
        entries[i].index = i;
        entries[i].map = output ? (output->vf10() ? &voice->reverbVolumeMap : &voice->voiceVolumeMap) : masterMap();
    }
    const XAudioVoiceOutputVolume volume = {count, entries};
    R1_Audio_util_82224038(voice->xaudioVoice, &volume);
}

// Makes the XAudio voice; the Xbox reports XAudio refusing.
bool CreateXAudioVoice(AudioSubmixVoice_c* voice, const XAudioVoiceOutput* output, uint8_t channels,
                       uint8_t maxEntries, uint8_t stage, int32_t chain)
{
    XAudioSubmixVoiceInit init;
    init.channelCount = channels;
    init.maxOutputs = output->count;
    init.maxMapEntries = maxEntries;
    init.stage = stage;
    init.effectChain = R1_Audio_AudioDSPManager_c_GetEffectChain(voice->dspManager, chain);
    init.output = output;
    return R1_Audio_util_821D1AE0(&init, &voice->xaudioVoice) >= 0;
}

// The distance between two points.
float Distance(const float* a, const float* b)
{
    const float x = a[0] - b[0];
    const float y = a[1] - b[1];
    const float z = a[2] - b[2];
    return std::sqrt(x * x + y * y + z * z);
}

// The Xbox gives every channel of a 3d sound the first one's places, so only the last one's volumes count.
// Here each has its own, and a share that keeps the whole as loud.
float ChannelShare(int32_t channels)
{
    return channels > 1 ? 1.0f / std::sqrt(static_cast<float>(channels)) : 1.0f;
}
} // namespace

// 0x82B6CE28. The speaker angles come from the system's speakerAngles.
AudioSpecialEffect::AudioSpecialEffect(const AudioSpecialEffectDesc* desc) : system(R1_Audio_util_82222610()), settings(*desc)
{
    for (int i = 0; i < 5; ++i)
        speakerAngles[i] = GetPtr_184(system)[i];
    speakerAngles[5] = 360.0f;
}

// 0x821C3270
bool AudioSubmixVoice_UpdateOutputVolume_helper(const AudioSpecialEffect* effect)
{
    return effect->isStarted && !effect->isFinished;
}

// 0x82B6CFD8
AudioSpecialEffectLinePass_c::AudioSpecialEffectLinePass_c(const AudioSpecialEffectDesc* desc) : AudioSpecialEffect(desc)
{
}

// 0x82B6D038. Picks the two speakers either side of the angle it enters at and of the opposite one it leaves at.
void AudioSpecialEffectLinePass_c::vf1()
{
    const int32_t entry = settings.startAngle % 360;
    const float entryAngle = static_cast<float>(entry);
    for (int i = 0; i < 5; ++i)
    {
        if (entryAngle < speakerAngles[i + 1])
        {
            const float t = (speakerAngles[i + 1] - entryAngle) / (speakerAngles[i + 1] - speakerAngles[i]);
            speakers[0] = {kLinePassSpeakers[i], t, 0.0f, t};
            speakers[1] = {kLinePassSpeakers[i + 1], 1.0f - t, 0.0f, 1.0f - t};
            break;
        }
    }
    const float exitAngle = static_cast<float>((entry + 180) % 360);
    for (int i = 0; i < 5; ++i)
    {
        if (exitAngle < speakerAngles[i + 1])
        {
            const float t = (speakerAngles[i + 1] - exitAngle) / (speakerAngles[i + 1] - speakerAngles[i]);
            speakers[2] = {kLinePassSpeakers[i], 0.0f, t, 0.0f};
            speakers[3] = {kLinePassSpeakers[i + 1], 0.0f, 1.0f - t, 0.0f};
            break;
        }
    }
    isStarted = 1;
    isFinished = 0;
}

// 0x82B6D258. Fades the four speakers over the settings' duration; the Xbox can print each step.
void AudioSpecialEffectLinePass_c::CalculateSpeakerVolumes(XAudioChannelMapEntry* entries)
{
    if (!isStarted || isFinished)
        return;
    elapsedTime += R1_Audio_util_822223F0(system);
    if (elapsedTime < settings.duration)
    {
        const float t = elapsedTime / settings.duration;
        for (AudioSpecialEffectSpeaker& record : speakers)
            record.volume = (record.endVolume - record.startVolume) * t + record.startVolume;
        for (int32_t i = 0; i < 6; ++i)
        {
            entries[i].inputChannel = static_cast<uint8_t>(i);
            entries[i].volume = SpeakerVolume(this, i, &AudioSpecialEffectSpeaker::volume);
        }
        return;
    }
    isFinished = 1;
    for (int32_t i = 0; i < 6; ++i)
    {
        entries[i].inputChannel = static_cast<uint8_t>(i);
        entries[i].volume = SpeakerVolume(this, i, &AudioSpecialEffectSpeaker::endVolume);
    }
}

// 0x82B6D1B0
void AudioSpecialEffectLinePass_c::vf3(XAudioChannelMapEntry* entries)
{
    for (int32_t i = 0; i < 6; ++i)
    {
        entries[i].inputChannel = 0;
        entries[i].outputChannel = static_cast<uint8_t>(i);
        entries[i].volume = SpeakerVolume(this, i, &AudioSpecialEffectSpeaker::volume);
    }
}

// 0x82B6D510. Speaker index 6 picks one of the first six at random.
AudioSpecialEffectUseSpeaker_c::AudioSpecialEffectUseSpeaker_c(const AudioSpecialEffectDesc* desc) : AudioSpecialEffect(desc)
{
    if (settings.speaker == 6)
        speaker = kEffectSpeakers[Common_util_82C4EB90(0, 5)];
    else
        speaker = kEffectSpeakers[settings.speaker];
}

// 0x82B6D5D8. -2 splits the sound at random between two neighbouring speakers, -3 halves it over the front pair.
void AudioSpecialEffectUseSpeaker_c::vf3(XAudioChannelMapEntry* entries)
{
    for (int32_t i = 0; i < 6; ++i)
    {
        entries[i].inputChannel = 0;
        entries[i].outputChannel = static_cast<uint8_t>(i);
        entries[i].volume = i == speaker ? 1.0f : 0.0f;
    }
    if (speaker == -2)
    {
        const float share = static_cast<float>(Common_util_82C4EB90(0, 100)) * 0.01f;
        switch (Common_util_82C4EB90(1, 4))
        {
        case 1:
            entries[0].volume = share;
            entries[1].volume = 1.0f - share;
            break;
        case 2:
            entries[1].volume = share;
            entries[5].volume = 1.0f - share;
            break;
        case 3:
            entries[5].volume = share;
            entries[4].volume = 1.0f - share;
            break;
        case 4:
            entries[4].volume = share;
            entries[0].volume = 1.0f - share;
            break;
        }
    }
    else if (speaker == -3)
    {
        entries[0].volume = 0.5f;
        entries[1].volume = 0.5f;
    }
}

// 0x821D63B0. The Xbox's vector carries the file allocator; it reserves 3 and reports running out.
AudioSubmixVoice_c::AudioSubmixVoice_c(AudioWorkspace_c* workspace)
    : system(R1_Audio_util_82222610()), workspace(workspace), dspManager(workspace->dspManager), listenerManager(workspace->listenerManager)
{
    outputVoices.reserve(3);
}

// 0x821CCFE0. Releases the XAudio voice, the special effect and the voices it outputs to.
AudioSubmixVoice_c::~AudioSubmixVoice_c()
{
    if (xaudioVoice)
        Common_util_821DFD90(xaudioVoice);
    delete specialEffect;
    for (AudioSubmixVoice_c* output : outputVoices)
        if (output)
            R1_Audio_AudioSubmixVoice_c_Release(output);
    outputVoices.clear(); // R1_Audio_util_821C0E88
}

// 0x82B6BC28. The Xbox warns when there is no XAudio voice.
void AudioSubmixVoice_c::SetVariableFilter(float value, uint32_t, bool)
{
    if (xaudioVoice)
        R1_Audio_AudioDSPManager_c_UpdateEffect(dspManager, 0, 0, value, xaudioVoice, false);
}

// 0x82263E28. 1, 2, 4 or 6 channels; anything else warns on the Xbox and becomes 1.
int32_t R1_Audio_AudioSubmixVoice_c_SetChannelNum(AudioSubmixVoice_c* voice, int32_t channels)
{
    voice->channelCount = channels;
    const float* azimuths = voice->system->channelAzimuths;
    switch (channels)
    {
    case 1:
        voice->channelAzimuths = azimuths; // GetPtr_94
        break;
    case 2:
        voice->channelAzimuths = GetPtr_98(voice->system);
        break;
    case 4:
        voice->channelAzimuths = GetPtr_A0_82B492D0(voice->system);
        break;
    case 6:
        voice->channelAzimuths = GetPtr_B0(voice->system);
        break;
    default:
        voice->channelAzimuths = azimuths;
        voice->channelCount = 1;
        break;
    }
    return voice->channelCount;
}

// 0x82272040. A mono voice with an effect gets the special effect; the rest take the table's speakers,
// speakers's volumes from the levels in percent, then split off the sends.
void R1_Audio_AudioSubmixVoice_c_PrepareChannelMapData(AudioSubmixVoice_c* voice, int32_t channels,
                                                       const int32_t* sends, const int32_t* levels,
                                                       const AudioSpecialEffectDesc* effect)
{
    if (channels <= 1 && !(channels == 1 && effect->type == -1))
    {
        // The Xbox warns on an unknown type.
        if (static_cast<uint32_t>(effect->type) < 2)
        {
            void* memory = R1_Audio_Alloc(sizeof(AudioSpecialEffectLinePass_c)); // 124 bytes on the Xbox
            voice->specialEffect = memory ? new (memory) AudioSpecialEffectLinePass_c(effect) : nullptr;
        }
        else if (effect->type == 3)
        {
            void* memory = R1_Audio_Alloc(sizeof(AudioSpecialEffectUseSpeaker_c)); // 128 bytes on the Xbox
            voice->specialEffect = memory ? new (memory) AudioSpecialEffectUseSpeaker_c(effect) : nullptr;
        }
        else
            return;
        if (!voice->specialEffect)
            R1_Audio_OutOfMemory(voice->system, nullptr);
        if (voice->specialEffect)
            voice->specialEffect->vf1();
        return;
    }

    static constexpr int kLevel[6] = {0, 1, 2, -1, 3, 4};
    AudioSubmixVoice_c_638* speakers = voice->speakers;
    for (int i = 0; i < 6; ++i)
    {
        speakers[i] = kChannelSpeakers[channels - 1][i];
        const float volume = speakers[i].volume;
        if (volume != -1.0f && volume != -2.0f && volume != -3.0f && kLevel[i] >= 0)
            speakers[i].volume = static_cast<float>(levels[kLevel[i]]) * 0.01f;
    }

    // Moves send percent of from's volume to to, at most 1, leaving from at least 0.
    auto split = [](float* from, float* to, int32_t send) {
        *to = static_cast<float>(send) * *from * 0.01f;
        if (*to > 1.0f)
            *to = 1.0f;
        *from -= *to;
        if (*from < 0.0f)
            *from = 0.0f;
    };
    if (channels == 1)
    {
        if (sends[2] > 0)
            split(&speakers[0].volume, &speakers[4].volume, sends[2]);
        if (sends[3] > 0)
            split(&speakers[1].volume, &speakers[5].volume, sends[3]);
        return;
    }
    if (channels != 2)
        return;
    if (sends[0] > 0)
    {
        speakers[2].inputChannel = 0;
        split(&speakers[0].volume, &speakers[2].volume, sends[0]);
    }
    else if (sends[1] > 0)
    {
        speakers[2].inputChannel = 1;
        split(&speakers[1].volume, &speakers[2].volume, sends[1]);
    }
    if (sends[2] > 0)
        split(&speakers[0].volume, &speakers[4].volume, sends[2]);
    else if (speakers[4].volume == -2.0f)
    {
        speakers[4].volume = GetF32_158(voice->system) * speakers[0].volume;
        speakers[0].volume -= speakers[4].volume;
        if (speakers[0].volume < 0.0f)
            speakers[0].volume = 0.0f;
    }
    if (sends[3] > 0)
        split(&speakers[1].volume, &speakers[5].volume, sends[3]);
    else if (speakers[5].volume == -3.0f)
    {
        speakers[5].volume = GetF32_15C(voice->system) * speakers[1].volume;
        speakers[1].volume -= speakers[5].volume;
        if (speakers[1].volume < 0.0f)
            speakers[1].volume = 0.0f;
    }
}

// 0x821C0500. The Xbox can print the count.
int32_t R1_Audio_AudioSubmixVoice_c_AddRef(AudioSubmixVoice_c* voice)
{
    return ++voice->refCount;
}

// 0x82264308. Never below 0; the Xbox can print the count.
int32_t R1_Audio_AudioSubmixVoice_c_Release(AudioSubmixVoice_c* voice)
{
    if (voice->refCount > 0)
        --voice->refCount;
    return voice->refCount;
}

// 0x822079B8. Unused, and its XAudio voice (if any) neither playing nor stopping; the Xbox can print the state.
bool R1_Audio_AudioSubmixVoice_c_CanBeDeleted(AudioSubmixVoice_c* voice)
{
    if (voice->refCount)
        return false;
    if (!voice->xaudioVoice)
        return true;
    uint8_t state = 0;
    R1_Audio_util_821D5590(voice->xaudioVoice, &state);
    return !(state & 1) && !(state & 2);
}

// 0x82271768. The Xbox warns when there is no XAudio voice.
void R1_Audio_AudioSubmixVoice_c_SetVariableFilterEnabled(AudioSubmixVoice_c* voice, bool enable)
{
    if (voice->xaudioVoice)
        R1_Audio_AudioDSPManager_c_SetEffectEnabled(voice->dspManager, 0, voice->xaudioVoice, enable);
}

// 0x821BEDA8
bool R1_Audio_ReverbVoice_IsOwnedBy(const AudioSubmixVoice_c* voice, int32_t owner)
{
    return voice->isOwned && voice->owner == owner;
}

// 0x82B6BBF0
void R1_Audio_ReverbVoice_SetOwner(AudioSubmixVoice_c* voice, int32_t owner)
{
    voice->owner = owner;
    voice->isOwned = 1;
}

// 0x82B6BC00
void R1_Audio_ReverbVoice_ClearOwner(AudioSubmixVoice_c* voice)
{
    voice->isOwned = 0;
    voice->owner = -1;
}

// 0x82B6BBE8
uint8_t GetU8_678(const AudioSubmixVoice_c* voice)
{
    return voice->isOwned;
}

// 0x821BF7F8
AudioSubmixVoiceVolume_c::AudioSubmixVoiceVolume_c(AudioWorkspace_c* workspace) : AudioSubmixVoice_c(workspace)
{
}

// 0x82207A60. Hands XAudio changed volumes, then steps a filter fade over 0.1 seconds.
// The Xbox can print the volumes and warns when there is no XAudio voice.
void AudioSubmixVoiceVolume_c::vf2(float frameTime)
{
    if (voiceVolume != lastVolume || reverbVolume != lastReverbVolume)
    {
        vf7();
        SetOutputVolumes(this, [this] { return &masterVolumeMap; });
        lastVolume = voiceVolume;
        lastReverbVolume = reverbVolume;
    }
    if (!isFilterFading)
        return;
    filterFadeTime += frameTime;
    if (filterFadeTime <= 0.1f)
        filterLevel = filterFadeTime * 10.0f * filterFadeChange + filterFadeStart;
    else
    {
        filterLevel = filterFadeStart + filterFadeChange;
        isFilterFading = 0;
    }
    if (xaudioVoice)
        R1_Audio_AudioDSPManager_c_UpdateEffect(dspManager, 0, 0, filterLevel, xaudioVoice, false);
}

// 0x821EFF20. Every channel at the volume, and at the reverb volume to reverb voices.
void AudioSubmixVoiceVolume_c::vf7()
{
    const int32_t channels = channelCount; // Object_GetField670
    masterVolumeMap = {static_cast<uint8_t>(channels), masterVolumes};
    voiceVolumeMap = {static_cast<uint8_t>(channels), voiceVolumes};
    reverbVolumeMap = {static_cast<uint8_t>(channels), reverbVolumes};
    for (int32_t i = 0; i < channels; ++i)
    {
        masterVolumes[i].inputChannel = static_cast<uint8_t>(i);
        masterVolumes[i].volume = voiceVolume;
        voiceVolumes[i].inputChannel = static_cast<uint8_t>(i);
        voiceVolumes[i].volume = voiceVolume;
        reverbVolumes[i].inputChannel = static_cast<uint8_t>(i);
        reverbVolumes[i].volume = reverbVolume;
    }
}

// 0x821CCA28. False when it has a voice or more than 2 outputs (the Xbox warns), or XAudio refuses.
bool AudioSubmixVoiceVolume_c::Create(const std::vector<AudioSubmixVoice_c*>* outputs, int32_t channels,
                                      uint8_t stage, int32_t chain, const int32_t* sends, const int32_t* levels,
                                      const AudioSpecialEffectDesc* effect)
{
    if (xaudioVoice || outputs->size() >= 3)
        return false;
    const int32_t count = R1_Audio_AudioSubmixVoice_c_SetChannelNum(this, channels);
    R1_Audio_AudioSubmixVoice_c_PrepareChannelMapData(this, count, sends, levels, effect);
    vf23();
    XAudioVoiceOutputEntry entries[3];
    const XAudioVoiceOutput output = {ConnectOutputs(this, outputs, entries), entries};
    return CreateXAudioVoice(this, &output, static_cast<uint8_t>(count), 6, stage, chain);
}

// 0x8223CA80
void AudioSubmixVoiceVolume_c::vf18(float volume)
{
    voiceVolume = Clamp01(volume);
}

// 0x821B5B28
void AudioSubmixVoiceVolume_c::vf19(float reverb)
{
    reverbVolume = Clamp01(reverb);
}

// 0x822351B0. A fade runs over vf2's next 0.1 seconds; the Xbox warns when there is no XAudio voice.
void AudioSubmixVoiceVolume_c::SetVariableFilter(float value, uint32_t, bool fade)
{
    if (value == filterLevel)
    {
        isFilterFading = 0;
        return;
    }
    filterFadeStart = filterLevel;
    filterFadeChange = value - filterLevel;
    filterFadeTime = 0.0f;
    if (fade)
    {
        isFilterFading = 1;
        return;
    }
    filterLevel = value;
    isFilterFading = 0;
    if (xaudioVoice)
        R1_Audio_AudioDSPManager_c_UpdateEffect(dspManager, 0, 0, value, xaudioVoice, false);
}

// 0x82272C20. The 5 words from isFilterFading as the Xbox lays them out.
void AudioSubmixVoiceVolume_c::vf22(void* out)
{
    auto* bytes = static_cast<uint8_t*>(out);
    std::memset(bytes, 0, 4);
    bytes[0] = isFilterFading;
    std::memcpy(bytes + 4, &filterLevel, 4);
    std::memcpy(bytes + 8, &filterFadeTime, 4);
    std::memcpy(bytes + 12, &filterFadeChange, 4);
    std::memcpy(bytes + 16, &filterFadeStart, 4);
}

// 0x821C0EF0. speakers's speakers to the master voice, channel for channel to other voices.
// masterMap counts the channels, not the speakers.
void AudioSubmixVoiceVolume_c::vf23()
{
    int32_t next = 0;
    for (int32_t i = 0; i < 6; ++i)
    {
        if (speakers[i].inputChannel == -1)
            continue;
        masterMapEntries[next++] = {static_cast<uint8_t>(speakers[i].inputChannel), static_cast<uint8_t>(i), speakers[i].volume};
    }
    const int32_t channels = channelCount;
    for (int32_t i = 0; i < channels; ++i)
        voiceMapEntries[i] = {static_cast<uint8_t>(i), static_cast<uint8_t>(i), 1.0f};
    masterMap = {static_cast<uint8_t>(channels), masterMapEntries};
    voiceMap = {static_cast<uint8_t>(channels), voiceMapEntries};
}

// 0x82B6A1B8
AudioSubmixVoiceMulti_c::AudioSubmixVoiceMulti_c(AudioWorkspace_c* workspace) : AudioSubmixVoice_c(workspace)
{
}

// 0x82250DC0. While a special effect runs it sets the volumes each step, otherwise when the volume changes.
// The Xbox reports XAudio refusing.
void AudioSubmixVoiceMulti_c::vf2(float)
{
    if (specialEffect && AudioSubmixVoice_UpdateOutputVolume_helper(specialEffect))
        vf7();
    else
    {
        if (voiceVolume == lastVolume)
            return;
        lastVolume = voiceVolume;
    }
    SetOutputVolumes(this, [this] {
        uint8_t i = 0;
        for (; i < masterMap.count; ++i)
        {
            masterVolumes[i].inputChannel = i;
            masterVolumes[i].volume = voiceVolume * masterMapEntries[i].volume;
        }
        masterVolumeMap = {i, masterVolumes};
        return &masterVolumeMap;
    });
}

// 0x82B6A330. The special effect fills the master voice's volumes; other voices get channel 0 at full.
void AudioSubmixVoiceMulti_c::vf7()
{
    specialEffect->CalculateSpeakerVolumes(masterVolumes);
    masterVolumeMap = {6, masterVolumes};
    voiceVolumeMap = {1, voiceVolumes};
    reverbVolumeMap = {1, reverbVolumes};
    voiceVolumes[0].inputChannel = 0;
    voiceVolumes[0].volume = 1.0f;
    reverbVolumes[0].inputChannel = 0;
    reverbVolumes[0].volume = 1.0f;
}

// 0x82B6A470. False when it has a voice or more than 2 outputs (the Xbox warns), or XAudio refuses.
bool AudioSubmixVoiceMulti_c::Create(const std::vector<AudioSubmixVoice_c*>* outputs, int32_t channels,
                                     uint8_t stage, int32_t chain, const int32_t* sends, const int32_t* levels,
                                     const AudioSpecialEffectDesc* effect)
{
    if (xaudioVoice || outputs->size() >= 3)
        return false;
    const int32_t count = R1_Audio_AudioSubmixVoice_c_SetChannelNum(this, channels);
    R1_Audio_AudioSubmixVoice_c_PrepareChannelMapData(this, count, sends, levels, effect);
    vf23();
    XAudioVoiceOutputEntry entries[3];
    const XAudioVoiceOutput output = {ConnectOutputs(this, outputs, entries), entries};
    return CreateXAudioVoice(this, &output, static_cast<uint8_t>(count), 6, stage, chain);
}

// 0x82B6A3E0
void AudioSubmixVoiceMulti_c::vf20(float volume)
{
    volume = Clamp01(volume);
    if (volume == voiceVolume)
        return;
    lastVolume = voiceVolume;
    voiceVolume = volume;
}

// 0x82B6A208. With a special effect it fills the master voice's map; else speakers's speakers do, like Volume's.
void AudioSubmixVoiceMulti_c::vf23()
{
    if (specialEffect)
    {
        specialEffect->vf3(masterMapEntries);
        masterMap = {6, masterMapEntries};
        voiceMap = {1, voiceMapEntries};
        voiceMapEntries[0] = {0, 0, 1.0f};
        return;
    }
    uint8_t next = 0;
    for (int32_t i = 0; i < 6; ++i)
    {
        if (speakers[i].inputChannel == -1)
            continue;
        masterMapEntries[next++] = {static_cast<uint8_t>(speakers[i].inputChannel), static_cast<uint8_t>(i), speakers[i].volume};
    }
    const int32_t channels = channelCount;
    for (int32_t i = 0; i < channels; ++i)
        voiceMapEntries[i] = {static_cast<uint8_t>(i), static_cast<uint8_t>(i), 1.0f};
    masterMap = {next, masterMapEntries};
    voiceMap = {static_cast<uint8_t>(channels), voiceMapEntries};
}

// 0x82266B78
AudioSubmixVoice3d_c::AudioSubmixVoice3d_c(AudioWorkspace_c* workspace) : AudioSubmixVoice_c(workspace)
{
}

// 0x822765D0 is the body of the defaulted destructor, which the deleting form 0x82B6D7F0 calls.

// 0x82224090. X3DAudio's speaker volumes for the emitter, the loudest over every listener with usesAllListeners set.
// The Xbox warns without an XAudio voice, a positive maximum distance or a non-negative radius.
void AudioSubmixVoice3d_c::vf1(const float* position, const float* velocity, const float* front, const float* top,
                               const X3DAudioCone* cone, float scale)
{
    if (!xaudioVoice || maxDistance <= 0.0f || emitterRadius < 0.0f)
        return;
    const int32_t channels = channelCount;
    X3DAudioEmitter emitter = {};
    if (front)
        std::memcpy(emitter.orientFront, front, sizeof(emitter.orientFront));
    else
        emitter.orientFront[2] = 1.0f;
    if (top)
        std::memcpy(emitter.orientTop, top, sizeof(emitter.orientTop));
    else
        emitter.orientTop[1] = 1.0f;
    if (position)
        for (int i = 0; i < 3; ++i)
            emitter.position[i] = position[i] * scale;
    if (velocity)
        for (int i = 0; i < 3; ++i)
            emitter.velocity[i] = velocity[i] * scale;
    const X3DAudioCone emitterCone = cone ? *cone : X3DAudioCone{0.0f, kTwoPi, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    emitter.cone = &emitterCone;
    emitter.channelCount = static_cast<uint32_t>(channels);
    emitter.channelRadius = emitterRadius * scale;
    emitter.channelAzimuths = channelAzimuths;
    emitter.volumeCurve = &kVolumeCurve;
    emitter.curveDistanceScaler = maxDistance * scale;
    if (emitter.curveDistanceScaler <= 0.0f)
        emitter.curveDistanceScaler = scale;

    float matrix[36] = {};
    X3DAudioDspSettings dsp = {};
    dsp.matrixCoefficients = matrix;
    dsp.srcChannelCount = static_cast<uint32_t>(channels);
    dsp.dstChannelCount = 6;
    const uint32_t flags = AudioSubmixVoice3d_GetByte1FC(system) == 1 ? 0x1001D : 0x1D;
    X3DAudioListener* listener = Class82005668_util(listenerManager, listenerId);
    X3DAudio_Calculate(system->x3dAudioHandle, listener, &emitter, flags, &dsp);
    if (system->usesAllListeners)
    {
        float other[36] = {};
        X3DAudioDspSettings otherDsp = {};
        otherDsp.matrixCoefficients = other;
        otherDsp.srcChannelCount = dsp.srcChannelCount;
        otherDsp.dstChannelCount = dsp.dstChannelCount;
        for (uint32_t n = 0; n < listenerManager->listeners.size(); ++n) // Get32_98
        {
            const int32_t id = R1_Audio_AudioSubmixVoice3d_c_Update_helper(listenerManager, n);
            if (id == listenerId)
                continue;
            listener = Class82005668_util(listenerManager, id);
            X3DAudio_Calculate(system->x3dAudioHandle, listener, &emitter, flags, &otherDsp);
            for (uint32_t i = 0; i < dsp.srcChannelCount; ++i)
            {
                for (uint32_t j = 0; j < dsp.dstChannelCount; ++j)
                {
                    const uint32_t index = i * dsp.srcChannelCount + j;
                    if (other[index] > matrix[index])
                        matrix[index] = other[index];
                }
            }
        }
    }
    reverbLevel = dsp.reverbLevel;
    directLowPass = 1.0f - dsp.lpfDirectCoefficient;
    reverbLowPass = 1.0f - dsp.lpfReverbCoefficient;
    if (fadeInDistance > 0.0f)
        vf25(&dsp, position, listener->position);
    else
        vf24(&dsp);
    SetOutputVolumes(this, [this] { return &masterVolumeMap; });
}

// 0x8225A368. False when it has a voice or more than 2 outputs (the Xbox warns), or XAudio refuses.
bool AudioSubmixVoice3d_c::Create(const std::vector<AudioSubmixVoice_c*>* outputs, int32_t channels, uint8_t stage,
                                  int32_t chain, const int32_t*, const int32_t*, const AudioSpecialEffectDesc*)
{
    if (xaudioVoice || outputs->size() >= 3)
        return false;
    const int32_t count = R1_Audio_AudioSubmixVoice_c_SetChannelNum(this, channels);
    vf23();
    XAudioVoiceOutputEntry entries[3];
    const XAudioVoiceOutput output = {ConnectOutputs(this, outputs, entries), entries};
    return CreateXAudioVoice(this, &output, static_cast<uint8_t>(count), static_cast<uint8_t>(6 * count), stage,
                             chain);
}

// 0x8223B800. Keeps the furthest distance.
void AudioSubmixVoice3d_c::vf15(float distance)
{
    if (distance > maxDistance)
        maxDistance = distance;
}

// 0x82B6D778
void AudioSubmixVoice3d_c::vf19(float value)
{
    reverbScale = Clamp01(value);
}

// 0x82B6D7C8
void AudioSubmixVoice3d_c::vf20(float volume)
{
    voiceVolume = Clamp01(volume);
}

// 0x82265938. Every channel to every speaker, silent until vf24 sets the volumes; channel for channel to other voices.
void AudioSubmixVoice3d_c::vf23()
{
    const int32_t channels = channelCount;
    for (int32_t i = 0; i < channels; ++i)
        for (int32_t j = 0; j < 6; ++j)
            masterMapEntries[i * 6 + j] = {static_cast<uint8_t>(i), static_cast<uint8_t>(j), 0.0f};
    for (int32_t i = 0; i < channels; ++i)
        voiceMapEntries[i] = {static_cast<uint8_t>(i), static_cast<uint8_t>(i), 1.0f};
    masterMap = {static_cast<uint8_t>(6 * channels), masterMapEntries};
    voiceMap = {static_cast<uint8_t>(channels), voiceMapEntries};
}

// 0x82244E30. X3DAudio's matrix at the volume to the master voice, full to other voices, the reverb level to reverbs.
void AudioSubmixVoice3d_c::vf24(const X3DAudioDspSettings* settings)
{
    const int32_t channels = channelCount;
    const float share = ChannelShare(channels);
    masterVolumeMap = {static_cast<uint8_t>(6 * channels), masterVolumes};
    for (int32_t i = 0; i < channels; ++i)
    {
        for (int32_t j = 0; j < 6; ++j)
        {
            masterVolumes[i * 6 + j].inputChannel = static_cast<uint8_t>(i * 6 + j);
            masterVolumes[i * 6 + j].volume = settings->matrixCoefficients[j * channels + i] * voiceVolume * share;
        }
    }
    voiceVolumeMap = {static_cast<uint8_t>(channels), voiceVolumes};
    reverbVolumeMap = {static_cast<uint8_t>(channels), reverbVolumes};
    for (int32_t i = 0; i < channels; ++i)
    {
        voiceVolumes[i].inputChannel = static_cast<uint8_t>(i);
        voiceVolumes[i].volume = 1.0f;
        reverbVolumes[i].inputChannel = static_cast<uint8_t>(i);
        reverbVolumes[i].volume = reverbLevel * reverbScale;
    }
}

// 0x821EFFC0. Like vf24, but from fadeInDistance to 10 further (or maxDistance) X3DAudio's matrix fades in from
// kNearSpeakerVolumes.
void AudioSubmixVoice3d_c::vf25(const X3DAudioDspSettings* settings, const float* position, const float* listener)
{
    const int32_t channels = channelCount;
    const float share = ChannelShare(channels);
    const float distance = Distance(position, listener); // Math_Sqrt_wrapper
    float end = fadeInDistance + 10.0f;
    if (end > maxDistance && maxDistance > fadeInDistance)
        end = maxDistance;
    float t;
    if (distance < fadeInDistance)
        t = 0.0f;
    else if (distance <= end)
        t = (distance - fadeInDistance) / (end - fadeInDistance);
    else
        t = 1.0f;
    for (int32_t i = 0; i < channels; ++i)
    {
        for (int32_t j = 0; j < 6; ++j)
        {
            const float near = kNearSpeakerVolumes[j];
            masterVolumes[i * 6 + j].inputChannel = static_cast<uint8_t>(i * 6 + j);
            masterVolumes[i * 6 + j].volume =
                ((settings->matrixCoefficients[j * channels + i] - near) * t + near) * voiceVolume * share;
        }
    }
    masterVolumeMap = {static_cast<uint8_t>(6 * channels), masterVolumes};
    voiceVolumeMap = {static_cast<uint8_t>(channels), voiceVolumes};
    reverbVolumeMap = {static_cast<uint8_t>(channels), reverbVolumes};
    for (int32_t i = 0; i < channels; ++i)
    {
        voiceVolumes[i].inputChannel = static_cast<uint8_t>(i);
        voiceVolumes[i].volume = 1.0f;
        reverbVolumes[i].inputChannel = static_cast<uint8_t>(i);
        reverbVolumes[i].volume = reverbLevel * reverbScale;
    }
}

// 0x82203260. The listener's X3DAudio listener; null when unknown.
X3DAudioListener* Class82005668_util(AudioListenerManager_c* manager, int32_t listener)
{
    AudioListener* found = Class8200383C_MapFind(manager, listener);
    return found ? &found->x3dListener : nullptr; // Object_GetPtr10
}

// 0x8223A5D0. The id of the manager's listener at that place.
int32_t R1_Audio_AudioSubmixVoice3d_c_Update_helper(const AudioListenerManager_c* manager, uint32_t index)
{
    auto it = manager->listeners.begin();
    std::advance(it, index);
    return it->first;
}

// 0x821CCD98. Takes an entry in the submix voice manager's queue.
AudioCluster_c::AudioCluster_c(AudioWorkspace_c* workspace)
    : AudioSubmixVoice3d_c(workspace), position{}, positionSum{}, workspaceId(static_cast<int32_t>(workspace->id)),
      velocity{}, front{0.0f, 0.0f, 1.0f}, top{0.0f, 1.0f, 0.0f},
      cone{0.0f, kTwoPi, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f}
{
    occlusionQuery = R1_Audio_AudioSubmixVoiceManager_c_CreateCluster_helper_821B4AD0(workspace->voiceManager);
}

// 0x821B34E8. Gives its queue entry back.
AudioCluster_c::~AudioCluster_c()
{
    Vector3_Zero_wrapper_wrapper(workspace->voiceManager, &occlusionQuery);
}

// 0x82207C68. Positions the cluster at its sounds' average and eases its entry's occlusion.
// The Xbox can print the occlusion.
void AudioCluster_c::vf2(float frameTime)
{
    if (!soundCount || listenerId == -1 || !listenerManager->vf8(listenerId))
        return;
    R1_Audio_AudioCluster_c_Update_helper(this);
    AudioOcclusionQuery* entry = occlusionQuery;
    std::memcpy(entry->listenerPosition, listenerManager->vf5(listenerId), sizeof(entry->listenerPosition));
    const float x = position[0] - entry->listenerPosition[0];
    const float y = position[1] - entry->listenerPosition[1];
    const float z = position[2] - entry->listenerPosition[2];
    mergeDistanceSq = (x * x + y * y + z * z) * 0.0064f; // Vector3_DistanceSq
    const float scale = workspaceId == -1 ? system->Object_GetFloat3C() : workspace->distanceScalar; // GetF32_60
    AudioSubmixVoice3d_c::vf1(position, velocity, front, top, &cone, scale);
    std::memcpy(entry->clusterPosition, position, sizeof(entry->clusterPosition));
    entry->hasPositions = 1;
    const float share = Frame_ShareOver(0.04f, frameTime);
    entry->occlusion = (entry->targetOcclusion - entry->occlusion) * share + entry->occlusion;
    currentOcclusion = entry->occlusion;
    unk6D0 = entry->unk2C;
    entry->volume = (entry->targetVolume - entry->volume) * share + entry->volume;
    occlusionVolume = entry->volume;
    float occlusion = currentOcclusion;
    if (occlusion <= directLowPass)
        occlusion = directLowPass;
    filterLevel = occlusion >= 1.0f ? 1.0f : occlusion;
}

// 0x821EBE70. The 5 words from isFilterFading.
void AudioCluster_c::vf22(void* out)
{
    auto* bytes = static_cast<uint8_t*>(out);
    std::memcpy(bytes, &isFilterFading, 4);
    std::memcpy(bytes + 4, &filterLevel, 4);
    std::memcpy(bytes + 8, &filterFadeTime, 4);
    std::memcpy(bytes + 12, &filterFadeChange, 4);
    std::memcpy(bytes + 16, &filterFadeStart, 4);
}

// 0x82207170. The position is the average of positionSum; the velocity is the move times the frame time,
// at least 1/30 of a second.
void R1_Audio_AudioCluster_c_Update_helper(AudioCluster_c* cluster)
{
    float previous[3];
    std::memcpy(previous, cluster->position, sizeof(previous));
    if (cluster->soundCount <= 1)
        std::memcpy(cluster->position, cluster->positionSum, sizeof(cluster->position));
    else
    {
        const float scale = 1.0f / static_cast<float>(cluster->soundCount);
        for (int i = 0; i < 3; ++i)
            cluster->position[i] = cluster->positionSum[i] * scale; // Vector3_Scale
    }
    float frameTime = R1_Audio_util_822223F0(R1_Audio_util_82222610());
    if (frameTime <= 0.033333335f)
        frameTime = 0.033333335f;
    for (int i = 0; i < 3; ++i)
        cluster->velocity[i] = (cluster->position[i] - previous[i]) * frameTime; // Vector3_Subtract, Vector3_Scale
}

// 0x8225CE78. The Xbox reports running out of memory.
AudioOcclusionQuery* R1_Audio_AudioSubmixVoiceManager_c_AllocCluster(AudioOcclusionQueue* queue)
{
    void* memory = R1_Audio_Alloc(sizeof(AudioOcclusionQuery)); // 0x50 bytes on the Xbox
    if (!memory)
    {
        R1_Audio_OutOfMemory(R1_Audio_util_82222610(), nullptr);
        return nullptr;
    }
    AudioOcclusionQuery* entry = new (memory) AudioOcclusionQuery();
    queue->queries.push_back(entry);
    ++queue->unk10;
    return entry;
}

// 0x82271CB8. Flags the entry for Class82003DF8_shared to delete.
void Vector3_Zero_wrapper(AudioOcclusionQueue* queue, AudioOcclusionQuery** entry)
{
    if (AudioOcclusionQuery* item = *entry)
    {
        item->hasPositions = 0;
        item->isReleased = 1;
        std::memset(item->clusterPosition, 0, sizeof(item->clusterPosition));
        std::memset(item->listenerPosition, 0, sizeof(item->listenerPosition));
    }
    *entry = nullptr;
    --queue->unk10;
}

// 0x821B4AD0
AudioOcclusionQuery* R1_Audio_AudioSubmixVoiceManager_c_CreateCluster_helper_821B4AD0(AudioSubmixVoiceManager_c* manager)
{
    return R1_Audio_AudioSubmixVoiceManager_c_AllocCluster(&manager->occlusionQueue);
}

// 0x821B27A0
void Vector3_Zero_wrapper_wrapper(AudioSubmixVoiceManager_c* manager, AudioOcclusionQuery** entry)
{
    Vector3_Zero_wrapper(&manager->occlusionQueue, entry);
}

// 0x82B6BCB0
AudioSubmixVoiceReverb_c::AudioSubmixVoiceReverb_c(AudioWorkspace_c* workspace) : AudioSubmixVoice_c(workspace)
{
}

// 0x82B6BE98. Releases its three XAudio voices before the base does.
AudioSubmixVoiceReverb_c::~AudioSubmixVoiceReverb_c()
{
    for (IXAudioSubmixVoice** voice : {&xaudioVoice, &firstReverb, &secondReverb})
    {
        if (*voice)
        {
            Common_util_821DFD90(*voice);
            *voice = nullptr;
        }
    }
}

// 0x821CAAB8. Steps a crossfade between the two reverbs, then hands XAudio the volumes; a preset that came
// during a fade starts once it ends. The Xbox can print the level and reports XAudio refusing.
void AudioSubmixVoiceReverb_c::vf2(float)
{
    if (!xaudioVoice)
        return;
    if (lastLevel == reverbLevel && !isFading && !hasPendingPreset)
        return;
    if (isFading)
    {
        if (secondShare > 1.0f)
        {
            firstShare = 0.0f;
            isFading = 0;
            secondShare = 1.0f;
        }
        else if (firstShare > 1.0f)
        {
            firstShare = 1.0f;
            isFading = 0;
            secondShare = 0.0f;
        }
        else if (fadeStep > 0.0f)
        {
            firstShare = firstShare > 0.0f ? firstShare - fadeStep * 2.0f : 0.0f;
            secondShare = fadeStep + secondShare;
        }
        else
        {
            firstShare -= fadeStep;
            secondShare = secondShare > 0.0f ? fadeStep * 2.0f + secondShare : 0.0f;
        }
    }
    vf7();
    XAudioVoiceOutputVolumeEntry entries[2] = {{0, &firstVolumeMap}, {1, &secondVolumeMap}};
    const XAudioVoiceOutputVolume volume = {2, entries};
    R1_Audio_util_82224038(xaudioVoice, &volume);
    if (hasPendingPreset && !isFading)
    {
        const int32_t reverb = preset;
        hasPendingPreset = 0;
        preset = 40;
        vf13(reverb);
    }
    lastLevel = reverbLevel;
}

// 0x82B6BE38. Each reverb's share of the level, on all six channels.
void AudioSubmixVoiceReverb_c::vf7()
{
    secondVolumeMap = {6, secondVolumes};
    firstVolumeMap = {6, firstVolumes};
    for (int32_t i = 0; i < 6; ++i)
    {
        firstVolumes[i].inputChannel = static_cast<uint8_t>(i);
        firstVolumes[i].volume = firstShare * reverbLevel;
        secondVolumes[i].inputChannel = static_cast<uint8_t>(i);
        secondVolumes[i].volume = secondShare * reverbLevel;
    }
}

// 0x82B6BF70. Makes the two reverbs (stage + 1) on the outputs, then its own voice feeding both.
// False when it has a voice or more than 2 outputs (the Xbox warns), or XAudio refuses a reverb.
bool AudioSubmixVoiceReverb_c::Create(const std::vector<AudioSubmixVoice_c*>* outputs, uint8_t stage)
{
    if (xaudioVoice || outputs->size() >= 3)
        return false;
    R1_Audio_AudioSubmixVoice_c_SetChannelNum(this, 1);
    vf23();
    XAudioVoiceOutputEntry entries[3];
    const XAudioVoiceOutput output = {ConnectOutputs(this, outputs, entries), entries};
    XAudioSubmixVoiceInit init;
    init.channelCount = 1;
    init.maxOutputs = output.count;
    init.maxMapEntries = 6;
    init.stage = static_cast<uint8_t>(stage + 1);
    init.effectChain = R1_Audio_AudioSubmixVoiceReverb_c_Create_helper(dspManager);
    init.output = &output;
    if (R1_Audio_util_821D1AE0(&init, &firstReverb) < 0 || R1_Audio_util_821D1AE0(&init, &secondReverb) < 0)
        return false;

    XAudioEffectParam param;
    param.value[0] = 1.0f;
    param.value[1] = 0.0f;
    AudioDSP_LockedVf8(firstReverb, kReverbEffectIndex, 2, 1, &param);
    AudioDSP_LockedVf8(secondReverb, kReverbEffectIndex, 2, 1, &param);
    param.data = {const_cast<AudioReverbSettings*>(R1_Audio_AudioDSPManager_c_GetReverbParams(dspManager, 0)),
                  sizeof(AudioReverbSettings)};
    AudioDSP_LockedVf8(firstReverb, kReverbEffectIndex, 1, 3, &param);
    AudioDSP_LockedVf8(secondReverb, kReverbEffectIndex, 1, 3, &param);

    XAudioVoiceOutputEntry reverbs[2] = {{firstReverb, &firstMap}, {secondReverb, &secondMap}};
    const XAudioVoiceOutput reverbOutput = {2, reverbs};
    init.maxOutputs = 2;
    init.stage = stage;
    init.effectChain = nullptr;
    init.output = &reverbOutput;
    R1_Audio_util_821D1AE0(&init, &xaudioVoice);
    return true;
}

// 0x821BEA10. Fades to the preset through whichever reverb is quieter; one asked for during a fade waits for it.
void AudioSubmixVoiceReverb_c::vf13(int32_t reverb)
{
    if (reverb == preset)
        return;
    if (isFading)
    {
        preset = reverb;
        hasPendingPreset = reverb != targetPreset;
        return;
    }
    preset = reverb;
    targetPreset = reverb;
    isFading = 1;
    XAudioEffectParam param;
    param.data = {const_cast<AudioReverbSettings*>(R1_Audio_AudioDSPManager_c_GetReverbParams(dspManager, reverb)),
                  sizeof(AudioReverbSettings)};
    if (firstShare <= secondShare)
    {
        AudioDSP_LockedVf8(firstReverb, kReverbEffectIndex, 1, 3, &param);
        fadeStep = -1.0f / (1.0f / R1_Audio_util_822223F0(system));
    }
    else
    {
        AudioDSP_LockedVf8(secondReverb, kReverbEffectIndex, 1, 3, &param);
        fadeStep = 1.0f / (1.0f / R1_Audio_util_822223F0(system));
    }
}

// 0x821BEB10
void AudioSubmixVoiceReverb_c::vf18(float level)
{
    reverbLevel = Clamp01(level);
}

// 0x82B6BD30. Channel for channel except the centre, at each reverb's share on its map.
void AudioSubmixVoiceReverb_c::vf23()
{
    for (int32_t i = 0; i < 6; ++i)
    {
        const uint8_t channel = static_cast<uint8_t>(i);
        masterMapEntries[i].inputChannel = channel;
        masterMapEntries[i].outputChannel = channel;
        voiceMapEntries[i].inputChannel = channel;
        voiceMapEntries[i].outputChannel = channel;
        firstMapEntries[i].inputChannel = channel;
        firstMapEntries[i].outputChannel = channel;
        secondMapEntries[i].inputChannel = channel;
        secondMapEntries[i].outputChannel = channel;
        if (i == 2)
        {
            masterMapEntries[i].volume = 0.0f;
            voiceMapEntries[i].volume = 0.0f;
            firstMapEntries[i].volume = 0.0f;
            secondMapEntries[i].volume = 0.0f;
        }
        else
        {
            masterMapEntries[i].volume = 1.0f;
            voiceMapEntries[i].volume = 1.0f;
            firstMapEntries[i].volume = firstShare;
            secondMapEntries[i].volume = secondShare;
        }
    }
    masterMap = {6, masterMapEntries};
    voiceMap = {6, voiceMapEntries};
    firstMap = {6, firstMapEntries};
    secondMap = {6, secondMapEntries};
}

// 0x822223F0. The frame time the game's callback gives, or 0 without one.
float R1_Audio_util_822223F0(AudioSystem_c* system)
{
    if (!system->getFrame)
        return 0.0f;
    AudioFrameInfo info;
    system->getFrame(&info);
    return info.frameTime;
}
