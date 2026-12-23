#include "audio/mixer.h"
#include "platform/platform.h"

#include <algorithm>
#include <cstring>

using audio::kFrameSamples;
using audio::kMaxChannels;
using audio::MixerLock;
using audio::VoiceType;

namespace
{
constexpr uint32_t kAnyStage = 0xFFFFFFFF;
constexpr uint32_t kFirstRegisteredEffect = 0x80;
constexpr uint32_t kMaxEffects = 0x100;
} // namespace

// Never destroyed: the output's thread can still run while the program exits.
AudioEngine& AudioEngine::Get()
{
    static AudioEngine& engine = *new AudioEngine;
    return engine;
}

void AudioEngine::Lock()
{
    lock.lock();
    lockOwner = platform::CurrentThreadId();
    ++lockDepth;
}

bool AudioEngine::TryLock()
{
    if (!lock.try_lock())
        return false;
    lockOwner = platform::CurrentThreadId();
    ++lockDepth;
    return true;
}

bool AudioEngine::Unlock()
{
    if (lockOwner != platform::CurrentThreadId())
        return false;
    if (--lockDepth == 0)
        lockOwner = 0;
    lock.unlock();
    return true;
}

void AudioEngine::MakeMasteringVoice()
{
    if (!mastering)
        mastering = new IXAudioSubmixVoice(VoiceType::Mastering, kMaxChannels);
}

bool AudioEngine::StartOutput()
{
    return output.IsRunning() || output.Start([](float* samples) { Get().Mix(samples); });
}

void AudioEngine::StopUnusedOutput()
{
    {
        MixerLock hold;
        if (users || pcmVoices)
            return;
    }
    output.Stop();
}

int32_t AudioEngine::Initialize(const XAudioEngineInit* init)
{
    const std::lock_guard setup(setupLock);
    {
        MixerLock hold;
        if (users)
        {
            ++users;
            return audio::kOk;
        }
        MakeMasteringVoice();
        if (init->effects && init->effects->entries)
            effectTable.assign(init->effects->entries, init->effects->entries + init->effects->count);
        std::unique_ptr<audio::EffectChain> effects;
        const int32_t result =
            CreateEffects(init->masteringVoice ? init->masteringVoice->effectChain : nullptr, &effects);
        if (result < 0)
        {
            effectTable.clear();
            return result;
        }
        mastering->effects = std::move(effects);
        users = 1;
    }
    if (StartOutput())
        return audio::kOk;
    MixerLock hold;
    users = 0;
    mastering->effects.reset();
    effectTable.clear();
    return audio::kFail;
}

void AudioEngine::Shutdown()
{
    const std::lock_guard setup(setupLock);
    {
        MixerLock hold;
        if (!users || --users)
            return;
        mastering->effects.reset();
        effectTable.clear();
    }
    StopUnusedOutput();
}

int32_t AudioEngine::AddPcmVoice()
{
    const std::lock_guard setup(setupLock);
    {
        MixerLock hold;
        MakeMasteringVoice();
        ++pcmVoices;
    }
    if (StartOutput())
        return audio::kOk;
    MixerLock hold;
    --pcmVoices;
    return audio::kFail;
}

void AudioEngine::RemovePcmVoice()
{
    const std::lock_guard setup(setupLock);
    {
        MixerLock hold;
        --pcmVoices;
    }
    StopUnusedOutput();
}

int32_t AudioEngine::CreateSubmixVoice(const XAudioSubmixVoiceInit& init, IXAudioSubmixVoice** voice)
{
    *voice = nullptr;
    if (!IsInitialized())
        return audio::kFail;
    if (init.channelCount == 0 || init.channelCount > kMaxChannels)
        return audio::kInvalidArg;
    auto* const created = new IXAudioSubmixVoice(VoiceType::Submix, init.channelCount);
    created->stage = init.stage;
    created->maxOutputs = init.maxOutputs ? init.maxOutputs : uint8_t{1};
    created->maxMapEntries = init.maxMapEntries ? init.maxMapEntries : uint8_t{6};
    const int32_t result = SetUpVoice(created, init.effectChain, init.output);
    if (result < 0)
    {
        created->Release();
        return result;
    }
    submixes.push_back(created);
    *voice = created;
    return audio::kOk;
}

int32_t AudioEngine::CreateSourceVoice(const audio::SourceVoiceInit& init, audio::SourceVoice** voice)
{
    *voice = nullptr;
    if (!mastering)
        return audio::kFail;
    if (init.format.channels == 0 || init.format.channels > kMaxChannels || init.format.rate == 0)
        return audio::kInvalidArg;
    auto* const created = new audio::SourceVoice(init);
    created->maxOutputs = init.maxOutputs ? init.maxOutputs : uint8_t{1};
    created->maxMapEntries = init.maxMapEntries ? init.maxMapEntries : uint8_t{6};
    const int32_t result = SetUpVoice(created, init.effectChain, init.output);
    if (result < 0)
    {
        created->Release();
        return result;
    }
    sources.push_back(created);
    *voice = created;
    return audio::kOk;
}

int32_t AudioEngine::SetUpVoice(IXAudioSubmixVoice* voice, const XAudioVoiceEffectChain* chain,
                                const XAudioVoiceOutput* voiceOutput)
{
    const int32_t result = CreateEffects(chain, &voice->effects);
    return result < 0 ? result : voice->ReplaceOutputs(voiceOutput);
}

void AudioEngine::Remove(const IXAudioSubmixVoice* voice)
{
    std::erase(voice->type == VoiceType::Source ? sources : submixes, voice);
}

const XAudioEffectTableEntry* AudioEngine::FindEffect(uint32_t id) const
{
    const auto found = std::find_if(effectTable.begin(), effectTable.end(),
                                    [id](const XAudioEffectTableEntry& entry) { return entry.effectId == id; });
    return found != effectTable.end() ? &*found : nullptr;
}

int32_t AudioEngine::CreateEffects(const XAudioVoiceEffectChain* chain,
                                   std::unique_ptr<audio::EffectChain>* effects) const
{
    effects->reset();
    if (!chain || chain->effectCount == 0)
        return audio::kOk;
    auto created = std::make_unique<audio::EffectChain>();
    for (uint32_t i = 0; i < chain->effectCount; ++i)
    {
        const XAudioEffectInit& init = *chain->effectInit[i];
        const XAudioEffectTableEntry* const entry = FindEffect(init.effectId);
        if (!entry)
            return audio::kNotImplemented;
        const int32_t result = created->Add(*entry, init);
        if (result < 0)
            return result;
    }
    *effects = std::move(created);
    return audio::kOk;
}

int32_t AudioEngine::RegisterEffect(XAudioEffectTableEntry* entry)
{
    if (!IsInitialized())
        return audio::kFail;
    for (uint32_t id = kFirstRegisteredEffect; id < kMaxEffects; ++id)
    {
        if (FindEffect(id))
            continue;
        entry->effectId = static_cast<uint8_t>(id);
        effectTable.push_back(*entry);
        return audio::kOk;
    }
    return audio::kOutOfMemory;
}

int32_t AudioEngine::UnregisterEffect(uint8_t id)
{
    if (!IsInitialized())
        return audio::kFail;
    const size_t erased =
        std::erase_if(effectTable, [id](const XAudioEffectTableEntry& entry) { return entry.effectId == id; });
    return erased ? audio::kOk : audio::kInvalidArg;
}

int32_t AudioEngine::RegisterCallback(audio::FrameCallback callback, void* context, uint32_t* handle)
{
    for (uint32_t i = 0; i < kMaxCallbacks; ++i)
    {
        if (callbacks[i].function)
            continue;
        callbacks[i] = {callback, context};
        *handle = i;
        return audio::kOk;
    }
    return audio::kOutOfMemory;
}

void AudioEngine::UnregisterCallback(uint32_t handle)
{
    if (handle < kMaxCallbacks)
        callbacks[handle] = {};
}

XAudioDriverPerformance AudioEngine::TakePerformance()
{
    XAudioDriverPerformance taken = performance;
    taken.ticksPerSecond = static_cast<uint64_t>(platform::QueryFrequency());
    if (taken.framesProcessed)
        taken.ticksAverage = taken.ticks / taken.framesProcessed;
    performance = {};
    return taken;
}

// Runs the active voices of a stage. The lists can change under it, since source voices call back; a voice whose
// last Release comes meanwhile is only closed, and deleted here.
void AudioEngine::RunVoices(const std::vector<IXAudioSubmixVoice*>& voices, uint32_t stage)
{
    running.clear();
    for (IXAudioSubmixVoice* const voice : voices)
    {
        if (!voice->IsActive() || (stage != kAnyStage && voice->stage != stage))
            continue;
        voice->mixing = true;
        running.push_back(voice);
    }
    for (IXAudioSubmixVoice* const voice : running)
    {
        if (voice->IsActive())
            voice->ProcessFrame();
        voice->mixing = false;
        if (voice->references == 0)
            delete voice;
    }
}

void AudioEngine::Mix(float* samples)
{
    MixerLock hold;
    const int64_t start = platform::QueryCounter();
    counting = {};

    for (uint32_t i = 0; i < kMaxCallbacks; ++i)
    {
        const Callback callback = callbacks[i];
        if (callback.function)
            callback.function(callback.context);
    }
    RunVoices(sources, kAnyStage);
    uint32_t stages = 0;
    for (const IXAudioSubmixVoice* const voice : submixes)
        stages = std::max(stages, voice->stage + 1u);
    for (uint32_t stage = 0; stage < stages; ++stage)
        RunVoices(submixes, stage);

    mastering->RunVoice();
    const size_t mixed = size_t{std::min(mastering->bufferChannels, kMaxChannels)} * kFrameSamples;
    std::memcpy(samples, mastering->buffer, mixed * sizeof(float));
    std::fill(samples + mixed, samples + size_t{kMaxChannels} * kFrameSamples, 0.0f);
    mastering->ClearBuffer();
    ++counting.total; // which counts only the mastering voice, as on the Xbox
    counted = counting;

    const uint64_t ticks = static_cast<uint64_t>(platform::QueryCounter() - start);
    performance.ticksMin = performance.framesProcessed ? std::min(performance.ticksMin, ticks) : ticks;
    performance.ticksMax = std::max(performance.ticksMax, ticks);
    performance.ticks += ticks;
    ++performance.framesProcessed;
}

namespace audio
{
MixerLock::MixerLock()
{
    AudioEngine::Get().Lock();
}

MixerLock::~MixerLock()
{
    AudioEngine::Get().Unlock();
}

int32_t RegisterFrameCallback(FrameCallback callback, void* context, uint32_t* handle)
{
    MixerLock lock;
    return AudioEngine::Get().RegisterCallback(callback, context, handle);
}

void UnregisterFrameCallback(uint32_t handle)
{
    MixerLock lock;
    AudioEngine::Get().UnregisterCallback(handle);
}
} // namespace audio

// 0x8264BBF0, XAudioInitialize. Every call but the first only adds a user, whatever it asks for.
int32_t R1_Audio_util_8264BBF0(const XAudioEngineInit* init)
{
    return AudioEngine::Get().Initialize(init);
}

// 0x8264BD00, XAudioShutDown
void Common_util_8264BD00()
{
    AudioEngine::Get().Shutdown();
}

// 0x8264BD80, XAudioGetMasteringVoice. The caller gets no reference of its own.
int32_t Common_util_8264BD80(IXAudioSubmixVoice** voice)
{
    MixerLock lock;
    const AudioEngine& engine = AudioEngine::Get();
    if (!engine.IsInitialized())
        return audio::kFail;
    *voice = engine.GetMasteringVoice();
    return audio::kOk;
}

// 0x8264BE00. Writes the effect's id to the table's entry.
int32_t R1_Audio_util_helper_8264BE00(XAudioEffectRegistration* registration)
{
    MixerLock lock;
    return AudioEngine::Get().RegisterEffect(static_cast<XAudioEffectTableEntry*>(registration->table));
}

// 0x8264BE98. Here the table is the effect's id.
int32_t R1_Audio_util_helper_8264BE98(XAudioEffectRegistration* registration)
{
    MixerLock lock;
    return AudioEngine::Get().UnregisterEffect(*static_cast<const uint8_t*>(registration->table));
}

// 0x8264BF30. The voices the last frame ran.
void Class82005280_vf23_helper(XAudioVoiceCounts* out)
{
    MixerLock lock;
    *out = AudioEngine::Get().GetCounts();
}

// 0x8264DC68. The Xbox's kernel measures its driver; here it's the time the mixer takes for each frame.
void XAudioQueryDriverPerformance_thunk(XAudioDriverPerformance* out)
{
    MixerLock lock;
    *out = AudioEngine::Get().TakePerformance();
}

// 0x82D0313C, the Xbox's kernel. Always surround and Dolby Digital, since the game's mix is 5.1 on any speakers.
int32_t XAudioGetSpeakerConfig(uint32_t* config)
{
    *config = 0x10001;
    return audio::kOk;
}

// 0x82201CE0. The Xbox has a lock for the mixer's data (0x1000X) and one for its thread (0x2000X); here they're one.
int32_t GlobalLock_Control(uint32_t operation)
{
    AudioEngine& engine = AudioEngine::Get();
    switch (operation)
    {
    case 0x10001:
    case 0x20001:
        engine.Lock();
        return audio::kOk;
    case 0x10002:
    case 0x20002:
        return engine.TryLock() ? audio::kOk : audio::kAbort;
    case 0x10003:
    case 0x20003:
        engine.Unlock(); // nothing when this thread doesn't hold it
        return audio::kOk;
    default:
        return audio::kInvalidArg;
    }
}

// 0x821D1AE0
int32_t R1_Audio_util_821D1AE0(const XAudioSubmixVoiceInit* init, IXAudioSubmixVoice** voice)
{
    MixerLock lock;
    return AudioEngine::Get().CreateSubmixVoice(*init, voice);
}

namespace audio
{
int32_t CreateSourceVoice(const SourceVoiceInit& init, SourceVoice** voice)
{
    MixerLock lock;
    AudioEngine& engine = AudioEngine::Get();
    *voice = nullptr;
    return engine.IsInitialized() ? engine.CreateSourceVoice(init, voice) : kFail;
}
} // namespace audio

// XAudio's effects 0 to 2 are the source, the output matrices and the driver, which the voices here do themselves.
// The game lists them for XAudio but puts them in no chain, so they can't be created.

// 0x82274A18
int32_t DataRef_82D883D4(void*, uint32_t* size)
{
    *size = 0;
    return audio::kOk;
}

// 0x821B7E50
int32_t DataRef_82D883D8(const XAudioEffectCreateInfo*, XAudioEffectAllocator*, void** effect)
{
    *effect = nullptr;
    return audio::kNotImplemented;
}

// 0x822615C0
int32_t Unreferenced_822615C0(void*, uint32_t* size)
{
    *size = 0;
    return audio::kOk;
}

// 0x821D1CF0
int32_t Unreferenced_821D1CF0(const XAudioEffectCreateInfo*, XAudioEffectAllocator*, void** effect)
{
    *effect = nullptr;
    return audio::kNotImplemented;
}

// 0x8264F998
int32_t Unreferenced_8264F998(void*, uint32_t* size)
{
    *size = 0;
    return audio::kOk;
}

// 0x8264F9A8
int32_t Class82162FF0_Create(const XAudioEffectCreateInfo*, XAudioEffectAllocator*, void** effect)
{
    *effect = nullptr;
    return audio::kNotImplemented;
}
