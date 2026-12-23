#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

// XACT's global settings (.xgs) and sound banks (.xsb), version 43, as the Xbox's tools wrote them: big-endian.
// They come out of the cue list asset untouched, so this is where they're turned into the PC's structures.
namespace audio::xact
{
constexpr uint16_t kNone = 0xFFFF;     // no category, variable, cue or variation
constexpr uint8_t kUnlimited = 255;    // instances
constexpr uint8_t kLoopsForever = 255; // of a wave event

float DecibelsToLinear(float hundredths); // of a decibel, 64 dB at most
int32_t LinearToDecibels(float volume);   // in hundredths, -9600 for silence
float VolumeByteToLinear(uint8_t volume);
float CentsToOctaves(int32_t cents); // two octaves either way at most
int32_t OctavesToCents(float octaves);

enum class FadeCurve : uint8_t
{
    Linear,
    Logarithmic,
    Sine, // equal power
};
enum class LimitBehaviour : uint8_t
{
    Fail,
    Queue,
    ReplaceOldest,
    ReplaceQuietest,
    ReplaceLowestPriority,
};
struct InstanceLimit
{
    uint8_t max = kUnlimited;
    uint16_t fadeIn = 0; // both in milliseconds
    uint16_t fadeOut = 0;
    FadeCurve curve = FadeCurve::Linear;
    LimitBehaviour behaviour = LimitBehaviour::Fail;
};

struct CategoryDef
{
    std::string name;
    InstanceLimit limit;
    uint16_t parent;
    float volume;
    bool isPublic;
};

constexpr uint8_t kVariablePublic = 1;
constexpr uint8_t kVariableReadOnly = 2;
constexpr uint8_t kVariableOfCue = 4; // each cue has its own, rather than the engine one
struct VariableDef
{
    std::string name;
    uint8_t flags;
    float initial;
    float minimum;
    float maximum;
};
// The variables XACT sets itself, always the first three.
constexpr uint16_t kNumCueInstances = 0;
constexpr uint16_t kAttackTime = 1;
constexpr uint16_t kReleaseTime = 2;

// A curve from a variable to a volume or a pitch.
struct RpcPoint
{
    float x;
    float y;
    uint8_t curve; // to the next point
};
constexpr uint16_t kRpcVolume = 0; // hundredths of a decibel
constexpr uint16_t kRpcPitch = 1;  // cents
struct RpcDef
{
    uint16_t variable;
    uint16_t parameter;
    std::vector<RpcPoint> points;

    float Evaluate(float x) const;
    bool IsPastEnd(float x) const { return !points.empty() && x >= points.back().x; }
};

struct Settings
{
    std::vector<CategoryDef> categories;
    std::vector<VariableDef> variables;
    std::unordered_map<uint32_t, RpcDef> rpcs; // by the offset sound banks name them with
};
bool ReadSettings(const void* data, uint32_t size, Settings* out);

enum class VariationMode : uint8_t
{
    Ordered,
    OrderedFromRandom,
    Random,
    RandomNoRepeats,
    Shuffle,
};
// Which entry to play next; the bank keeps the last one picked for all its cues.
struct VariationState
{
    VariationMode mode = VariationMode::Ordered;
    uint16_t last = kNone;
};
struct WaveVariation
{
    uint16_t wave;
    uint8_t bank; // of the sound bank's wave banks
    uint16_t weight;
};

struct EffectVariation
{
    int16_t pitchMin;
    int16_t pitchMax;
    uint8_t volumeMin;
    uint8_t volumeMax;
    uint8_t flags;
};
constexpr uint8_t kVaryPitchOnLoop = 0x10;
constexpr uint8_t kVaryVolumeOnLoop = 0x20;
constexpr uint8_t kVaryPitch = 0x40;
constexpr uint8_t kVaryVolume = 0x80;

enum class EventType : uint8_t
{
    Stop,
    PlayWave,
    Pitch,
    Volume,
    Marker,
};
constexpr uint8_t kStopImmediateEvent = 1; // a stop event's flags
constexpr uint8_t kStopCueEvent = 2;
constexpr uint8_t kPlayRelease = 1; // a play event's: stopping leaves the loop and plays the rest
constexpr uint8_t kRampEvent = 1;   // a pitch or volume event's

struct EventDef
{
    EventType type = EventType::PlayWave;
    uint8_t flags = 0;
    uint32_t time = 0; // in milliseconds from the start of the sound
    uint16_t randomTime = 0;
    bool randomRepeats = false; // randomTime is added to each repeat too
    uint16_t repeats = 0;       // 0xFFFF for ever
    uint16_t interval = 0;

    // Play wave.
    uint8_t loops = 0;
    bool hasEffects = false;
    EffectVariation effects = {};
    bool hasTable = false;
    bool newOnLoop = false; // another variation each time round
    VariationState variation;
    std::vector<WaveVariation> waves;

    // Pitch in cents or volume in hundredths of a decibel: a ramp, or an operation on what it is now.
    float value = 0.0f; // a ramp's first; or the operand, the lower one when it's random
    float valueMax = 0.0f;
    float slope = 0.0f; // a millisecond
    float slopeDelta = 0.0f;
    uint16_t duration = 0;
    uint8_t operation = 0;
    uint8_t source = 0;
    uint16_t variable = kNone;

    uint32_t marker = 0;
};
constexpr uint8_t kFromVariable = 0; // an event's source; above kConstant it's random
constexpr uint8_t kConstant = 1;

struct ClipDef
{
    float volume = 1.0f;
    std::vector<uint32_t> rpcs;
    std::vector<EventDef> events;
};
struct SoundDef
{
    uint16_t category = kNone;
    float volume = 1.0f;
    float pitch = 0.0f; // in octaves
    uint8_t priority = 0;
    std::vector<uint32_t> rpcs;
    std::vector<ClipDef> clips;
};

struct SoundVariation
{
    uint32_t sound; // an index
    uint16_t weight;
    float minimum; // an interactive cue's: the values of the variable that play it
    float maximum;
    bool linger;
};
struct SoundTable
{
    bool interactive = false;
    VariationState variation;
    uint16_t variable = kNone;
    std::vector<SoundVariation> entries;
};

enum class TransitionSource : uint8_t
{
    Immediate,
    Marker,
    MarkerRange,
    EndOfLoop,
    EndOfSound,
};
struct TransitionDef
{
    uint32_t sound = 0xFFFFFFFF; // played between the two; an index
    uint16_t fadeIn = 0;
    uint16_t fadeOut = 0;
    FadeCurve curve = FadeCurve::Linear;
    uint8_t mode = 0;
    TransitionSource source = TransitionSource::Immediate;
    uint8_t destination = 0;
};
constexpr uint8_t kSameTimeOffset = 1; // a destination: the new sound starts where the old one is

struct CueDef
{
    std::string name;
    uint32_t sound = 0xFFFFFFFF; // or a table; both are indices
    uint32_t table = 0xFFFFFFFF;
    std::vector<TransitionDef> transitions; // n variations and no variation, to each other: n * (n + 1)
    InstanceLimit limit;
};

struct SoundBankData
{
    std::string name;
    std::vector<std::string> waveBanks;
    std::vector<CueDef> cues;
    std::vector<SoundDef> sounds;
    std::vector<SoundTable> tables;
    std::unordered_map<std::string, uint16_t> cuesByName;
};
bool ReadSoundBank(const void* data, uint32_t size, SoundBankData* out);
} // namespace audio::xact
