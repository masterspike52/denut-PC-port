#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

#include "audio/xact_engine.h"

namespace audio::xact
{
namespace
{
constexpr float kHalfPi = 1.57079633f;
constexpr uint16_t kForEver = 0xFFFF; // an event's repeats
constexpr uint8_t kMaxOutputs = 4;
constexpr uint16_t kFormatPcm = 1; // WAVE_FORMAT_PCM

struct WaveSamples
{
    SourceFormat format;
    const uint8_t* data;
    uint32_t size;
};

uint32_t ReadU32(const uint8_t* bytes)
{
    uint32_t value;
    std::memcpy(&value, bytes, sizeof(value));
    return value;
}

// Finds the samples in an installed wave, a RIFF file.
bool FindSamples(const uint8_t* file, const assets::WaveBankRow& row, WaveSamples* out)
{
    if (row.size < 12 || std::memcmp(file, "RIFF", 4) != 0)
        return false;
    out->format.channels = static_cast<uint8_t>(row.channels);
    out->format.rate = row.rate;
    bool hasFormat = false;
    out->data = nullptr;
    for (uint32_t at = 12; at <= row.size && row.size - at >= 8;)
    {
        const uint8_t* const chunk = file + at;
        const uint32_t bytes = ReadU32(chunk + 4);
        const uint32_t left = row.size - at - 8;
        if (bytes > left)
            return false;
        if (std::memcmp(chunk, "fmt ", 4) == 0 && bytes >= 16)
        {
            uint16_t tag;
            uint16_t bits;
            std::memcpy(&tag, chunk + 8, sizeof(tag));
            std::memcpy(&bits, chunk + 8 + 14, sizeof(bits));
            out->format.format = tag != kFormatPcm ? SampleFormat::Xma2
                                 : bits == 8       ? SampleFormat::Pcm8
                                                   : SampleFormat::Pcm16;
            hasFormat = true;
        }
        else if (std::memcmp(chunk, "data", 4) == 0)
        {
            out->data = chunk + 8;
            out->size = bytes;
        }
        if (bytes >= left || (hasFormat && out->data)) // or its padding would go past the end
            break;
        at += 8 + bytes + (bytes & 1);
    }
    return hasFormat && out->data;
}

bool IsSameFormat(const SourceFormat& a, const SourceFormat& b)
{
    return a.format == b.format && a.channels == b.channels && a.rate == b.rate;
}

uint32_t LoopLength(const assets::WaveBankRow& row)
{
    return row.loopSamples ? row.loopSamples : row.samples;
}

uint32_t LoopBegin(const assets::WaveBankRow& row)
{
    return row.loopSamples ? row.loopStart : 0;
}
} // namespace

void Fader::Start(Mode mode_, uint16_t milliseconds, FadeCurve curve_)
{
    if (mode_ == Mode::In)
        progress = 0.0f;
    mode = mode_;
    curve = curve_;
    duration = milliseconds;
}

bool Fader::Step(float milliseconds)
{
    if (mode == Mode::None)
        return false;
    const float part = duration > 0.0f ? milliseconds / duration : 1.0f;
    if (mode == Mode::In)
    {
        progress += part;
        if (progress >= 1.0f)
        {
            progress = 1.0f;
            mode = Mode::None;
        }
        return false;
    }
    progress -= part;
    if (progress > 0.0f)
        return false;
    progress = 0.0f;
    return true;
}

float Fader::Volume() const
{
    if (mode == Mode::None)
        return 1.0f;
    if (progress <= 0.0f)
        return duration > 0.0f || mode == Mode::Out ? 0.0f : 1.0f;
    switch (curve)
    {
    case FadeCurve::Logarithmic:
        return std::pow(10.0f, progress) * 0.1f;
    case FadeCurve::Sine:
        return std::sin(progress * kHalfPi);
    default:
        return progress;
    }
}

void OutputVoices::Set(const XAudioVoiceOutput* output)
{
    std::vector<Output> added;
    for (uint8_t i = 0; output && i < output->count; ++i)
    {
        const XAudioVoiceOutputEntry& entry = output->entries[i];
        Output copy = {entry.voice, entry.map != nullptr, {}};
        if (entry.map)
            copy.map.assign(entry.map->entries, entry.map->entries + entry.map->count);
        if (copy.voice)
            copy.voice->AddRef();
        added.push_back(std::move(copy));
    }
    Clear();
    outputs = std::move(added);
}

void OutputVoices::Connect(SourceVoice* voice) const
{
    if (outputs.empty())
    {
        voice->SetVoiceOutput(nullptr);
        return;
    }
    std::vector<std::vector<XAudioChannelMapEntry>> kept(outputs.size());
    std::vector<XAudioChannelMap> maps(outputs.size());
    std::vector<XAudioVoiceOutputEntry> entries(outputs.size());
    for (size_t i = 0; i < outputs.size(); ++i)
    {
        for (const XAudioChannelMapEntry& entry : outputs[i].map)
            if (entry.inputChannel < voice->GetChannelCount())
                kept[i].push_back(entry);
        maps[i].count = static_cast<uint8_t>(kept[i].size());
        maps[i].entries = kept[i].data();
        entries[i] = {outputs[i].voice, outputs[i].mapped ? &maps[i] : nullptr};
    }
    const XAudioVoiceOutput output = {static_cast<uint8_t>(entries.size()), entries.data()};
    voice->SetVoiceOutput(&output);
}

void OutputVoices::Clear()
{
    for (const Output& output : outputs)
        if (output.voice)
            output.voice->Release();
    outputs.clear();
}

int32_t Wave::Prepare(uint32_t offset)
{
    const Cue& cue = sound->Owner();
    Engine& engine = cue.Owner();
    variation = def->hasTable ? engine.PickVariation(&def->variation, &def->waves) : uint16_t{0};
    if (variation >= def->waves.size())
        return kInvalidData;
    const WaveVariation& pick = def->waves[variation];
    const std::vector<std::string>& names = cue.Bank()->data.waveBanks;
    if (pick.bank >= names.size())
        return kNoWaveBank;

    WaveBank* found = nullptr;
    const int32_t result = engine.FindWaveBank(names[pick.bank], &found);
    if (result < 0)
        return result;
    const assets::WaveBankRow* const wave = found->Row(pick.wave);
    if (!wave || !wave->size || !wave->samples || !wave->rate || !wave->channels)
        return kInvalidData;
    bank = found;
    row = *wave;
    read.reset();
    file = bank->WaveFile(row);
    if (!file)
    {
        uint32_t loops = def->newOnLoop ? 0 : def->loops;
        const uint64_t sample = offset ? SampleAt(offset, &loops) : 0;
        read = bank->ReadWave(row, sample < row.samples ? static_cast<uint32_t>(sample) : 0);
    }
    return kOk;
}

bool Wave::Poll()
{
    if (file || finished)
        return true;
    if (read && read->CanStart())
    {
        file = read->buffer.get();
        return true;
    }
    if (read && read->state != StreamRead::State::Failed)
        return false;
    finished = true;
    sound->Owner().Owner().Notify(kNotifyWaveBankInvalid, nullptr, nullptr, bank);
    return true;
}

bool Wave::HasDataAt(uint32_t offset) const
{
    if (finished || !read || read->state >= StreamRead::State::Done)
        return true;
    WaveSamples samples = {};
    if (!file || !FindSamples(file, row, &samples))
        return false;
    uint32_t loops = def->newOnLoop ? 0 : def->loops;
    const uint64_t sample = SampleAt(offset, &loops);
    if (sample >= row.samples)
        return true;
    const uint32_t sampleBytes = row.channels * static_cast<uint32_t>(sizeof(int16_t));
    const uint64_t left = (row.samples - sample) * sampleBytes;
    return read->arriving.Ready(samples.data + sample * sampleBytes) >= std::min<uint64_t>(left, row.rate * sampleBytes);
}

void Wave::Start(uint32_t offset)
{
    if (finished)
        return;
    started = true;
    startTime = sound->Now();
    loopsLeft = def->loops;
    if (def->hasEffects)
        ApplyEffects(false);
    if (!Submit(offset))
        finished = true;
}

void Wave::Stop(bool immediate)
{
    if (finished)
        return;
    const bool release = !immediate && (((def->flags & kPlayRelease) && def->loops) || track->HasRelease());
    if (!started || !release)
    {
        finished = true;
        ReleaseVoice();
    }
    else if (def->flags & kPlayRelease)
    {
        loopsLeft = 0;
        if (voice)
            voice->SetLoopCount(0);
    }
}

void Wave::Update(float volume, float pitch)
{
    if (waiting && Poll())
    {
        waiting = false;
        if (!finished && !Submit(0))
            finished = true;
    }
    if (read && read->state == StreamRead::State::Failed) // the rest of what plays won't come
        finished = true;
    if (finished)
    {
        ReleaseVoice();
        return;
    }
    if (!voice)
        return;
    voice->SetVolume(volume);
    voice->SetPitch(pitch);
    if (!running)
    {
        running = true;
        voice->Start();
    }
}

void Wave::SetPaused(bool pause)
{
    if (voice)
        voice->SetPaused(pause);
}

void Wave::Connect()
{
    if (voice)
        sound->Owner().Outputs().Connect(voice);
}

void Wave::ReleaseVoice()
{
    if (voice)
    {
        voice->Stop(kStopNow);
        voice->FlushPackets();
        voice->Release();
        voice = nullptr;
    }
    running = false;
    if (finished)
    {
        file = nullptr;
        read.reset();
    }
}

uint32_t Wave::Duration() const
{
    if (def->loops == kLoopsForever)
        return kEndless;
    if (!row.rate)
        return 0;
    const uint64_t samples = row.samples + uint64_t{def->loops} * LoopLength(row);
    return static_cast<uint32_t>(std::min<uint64_t>(samples * 1000 / row.rate, kEndless));
}

void Wave::OnVoiceEvent(void* context, SourceEvent event, void*, int32_t status)
{
    auto* const wave = static_cast<Wave*>(context);
    if (event == SourceEvent::PacketDone)
        wave->OnPacketDone(status);
    else if (event == SourceEvent::Loop && wave->def->hasEffects)
        wave->ApplyEffects(true);
}

// The end of the wave, or of one time round when each plays another variation.
void Wave::OnPacketDone(int32_t status)
{
    if (finished)
        return;
    if (status < 0 || !def->newOnLoop || !loopsLeft || Prepare(0) < 0)
    {
        finished = true;
        return;
    }
    if (loopsLeft != kLoopsForever)
        --loopsLeft;
    if (def->hasEffects)
        ApplyEffects(true);
    waiting = !file;
    if (!waiting && !Submit(0))
        finished = true;
}

// Rolls a pitch and a volume for the track; going round a loop only does those marked for it.
void Wave::ApplyEffects(bool looping)
{
    const EffectVariation& effects = def->effects;
    Engine& engine = sound->Owner().Owner();
    if ((effects.flags & kVaryPitch) && (!looping || (effects.flags & kVaryPitchOnLoop)))
    {
        const int32_t now = OctavesToCents(track->pitch);
        int32_t cents = engine.Random(effects.pitchMin, effects.pitchMax);
        switch (effects.flags >> 2 & 3)
        {
        case 1:
            cents = now + cents;
            break;
        case 2:
            cents = now - cents;
            break;
        case 3:
            cents = now * cents / 100;
            break;
        default:
            break;
        }
        track->pitch = CentsToOctaves(cents);
    }
    if ((effects.flags & kVaryVolume) && (!looping || (effects.flags & kVaryVolumeOnLoop)))
    {
        const auto level = static_cast<uint8_t>(engine.Random(effects.volumeMin, effects.volumeMax));
        const int32_t now = LinearToDecibels(track->volume);
        const float decibels = static_cast<float>(LinearToDecibels(VolumeByteToLinear(level)));
        switch (effects.flags & 3)
        {
        case 1:
            track->volume = DecibelsToLinear(static_cast<float>(now) + decibels);
            break;
        case 2:
            track->volume = DecibelsToLinear(static_cast<float>(now) - decibels);
            break;
        case 3:
            track->volume = DecibelsToLinear(static_cast<float>(now) * decibels * 0.01f);
            break;
        default:
            track->volume = VolumeByteToLinear(level);
            break;
        }
    }
}

uint64_t Wave::SampleAt(uint32_t offset, uint32_t* loops) const
{
    const uint32_t loopLength = LoopLength(row);
    const uint64_t loopEnd = uint64_t{LoopBegin(row)} + loopLength;
    uint64_t position = uint64_t{offset} * row.rate / 1000;
    if (*loops && position >= loopEnd)
    {
        uint64_t passes = (position - loopEnd) / loopLength + 1;
        if (*loops != kLoopsForever)
        {
            passes = std::min<uint64_t>(passes, *loops);
            *loops -= static_cast<uint32_t>(passes);
        }
        position -= passes * loopLength;
    }
    return position;
}

// Gives the voice the wave from the offset on, in milliseconds with its loops counted; false when that's past it.
bool Wave::Submit(uint32_t offset)
{
    WaveSamples samples = {};
    if (!file || !FindSamples(file, row, &samples))
        return false;

    const uint32_t loopBegin = LoopBegin(row);
    const uint64_t loopEnd = uint64_t{loopBegin} + LoopLength(row);
    uint32_t loops = def->newOnLoop ? 0 : def->loops;
    const uint64_t position = SampleAt(offset, &loops);
    if (position >= row.samples)
        return false;

    if (voice && !IsSameFormat(voiceFormat, samples.format))
        ReleaseVoice();
    if (!voice)
    {
        SourceVoiceInit init;
        init.format = samples.format;
        init.maxOutputs = kMaxOutputs;
        init.callback = OnVoiceEvent;
        init.context = this;
        if (CreateSourceVoice(init, &voice) < 0)
        {
            voice = nullptr;
            return false;
        }
        voiceFormat = samples.format;
        Connect();
    }

    SourcePacket packet;
    packet.data = samples.data;
    if (read && read->state != StreamRead::State::Done)
        packet.arriving = &read->arriving;
    packet.size = samples.size;
    packet.samples = row.samples;
    packet.playBegin = static_cast<uint32_t>(position);
    if (loops)
    {
        packet.loopBegin = loopBegin;
        packet.loopEnd = static_cast<uint32_t>(loopEnd);
        packet.loopCount = loops == kLoopsForever ? kLoopForever : static_cast<int32_t>(loops);
    }
    return voice->SubmitPacket(packet, !def->newOnLoop) >= 0;
}

const Wave* Track::FirstWave() const
{
    for (const EventInstance& event : events)
        if (event.wave)
            return event.wave.get();
    return nullptr;
}

bool Track::IsPlaying() const
{
    return std::any_of(events.begin(), events.end(), [](const EventInstance& event) {
        return event.wave && event.wave->IsStarted() && !event.wave->IsFinished();
    });
}

bool Track::HasRelease() const
{
    return std::any_of(rpcs.begin(), rpcs.end(), [](const RpcDef* rpc) {
        return rpc->variable == kReleaseTime && rpc->parameter == kRpcVolume;
    });
}

int32_t Sound::Create(Cue* cue_, SoundDef* def_, uint32_t offset_, std::unique_ptr<Sound>* out, uint32_t expected)
{
    const uint32_t start = std::max(offset_, expected);
    std::unique_ptr<Sound> sound(new (std::nothrow) Sound(cue_, def_, 0));
    if (!sound)
        return kOutOfMemory;
    const Settings& settings = cue_->Owner().settings;
    const auto findRpcs = [&settings](const std::vector<uint32_t>& codes) {
        std::vector<const RpcDef*> found;
        for (const uint32_t code : codes)
            if (const auto it = settings.rpcs.find(code); it != settings.rpcs.end())
                found.push_back(&it->second);
        return found;
    };

    sound->rpcs = findRpcs(def_->rpcs);
    sound->tracks.resize(def_->clips.size()); // the waves keep pointers to these
    for (size_t i = 0; i < def_->clips.size(); ++i)
    {
        Track& track = sound->tracks[i];
        track.def = &def_->clips[i];
        track.rpcs = findRpcs(track.def->rpcs);
        track.volume = track.def->volume;
        track.events.resize(track.def->events.size());
        for (size_t j = 0; j < track.events.size(); ++j)
        {
            EventInstance& event = track.events[j];
            event.def = &track.def->events[j];
            event.active = true;
            event.repeatsLeft = event.def->repeats;
            if (event.def->type != EventType::PlayWave)
                continue;
            event.wave = std::make_unique<Wave>(sound.get(), &track, event.def);
            const int32_t result = event.wave->Prepare(start > event.def->time ? start - event.def->time : 0);
            if (result < 0)
                return result;
        }
    }
    if (offset_)
    {
        sound->SetOffset(offset_);
        if (!sound->offset)
            return kInvalidTimeOffset;
    }
    *out = std::move(sound);
    return kOk;
}

Sound::~Sound()
{
    Finish();
}

void Sound::SetOffset(uint32_t milliseconds)
{
    offset = milliseconds < Duration() ? milliseconds : 0;
}

bool Sound::HasDataAt(uint32_t milliseconds) const
{
    for (const Track& track : tracks)
        for (const EventInstance& event : track.events)
            if (event.wave && !event.wave->HasDataAt(milliseconds > event.def->time ? milliseconds - event.def->time : 0))
                return false;
    return true;
}

uint32_t Sound::Duration() const
{
    uint32_t longest = 0;
    for (const Track& track : tracks)
    {
        for (const EventInstance& event : track.events)
        {
            const uint32_t length = event.wave ? event.wave->Duration() : event.def->duration;
            longest = std::max(longest, length == kEndless ? kEndless : event.def->time + length);
        }
    }
    return longest;
}

bool Sound::Uses(const WaveBank* bank) const
{
    for (const Track& track : tracks)
        for (const EventInstance& event : track.events)
            if (event.wave && !event.wave->IsFinished() && event.wave->Uses(bank))
                return true;
    return false;
}

void Sound::Play()
{
    if (state != State::Prepared)
        return;
    for (Track& track : tracks)
    {
        for (EventInstance& event : track.events)
        {
            event.time = static_cast<double>(event.def->time) - offset;
            if (event.def->randomTime)
                event.time += cue->Owner().Random(0, event.def->randomTime);
        }
    }
    time = 0.0;
    state = State::Playing;
    Count(1);
}

void Sound::Stop(bool immediate)
{
    if (!IsActive())
    {
        Finish();
        return;
    }
    for (Track& track : tracks)
        StopTrack(track, immediate);
    state = State::Stopping;
    if (HasFinished())
        Finish();
}

void Sound::Update(float milliseconds)
{
    if (state == State::Preparing)
    {
        bool ready = true;
        for (Track& track : tracks)
            for (EventInstance& event : track.events)
                if (event.wave && !event.wave->Poll())
                    ready = false;
        if (ready)
            state = State::Prepared;
        return;
    }
    if (!IsActive())
        return;
    if (fader.Step(milliseconds))
    {
        Finish();
        return;
    }
    for (Track& track : tracks)
        if (!track.finished)
            RunTrack(track, milliseconds);
    Mix();
    if (HasFinished())
        Finish();
    time += milliseconds;
}

void Sound::RunTrack(Track& track, float milliseconds)
{
    bool busy = false;
    for (EventInstance& event : track.events)
    {
        if (event.ramping)
            RunRamp(track, event, milliseconds);
        if (event.active && !track.finished && time >= event.time)
            RunEvent(track, event);
        busy = busy || event.active || event.ramping;
    }
    if (!track.IsPlaying() && (track.stopping || !busy))
        track.finished = true;
}

void Sound::RunEvent(Track& track, EventInstance& event)
{
    const EventDef& eventDef = *event.def;
    const double late = event.time < 0.0 ? -event.time : 0.0; // the offset is past it
    event.active = event.repeatsLeft != 0;
    if (event.repeatsLeft)
    {
        if (event.repeatsLeft != kForEver)
            --event.repeatsLeft;
        event.time += eventDef.interval;
        if (eventDef.randomRepeats && eventDef.randomTime)
            event.time += cue->Owner().Random(0, eventDef.randomTime);
    }

    switch (eventDef.type)
    {
    case EventType::Stop:
        if (eventDef.flags & kStopCueEvent)
            cue->RequestStop((eventDef.flags & kStopImmediateEvent) != 0);
        else
            StopTrack(track, (eventDef.flags & kStopImmediateEvent) != 0);
        break;
    case EventType::PlayWave:
        if (event.wave && !track.stopping)
            event.wave->Start(static_cast<uint32_t>(late));
        break;
    case EventType::Pitch:
    case EventType::Volume:
    {
        if (eventDef.flags & kRampEvent)
        {
            event.ramping = true;
            event.value = eventDef.value;
            event.slope = eventDef.slope;
            event.left = eventDef.duration;
            SetTrack(track, eventDef.type, event.value);
            if (late > 0.0)
                RunRamp(track, event, std::min(static_cast<float>(late), event.left));
            break;
        }
        Engine& engine = cue->Owner();
        float value = eventDef.value;
        if (eventDef.source == kFromVariable)
        {
            value = 0.0f;
            engine.GetGlobalVariable(eventDef.variable, &value);
        }
        else if (eventDef.source != kConstant)
        {
            value = engine.RandomFloat(eventDef.value, eventDef.valueMax);
        }
        const auto now = static_cast<float>(eventDef.type == EventType::Volume ? LinearToDecibels(track.volume)
                                                                              : OctavesToCents(track.pitch));
        switch (eventDef.operation)
        {
        case 1:
            value = now + value;
            break;
        case 2:
            value = now - value;
            break;
        case 3:
            value = now * value * 0.01f;
            break;
        default:
            break;
        }
        SetTrack(track, eventDef.type, value);
        break;
    }
    case EventType::Marker:
        cue->Owner().Notify(kNotifyMarker, cue, cue->Bank(), nullptr, eventDef.marker);
        break;
    }
}

void Sound::RunRamp(Track& track, EventInstance& event, float milliseconds)
{
    event.value += event.slope * milliseconds;
    event.slope += event.def->slopeDelta * milliseconds;
    event.left -= milliseconds;
    if (event.left <= 0.0f)
        event.ramping = false;
    SetTrack(track, event.def->type, event.value);
}

void Sound::SetTrack(Track& track, EventType type, float value)
{
    if (type == EventType::Volume)
        track.volume = DecibelsToLinear(value);
    else
        track.pitch = CentsToOctaves(static_cast<int32_t>(value));
}

// Without a release the track is cut off; with one it plays on until the curve's end.
void Sound::StopTrack(Track& track, bool immediate)
{
    if (track.finished || (track.stopping && !immediate))
        return;
    if (!track.stopping)
        track.stopTime = time;
    track.stopping = true;
    for (EventInstance& event : track.events)
        if (event.wave)
            event.wave->Stop(immediate);
    if (!track.IsPlaying())
        track.finished = true;
}

void Sound::SetPaused(bool pause)
{
    for (Track& track : tracks)
        for (EventInstance& event : track.events)
            if (event.wave)
                event.wave->SetPaused(pause);
}

void Sound::Connect()
{
    for (Track& track : tracks)
        for (EventInstance& event : track.events)
            if (event.wave)
                event.wave->Connect();
}

// The curves, the faders and the categories, down to each voice.
void Sound::Mix()
{
    const Engine& engine = cue->Owner();
    const auto evaluate = [this](const std::vector<const RpcDef*>& curves, const Track* track, float* volume,
                                 float* pitch) {
        bool released = false;
        for (const RpcDef* rpc : curves)
        {
            bool applies = true;
            const float input = RpcInput(*rpc, track, &applies);
            if (!applies)
                continue;
            const float output = rpc->Evaluate(input);
            if (rpc->parameter == kRpcVolume)
                *volume *= DecibelsToLinear(output);
            else if (rpc->parameter == kRpcPitch)
                *pitch += CentsToOctaves(static_cast<int32_t>(output));
            if (track && rpc->variable == kReleaseTime && rpc->parameter == kRpcVolume)
                released = released || rpc->IsPastEnd(input);
        }
        return released;
    };

    float volume = cue->FadeVolume() * fader.Volume() * def->volume * engine.CategoryVolume(def->category);
    float pitch = def->pitch;
    evaluate(rpcs, nullptr, &volume, &pitch);
    for (Track& track : tracks)
    {
        float trackVolume = volume * track.volume;
        float trackPitch = pitch + track.pitch;
        if (evaluate(track.rpcs, &track, &trackVolume, &trackPitch))
            StopTrack(track, true);
        for (EventInstance& event : track.events)
            if (event.wave)
                event.wave->Update(trackVolume, trackPitch);
    }
}

// XACT's own times count from the track's wave; a curve of the sound's follows its first track.
float Sound::RpcInput(const RpcDef& rpc, const Track* track, bool* applies) const
{
    if (rpc.variable != kAttackTime && rpc.variable != kReleaseTime)
        return cue->Variable(rpc.variable);
    if (!track && !tracks.empty())
        track = &tracks.front();
    if (rpc.variable == kReleaseTime)
    {
        *applies = track && track->stopping;
        return *applies ? static_cast<float>(time - track->stopTime) : 0.0f;
    }
    const Wave* const wave = track ? track->FirstWave() : nullptr;
    return wave && wave->IsStarted() ? static_cast<float>(time - wave->StartTime()) : 0.0f;
}

bool Sound::HasFinished() const
{
    return std::all_of(tracks.begin(), tracks.end(), [](const Track& track) { return track.finished; });
}

void Sound::Finish()
{
    if (state == State::Stopped)
        return;
    for (Track& track : tracks)
    {
        track.finished = true;
        for (EventInstance& event : track.events)
        {
            event.active = false;
            event.ramping = false;
            if (event.wave)
            {
                event.wave->Stop(true);
                event.wave->ReleaseVoice();
            }
        }
    }
    state = State::Stopped;
    Count(-1);
}

void Sound::Count(int32_t change)
{
    if (counted == (change > 0))
        return;
    counted = change > 0;
    cue->Owner().CountCategory(def->category, change);
}
} // namespace audio::xact
