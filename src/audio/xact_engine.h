#pragma once

#include <cstdint>
#include <deque>
#include <memory>
#include <random>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "assets/wave_bank.h"
#include "audio/voices.h"
#include "audio/xact_data.h"
#include "libraries/xaudio.h"

// XACT's cue engine. Cues run from the mixer's frame callback; reads, notifications and the choices of
// interactive cues wait for DoWork. Everything is guarded by MixerLock, which is dropped to call the game.
namespace audio::xact
{
constexpr int32_t kNotInitialized = static_cast<int32_t>(0x8AC70004);
constexpr int32_t kInvalidUsage = static_cast<int32_t>(0x8AC70006);
constexpr int32_t kInstanceLimitReached = static_cast<int32_t>(0x8AC70008);
constexpr int32_t kNoGlobalSettings = static_cast<int32_t>(0x8AC70009);
constexpr int32_t kInvalidVariable = static_cast<int32_t>(0x8AC7000A);
constexpr int32_t kInvalidCategory = static_cast<int32_t>(0x8AC7000B);
constexpr int32_t kInvalidCueIndex = static_cast<int32_t>(0x8AC7000C);
constexpr int32_t kInvalidData = static_cast<int32_t>(0x8AC70011);
constexpr int32_t kNoWaveBank = static_cast<int32_t>(0x8AC70013);
constexpr int32_t kWaveBankNotPrepared = static_cast<int32_t>(0x8AC70016);
constexpr int32_t kInvalidTimeOffset = static_cast<int32_t>(0x8AC70019);

constexpr uint32_t kStateCreated = 1;
constexpr uint32_t kStatePreparing = 2;
constexpr uint32_t kStatePrepared = 4;
constexpr uint32_t kStatePlaying = 8;
constexpr uint32_t kStateStopping = 0x10;
constexpr uint32_t kStateStopped = 0x20;
constexpr uint32_t kStatePaused = 0x40;
constexpr uint32_t kStateInUse = 0x80;

constexpr uint32_t kStopImmediate = 1; // Stop's flag

constexpr uint8_t kNotifyCuePrepared = 1;
constexpr uint8_t kNotifyCuePlay = 2;
constexpr uint8_t kNotifyCueStop = 3;
constexpr uint8_t kNotifyCueDestroyed = 4;
constexpr uint8_t kNotifyMarker = 5;
constexpr uint8_t kNotifySoundBankDestroyed = 6;
constexpr uint8_t kNotifyWaveBankDestroyed = 7;
constexpr uint8_t kNotifyWaveBankPrepared = 17;
constexpr uint8_t kNotifyWaveBankInvalid = 18;

constexpr uint32_t kEndless = 0x7FFFFFFF; // a duration in milliseconds

class Engine;
class SoundBank;
class WaveBank;
class Cue;
class Sound;
struct Track;

// A read through the game's callback, which owns its buffer until the callback is through with it.
struct StreamRead
{
    enum class State : uint8_t
    {
        Wanted,
        Pending,
        Done,
        Failed,
    };
    void* file = nullptr;
    uint32_t offset = 0;
    uint32_t size = 0;
    State state = State::Wanted; // Wanted again between two pieces
    XactOverlapped overlapped = {};
    std::unique_ptr<uint8_t[]> buffer;
    ArrivingData arriving; // read in the order of its ranges
    uint32_t piece = 0;    // the most one read gets
    uint32_t needed = 0;   // what has to be there before it can play
    uint32_t got = 0;

    bool CanStart() const { return state == State::Done || (state != State::Failed && got >= needed); }
    ArrivingData::Range* NextRange(); // null once it's all there
};

class WaveBank final : public IXACTWaveBank
{
public:
    WaveBank(Engine* engine_, const void* data_, uint32_t size_);
    WaveBank(Engine* engine_, void* file_, uint32_t offset_);

    int32_t Destroy() override;
    void GetNumWaves() override {}
    void GetWaveIndex() override {}
    void GetWaveProperties() override {}
    void Prepare() override {}
    void Play() override {}
    void Stop() override {}
    int32_t GetState(uint32_t* state) override;

    void Service(); // moves on with a streamed bank's header
    bool IsPrepared() const { return prepared; }
    bool IsValid() const { return !failed; }
    const std::string& Name() const { return name; }
    const assets::WaveBankRow* Row(uint16_t wave) const { return wave < rows.size() ? &rows[wave] : nullptr; }
    // One read whole gives the wave's file in place; a streamed one gives the read that will fetch it.
    const uint8_t* WaveFile(const assets::WaveBankRow& row) const;
    std::shared_ptr<StreamRead> ReadWave(const assets::WaveBankRow& row, uint32_t sample); // the one it starts at

private:
    bool ReadHeader(const uint8_t* bytes, uint32_t available);
    std::shared_ptr<StreamRead> Read(uint32_t offset, uint32_t bytes);

    Engine* engine;
    const uint8_t* data = nullptr;
    uint32_t size = 0;
    void* file = nullptr;
    uint32_t fileOffset = 0;
    std::shared_ptr<StreamRead> headerRead;
    std::string name;
    std::vector<assets::WaveBankRow> rows;
    bool prepared = false;
    bool failed = false;
};

struct Fader
{
    enum class Mode : uint8_t
    {
        None,
        Out,
        In,
    };
    Mode mode = Mode::None;
    FadeCurve curve = FadeCurve::Linear;
    float duration = 0.0f;
    float progress = 1.0f;

    void Start(Mode mode_, uint16_t milliseconds, FadeCurve curve_);
    bool Step(float milliseconds); // true once it has faded out
    float Volume() const;
};

// A wave being played by a track's event, with its voice.
class Wave
{
public:
    Wave(Sound* sound_, Track* track_, EventDef* def_) : sound(sound_), track(track_), def(def_) {}
    ~Wave() { ReleaseVoice(); }
    Wave(const Wave&) = delete;
    Wave& operator=(const Wave&) = delete;

    // Picks the variation and gets its data, first of all what's played from the offset on.
    int32_t Prepare(uint32_t offset);
    bool Poll(); // whether there's enough data to start; a wave whose data can't be had is finished
    bool HasDataAt(uint32_t offset) const; // enough to start there
    void Start(uint32_t offset);
    void Stop(bool immediate);
    void Update(float volume, float pitch); // starts the next variation too, once its data is there
    void SetPaused(bool pause);
    void Connect();
    void ReleaseVoice();

    uint32_t Duration() const; // in milliseconds
    bool Uses(const WaveBank* other) const { return bank == other; }

    EventDef* Def() const { return def; }
    uint16_t VariationIndex() const { return variation; }
    uint8_t ChannelCount() const { return static_cast<uint8_t>(row.channels); }
    bool IsStarted() const { return started; }
    bool IsFinished() const { return finished; }
    double StartTime() const { return startTime; }

private:
    static void OnVoiceEvent(void* context, SourceEvent event, void* packetContext, int32_t status);
    void OnPacketDone(int32_t status);
    void ApplyEffects(bool looping);
    bool Submit(uint32_t offset);
    uint64_t SampleAt(uint32_t offset, uint32_t* loops) const; // going round its loops, which it counts down

    Sound* sound;
    Track* track;
    EventDef* def;
    WaveBank* bank = nullptr;
    assets::WaveBankRow row = {};
    uint16_t variation = kNone;
    std::shared_ptr<StreamRead> read; // a streamed wave's data
    const uint8_t* file = nullptr;    // the wave's file, once it's there
    SourceVoice* voice = nullptr;
    SourceFormat voiceFormat = {};
    double startTime = 0.0;
    uint8_t loopsLeft = 0;
    bool started = false;
    bool running = false; // the voice was started
    bool waiting = false; // for the next variation's data
    bool finished = false;
};

struct EventInstance
{
    EventDef* def = nullptr;
    double time = 0.0;   // when it happens
    bool active = false; // hasn't happened, or is a ramp under way
    bool ramping = false;
    uint16_t repeatsLeft = 0;
    float value = 0.0f; // a ramp's
    float slope = 0.0f;
    float left = 0.0f;
    std::unique_ptr<Wave> wave;
};
struct Track
{
    ClipDef* def = nullptr;
    std::vector<const RpcDef*> rpcs;
    std::vector<EventInstance> events;
    float volume = 1.0f; // as its events set it
    float pitch = 0.0f;
    double stopTime = 0.0;
    bool stopping = false;
    bool finished = false;

    const Wave* FirstWave() const;
    bool IsPlaying() const; // a wave of it is
    bool HasRelease() const; // whether a volume curve ends it once it's stopping
};

class Sound
{
public:
    enum class State : uint8_t
    {
        Preparing,
        Prepared,
        Playing,
        Stopping,
        Stopped,
    };

    // expected is where SetOffset will have it start, for its data to be read from there on.
    static int32_t Create(Cue* cue_, SoundDef* def_, uint32_t offset_, std::unique_ptr<Sound>* out, uint32_t expected = 0);
    ~Sound();
    Sound(const Sound&) = delete;
    Sound& operator=(const Sound&) = delete;

    void Play();
    void Stop(bool immediate);
    void Update(float milliseconds);
    void SetPaused(bool pause);
    void Connect(); // the voices to the cue's outputs
    void SetOffset(uint32_t milliseconds); // before it plays
    bool HasDataAt(uint32_t milliseconds) const;

    State GetState() const { return state; }
    bool IsActive() const { return state == State::Playing || state == State::Stopping; }
    bool Uses(const WaveBank* bank) const;
    const SoundDef& Def() const { return *def; }
    const std::vector<Track>& Tracks() const { return tracks; }
    Cue& Owner() const { return *cue; }
    double Now() const { return time; }               // since it started
    double Position() const { return time + offset; } // in the sound
    uint32_t Duration() const;                        // in milliseconds

    Fader fader;

private:
    Sound(Cue* cue_, SoundDef* def_, uint32_t offset_) : cue(cue_), def(def_), offset(offset_) {}
    void RunTrack(Track& track, float milliseconds);
    void RunEvent(Track& track, EventInstance& event);
    void RunRamp(Track& track, EventInstance& event, float milliseconds);
    static void SetTrack(Track& track, EventType type, float value);
    void StopTrack(Track& track, bool immediate);
    void Mix();
    bool HasFinished() const; // every track has
    void Finish();
    void Count(int32_t change); // in its categories
    float RpcInput(const RpcDef& rpc, const Track* track, bool* applies) const;

    Cue* cue;
    SoundDef* def;
    uint32_t offset;
    State state = State::Preparing;
    double time = 0.0; // in milliseconds, and standing still while it's paused
    bool counted = false;
    std::vector<const RpcDef*> rpcs;
    std::vector<Track> tracks;
};

// Where a cue's voices go: a copy of what the game gave, holding on to the voices.
class OutputVoices
{
public:
    OutputVoices() = default;
    ~OutputVoices() { Clear(); }
    OutputVoices(const OutputVoices&) = delete;
    OutputVoices& operator=(const OutputVoices&) = delete;

    void Set(const XAudioVoiceOutput* output);
    void Connect(SourceVoice* voice) const; // leaves out the channels the voice hasn't got

private:
    struct Output
    {
        IXAudioSubmixVoice* voice;
        bool mapped;
        std::vector<XAudioChannelMapEntry> map;
    };
    void Clear();

    std::vector<Output> outputs;
};

class Cue final : public IXACTCue
{
public:
    Cue(Engine* engine_, SoundBank* bank_, uint16_t index_);

    int32_t Play() override;
    int32_t Stop(uint32_t flags) override;
    int32_t GetState(uint32_t* out) override;
    int32_t Destroy() override;
    void vf4() override {}
    void vf5() override {}
    void vf6() override {}
    void vf7() override {}
    void vf8() override {}
    uint16_t GetVariableIndex(const char* name) override;
    int32_t SetVariable(uint16_t variable, float value) override;
    int32_t GetVariable(uint16_t variable, float* value) override;
    int32_t Pause(bool pause) override;
    int32_t GetProperties(XactCueInstanceProperties** properties) override;
    int32_t SetOutputVoices(const XAudioVoiceOutput* output) override;

    int32_t Prepare(uint32_t offset);
    void Update(float milliseconds); // on the mixer thread
    void Service();                  // from DoWork: a queued play, and an interactive cue's next variation
    void StopNow();                  // immediately, whatever it's doing
    void RequestStop(bool immediate) { stopRequested = immediate ? 2 : 1; } // while it's updating
    void Replace(uint16_t milliseconds, FadeCurve curve);                    // another cue takes its place
    void DropWaveBank(const WaveBank* waveBank);
    bool UsesWaveBank(const WaveBank* waveBank) const;
    void SetInstances(int32_t count)
    {
        if (!variables.empty())
            variables[kNumCueInstances] = static_cast<float>(count);
    }

    bool IsRunning() const { return state != kStateStopping && state != kStateStopped; }
    bool CanBeReplaced() const { return state == kStatePlaying && fader.mode != Fader::Mode::Out && sound; }
    float Variable(uint16_t variable) const;
    float FadeVolume() const { return fader.Volume(); }
    Engine& Owner() const { return *engine; }
    SoundBank* Bank() const { return bank; }
    uint16_t Index() const { return index; }
    const Sound* CurrentSound() const { return sound.get(); }
    const OutputVoices& Outputs() const { return outputs; }

    Fader fader;

private:
    enum class Transition : uint8_t
    {
        None,
        Waiting,     // for its time, and for the new sounds
        InBetween,   // the sound between the two plays
        OldSoundEnds,
    };

    bool IsInteractive() const { return table && table->interactive; }
    int32_t StartSound(); // unless the limits are reached
    void Started();
    void Stopped();
    template <typename Call>
    void EachSound(Call&& call);

    uint16_t ChooseVariation(float value);
    void BeginTransition(uint16_t to);
    void UpdateTransition();
    void PlayNext(bool overlaps, bool fades);

    Engine* engine;
    SoundBank* bank;
    uint16_t index;
    CueDef* def;
    SoundTable* table;
    uint32_t state = kStateCreated;
    bool paused = false;
    bool playPending = false; // played before it was prepared
    bool queued = false;      // waits for the limits
    bool counted = false;
    uint8_t stopRequested = 0;
    std::vector<float> variables; // only the ones each cue has are used
    OutputVoices outputs;
    uint16_t variation = kNone;
    std::unique_ptr<Sound> sound;

    // An interactive cue's.
    Transition transition = Transition::None;
    const TransitionDef* transitionDef = nullptr;
    uint16_t nextVariation = kNone;
    std::unique_ptr<Sound> between;
    std::unique_ptr<Sound> next;
    std::vector<std::unique_ptr<Sound>> old; // fading out
    float chosenValue = 0.0f;
    bool chosen = false; // for that value
    bool stopChosen = false;
};

class SoundBank final : public IXACTSoundBank
{
public:
    SoundBank(Engine* engine_, SoundBankData&& data_);

    uint16_t GetCueIndex(const char* name) override;
    void GetNumCues() override {}
    void GetCueProperties() override {}
    int32_t Prepare(uint16_t cue, uint32_t flags, int32_t timeOffset, IXACTCue** out) override;
    void Play() override {}
    int32_t Stop(uint16_t cue, uint32_t flags) override;
    int32_t Destroy() override;
    int32_t GetState(uint32_t* state) override;

    SoundBankData data;
    std::vector<int32_t> counts; // of each cue's playing instances

private:
    Engine* engine;
};

class Engine final : public IXACTEngine
{
public:
    uint32_t AddRef() override;
    uint32_t Release() override;
    int32_t GetFinalMixFormat(void* format) override;
    int32_t Initialize(const XactRuntimeParams* params) override;
    int32_t ShutDown() override;
    int32_t DoWork() override;
    int32_t CreateSoundBank(const void* buffer, uint32_t size, uint32_t flags, uint32_t allocAttributes,
                            IXACTSoundBank** soundBank) override;
    int32_t CreateInMemoryWaveBank(const void* buffer, uint32_t size, uint32_t flags, uint32_t allocAttributes,
                                   IXACTWaveBank** waveBank) override;
    int32_t CreateStreamingWaveBank(const XactStreamingParams* params, IXACTWaveBank** waveBank) override;
    void PrepareWave() override {}
    void PrepareInMemoryWave() override {}
    void PrepareStreamingWave() override {}
    int32_t RegisterNotification(const XactNotificationDesc* desc) override;
    int32_t UnRegisterNotification(const XactNotificationDesc* desc) override;
    uint16_t GetCategory(const char* name) override;
    int32_t Stop(uint16_t category, uint32_t flags) override;
    int32_t SetVolume(uint16_t category, float volume) override;
    int32_t Pause(uint16_t category, bool pause) override;
    uint16_t GetGlobalVariableIndex(const char* name) override;
    int32_t SetGlobalVariable(uint16_t index, float value) override;
    int32_t GetGlobalVariable(uint16_t index, float* value) override;

    // The rest is for the engine's own objects, with MixerLock held except in the ones that call the game.
    enum class Limit : uint8_t
    {
        Free,
        Failed,
        Queued,
    };
    Limit CheckCueLimit(Cue* cue, const CueDef& def);
    Limit CheckCategoryLimit(Cue* cue, uint16_t category);
    bool IsCategoryFull(uint16_t category) const; // and fails what's played beyond that
    void CountCategory(uint16_t category, int32_t change);
    void CountCue(SoundBank* bank, uint16_t cue, int32_t change);
    float CategoryVolume(uint16_t category) const;
    bool IsInCategory(uint16_t category, uint16_t ancestor) const;

    void AddCue(Cue* cue) { cues.push_back(cue); }
    void DestroyCue(Cue* cue);
    void DestroySoundBank(SoundBank* bank);
    void DestroyWaveBank(WaveBank* bank);
    void AddWaveBankName(WaveBank* bank) { waveBankNames[bank->Name()] = bank; }
    int32_t FindWaveBank(const std::string& name, WaveBank** out) const;
    const std::vector<Cue*>& Cues() const { return cues; }
    uint16_t FindVariable(const char* name, bool ofCue) const;

    void Notify(uint8_t type, Cue* cue, SoundBank* soundBank, WaveBank* waveBank, uint32_t marker = 0);
    void AddRead(std::shared_ptr<StreamRead> read) { reads.push_back(std::move(read)); }
    void ServiceReads();         // calls the game
    void DeliverNotifications(); // calls the game

    int32_t Random(int32_t low, int32_t high);
    float RandomFloat(float low, float high);
    template <typename Entry>
    uint16_t PickVariation(VariationState* state, std::vector<Entry>* entries);

    Settings settings;
    std::vector<float> variables;

private:
    struct CategoryState
    {
        float volume;
        int32_t count;
    };

    ~Engine() = default;
    static void OnFrame(void* context);
    template <typename Match>
    Cue* FindVictim(LimitBehaviour behaviour, const Match& match) const;
    void DropNotifications(const Cue* cue, const WaveBank* waveBank); // those about either

    uint32_t references = 1;
    bool initialized = false;
    XactReadFile readFile = nullptr;
    XactGetOverlappedResult getOverlappedResult = nullptr;
    void (*notificationCallback)(const XactNotification* notification) = nullptr;
    uint32_t frameCallback = 0;
    std::vector<CategoryState> categories;
    std::vector<Cue*> cues; // oldest first
    std::vector<SoundBank*> soundBanks;
    std::vector<WaveBank*> waveBanks;
    std::unordered_map<std::string, WaveBank*> waveBankNames; // the prepared ones
    std::vector<std::shared_ptr<StreamRead>> reads;
    std::vector<XactNotificationDesc> registrations;
    std::deque<XactNotification> notifications;
    bool delivering = false;
    bool servicingReads = false;
    std::minstd_rand random{42};
};

// Which entry plays next; shuffling reorders the entries themselves.
template <typename Entry>
uint16_t Engine::PickVariation(VariationState* state, std::vector<Entry>* entries)
{
    const auto count = static_cast<uint16_t>(entries->size());
    if (!count)
        return kNone;
    const uint16_t last = state->last;
    uint16_t pick = 0;
    switch (state->mode)
    {
    case VariationMode::Ordered:
        pick = last == kNone || last + 1 >= count ? uint16_t{0} : static_cast<uint16_t>(last + 1);
        break;
    case VariationMode::OrderedFromRandom:
        if (last == kNone)
            pick = static_cast<uint16_t>(Random(0, count - 1));
        else
            pick = last + 1 >= count ? uint16_t{0} : static_cast<uint16_t>(last + 1);
        break;
    case VariationMode::Random:
    case VariationMode::RandomNoRepeats:
    {
        const bool skipLast = state->mode == VariationMode::RandomNoRepeats && count > 1;
        int32_t total = 0;
        for (uint16_t i = 0; i < count; ++i)
            if (!skipLast || i != last)
                total += (*entries)[i].weight;
        int32_t left = Random(1, total);
        for (uint16_t i = count; i-- > 0;)
        {
            if (skipLast && i == last)
                continue;
            pick = i;
            left -= (*entries)[i].weight;
            if (left <= 0)
                break;
        }
        break;
    }
    case VariationMode::Shuffle:
        pick = last == kNone || last + 1 >= count ? uint16_t{0} : static_cast<uint16_t>(last + 1);
        if (!pick && count > 1)
        {
            // The one played last mustn't come first; before the shuffle it's at the end.
            int32_t played = last == kNone ? -1 : count - 1;
            for (int32_t i = count - 1; i > 0; --i)
            {
                const int32_t other = Random(0, i);
                std::swap((*entries)[static_cast<size_t>(i)], (*entries)[static_cast<size_t>(other)]);
                played = played == i ? other : played == other ? i : played;
            }
            if (!played)
                std::swap(entries->front(), entries->back());
        }
        break;
    }
    state->last = pick;
    return pick;
}
} // namespace audio::xact
