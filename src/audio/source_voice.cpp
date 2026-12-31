#include "audio/mixer.h"
#include "audio/xma.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>

#include "libraries/xaudio.h"

namespace audio
{
namespace
{
// A source voice's own state, beside the bits in voices.h.
constexpr uint8_t kFresh = 2;       // starts at its volume, not from the last one
constexpr uint8_t kEndOfStream = 8; // stops once the queue is empty

constexpr uint32_t kFadeFrames = 10;
constexpr uint32_t kDefaultPackets = 2;
constexpr int32_t kMaxLoops = 255;
constexpr float kMaxRate = 4.0e9f;
constexpr int64_t kOne = int64_t{1} << 32; // positions between samples are 32.32
constexpr float kFraction = 1.0f / 2147483648.0f;

int32_t ClampLoops(int32_t loops)
{
    return loops < 0 || loops > kMaxLoops ? kLoopForever : loops;
}
} // namespace

uint32_t ArrivingData::Ready(const uint8_t* from) const
{
    auto place = static_cast<uint32_t>(from - bytes);
    uint32_t ready = 0;
    for (size_t i = 0; i < ranges.size();)
    {
        const Range& range = ranges[i++];
        if (place < range.begin || place >= range.end)
            continue;
        if (range.at > place)
            ready += range.at - place;
        if (range.at < range.end)
            break;
        place = range.end; // on into whichever range follows it
        i = 0;
    }
    return ready;
}

// What a source voice plays: its packets, resampled to the mixer's rate.
class SourceStream
{
public:
    explicit SourceStream(const SourceVoiceInit& init)
        : format(init.format), maxPackets(init.maxPackets ? init.maxPackets : kDefaultPackets),
          callback(init.callback), context(init.context)
    {
        SetRatio(1.0f);
    }

    int32_t Submit(const SourcePacket& submitted, bool endOfStream);
    void Discontinuity()
    {
        if (!packets.empty())
            state |= kEndOfStream;
    }
    void Flush();
    void Close() // no callbacks from here on
    {
        callback = nullptr;
        Flush();
    }

    void Start();
    void Stop(bool now);
    bool IsPlaying() const { return (state & kVoicePlaying) != 0; }
    void SetRatio(float ratio);
    void Render(float* out);

    uint32_t GetPosition() const { return packets.empty() ? 0 : packets.front().position; }
    int32_t GetLoops() const { return packets.empty() ? 0 : packets.front().loops; }
    void SetLoops(int32_t loops);
    uint32_t GetQueued() const { return static_cast<uint32_t>(packets.size()); }
    void* GetContext() const { return context; }
    bool IsXma() const { return format.format == SampleFormat::Xma2; }

    uint8_t state = kVoicePacketFree;
    bool paused = false;
    float targetVolume = 1.0f;
    uint64_t played = 0;

private:
    struct Packet
    {
        const uint8_t* data;
        const ArrivingData* arriving;
        void* context;
        uint32_t position;
        uint32_t playEnd;
        uint32_t loopBegin;
        uint32_t loopEnd;
        int32_t loops;                     // left
        std::unique_ptr<XmaReader> reader; // for XMA
        uint32_t readerAt;                 // the sample it reads next
    };

    void StopNow() { state &= static_cast<uint8_t>(kEndOfStream | kVoicePacketFree); }
    void DropInput()
    {
        inputAt = 0;
        inputCount = 0;
    }
    void Call(SourceEvent event, void* packetContext, int32_t status) const
    {
        if (callback)
            callback(context, event, packetContext, status);
    }
    bool FillInput();
    void ReadPcm(const Packet& packet, uint32_t count);
    void Resample(float* out, uint32_t* done, float goal);
    void PassEnd();
    void FinishPacket(int32_t status);

    SourceFormat format;
    uint32_t maxPackets;
    SourceCallback callback;
    void* context;
    std::deque<Packet> packets;

    uint32_t fadeFrames = 0; // left while stopping
    float volume = 1.0f;     // where the last frame's ramp ended
    int64_t step = kOne;     // the source's samples for each of the mixer's
    int64_t phase = 0;       // from the next input sample to the next output one; down to -1, from the last sample
    float last[kMaxChannels] = {}; // the sample before the input's

    // Samples read from the current packet, which starts at its position. They never pass its end or its loop's.
    uint32_t inputAt = 0;
    uint32_t inputCount = 0;
    float input[kMaxChannels][kFrameSamples] = {};
};

int32_t SourceStream::Submit(const SourcePacket& submitted, bool endOfStream)
{
    uint32_t samples = submitted.samples;
    if (!IsXma())
    {
        const uint32_t held = submitted.size / (format.channels * (format.format == SampleFormat::Pcm16 ? 2u : 1u));
        samples = samples ? std::min(samples, held) : held;
    }
    const uint32_t playEnd = submitted.playEnd ? std::min(submitted.playEnd, samples) : samples;
    const uint32_t loopEnd = submitted.loopEnd ? std::min(submitted.loopEnd, samples) : samples;
    const int32_t loops = ClampLoops(submitted.loopCount);
    if (!submitted.data || submitted.playBegin >= playEnd || (loops != 0 && submitted.loopBegin >= loopEnd))
        return kInvalidArg;
    if (packets.size() >= maxPackets)
        return kOutOfMemory;

    std::unique_ptr<XmaReader> reader;
    if (IsXma())
    {
        reader = std::make_unique<XmaReader>(submitted.data, submitted.size, format.channels, format.rate);
        if (loops != 0)
            reader->Remember(submitted.loopBegin);
    }
    packets.push_back({static_cast<const uint8_t*>(submitted.data), submitted.arriving, submitted.context,
                       submitted.playBegin, playEnd, submitted.loopBegin, loopEnd, loops, std::move(reader), 0});
    state = static_cast<uint8_t>(state & ~(kEndOfStream | kVoiceStarved));
    if (endOfStream)
        state |= kEndOfStream;
    if (packets.size() >= maxPackets)
        state = static_cast<uint8_t>(state & ~kVoicePacketFree);
    return kOk;
}

void SourceStream::Flush()
{
    packets.clear();
    DropInput();
    state |= kVoicePacketFree;
}

void SourceStream::Start()
{
    if (!IsPlaying())
        state |= kVoicePlaying | kFresh;
    else if (state & kVoiceStopping)
        state = static_cast<uint8_t>((state & ~kVoiceStopping) | kFresh);
}

void SourceStream::Stop(bool now)
{
    if (now || (state & (kFresh | kVoiceStarved)))
    {
        StopNow();
    }
    else if (IsPlaying() && !(state & kVoiceStopping))
    {
        state |= kVoiceStopping;
        fadeFrames = kFadeFrames;
    }
}

// The rate is a whole number, as on the Xbox.
void SourceStream::SetRatio(float ratio)
{
    const float wanted = std::min(static_cast<float>(format.rate) * ratio, kMaxRate);
    const uint32_t rate = wanted > 0.0f ? static_cast<uint32_t>(wanted) : 0;
    const float perSample = static_cast<float>(rate) / static_cast<float>(kMixRate);
    step = static_cast<int64_t>(static_cast<double>(perSample) * static_cast<double>(kOne));
}

void SourceStream::SetLoops(int32_t loops)
{
    if (packets.empty())
        return;
    Packet& packet = packets.front();
    packet.loops = packet.loopBegin < packet.loopEnd ? ClampLoops(loops) : 0;
    if (packet.loops != 0 && packet.position < packet.loopEnd) // what's read may go on past the loop
        inputCount = std::min(inputCount, inputAt + (packet.loopEnd - packet.position));
}

void SourceStream::ReadPcm(const Packet& packet, uint32_t count)
{
    const uint32_t channels = format.channels;
    const size_t first = size_t{packet.position} * channels;
    if (format.format == SampleFormat::Pcm16)
    {
        const uint8_t* const from = packet.data + first * 2;
        for (uint32_t i = 0; i < count * channels; ++i)
        {
            int16_t sample;
            std::memcpy(&sample, from + size_t{i} * 2, sizeof(sample));
            input[i % channels][i / channels] = static_cast<float>(sample) * (1.0f / 32768.0f);
        }
        return;
    }
    const uint8_t* const from = packet.data + first;
    for (uint32_t i = 0; i < count * channels; ++i)
        input[i % channels][i / channels] = static_cast<float>(from[i] - 128) * (1.0f / 128.0f);
}

// Reads on from the packet's position. False when nothing was left there, and the packet has looped or finished,
// or with kVoiceStarved set when what's next hasn't arrived.
bool SourceStream::FillInput()
{
    DropInput();
    Packet& packet = packets.front();
    const uint32_t end = packet.loops != 0 && packet.position < packet.loopEnd ? packet.loopEnd : packet.playEnd;
    if (packet.position >= end)
    {
        PassEnd();
        return false;
    }
    uint32_t count = std::min(end - packet.position, kFrameSamples);
    if (!packet.reader)
    {
        if (packet.arriving)
        {
            const uint32_t sampleBytes = format.channels * (format.format == SampleFormat::Pcm16 ? 2u : 1u);
            count = std::min(count, packet.arriving->Ready(packet.data + size_t{packet.position} * sampleBytes) / sampleBytes);
            state = static_cast<uint8_t>(count ? state & ~kVoiceStarved : state | kVoiceStarved);
            if (!count)
                return false;
        }
        ReadPcm(packet, count);
        inputCount = count;
        return true;
    }

    if (packet.readerAt != packet.position)
        packet.reader->Seek(packet.position);
    inputCount = packet.reader->Read(input[0], kFrameSamples, count);
    packet.readerAt = packet.position + inputCount;
    if (inputCount != 0)
    {
        AudioEngine::Get().GetFrameCounts().xmaSamplesReady += static_cast<int32_t>(inputCount);
        return true;
    }
    // The data ends early.
    if (packet.loops != 0 && packet.position > packet.loopBegin && packet.position < packet.loopEnd)
    {
        packet.loopEnd = packet.position;
        PassEnd();
    }
    else
    {
        FinishPacket(packet.reader->IsDamaged() ? kStatusBadData : kOk);
    }
    return false;
}

// At the end of the packet or its loop.
void SourceStream::PassEnd()
{
    Packet& packet = packets.front();
    if (packet.loops != 0 && packet.position == packet.loopEnd)
    {
        if (packet.loops != kLoopForever)
            --packet.loops;
        packet.position = packet.loopBegin;
        Call(SourceEvent::Loop, packet.context, kOk);
    }
    else if (packet.position >= packet.playEnd)
    {
        FinishPacket(kOk);
    }
}

void SourceStream::FinishPacket(int32_t status)
{
    void* const packetContext = packets.front().context;
    packets.pop_front();
    DropInput();
    state |= kVoicePacketFree;
    Call(SourceEvent::PacketDone, packetContext, status);
}

// Makes output from the input until either runs out, going between samples in a straight line.
void SourceStream::Resample(float* out, uint32_t* done, float goal)
{
    const uint32_t count = inputCount - inputAt;
    const uint32_t wanted = kFrameSamples - *done;
    const int64_t end = int64_t{count - 1} * kOne; // from here on the next input is needed
    uint32_t made = 0;
    if (phase < end)
    {
        made = wanted;
        if (step > 0)
            made = static_cast<uint32_t>(std::min<int64_t>((end - phase + step - 1) / step, wanted));
    }

    const float change = (goal - volume) / static_cast<float>(wanted);
    float reached = volume;
    for (uint32_t channel = 0; channel < format.channels; ++channel)
    {
        const float* const from = input[channel] + inputAt;
        float* const to = out + size_t{channel} * kFrameSamples + *done;
        int64_t at = phase;
        reached = volume;
        for (uint32_t i = 0; i < made; ++i)
        {
            const int64_t index = at >> 32;
            const float before = index < 0 ? last[channel] : from[index];
            const float after = from[index + 1];
            const float between = static_cast<float>(static_cast<uint32_t>(at) >> 1) * kFraction;
            to[i] = reached * (before + between * (after - before));
            reached += change;
            at += step;
        }
    }
    volume = reached;
    phase += step * made;
    *done += made;

    uint32_t used = count;
    if (*done == kFrameSamples)
        used = static_cast<uint32_t>(std::clamp<int64_t>(phase >> 32, 0, count));
    if (used != 0)
    {
        for (uint32_t channel = 0; channel < format.channels; ++channel)
            last[channel] = input[channel][inputAt + used - 1];
        phase -= int64_t{used} * kOne;
    }
    inputAt += used;
    packets.front().position += used;
    played += used;
    if (IsXma())
        AudioEngine::Get().GetFrameCounts().xmaSamplesUsed += static_cast<int32_t>(used);
}

// The next frame, into a cleared buffer. Any callback in here can submit, flush, stop or release.
void SourceStream::Render(float* out)
{
    if (state & kFresh)
    {
        state = static_cast<uint8_t>(state & ~kFresh);
        volume = targetVolume;
        phase = 0;
        std::fill(std::begin(last), std::end(last), 0.0f);
    }
    const bool fading = (state & kVoiceStopping) != 0;
    if (fading)
        --fadeFrames;
    const float fadeGoal = fadeFrames ? volume * 0.5f : 0.0f;

    uint32_t done = 0;
    while (done < kFrameSamples && IsPlaying() && !paused)
    {
        if (packets.empty())
        {
            if (state & kEndOfStream)
            {
                StopNow();
                Call(SourceEvent::StreamEnd, nullptr, kOk);
            }
            else
            {
                state |= kVoiceStarved;
            }
            break;
        }
        if (inputAt == inputCount && !FillInput())
        {
            if (state & kVoiceStarved)
                break;
            continue;
        }
        Resample(out, &done, fading ? fadeGoal : targetVolume);
        if (inputAt == inputCount)
            PassEnd();
    }
    if (fading && fadeFrames == 0 && (state & kVoiceStopping))
        StopNow();
}

SourceVoice::SourceVoice(const SourceVoiceInit& init)
    : IXAudioSubmixVoice(VoiceType::Source, init.format.channels), stream(std::make_unique<SourceStream>(init))
{
}

SourceVoice::~SourceVoice() = default;

void SourceVoice::Close()
{
    stream->Close();
    IXAudioSubmixVoice::Close();
}

int32_t SourceVoice::SubmitPacket(const SourcePacket& packet, bool endOfStream)
{
    MixerLock lock;
    return stream->Submit(packet, endOfStream);
}

void SourceVoice::Discontinuity()
{
    MixerLock lock;
    stream->Discontinuity();
}

void SourceVoice::FlushPackets()
{
    MixerLock lock;
    stream->Flush();
}

int32_t SourceVoice::Start()
{
    MixerLock lock;
    stream->Start();
    return IXAudioSubmixVoice::Start();
}

// Without kStopNow the voice itself stops after the stream has faded out, and then its effects' tail runs.
int32_t SourceVoice::Stop(uint32_t stopFlags)
{
    MixerLock lock;
    const bool now = (stopFlags & kStopNow) != 0;
    stream->Stop(now);
    return now ? IXAudioSubmixVoice::Stop(stopFlags) : kOk;
}

void SourceVoice::SetPaused(bool pause)
{
    MixerLock lock;
    stream->paused = pause;
}

uint8_t SourceVoice::GetVoiceState()
{
    MixerLock lock;
    return static_cast<uint8_t>(flags | stream->state);
}

void SourceVoice::SetVolume(float volume)
{
    MixerLock lock;
    stream->targetVolume = volume;
}

float SourceVoice::GetVolume() const
{
    MixerLock lock;
    return stream->targetVolume;
}

void SourceVoice::SetPitch(float octaves)
{
    SetFrequencyRatio(std::pow(2.0f, octaves));
}

void SourceVoice::SetFrequencyRatio(float ratio)
{
    MixerLock lock;
    stream->SetRatio(ratio);
}

uint64_t SourceVoice::GetSamplesPlayed() const
{
    MixerLock lock;
    return stream->played;
}

void SourceVoice::ResetSamplesPlayed()
{
    MixerLock lock;
    stream->played = 0;
}

uint32_t SourceVoice::GetPosition() const
{
    MixerLock lock;
    return stream->GetPosition();
}

int32_t SourceVoice::GetLoopCount() const
{
    MixerLock lock;
    return stream->GetLoops();
}

void SourceVoice::SetLoopCount(int32_t loops)
{
    MixerLock lock;
    stream->SetLoops(loops);
}

uint32_t SourceVoice::GetQueuedPackets() const
{
    MixerLock lock;
    return stream->GetQueued();
}

void* SourceVoice::GetContext() const
{
    return stream->GetContext();
}

void SourceVoice::ProcessFrame()
{
    if (stream->paused || !RunTail())
        return;
    if (!stream->IsPlaying() && !(flags & kVoiceStopping))
        IXAudioSubmixVoice::Stop(0);
    ClearBuffer();
    if (stream->IsPlaying())
    {
        stream->Render(buffer);
        if (!IsActive()) // stopped or released by a callback
            return;
    }
    RunVoice();
    XAudioVoiceCounts& counts = AudioEngine::Get().GetFrameCounts();
    ++counts.source;
    ++(stream->IsXma() ? counts.xma : counts.pcm);
}

namespace
{
// What a movie has queued: a block for each of the voice's packets.
struct PcmQueue
{
    std::deque<std::vector<int16_t>> blocks;
    uint64_t frames = 0; // queued so far
    uint32_t channels = 0;
};

void OnPcmEvent(void* context, SourceEvent event, void*, int32_t)
{
    if (event == SourceEvent::PacketDone)
        static_cast<PcmQueue*>(context)->blocks.pop_front();
}

PcmQueue& GetPcmQueue(const SourceVoice* voice)
{
    return *static_cast<PcmQueue*>(voice->GetContext());
}
} // namespace

void* CreatePcmVoice(uint32_t channels, uint32_t sampleRate)
{
    if (channels == 0 || channels > kMaxChannels || sampleRate == 0)
        return nullptr;
    AudioEngine& engine = AudioEngine::Get();
    if (engine.AddPcmVoice() < 0)
        return nullptr;

    auto queue = std::make_unique<PcmQueue>();
    queue->channels = channels;
    SourceVoiceInit init;
    init.format = {SampleFormat::Pcm16, static_cast<uint8_t>(channels), sampleRate};
    init.maxPackets = 0xFFFF;
    init.callback = OnPcmEvent;
    init.context = queue.get();
    SourceVoice* voice = nullptr;
    {
        MixerLock lock;
        if (engine.CreateSourceVoice(init, &voice) >= 0)
        {
            voice->SetPaused(true);
            voice->Start();
            queue.release(); // the voice's now
        }
    }
    if (!voice)
        engine.RemovePcmVoice();
    return voice;
}

void DestroyPcmVoice(void* voice)
{
    if (!voice)
        return;
    {
        MixerLock lock;
        auto* const source = static_cast<SourceVoice*>(voice);
        const std::unique_ptr<PcmQueue> queue(&GetPcmQueue(source));
        source->Release();
    }
    AudioEngine::Get().RemovePcmVoice();
}

void QueuePcm(void* voice, const int16_t* samples, uint32_t frames)
{
    if (frames == 0)
        return;
    auto* const source = static_cast<SourceVoice*>(voice);
    PcmQueue& queue = GetPcmQueue(source);
    std::vector<int16_t> block(samples, samples + size_t{frames} * queue.channels);
    SourcePacket packet;
    packet.data = block.data();
    packet.size = static_cast<uint32_t>(block.size() * sizeof(int16_t));

    MixerLock lock;
    if (source->SubmitPacket(packet, false) < 0)
        return;
    queue.blocks.push_back(std::move(block)); // which leaves its samples where they are
    queue.frames += frames;
}

uint32_t PcmFramesQueued(void* voice)
{
    MixerLock lock;
    const auto* const source = static_cast<const SourceVoice*>(voice);
    return static_cast<uint32_t>(GetPcmQueue(source).frames - source->GetSamplesPlayed());
}

uint64_t PcmFramesPlayed(void* voice)
{
    return static_cast<const SourceVoice*>(voice)->GetSamplesPlayed();
}

void PausePcmVoice(void* voice, bool paused)
{
    static_cast<SourceVoice*>(voice)->SetPaused(paused);
}
} // namespace audio

// 0x82231668. Only source voices have a volume, and a movie without sound has no voice.
int32_t XAudioSourceVoice_SetVolume(void* voice, float volume)
{
    if (!voice)
        return audio::kOk;
    static_cast<audio::SourceVoice*>(voice)->SetVolume(volume);
    return audio::kOk;
}
