#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "game/r1_audio.h"

struct XAudioEffectBuffer;
class AudioEngine;

// XAudio's voices. Every 256 samples at 48 kHz the mixer thread runs the source voices, then the submix voices
// stage by stage, then the mastering voice; each voice mixes into the voices it outputs to.
namespace audio
{
constexpr uint32_t kFrameSamples = 256;
constexpr uint32_t kMixRate = 48000;
constexpr uint32_t kMaxChannels = 6; // front left, front right, centre, LFE, back left, back right

constexpr int32_t kOk = 0;
constexpr int32_t kNotImplemented = static_cast<int32_t>(0x80004001);
constexpr int32_t kAbort = static_cast<int32_t>(0x80004004);
constexpr int32_t kFail = static_cast<int32_t>(0x80004005);
constexpr int32_t kUnexpected = static_cast<int32_t>(0x8000FFFF);
constexpr int32_t kOutOfMemory = static_cast<int32_t>(0x8007000E);
constexpr int32_t kInvalidArg = static_cast<int32_t>(0x80070057);

// Holds the mixer's one lock, which is recursive; the mixer holds it for a whole frame, callbacks included.
// Every voice call takes it itself, so hold it only to make several calls take effect in the same frame.
class MixerLock
{
public:
    MixerLock();
    ~MixerLock();
    MixerLock(const MixerLock&) = delete;
    MixerLock& operator=(const MixerLock&) = delete;
};

// Called on the mixer thread at the start of each frame (every 5.33 ms), before any voice runs.
using FrameCallback = void (*)(void* context);
int32_t RegisterFrameCallback(FrameCallback callback, void* context, uint32_t* handle); // 8 at most
void UnregisterFrameCallback(uint32_t handle);

enum class VoiceType : uint8_t
{
    Source,
    Submix,
    Mastering,
};

// What GetVoiceState gives: the voice's flags, and a source voice's own.
constexpr uint8_t kVoicePlaying = 1;       // a source voice's own bit too
constexpr uint8_t kVoiceStopping = 4;      // fading out, or its effects' tail is running
constexpr uint8_t kVoiceStarved = 0x10;    // a source voice ran out of packets
constexpr uint8_t kVoicePacketFree = 0x20; // a packet can be submitted

constexpr uint32_t kStopNow = 1; // Stop's flag: no fade and no tail

class EffectChain;
class OutputMatrix;
class SourceStream;
} // namespace audio

// A voice of any kind; the game only makes submix voices and names the class after them.
class IXAudioSubmixVoice
{
public:
    IXAudioSubmixVoice(const IXAudioSubmixVoice&) = delete;
    IXAudioSubmixVoice& operator=(const IXAudioSubmixVoice&) = delete;

    uint32_t AddRef();
    uint32_t Release(); // the last one destroys the voice

    int32_t GetEffectState(uint32_t effect, uint8_t* enabled);
    int32_t SetEffectState(uint32_t effect, bool enable);
    int32_t GetEffectParam(uint32_t effect, uint32_t param, uint32_t type, XAudioEffectParam* value);
    int32_t SetEffectParam(uint32_t effect, uint32_t param, uint32_t type, const XAudioEffectParam* value);

    // Replaces the outputs. Null, or an entry's null voice, means the mastering voice, and a null map the default one.
    virtual int32_t SetVoiceOutput(const XAudioVoiceOutput* output);
    // Ramps volumes over the next frame; each map entry's inputChannel is then an entry's index in that output's map.
    virtual int32_t SetVoiceOutputVolume(const XAudioVoiceOutputVolume* volume);

    virtual uint8_t GetVoiceState();
    audio::VoiceType GetVoiceType() const { return type; }
    uint32_t GetChannelCount() const { return channelCount; }
    virtual int32_t Start();
    virtual int32_t Stop(uint32_t stopFlags);

protected:
    friend class AudioEngine;
    IXAudioSubmixVoice(audio::VoiceType voiceType, uint32_t channels);
    virtual ~IXAudioSubmixVoice();

    struct Output
    {
        IXAudioSubmixVoice* voice = nullptr;
        std::unique_ptr<audio::OutputMatrix> matrix;
    };

    int32_t ReplaceOutputs(const XAudioVoiceOutput* output);
    static void DropOutputs(std::vector<Output>* dropped, bool active);
    void Activate();
    void Deactivate();
    void ClearBuffer();
    void RunVoice(); // the effects, then the output matrices
    bool IsActive() const { return (flags & audio::kVoicePlaying) != 0; }
    bool RunTail(); // once a frame; false when the voice was stopping and is now stopped
    virtual void ProcessFrame();
    virtual void Close(); // at the last Release; the voice itself can live on until the mixer is done with it

    audio::VoiceType type;
    uint8_t flags = 0;
    uint8_t stage = 0;
    uint8_t maxOutputs = 1;
    uint8_t maxMapEntries = 6;
    bool mixing = false; // the mixer is running it
    uint32_t references = 1;
    uint32_t activations = 0; // the active voices that output to this one
    uint32_t tail = 0;        // the frames left once stopping
    uint32_t channelCount;
    uint32_t bufferChannels; // what the buffer has now, which only the effects change
    std::unique_ptr<audio::EffectChain> effects;
    std::vector<Output> outputs;
    float buffer[audio::kMaxChannels * audio::kFrameSamples] = {}; // channel after channel
};

namespace audio
{
enum class SampleFormat : uint8_t
{
    Pcm8,  // unsigned
    Pcm16, // little-endian
    Xma2,  // the "data" chunk of a file from denut_install
};
struct SourceFormat
{
    SampleFormat format;
    uint8_t channels; // interleaved in PCM; XMA has a stream for each pair
    uint32_t rate;
};

// How much is there of data that's still being read, in ranges that are each read from their begin on.
struct ArrivingData
{
    struct Range
    {
        uint32_t begin;
        uint32_t end;
        uint32_t at; // read up to here
    };
    const uint8_t* bytes = nullptr;
    std::vector<Range> ranges;

    uint32_t Ready(const uint8_t* from) const; // the bytes that can be used from there on
};

// Samples to play, which must stay in place until the packet is done. Positions count samples of one channel.
struct SourcePacket
{
    const ArrivingData* arriving = nullptr; // of PCM that isn't all there yet; the voice is silent when it has to wait
    const void* data = nullptr;
    uint32_t size = 0;
    uint32_t samples = 0; // how many the data has; 0 for PCM means what size gives
    uint32_t playBegin = 0;
    uint32_t playEnd = 0; // 0 for the end
    uint32_t loopBegin = 0;
    uint32_t loopEnd = 0;  // 0 for the end
    int32_t loopCount = 0; // the times it goes back to loopBegin; kLoopForever
    void* context = nullptr;
};
constexpr int32_t kLoopForever = -1;

enum class SourceEvent : uint8_t
{
    Loop,       // a packet went back to its loopBegin
    PacketDone, // a packet played to its end and is no longer in use
    StreamEnd,  // the voice stopped itself after the packet that ended the stream
};
// Runs on the mixer thread with the lock held, and may call any voice, submit packets and release this one.
using SourceCallback = void (*)(void* context, SourceEvent event, void* packetContext, int32_t status);
constexpr int32_t kStatusBadData = static_cast<int32_t>(0x80040002); // PacketDone of XMA that wouldn't decode

struct SourceVoiceInit
{
    SourceFormat format = {};
    const XAudioVoiceEffectChain* effectChain = nullptr;
    const XAudioVoiceOutput* output = nullptr; // null for the mastering voice
    uint8_t maxOutputs = 0;                    // 0 means 1
    uint8_t maxMapEntries = 0;                 // for each output; 0 means 6
    uint16_t maxPackets = 0;                   // 0 means 2
    SourceCallback callback = nullptr;
    void* context = nullptr;
};

// Plays the packets submitted to it in turn. It starts stopped, at volume 1 and frequency ratio 1.
class SourceVoice final : public IXAudioSubmixVoice
{
public:
    // Data may come before or after Start. endOfStream makes the voice stop itself once the queue is empty.
    int32_t SubmitPacket(const SourcePacket& packet, bool endOfStream);
    void Discontinuity(); // as endOfStream, for what is queued now
    void FlushPackets();  // drops every packet, with no callbacks

    int32_t Start() override; // plays on from where Stop left off
    // Fades out over 10 frames, or with kStopNow stops before the next one. Packets and the position are kept.
    int32_t Stop(uint32_t stopFlags) override;
    void SetPaused(bool pause); // freezes the voice at once, whatever it's doing; Start and Stop leave this alone
    uint8_t GetVoiceState() override;

    void SetVolume(float volume); // linear; ramps over the next frame
    float GetVolume() const;
    void SetPitch(float octaves);
    void SetFrequencyRatio(float ratio); // 1 plays at the format's rate

    // Samples of the source played since the voice was made or ResetSamplesPlayed, loops included.
    uint64_t GetSamplesPlayed() const;
    void ResetSamplesPlayed();
    uint32_t GetPosition() const;     // the sample of the current packet's data that plays next
    int32_t GetLoopCount() const;     // the loops the current packet has left
    void SetLoopCount(int32_t loops); // of the current packet; 0 lets it play to its end
    uint32_t GetQueuedPackets() const;
    void* GetContext() const;

private:
    friend class ::AudioEngine;
    explicit SourceVoice(const SourceVoiceInit& init);
    ~SourceVoice() override;
    void ProcessFrame() override;
    void Close() override;

    std::unique_ptr<SourceStream> stream;
};

int32_t CreateSourceVoice(const SourceVoiceInit& init, SourceVoice** voice); // fails before XAudio's initialised

// A voice of the mixer that plays 16-bit interleaved PCM queued by a movie, straight to the mastering voice.
// It starts paused, and is what XAudioSourceVoice_SetVolume takes; it also works before XAudio's initialised.
void* CreatePcmVoice(uint32_t channels, uint32_t sampleRate);        // null when the mixer can't
void DestroyPcmVoice(void* voice);                                   // null is fine; its data goes unused after it
void QueuePcm(void* voice, const int16_t* samples, uint32_t frames); // copies them
uint32_t PcmFramesQueued(void* voice);                               // not mixed yet
uint64_t PcmFramesPlayed(void* voice);       // mixed so far, at the voice's own rate: the movie's clock
void PausePcmVoice(void* voice, bool paused); // silent while paused, and the played count stands still
} // namespace audio
