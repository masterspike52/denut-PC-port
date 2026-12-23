#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include "audio/effects.h"
#include "audio/output.h"
#include "audio/voices.h"
#include "libraries/xaudio.h"

// The mixer behind XAudio's voices. There's one, which runs while XAudio is initialised or a movie has a voice.
class AudioEngine
{
public:
    static AudioEngine& Get();

    void Lock();
    bool TryLock();
    bool Unlock(); // false when this thread doesn't hold it

    // These four start and stop the output, so call them without the lock.
    int32_t Initialize(const XAudioEngineInit* init);
    void Shutdown();
    int32_t AddPcmVoice(); // for a movie's voice, which needs no effects
    void RemovePcmVoice();

    // The rest is called with the lock held.
    bool IsInitialized() const { return users > 0; }
    IXAudioSubmixVoice* GetMasteringVoice() const { return mastering; }
    int32_t CreateSubmixVoice(const XAudioSubmixVoiceInit& init, IXAudioSubmixVoice** voice);
    int32_t CreateSourceVoice(const audio::SourceVoiceInit& init, audio::SourceVoice** voice);
    void Remove(const IXAudioSubmixVoice* voice); // as it closes

    int32_t RegisterEffect(XAudioEffectTableEntry* entry);
    int32_t UnregisterEffect(uint8_t id);

    int32_t RegisterCallback(audio::FrameCallback callback, void* context, uint32_t* handle);
    void UnregisterCallback(uint32_t handle);

    const XAudioVoiceCounts& GetCounts() const { return counted; }
    XAudioVoiceCounts& GetFrameCounts() { return counting; } // which the voices add to as they run
    XAudioDriverPerformance TakePerformance();               // since the last call

private:
    AudioEngine() = default;

    void Mix(float* samples); // the next frame, channel after channel; the output's thread calls it
    void RunVoices(const std::vector<IXAudioSubmixVoice*>& voices, uint32_t stage);
    void MakeMasteringVoice();
    bool StartOutput();
    void StopUnusedOutput();
    int32_t SetUpVoice(IXAudioSubmixVoice* voice, const XAudioVoiceEffectChain* chain,
                       const XAudioVoiceOutput* voiceOutput);
    int32_t CreateEffects(const XAudioVoiceEffectChain* chain, std::unique_ptr<audio::EffectChain>* effects) const;
    const XAudioEffectTableEntry* FindEffect(uint32_t id) const;

    std::mutex setupLock; // for starting and stopping, taken before the mixer's lock
    std::recursive_mutex lock;
    std::atomic<uint32_t> lockOwner{0};
    uint32_t lockDepth = 0;

    uint32_t users = 0;
    uint32_t pcmVoices = 0;
    IXAudioSubmixVoice* mastering = nullptr; // made once and kept, since voices can outlive XAudio's shutdown
    std::vector<IXAudioSubmixVoice*> sources;
    std::vector<IXAudioSubmixVoice*> submixes;
    std::vector<IXAudioSubmixVoice*> running; // the ones RunVoices goes through
    std::vector<XAudioEffectTableEntry> effectTable;
    audio::Output output;

    struct Callback
    {
        audio::FrameCallback function = nullptr;
        void* context = nullptr;
    };
    static constexpr uint32_t kMaxCallbacks = 8;
    Callback callbacks[kMaxCallbacks];

    XAudioVoiceCounts counting = {};
    XAudioVoiceCounts counted = {}; // the last frame's
    XAudioDriverPerformance performance = {};
};

namespace audio
{
// The volumes from each channel of a voice to each channel of one it outputs to.
class OutputMatrix
{
public:
    int32_t SetMap(const XAudioChannelMap& map, uint32_t maxEntries);
    void SetDefaultMap(uint32_t sourceChannels, uint32_t destinationChannels);
    int32_t SetVolumes(const XAudioChannelMap& map, bool now); // or over the next frame
    uint32_t GetDestinationChannels() const { return usedChannels; } // the ones the map reaches
    // Adds the source's samples to the destination's, both channel after channel.
    void Process(const float* source, uint32_t sourceChannels, float* destination, uint32_t destinationChannels);

private:
    void Add(uint32_t source, uint32_t destination, float volume);

    struct Entry
    {
        uint8_t source;
        uint8_t destination;
        float current;
        float target;
    };
    std::vector<Entry> entries; // none means each channel to its own at full volume
    uint32_t usedChannels = 0;
};
} // namespace audio
