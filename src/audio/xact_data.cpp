#include "audio/xact_data.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <iterator>
#include <utility>

namespace audio::xact
{
namespace
{
constexpr uint32_t kSettingsMagic = 0x46534758;  // "FSGX"
constexpr uint32_t kSoundBankMagic = 0x4B424453; // "KBDS"
constexpr uint16_t kContentVersion = 43;
constexpr uint32_t kNoOffset = 0xFFFFFFFF;
constexpr int32_t kLoudest = 6400;  // hundredths of a decibel
constexpr int32_t kSilence = -9600;

// Reads of a big-endian image; past its end they give 0 and are remembered.
class Image
{
public:
    Image(const void* data_, uint32_t size_) : data(static_cast<const uint8_t*>(data_)), size(size_) {}

    uint8_t U8(uint32_t at) const { return Has(at, 1) ? data[at] : uint8_t{0}; }
    uint16_t U16(uint32_t at) const
    {
        return Has(at, 2) ? static_cast<uint16_t>(data[at] << 8 | data[at + 1]) : uint16_t{0};
    }
    int16_t S16(uint32_t at) const { return static_cast<int16_t>(U16(at)); }
    uint32_t U32(uint32_t at) const { return uint32_t{U16(at)} << 16 | U16(at + 2); }
    float F32(uint32_t at) const { return std::bit_cast<float>(U32(at)); }
    std::string Text(uint32_t at, uint32_t most) const // up to a null byte
    {
        std::string text;
        while (most-- && at < size && data[at])
            text += static_cast<char>(data[at++]);
        return text;
    }
    bool Failed() const { return failed; }

private:
    bool Has(uint32_t at, uint32_t bytes) const
    {
        if (at <= size && bytes <= size - at)
            return true;
        failed = true;
        return false;
    }

    const uint8_t* data;
    uint32_t size;
    mutable bool failed = false;
};

constexpr uint8_t Bits(uint32_t value, uint32_t shift, uint32_t mask)
{
    return static_cast<uint8_t>(value >> shift & mask);
}

VariationMode ReadMode(uint16_t flags)
{
    return static_cast<VariationMode>(std::min<uint8_t>(Bits(flags, 0, 7), 4));
}

// XACT draws by an entry's upper weight, and leaves none without a chance.
uint16_t Weight(uint8_t upper)
{
    return static_cast<uint16_t>(upper + 1);
}

InstanceLimit ReadLimit(const Image& image, uint32_t at, uint8_t flags)
{
    InstanceLimit limit;
    limit.max = image.U8(at);
    limit.fadeIn = image.U16(at + 1);
    limit.fadeOut = image.U16(at + 3);
    limit.curve = static_cast<FadeCurve>(flags & 3);
    const uint8_t behaviour = Bits(flags, 3, 7);
    if (behaviour > static_cast<uint8_t>(LimitBehaviour::ReplaceLowestPriority))
        limit.max = kUnlimited;
    else
        limit.behaviour = static_cast<LimitBehaviour>(behaviour);
    return limit;
}

// x and y of a cubic Bezier through 0, its two control values and 1.
float Bezier(float a, float b, float t)
{
    const float u = 1.0f - t;
    return 3.0f * u * u * t * a + 3.0f * u * t * t * b + t * t * t;
}

// How far from one point's y to the next's at x of the way between them.
float CurveShape(uint8_t curve, bool rising, float x)
{
    if (curve == 1 || curve == 2)
    {
        constexpr float kThird = 1.0f / 3.0f;
        const bool fast = curve == 1;
        const float x1 = fast ? 0.0f : kThird;
        const float y1 = fast ? kThird : 0.0f;
        const float x2 = fast ? 2.0f * kThird : 1.0f;
        const float y2 = fast ? 1.0f : 2.0f * kThird;
        float low = 0.0f;
        float high = 1.0f;
        float t = 0.5f;
        for (int i = 0; i < 24; ++i)
        {
            const float at = Bezier(x1, x2, t);
            if (std::fabs(at - x) < 0.001f)
                break;
            (at < x ? low : high) = t;
            t = (low + high) * 0.5f;
        }
        return Bezier(y1, y2, t);
    }
    if (curve == 3)
        return rising ? std::sin(std::acos(x - 1.0f)) : 1.0f - std::cos(std::sin(x));
    return x;
}

std::vector<uint32_t> ReadCodes(const Image& image, uint32_t* at)
{
    std::vector<uint32_t> codes(image.U8((*at)++));
    for (uint32_t& code : codes)
    {
        code = image.U32(*at);
        *at += 4;
    }
    return codes;
}

void ReadVariations(const Image& image, uint32_t at, EventDef* event)
{
    const uint16_t flags = image.U16(at);
    event->hasTable = true;
    event->newOnLoop = (flags & 0x40) != 0;
    event->variation.mode = ReadMode(flags);
    event->variation.last = image.U16(at + 4);
    event->waves.resize(image.U16(at + 2));
    at += 8;
    for (WaveVariation& wave : event->waves)
    {
        wave = {image.U16(at), image.U8(at + 2), Weight(image.U8(at + 4))};
        at += 5;
    }
}

EffectVariation ReadEffects(const Image& image, uint32_t at)
{
    return {image.S16(at), image.S16(at + 2), image.U8(at + 4), image.U8(at + 5), image.U8(at + 6)};
}

// Reads the event and moves past it; false when its type isn't one of XACT's.
bool ReadEvent(const Image& image, uint32_t* at, EventDef* event)
{
    const uint32_t begin = *at;
    const uint32_t info = image.U32(begin);
    event->time = info >> 5 & 0xFFFFFF;
    event->randomTime = image.U16(begin + 4);
    event->randomRepeats = (info & 0x80000000) != 0;
    event->flags = image.U8(begin + 7);
    const uint32_t type = info & 31;
    uint32_t size = 0;
    switch (type)
    {
    case 0:
        event->type = EventType::Stop;
        size = 8;
        break;
    case 1:
    case 4:
        event->type = EventType::PlayWave;
        event->waves.push_back({image.U16(begin + 8), image.U8(begin + 10), 1});
        event->loops = image.U8(begin + 11);
        size = 16;
        if (type == 4)
        {
            event->hasEffects = true;
            event->effects = ReadEffects(image, begin + 16);
            size = 23;
        }
        break;
    case 3:
    case 6:
    {
        event->type = EventType::PlayWave;
        event->loops = image.U8(begin + 8);
        uint32_t table = begin + 13;
        if (type == 6)
        {
            event->hasEffects = true;
            event->effects = ReadEffects(image, table);
            table += 7;
        }
        ReadVariations(image, table, event);
        size = table + 8 + 5 * static_cast<uint32_t>(event->waves.size()) - begin;
        break;
    }
    case 7:
    case 8:
    case 16:
    case 17:
        event->type = type == 7 || type == 16 ? EventType::Pitch : EventType::Volume;
        if (event->flags & kRampEvent)
        {
            event->value = image.F32(begin + 8);
            event->slope = image.F32(begin + 12);
            event->slopeDelta = image.F32(begin + 16);
            event->duration = image.U16(begin + 20);
        }
        else
        {
            const uint8_t operation = image.U8(begin + 8);
            event->operation = Bits(operation, 0, 3);
            event->source = Bits(operation, 2, 3);
            event->variable = image.U16(begin + 9);
            event->value = image.F32(begin + 9);
            event->valueMax = image.F32(begin + 13);
        }
        size = 22;
        if (type >= 16)
        {
            event->repeats = image.U16(begin + 22);
            event->interval = image.U16(begin + 24);
            size = 26;
        }
        break;
    case 9:
    case 18:
        event->type = EventType::Marker;
        event->marker = image.U32(begin + 7);
        size = 11;
        if (type == 18)
        {
            event->repeats = image.U16(begin + 11);
            event->interval = image.U16(begin + 13);
            size = 15;
        }
        break;
    default:
        return false;
    }
    *at = begin + size;
    return true;
}

bool ReadClip(const Image& image, uint32_t at, ClipDef* clip)
{
    clip->events.resize(image.U8(at++));
    for (EventDef& event : clip->events)
        if (!ReadEvent(image, &at, &event))
            return false;
    return true;
}

ClipDef OneWaveClip(uint16_t wave, uint8_t bank)
{
    EventDef event;
    event.waves.push_back({wave, bank, 1});
    ClipDef clip;
    clip.events.push_back(std::move(event));
    return clip;
}

bool ReadSound(const Image& image, uint32_t at, SoundDef* sound)
{
    const uint8_t flags = image.U8(at);
    sound->category = image.U16(at + 1);
    sound->volume = VolumeByteToLinear(image.U8(at + 3));
    sound->pitch = CentsToOctaves(image.S16(at + 4));
    sound->priority = image.U8(at + 6);
    at += 9;
    if (flags & 1)
    {
        sound->clips.resize(image.U8(at++));
    }
    else
    {
        sound->clips.push_back(OneWaveClip(image.U16(at), image.U8(at + 2)));
        at += 3;
    }
    if (flags & 0x0E)
    {
        const uint32_t end = at + image.U16(at);
        at += 2;
        if (flags & 2)
            sound->rpcs = ReadCodes(image, &at);
        if (flags & 4)
            for (ClipDef& clip : sound->clips)
                clip.rpcs = ReadCodes(image, &at);
        at = end;
    }
    if (flags & 0x10) // the DSP presets, which this game has none of
        at += image.U16(at);
    if (flags & 1)
    {
        for (ClipDef& clip : sound->clips)
        {
            clip.volume = VolumeByteToLinear(image.U8(at));
            if (!ReadClip(image, image.U32(at + 1), &clip))
                return false;
            at += 5;
        }
    }
    return true;
}

// A sound bank being read: sounds and tables are named by their offsets until each has its index.
class BankReader
{
public:
    BankReader(const Image& image_, SoundBankData* out_) : image(image_), out(out_) {}

    bool ReadCue(uint32_t at, bool complex, CueDef* cue)
    {
        const uint8_t flags = image.U8(at);
        const uint32_t offset = image.U32(at + 1);
        if (flags & 4)
            cue->sound = Sound(offset);
        else
            cue->table = Table(offset);
        if (complex)
        {
            cue->limit = ReadLimit(image, at + 9, image.U8(at + 14));
            if (flags & 2)
                ReadTransitions(image.U32(at + 5), cue);
        }
        return !failed;
    }

private:
    uint32_t Sound(uint32_t offset)
    {
        const auto [it, added] = sounds.try_emplace(offset, static_cast<uint32_t>(out->sounds.size()));
        if (added)
        {
            SoundDef sound;
            if (!ReadSound(image, offset, &sound))
                failed = true;
            out->sounds.push_back(std::move(sound));
        }
        return it->second;
    }

    uint32_t WaveSound(uint16_t wave, uint8_t bank)
    {
        SoundDef sound;
        sound.clips.push_back(OneWaveClip(wave, bank));
        out->sounds.push_back(std::move(sound));
        return static_cast<uint32_t>(out->sounds.size() - 1);
    }

    uint32_t Table(uint32_t offset)
    {
        const auto [it, added] = tables.try_emplace(offset, static_cast<uint32_t>(out->tables.size()));
        if (!added)
            return it->second;

        const uint16_t flags = image.U16(offset);
        const uint8_t type = Bits(flags, 3, 7);
        SoundTable table;
        table.interactive = type == 3;
        table.variation.mode = ReadMode(flags);
        table.variation.last = image.U16(offset + 4);
        table.variable = image.U16(offset + 6);
        const uint16_t count = image.U16(offset + 2);
        uint32_t at = offset + 8;
        for (uint16_t i = 0; i < count && !image.Failed(); ++i)
        {
            SoundVariation entry = {0, 1, 0.0f, 0.0f, false};
            if (type == 0)
            {
                entry.sound = WaveSound(image.U16(at), image.U8(at + 2));
                entry.weight = Weight(image.U8(at + 4));
                at += 5;
            }
            else if (type < 3)
            {
                entry.sound = Sound(image.U32(at));
                entry.weight = Weight(image.U8(at + 5));
                at += 6;
            }
            else if (type == 3)
            {
                entry.sound = Sound(image.U32(at));
                entry.minimum = image.F32(at + 4);
                entry.maximum = image.F32(at + 8);
                entry.linger = image.U32(at + 12) != 0;
                at += 16;
            }
            else
            {
                entry.sound = WaveSound(image.U16(at), image.U8(at + 2));
                at += 3;
            }
            table.entries.push_back(entry);
        }
        out->tables.push_back(std::move(table));
        return it->second;
    }

    void ReadTransitions(uint32_t offset, CueDef* cue)
    {
        static constexpr TransitionSource kSources[] = {
            TransitionSource::Immediate, TransitionSource::Marker,     TransitionSource::MarkerRange,
            TransitionSource::EndOfLoop, TransitionSource::EndOfSound,
        };
        const uint32_t count = image.U32(offset);
        uint32_t at = offset + 4;
        for (uint32_t i = 0; i < count && !image.Failed(); ++i, at += 26)
        {
            TransitionDef transition;
            const uint32_t sound = image.U32(at);
            if (sound != kNoOffset)
                transition.sound = Sound(sound);
            transition.fadeIn = image.U16(at + 20);
            transition.fadeOut = image.U16(at + 22);
            const uint16_t flags = image.U16(at + 24);
            transition.curve = static_cast<FadeCurve>(flags & 3);
            transition.mode = Bits(flags, 2, 7);
            const uint8_t source = Bits(flags, 5, 7);
            if (source < std::size(kSources))
                transition.source = kSources[source];
            transition.destination = Bits(flags, 8, 7);
            cue->transitions.push_back(transition);
        }
    }

    const Image& image;
    SoundBankData* out;
    std::unordered_map<uint32_t, uint32_t> sounds;
    std::unordered_map<uint32_t, uint32_t> tables;
    bool failed = false;
};
} // namespace

float DecibelsToLinear(float hundredths)
{
    const int32_t whole = std::min(static_cast<int32_t>(std::clamp(hundredths, -1.0e6f, 1.0e6f)), kLoudest);
    return static_cast<float>(std::pow(10.0, whole / 2000.0));
}

int32_t LinearToDecibels(float volume)
{
    return volume > 0.0f ? static_cast<int32_t>(std::log10(volume) * 2000.0f) : kSilence;
}

float VolumeByteToLinear(uint8_t volume)
{
    const float part = static_cast<float>(volume) / 255.0f;
    return part * part * 1.99526231f; // 6 dB at the most
}

float CentsToOctaves(int32_t cents)
{
    return static_cast<float>(std::clamp(cents, -2400, 2400)) / 1200.0f;
}

int32_t OctavesToCents(float octaves)
{
    return static_cast<int32_t>(std::clamp(octaves, -2.0f, 2.0f) * 1200.0f);
}

float RpcDef::Evaluate(float x) const
{
    if (points.empty())
        return 0.0f;
    if (x <= points.front().x)
        return points.front().y;
    for (size_t i = 0; i + 1 < points.size(); ++i)
    {
        const RpcPoint& from = points[i];
        const RpcPoint& to = points[i + 1];
        if (x >= to.x)
            continue;
        const float part = (x - from.x) / (to.x - from.x);
        return from.y + (to.y - from.y) * CurveShape(from.curve, to.y >= from.y, part);
    }
    return points.back().y;
}

bool ReadSettings(const void* data, uint32_t size, Settings* out)
{
    const Image image(data, size);
    if (image.U32(0) != kSettingsMagic || image.U16(4) != kContentVersion)
        return false;
    const auto offset = [&image](uint32_t index) { return image.U32(33 + index * 4); };
    const bool named = (image.U8(18) & 1) != 0;

    out->categories.resize(image.U16(19));
    uint32_t at = offset(0);
    uint32_t names = offset(3);
    for (CategoryDef& category : out->categories)
    {
        category.limit = ReadLimit(image, at, image.U8(at + 5));
        category.parent = image.U16(at + 6);
        category.volume = VolumeByteToLinear(image.U8(at + 8));
        category.isPublic = (image.U8(at + 9) & 2) != 0;
        if (named)
            category.name = image.Text(image.U32(names), 255);
        if (category.parent >= out->categories.size())
            category.parent = kNone;
        at += 10;
        names += 6;
    }

    out->variables.resize(image.U16(21));
    at = offset(1);
    names = offset(5);
    for (VariableDef& variable : out->variables)
    {
        variable.flags = image.U8(at);
        variable.initial = image.F32(at + 1);
        variable.minimum = image.F32(at + 5);
        variable.maximum = image.F32(at + 9);
        if (named)
            variable.name = image.Text(image.U32(names), 255);
        at += 13;
        names += 6;
    }

    const uint16_t rpcCount = image.U16(27);
    at = offset(8);
    for (uint16_t i = 0; i < rpcCount && !image.Failed(); ++i)
    {
        RpcDef& rpc = out->rpcs[at];
        rpc.variable = image.U16(at);
        rpc.points.resize(image.U8(at + 2));
        rpc.parameter = image.U16(at + 3);
        at += 5;
        for (RpcPoint& point : rpc.points)
        {
            point = {image.F32(at), image.F32(at + 4), image.U8(at + 8)};
            at += 9;
        }
        if (rpc.variable >= out->variables.size())
            return false;
    }
    return !image.Failed();
}

bool ReadSoundBank(const void* data, uint32_t size, SoundBankData* out)
{
    const Image image(data, size);
    if (image.U32(0) != kSoundBankMagic || image.U16(4) != kContentVersion)
        return false;
    const auto offset = [&image](uint32_t index) { return image.U32(34 + index * 4); };
    constexpr uint32_t kNameBytes = 64;
    out->name = image.Text(74, kNameBytes);
    out->waveBanks.resize(image.U8(27));
    for (uint32_t i = 0; i < out->waveBanks.size(); ++i)
        out->waveBanks[i] = image.Text(offset(6) + i * kNameBytes, kNameBytes);

    BankReader reader(image, out);
    const uint32_t simple = image.U16(19);
    const uint32_t complex = image.U16(21);
    const uint32_t names = offset(8);
    out->cues.resize(simple + complex);
    for (uint32_t i = 0; i < out->cues.size(); ++i)
    {
        CueDef& cue = out->cues[i];
        const bool isComplex = i >= simple;
        const uint32_t at = isComplex ? offset(1) + (i - simple) * 15 : offset(0) + i * 5;
        if (!reader.ReadCue(at, isComplex, &cue) || image.Failed())
            return false;
        if (offset(7) != kNoOffset)
        {
            cue.name = image.Text(image.U32(names + i * 6), 255);
            out->cuesByName.try_emplace(cue.name, static_cast<uint16_t>(i));
        }
        if (cue.table != 0xFFFFFFFF && out->tables[cue.table].interactive)
        {
            const size_t count = out->tables[cue.table].entries.size();
            if (cue.transitions.size() < count * (count + 1))
                return false;
        }
    }
    return !image.Failed();
}
} // namespace audio::xact
