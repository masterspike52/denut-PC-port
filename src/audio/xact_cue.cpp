#include <algorithm>
#include <cstring>

#include "audio/xact_engine.h"
#include "core/xmem.h"

namespace audio::xact
{
namespace
{
constexpr uint32_t kPropertiesAttributes = 0x20840001; // what XACT asks XMemAlloc with
constexpr uint16_t kCutMilliseconds = 60;              // the crossfade of a transition without one
constexpr uint8_t kFullWeight = 255;

// How a transition's mode joins the sounds.
bool FadesOldSound(uint8_t mode)
{
    return mode == 1 || mode == 3 || mode == 5 || mode == 7;
}
bool FadesNewSound(uint8_t mode)
{
    return mode == 1 || mode == 4 || mode == 5 || mode == 7;
}
bool WaitsForSoundBetween(uint8_t mode)
{
    return mode >= 2 && mode <= 5;
}
} // namespace

Cue::Cue(Engine* engine_, SoundBank* bank_, uint16_t index_)
    : engine(engine_), bank(bank_), index(index_), def(&bank_->data.cues[index_]),
      table(def->table < bank_->data.tables.size() ? &bank_->data.tables[def->table] : nullptr)
{
    for (const VariableDef& variable : engine->settings.variables)
        variables.push_back(variable.initial);
    SetInstances(bank->counts[index]);
}

template <typename Call>
void Cue::EachSound(Call&& call)
{
    if (sound)
        call(*sound);
    if (between)
        call(*between);
    if (next)
        call(*next);
    for (const std::unique_ptr<Sound>& fading : old)
        call(*fading);
}

int32_t Cue::Prepare(uint32_t offset)
{
    if (IsInteractive()) // it has no sound until its variable is looked at
    {
        state = kStatePrepared;
        engine->Notify(kNotifyCuePrepared, this, bank, nullptr);
        return kOk;
    }

    uint32_t picked = def->sound;
    if (table)
    {
        variation = engine->PickVariation(&table->variation, &table->entries);
        picked = variation < table->entries.size() ? table->entries[variation].sound : kNone;
    }
    if (picked >= bank->data.sounds.size())
        return kInvalidData;
    SoundDef& soundDef = bank->data.sounds[picked];
    if (engine->IsCategoryFull(soundDef.category))
        return kInstanceLimitReached;
    const int32_t result = Sound::Create(this, &soundDef, offset, &sound);
    if (result >= 0)
        state = kStatePreparing;
    return result;
}

int32_t Cue::Play()
{
    {
        MixerLock lock;
        if (!(state & (kStatePreparing | kStatePrepared)) || playPending || queued)
            return kInvalidUsage;
        if (state == kStatePreparing)
        {
            playPending = true;
            return kOk;
        }
        const int32_t result = StartSound();
        if (result < 0)
            return result;
        if (IsInteractive())
            Service();
    }
    engine->ServiceReads();
    return kOk;
}

int32_t Cue::StartSound()
{
    Engine::Limit limit = engine->CheckCueLimit(this, *def);
    if (limit == Engine::Limit::Free && sound)
        limit = engine->CheckCategoryLimit(this, sound->Def().category);
    if (limit == Engine::Limit::Failed)
    {
        Stopped();
        return kInstanceLimitReached;
    }
    queued = limit == Engine::Limit::Queued;
    if (queued)
        return kOk;
    if (sound)
        sound->Play();
    Started();
    return kOk;
}

void Cue::Started()
{
    state = kStatePlaying;
    counted = true;
    engine->CountCue(bank, index, 1);
    engine->Notify(kNotifyCuePlay, this, bank, nullptr);
}

void Cue::Stopped()
{
    state = kStateStopped;
    playPending = false;
    queued = false;
    stopRequested = 0;
    transition = Transition::None;
    sound.reset();
    between.reset();
    next.reset();
    old.clear();
    if (counted)
    {
        counted = false;
        engine->CountCue(bank, index, -1);
    }
    engine->Notify(kNotifyCueStop, this, bank, nullptr);
}

void Cue::StopNow()
{
    if (state != kStateStopped)
        Stopped();
}

int32_t Cue::Stop(uint32_t flags)
{
    MixerLock lock;
    const bool immediate = (flags & kStopImmediate) || paused;
    if (state == kStateStopped || (state == kStateStopping && !immediate))
        return kOk;
    if (immediate || state != kStatePlaying)
    {
        Stopped();
        return kOk;
    }
    state = kStateStopping;
    stopChosen = false;
    if (!IsInteractive())
    {
        sound->Stop(false);
        if (sound->GetState() == Sound::State::Stopped)
            Stopped();
    }
    return kOk;
}

int32_t Cue::GetState(uint32_t* out)
{
    MixerLock lock;
    if (!out)
        return kInvalidArg;
    *out = state;
    if (paused && state != kStateStopped)
        *out |= kStatePaused;
    return kOk;
}

int32_t Cue::Destroy()
{
    Engine* const owner = engine;
    {
        MixerLock lock;
        owner->DestroyCue(this);
    }
    owner->DeliverNotifications();
    return kOk;
}

uint16_t Cue::GetVariableIndex(const char* name)
{
    return engine->FindVariable(name, true);
}

int32_t Cue::SetVariable(uint16_t variable, float value)
{
    MixerLock lock;
    if (variable >= variables.size())
        return kInvalidVariable;
    const VariableDef& variableDef = engine->settings.variables[variable];
    if (!(variableDef.flags & kVariablePublic) || !(variableDef.flags & kVariableOfCue) ||
        (variableDef.flags & kVariableReadOnly))
        return kInvalidVariable;
    variables[variable] = std::min(std::max(value, variableDef.minimum), variableDef.maximum);
    return kOk;
}

int32_t Cue::GetVariable(uint16_t variable, float* value)
{
    MixerLock lock;
    if (!value)
        return kInvalidArg;
    if (variable >= variables.size() || !(engine->settings.variables[variable].flags & kVariableOfCue))
        return kInvalidVariable;
    if (variable != kAttackTime && variable != kReleaseTime) // each track has its own
        *value = variables[variable];
    return kOk;
}

float Cue::Variable(uint16_t variable) const
{
    if (variable >= variables.size())
        return 0.0f;
    return (engine->settings.variables[variable].flags & kVariableOfCue) ? variables[variable]
                                                                         : engine->variables[variable];
}

int32_t Cue::Pause(bool pause)
{
    MixerLock lock;
    if (state == kStateStopped)
        return kInvalidUsage;
    paused = pause;
    EachSound([pause](Sound& each) { each.SetPaused(pause); });
    return kOk;
}

int32_t Cue::SetOutputVoices(const XAudioVoiceOutput* output)
{
    MixerLock lock;
    if (state == kStateStopped)
        return kInvalidUsage;
    outputs.Set(output);
    EachSound([](Sound& each) { each.Connect(); });
    return kOk;
}

int32_t Cue::GetProperties(XactCueInstanceProperties** properties)
{
    if (!properties)
        return kInvalidArg;
    *properties = nullptr;
    MixerLock lock;
    const size_t trackCount = sound ? sound->Tracks().size() : 0;
    const size_t bytes = sizeof(XactCueInstanceProperties) + trackCount * sizeof(XactTrackProperties);
    void* const memory = XMemAlloc(static_cast<uint32_t>(bytes), kPropertiesAttributes);
    if (!memory)
        return kOutOfMemory;
    std::memset(memory, 0, bytes);

    auto* const out = static_cast<XactCueInstanceProperties*>(memory);
    out->allocAttributes = kPropertiesAttributes;
    std::memcpy(out->friendlyName, def->name.data(), std::min(def->name.size(), sizeof(out->friendlyName) - 1));
    out->interactive = IsInteractive();
    out->iaVariableIndex = IsInteractive() ? table->variable : kNone;
    out->numVariations = table ? static_cast<uint16_t>(table->entries.size()) : uint16_t{1};
    out->maxInstances = def->limit.max;
    out->currentInstances = static_cast<uint8_t>(std::min(bank->counts[index], 255));

    out->variationIndex = kNone;
    if (IsInteractive())
    {
        out->variationIndex = variation;
        if (variation < table->entries.size())
        {
            const SoundVariation& entry = table->entries[variation];
            out->iaVariableMin = entry.minimum;
            out->iaVariableMax = entry.maximum;
            out->linger = entry.linger;
        }
    }
    else if (sound)
    {
        out->variationIndex = table ? variation : uint16_t{0};
        out->weight = table ? static_cast<uint8_t>(table->entries[variation].weight - 1) : kFullWeight;
    }

    out->category = kNone;
    out->pitch = -1200;
    if (sound)
    {
        const SoundDef& soundDef = sound->Def();
        out->category = soundDef.category;
        out->priority = soundDef.priority;
        out->pitch = static_cast<int16_t>(OctavesToCents(soundDef.pitch));
        out->volume = soundDef.volume;
        out->numTracks = static_cast<uint16_t>(trackCount);
    }
    for (size_t i = 0; i < trackCount; ++i)
    {
        const Track& track = sound->Tracks()[i];
        XactTrackProperties& trackOut = out->tracks[i];
        for (const EventInstance& event : track.events)
            trackOut.duration = std::max<uint32_t>(trackOut.duration,
                                                   event.wave ? event.wave->Duration() : event.def->duration);
        trackOut.waveVariation = kNone;
        if (const Wave* const wave = track.FirstWave())
        {
            // XACT only looks at the variations of events without varied effects.
            const EventDef& event = *wave->Def();
            const bool varies = event.hasTable && !event.hasEffects;
            trackOut.numVariations = varies ? static_cast<uint16_t>(event.waves.size()) : uint16_t{1};
            trackOut.waveVariation = varies ? wave->VariationIndex() : uint16_t{0};
            trackOut.numChannels = wave->ChannelCount();
            trackOut.loopCount = event.loops;
        }
    }
    *properties = out;
    return kOk;
}

void Cue::Replace(uint16_t milliseconds, FadeCurve curve)
{
    fader.Start(Fader::Mode::Out, milliseconds, curve);
}

bool Cue::UsesWaveBank(const WaveBank* waveBank) const
{
    const auto uses = [waveBank](const std::unique_ptr<Sound>& each) { return each && each->Uses(waveBank); };
    return uses(sound) || uses(between) || uses(next) || std::any_of(old.begin(), old.end(), uses);
}

void Cue::DropWaveBank(const WaveBank* waveBank)
{
    if (UsesWaveBank(waveBank))
        StopNow();
}

void Cue::Update(float milliseconds)
{
    if (paused || state == kStateStopped)
        return;
    if ((state & (kStatePlaying | kStateStopping)) && fader.Step(milliseconds))
    {
        Stopped();
        return;
    }
    if (IsInteractive())
        UpdateTransition();
    EachSound([milliseconds](Sound& each) { each.Update(milliseconds); });
    if (stopRequested)
    {
        const bool immediate = stopRequested > 1;
        stopRequested = 0;
        Stop(immediate ? kStopImmediate : 0);
        if (state == kStateStopped)
            return;
    }

    if (IsInteractive())
    {
        std::erase_if(old, [](const std::unique_ptr<Sound>& each) { return !each->IsActive(); });
        if (sound && !sound->IsActive())
            sound.reset();
        if (state == kStateStopping && stopChosen && transition == Transition::None && !sound && old.empty())
            Stopped();
    }
    else if (state == kStatePreparing && sound->GetState() == Sound::State::Prepared)
    {
        state = kStatePrepared;
        engine->Notify(kNotifyCuePrepared, this, bank, nullptr);
        if (playPending)
        {
            playPending = false;
            StartSound();
        }
    }
    else if (sound->GetState() == Sound::State::Stopped)
    {
        Stopped();
    }
}

void Cue::Service()
{
    if (queued && !paused)
        StartSound();
    if (!IsInteractive() || paused)
        return;
    if (state == kStatePlaying && transition == Transition::None)
    {
        const float value = Variable(table->variable);
        if (chosen && value == chosenValue)
            return;
        chosen = true;
        chosenValue = value;
        const uint16_t to = ChooseVariation(value);
        if (to != variation)
            BeginTransition(to);
    }
    else if (state == kStateStopping && !stopChosen)
    {
        // Whatever was to come is dropped, and what plays now goes to the stop through its own transition.
        stopChosen = true;
        next.reset();
        if (between && between->IsActive())
        {
            between->Stop(false);
            old.push_back(std::move(between));
        }
        between.reset();
        if (transition == Transition::OldSoundEnds)
            variation = nextVariation;
        transition = Transition::None;
        if (variation != kNone)
            BeginTransition(kNone);
    }
}

// The variation for a value of the cue's variable, kNone when there's none for it: that's the stop state.
uint16_t Cue::ChooseVariation(float value)
{
    const auto matches = [value](const SoundVariation& entry) {
        return value >= entry.minimum && value <= entry.maximum;
    };
    if (variation < table->entries.size() && table->entries[variation].linger && matches(table->entries[variation]))
        return variation;
    std::vector<uint16_t> found;
    for (size_t i = 0; i < table->entries.size(); ++i)
        if (matches(table->entries[i]))
            found.push_back(static_cast<uint16_t>(i));
    if (found.empty())
        return kNone;
    return found[static_cast<size_t>(engine->Random(0, static_cast<int32_t>(found.size()) - 1))];
}

void Cue::BeginTransition(uint16_t to)
{
    // A row for each variation with a column for each other one and the stop state, then the stop state's own row.
    const size_t count = table->entries.size();
    const size_t row = variation == kNone ? count : variation;
    size_t column = to == kNone ? count - 1 : to;
    if (to != kNone && variation != kNone && to > variation)
        --column;
    transitionDef = &def->transitions[row * count + column];

    std::vector<SoundDef>& sounds = bank->data.sounds;
    const bool goesOn = sound && sound->IsActive() && transitionDef->destination == kSameTimeOffset;
    const uint32_t expected = goesOn ? static_cast<uint32_t>(sound->Position()) : 0;
    if (to != kNone && Sound::Create(this, &sounds[table->entries[to].sound], 0, &next, expected) < 0)
    {
        chosen = false; // its wave bank may not be there yet
        return;
    }
    if (transitionDef->sound < sounds.size() && Sound::Create(this, &sounds[transitionDef->sound], 0, &between) < 0)
        between.reset();
    nextVariation = to;
    transition = Transition::Waiting;
}

void Cue::UpdateTransition()
{
    if (transition == Transition::Waiting)
    {
        const auto ready = [](const std::unique_ptr<Sound>& each) {
            return !each || each->GetState() == Sound::State::Prepared;
        };
        const bool playing = sound && sound->IsActive();
        if (!ready(next) || !ready(between) || (transitionDef->source == TransitionSource::EndOfSound && playing))
            return;
        const bool goesOn = playing && next && transitionDef->destination == kSameTimeOffset;
        if (goesOn && !next->HasDataAt(static_cast<uint32_t>(sound->Position())))
            return;

        const bool fadesOld = FadesOldSound(transitionDef->mode);
        const uint16_t cut = playing && (next || between) ? kCutMilliseconds : uint16_t{0};
        const uint16_t milliseconds = fadesOld ? transitionDef->fadeOut : cut;
        const FadeCurve curve = fadesOld ? transitionDef->curve : FadeCurve::Sine;
        if (playing)
        {
            if (goesOn)
                next->SetOffset(static_cast<uint32_t>(sound->Position()));
            sound->fader.Start(Fader::Mode::Out, milliseconds, curve);
            old.push_back(std::move(sound));
        }
        sound.reset();
        if (between)
        {
            if (playing)
                between->fader.Start(Fader::Mode::In, milliseconds, curve);
            between->Play();
            if (WaitsForSoundBetween(transitionDef->mode))
            {
                transition = Transition::InBetween;
                return;
            }
        }
        const bool overlaps = playing || between;
        if (between)
            old.push_back(std::move(between));
        PlayNext(overlaps, FadesNewSound(transitionDef->mode));
    }
    else if (transition == Transition::InBetween)
    {
        const bool fades = FadesNewSound(transitionDef->mode);
        const bool playing = between && between->IsActive();
        if (playing && (!fades || between->Position() + transitionDef->fadeIn < between->Duration()))
            return;
        if (playing)
            between->fader.Start(Fader::Mode::Out, transitionDef->fadeIn, transitionDef->curve);
        if (between)
            old.push_back(std::move(between));
        PlayNext(false, fades && playing);
    }
    if (transition == Transition::OldSoundEnds && old.empty())
    {
        variation = nextVariation;
        transition = Transition::None;
    }
}

void Cue::PlayNext(bool overlaps, bool fades)
{
    transition = Transition::OldSoundEnds;
    if (!next)
        return;
    if (fades)
        next->fader.Start(Fader::Mode::In, transitionDef->fadeIn, transitionDef->curve);
    else if (overlaps)
        next->fader.Start(Fader::Mode::In, kCutMilliseconds, FadeCurve::Sine);
    next->Play();
    sound = std::move(next);
}
} // namespace audio::xact
