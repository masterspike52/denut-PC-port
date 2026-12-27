#include "audio/xact_engine.h"

#include <algorithm>
#include <cstring>
#include <new>

#include "libraries/xam.h"
#include "platform/platform.h"

namespace audio::xact
{
namespace
{
constexpr float kFrameMilliseconds = kFrameSamples * 1000.0f / kMixRate;
constexpr uint8_t kSubmixStages = 4;
constexpr uint8_t kPersist = 1; // a notification description's flag: it stays registered once met
constexpr uint32_t kStateFailed = 0x80000000;
constexpr uint32_t kErrorIncomplete = 996; // ERROR_IO_INCOMPLETE

bool IsSame(const XactNotificationDesc& a, const XactNotificationDesc& b)
{
    return a.type == b.type && a.flags == b.flags && a.soundBank == b.soundBank && a.waveBank == b.waveBank &&
           a.cue == b.cue && a.wave == b.wave && a.cueIndex == b.cueIndex && a.context == b.context;
}

template <typename T>
void Remove(std::vector<T*>* from, const T* item)
{
    from->erase(std::remove(from->begin(), from->end(), item), from->end());
}
} // namespace

WaveBank::WaveBank(Engine* engine_, const void* data_, uint32_t size_)
    : engine(engine_), data(static_cast<const uint8_t*>(data_)), size(size_)
{
    prepared = ReadHeader(data, size);
    failed = !prepared;
}

WaveBank::WaveBank(Engine* engine_, void* file_, uint32_t offset_) : engine(engine_), file(file_), fileOffset(offset_)
{
    headerRead = Read(0, assets::kWaveBankAlignment);
}

int32_t WaveBank::Destroy()
{
    Engine* const owner = engine;
    {
        MixerLock lock;
        owner->DestroyWaveBank(this);
    }
    owner->DeliverNotifications();
    return kOk;
}

int32_t WaveBank::GetState(uint32_t* state)
{
    MixerLock lock;
    if (!state)
        return kInvalidArg;
    *state = failed ? kStateFailed : prepared ? kStatePrepared : kStatePreparing;
    for (const Cue* cue : engine->Cues())
        if (cue->UsesWaveBank(this))
            *state |= kStateInUse;
    return kOk;
}

void WaveBank::Service()
{
    if (!headerRead || headerRead->state < StreamRead::State::Done)
        return;
    const std::shared_ptr<StreamRead> done = std::move(headerRead);
    headerRead.reset();
    if (done->state == StreamRead::State::Done)
    {
        assets::WaveBankHeader header;
        std::memcpy(&header, done->buffer.get(), sizeof(header));
        if (header.magic == assets::kWaveBankMagic && header.size > done->size)
        {
            headerRead = Read(0, header.size);
            return;
        }
        prepared = ReadHeader(done->buffer.get(), done->size);
    }
    failed = !prepared;
    if (prepared)
        engine->AddWaveBankName(this);
    engine->Notify(prepared ? kNotifyWaveBankPrepared : kNotifyWaveBankInvalid, nullptr, nullptr, this);
}

const uint8_t* WaveBank::WaveFile(const assets::WaveBankRow& row) const
{
    return data && row.offset <= size && row.size <= size - row.offset ? data + row.offset : nullptr;
}

// PCM plays while the rest of it is still being read; anything else is small, and read whole first.
std::shared_ptr<StreamRead> WaveBank::ReadWave(const assets::WaveBankRow& row, uint32_t sample)
{
    constexpr uint32_t kPiece = 0x80000; // 3 seconds of the music that's PCM
    constexpr uint32_t kHead = 0x1000;   // has the wave's format
    if (data)
        return nullptr;
    std::shared_ptr<StreamRead> read = Read(row.offset, row.size);
    const uint64_t sampleBytes = row.channels * sizeof(int16_t);
    const uint64_t samplesSize = row.samples * sampleBytes;
    if (row.size <= kPiece || row.size < samplesSize)
        return read;

    const auto start = static_cast<uint32_t>(row.size - samplesSize + std::min(sample, row.samples - 1) * sampleBytes);
    read->piece = kPiece;
    read->needed = kPiece;
    if (start > kHead)
    {
        read->arriving.ranges = {{0, kHead, 0}, {start, row.size, start}, {kHead, start, kHead}};
        read->needed = kHead + std::min(kPiece, row.size - start);
    }
    return read;
}

std::shared_ptr<StreamRead> WaveBank::Read(uint32_t offset, uint32_t bytes)
{
    auto read = std::make_shared<StreamRead>();
    read->file = file;
    read->offset = fileOffset + offset;
    read->size = bytes;
    read->arriving.ranges = {{0, bytes, 0}};
    read->piece = bytes;
    read->needed = bytes;
    engine->AddRead(read);
    return read;
}

ArrivingData::Range* StreamRead::NextRange()
{
    const auto next = std::find_if(arriving.ranges.begin(), arriving.ranges.end(),
                                   [](const ArrivingData::Range& range) { return range.at < range.end; });
    return next != arriving.ranges.end() ? &*next : nullptr;
}

bool WaveBank::ReadHeader(const uint8_t* bytes, uint32_t available)
{
    assets::WaveBankHeader header;
    if (!bytes || available < sizeof(header))
        return false;
    std::memcpy(&header, bytes, sizeof(header));
    if (header.magic != assets::kWaveBankMagic || header.size > available ||
        header.size != sizeof(header) + uint64_t{header.waveCount} * sizeof(assets::WaveBankRow))
        return false;
    header.name[sizeof(header.name) - 1] = 0;
    name = header.name;
    rows.resize(header.waveCount);
    if (!rows.empty())
        std::memcpy(rows.data(), bytes + sizeof(header), rows.size() * sizeof(assets::WaveBankRow));
    return true;
}

SoundBank::SoundBank(Engine* engine_, SoundBankData&& data_)
    : data(std::move(data_)), counts(data.cues.size(), 0), engine(engine_)
{
}

uint16_t SoundBank::GetCueIndex(const char* name)
{
    const auto it = name ? data.cuesByName.find(name) : data.cuesByName.end();
    return it != data.cuesByName.end() ? it->second : kNone;
}

int32_t SoundBank::Prepare(uint16_t cue, uint32_t, int32_t timeOffset, IXACTCue** out)
{
    if (!out || timeOffset < 0)
        return kInvalidArg;
    *out = nullptr;
    if (cue >= data.cues.size())
        return kInvalidCueIndex;
    {
        MixerLock lock;
        auto prepared = std::make_unique<Cue>(engine, this, cue);
        const int32_t result = prepared->Prepare(static_cast<uint32_t>(timeOffset));
        if (result < 0)
            return result;
        *out = prepared.get();
        engine->AddCue(prepared.release());
    }
    engine->ServiceReads();
    return kOk;
}

int32_t SoundBank::Stop(uint16_t cue, uint32_t flags)
{
    if (cue != kNone && cue >= data.cues.size())
        return kInvalidCueIndex;
    MixerLock lock;
    for (Cue* playing : engine->Cues())
        if (playing->Bank() == this && (cue == kNone || playing->Index() == cue))
            playing->Stop(flags);
    return kOk;
}

int32_t SoundBank::Destroy()
{
    Engine* const owner = engine;
    {
        MixerLock lock;
        owner->DestroySoundBank(this);
    }
    owner->DeliverNotifications();
    return kOk;
}

int32_t SoundBank::GetState(uint32_t* state)
{
    if (!state)
        return kInvalidArg;
    MixerLock lock;
    *state = 0;
    for (const Cue* cue : engine->Cues())
        if (cue->Bank() == this)
            *state |= kStateInUse;
    return kOk;
}

uint32_t Engine::AddRef()
{
    MixerLock lock;
    return ++references;
}

uint32_t Engine::Release()
{
    {
        MixerLock lock;
        if (--references)
            return references;
    }
    ShutDown();
    delete this;
    return 0;
}

int32_t Engine::GetFinalMixFormat(void*)
{
    return kNotImplemented;
}

int32_t Engine::Initialize(const XactRuntimeParams* params)
{
    if (!params)
        return kInvalidArg;
    if (initialized)
        return kInvalidUsage;
    if (params->globalSettingsBuffer)
    {
        Settings read;
        if (!ReadSettings(params->globalSettingsBuffer, params->globalSettingsBufferSize, &read))
            return kInvalidData;
        settings = std::move(read);
    }
    readFile = params->readFileCallback;
    getOverlappedResult = params->getOverlappedResultCallback;
    notificationCallback = params->notificationCallback;

    categories.clear();
    for (const CategoryDef& category : settings.categories)
        categories.push_back({category.volume, 0});
    variables.clear();
    for (const VariableDef& variable : settings.variables)
        variables.push_back(variable.initial);

    // The game has XAudio up already, and this then only counts another user of it.
    const XAudioEngineInit init = {kSubmixStages, 0, 0, 0, nullptr, nullptr};
    const int32_t result = R1_Audio_util_8264BBF0(&init);
    if (result < 0)
        return result;
    const int32_t registered = RegisterFrameCallback(OnFrame, this, &frameCallback);
    if (registered < 0)
    {
        Common_util_8264BD00();
        return registered;
    }
    initialized = true;
    return kOk;
}

int32_t Engine::ShutDown()
{
    if (!initialized)
        return kNotInitialized;
    UnregisterFrameCallback(frameCallback);
    {
        MixerLock lock;
        while (!cues.empty())
            DestroyCue(cues.back());
        while (!soundBanks.empty())
            DestroySoundBank(soundBanks.back());
        while (!waveBanks.empty())
            DestroyWaveBank(waveBanks.back());
        registrations.clear();
        notifications.clear();
    }
    ServiceReads();
    while (!reads.empty()) // each holds a buffer the game is still filling
    {
        platform::SleepThread(1);
        ServiceReads();
    }
    {
        MixerLock lock;
        initialized = false;
        settings = {};
        categories.clear();
        variables.clear();
    }
    Common_util_8264BD00();
    return kOk;
}

int32_t Engine::DoWork()
{
    if (!initialized)
        return kNotInitialized;
    ServiceReads();
    {
        MixerLock lock;
        for (WaveBank* bank : waveBanks)
            bank->Service();
        for (Cue* cue : cues)
            cue->Service();
    }
    ServiceReads();
    DeliverNotifications();
    return kOk;
}

int32_t Engine::CreateSoundBank(const void* buffer, uint32_t size, uint32_t, uint32_t, IXACTSoundBank** soundBank)
{
    if (!buffer || !size || !soundBank)
        return kInvalidArg;
    *soundBank = nullptr;
    if (!initialized)
        return kNotInitialized;
    if (settings.categories.empty())
        return kNoGlobalSettings;
    SoundBankData data;
    if (!ReadSoundBank(buffer, size, &data))
        return kInvalidData;
    auto* const bank = new (std::nothrow) SoundBank(this, std::move(data));
    if (!bank)
        return kOutOfMemory;
    MixerLock lock;
    soundBanks.push_back(bank);
    *soundBank = bank;
    return kOk;
}

int32_t Engine::CreateInMemoryWaveBank(const void* buffer, uint32_t size, uint32_t, uint32_t,
                                       IXACTWaveBank** waveBank)
{
    if (!buffer || !size || !waveBank)
        return kInvalidArg;
    *waveBank = nullptr;
    if (!initialized)
        return kNotInitialized;
    MixerLock lock;
    auto bank = std::make_unique<WaveBank>(this, buffer, size);
    if (!bank->IsValid())
        return kInvalidData;
    *waveBank = bank.get();
    AddWaveBankName(bank.get());
    waveBanks.push_back(bank.get());
    Notify(kNotifyWaveBankPrepared, nullptr, nullptr, bank.release()); // DoWork delivers it, once the game has the bank
    return kOk;
}

int32_t Engine::CreateStreamingWaveBank(const XactStreamingParams* params, IXACTWaveBank** waveBank)
{
    if (!params || !params->file || !waveBank)
        return kInvalidArg;
    *waveBank = nullptr;
    if (!initialized)
        return kNotInitialized;
    if (!readFile || !getOverlappedResult)
        return kInvalidUsage;
    MixerLock lock;
    auto bank = std::make_unique<WaveBank>(this, params->file, params->offset);
    *waveBank = bank.get();
    waveBanks.push_back(bank.release());
    return kOk;
}

int32_t Engine::RegisterNotification(const XactNotificationDesc* desc)
{
    if (!desc)
        return kInvalidArg;
    MixerLock lock;
    registrations.push_back(*desc);
    return kOk;
}

int32_t Engine::UnRegisterNotification(const XactNotificationDesc* desc)
{
    MixerLock lock;
    if (!desc)
        registrations.clear();
    else
        std::erase_if(registrations, [desc](const XactNotificationDesc& other) { return IsSame(*desc, other); });
    return kOk;
}

uint16_t Engine::GetCategory(const char* name)
{
    for (size_t i = 0; name && i < settings.categories.size(); ++i)
        if (settings.categories[i].isPublic && settings.categories[i].name == name)
            return static_cast<uint16_t>(i);
    return kNone;
}

int32_t Engine::Stop(uint16_t category, uint32_t flags)
{
    MixerLock lock;
    if (category >= categories.size())
        return kInvalidCategory;
    for (Cue* cue : cues)
        if (cue->CurrentSound() && IsInCategory(cue->CurrentSound()->Def().category, category))
            cue->Stop(flags);
    return kOk;
}

int32_t Engine::SetVolume(uint16_t category, float volume)
{
    MixerLock lock;
    if (category >= categories.size())
        return kInvalidCategory;
    categories[category].volume = settings.categories[category].volume * std::max(volume, 0.0f);
    return kOk;
}

int32_t Engine::Pause(uint16_t category, bool pause)
{
    MixerLock lock;
    if (category >= categories.size())
        return kInvalidCategory;
    for (Cue* cue : cues)
        if (cue->CurrentSound() && IsInCategory(cue->CurrentSound()->Def().category, category))
            cue->Pause(pause);
    return kOk;
}

uint16_t Engine::GetGlobalVariableIndex(const char* name)
{
    return FindVariable(name, false);
}

int32_t Engine::SetGlobalVariable(uint16_t index, float value)
{
    MixerLock lock;
    if (index >= variables.size())
        return kInvalidVariable;
    const VariableDef& def = settings.variables[index];
    if (!(def.flags & kVariablePublic) || (def.flags & (kVariableReadOnly | kVariableOfCue)))
        return kInvalidVariable;
    variables[index] = std::min(std::max(value, def.minimum), def.maximum);
    return kOk;
}

int32_t Engine::GetGlobalVariable(uint16_t index, float* value)
{
    MixerLock lock;
    if (!value)
        return kInvalidArg;
    if (index >= variables.size() || (settings.variables[index].flags & kVariableOfCue))
        return kInvalidVariable;
    *value = variables[index];
    return kOk;
}

uint16_t Engine::FindVariable(const char* name, bool ofCue) const
{
    for (size_t i = 0; name && i < settings.variables.size(); ++i)
    {
        const VariableDef& def = settings.variables[i];
        if ((def.flags & kVariablePublic) && ((def.flags & kVariableOfCue) != 0) == ofCue && def.name == name)
            return static_cast<uint16_t>(i);
    }
    return kNone;
}

void Engine::OnFrame(void* context)
{
    for (Cue* cue : static_cast<Engine*>(context)->cues)
        cue->Update(kFrameMilliseconds);
}

// The cue that makes room, of those that match; null when none can.
template <typename Match>
Cue* Engine::FindVictim(LimitBehaviour behaviour, const Match& match) const
{
    Cue* victim = nullptr;
    for (Cue* cue : cues)
    {
        if (!cue->CanBeReplaced() || !match(*cue))
            continue;
        const SoundDef& sound = cue->CurrentSound()->Def();
        if (!victim || (behaviour == LimitBehaviour::ReplaceQuietest &&
                        sound.volume < victim->CurrentSound()->Def().volume) ||
            (behaviour == LimitBehaviour::ReplaceLowestPriority &&
             sound.priority > victim->CurrentSound()->Def().priority))
            victim = cue;
    }
    return victim;
}

Engine::Limit Engine::CheckCueLimit(Cue* cue, const CueDef& def)
{
    const InstanceLimit& limit = def.limit;
    if (limit.max == kUnlimited || cue->Bank()->counts[cue->Index()] < limit.max)
        return Limit::Free;
    if (limit.behaviour == LimitBehaviour::Fail)
        return Limit::Failed;
    if (limit.behaviour == LimitBehaviour::Queue)
        return Limit::Queued;
    Cue* const victim = FindVictim(limit.behaviour, [cue](const Cue& other) {
        return &other != cue && other.Bank() == cue->Bank() && other.Index() == cue->Index();
    });
    if (victim)
    {
        victim->Replace(limit.fadeOut, limit.curve);
        cue->fader.Start(Fader::Mode::In, limit.fadeIn, limit.curve);
    }
    return Limit::Free;
}

Engine::Limit Engine::CheckCategoryLimit(Cue* cue, uint16_t category)
{
    if (category >= categories.size())
        return Limit::Free;
    const InstanceLimit& own = settings.categories[category].limit;
    for (uint16_t full = category; full != kNone; full = settings.categories[full].parent)
    {
        const InstanceLimit& limit = settings.categories[full].limit;
        if (limit.max == kUnlimited || categories[full].count < limit.max)
            continue;
        if (limit.behaviour == LimitBehaviour::Fail)
            return Limit::Failed;
        if (limit.behaviour == LimitBehaviour::Queue)
            return Limit::Queued;
        Cue* const victim = FindVictim(limit.behaviour, [this, cue, full](const Cue& other) {
            return &other != cue && IsInCategory(other.CurrentSound()->Def().category, full);
        });
        if (victim)
        {
            victim->Replace(own.fadeOut, own.curve);
            cue->fader.Start(Fader::Mode::In, own.fadeIn, own.curve);
            return Limit::Free;
        }
    }
    return Limit::Free;
}

bool Engine::IsCategoryFull(uint16_t category) const
{
    for (; category < categories.size(); category = settings.categories[category].parent)
    {
        const InstanceLimit& limit = settings.categories[category].limit;
        if (limit.behaviour == LimitBehaviour::Fail && limit.max != kUnlimited &&
            categories[category].count >= limit.max)
            return true;
    }
    return false;
}

void Engine::CountCategory(uint16_t category, int32_t change)
{
    for (; category < categories.size(); category = settings.categories[category].parent)
        categories[category].count += change;
}

void Engine::CountCue(SoundBank* bank, uint16_t cue, int32_t change)
{
    const int32_t count = bank->counts[cue] += change;
    for (Cue* other : cues)
        if (other->Bank() == bank && other->Index() == cue)
            other->SetInstances(count);
}

float Engine::CategoryVolume(uint16_t category) const
{
    float volume = 1.0f;
    for (; category < categories.size(); category = settings.categories[category].parent)
        volume *= categories[category].volume;
    return volume;
}

bool Engine::IsInCategory(uint16_t category, uint16_t ancestor) const
{
    for (; category < categories.size(); category = settings.categories[category].parent)
        if (category == ancestor)
            return true;
    return false;
}

void Engine::DestroyCue(Cue* cue)
{
    cue->StopNow();
    DropNotifications(cue, nullptr);
    Notify(kNotifyCueDestroyed, cue, cue->Bank(), nullptr);
    Remove(&cues, cue);
    delete cue;
}

void Engine::DestroySoundBank(SoundBank* bank)
{
    const std::vector<Cue*> all = cues;
    for (Cue* cue : all)
        if (cue->Bank() == bank)
            DestroyCue(cue);
    Notify(kNotifySoundBankDestroyed, nullptr, bank, nullptr);
    Remove(&soundBanks, bank);
    delete bank;
}

// The game frees the bank's data next, so no voice may be left on it.
void Engine::DestroyWaveBank(WaveBank* bank)
{
    for (Cue* cue : cues)
        cue->DropWaveBank(bank);
    if (const auto it = waveBankNames.find(bank->Name()); it != waveBankNames.end() && it->second == bank)
        waveBankNames.erase(it);
    DropNotifications(nullptr, bank);
    Notify(kNotifyWaveBankDestroyed, nullptr, nullptr, bank);
    Remove(&waveBanks, bank);
    delete bank;
}

int32_t Engine::FindWaveBank(const std::string& name, WaveBank** out) const
{
    const auto it = waveBankNames.find(name);
    if (it != waveBankNames.end())
    {
        *out = it->second;
        return kOk;
    }
    const bool preparing = std::any_of(waveBanks.begin(), waveBanks.end(),
                                       [](const WaveBank* bank) { return bank->IsValid() && !bank->IsPrepared(); });
    return preparing ? kWaveBankNotPrepared : kNoWaveBank;
}

void Engine::Notify(uint8_t type, Cue* cue, SoundBank* soundBank, WaveBank* waveBank, uint32_t marker)
{
    if (!notificationCallback)
        return;
    XactNotification notification = {};
    notification.type = type;
    notification.timeStamp = static_cast<int32_t>(platform::TickCount());
    notification.waveBank = waveBank;
    notification.cueIndex = cue ? cue->Index() : kNone;
    notification.soundBank = soundBank;
    notification.cue = cue;
    notification.marker = marker;
    for (auto it = registrations.begin(); it != registrations.end();)
    {
        const XactNotificationDesc& desc = *it;
        const bool matches = desc.type == type && (!desc.soundBank || desc.soundBank == notification.soundBank) &&
                             (!desc.waveBank || desc.waveBank == notification.waveBank) &&
                             (!desc.cue || desc.cue == notification.cue) &&
                             (desc.cueIndex == kNone || desc.cueIndex == notification.cueIndex);
        if (!matches)
        {
            ++it;
            continue;
        }
        notification.context = desc.context;
        notifications.push_back(notification);
        it = (desc.flags & kPersist) ? it + 1 : registrations.erase(it);
    }
}

void Engine::DropNotifications(const Cue* cue, const WaveBank* waveBank)
{
    std::erase_if(notifications, [cue, waveBank](const XactNotification& notification) {
        return (cue && notification.cue == cue) || (waveBank && notification.waveBank == waveBank);
    });
}

void Engine::DeliverNotifications()
{
    {
        MixerLock lock;
        if (delivering) // the game called back into the engine
            return;
        delivering = true;
    }
    for (;;)
    {
        XactNotification notification;
        {
            MixerLock lock;
            if (notifications.empty())
            {
                delivering = false;
                return;
            }
            notification = notifications.front();
            notifications.pop_front();
        }
        notificationCallback(&notification);
    }
}

void Engine::ServiceReads()
{
    std::vector<std::shared_ptr<StreamRead>> current;
    {
        MixerLock lock;
        if (servicingReads)
            return;
        std::erase_if(reads, [](const std::shared_ptr<StreamRead>& read) {
            return read->state == StreamRead::State::Wanted && read.use_count() == 1; // nobody waits for it now
        });
        if (reads.empty())
            return;
        servicingReads = true;
        current = reads;
    }

    for (const std::shared_ptr<StreamRead>& read : current)
    {
        StreamRead::State state = read->state;
        ArrivingData::Range* const range = read->NextRange(); // only this changes them, so it needs no lock to look
        const uint32_t wanted = range ? std::min(range->end - range->at, read->piece) : 0;
        uint32_t arrived = 0;
        if (state == StreamRead::State::Wanted)
        {
            if (!read->buffer)
                read->buffer.reset(new (std::nothrow) uint8_t[read->size]);
            state = StreamRead::State::Failed;
            if (read->buffer && range)
            {
                uint32_t bytes = 0;
                read->overlapped.offset = read->offset + range->at;
                if (readFile(read->file, read->buffer.get() + range->at, wanted, &bytes, &read->overlapped) ||
                    platform::LastError() == kErrorIoPending)
                    state = StreamRead::State::Pending;
            }
        }
        if (state == StreamRead::State::Pending)
        {
            uint32_t bytes = 0;
            if (getOverlappedResult(read->file, &read->overlapped, &bytes, 0))
            {
                arrived = bytes == wanted ? wanted : 0;
                state = arrived ? StreamRead::State::Wanted : StreamRead::State::Failed;
            }
            else if (platform::LastError() != kErrorIncomplete && platform::LastError() != kErrorIoPending)
            {
                state = StreamRead::State::Failed;
            }
        }
        MixerLock lock;
        read->arriving.bytes = read->buffer.get();
        if (arrived)
        {
            range->at += arrived;
            read->got += arrived;
            if (!read->NextRange())
                state = StreamRead::State::Done;
        }
        read->state = state;
    }

    MixerLock lock;
    std::erase_if(reads, [](const std::shared_ptr<StreamRead>& read) {
        return read->state == StreamRead::State::Done || read->state == StreamRead::State::Failed;
    });
    servicingReads = false;
}

int32_t Engine::Random(int32_t low, int32_t high)
{
    if (low >= high)
        return low;
    return low + static_cast<int32_t>(random() % static_cast<uint32_t>(high - low + 1));
}

float Engine::RandomFloat(float low, float high)
{
    constexpr int32_t kSteps = 0x10000;
    return low + (high - low) * static_cast<float>(Random(0, kSteps)) / static_cast<float>(kSteps);
}
} // namespace audio::xact

// 0x826D9218
int32_t XACTCreateEngine(uint32_t, IXACTEngine** engine)
{
    if (!engine)
        return audio::kInvalidArg;
    *engine = new (std::nothrow) audio::xact::Engine;
    return *engine ? audio::kOk : audio::kOutOfMemory;
}
