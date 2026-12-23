#include "audio/mixer.h"

#include <algorithm>
#include <cstring>
#include <new>

using audio::MixerLock;
using audio::VoiceType;

namespace audio
{
namespace
{
constexpr std::align_val_t kEffectAlignment{16};
} // namespace

EffectAllocator::~EffectAllocator()
{
    for (void* const block : blocks)
        ::operator delete(block, kEffectAlignment);
}

void* EffectAllocator::vf5(uint32_t size)
{
    void* const block = ::operator new(size, kEffectAlignment, std::nothrow);
    if (!block)
        return nullptr;
    std::memset(block, 0, size);
    blocks.push_back(block);
    return block;
}

EffectChain::~EffectChain()
{
    for (const Slot& slot : slots)
        slot.effect->Release();
}

uint32_t EffectChain::GetTail() const
{
    uint32_t tail = 0;
    for (const Slot& slot : slots)
    {
        XAudioEffectInfo info = {};
        slot.effect->GetInfo(&info);
        tail = std::max<uint32_t>(tail, info.tailFrames);
    }
    return tail;
}

int32_t EffectChain::Add(const XAudioEffectTableEntry& entry, const XAudioEffectInit& init)
{
    void* created = nullptr;
    const int32_t result = entry.create(reinterpret_cast<const XAudioEffectCreateInfo*>(&init), &allocator, &created);
    if (result < 0)
        return result;
    if (!created) // the game's effects say so this way
        return kOutOfMemory;
    auto* const effect = static_cast<XAudioEffect*>(created);
    XAudioEffectInfo info = {};
    effect->GetInfo(&info);
    slots.push_back({effect, info.flags, true});
    if ((info.flags & kEffectToOutput) == kEffectToOutput && !output)
        output = std::make_unique<float[]>(size_t{kMaxChannels} * kFrameSamples);
    return kOk;
}

void EffectChain::Run(float* samples, uint32_t* channels)
{
    for (const Slot& slot : slots)
    {
        if (!slot.enabled)
            continue;
        XAudioEffectBuffer frame = {};
        frame.channelCount = static_cast<uint8_t>(*channels);
        frame.samples = samples;
        if ((slot.flags & kEffectToOutput) == kEffectToOutput)
        {
            XAudioEffectBuffer result = {};
            result.samples = output.get();
            if (static_cast<XAudioOutputEffect*>(slot.effect)->ProcessTo(frame, &result) < 0)
                continue;
            *channels = std::min<uint32_t>(result.channelCount, kMaxChannels);
            std::memcpy(samples, result.samples, size_t{*channels} * kFrameSamples * sizeof(float));
        }
        else if (slot.flags & kEffectInPlace)
        {
            slot.effect->Process(&frame);
        }
    }
}

void OutputMatrix::Add(uint32_t source, uint32_t destination, float volume)
{
    entries.push_back({static_cast<uint8_t>(source), static_cast<uint8_t>(destination), volume, volume});
    usedChannels = std::min(std::max(usedChannels, destination + 1), kMaxChannels);
}

int32_t OutputMatrix::SetMap(const XAudioChannelMap& map, uint32_t maxEntries)
{
    if (map.count > maxEntries)
        return kInvalidArg;
    entries.clear();
    usedChannels = 0;
    for (uint32_t i = 0; i < map.count; ++i)
        Add(map.entries[i].inputChannel, map.entries[i].outputChannel, map.entries[i].volume);
    return kOk;
}

void OutputMatrix::SetDefaultMap(uint32_t sourceChannels, uint32_t destinationChannels)
{
    entries.clear();
    usedChannels = 0;
    if (sourceChannels == destinationChannels || destinationChannels == 1)
    {
        for (uint32_t i = 0; i < sourceChannels; ++i)
            Add(i, destinationChannels == 1 ? 0 : i, 1.0f);
        return;
    }
    const bool even = destinationChannels == 2 || destinationChannels == 4 || destinationChannels == 6;
    if (sourceChannels == 1 && even)
    {
        Add(0, 0, 1.0f);
        Add(0, 1, 1.0f);
    }
    else if (sourceChannels == 2 && even)
    {
        Add(0, 0, 1.0f);
        Add(1, 1, 1.0f);
    }
    else if (sourceChannels == 4 && destinationChannels == 6)
    {
        Add(0, 0, 1.0f);
        Add(1, 1, 1.0f);
        Add(2, 4, 1.0f);
        Add(3, 5, 1.0f);
    }
}

// A bad index leaves the volumes before it changed, as on the Xbox.
int32_t OutputMatrix::SetVolumes(const XAudioChannelMap& map, bool now)
{
    for (uint32_t i = 0; i < map.count; ++i)
    {
        const XAudioChannelMapEntry& volume = map.entries[i];
        if (volume.inputChannel >= entries.size())
            return kInvalidArg;
        Entry& entry = entries[volume.inputChannel];
        entry.target = volume.volume;
        if (now)
            entry.current = volume.volume;
    }
    return kOk;
}

void OutputMatrix::Process(const float* source, uint32_t sourceChannels, float* destination,
                           uint32_t destinationChannels)
{
    if (entries.empty())
    {
        const size_t count = size_t{std::min(sourceChannels, destinationChannels)} * kFrameSamples;
        for (size_t i = 0; i < count; ++i)
            destination[i] += source[i];
        return;
    }
    for (Entry& entry : entries)
    {
        const float start = entry.current;
        const float step = (entry.target - start) / static_cast<float>(kFrameSamples);
        entry.current = entry.target;
        if (entry.source >= sourceChannels || entry.destination >= destinationChannels)
            continue;
        const float* const from = source + size_t{entry.source} * kFrameSamples;
        float* const to = destination + size_t{entry.destination} * kFrameSamples;
        for (uint32_t i = 0; i < kFrameSamples; ++i)
            to[i] += from[i] * (start + step * static_cast<float>(i));
    }
}
} // namespace audio

IXAudioSubmixVoice::IXAudioSubmixVoice(VoiceType voiceType, uint32_t channels)
    : type(voiceType), channelCount(channels), bufferChannels(channels)
{
}

IXAudioSubmixVoice::~IXAudioSubmixVoice() = default;

uint32_t IXAudioSubmixVoice::AddRef()
{
    MixerLock lock;
    return ++references;
}

uint32_t IXAudioSubmixVoice::Release()
{
    MixerLock lock;
    const uint32_t left = --references;
    if (left == 0)
    {
        Close();
        if (!mixing) // else the mixer deletes it
            delete this;
    }
    return left;
}

void IXAudioSubmixVoice::Close()
{
    Stop(audio::kStopNow);
    std::vector<Output> dropped = std::move(outputs);
    outputs.clear();
    DropOutputs(&dropped, false);
    AudioEngine::Get().Remove(this);
}

int32_t IXAudioSubmixVoice::GetEffectState(uint32_t effect, uint8_t* enabled)
{
    MixerLock lock;
    if (!effects || effect >= effects->GetCount())
        return audio::kInvalidArg;
    *enabled = effects->IsEnabled(effect) ? 1 : 0;
    return audio::kOk;
}

int32_t IXAudioSubmixVoice::SetEffectState(uint32_t effect, bool enable)
{
    MixerLock lock;
    if (!effects || effect >= effects->GetCount())
        return audio::kInvalidArg;
    effects->SetEnabled(effect, enable);
    return audio::kOk;
}

int32_t IXAudioSubmixVoice::GetEffectParam(uint32_t effect, uint32_t param, uint32_t paramType,
                                           XAudioEffectParam* value)
{
    MixerLock lock;
    if (!effects || effect >= effects->GetCount())
        return audio::kInvalidArg;
    return effects->GetEffect(effect)->GetParam(static_cast<uint8_t>(param), paramType, value);
}

int32_t IXAudioSubmixVoice::SetEffectParam(uint32_t effect, uint32_t param, uint32_t paramType,
                                           const XAudioEffectParam* value)
{
    MixerLock lock;
    if (!effects || effect >= effects->GetCount())
        return audio::kInvalidArg;
    return effects->GetEffect(effect)->SetParam(static_cast<uint8_t>(param), paramType,
                                                reinterpret_cast<const float*>(value));
}

int32_t IXAudioSubmixVoice::SetVoiceOutput(const XAudioVoiceOutput* output)
{
    if (type == VoiceType::Mastering)
        return audio::kNotImplemented;
    MixerLock lock;
    return ReplaceOutputs(output);
}

int32_t IXAudioSubmixVoice::ReplaceOutputs(const XAudioVoiceOutput* output)
{
    const uint32_t count = output ? output->count : 1;
    if (count > maxOutputs)
        return audio::kInvalidArg;
    std::vector<Output> added(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        Output& entry = added[i];
        const XAudioChannelMap* const map = output ? output->entries[i].map : nullptr;
        entry.voice = output ? output->entries[i].voice : nullptr;
        if (!entry.voice)
            entry.voice = AudioEngine::Get().GetMasteringVoice();
        entry.matrix = std::make_unique<audio::OutputMatrix>();
        if (!map)
            entry.matrix->SetDefaultMap(channelCount, entry.voice->channelCount);
        else if (entry.matrix->SetMap(*map, maxMapEntries) < 0)
            return audio::kInvalidArg;
    }
    // The new ones first, so that a voice that's in both doesn't stop in between.
    for (const Output& entry : added)
    {
        entry.voice->AddRef();
        if (IsActive())
        {
            ++entry.voice->activations;
            entry.voice->Start();
        }
    }
    outputs.swap(added);
    DropOutputs(&added, IsActive());
    return audio::kOk;
}

void IXAudioSubmixVoice::DropOutputs(std::vector<Output>* dropped, bool active)
{
    for (const Output& entry : *dropped)
    {
        if (active && --entry.voice->activations == 0)
            entry.voice->Stop(0);
        entry.voice->Release();
    }
    dropped->clear();
}

int32_t IXAudioSubmixVoice::SetVoiceOutputVolume(const XAudioVoiceOutputVolume* volume)
{
    if (type == VoiceType::Mastering)
        return audio::kNotImplemented;
    MixerLock lock;
    for (uint32_t i = 0; i < volume->count; ++i)
    {
        const XAudioVoiceOutputVolumeEntry& entry = volume->entries[i];
        if (entry.index >= outputs.size() || !entry.map)
            return audio::kInvalidArg;
        const int32_t result = outputs[entry.index].matrix->SetVolumes(*entry.map, !IsActive());
        if (result < 0)
            return result;
    }
    return audio::kOk;
}

uint8_t IXAudioSubmixVoice::GetVoiceState()
{
    MixerLock lock;
    return flags;
}

int32_t IXAudioSubmixVoice::Start()
{
    if (type == VoiceType::Mastering) // always runs
        return audio::kOk;
    MixerLock lock;
    if (IsActive())
        flags = static_cast<uint8_t>(flags & ~audio::kVoiceStopping);
    else
        Activate();
    return audio::kOk;
}

int32_t IXAudioSubmixVoice::Stop(uint32_t stopFlags)
{
    if (type == VoiceType::Mastering)
        return audio::kOk;
    MixerLock lock;
    if (!IsActive())
        return audio::kOk;
    if (stopFlags & audio::kStopNow)
    {
        Deactivate();
        return audio::kOk;
    }
    flags |= audio::kVoiceStopping;
    tail = effects ? effects->GetTail() : 0;
    return audio::kOk;
}

void IXAudioSubmixVoice::Activate()
{
    flags = audio::kVoicePlaying;
    for (const Output& entry : outputs)
    {
        ++entry.voice->activations;
        entry.voice->Start();
    }
}

void IXAudioSubmixVoice::Deactivate()
{
    flags = 0;
    for (const Output& entry : outputs)
    {
        if (--entry.voice->activations == 0)
            entry.voice->Stop(0);
    }
}

bool IXAudioSubmixVoice::RunTail()
{
    if (!(flags & audio::kVoiceStopping))
        return true;
    if (tail > 0)
    {
        --tail;
        return true;
    }
    Stop(audio::kStopNow);
    return false;
}

void IXAudioSubmixVoice::ClearBuffer()
{
    bufferChannels = channelCount;
    std::memset(buffer, 0, sizeof(buffer));
}

void IXAudioSubmixVoice::RunVoice()
{
    if (effects)
        effects->Run(buffer, &bufferChannels);
    for (const Output& entry : outputs)
    {
        IXAudioSubmixVoice& to = *entry.voice;
        if (to.type != VoiceType::Mastering && !to.IsActive()) // it would keep what it's given until its next start
            continue;
        to.bufferChannels = std::max(to.bufferChannels, entry.matrix->GetDestinationChannels());
        entry.matrix->Process(buffer, bufferChannels, to.buffer, to.bufferChannels);
    }
}

void IXAudioSubmixVoice::ProcessFrame()
{
    if (RunTail())
    {
        RunVoice();
        ++AudioEngine::Get().GetFrameCounts().submix;
    }
    ClearBuffer();
}

// 0x82234910
int32_t AudioDSP_LockedVf5(IXAudioSubmixVoice* voice, uint32_t effect, uint8_t* enabled)
{
    return voice->GetEffectState(effect, enabled);
}

// 0x821C2C80
int32_t AudioDSP_SetLocked(IXAudioSubmixVoice* voice, uint32_t effect, bool enable)
{
    return voice->SetEffectState(effect, enable);
}

// 0x821F3CD0
int32_t AudioDSP_LockedVf7(IXAudioSubmixVoice* voice, uint32_t effect, uint32_t param, uint32_t type,
                           XAudioEffectParam* value)
{
    return voice->GetEffectParam(effect, param, type, value);
}

// 0x821F3D40
int32_t AudioDSP_LockedVf8(IXAudioSubmixVoice* voice, uint32_t effect, uint32_t param, uint32_t type,
                           const XAudioEffectParam* value)
{
    return voice->SetEffectParam(effect, param, type, value);
}

// 0x821DFD90
int32_t Common_util_821DFD90(IXAudioSubmixVoice* voice)
{
    return static_cast<int32_t>(voice->Release());
}

// 0x82224038
int32_t R1_Audio_util_82224038(IXAudioSubmixVoice* voice, const XAudioVoiceOutputVolume* volume)
{
    return voice->SetVoiceOutputVolume(volume);
}

// 0x821D5590
int32_t R1_Audio_util_821D5590(IXAudioSubmixVoice* voice, uint8_t* state)
{
    *state = voice->GetVoiceState();
    return audio::kOk;
}

// 0x8264E7B0. The context of an effect's Process is the frame's buffer.
int32_t Common_util_8264E7B0(void* context, XAudioEffectBuffer* buffer)
{
    *buffer = *static_cast<const XAudioEffectBuffer*>(context);
    return audio::kOk;
}
