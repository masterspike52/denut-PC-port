#include "game/r1_audio.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <new>

#include "core/allocator.h"
#include "core/string_util.h"
#include "game/entity.h"
#include "game/r1_random.h"
#include "libraries/xam.h"
#include "libraries/xaudio.h"
#include "platform/platform.h"

AudioSystem_c* g_audioSystemInstance;                // 0x82DC13A0
AudioWorkspaceManager_c* g_workspaceManagerInstance; // 0x82DC1424
AudioCategoryManager_c* g_categoryManagerInstance;   // 0x82DC1420
AudioWavebankManager_c* g_wavebankManagerInstance;   // 0x82DC1448
std::vector<AudioSoundbank_c*>* g_soundbanks;        // 0x82DC14C8
uint8_t g_audioDisabled;                             // 0x82DC13B3
uint8_t g_checksLoudSounds;                          // 0x82DC13B4

namespace
{
constexpr uint32_t kInvalidWorkspace = 0xFFFFFFFF;
constexpr uint16_t kInvalidVariable = 0xFFFF;
constexpr uint32_t kStatusInitialised = 1;
constexpr uint32_t kStatusRunning = 2;
constexpr uint32_t kStatusShuttingDown = 3;
constexpr uint32_t kBitQuantiseEffect = 0;         // the mastering voice's quantiser
constexpr uint32_t kCompressorEffect = 1;          // the mastering voice's effect index the DSP calls pass
constexpr uint32_t kPeakMeterEffect = 2;           // the index the peak level calls pass
constexpr uint32_t kX3DSpeakerMask = 0x3F;         // SPEAKER_5POINT1
constexpr float kSpeedOfSound = 343.5f;            // flt_820AE988
constexpr uint16_t kInvalidCategory = 0xFFFF;
constexpr uint32_t kStopImmediate = 1;             // XACT_FLAG_STOP_IMMEDIATE
constexpr uint32_t kSoundbankStateInUse = 0x80;    // XACT_SOUNDBANKSTATE_INUSE
constexpr uint16_t kAllCues = 0xFFFF;              // XACTINDEX_INVALID: every cue
constexpr uint32_t kNoBankHash = 0xFFFFFFFF;

// The workspace a GetManager wants, else workspace 0. The Xbox warns when it falls back.
AudioWorkspace_c* WorkspaceOrDefault(uint32_t workspace)
{
    AudioWorkspace_c* found = AudioWorkspaceManager_FindWorkspace(AudioWorkspaceManager_GetInstance(), workspace);
    if (!found)
        found = AudioWorkspaceManager_FindWorkspace(AudioWorkspaceManager_GetInstance(), 0);
    return found;
}

// The wavebank states AudioWavebank_c::state takes.
constexpr int32_t kWavebankToOpen = 0;
constexpr int32_t kWavebankError = 1;
constexpr int32_t kWavebankOpening = 2;
constexpr int32_t kWavebankOpen = 3;
constexpr int32_t kWavebankReading = 4;
constexpr int32_t kWavebankPreparing = 5;
constexpr int32_t kWavebankReady = 6;
constexpr int32_t kWavebankUnloading = 7;
constexpr uint32_t kWavebankAlignment = 2048;
constexpr uint8_t kNotifyCuePrepared = 1;             // XACTNOTIFICATIONTYPE_CUEPREPARED
constexpr uint8_t kNotifyCuePlay = 2;                 // XACTNOTIFICATIONTYPE_CUEPLAY
constexpr uint8_t kNotifyCueStop = 3;                 // XACTNOTIFICATIONTYPE_CUESTOP
constexpr uint8_t kNotifyCueDestroyed = 4;            // XACTNOTIFICATIONTYPE_CUEDESTROYED
constexpr uint8_t kNotifyMarker = 5;                  // XACTNOTIFICATIONTYPE_MARKER
constexpr uint8_t kNotifySoundBankDestroyed = 6;      // XACTNOTIFICATIONTYPE_SOUNDBANKDESTROYED
constexpr uint8_t kNotifyWaveBankDestroyed = 7;       // XACTNOTIFICATIONTYPE_WAVEBANKDESTROYED
constexpr uint8_t kNotifyWaveBankPrepared = 17;       // XACTNOTIFICATIONTYPE_WAVEBANKPREPARED
constexpr uint8_t kNotifyWaveBankInvalidContent = 18; // XACTNOTIFICATIONTYPE_WAVEBANKSTREAMING_INVALIDCONTENT

AssetFileReader* const kNoWavebankFile = reinterpret_cast<AssetFileReader*>(~uintptr_t{0});

constexpr uint32_t kNotificationSlots = 1024;
constexpr uint32_t kXactLookAheadMs = 250;
constexpr uint8_t kNotificationPersist = 1;           // XACT_FLAG_NOTIFICATION_PERSIST
constexpr uint8_t kRegisteredNotifications[] = {
    kNotifyWaveBankPrepared, kNotifyWaveBankInvalidContent, kNotifyWaveBankDestroyed, kNotifySoundBankDestroyed,
    kNotifyCuePrepared,      kNotifyCuePlay,                kNotifyMarker,            kNotifyCueStop,
};

// What RegisterNotification and UnregisterNotification pass: every cue, no context.
XactNotificationDesc NotificationDesc(uint8_t type)
{
    XactNotificationDesc desc = {};
    desc.type = type;
    desc.flags = kNotificationPersist;
    desc.cueIndex = 0xFFFF;
    desc.context = nullptr; // dword_82DB7398, 0 in the image
    return desc;
}

// The AllocInfo a wavebank's data goes through: the type, with 2048-byte alignment when it wants it.
AllocInfo WavebankAllocInfo(uint32_t type, bool aligned)
{
    AllocInfo info;
    AllocInfo_Init(&info, &type);
    if (aligned)
        info.alignment = kWavebankAlignment;
    return info;
}

// The entry named so, added when missing. The Xbox searches with a temporary entry of that name.
AudioCategoryEntry_c& FindOrAddCategory(AudioCategoryManager_c* manager, const char* name)
{
    auto [it, added] = manager->categories.try_emplace(name);
    if (added)
        R1_Audio_AudioCategoryEntry_c_SetName(&it->second, name);
    return it->second;
}

// Inlined into each map Init makes: Mem_DefaultAlloc, then the map's constructor.
template <typename Map>
Map* NewMap(AudioSystem_c* system)
{
    Map* map = new (std::nothrow) Map;
    if (!map)
        R1_Audio_OutOfMemory(system, nullptr);
    return map;
}
} // namespace

// 0x821BF920. Every R1 object comes from the audio allocator.
void* R1_Audio_Alloc(uint32_t size)
{
    return g_audioAllocator.AllocObject(size, AllocInfo_OfType());
}

// 0x82B49100. The Xbox then prints the message (or "Out of memory.") through printError.
void R1_Audio_OutOfMemory(AudioSystem_c* system, const char*)
{
    if (system->onOutOfMemory)
        system->onOutOfMemory();
}

// 0x82222610. The Xbox allocates its 0x200 bytes.
AudioSystem_c* AudioSystem_GetInstance()
{
    if (!g_audioSystemInstance)
    {
        void* memory = R1_Audio_Alloc(sizeof(AudioSystem_c));
        g_audioSystemInstance = memory ? new (memory) AudioSystem_c() : nullptr;
    }
    return g_audioSystemInstance;
}

// 0x82222D18
AudioWorkspaceManager_c* AudioWorkspaceManager_GetInstance()
{
    if (!g_workspaceManagerInstance)
    {
        void* memory = R1_Audio_Alloc(sizeof(AudioWorkspaceManager_c)); // 0x9C bytes on the Xbox
        g_workspaceManagerInstance = memory ? new (memory) AudioWorkspaceManager_c() : nullptr;
        if (!g_workspaceManagerInstance)
            R1_Audio_OutOfMemory(AudioSystem_GetInstance(), nullptr);
    }
    return g_workspaceManagerInstance;
}

// 0x82272818
AudioCategoryManager_c* AudioCategoryManager_GetInstance()
{
    if (!g_categoryManagerInstance)
    {
        void* memory = R1_Audio_Alloc(sizeof(AudioCategoryManager_c)); // 0x98 bytes on the Xbox
        g_categoryManagerInstance = memory ? new (memory) AudioCategoryManager_c() : nullptr;
        if (!g_categoryManagerInstance)
            R1_Audio_OutOfMemory(AudioSystem_GetInstance(), nullptr);
    }
    return g_categoryManagerInstance;
}

// 0x82274E60
AudioWavebankManager_c* AudioWavebankManager_GetInstance()
{
    if (!g_wavebankManagerInstance)
    {
        void* memory = R1_Audio_Alloc(sizeof(AudioWavebankManager_c)); // 0x54 bytes on the Xbox
        g_wavebankManagerInstance = memory ? new (memory) AudioWavebankManager_c() : nullptr;
        if (!g_wavebankManagerInstance)
            R1_Audio_OutOfMemory(AudioSystem_GetInstance(), nullptr);
    }
    return g_wavebankManagerInstance;
}

// 0x82B62E20
std::vector<AudioSoundbank_c*>* R1_Audio_GetSoundbankVector()
{
    if (!g_soundbanks)
    {
        void* memory = R1_Audio_Alloc(sizeof(std::vector<AudioSoundbank_c*>)); // 0x50 bytes on the Xbox
        g_soundbanks = memory ? AudioSoundbanks_Construct(memory) : nullptr;
        if (!g_soundbanks)
            R1_Audio_OutOfMemory(AudioSystem_GetInstance(), nullptr);
    }
    return g_soundbanks;
}

// 0x82B62DB8. The Xbox vector carries the file allocator.
std::vector<AudioSoundbank_c*>* AudioSoundbanks_Construct(void* memory)
{
    return new (memory) std::vector<AudioSoundbank_c*>();
}

// 0x82B62A80. Only the vector goes; the soundbanks it lists are not deleted here.
void R1_Audio_DestroySoundbankVector()
{
    if (std::vector<AudioSoundbank_c*>* soundbanks = g_soundbanks)
    {
        soundbanks->~vector();
        AudioSpecialEffect_dtor(soundbanks);
    }
    g_soundbanks = nullptr;
}

// 0x82B62E90. A failed allocation still pushes a null entry.
void AudioSoundbanks_Add(std::vector<AudioSoundbank_c*>* soundbanks, const AudioSoundbankDesc* descs,
                                       uint32_t count, AssetId id)
{
    soundbanks->reserve(soundbanks->size() + count);
    for (uint32_t i = 0; i < count; ++i)
    {
        void* memory = R1_Audio_Alloc(sizeof(AudioSoundbank_c)); // 0x2C bytes on the Xbox
        soundbanks->push_back(memory ? new (memory) AudioSoundbank_c(&descs[i], id) : nullptr);
    }
}

// 0x82B68220. Copies the bank data, hands it to XACT and registers every cue.
// The Xbox reports a failed allocation or a failed CreateSoundBank and registers nothing.
AudioSoundbank_c::AudioSoundbank_c(const AudioSoundbankDesc* desc, AssetId assetId)
    : id(desc->id), assetId(assetId), name(desc->name)
{
    if (id == kNoBankHash)
        id = String_HashElfLowercase(desc->name);

    const uint32_t type = 0;
    AllocInfo info;
    AllocInfo_Init(&info, &type);
    soundbankData = Allocator_OrDefault(g_fileAllocator)->AllocObject(desc->dataSize, info);
    if (!soundbankData)
        return;
    std::memcpy(soundbankData, desc->soundbankData, desc->dataSize);

    if (AudioSystem_GetInstance()->xactEngine->CreateSoundBank(soundbankData, desc->dataSize, 0, 0, &xactSoundbank) < 0)
        return;
    for (uint32_t i = 0; i < desc->cueCount; ++i)
        AudioSystem_AddSoundbankCue(AudioSystem_GetInstance(), &desc->cues[i], this, assetId);
}

// 0x82B68418. The Xbox reads the state string for its report, and reports a failed Destroy.
AudioSoundbank_c::~AudioSoundbank_c()
{
    std::string state;
    R1_Audio_AudioSoundbank_c_GetStateString(this, &state);
    xactSoundbank->Destroy();

    const uint32_t type = 4;
    AllocInfo info;
    AllocInfo_Init(&info, &type);
    Allocator_OrDefault(g_fileAllocator)->Free(soundbankData, info);
}

// 0x82B68388
bool R1_Audio_AudioSoundbank_c_GetStateString(const AudioSoundbank_c* soundbank, std::string* out)
{
    uint32_t state = 0;
    if (!soundbank->xactSoundbank || soundbank->xactSoundbank->GetState(&state) < 0)
        return false;
    *out = state == kSoundbankStateInUse ? "XACT_SOUNDBANKSTATE_INUSE" : "NONE";
    return true;
}

// 0x82B68190. The Xbox warns when XACT refuses.
void R1_Audio_AudioSoundbank_c_Stop(AudioSoundbank_c* soundbank)
{
    soundbank->xactSoundbank->Stop(kAllCues, kStopImmediate);
}

// 0x82B4C5D0. Builds the soundbank's cue and files it by cue id.
void AudioSystem_AddSoundbankCue(AudioSystem_c* system, const AudioCueDesc* desc,
                                                       AudioSoundbank_c* soundbank, AssetId id)
{
    void* memory = R1_Audio_Alloc(sizeof(AudioCueInfo_c)); // 0x2C0 bytes on the Xbox
    AudioCueInfo_c* info = memory ? new (memory) AudioCueInfo_c(desc, soundbank, id) : nullptr;
    if (!info)
    {
        R1_Audio_OutOfMemory(system, nullptr);
        return;
    }
    (*system->cues)[info->id] = info;
}

// 0x82B4C540. Builds a cue outside any soundbank and files it by cue id.
void AudioSystem_c::AddCue(const AudioCueDesc2* desc)
{
    void* memory = R1_Audio_Alloc(sizeof(AudioCueInfo_c)); // 0x2C0 bytes on the Xbox
    AudioCueInfo_c* info = memory ? new (memory) AudioCueInfo_c(desc) : nullptr;
    if (!info)
    {
        R1_Audio_OutOfMemory(this, nullptr);
        return;
    }
    (*cues)[info->id] = info;
}

// 0x82B67028
AudioCueParam* AudioCueParam_InitFromDesc(AudioCueParam* param, const AudioCueParamDesc* desc)
{
    param->targetVolume = desc->targetVolume;
    param->fadeInTime = desc->fadeInTime;
    param->fadeOutTime = desc->fadeOutTime;
    if (desc->category)
        param->category = desc->category;
    return param;
}

// 0x82B51820 is the body of the defaulted destructor, which the deleting form 0x82B51CF0 calls.

// 0x82B68170. The soundbank's name.
const char* AudioSoundbank_GetName(const AudioSoundbank_c* soundbank)
{
    return soundbank->name.c_str();
}

// 0x82B52978. A soundbank's cue; the Xbox warns when the soundbank has no index for it.
// The Xbox reports running out of memory when a reserve falls short instead of filling that list.
AudioCueInfo_c::AudioCueInfo_c(const AudioCueDesc* desc, AudioSoundbank_c* soundbank, AssetId assetId)
    : assetId(assetId), id(desc->id), soundbank(soundbank), soundbankId(soundbank->id), cueIndex(0xFFFF),
      flags(desc->flags), unkDC(desc->unk24 == 255 ? -1 : desc->unk24), priority(desc->priority), channelCount(desc->channelCount),
      minDistance(desc->minDistance), maxDistance(desc->maxDistance), isInteractive(desc->isInteractive), interactiveValue(desc->interactiveValue), loudness(desc->loudness),
      coneLoudness(desc->coneLoudness), filterScale(desc->filterScale)
{
    std::copy(std::begin(desc->sends), std::end(desc->sends), sends);
    std::copy(std::begin(desc->sendLevels), std::end(desc->sendLevels), sendLevels);
    std::copy(std::begin(desc->specialEffect), std::end(desc->specialEffect), specialEffect);
    std::copy(std::begin(desc->lowPassSettings), std::end(desc->lowPassSettings), lowPassSettings);

    if (desc->soundbankCueName)
    {
        soundbankCueName = desc->soundbankCueName;
        cueIndex = soundbank->xactSoundbank->GetCueIndex(desc->soundbankCueName);
    }
    if (desc->name)
        name = desc->name;
    soundbankName = AudioSoundbank_GetName(soundbank);
    if (desc->unk1C)
        unkC0 = desc->unk1C;
    if (desc->interactiveSlider)
        interactiveSlider = desc->interactiveSlider;

    wavebanks.reserve(desc->wavebankCount);
    for (uint32_t i = 0; i < desc->wavebankCount; ++i)
        wavebanks.push_back(AudioWavebankManager_FindById(AudioWavebankManager_GetInstance(), desc->wavebankIds[i]));

    sliderHashes.reserve(desc->sliderCount);
    sliders.reserve(desc->sliderCount);
    for (uint32_t i = 0; i < desc->sliderCount; ++i)
    {
        sliders.emplace_back(desc->sliders[i]);
        sliderHashes.push_back(String_HashElfLowercase(desc->sliders[i]));
    }

    const AudioCuePair* const points = desc->distanceCurve;
    distanceCurve.assign(points, points + desc->distancePointCount);

    ducks.reserve(desc->duckCount);
    for (uint32_t i = 0; i < desc->duckCount; ++i)
    {
        AudioCueParam param;
        ducks.push_back(*AudioCueParam_InitFromDesc(&param, &desc->ducks[i]));
    }
}

// 0x82B52418. A cue outside any soundbank, with ids hashed from its names.
// The Xbox reports running out of memory when a reserve falls short instead of filling that list.
AudioCueInfo_c::AudioCueInfo_c(const AudioCueDesc2* desc)
    : assetId(desc->assetId), id(0xFFFFFFFF), soundbankId(kNoBankHash),
      unkDC(desc->unk10 == 255 ? -1 : static_cast<int32_t>(desc->unk10)), priority(desc->priority), channelCount(desc->channelCount),
      maxDistance(desc->maxDistance), isInteractive(desc->isInteractive), interactiveValue(desc->interactiveValue), loudness(desc->loudness), coneLoudness(0),
      filterScale(desc->filterScale)
{
    std::copy(std::begin(desc->sends), std::end(desc->sends), sends);
    std::copy(std::begin(desc->sendLevels), std::end(desc->sendLevels), sendLevels);
    std::copy(std::begin(desc->specialEffect), std::end(desc->specialEffect), specialEffect);
    std::copy(std::begin(desc->lowPassSettings), std::end(desc->lowPassSettings), lowPassSettings);

    if (desc->name)
    {
        name = desc->name;
        id = String_HashElfLowercase(desc->name);
    }
    if (desc->soundbankCueName)
        soundbankCueName = desc->soundbankCueName;
    if (desc->soundbankName)
    {
        soundbankName = desc->soundbankName;
        soundbankId = String_HashElfLowercase(desc->soundbankName);
    }
    if (desc->unk0C)
        unkC0 = desc->unk0C;
    if (desc->interactiveSlider)
        interactiveSlider = desc->interactiveSlider;

    sliderHashes.reserve(desc->sliderCount);
    sliders.reserve(desc->sliderCount);
    for (uint32_t i = 0; i < desc->sliderCount; ++i)
    {
        sliders.emplace_back(desc->sliders[i]);
        sliderHashes.push_back(String_HashElfLowercase(desc->sliders[i]));
    }

    if (desc->distancePointCount)
        distanceCurve.assign(desc->distanceCurve, desc->distanceCurve + desc->distancePointCount);

    ducks.reserve(desc->duckCount);
    for (uint32_t i = 0; i < desc->duckCount; ++i)
    {
        AudioCueParam param;
        ducks.push_back(*AudioCueParam_InitFromDesc(&param, &desc->ducks[i]));
    }
}

// 0x82270BE8
void AudioNotificationList_Init(AudioNotificationLink* list)
{
    list->previous = nullptr;
    list->next = nullptr;
}

// 0x82222DF0
AudioWorkspace_c* AudioWorkspaceManager_FindWorkspace(AudioWorkspaceManager_c* manager, uint32_t workspace)
{
    const auto it = manager->workspaces.find(workspace);
    return it != manager->workspaces.end() ? it->second : nullptr;
}

// 0x8222D170. Looks the cue up in the one AudioSystem_c, whatever system is passed.
AudioCueInfo_c* AudioSystem_FindCueInfo(AudioSystem_c*, uint32_t cue)
{
    auto* cues = AudioSystem_GetInstance()->cues;
    if (!cues)
        return nullptr;
    const auto it = cues->find(cue);
    return it != cues->end() ? it->second : nullptr;
}

// 0x8223DF38
AudioListenerManager_c* R1_Audio_AudioListenerManager_c_GetManager(uint32_t workspace)
{
    return AudioWorkspace_GetListenerManager(WorkspaceOrDefault(workspace));
}

// 0x82222D88
AudioSoundSourceManager_c* R1_Audio_AudioSoundSourceManager_c_GetManager(uint32_t workspace)
{
    return WorkspaceOrDefault(workspace)->sourceManager;
}

// 0x82222F40
int32_t AudioEmitter_GetSourceId(void* handle)
{
    const uint32_t workspace = g_audioSystem->GetSoundWorkspace(handle);
    if (workspace == kInvalidWorkspace)
        return -1;
    return R1_Audio_AudioSoundSourceManager_c_FindSourceIdByHandle(
        R1_Audio_AudioSoundSourceManager_c_GetManager(workspace), handle);
}

// 0x82B5F4C8. The Xbox warns when XAudio refuses.
void R1_Audio_AudioDSPManager_c_EnableCompressor(IXAudioSubmixVoice* manager, bool enable)
{
    AudioDSP_SetEffectState(manager, kCompressorEffect, enable);
}

// 0x82B5F290. The Xbox warns when XAudio refuses.
void R1_Audio_AudioDSPManager_c_EnableBitQuantiseEffect(IXAudioSubmixVoice* manager, bool enable)
{
    AudioDSP_SetEffectState(manager, kBitQuantiseEffect, enable);
}

// 0x82B5F1D0. Sets the quantiser's parameters 1 and 0; the Xbox warns on each failure.
void R1_Audio_AudioDSPManager_c_SetBitQuantiseEffect(IXAudioSubmixVoice* manager, float a, float b)
{
    XAudioEffectParam value;
    value.value[0] = b;
    value.value[1] = 0.0f;
    AudioDSP_SetEffectParam(manager, kBitQuantiseEffect, 1, 1, &value);
    value.value[0] = a;
    AudioDSP_SetEffectParam(manager, kBitQuantiseEffect, 0, 1, &value);
}

// 0x82B494C0. Starts XAudio with the game's effects and takes its mastering voice, the quantiser and compressor
// off. The Xbox warns when either XAudio call fails.
void R1_Audio_AudioSystem_c_InitXAudio(AudioSystem_c* system, uint8_t unk, uint32_t reverbVoiceStage, uint32_t unk3)
{
    const XAudioEffectTableEntry* entries = nullptr;
    uint32_t count = 0;
    R1_Audio_GetEffectTable(&entries, &count);
    const XAudioEffectTable effects = {static_cast<uint8_t>(count), entries};
    const XAudioMasteringVoiceInit masteringVoice = {R1_Audio_GetMasteringEffectChain(system->usesPeakMeter),
                                                     0, 0};
    const XAudioEngineInit init = {6, unk, static_cast<uint8_t>(system->unk140), 0, &effects, &masteringVoice};
    XAudioInitialize(&init);
    if (XAudioGetMasteringVoice(&system->masteringVoice) >= 0)
    {
        R1_Audio_AudioDSPManager_c_EnableBitQuantiseEffect(system->masteringVoice, false);
        R1_Audio_AudioDSPManager_c_EnableCompressor(system->masteringVoice, false);
    }
    system->reverbVoiceStage = reverbVoiceStage;
    system->vf20(unk3);
}

// 0x82B5F2E0. Sets the compressor's parameters 6, 1, 2, 3, 4 and 7; the Xbox warns on each failure.
void R1_Audio_AudioDSPManager_c_SetCompressor(IXAudioSubmixVoice* manager, float gain, float threshold, float ratio,
                                              float attack, float release, float window)
{
    XAudioEffectParam value;
    value.value[0] = gain;
    value.value[1] = 0.0f;
    AudioDSP_SetEffectParam(manager, kCompressorEffect, 6, 1, &value);
    value.value[0] = threshold;
    AudioDSP_SetEffectParam(manager, kCompressorEffect, 1, 1, &value);
    value.value[0] = ratio;
    AudioDSP_SetEffectParam(manager, kCompressorEffect, 2, 1, &value);
    value.value[0] = attack;
    AudioDSP_SetEffectParam(manager, kCompressorEffect, 3, 1, &value);
    value.value[0] = release;
    AudioDSP_SetEffectParam(manager, kCompressorEffect, 4, 1, &value);
    value.value[0] = window;
    AudioDSP_SetEffectParam(manager, kCompressorEffect, 7, 1, &value);
}

// 0x82B487C8. Prepares a cue with no position or path.
void* audioPrepare2d(uint32_t cue, uint32_t workspace)
{
    return R1_Audio_audioCuePrepareDispatcher(cue, nullptr, nullptr, 0, -1, nullptr, 2, workspace, 0.0f, 2);
}

// 0x82B48810. Prepares a cue at a position.
void* Audio_PrepareCueAtPosition(uint32_t cue, const float* position, uint32_t workspace)
{
    return R1_Audio_audioCuePrepareDispatcher(cue, position, nullptr, 0, -1, nullptr, 0, workspace, 0.0f, 0);
}

// 0x82B48858. Prepares a cue on an audio path.
void* Audio_PrepareCueOnPath(uint32_t cue, int32_t path, uint32_t workspace)
{
    return R1_Audio_audioCuePrepareDispatcher(cue, nullptr, nullptr, 0, path, nullptr, 1, workspace, 0.0f, 1);
}

// 0x821C1850. The Xbox warns when it falls back to workspace 0.
AudioPathManager_c* R1_Audio_AudioPathManager_c_GetManager(uint32_t workspace)
{
    return static_cast<AudioPathManager_c*>(AudioWorkspace_GetPathManager(WorkspaceOrDefault(workspace)));
}

// 0x82272C80
AudioPathManager_c* Audio_GetPathManager(uint32_t workspace)
{
    return R1_Audio_AudioPathManager_c_GetManager(workspace);
}

// 0x821B4AC8
AudioListenerManager_c* Audio_GetListenerManager(uint32_t workspace)
{
    return R1_Audio_AudioListenerManager_c_GetManager(workspace);
}

// 0x8223AC58
AudioSoundSourceManager_c* Audio_GetSoundSourceManager(uint32_t workspace)
{
    return R1_Audio_AudioSoundSourceManager_c_GetManager(workspace);
}

// 0x82272C78
AudioSubmixVoiceReverb_c* AudioDSPManager_GetListenerReverbVoice(AudioDSPManager_c* manager, int32_t owner)
{
    return R1_Audio_AudioDSPManager_c_GetOwnedReverbVoice(manager, owner);
}

// 0x82B507A8. Whether each of the cue's wavebanks is there and not in error.
bool AudioCueInfo_AreWavebanksUsable(const AudioCueInfo_c* cue)
{
    for (const AudioWavebank_c* wavebank : cue->wavebanks)
    {
        if (!wavebank || wavebank->state == kWavebankError)
            return false;
    }
    return true;
}

// 0x8223DFA0. Whether a positioned cue is close enough to the nearest listener to be heard above 0.001.
// Cues with any of the flags bits 0x45, or without a position, always are.
bool R1_Audio_audioCuePrepareDispatcher_IsAudible(const AudioCueInfo_c* cue, const float* position, Entity* entity,
                                                  int32_t index, const AudioWorkspace_c* workspace)
{
    static const float threshold = static_cast<float>(std::pow(10.0, -3.0)); // flt_82DC1428
    AudioSystem_c* const system = AudioSystem_GetInstance();
    if (!system->cullsSounds || (!position && !entity))
        return true;
    if (cue->flags & 0x45)
        return true;

    float point[3] = {0.0f, 0.0f, 0.0f};
    if (position)
    {
        point[0] = position[0];
        point[1] = position[1];
        point[2] = position[2];
    }
    else
    {
        system->getEntityFrame(entity, index, point, nullptr, nullptr, nullptr);
    }
    float closest[4];
    const int32_t listener =
        R1_Audio_AudioListenerManager_c_GetManager(workspace->id)->GetClosestListener(point, closest);
    if (listener == -1)
        return false;
    const float x = closest[0] - point[0];
    const float y = closest[1] - point[1];
    const float z = closest[2] - point[2];
    const float distanceSq = x * x + y * y + z * z;
    if (distanceSq > cue->maxDistance * cue->maxDistance)
        return false;
    return R1_Audio_EvaluateDistanceCurve(cue, std::sqrt(distanceSq)) >= threshold;
}

// 0x82B67118. The path's centre.
void Vector3_Copy_thisadj(const AudioPath_c* path, float* out)
{
    std::copy(path->centre, path->centre + 3, out);
}

// 0x82B55620. Marks the sound source for deletion once it has no sounds.
void AudioSoundSourceManager_SetDeletesWhenSilent(AudioSoundSourceManager_c* manager, int32_t source,
                                                        uint8_t deleteWhenDone)
{
    if (AudioSoundSource_c* found = R1_Audio_AudioSoundSourceManager_c_FindSoundSource(manager, source))
        AudioSoundSource_SetDeletesWhenSilent(found, deleteWhenDone);
}

// 0x82223038
void AudioEmitter_SetSliderValue(void* handle, const char* name, float value)
{
    const uint32_t workspace = g_audioSystem->GetSoundWorkspace(handle);
    const int32_t source = AudioEmitter_GetSourceId(handle);
    if (workspace != kInvalidWorkspace && source != -1)
        R1_Audio_AudioSoundSourceManager_c_GetManager(workspace)->SetSliderValue(source, handle, name, value);
}

// 0x8223FB90. Prepares a cue at a position, an entity's sound point or a path in a sound source of its own, or
// without one. A missing cue plays the system's missingCue instead; the Xbox warns on each failure.
void* R1_Audio_audioCuePrepareDispatcher(uint32_t cue, const float* position, Entity* entity, int32_t index,
                                         int32_t path, const char* slider, int32_t, uint32_t workspace,
                                         float sliderValue, int32_t kind)
{
    AudioWorkspace_c* const found = AudioWorkspaceManager_FindWorkspace(AudioWorkspaceManager_GetInstance(), workspace);
    if (!found)
        return nullptr;

    AudioCueInfo_c* const info = AudioSystem_FindCueInfo(AudioSystem_GetInstance(), cue);
    if (!info)
    {
        AudioSystem_c* const system = AudioSystem_GetInstance();
        if (cue != 0xFFFFFFFF && system->missingCue != -1 && cue != static_cast<uint32_t>(system->missingCue))
            Audio_PlayCue2d(static_cast<uint32_t>(system->missingCue), 0);
        return nullptr;
    }
    if (!R1_Audio_audioCuePrepareDispatcher_IsAudible(info, position, entity, index, found))
        return nullptr;
    if (!AudioCueInfo_AreWavebanksUsable(info))
        return nullptr;

    // Cues with bit 31 of flags, or specialEffect[0] at 3 and specialEffect[4] at 2, never get a sound source.
    const bool sourceless = (info->flags >> 31) || (info->specialEffect[0] == 3 && info->specialEffect[4] == 2);
    void* handle = nullptr;
    if (sourceless || (!position && !entity && path == -1))
    {
        handle = R1_Audio_AudioSoundSourceManager_c_PrepareSoundMultiDispatcher(
            R1_Audio_AudioSoundSourceManager_c_GetManager(workspace), cue, 0, 0.0f, 0, kind);
    }
    else
    {
        float point[4];
        if (position)
        {
            point[0] = position[0];
            point[1] = position[1];
            point[2] = position[2];
        }
        else if (path != -1)
        {
            const AudioPath_c* audioPath = R1_Audio_AudioPathManager_c_GetAudioPath(
                R1_Audio_AudioPathManager_c_GetManager(workspace), path);
            if (!audioPath)
                return nullptr;
            Vector3_Copy_thisadj(audioPath, point);
        }
        else
        {
            AudioSystem_GetInstance()->getEntityFrame(entity, index, point, nullptr, nullptr, nullptr);
        }

        const int32_t source = R1_Audio_AudioSoundSourceManager_c_GetManager(workspace)->CreateSoundSource(path != -1);
        if (source != -1)
        {
            const int32_t chain = found->effectChain;
            const int32_t chain2 = AudioWorkspace_GetSecondEffectChain(found);
            R1_Audio_AudioSoundSourceManager_c_GetManager(workspace)->InitSoundSource(source, point, 0, path, chain, chain2);
            AudioSoundSourceManager_SetDeletesWhenSilent(R1_Audio_AudioSoundSourceManager_c_GetManager(workspace),
                                                               source, 1);
            R1_Audio_AudioSoundSourceManager_c_GetManager(workspace)->SetSoundSourceEntity(source, entity, index);
            handle = R1_Audio_AudioSoundSourceManager_c_GetManager(workspace)->PrepareSound(source, cue, 0, 0.0f, 0);
            if (!handle)
                R1_Audio_AudioSoundSourceManager_c_GetManager(workspace)->DestroySoundSource(source);
        }
    }

    if (slider && handle)
        AudioEmitter_SetSliderValue(handle, slider, sliderValue);
    return handle;
}

// 0x82B50AD8. Prepares then plays a cue; a missing cue plays the system's missingCue instead.
// The Xbox warns when the workspace or the cue is missing.
void* R1_Audio_audioCuePlayDispatcher(uint32_t cue, const float* position, Entity* entity, int32_t index, int32_t path,
                                      const char* slider, int32_t unk, uint32_t workspace, float sliderValue,
                                      int32_t kind)
{
    if (!AudioWorkspaceManager_FindWorkspace(AudioWorkspaceManager_GetInstance(), workspace))
        return nullptr;
    if (AudioSystem_FindCueInfo(AudioSystem_GetInstance(), cue))
    {
        void* handle = R1_Audio_audioCuePrepareDispatcher(cue, position, entity, index, path, slider, unk, workspace,
                                                          sliderValue, kind);
        return handle ? audioCuePlayPrepared(handle) : nullptr;
    }
    AudioSystem_c* const system = AudioSystem_GetInstance();
    if (cue != 0xFFFFFFFF && system->missingCue != -1 && cue != static_cast<uint32_t>(system->missingCue))
        Audio_PlayCue2d(static_cast<uint32_t>(system->missingCue), 0);
    return nullptr;
}

// 0x82B488A0
void* Audio_PlayCue2d(uint32_t cue, uint32_t workspace)
{
    return R1_Audio_audioCuePlayDispatcher(cue, nullptr, nullptr, 0, -1, nullptr, 2, workspace, 0.0f, 2);
}

// 0x82B48DB8. Plays a prepared cue; the sound source may replace the handle.
void* audioCuePlayPrepared(void* handle)
{
    const uint32_t workspace = g_audioSystem->GetSoundWorkspace(handle);
    const int32_t source = AudioEmitter_GetSourceId(handle);
    if (workspace == kInvalidWorkspace || source == -1)
        return nullptr;
    R1_Audio_AudioSoundSourceManager_c_GetManager(workspace)->PlayPreparedSound(source, &handle);
    return handle;
}

// 0x821ED008
void Audio_SetSoundVolume(void* handle, float volume)
{
    const uint32_t workspace = g_audioSystem->GetSoundWorkspace(handle);
    const int32_t source = AudioEmitter_GetSourceId(handle);
    if (workspace != kInvalidWorkspace && source != -1)
        R1_Audio_AudioSoundSourceManager_c_GetManager(workspace)->SetSoundVolume(source, handle, volume);
}

// 0x821B4008. Bit 0 of the cue's flags.
bool Audio_IsCueLooping(uint32_t cue)
{
    const AudioCueInfo_c* info = AudioSystem_FindCueInfo(g_audioSystem, cue);
    return info && (info->flags & 1);
}

// 0x82B4A760. Angles in channelAzimuths are radians; the rest are the member defaults.
AudioSystem_c::AudioSystem_c()
{
    channelAzimuths[0] = 0.0f;
    channelAzimuths[1] = 4.712389f;
    channelAzimuths[2] = 1.5707964f;
    channelAzimuths[3] = 5.4977875f;
    channelAzimuths[4] = 0.78539819f;
    channelAzimuths[5] = 3.926991f;
    channelAzimuths[6] = 2.3561945f;
    channelAzimuths[7] = 5.4977875f;
    channelAzimuths[8] = 0.78539819f;
    channelAzimuths[9] = 0.0f;
    channelAzimuths[10] = 6.2831855f;
    channelAzimuths[11] = 3.926991f;
    channelAzimuths[12] = 2.3561945f;
}

// 0x82B4D898. Shuts the engine down through ShutDown; the members then go with the object.
AudioSystem_c::~AudioSystem_c()
{
    ShutDown();
}

// 0x82B6CEE8 is the body of AudioSpecialEffect's defaulted destructor, which the deleting form 0x82B6CEF8 calls.

// 0x82B6A168. The R1 objects' delete: back to the file allocator as type 4.
void AudioSpecialEffect_dtor(void* block)
{
    const uint32_t type = 4;
    AllocInfo info;
    AllocInfo_Init(&info, &type);
    Allocator_OrDefault(g_fileAllocator)->Free(block, info);
}

// 0x82B4D058. Copies the config, makes the managers and starts XAudio; XACT starts in LoadSystemData.
// The Xbox warns and returns when already initialised or given no config, and warns when getFrame is null.
void AudioSystem_c::Init(const AudioManagerConfig* config)
{
    if (status || !config)
        return;

    R1RandomRanmar_InitGlobal();
    R1RandomR250_InitGlobal();
    // getReverb is built with the object; the Xbox initialises its critical section here.
    unk5C = 0;
    systemVolume = 1.0f;
    AudioNotificationList_Init(&notifications);

    streamingPacketSize = config->streamingPacketSize ? config->streamingPacketSize : 64;
    openFile = config->openFile;
    readFile = config->readFile;
    closeFile = config->closeFile;
    unk14 = config->unk0C;
    xactReadFile = config->xactReadFile;
    xactGetOverlappedResult = config->xactGetOverlappedResult;
    getListener = config->getListener;
    getEntityFrame = config->getEntityFrame;
    onOutOfMemory = config->onOutOfMemory;
    drawWorldText = config->drawWorldText;
    drawLevelMeterText = config->drawLevelMeterText;
    printDebugText = config->printDebugText;
    drawDebugShape = config->drawDebugShape;
    getFrame = config->getFrame;
    loudnessToRadius = config->loudnessToRadius;
    getReverb = config->getReverb;
    isUnderwater = config->isUnderwater;
    getCueEffects = config->getCueEffects;
    getViewportMode = config->getViewportMode;
    appendDebugText = config->appendDebugText;
    usesCueDistances = config->usesCueDistances;
    usesDoppler = config->usesDoppler;
    dopplerScale = config->dopplerScale;
    usesReverb = config->usesReverb;
    usesAllListeners = config->usesAllListeners;
    listenerReverbOnly = config->listenerReverbOnly;
    cullsSounds = config->cullsSounds;
    distanceScalar = config->distanceScalar > 0.0f ? config->distanceScalar : 1.0f;
    metresPerUnit = config->metresPerUnit;
    speedOfSound = config->unk8C;
    loadsWavebanksOnDemand = config->loadsWavebanksOnDemand;
    wavebankMemoryLimit = config->wavebankMemoryLimit;
    wavebankUnloadDelay = config->wavebankUnloadDelay;
    makesFilterChain = config->makesFilterChain;
    prefixesPrints = config->prefixesPrints;
    printInfo = config->printInfo;
    printWarning = config->printWarning;
    printError = config->printError;
    missingCue = config->missingCue ? static_cast<int32_t>(config->missingCue) : -1;
    unk140 = config->unk1C;
    for (int i = 0; i < 4; ++i)
        rearShares[i] = config->rearShares[i];
    max3dSounds = static_cast<int32_t>(config->max3dSounds);
    loudSoundThreshold = config->loudSoundThreshold;
    speakerAngles[0] = config->firstSpeakerAngle;
    for (int i = 0; i < 4; ++i)
        speakerAngles[1 + i] = config->speakerAngles[i];

    wavebankManager = AudioWavebankManager_GetInstance();
    soundbanks = R1_Audio_GetSoundbankVector();
    categoryManager = AudioCategoryManager_GetInstance();
    workspaceManager = AudioWorkspaceManager_GetInstance();
    maxPreparesPerFrame = config->maxPreparesPerFrame;
    maxPrepareWait = config->maxPrepareWait;
    if (max3dSounds > 0)
        loudSoundRecords.reserve(max3dSounds);

    cues = NewMap<std::map<uint32_t, AudioCueInfo_c*>>(this);
    cueInstances = NewMap<std::map<const void*, AudioCueInstance_c*>>(this);
    cueWorkspaces = NewMap<std::map<const void*, uint32_t>>(this);
    variableDefaults = NewMap<std::map<std::string, float>>(this);

    connectionModel = config->connectionModel;
    usesPeakMeter = config->usesPeakMeter;
    zeroesCentre = config->zeroesCentre;
    R1_Audio_AudioSystem_c_InitXAudio(this, static_cast<uint8_t>(config->unk20), config->reverbVoiceStage, config->unk48);
    X3DAudio_Initialize(kX3DSpeakerMask, distanceScalar * kSpeedOfSound, x3dAudioHandle);
    workspaceManager->CreateWorkspaceObject(0);
    xactSettings = nullptr;
    status = kStatusInitialised;
}

// 0x82B4D518. Starts XACT the first time, loads the banks and stores the global variable defaults.
void AudioSystem_c::LoadSystemData(const AudioSystemData* data, const char* directory, AssetId id)
{
    if (status == kStatusInitialised)
        R1_Audio_AudioSystem_c_InitXACT(this, data->settings, data->settingsSize, id);
    AudioWavebankManager_AddWavebanks(wavebankManager, data->wavebanks, data->wavebankCount, directory, id);
    AudioSoundbanks_Add(soundbanks, data->soundbanks, data->soundbankCount, id);

    for (uint32_t i = 0; i < data->variableCount; ++i)
    {
        const AudioVariableInit& variable = data->variables[i];
        if (variable.hasDefault)
            (*variableDefaults)[std::string(variable.name)] = variable.value;
    }
}

// 0x822511A0. Nothing runs twice on one frame, or before XACT is up.
// The Xbox warns on a second tick in a frame and on an unknown status.
void AudioSystem_c::Tick(float frameTime)
{
    unk1F8 = 0;
    if (g_audioDisabled)
        return;

    uint32_t frame = 0;
    if (getFrame)
    {
        AudioFrameInfo info;
        getFrame(&info);
        frame = info.frame;
    }
    if (frame == lastFrame)
        return;

    if (status == kStatusRunning)
    {
        preparesThisFrame = 0;
        R1_Audio_AudioSystem_c_BuildDebugText(this);
        AudioSystem_DeleteLoudSoundRecords(this);
        R1_Audio_AudioSystem_c_NotificationTick(this, 0);
        R1_Audio_AudioSystem_c_TickWavebanks(wavebankManager, frameTime);
        workspaceManager->Update(frameTime);
        AudioCategoryManager_Tick(categoryManager, frameTime);
        xactEngine->DoWork();
    }
    else if (status == kStatusShuttingDown)
    {
        R1_Audio_AudioSystem_c_NotificationTick(this, 0);
        R1_Audio_AudioSystem_c_TickWavebanks(AudioSystem_GetInstance()->wavebankManager, frameTime);
        R1_Audio_AudioSystem_c_NotificationTick(this, 0);
        AudioWorkspaceManager_GetInstance()->Update(0.0f);
        if (xactEngine)
            xactEngine->DoWork();
    }
}

// 0x8230E408
uint32_t AudioSystem_c::GetEngineStatus()
{
    return status;
}

// 0x82B49320
void AudioSystem_c::SetDefaultDistanceScalar(float value)
{
    distanceScalar = value;
}

// 0x821EBE60
float AudioSystem_c::GetDefaultDistanceScalar()
{
    return distanceScalar;
}

// 0x821C1C18. The Xbox warns when XACT refuses the value.
void AudioSystem_c::GlobalVariableSetValue(const char* name, float value)
{
    if (!xactEngine)
        return;
    const uint16_t index = xactEngine->GetGlobalVariableIndex(name);
    if (index != kInvalidVariable)
        xactEngine->SetGlobalVariable(index, value);
}

// 0x82B4AAE0. Back to the default LoadSystemData stored; the Xbox warns when there's none.
void AudioSystem_c::GlobalVariableResetValue(const char* name)
{
    if (!xactEngine)
        return;
    const auto found = variableDefaults->find(name);
    if (found != variableDefaults->end())
        AudioSystem_GetInstance()->GlobalVariableSetValue(name, found->second);
}

// 0x82B4ACC0. 0 when XACT isn't up or doesn't know the name; the Xbox warns on the failures.
float AudioSystem_c::GlobalVariableGetValue(const char* name)
{
    float value = 0.0f;
    if (!xactEngine)
        return value;
    const uint16_t index = xactEngine->GetGlobalVariableIndex(name);
    if (index != kInvalidVariable)
        xactEngine->GetGlobalVariable(index, &value);
    return value;
}

// 0x82B4ABC0
void AudioSystem_c::ResetGlobalVariables()
{
    if (!xactEngine)
        return;
    for (const auto& [name, value] : *variableDefaults)
        AudioSystem_GetInstance()->GlobalVariableSetValue(name.c_str(), value);
}

// 0x82B4AD90. One debug line per global variable LoadSystemData stored, with its current value.
void AudioSystem_c::PrintGlobalVariables()
{
    if (!variableDefaults)
        return;
    char text[512] = {};
    AudioDebugText debug = {}; // the Xbox leaves all but colour and text unset
    debug.colour[0] = 0;
    debug.colour[1] = debug.colour[2] = debug.colour[3] = 0xFF;
    debug.text = text;
    for (const auto& entry : *variableDefaults)
    {
        const float value = AudioSystem_GetInstance()->GlobalVariableGetValue(entry.first.c_str());
        std::snprintf(text, sizeof(text), "%s:    %.2f\n", entry.first.c_str(), value);
        text[sizeof(text) - 1] = 0;
        if (printDebugText)
            printDebugText(&debug);
    }
}

// 0x82B4B038. The output's analog mode, then its digital one, while XACT runs.
void AudioSystem_c::PrintSpeakerConfig()
{
    if (AudioSystem_GetInstance()->status != kStatusRunning)
        return;
    uint32_t config = 0;
    if (XAudioGetSpeakerConfig(&config) != 0)
        return;
    AudioDebugText debug = {}; // the Xbox leaves all but colour and text unset
    debug.colour[0] = debug.colour[1] = debug.colour[2] = debug.colour[3] = 0xFF;

    switch (config & 0xFFFF)
    {
    case 1: debug.text = "Analog Surround"; break;
    case 2: debug.text = "Analog Mono"; break;
    case 3: debug.text = "Analog Stereo Bypass"; break;
    default: debug.text = "Analog Unknown"; break;
    }
    if (const auto callback = AudioSystem_GetInstance()->printDebugText)
        callback(&debug);

    switch (config & 0xFFFF0000)
    {
    case 0x10000: debug.text = "Dolby Digital"; break;
    case 0x20000: debug.text = "Digital Wma Pro"; break;
    default: debug.text = "Digital Unknown"; break;
    }
    if (const auto callback = AudioSystem_GetInstance()->printDebugText)
        callback(&debug);
}

// 0x82B4B160. The resource counts, then one line per workspace, while XACT runs.
void AudioSystem_c::PrintResourceStats()
{
    if (AudioSystem_GetInstance()->status != kStatusRunning)
        return;
    char text[1024] = {};
    AudioDebugText debug = {}; // the Xbox leaves all but colour and text unset
    debug.colour[0] = debug.colour[1] = debug.colour[2] = debug.colour[3] = 0xFF;
    debug.text = text;

    std::snprintf(text, sizeof(text),
                  "Current Audio Resources: %d wavebanks, %d soundbanks, %d cues, %d workspaces\n",
                  AudioWavebankManager_CountWavebanks(wavebankManager), static_cast<int>(soundbanks->size()),
                  static_cast<int>(cues->size()), static_cast<int>(workspaceManager->workspaces.size()));
    if (printDebugText)
        printDebugText(&debug);

    for (const auto& [id, workspace] : AudioWorkspaceManager_GetInstance()->workspaces)
    {
        std::snprintf(text, sizeof(text),
                      "Workspace 0x%08x: %d cue instances, %d submix voices, %d clusters, %d sound sources, "
                      "%d listeners%s\n",
                      workspace->id, AudioWorkspace_CountSounds(workspace),
                      AudioWorkspace_CountSubmixVoices(workspace), AudioWorkspace_CountClusters(workspace),
                      AudioWorkspace_CountSoundSources(workspace), AudioWorkspace_CountListeners(workspace),
                      AudioWorkspace_IsPaused(workspace) ? ", (paused)" : "");
        if (printDebugText)
            printDebugText(&debug);
    }
}

namespace
{
// PrintVoiceStats' highest counts so far; the frame count keeps its lowest nonzero one.
int32_t s_maxTotalVoices, s_maxSubmixVoices, s_maxSourceVoices, s_maxPcmVoices, s_maxXmaVoices, s_maxXmaSamplesReady, // 0x82DC1400, 0x82DC1404, 0x82DC1408, 0x82DC140C, 0x82DC1410, 0x82DC1414
    s_maxXmaSamplesUsed; // 0x82DC1418
uint64_t s_maxTicksMin, s_maxTicksAverage, s_maxTicksMax, s_maxTicks, s_minFramesProcessed; // 0x82DC13D0, 0x82DC13D8, 0x82DC13E0, 0x82DC13E8, 0x82DC13F8
} // namespace

// 0x82B4B450. XAudio's voice counts and driver timings now and at their peaks, while XACT runs.
void AudioSystem_c::PrintVoiceStats()
{
    if (AudioSystem_GetInstance()->status != kStatusRunning)
        return;
    char text[1024] = {};
    AudioDebugText debug = {}; // the Xbox leaves all but colour and text unset
    debug.colour[0] = debug.colour[1] = debug.colour[2] = debug.colour[3] = 0xFF;
    debug.text = text;

    XAudioDriverPerformance performance = {};
    XAudioQueryDriverPerformance(&performance);
    XAudioVoiceCounts voices = {};
    XAudioGetVoiceCounts(&voices);

    s_maxSourceVoices = std::max(s_maxSourceVoices, voices.source);
    s_maxXmaVoices = std::max(s_maxXmaVoices, voices.xma);
    s_maxPcmVoices = std::max(s_maxPcmVoices, voices.pcm);
    s_maxSubmixVoices = std::max(s_maxSubmixVoices, voices.submix);
    s_maxTotalVoices = std::max(s_maxTotalVoices, voices.total);
    s_maxXmaSamplesReady = std::max(s_maxXmaSamplesReady, voices.xmaSamplesReady);
    s_maxXmaSamplesUsed = std::max(s_maxXmaSamplesUsed, voices.xmaSamplesUsed);
    if (!s_minFramesProcessed || s_minFramesProcessed >= performance.framesProcessed)
        s_minFramesProcessed = performance.framesProcessed;
    s_maxTicks = std::max(s_maxTicks, performance.ticks);
    s_maxTicksMin = std::max(s_maxTicksMin, performance.ticksMin);
    s_maxTicksAverage = std::max(s_maxTicksAverage, performance.ticksAverage);
    s_maxTicksMax = std::max(s_maxTicksMax, performance.ticksMax);

    const auto print = [&](const char* format, auto... args)
    {
        std::snprintf(text, sizeof(text), format, args...);
        if (printDebugText)
            printDebugText(&debug);
    };
    // The Xbox passes the 64-bit counts to %d, which prints their low halves.
    const auto low = [](uint64_t value) { return static_cast<int32_t>(value); };
    print("Active Voices - Source: %d (%d XMA, %d PCM)\n", voices.source, voices.xma, voices.pcm);
    print("Max Active Voices - Source: %d (%d XMA, %d PCM)\n", s_maxSourceVoices, s_maxXmaVoices, s_maxPcmVoices);
    print("Active Voices - Submix: %d\n", voices.submix);
    print("Max Active Voices - Submix: %d\n", s_maxSubmixVoices);
    print("Active Voices - TOTAL: %d\n", voices.total);
    print("Max Active Voices - TOTAL: %d\n", s_maxTotalVoices);
    print("%d XMA samples ready, %d used\n", voices.xmaSamplesReady, voices.xmaSamplesUsed);
    print("Max %d XMA samples ready, %d used\n", s_maxXmaSamplesReady, s_maxXmaSamplesUsed);
    print("%d frames processed (in %d ticks, %d ticks/sec)\n", low(performance.framesProcessed),
          low(performance.ticks), low(performance.ticksPerSecond));
    print("Min %d frames processed (in max %d ticks\n", low(s_minFramesProcessed), low(s_maxTicks));
    print("Num Ticks MIN: %d, AVE: %d, MAX: %d\n", low(performance.ticksMin), low(performance.ticksAverage),
          low(performance.ticksMax));
    print("Max Num Ticks MIN: %d, AVE: %d, MAX: %d\n", low(s_maxTicksMin), low(s_maxTicksAverage),
          low(s_maxTicksMax));
}

// 0x82B4B8F8. Every cue as an HTML table through R1_Audio_Info, with its headings again each 50 rows.
void AudioSystem_c::PrintCueTable()
{
    AudioSystem_c* const system = AudioSystem_GetInstance();
    if (system->status != kStatusRunning)
        return;
    R1_Audio_Info(system, "Number of cues played so far: %d\n", nextSoundHandle - 1);
    R1_Audio_Info(system, "<TABLE width=\"100%%\">");
    int32_t row = 0;
    for (const auto& [id, info] : *cues)
    {
        if (row % 50 == 0)
        {
            R1_Audio_Info(system, "<TR>");
            R1_Audio_Info(system, "<TD align=\"center\"><STRONG>Idx</STRONG></TD>");
            R1_Audio_Info(system, "<TD><STRONG>Cue Name</STRONG></TD>");
            R1_Audio_Info(system, "<TD align=\"center\"><STRONG>Cue Id</STRONG></TD>");
            if (usesCueDistances)
            {
                R1_Audio_Info(system, "<TD align=\"center\"><STRONG>Min Distance</STRONG></TD>");
                R1_Audio_Info(system, "<TD align=\"center\"><STRONG>Max Distance</STRONG></TD>");
            }
            R1_Audio_Info(system, "<TD align=\"center\"><STRONG>Sliders</STRONG></TD>");
            R1_Audio_Info(system, "<TD align=\"center\"><STRONG>Flags</STRONG></TD>");
            R1_Audio_Info(system, "</TR>");
        }
        R1_Audio_Info(system, "<TR>");
        R1_Audio_Info(system, "<TD align=\"centre\">%d</TD>", row);
        R1_Audio_Info(system, "<TD>%s</TD>", AudioCueInfo_GetName(info)->c_str());
        R1_Audio_Info(system, "<TD align=\"center\">0x%08x</TD>", info->id);
        if (usesCueDistances)
        {
            R1_Audio_Info(system, "<TD align=\"center\">%.2f</TD>", AudioCueInfo_GetMinDistance(info));
            R1_Audio_Info(system, "<TD align=\"center\">%.2f</TD>", AudioCueInfo_GetMaxDistance(info));
        }
        R1_Audio_Info(system, "<TD align=\"center\">");
        for (const std::string& slider : *AudioCueInfo_GetSliders(info))
            R1_Audio_Info(system, "%s", slider.c_str()); // the Xbox passes the name as the format
        R1_Audio_Info(system, "</TD>");
        R1_Audio_Info(system, "<TD align=\"center\">%d</TD>", info->flags);
        R1_Audio_Info(system, "</TR>");
        ++row;
    }
    R1_Audio_Info(system, "</TABLE>\n");
}

// 0x82B4BD18. The system's and each workspace's volume and distance scalar, through R1_Audio_Info.
void AudioSystem_c::PrintVolumeInfo()
{
    AudioSystem_c* const system = AudioSystem_GetInstance();
    if (system->status != kStatusRunning)
        return;
    R1_Audio_Info(system, "<STRONG>Audio System</STRONG>\n");
    R1_Audio_Info(system, "System Volume: %.2f (%.2fdB)\n", systemVolume, Audio_LinearToDecibelsThunk(systemVolume));
    R1_Audio_Info(system, "System Distance Scalar: %.2f\n", distanceScalar);
    for (const auto& [id, workspace] : AudioWorkspaceManager_GetInstance()->workspaces)
    {
        R1_Audio_Info(system, "<STRONG>Workspace ID: %d<STRONG>\n", workspace->id);
        const float volume = AudioWorkspace_GetAudibleVolume(workspace);
        R1_Audio_Info(system, "Workspace Volume: %.2f (%.2fdB)\n", volume, Audio_LinearToDecibelsThunk(volume));
        R1_Audio_Info(system, "Workspace Distance Scalar: %.2f\n", AudioWorkspace_GetDistanceScalar(workspace));
        R1_Audio_Info(system, "Number of Cues Currently Playing in Workspace: %d\n",
                      AudioWorkspace_CountSounds(workspace));
    }
}

// 0x82B4BF20. The lowest cue id while XACT runs, else 0xFFFFFFFF.
uint32_t AudioSystem_c::GetFirstCueId()
{
    if (AudioSystem_GetInstance()->status != kStatusRunning || cues->empty())
        return 0xFFFFFFFF;
    return cues->begin()->first;
}

// 0x82B4BFC8. The id after the cue's while XACT runs, else 0xFFFFFFFF.
uint32_t AudioSystem_c::GetNextCueId(uint32_t cue)
{
    if (AudioSystem_GetInstance()->status != kStatusRunning)
        return 0xFFFFFFFF;
    auto it = cues->find(cue);
    if (it == cues->end() || ++it == cues->end())
        return 0xFFFFFFFF;
    return it->first;
}

// 0x82B4C0C0. The pick runs from 0 to the cue count inclusive, so it can miss and give 0xFFFFFFFF.
uint32_t AudioSystem_c::GetRandomCueId()
{
    if (AudioSystem_GetInstance()->status != kStatusRunning)
        return 0xFFFFFFFF;
    auto it = cues->begin();
    std::advance(it, R1Random_IntInRange(0, static_cast<int32_t>(cues->size())));
    return it != cues->end() ? it->first : 0xFFFFFFFF;
}

// 0x82B49C78. The Xbox warns when the cue is unknown, then reads through a null cue.
uint32_t AudioSystem_c::GetSoundChannelNum(uint32_t cue)
{
    const auto it = cues->find(cue);
    return it != cues->end() ? it->second->channelCount : 0;
}

// 0x82B49BB0. Whether the slider's hash is among the cue's; the Xbox warns when the cue is unknown.
bool AudioSystem_c::IsCueAttachedToSlider(uint32_t cue, uint32_t slider)
{
    const auto it = cues->find(cue);
    if (it == cues->end())
        return false;
    const std::vector<uint32_t>& sliders = it->second->sliderHashes;
    return std::find(sliders.begin(), sliders.end(), slider) != sliders.end();
}

// 0x82B4C408
bool AudioSystem_c::IsSameCue(uint32_t cue, uint32_t cue2)
{
    const AudioCueInfo_c* info = AudioSystem_FindCueInfo(this, cue);
    const AudioCueInfo_c* info2 = AudioSystem_FindCueInfo(this, cue2);
    if (!info || !info2 || info->soundbankId != info2->soundbankId)
        return false;
    return *AudioCueInfo_GetSoundbankCueName(info) == *AudioCueInfo_GetSoundbankCueName(info2);
}

// 0x82B4D630. Drops the asset's cues, soundbanks and wavebanks; XACT's own asset shuts XACT down.
void AudioSystem_c::UnloadAsset(AssetId id)
{
    if (xactAsset == id)
    {
        R1_Audio_AudioSystem_c_ShutDownXACT(this);
        return;
    }
    AudioSoundbanks_StopAsset(soundbanks, id);
    R1_Audio_AudioSystem_c_NotificationTick(this, 0);

    auto* cues = AudioSystem_GetInstance()->cues;
    for (auto it = cues->begin(); it != cues->end();)
    {
        if (it->second->assetId == id)
        {
            delete it->second;
            it = cues->erase(it);
        }
        else
        {
            ++it;
        }
    }

    AudioSoundbanks_RemoveAsset(soundbanks, id);
    AudioWavebankManager_RemoveAsset(wavebankManager, id);
    R1_Audio_AudioSystem_c_NotificationTick(this, 0);
}

// 0x82B62960. Stops the asset's soundbanks, or every one for 0xFFFFFFFF.
void AudioSoundbanks_StopAsset(std::vector<AudioSoundbank_c*>* soundbanks, AssetId id)
{
    for (AudioSoundbank_c* soundbank : *soundbanks)
        if (id == soundbank->assetId || id == 0xFFFFFFFF)
            R1_Audio_AudioSoundbank_c_Stop(soundbank);
}

// 0x82B63038. Deletes the asset's soundbanks, or every one for 0xFFFFFFFF, then trims the vector.
void AudioSoundbanks_RemoveAsset(std::vector<AudioSoundbank_c*>* soundbanks, AssetId id)
{
    for (auto it = soundbanks->begin(); it != soundbanks->end();)
    {
        if (id != (*it)->assetId && id != 0xFFFFFFFF)
        {
            ++it;
            continue;
        }
        if (AudioSoundbank_c* soundbank = *it)
        {
            soundbank->~AudioSoundbank_c();
            AudioSpecialEffect_dtor(soundbank);
        }
        it = soundbanks->erase(it);
    }
    soundbanks->shrink_to_fit(); // the Xbox copies the vector and swaps the copy in
}

// 0x82B59FD0. Deletes the asset's wavebanks, or every one for 0xFFFFFFFF, then trims the list.
void AudioWavebankManager_RemoveAsset(AudioWavebankManager_c* manager, AssetId id)
{
    for (auto it = manager->wavebanks.begin(); it != manager->wavebanks.end();)
    {
        if (id != (*it)->assetId && id != 0xFFFFFFFF)
        {
            ++it;
            continue;
        }
        delete *it;
        it = manager->wavebanks.erase(it);
    }
    manager->wavebanks.shrink_to_fit(); // the Xbox copies the vector and swaps the copy in
}

// A queued XACT notification; 40 bytes on the Xbox.
struct AudioNotificationNode : AudioNotificationLink
{
    XactNotification notification; // 0x08, the 29 bytes XACT gave
    uint8_t isUsed = 0;            // 0x25, set while the slot is taken
};

uint32_t s_nextNotificationSlot;                               // 0x82DB739C, the slot the callback tries first
AudioNotificationNode s_notificationNodes[kNotificationSlots]; // 0x82DB73A0, the callback's slots

// 0x8224D070. XACT's callback: queues the notification, and quarantines a destroyed cue's instance at once.
// The Xbox reports running out of slots, an unknown destroyed cue, and every destroyed cue.
void R1_Audio_audioSystemNotificationCallback(const XactNotification* notification)
{
    AudioSystem_c* system = AudioSystem_GetInstance();
    std::lock_guard lock(system->notificationLock);

    uint32_t slot = s_nextNotificationSlot;
    for (uint32_t tries = 0; tries < kNotificationSlots; ++tries)
    {
        AudioNotificationNode& node = s_notificationNodes[slot];
        if (!node.isUsed)
        {
            node.notification = *notification;
            AudioNotificationList_Append(&AudioSystem_GetInstance()->notifications, &node);
            node.isUsed = 1;
            s_nextNotificationSlot = (slot + 1) & (kNotificationSlots - 1);
            break;
        }
        slot = (slot + 1) & (kNotificationSlots - 1);
    }

    if (notification->type == kNotifyCueDestroyed)
    {
        AudioCueInstance_c* cue = R1_Audio_AudioSystem_c_FindCueByHandle(AudioSystem_GetInstance(), notification->cue);
        if (cue == notification->context)
            R1_Audio_AudioCueInstance_c_QuarantineCue(cue);
    }
}

// 0x821B7970. Appends the node; with the list empty its previous points at the head.
void AudioNotificationList_Append(AudioNotificationLink* list, AudioNotificationLink* node)
{
    AudioNotificationLink* last = list;
    while (last->next)
        last = last->next;
    last->next = node;
    node->previous = last;
    node->next = nullptr;
}

// 0x82C62888. Unlinks a node that has one before it.
void AudioNotificationLink_Unlink(AudioNotificationLink* node)
{
    AudioNotificationLink* next = node->next;
    AudioNotificationLink* previous = node->previous;
    previous->next = next;
    if (next)
        next->previous = previous;
    node->previous = nullptr;
    node->next = nullptr;
}

// 0x821DA270. Takes the queued notifications and hands each on. A cue's stop with its destroy queued
// behind is skipped, the destroy going first in its place. The Xbox warns on types it has no handler for.
void R1_Audio_AudioSystem_c_NotificationTick(AudioSystem_c* system, bool doWork)
{
    if (doWork && system->xactEngine)
        system->xactEngine->DoWork();

    AudioNotificationLink* node;
    {
        std::lock_guard lock(system->notificationLock);
        node = system->notifications.next;
        if (node)
        {
            node->previous = nullptr;
            AudioNotificationList_Init(&system->notifications);
        }
    }

    while (node)
    {
        const XactNotification& notification = static_cast<AudioNotificationNode*>(node)->notification;
        switch (notification.type)
        {
        case kNotifyCuePrepared:
        case kNotifyCuePlay:
        case kNotifyCueDestroyed:
        case kNotifyMarker:
            R1_Audio_AudioSystem_c_DispatchCueNotification(system, &notification);
            break;
        case kNotifyCueStop:
        {
            AudioNotificationLink* later = node->next;
            while (later)
            {
                const XactNotification& other = static_cast<AudioNotificationNode*>(later)->notification;
                if (other.type == kNotifyCueDestroyed && other.cue == notification.cue)
                    break;
                later = later->next;
            }
            if (later)
            {
                R1_Audio_AudioSystem_c_DispatchCueNotification(system, &static_cast<AudioNotificationNode*>(later)->notification);
                AudioNotificationLink_Unlink(later);
                std::lock_guard lock(system->notificationLock);
                static_cast<AudioNotificationNode*>(later)->isUsed = 0;
            }
            else
            {
                R1_Audio_AudioSystem_c_DispatchCueNotification(system, &notification);
            }
            break;
        }
        case kNotifyWaveBankDestroyed:
        case kNotifyWaveBankPrepared:
            R1_Audio_AudioWavebankManager_c_ProcessNotification(system->wavebankManager, &notification);
            break;
        default:
            break;
        }

        AudioNotificationLink* next = node->next;
        if (next)
            next->previous = nullptr;
        {
            std::lock_guard lock(system->notificationLock);
            static_cast<AudioNotificationNode*>(node)->isUsed = 0;
        }
        node = next;
    }
}

// 0x822568D8. A destroyed cue's notification goes nowhere here; the Xbox warns on it while the cue
// is still live, and on notifications for unknown cues.
void R1_Audio_AudioSystem_c_DispatchCueNotification(AudioSystem_c*, const XactNotification* notification)
{
    AudioCueInstance_c* cue = R1_Audio_AudioSystem_c_FindCueByHandle(AudioSystem_GetInstance(), notification->cue);
    if (notification->type == kNotifyCueDestroyed)
        return;
    if (cue)
        R1_Audio_AudioCueInstance_c_ProcessNotification(cue, notification);
}

// 0x82256A40
AudioCueInstance_c* R1_Audio_AudioSystem_c_FindCueByHandle(AudioSystem_c* system, const void* handle)
{
    const auto it = system->cueInstances->find(handle);
    return it != system->cueInstances->end() ? it->second : nullptr;
}

// 0x82B4C2F8
void R1_Audio_AudioSystem_c_RegisterNotifications(AudioSystem_c* system)
{
    for (const uint8_t type : kRegisteredNotifications)
        R1_Audio_AudioSystem_c_RegisterNotification(system, type);
}

// 0x82B4C380
void R1_Audio_AudioSystem_c_UnregisterNotifications(AudioSystem_c* system)
{
    for (const uint8_t type : kRegisteredNotifications)
        R1_Audio_AudioSystem_c_UnregisterNotification(system, type);
}

// 0x82B4A980. Persistent, for every cue; the Xbox warns when XACT refuses.
void R1_Audio_AudioSystem_c_RegisterNotification(AudioSystem_c* system, uint8_t type)
{
    if (!system->xactEngine)
        return;
    const XactNotificationDesc desc = NotificationDesc(type);
    system->xactEngine->RegisterNotification(&desc);
}

// 0x82B4AA30. The Xbox warns when XACT refuses.
void R1_Audio_AudioSystem_c_UnregisterNotification(AudioSystem_c* system, uint8_t type)
{
    if (!system->xactEngine)
        return;
    const XactNotificationDesc desc = NotificationDesc(type);
    system->xactEngine->UnRegisterNotification(&desc);
}

// 0x82544178
bool AudioWavebank_HasFile(const AudioWavebank_c* wavebank, const void* file)
{
    return wavebank->file == file;
}

// 0x821B14A0. The wavebank reading the file; null when none.
AudioWavebank_c* AudioWavebankManager_FindByFile(AudioWavebankManager_c* manager,
                                                                 const void* file)
{
    const auto it = std::find_if(manager->wavebanks.begin(), manager->wavebanks.end(),
                                 [file](const AudioWavebank_c* wavebank) { return AudioWavebank_HasFile(wavebank, file); });
    return it != manager->wavebanks.end() ? *it : nullptr;
}

// 0x82B492C0. Puts the bytes read into the overlapped's InternalHigh.
uint32_t AudioSystem_OnXactReadDone(AssetFileReader*, uint32_t size, void* overlapped)
{
    static_cast<XactOverlapped*>(overlapped)->internalHigh = size;
    return 0;
}

// 0x82B4AF90. XACT's read: clamps it to the wavebank's file, then hands it to the game's read callback.
int32_t AudioSystem_ReadXactFile(void* file, void* buffer, uint32_t size, uint32_t* read,
                                                 void* overlapped)
{
    auto* pending = static_cast<XactOverlapped*>(overlapped);
    if (read)
        *read = 0;
    pending->internalHigh = ~uintptr_t{0};
    if (const AudioWavebank_c* wavebank = AudioWavebankManager_FindByFile(AudioWavebankManager_GetInstance(), file))
    {
        const uint32_t left = wavebank->fileSize - pending->offset;
        if (size >= left)
            size = left;
    }
    platform::SetLastError(kErrorIoPending);
    AudioSystem_GetInstance()->readFile(static_cast<AssetFileReader*>(file), pending->offset, size, buffer,
                                    AudioSystem_OnXactReadDone, overlapped);
    return 1;
}

// 0x82B4C9C0. Copies the global settings and starts XACT on them, using the game's file callbacks.
// The Xbox warns on missing settings, a failed allocation and failed XACT calls.
void R1_Audio_AudioSystem_c_InitXACT(AudioSystem_c* system, const void* settings, uint32_t size, AssetId id)
{
    if (!settings || !size)
        return;

    const uint32_t type = 0;
    AllocInfo info;
    AllocInfo_Init(&info, &type);
    system->xactSettings = Allocator_OrDefault(g_fileAllocator)->AllocObject(size, info);
    if (!system->xactSettings)
        return;

    XactRuntimeParams params = {};
    std::memcpy(system->xactSettings, settings, size);
    params.globalSettingsBuffer = system->xactSettings;
    params.globalSettingsBufferSize = size;
    if (system->xactReadFile && system->xactGetOverlappedResult)
    {
        params.readFileCallback = system->xactReadFile;
        params.getOverlappedResultCallback = system->xactGetOverlappedResult;
    }
    else if (system->openFile && system->readFile)
    {
        params.readFileCallback = AudioSystem_ReadXactFile;
        params.getOverlappedResultCallback = XactFile_GetOverlappedResult;
    }
    params.lookAheadTime = kXactLookAheadMs;
    params.notificationCallback = R1_Audio_audioSystemNotificationCallback;

    if (XACTCreateEngine(0, &system->xactEngine) >= 0 && system->xactEngine->Initialize(&params) >= 0)
    {
        R1_Audio_AudioSystem_c_RegisterNotifications(system);
        system->xactAsset = id;
        system->status = kStatusRunning;
        return;
    }

    // The copy is freed but xactSettings keeps pointing at it.
    const uint32_t freeType = 4;
    AllocInfo_Init(&info, &freeType);
    Allocator_OrDefault(g_fileAllocator)->Free(system->xactSettings, info);
}

// 0x82B4CBC8. Stops every cue until none play, then frees the cues, soundbanks and wavebanks and shuts XACT down.
// The Xbox logs each cue's XACT state as it stops it, and warns when XACT won't shut down.
void R1_Audio_AudioSystem_c_ShutDownXACT(AudioSystem_c* system)
{
    system->status = kStatusShuttingDown;
    while (AudioWorkspaceManager_HasPlayingSounds(system->workspaceManager) || !system->cueInstances->empty())
    {
        system->workspaceManager->StopAllSounds(-1, 1);
        system->Tick(1.0f);
        for (const auto& [handle, cue] : *system->cueInstances)
            R1_Audio_AudioCueInstance_c_Stop(cue, 1);
    }

    auto* cues = AudioSystem_GetInstance()->cues;
    for (auto it = cues->begin(); it != cues->end();)
    {
        delete it->second;
        it = cues->erase(it);
    }

    AudioSoundbanks_RemoveAsset(system->soundbanks, 0xFFFFFFFF);
    R1_Audio_AudioSystem_c_TickWavebanks(system->wavebankManager, 1.0f);
    AudioWavebankManager_RemoveAsset(system->wavebankManager, 0xFFFFFFFF);
    system->Tick(1.0f);
    R1_Audio_AudioSystem_c_UnregisterNotifications(system);
    AudioCategoryManager_Clear(AudioSystem_GetInstance()->categoryManager);

    if (system->xactEngine)
        system->xactEngine->ShutDown();
    system->xactEngine = nullptr;
    if (system->xactSettings)
    {
        const uint32_t type = 4;
        AllocInfo info;
        AllocInfo_Init(&info, &type);
        Allocator_OrDefault(g_fileAllocator)->Free(system->xactSettings, info);
        system->xactSettings = nullptr;
        system->xactAsset = 0;
    }
    if (system->cueInstances)
        system->cueInstances->clear();
    if (system->cueWorkspaces)
        system->cueWorkspaces->clear();
    if (system->variableDefaults)
        AudioVariableDefaults_Clear(system->variableDefaults);
    system->status = kStatusInitialised;
}

// 0x82B4F480. Whether any workspace's sound source manager still counts something in soundCount.
bool AudioWorkspaceManager_HasPlayingSounds(AudioWorkspaceManager_c* manager)
{
    for (const auto& [id, workspace] : manager->workspaces)
        if (AudioWorkspace_CountSounds(workspace))
            return true;
    return false;
}

// 0x82B4E118
void AudioCategoryManager_Clear(AudioCategoryManager_c* manager)
{
    manager->categories.clear();
}

// 0x821B49B8
void AudioVariableDefaults_Clear(std::map<std::string, float>* values)
{
    values->clear();
}

uint8_t g_printsSoundSources; // 0x82DC13A8
uint8_t g_printsVoiceStats;   // 0x82DC13A9

// 0x821C7F80. Gathers workspace 0's debug lines and the game's own, then hands them on if there are any.
void R1_Audio_AudioSystem_c_BuildDebugText(AudioSystem_c* system)
{
    char text[1024];
    text[0] = 0;
    AudioDebugText debug = {}; // flt_82D851CC and the four after it on the Xbox
    debug.scale = 0.6f;
    debug.colour[0] = debug.colour[1] = debug.colour[2] = debug.colour[3] = 0xFF;
    debug.screenX = 35.0f;
    debug.screenY = 25.0f;

    AudioDebug_PrintSoundSources(R1_Audio_AudioSoundSourceManager_c_GetManager(0), text, sizeof(text));
    size_t length = std::strlen(text);
    R1_Audio_FormatVoiceStatsText(R1_Audio_AudioSubmixVoiceManager_c_GetManager(0), text + length,
                                  static_cast<uint32_t>(sizeof(text) - length));
    length = std::strlen(text);
    R1_Audio_AudioDSPManager_c_FormatReverbDebugText(R1_Audio_AudioDSPManager_c_GetManager(0), text + length,
                                                     static_cast<uint32_t>(sizeof(text) - length));
    length = std::strlen(text);
    if (system->appendDebugText)
        system->appendDebugText(text + length, static_cast<uint32_t>(sizeof(text) - length));

    if (text[0])
    {
        debug.text = text;
        if (system->printDebugText)
            system->printDebugText(&debug);
    }
}

// 0x821BA470. Appends to the text.
void AudioDebug_PrintSoundSources(const AudioSoundSourceManager_c* manager, char* text, uint32_t size)
{
    if (!g_printsSoundSources)
        return;
    size_t length = std::strlen(text);
    std::snprintf(text + length, size - length, "Sound source info\n - Playing: %d\n - Stopping: %d\n",
                  static_cast<int>(manager->sources.size()), static_cast<int>(manager->stoppingSources.size()));
    length = std::strlen(text);
    std::snprintf(text + length, size - length, "Total sounds playing: %d\n", manager->soundCount);
}

// 0x8226E708. Writes at the start of the text it is given.
void R1_Audio_FormatVoiceStatsText(const AudioSubmixVoiceManager_c* manager, char* text, uint32_t size)
{
    if (g_printsVoiceStats)
        std::snprintf(text, size, "Clusters: %d\nSubmix Voices: %d\n", static_cast<int>(manager->clusters.size()),
                      static_cast<int>(manager->voices.size()));
}

// 0x821C7F18. The Xbox warns when it falls back to workspace 0.
AudioSubmixVoiceManager_c* R1_Audio_AudioSubmixVoiceManager_c_GetManager(uint32_t workspace)
{
    return WorkspaceOrDefault(workspace)->voiceManager;
}

// 0x821B94B8. Deletes every object in loudSoundRecords, emptying it.
void AudioSystem_DeleteLoudSoundRecords(AudioSystem_c* system)
{
    for (auto it = system->loudSoundRecords.begin(); it != system->loudSoundRecords.end();)
    {
        AudioSpecialEffect_dtor(*it);
        it = system->loudSoundRecords.erase(it);
    }
}

// 0x82B4D7A8. Stops XACT, then destroys every manager and map Init made.
void AudioSystem_c::ShutDown()
{
    R1_Audio_AudioSystem_c_ShutDownXACT(this);
    R1_Audio_AudioWorkspaceManager_c_DestroyManager();
    workspaceManager = nullptr;
    XAudioShutDown();
    AudioSystem_DeleteLoudSoundRecords(this);
    loudSoundRecords.shrink_to_fit(); // the Xbox copies the vector and swaps the copy in
    delete cueInstances;
    cueInstances = nullptr;
    delete cueWorkspaces;
    cueWorkspaces = nullptr;
    delete cues;
    cues = nullptr;
    delete variableDefaults;
    variableDefaults = nullptr;
    R1_Audio_AudioWavebankManager_c_DestroyManager();
    wavebankManager = nullptr;
    R1_Audio_DestroySoundbankVector();
    soundbanks = nullptr;
    AudioCategoryManager_DestroyManager();
    categoryManager = nullptr;
    status = 0;
}

// 0x82B4FCD0. The Xbox map carries the file allocator.
AudioWorkspaceManager_c::AudioWorkspaceManager_c() : system(AudioSystem_GetInstance())
{
}

// 0x82B4FEC0. The Xbox warns when the id is taken.
AudioWorkspace_c* AudioWorkspaceManager_c::CreateWorkspaceObject(uint32_t workspace)
{
    if (workspaces.count(workspace))
        return nullptr;
    void* memory = R1_Audio_Alloc(sizeof(AudioWorkspace_c)); // 0x88 bytes on the Xbox
    AudioWorkspace_c* created = memory ? R1_Audio_AudioWorkspace_c_AudioWorkspace_c(memory, workspace) : nullptr;
    if (created)
        workspaces[workspace] = created;
    else
        R1_Audio_OutOfMemory(system, nullptr);
    return created;
}

// 0x82B4FDB0. Takes the first free id from nextWorkspaceId on, skipping 0xFFFFFFFF; the Xbox logs the new id.
uint32_t AudioWorkspaceManager_c::CreateWorkspace()
{
    uint32_t workspace = nextWorkspaceId;
    while (workspaces.count(workspace))
    {
        if (++nextWorkspaceId != 0xFFFFFFFF)
            workspace = nextWorkspaceId;
    }
    void* memory = R1_Audio_Alloc(sizeof(AudioWorkspace_c)); // 0x88 bytes on the Xbox
    AudioWorkspace_c* created = memory ? R1_Audio_AudioWorkspace_c_AudioWorkspace_c(memory, workspace) : nullptr;
    if (created)
        workspaces[workspace] = created;
    else
        R1_Audio_OutOfMemory(system, nullptr);
    ++nextWorkspaceId;
    return workspace;
}

// 0x82B4FB40. Flags the workspace, then deletes it at once anyway; the Xbox warns when it's unknown.
void AudioWorkspaceManager_c::DestroyWorkspace(uint32_t workspace)
{
    const auto it = workspaces.find(workspace);
    if (it == workspaces.end())
        return;
    it->second->isDestroyed = 1;
    R1_Audio_AudioWorkspaceManager_c_DeleteWorkspace(this, workspace);
}

// 0x82B4F538. The Xbox warns when one workspace is asked for and it's unknown.
void AudioWorkspaceManager_c::StopAllSounds(int32_t workspace, uint32_t immediate)
{
    if (workspace == -1)
    {
        for (const auto& [id, found] : workspaces)
            R1_Audio_AudioWorkspace_c_StopAllSounds(found, immediate);
    }
    else if (AudioWorkspace_c* found = AudioWorkspaceManager_FindWorkspace(this, workspace))
    {
        R1_Audio_AudioWorkspace_c_StopAllSounds(found, immediate);
    }
}

// 0x82B4F608. The Xbox warns when the workspace is unknown, here and in the slots after.
void AudioWorkspaceManager_c::PauseAllSounds(uint32_t workspace, bool pause)
{
    if (AudioWorkspace_c* found = AudioWorkspaceManager_FindWorkspace(this, workspace))
        R1_Audio_AudioWorkspace_c_PauseAllSounds(found, pause);
}

// 0x82B4F668
bool AudioWorkspaceManager_c::IsPaused(uint32_t workspace)
{
    const AudioWorkspace_c* found = AudioWorkspaceManager_FindWorkspace(this, workspace);
    return found && AudioWorkspace_IsPaused(found);
}

// 0x82B4F6D0
void AudioWorkspaceManager_c::SetVolume(uint32_t workspace, float volume)
{
    if (AudioWorkspace_c* found = AudioWorkspaceManager_FindWorkspace(this, workspace))
        R1_Audio_AudioWorkspace_c_SetVolume(found, volume);
}

// 0x821E1570
float AudioWorkspaceManager_c::GetVolume(uint32_t workspace)
{
    const AudioWorkspace_c* found = AudioWorkspaceManager_FindWorkspace(this, workspace);
    return found ? AudioWorkspace_GetAudibleVolume(found) : 0.0f;
}

// 0x82B4F730
void AudioWorkspaceManager_c::Mute(uint32_t workspace, bool mute)
{
    if (AudioWorkspace_c* found = AudioWorkspaceManager_FindWorkspace(this, workspace))
        AudioWorkspace_SetMuted(found, mute);
}

// 0x82B4F790
bool AudioWorkspaceManager_c::IsMuted(uint32_t workspace)
{
    const AudioWorkspace_c* found = AudioWorkspaceManager_FindWorkspace(this, workspace);
    return found && AudioWorkspace_IsMuted(found);
}

// 0x82B4F7F8
void AudioWorkspaceManager_c::SetDistanceScalar(uint32_t workspace, float scalar)
{
    if (AudioWorkspace_c* found = AudioWorkspaceManager_FindWorkspace(this, workspace))
        R1_Audio_AudioWorkspace_c_SetDistanceScalar(found, scalar);
}

// 0x82B4F858
float AudioWorkspaceManager_c::GetDistanceScalar(uint32_t workspace)
{
    const AudioWorkspace_c* found = AudioWorkspaceManager_FindWorkspace(this, workspace);
    return found ? AudioWorkspace_GetDistanceScalar(found) : 0.0f;
}

// 0x82B4F8C0
void AudioWorkspaceManager_c::DebugPrintCues(uint32_t workspace, int32_t printsText, int32_t drawsShapes)
{
    if (AudioWorkspace_c* found = AudioWorkspaceManager_FindWorkspace(this, workspace))
        AudioWorkspace_DebugPrintCues(found, printsText, drawsShapes);
}

// 0x821BD168
void AudioWorkspaceManager_c::BeginOcclusionQueries(uint32_t workspace)
{
    if (AudioWorkspace_c* found = AudioWorkspaceManager_FindWorkspace(this, workspace))
        AudioWorkspace_BeginOcclusionQueries(found);
}

// 0x82259560
void* AudioWorkspaceManager_c::GetNextOcclusionQuery(uint32_t workspace)
{
    AudioWorkspace_c* found = AudioWorkspaceManager_FindWorkspace(this, workspace);
    return found ? AudioWorkspace_GetNextOcclusionQuery(found) : nullptr;
}

// 0x82267710
void AudioWorkspaceManager_c::EndOcclusionQueries(uint32_t workspace)
{
    if (AudioWorkspace_c* found = AudioWorkspaceManager_FindWorkspace(this, workspace))
        AudioWorkspace_EndOcclusionQueries(found);
}

// 0x822510C8. Deletes the destroyed workspaces and updates the active ones.
void AudioWorkspaceManager_c::Update(float frameTime)
{
    for (auto it = workspaces.begin(); it != workspaces.end();)
    {
        AudioWorkspace_c* workspace = (it++)->second;
        if (workspace->isDestroyed == 1)
            R1_Audio_AudioWorkspaceManager_c_DeleteWorkspace(this, workspace->id);
        else if (AudioWorkspace_UpdatesManagers(workspace))
            R1_Audio_UpdateManagers(workspace, frameTime);
    }
}

// 0x82B4F910
void AudioWorkspaceManager_c::EnableLowPassFiltering(uint32_t workspace, bool enable)
{
    if (AudioWorkspace_c* found = AudioWorkspaceManager_FindWorkspace(this, workspace))
        AudioWorkspace_EnableLowPassFiltering(found, enable);
}

// 0x82B4FA10. The Xbox warns when the workspace is unknown, as does ResumeWorkspace.
void AudioWorkspaceManager_c::SuspendWorkspace(uint32_t workspace)
{
    if (AudioWorkspace_c* found = AudioWorkspaceManager_FindWorkspace(this, workspace))
        AudioWorkspace_Suspend(found);
}

// 0x82B4FA40
void AudioWorkspaceManager_c::ResumeWorkspace(uint32_t workspace)
{
    if (AudioWorkspace_c* found = AudioWorkspaceManager_FindWorkspace(this, workspace))
        AudioWorkspace_Resume(found);
}

// 0x82B4FA70
bool R1_Audio_AudioWorkspaceManager_c_DeleteWorkspace(AudioWorkspaceManager_c* manager, uint32_t workspace)
{
    const auto it = manager->workspaces.find(workspace);
    if (it == manager->workspaces.end())
        return false;
    if (AudioWorkspace_c* found = it->second)
    {
        R1_Audio_AudioWorkspace_c_DeleteAudioWorkspace_c(found);
        AudioSpecialEffect_dtor(found);
    }
    manager->workspaces.erase(it);
    return true;
}

// 0x82B62638. Builds the managers; the Xbox carries on after reporting a missing one.
AudioWorkspace_c* R1_Audio_AudioWorkspace_c_AudioWorkspace_c(void* memory, uint32_t workspace)
{
    auto* created = new (memory) AudioWorkspace_c;
    created->system = AudioSystem_GetInstance();
    created->id = workspace;
    created->volume = 1.0f;
    created->isMuted = 0;
    created->isPaused = 0;
    created->distanceScalar = 1.0f;
    created->usesLowPass = 0;
    created->listenerManager = nullptr;
    created->sourceManager = nullptr;
    created->voiceManager = nullptr;
    created->pathManager = nullptr;
    created->dspManager = nullptr;
    created->effectChain = -1;
    created->secondEffectChain = -1;
    created->isDestroyed = 0;
    created->updatesManagers = 1;

    void* block = R1_Audio_Alloc(sizeof(AudioDSPManager_c));
    created->dspManager = block ? new (block) AudioDSPManager_c(created) : nullptr;
    block = R1_Audio_Alloc(sizeof(AudioListenerManager_c));
    created->listenerManager = block ? new (block) AudioListenerManager_c(created) : nullptr;
    block = R1_Audio_Alloc(sizeof(AudioSubmixVoiceManager_c));
    created->voiceManager = block ? new (block) AudioSubmixVoiceManager_c(created) : nullptr;
    block = R1_Audio_Alloc(sizeof(AudioPathManager_c));
    created->pathManager = block ? new (block) AudioPathManager_c(created) : nullptr;
    if (!created->dspManager || !created->listenerManager || !created->voiceManager || !created->pathManager)
        R1_Audio_OutOfMemory(AudioSystem_GetInstance(), nullptr);

    R1_Audio_AudioDSPManager_c_Init(created->dspManager, static_cast<uint8_t>(AudioSystem_GetReverbVoiceStage(AudioSystem_GetInstance())));
    if (created->system->makesFilterChain)
    {
        const std::vector<uint32_t> effects = {0};
        created->secondEffectChain = created->dspManager->CreateDSPChain(&effects);
    }

    block = R1_Audio_Alloc(sizeof(AudioSoundSourceManager_c));
    created->sourceManager = block ? new (block) AudioSoundSourceManager_c(created) : nullptr;
    if (!created->sourceManager)
        R1_Audio_OutOfMemory(AudioSystem_GetInstance(), nullptr);
    return created;
}

// 0x82B62090. Stops and updates until no sound is left, then deletes the managers.
void R1_Audio_AudioWorkspace_c_DeleteAudioWorkspace_c(AudioWorkspace_c* workspace)
{
    while (!workspace->sounds.empty())
    {
        R1_Audio_AudioWorkspace_c_StopAllSounds(workspace, 1);
        R1_Audio_AudioSystem_c_NotificationTick(workspace->system, true);
        AudioSoundSourceManager_UpdateAll(workspace->sourceManager);
        R1_Audio_AudioSubmixVoiceManager_c_Update(workspace->voiceManager, 0.0f);
    }
    R1_Audio_AudioSystem_c_NotificationTick(workspace->system, false);
    AudioSoundSourceManager_UpdateAll(workspace->sourceManager);
    R1_Audio_AudioSubmixVoiceManager_c_Update(workspace->voiceManager, 0.0f);
    delete static_cast<AudioPathManager_c*>(workspace->pathManager);
    delete workspace->listenerManager;
    delete workspace->sourceManager;
    delete workspace->voiceManager;
    delete workspace->dspManager;
    workspace->~AudioWorkspace_c();
}

// 0x82251020
void R1_Audio_UpdateManagers(AudioWorkspace_c* workspace, float frameTime)
{
    R1_Audio_AudioDSPManager_c_Update(workspace->dspManager, frameTime);
    workspace->listenerManager->UpdateListeners();
    R1_Audio_AudioSubmixVoiceManager_c_ResetAllClusters(workspace->voiceManager);
    AudioSoundSourceManager_UpdateAll(workspace->sourceManager);
    R1_Audio_AudioSubmixVoiceManager_c_Update(workspace->voiceManager, frameTime);
}

// 0x82B61C88. Stops every sound the workspace tracks.
void R1_Audio_AudioWorkspace_c_StopAllSounds(AudioWorkspace_c* workspace, uint32_t immediate)
{
    for (const AudioWorkspaceSound* sound : workspace->sounds)
        if (sound)
            workspace->sourceManager->StopSound(sound->source, sound->handle, immediate != 0);
}

// 0x82B61D80
void R1_Audio_AudioWorkspace_c_PauseAllSounds(AudioWorkspace_c* workspace, bool pause)
{
    for (const AudioWorkspaceSound* sound : workspace->sounds)
        if (sound)
            workspace->sourceManager->PauseSound(sound->source, sound->handle, pause);
    workspace->isPaused = pause;
}

// 0x82B61E78. Clamps to 0..1 and passes it on to every sound; the Xbox warns on null entries.
void R1_Audio_AudioWorkspace_c_SetVolume(AudioWorkspace_c* workspace, float volume)
{
    workspace->volume = volume < 0.0f ? 0.0f : (volume > 1.0f ? 1.0f : volume);
    for (const AudioWorkspaceSound* sound : workspace->sounds)
        if (sound)
            R1_Audio_AudioSoundSourceManager_c_UpdateSoundVolume(workspace->sourceManager, sound->source, sound->handle);
}

// 0x821D4C08. 0 while muted.
float AudioWorkspace_GetAudibleVolume(const AudioWorkspace_c* workspace)
{
    return workspace->isMuted ? 0.0f : workspace->volume;
}

// 0x82B61BB8. 1 in place of 0 or less.
void R1_Audio_AudioWorkspace_c_SetDistanceScalar(AudioWorkspace_c* workspace, float scalar)
{
    workspace->distanceScalar = scalar <= 0.0f ? 1.0f : scalar;
}

// 0x82B61B98
void AudioWorkspace_DebugPrintCues(AudioWorkspace_c* workspace, int32_t printsText, int32_t drawsShapes)
{
    AudioSoundSourceManager_DebugPrintCues(workspace->sourceManager, printsText != 0, drawsShapes != 0);
}

// 0x821BD160
void AudioWorkspace_BeginOcclusionQueries(AudioWorkspace_c* workspace)
{
    AudioSubmixVoiceManager_BeginOcclusionQueries(workspace->voiceManager);
}

// 0x82259598
void* AudioWorkspace_GetNextOcclusionQuery(AudioWorkspace_c* workspace)
{
    return AudioOcclusionQueue_GetNext(&workspace->voiceManager->occlusionQueue);
}

// 0x82267748
void AudioWorkspace_EndOcclusionQueries(AudioWorkspace_c* workspace)
{
    AudioSubmixVoiceManager_EndOcclusionQueries(workspace->voiceManager);
}

// 0x82B61FA0. Sets the flag and passes it on to every sound.
void AudioWorkspace_EnableLowPassFiltering(AudioWorkspace_c* workspace, bool enable)
{
    workspace->usesLowPass = enable;
    for (const AudioWorkspaceSound* sound : workspace->sounds)
        if (sound)
            R1_Audio_AudioSoundSourceManager_c_EnableLowPassFiltering(workspace->sourceManager, sound->source, sound->handle,
                                                                       enable);
}

// 0x82B61C18. Stops updating the workspace, then pumps XACT until every cue it had to stop has.
void AudioWorkspace_Suspend(AudioWorkspace_c* workspace)
{
    workspace->updatesManagers = 0;
    while (AudioSoundSourceManager_SuspendSounds(workspace->sourceManager))
        AudioSystem_PumpXact(workspace->system);
}

// 0x82B61C68
void AudioWorkspace_Resume(AudioWorkspace_c* workspace)
{
    workspace->updatesManagers = 1;
    AudioSoundSourceManager_ResumeSounds(workspace->sourceManager);
}

// 0x82B4C658
void AudioSystem_PumpXact(AudioSystem_c* system)
{
    R1_Audio_AudioSystem_c_NotificationTick(system, true);
    system->xactEngine->DoWork();
}

// 0x82B60A28
void AudioSubmixVoiceManager_BeginOcclusionQueries(AudioSubmixVoiceManager_c* manager)
{
    AudioOcclusionQueue_BeginWalk(&manager->occlusionQueue);
}

// 0x82B60A38
void AudioSubmixVoiceManager_EndOcclusionQueries(AudioSubmixVoiceManager_c* manager)
{
    AudioOcclusionQueue_EndWalk(&manager->occlusionQueue);
}

// 0x821BD128. Starts a walk.
void AudioOcclusionQueue_BeginWalk(AudioOcclusionQueue* queue)
{
    queue->isWalking = 1;
    queue->stepsLeft = queue->stepsPerWalk;
    AudioOcclusionQueue_DeleteReleased(queue);
}

// 0x821DB360. Rotates up to 20 entries to the back, giving the first that hasn't moved.
AudioOcclusionQuery* AudioOcclusionQueue_GetNext(AudioOcclusionQueue* queue)
{
    if (!queue->isWalking || queue->queries.empty())
        return nullptr;
    int32_t count = std::min<int32_t>(static_cast<int32_t>(queue->queries.size()), 20);
    if (--queue->stepsLeft >= 0)
    {
        while (count > 0)
        {
            AudioOcclusionQuery* entry = queue->queries.front();
            queue->queries.pop_front();
            queue->queries.push_back(entry);
            if (entry->hasPositions)
            {
                const float x = entry->clusterPosition[0] - entry->listenerPosition[0];
                const float y = entry->clusterPosition[1] - entry->listenerPosition[1];
                const float z = entry->clusterPosition[2] - entry->listenerPosition[2];
                entry->isFar = x * x + (z * z + y * y) > queue->farDistanceSq;
                if (!entry->isFar)
                    return entry;
            }
            --count;
        }
    }
    queue->stepsLeft = 0;
    return nullptr;
}

// 0x82267750. Ends a walk; false when none was running.
bool AudioOcclusionQueue_EndWalk(AudioOcclusionQueue* queue)
{
    if (!queue->isWalking)
        return false;
    AudioOcclusionQueue_DeleteReleased(queue);
    queue->isWalking = 0;
    queue->stepsLeft = queue->stepsPerWalk;
    return true;
}

// 0x821DB4A8. Deletes the entries flagged for it.
void AudioOcclusionQueue_DeleteReleased(AudioOcclusionQueue* queue)
{
    for (auto it = queue->queries.begin(); it != queue->queries.end();)
    {
        if ((*it)->isReleased == 1)
        {
            AudioSpecialEffect_dtor(*it);
            it = queue->queries.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

// 0x82B6C578. Deletes every entry from the front.
void AudioOcclusionQueue_DeleteQueuedItems(AudioOcclusionQueue* queue)
{
    while (!queue->queries.empty())
    {
        AudioSpecialEffect_dtor(queue->queries.front());
        queue->queries.pop_front();
    }
    queue->activeQueryCount = 0;
}

// 0x82B6C6E8
AudioOcclusionQueue::~AudioOcclusionQueue()
{
    AudioOcclusionQueue_DeleteQueuedItems(this);
}

// 0x82B60F58. The Xbox maps carry the file allocator.
AudioSubmixVoiceManager_c::AudioSubmixVoiceManager_c(AudioWorkspace_c* workspace)
    : system(AudioSystem_GetInstance()), workspace(workspace)
{
}

// 0x82B60D60. Empties each voice's outputVoices, then deletes it: the clusters first, then the submix voices.
AudioSubmixVoiceManager_c::~AudioSubmixVoiceManager_c()
{
    const auto deleteAll = [](auto& voices) {
        for (auto it = voices.begin(); it != voices.end();)
        {
            it->second->outputVoices.clear(); // AudioPointerVector_Clear
            delete it->second;
            it = voices.erase(it);
        }
    };
    deleteAll(clusters);
    deleteAll(this->voices);
}

// 0x82207E50. Deletes the voices that can go, taking clusters from the sound sources, and updates the rest.
// The Xbox warns on a null entry and never steps past it; the port skips it.
void R1_Audio_AudioSubmixVoiceManager_c_Update(AudioSubmixVoiceManager_c* manager, float frameTime)
{
    for (auto it = manager->clusters.begin(); it != manager->clusters.end();)
    {
        AudioCluster_c* cluster = it->second;
        if (!cluster)
        {
            ++it;
            continue;
        }
        if (R1_Audio_AudioSubmixVoice_c_CanBeDeleted(cluster))
        {
            manager->workspace->sourceManager->ForgetCluster(it->first);
            delete cluster;
            it = manager->clusters.erase(it);
        }
        else
        {
            cluster->Update(frameTime);
            ++it;
        }
    }
    for (auto it = manager->voices.begin(); it != manager->voices.end();)
    {
        AudioSubmixVoice_c* voice = it->second;
        if (!voice)
        {
            ++it;
            continue;
        }
        if (R1_Audio_AudioSubmixVoice_c_CanBeDeleted(voice))
        {
            delete voice;
            it = manager->voices.erase(it);
        }
        else
        {
            voice->Update(frameTime);
            ++it;
        }
    }
}

// 0x82238FC8. The Xbox warns on null entries.
void R1_Audio_AudioSubmixVoiceManager_c_ResetAllClusters(AudioSubmixVoiceManager_c* manager)
{
    for (const auto& [id, cluster] : manager->clusters)
        if (cluster)
            AudioCluster_Reset(cluster);
}

// 0x82239080
void AudioCluster_Reset(AudioCluster_c* cluster)
{
    std::fill(cluster->positionSum, cluster->positionSum + 3, 0.0f); // dword_82062ED0, a zero vector
    cluster->maxDistance = 0.0f;
    cluster->lastSoundCount = cluster->soundCount;
    cluster->soundCount = 0;
}

// 0x82B50558. The Xbox map carries the file allocator.
AudioListenerManager_c::AudioListenerManager_c(AudioWorkspace_c* workspace)
    : system(AudioSystem_GetInstance()), workspace(workspace)
{
}

// 0x82B50010
int32_t AudioListenerManager_c::AddListener(int32_t owner, int32_t reverb, float reverbLevel)
{
    return AddListenerWithId(nextListenerId, owner, reverb, reverbLevel);
}

// 0x821BA298
void AudioListenerManager_c::RemoveListener(int32_t listener)
{
    AudioListener* found = AudioListenerManager_FindListener(this, listener);
    if (!found)
        return;
    delete found;
    listeners.erase(listener);
    R1_Audio_AudioSoundSourceManager_c_UnregisterListener(workspace->sourceManager, listener);
}

// 0x82B50318
void AudioListenerManager_c::SetListenerFrameAndReverb(int32_t listener, const float* front, const float* top, const float* position,
                                 const float* velocity, int32_t reverb, float reverbLevel)
{
    if (AudioListener* found = AudioListenerManager_FindListener(this, listener))
    {
        AudioListener_SetFrame(found, front, top, position, velocity);
        AudioListener_SetReverb(found, reverb);
        AudioListener_SetReverbLevel(found, reverbLevel);
    }
}

// 0x82B501D8
void AudioListenerManager_c::SetListenerReverb(int32_t listener, int32_t reverb)
{
    if (AudioListener* found = AudioListenerManager_FindListener(this, listener))
        AudioListener_SetReverb(found, reverb);
}

// 0x82B50218
void AudioListenerManager_c::SetListenerReverbLevel(int32_t listener, float reverbLevel)
{
    if (AudioListener* found = AudioListenerManager_FindListener(this, listener))
        AudioListener_SetReverbLevel(found, reverbLevel);
}

// 0x82202F48
const float* AudioListenerManager_c::GetListenerPosition(int32_t listener)
{
    const AudioListener* found = AudioListenerManager_FindListener(this, listener);
    return found ? found->position : nullptr;
}

// 0x82223AF8. The one listener there is, else the nearest; the Xbox warns on null entries.
int32_t AudioListenerManager_c::GetClosestListener(const float* position, float* closest)
{
    if (listeners.empty())
        return -1;
    const AudioListener* found = nullptr;
    if (listeners.size() == 1)
    {
        found = listeners.begin()->second;
    }
    else
    {
        float best = 3.4028235e38f;
        for (const auto& [id, listener] : listeners)
        {
            if (!listener)
                continue;
            const float x = position[0] - listener->position[0];
            const float y = position[1] - listener->position[1];
            const float z = position[2] - listener->position[2];
            const float distance = x * x + (z * z + y * y);
            if (distance < best)
            {
                found = listener;
                best = distance;
            }
        }
    }
    if (!found)
        return -1;
    if (closest)
        std::copy(found->position, found->position + 3, closest);
    return found->id;
}

// 0x82B50258
void AudioListenerManager_c::EnableListener(int32_t listener, bool enable)
{
    if (AudioListener* found = AudioListenerManager_FindListener(this, listener))
        AudioListener_SetEnabled(found, enable);
}

// 0x82B50298
bool AudioListenerManager_c::IsListenerEnabled(int32_t listener)
{
    const AudioListener* found = AudioListenerManager_FindListener(this, listener);
    return found && AudioListener_IsEnabled(found);
}

// 0x82B50430. Deletes every listener, unregistering each from the sound sources.
AudioListenerManager_c::~AudioListenerManager_c()
{
    for (auto it = listeners.begin(); it != listeners.end();)
    {
        R1_Audio_AudioSoundSourceManager_c_UnregisterListener(workspace->sourceManager, it->second->id);
        delete it->second;
        it = listeners.erase(it);
    }
}

// 0x821B9E18. Owner -1 means the listener's own id. When it's the viewport mode's listener, the first
// five sound sources go to it.
int32_t AudioListenerManager_c::AddListenerWithId(int32_t listener, int32_t owner, int32_t reverb, float reverbLevel)
{
    if (listeners.count(listener))
        return -1;
    if (owner == -1)
        owner = listener;
    void* memory = R1_Audio_Alloc(sizeof(AudioListener)); // 0xA4 bytes on the Xbox
    AudioListener* created =
        memory ? new (memory) AudioListener(workspace, listener, owner, reverb, reverbLevel) : nullptr;
    if (!created)
    {
        R1_Audio_OutOfMemory(system, nullptr);
        return -1;
    }
    listeners[listener] = created;
    ++nextListenerId;
    R1_Audio_AudioSoundSourceManager_c_RegisterListener(workspace->sourceManager, listener);
    ++nextListenerId;

    if (AudioSystem_UsesListenerReverbOnly(system) && AudioSystem_GetViewportMode(system) == listener)
    {
        AudioSoundSourceManager_c* sources = workspace->sourceManager;
        R1_Audio_AudioSoundSourceManager_c_SetSoundSourceListener(sources, sources->GetCentreSource(), listener);
        R1_Audio_AudioSoundSourceManager_c_SetSoundSourceListener(sources, sources->GetLfeSource(), listener);
        R1_Audio_AudioSoundSourceManager_c_SetSoundSourceListener(sources, sources->GetQuadSource(), listener);
        R1_Audio_AudioSoundSourceManager_c_SetSoundSourceListener(sources, sources->GetSurroundSource(), listener);
        R1_Audio_AudioSoundSourceManager_c_SetSoundSourceListener(sources, sources->GetStereoSource(), listener);
    }
    return listener;
}

// 0x822585D0
void AudioListenerManager_c::UpdateListeners()
{
    for (const auto& [id, listener] : listeners)
        AudioListener_UpdateFromGame(listener);
}

// 0x822031C0
AudioListener* AudioListenerManager_FindListener(AudioListenerManager_c* manager, int32_t listener)
{
    const auto it = manager->listeners.find(listener);
    return it != manager->listeners.end() ? it->second : nullptr;
}

// 0x82258670. Asks the game where the listener is now, while isEnabled is set.
void AudioListener_UpdateFromGame(AudioListener* listener)
{
    if (!listener->isEnabled)
        return;
    AudioSystem_c* system = AudioSystem_GetInstance();
    if (!system->getListener)
        return;
    int32_t reverb = listener->reverb;
    float reverbLevel = listener->reverbLevel;
    float front[3], top[3], position[3], velocity[3];
    std::copy(listener->front, listener->front + 3, front);
    std::copy(listener->top, listener->top + 3, top);
    std::copy(listener->position, listener->position + 3, position);
    std::copy(listener->velocity, listener->velocity + 3, velocity);
    system->getListener(listener->id, position, velocity, front, top, &reverb, &reverbLevel);
    AudioListener_SetFrame(listener, front, top, position, velocity);
    listener->reverbLevel = reverbLevel;
    listener->reverb = reverb;
}

// 0x821BEF60. Whether the vectors differ by over 0.00001 in any axis.
bool Vector3_IsDifferent(const float* a, const float* b)
{
    for (int i = 0; i < 3; ++i)
        if (!(std::fabs(a[i] - b[i]) <= 0.0000099999997f))
            return true;
    return false;
}

// 0x821BEF98. Stores the listener's frame and updates its reverb voice when it owns one.
void AudioListener_SetFrame(AudioListener* listener, const float* front, const float* top, const float* position,
                          const float* velocity)
{
    listener->hasMoved = Vector3_IsDifferent(listener->position, position) ||
                      Vector3_IsDifferent(listener->front, front) ||
                      Vector3_IsDifferent(listener->top, top);
    std::copy(front, front + 3, listener->front);
    std::copy(top, top + 3, listener->top);
    std::copy(position, position + 3, listener->position);
    std::copy(velocity, velocity + 3, listener->velocity);
    std::copy(front, front + 3, listener->x3dListener.orientFront);
    std::copy(top, top + 3, listener->x3dListener.orientTop);
    std::copy(position, position + 3, listener->x3dListener.position);
    std::copy(velocity, velocity + 3, listener->x3dListener.velocity);
    if (listener->listenerReverbOnly && listener->reverbOwner != -1)
        R1_Audio_AudioDSPManager_c_UpdateReverbVoice(listener->dspManager, listener->reverbOwner, listener->reverb,
                                                     listener->reverbLevel);
}

// 0x82B66DC0. The cone's angles are flt_82D85CA0 and flt_82D85CA4.
AudioListener::AudioListener(AudioWorkspace_c* workspace, int32_t id, int32_t owner, int32_t reverb,
                             float reverbLevel)
    : dspManager(workspace->dspManager), workspace(workspace), id(id), x3dListener(), front(), top(), position(), velocity(),
      reverbOwner(owner), reverb(reverb), reverbLevel(reverbLevel), isEnabled(1),
      listenerReverbOnly(AudioSystem_UsesListenerReverbOnly(AudioSystem_GetInstance())), hasMoved(1)
{
    x3dListener.cone = &cone;
    cone = {3.9269907f, 5.4977871f, 1.0f, 0.7f, 0.0f, 0.1f, 1.0f, 1.0f};
    if (listenerReverbOnly && !R1_Audio_AudioDSPManager_c_AssignReverbVoiceToOwner(dspManager, reverbOwner))
        reverbOwner = -1;
}

// 0x82B66F58. Gives the reverb voice back when the listener owns it.
AudioListener::~AudioListener()
{
    if (listenerReverbOnly && reverbOwner == id)
        R1_Audio_AudioDSPManager_c_RemoveOwner(dspManager, reverbOwner);
}

// 0x82B67298 is the body of the defaulted destructor, which the deleting form 0x82B672E0 calls.

// 0x82B67D08. The Xbox vectors carry the file allocator.
AudioPath_c::AudioPath_c() : system(AudioSystem_GetInstance())
{
}

// 0x82B67ED0. False for no nodes or fewer than two; the Xbox warns on both.
bool R1_Audio_AudioPath_c_Init(AudioPath_c* path, const AudioPathNodeDesc* nodes, int32_t count, int32_t type,
                               int32_t behaviour, const AudioPathGroupInfo* ends)
{
    if (!nodes || count < 2)
        return false;
    path->positions.reserve(count);
    path->type = type;
    path->behaviour = behaviour;
    for (int32_t i = 0; i < count; ++i)
    {
        path->positions.push_back({nodes[i].position[0], nodes[i].position[1], nodes[i].position[2]});
        path->nodeValues.push_back(nodes[i].variableValue);
        for (int axis = 0; axis < 3; ++axis)
            path->positionSum[axis] += nodes[i].position[axis];
    }
    const float scale = 1.0f / static_cast<float>(path->positions.size());
    for (int axis = 0; axis < 3; ++axis)
        path->centre[axis] = path->positionSum[axis] * scale;

    if (ends)
    {
        // The lower end (by y) goes first.
        const auto endValue = [](int32_t kind) { return kind == 1 ? -2.0f : (kind == 3 ? 1.0f : 0.0f); };
        const bool swap = ends->firstEnd[1] > ends->secondEnd[1];
        const float* lower = swap ? ends->secondEnd : ends->firstEnd;
        const float* upper = swap ? ends->firstEnd : ends->secondEnd;
        std::copy(lower, lower + 3, path->lowerEnd);
        std::copy(upper, upper + 3, path->upperEnd);
        path->lowerEndValue = endValue(swap ? ends->secondEndKind : ends->firstEndKind);
        path->upperEndValue = endValue(swap ? ends->firstEndKind : ends->secondEndKind);
    }
    return true;
}

// 0x82B670B8. Set once; the Xbox warns when another type comes.
void R1_Audio_AudioPath_c_SetType(AudioPath_c* path, int32_t type)
{
    if (path->type == -1)
        path->type = type;
}

// 0x82B670E8. Set once; the Xbox warns when another behaviour comes.
void R1_Audio_AudioPath_c_SetBehaviour(AudioPath_c* path, int32_t behaviour)
{
    if (path->behaviour == -1)
        path->behaviour = behaviour;
}

// 0x82B67158
bool R1_Audio_AudioPath_c_IsUnreferenced(const AudioPath_c* path)
{
    return path->refCount == 0;
}

// 0x82B67168
void R1_Audio_AudioPath_c_MarkForDelete(AudioPath_c* path)
{
    path->isMarkedForDelete = 1;
}

// 0x82B680E8
void R1_Audio_AudioPath_c_AddNode(AudioPath_c* path, const float* position, float value)
{
    path->positions.push_back({position[0], position[1], position[2]});
    path->nodeValues.push_back(value);
    for (int axis = 0; axis < 3; ++axis)
        path->positionSum[axis] += position[axis];
    const float scale = 1.0f / static_cast<float>(path->positions.size());
    for (int axis = 0; axis < 3; ++axis)
        path->centre[axis] = path->positionSum[axis] * scale;
}

// 0x82B64E60. The Xbox maps carry the file allocator.
AudioPathManager_c::AudioPathManager_c(AudioWorkspace_c* workspace)
    : system(AudioSystem_GetInstance()), workspace(workspace)
{
}

// 0x82B64FC8. False when the id is taken or memory runs out.
bool AudioPathManager_c::CreateAudioPath(int32_t path, int32_t type, int32_t behaviour,
                                         const AudioPathNodeDesc* nodes, int32_t count,
                                         const AudioPathGroupInfo* ends)
{
    if (paths.count(path))
        return false;
    void* memory = R1_Audio_Alloc(sizeof(AudioPath_c)); // 0x100 bytes on the Xbox
    AudioPath_c* created = memory ? new (memory) AudioPath_c() : nullptr;
    if (!created)
    {
        R1_Audio_OutOfMemory(system, nullptr);
        return false;
    }
    if (nodes)
    {
        R1_Audio_AudioPath_c_Init(created, nodes, count, type, behaviour, ends);
    }
    else
    {
        R1_Audio_AudioPath_c_SetType(created, type);
        R1_Audio_AudioPath_c_SetBehaviour(created, behaviour);
    }
    paths[path] = created;
    return true;
}

// 0x82B645F8. A path still in use is only marked; its users delete it.
void AudioPathManager_c::DestroyAudioPath(int32_t path)
{
    const auto it = paths.find(path);
    if (it == paths.end())
        return;
    AudioPath_c* found = it->second;
    if (R1_Audio_AudioPath_c_IsUnreferenced(found))
        delete found;
    else
        R1_Audio_AudioPath_c_MarkForDelete(found);
    paths.erase(it);
}

// 0x82B639C8
void AudioPathManager_c::AddAudioNodeSimple(int32_t path, const float* position, float value)
{
    const auto it = paths.find(path);
    if (it != paths.end() && it->second)
        R1_Audio_AudioPath_c_AddNode(it->second, position, value);
}

// 0x82B650E8. A node of a group; the Xbox leaks the one a repeated id replaces.
void AudioPathManager_c::AddAudioNode(const float* position, int32_t behaviour, float variableValue, int32_t, int32_t node, int32_t group)
{
    auto& nodes = nodeGroups[group];
    void* memory = R1_Audio_Alloc(sizeof(AudioPathNodeInfo));
    if (!memory)
    {
        R1_Audio_OutOfMemory(system, nullptr);
        return;
    }
    nodes[node] = new (memory) AudioPathNodeInfo{{position[0], position[1], position[2]}, behaviour, variableValue};
}

// 0x82B65260. A link of a group.
void AudioPathManager_c::AddAudioLink(int32_t group, int32_t firstNode, int32_t secondNode)
{
    auto& links = linkGroups[group];
    void* memory = R1_Audio_Alloc(sizeof(AudioPathLinkInfo));
    if (!memory)
    {
        R1_Audio_OutOfMemory(system, nullptr);
        return;
    }
    links.push_back(new (memory) AudioPathLinkInfo{firstNode, secondNode});
}

// 0x82B653B0. The first call for a group sets its first end, the later ones its second.
void AudioPathManager_c::AddAudioPathEnd(const float* position, int32_t kind, int32_t, int32_t group)
{
    const auto it = groupEnds.find(group);
    if (it != groupEnds.end())
    {
        std::copy(position, position + 3, it->second->secondEnd);
        it->second->secondEndKind = kind;
        return;
    }
    void* memory = R1_Audio_Alloc(sizeof(AudioPathGroupInfo));
    if (!memory)
    {
        R1_Audio_OutOfMemory(system, nullptr);
        return;
    }
    auto* info = new (memory) AudioPathGroupInfo{};
    std::copy(position, position + 3, info->firstEnd);
    info->firstEndKind = kind;
    info->secondEndKind = -1;
    groupEnds[group] = info;
}

// 0x82B654B0. Orders the group's nodes along its links: as many links as nodes make a loop (type 1), one fewer an
// open path (type 0). The Xbox warns when the links don't fit the nodes or a node is missing.
void R1_Audio_AudioPathManager_c_ProcessPath(AudioPathManager_c* manager, int32_t group,
                                             std::map<int32_t, AudioPathNodeInfo*>* nodes,
                                             std::vector<AudioPathLinkInfo*>* links, const AudioPathGroupInfo* ends)
{
    const int32_t count = static_cast<int32_t>(nodes->size());
    const int32_t linkCount = static_cast<int32_t>(links->size());
    std::vector<int32_t> order(std::max(count, 2));
    int32_t type;
    if (linkCount == count)
    {
        // The Xbox traps on an empty group; a one-node loop overruns its buffer, here it stops.
        if (links->empty())
            return;
        type = 1;
        auto last = links->begin();
        order[0] = (*last)->firstNode;
        order[1] = (*last)->secondNode;
        int32_t current = order[1];
        for (int32_t filled = 2; filled < count;)
        {
            bool found = false;
            for (auto it = links->begin(); it != links->end() && !found; ++it)
            {
                if (it == last)
                    continue;
                if ((*it)->firstNode == current)
                    current = (*it)->secondNode;
                else if ((*it)->secondNode == current)
                    current = (*it)->firstNode;
                else
                    continue;
                order[filled++] = current;
                last = it;
                found = true;
            }
            if (!found)
                return;
        }
    }
    else
    {
        if (linkCount != count - 1)
            return;
        type = 0;
        if (linkCount <= 1)
        {
            if (links->empty())
                return; // the Xbox traps reading the missing link
            order[0] = links->front()->firstNode;
            order[1] = links->front()->secondNode;
        }
        else
        {
            // Each first node with the one link starting there, or the end for a node starting several.
            std::map<int32_t, std::vector<AudioPathLinkInfo*>::iterator> starts;
            for (auto it = links->begin(); it != links->end(); ++it)
                starts[(*it)->firstNode] = starts.count((*it)->firstNode) ? links->end() : it;
            const bool found = std::any_of(starts.begin(), starts.end(),
                                           [&](const auto& entry) { return entry.second != links->end(); });
            if (!found)
                return;
            // Once it has a start, the Xbox reads the link at the links' end and traps.
            std::abort();
        }
    }

    std::vector<AudioPathNodeDesc> descs(count);
    int32_t behaviour = -1;
    for (int32_t i = 0; i < count; ++i)
    {
        const auto node = nodes->find(order[i]);
        if (node == nodes->end())
            continue;
        const AudioPathNodeInfo* info = node->second;
        descs[i].position[0] = info->position[0];
        descs[i].position[1] = info->position[1];
        descs[i].position[2] = info->position[2];
        descs[i].variableValue = info->variableValue;
        behaviour = info->behaviour;
    }
    manager->CreateAudioPath(group, type, behaviour, descs.data(), count, ends);
}

// 0x82B65BD0. Builds a path from every node group that has links, then frees all the gathered info.
// The Xbox warns on a node group without links and leaves the emptied inner maps and vectors allocated.
void AudioPathManager_c::CreateAvailablePaths()
{
    for (auto& [group, nodes] : nodeGroups)
    {
        const auto links = linkGroups.find(group);
        if (links == linkGroups.end())
            continue;
        const auto ends = groupEnds.find(group);
        R1_Audio_AudioPathManager_c_ProcessPath(this, group, &nodes, &links->second,
                                                ends != groupEnds.end() ? ends->second : nullptr);
    }
    for (auto& [group, nodes] : nodeGroups)
        for (auto& [node, info] : nodes)
            AudioSpecialEffect_dtor(info);
    nodeGroups.clear();
    for (auto& [group, links] : linkGroups)
        for (AudioPathLinkInfo* link : links)
            AudioSpecialEffect_dtor(link);
    linkGroups.clear();
    for (auto& [group, info] : groupEnds)
        AudioSpecialEffect_dtor(info);
    groupEnds.clear();
}

// 0x82B646E8
void AudioPathManager_c::DestroyAllAudioPaths()
{
    for (auto it = paths.begin(); it != paths.end();)
    {
        delete it->second;
        it = paths.erase(it);
    }
}

// 0x821C1978. 0 for an unknown path.
float AudioPathManager_c::GetVariableValue(int32_t path, const float* position)
{
    const auto it = paths.find(path);
    if (it == paths.end() || !it->second)
        return 0.0f;
    return R1_Audio_AudioPath_c_GetVarValue(it->second, position);
}

// 0x82B64CF0
AudioPathManager_c::~AudioPathManager_c()
{
    DestroyAllAudioPaths();
}

// 0x82B4FC08. Deletes every workspace, then the map goes with the object.
AudioWorkspaceManager_c::~AudioWorkspaceManager_c()
{
    for (auto& [id, workspace] : workspaces)
    {
        if (workspace)
        {
            R1_Audio_AudioWorkspace_c_DeleteAudioWorkspace_c(workspace);
            AudioSpecialEffect_dtor(workspace);
        }
    }
}

// 0x82B4F3C8
void R1_Audio_AudioWorkspaceManager_c_DestroyManager()
{
    delete g_workspaceManagerInstance;
    g_workspaceManagerInstance = nullptr;
}

// 0x82B58A68
void R1_Audio_AudioWavebankManager_c_DestroyManager()
{
    delete g_wavebankManagerInstance;
    g_wavebankManagerInstance = nullptr;
}

// 0x82B4D938
void AudioCategoryManager_DestroyManager()
{
    delete g_categoryManagerInstance;
    g_categoryManagerInstance = nullptr;
}

// 0x82B49328
void AudioSystem_c::SetMeterWorkspace(uint32_t value)
{
    meterWorkspace = value;
}

// 0x82B49330
uint32_t AudioSystem_c::GetMeterWorkspace()
{
    return meterWorkspace;
}

// 0x82222E90
uint32_t AudioSystem_c::GetSoundWorkspace(const void* handle)
{
    if (!cueWorkspaces)
        return kInvalidWorkspace;
    const auto it = cueWorkspaces->find(handle);
    return it != cueWorkspaces->end() ? it->second : kInvalidWorkspace;
}

// 0x82B48EB0
int32_t AudioSystem_c::GetSoundCueId(const void* handle)
{
    const uint32_t workspace = GetSoundWorkspace(handle);
    if (workspace == kInvalidWorkspace)
        return -1;
    const int32_t source = R1_Audio_AudioSoundSourceManager_c_FindSourceIdByHandle(
        R1_Audio_AudioSoundSourceManager_c_GetManager(workspace), handle);
    if (source == -1)
        return -1;
    return AudioSoundSourceManager_GetSoundCueId(R1_Audio_AudioSoundSourceManager_c_GetManager(workspace), source, handle);
}

// 0x82B492E0. The Xbox first calls an empty function (0x824E3AD0).
void AudioSystem_c::vf20(uint32_t value)
{
    unk13C = static_cast<int32_t>(value);
}

// 0x82B493D0
void AudioSystem_c::vf21(uint32_t value)
{
    unk148 = value;
}

// 0x82B48E98
void AudioSystem_c::ToggleLoudSoundChecks()
{
    g_checksLoudSounds = !g_checksLoudSounds;
}

// 0x821C0E88
void AudioPointerVector_Clear(std::vector<void*>* vector)
{
    vector->clear();
}

// 0x82222FA0. -1 when no source has the handle.
int32_t R1_Audio_AudioSoundSourceManager_c_FindSourceIdByHandle(AudioSoundSourceManager_c* manager,
                                                                const void* handle)
{
    const auto it = manager->handleSources.find(handle);
    return it != manager->handleSources.end() ? it->second : -1;
}

// 0x82B4AF48
void AudioSystem_c::GetLoudSoundRecords(std::vector<void*>* out)
{
    AudioPointerVector_Clear(out);
    *out = loudSoundRecords;
}

// 0x821C8118. The Xbox warns when the workspace is missing.
AudioDSPManager_c* R1_Audio_AudioDSPManager_c_GetManager(uint32_t workspace)
{
    return WorkspaceOrDefault(workspace)->dspManager;
}

// 0x82B5F150. Zeroes the stored peaks, then XAudio's; the Xbox warns when XAudio refuses.
void R1_Audio_AudioDSPManager_c_ResetPeakLevels(AudioDSPManager_c* manager, IXAudioSubmixVoice* voice)
{
    std::memset(manager->heldPeaks, 0, sizeof(manager->heldPeaks));
    AudioDSP_SetEffectParam(voice, kPeakMeterEffect, 1, 0, nullptr);
}

// 0x82B4B888
void AudioSystem_c::ResetPeakLevels()
{
    if (AudioSystem_GetInstance()->status != kStatusRunning || !usesPeakMeter || !masteringVoice)
        return;
    R1_Audio_AudioDSPManager_c_ResetPeakLevels(R1_Audio_AudioDSPManager_c_GetManager(meterWorkspace), masteringVoice);
}

uint8_t g_drawsLevelMeters; // 0x82DC13AA

// 0x82B4B810. Reads and draws the meters, forcing the draw on for the call.
void AudioSystem_c::CheckClipping()
{
    if (AudioSystem_GetInstance()->status != kStatusRunning || !usesPeakMeter || !masteringVoice)
        return;
    const uint8_t saved = g_drawsLevelMeters;
    g_drawsLevelMeters = 1;
    AudioDSPManager_c* manager = R1_Audio_AudioDSPManager_c_GetManager(meterWorkspace);
    R1_Audio_AudioDSPManager_c_GetPeakLevels(manager, masteringVoice);
    R1_Audio_AudioDSPManager_c_DrawLevelMeters(manager);
    g_drawsLevelMeters = saved;
}

// 0x82B5F518. Reads the meter effect and holds each peak; the Xbox warns when XAudio refuses.
void R1_Audio_AudioDSPManager_c_GetPeakLevels(AudioDSPManager_c* manager, IXAudioSubmixVoice* voice)
{
    XAudioEffectParam param;
    param.data = {manager->peakMeterLevels, sizeof(manager->peakMeterLevels)};
    AudioDSP_GetEffectParam(voice, kPeakMeterEffect, 0, 3, &param);

    float* const peak = manager->peakMeterLevels + 8;
    for (int i = 0; i < 6; ++i)
        manager->heldPeaks[i] = std::max(manager->heldPeaks[i], peak[i]);
    const float left = AudioDSPManager_GetDownmixLevel(manager, peak[0], peak[2], peak[4], peak[5]);
    const float right = AudioDSPManager_GetDownmixLevel(manager, peak[1], peak[2], peak[5], peak[4]);
    if (left > manager->heldPeaks[6])
        manager->heldPeaks[6] = left;
    if (right > manager->heldPeaks[7])
        manager->heldPeaks[7] = right;
}

// 0x82B5F040. Sums a mix: the first level as is, the others lowered by 3, 1.2 and 6.2 dB.
float AudioDSPManager_GetDownmixLevel(const AudioDSPManager_c*, float level, float level2, float level3, float level4)
{
    if (level <= 0.0f && level2 <= 0.0f && level3 <= 0.0f && level4 <= 0.0f)
        return 0.0f;
    const float db2 = static_cast<float>(std::log10(level2) * 20.0);
    const float db3 = static_cast<float>(std::log10(level3) * 20.0);
    const float db4 = static_cast<float>(std::log10(level4) * 20.0) - 6.2f;
    const float gain2 = static_cast<float>(std::pow(10.0, (db2 - 3.0f) * 0.05));
    const float gain3 = static_cast<float>(std::pow(10.0, (db3 - 1.2f) * 0.05));
    const float gain4 = static_cast<float>(std::pow(10.0, db4 * 0.05));
    return gain4 + gain3 + gain2 + level;
}

// 0x82B49370
void AudioSystem_DrawLevelMeterText(AudioSystem_c* system, const AudioDebugText* text)
{
    if (system->drawLevelMeterText)
        system->drawLevelMeterText(text);
}

// 0x82B5F620. A table of the channels' clipping, peak and RMS levels, a line through drawLevelMeterText per cell.
void R1_Audio_AudioDSPManager_c_DrawLevelMeters(AudioDSPManager_c* manager)
{
    if (!g_drawsLevelMeters)
        return;

    // flt_82D851DC on: the scale, colour, left edge, top, first column, column width and row height.
    constexpr float kLeft = 350.0f;
    constexpr float kColumns = 95.0f + kLeft;
    constexpr float kColumnWidth = 70.0f;
    constexpr float kRowHeight = 18.0f;
    static const char* const kChannels[] = {"    L", "    R", "    C", "  LFE", "   Ls", "   Rs", "   aL", "   aR"};

    char text[1024];
    AudioDebugText debug = {};
    debug.scale = 0.6f;
    debug.colour[0] = debug.colour[1] = debug.colour[2] = debug.colour[3] = 0xFF;
    debug.screenY = 25.0f;
    debug.text = text;
    const auto cell = [&](int column) {
        debug.screenX = static_cast<float>(column) * kColumnWidth + kColumns;
        AudioSystem_DrawLevelMeterText(manager->system, &debug);
    };
    const auto label = [&](const char* name) {
        debug.screenX = kLeft;
        debug.screenY += kRowHeight;
        debug.text = name;
        AudioSystem_DrawLevelMeterText(manager->system, &debug);
        debug.text = text;
    };
    const auto decibels = [](float level) {
        const float db = static_cast<float>(std::log10(level) * 20.0);
        return db < -96.0f ? -96.0f : db;
    };

    for (int i = 0; i < 8; ++i)
    {
        std::snprintf(text, sizeof(text), "%s", kChannels[i]);
        cell(i);
    }

    label("Clipping:");
    for (int i = 0; i < 6; ++i)
    {
        std::snprintf(text, sizeof(text), "%3.2f", manager->peakMeterLevels[2 + i]);
        cell(i);
    }

    label("Peak:");
    for (int i = 0; i < 8; ++i)
    {
        std::snprintf(text, sizeof(text), "%3.2f", decibels(manager->heldPeaks[i]));
        cell(i);
    }

    label("RMS:");
    const float* const rms = manager->peakMeterLevels + 14;
    for (int i = 0; i < 6; ++i)
    {
        std::snprintf(text, sizeof(text), "%3.2f", decibels(rms[i]));
        cell(i);
    }
    std::snprintf(text, sizeof(text), "%3.2f",
                  decibels(AudioDSPManager_GetDownmixLevel(manager, rms[0], rms[2], rms[4], rms[5])));
    cell(6);
    std::snprintf(text, sizeof(text), "%3.2f",
                  decibels(AudioDSPManager_GetDownmixLevel(manager, rms[1], rms[2], rms[5], rms[4])));
    cell(7);
}

// 0x82B497B0
float Audio_LinearToDecibels(float volume)
{
    if (volume == 0.0f)
        return -96.0f;
    return static_cast<float>(std::log10(volume) * 20.0);
}

// 0x82B49390
void R1_Audio_AudioSystem_c_InvokeDebugTextCallback(AudioSystem_c* system, const AudioDebugText* text)
{
    if (system->printDebugText)
        system->printDebugText(text);
}

// 0x82B667C0 is the body of AudioCategoryEntry_c's defaulted destructor, which the deleting form 0x82B4EAE8 calls.

// 0x82B66810
void R1_Audio_AudioCategoryEntry_c_SetName(AudioCategoryEntry_c* entry, const char* name)
{
    entry->name = name;
}

// 0x82B660C0. Fades from the current volume.
void R1_Audio_AudioCategoryEntry_c_FadeVolumeTo(AudioCategoryEntry_c* entry, float target, float duration)
{
    entry->fadeStart = entry->volume;
    entry->fadeTarget = target;
    entry->fadeDuration = duration;
    entry->fadeTime = 0.0f;
}

// 0x82B66D60. Starts the duck at full volume and returns its id.
uint32_t AudioCategoryEntry_AddDuck(AudioCategoryEntry_c* entry, float target, float duration, bool pause,
                                       uint32_t id)
{
    entry->ducks.push_back({id, target, 1.0f, duration, 0.0f, static_cast<uint8_t>(pause)});
    return id;
}

// 0x82B66550. Sends the duck back to full volume from the current one; false when the entry hasn't it.
bool AudioCategoryEntry_ReleaseDuck(AudioCategoryEntry_c* entry, uint32_t duck, float duration)
{
    for (AudioCategoryDuck& item : entry->ducks)
    {
        if (item.id != duck)
            continue;
        item.startVolume = entry->volume;
        item.targetVolume = 1.0f;
        item.elapsedTime = 0.0f;
        item.duration = duration;
        item.pausesWhenDone = 0;
        return true;
    }
    return false;
}

// 0x82B66268. The Xbox warns when XACT doesn't know the category or refuses.
void R1_Audio_AudioCategoryEntry_c_SetPauseImmediate(AudioCategoryEntry_c* entry, bool pause)
{
    entry->isPaused = pause;
    IXACTEngine* engine = AudioSystem_GetInstance()->xactEngine;
    if (!engine)
        return;
    const uint16_t category = engine->GetCategory(entry->name.c_str());
    if (category != kInvalidCategory)
        engine->Pause(category, pause);
}

// 0x82B66140. True once XACT took the volume; the Xbox warns on the failures.
bool R1_Audio_AudioCategoryEntry_c_SetVolumeImmediate(AudioCategoryEntry_c* entry, float volume)
{
    IXACTEngine* engine = AudioSystem_GetInstance()->xactEngine;
    if (!engine)
        return false;
    const uint16_t category = engine->GetCategory(entry->name.c_str());
    if (category == kInvalidCategory)
        return false;
    return engine->SetVolume(category, volume) >= 0;
}

// 0x821B6140. Advances the fade and the ducks, dropping finished ducks back at full volume.
// False once the entry is idle at full volume, or when XACT refused the new volume.
bool AudioCategoryEntry_Tick(AudioCategoryEntry_c* entry, float frameTime)
{
    entry->fadeTime += frameTime;
    const float fade = entry->fadeDuration > 0.0f ? std::clamp(entry->fadeTime / entry->fadeDuration, 0.0f, 1.0f) : 1.0f;
    const float faded = (entry->fadeTarget - entry->fadeStart) * fade + entry->fadeStart;

    float ducked = 1.0f;
    bool pause = false;
    for (auto it = entry->ducks.begin(); it != entry->ducks.end();)
    {
        it->elapsedTime += frameTime;
        const float t = it->duration > 0.0f ? std::clamp(it->elapsedTime / it->duration, 0.0f, 1.0f) : 1.0f;
        const float volume = (it->targetVolume - it->startVolume) * t + it->startVolume;
        ducked = std::min(ducked, volume);
        if (it->pausesWhenDone && t >= 1.0f)
            pause = true;
        it = volume == 1.0f ? entry->ducks.erase(it) : it + 1;
    }
    if (pause != (entry->isPaused != 0))
        R1_Audio_AudioCategoryEntry_c_SetPauseImmediate(entry, pause);

    const float volume = ducked * faded;
    if (entry->volume == volume)
        return entry->volume != 1.0f || !entry->ducks.empty();
    entry->volume = volume;
    return R1_Audio_AudioCategoryEntry_c_SetVolumeImmediate(entry, volume);
}

// 0x82B663A0. One line through the debug text callback.
void AudioCategoryEntry_PrintVolume(const AudioCategoryEntry_c* entry)
{
    char text[1024] = {};
    AudioDebugText debug = {}; // the Xbox leaves all but colour and text unset
    debug.colour[1] = 0xFF;
    debug.colour[2] = 0xFF;
    debug.colour[3] = 0xFF;
    debug.text = text;
    std::snprintf(text, sizeof(text), "%s: %.2fdB, %.2f (%.2f) - %d ducks\n", entry->name.c_str(),
                  Audio_LinearToDecibels(entry->volume), entry->volume, entry->fadeTarget,
                  static_cast<int>(entry->ducks.size()));
    R1_Audio_AudioSystem_c_InvokeDebugTextCallback(AudioSystem_GetInstance(), &debug);
}

// 0x82B4EA10 is the body of the defaulted destructor, which the deleting form 0x82B4EBB8 calls.

// 0x82B4F010
void AudioCategoryManager_c::FadeCategory(const char* category, float target, float duration)
{
    R1_Audio_AudioCategoryEntry_c_FadeVolumeTo(&FindOrAddCategory(this, category), target, duration);
}

// 0x82B4F128. Returns the duck's id.
uint32_t AudioCategoryManager_c::DuckCategory(const char* category, float target, float duration)
{
    AudioCategoryEntry_c& entry = FindOrAddCategory(this, category);
    return AudioCategoryEntry_AddDuck(&entry, target, duration, false, nextDuckId++);
}

// 0x82B4F258. Ducks to silence, pausing the category at the end; returns the duck's id.
uint32_t AudioCategoryManager_c::DuckAndPauseCategory(const char* category, float duration)
{
    AudioCategoryEntry_c& entry = FindOrAddCategory(this, category);
    return AudioCategoryEntry_AddDuck(&entry, 0.0f, duration, true, nextDuckId++);
}

// 0x82B4DF10. Stops at the first category with the duck.
void AudioCategoryManager_c::ReleaseDuck(uint32_t duck, float duration)
{
    for (auto& [name, entry] : categories)
    {
        if (AudioCategoryEntry_ReleaseDuck(&entry, duck, duration))
            break;
    }
}

// 0x82B4D988. The Xbox warns when XACT doesn't know the category or refuses.
void AudioCategoryManager_c::Stop(const char* category, bool immediate)
{
    IXACTEngine* engine = AudioSystem_GetInstance()->xactEngine;
    if (!engine)
        return;
    const uint16_t index = engine->GetCategory(category);
    if (index != kInvalidCategory)
        engine->Stop(index, immediate ? kStopImmediate : 0);
}

// 0x82B4DD00
void AudioCategoryManager_c::PrintVolumes()
{
    for (const auto& [name, entry] : categories)
        AudioCategoryEntry_PrintVolume(&entry);
}

// 0x82B619C0. The path is the file under the directory, joined with a backslash.
AudioWavebank_c::AudioWavebank_c(const AudioWavebankDesc* desc, const char* directory, AssetId assetId)
    : name(desc->name), id(desc->id), assetId(assetId), isStreamed(desc->isStreamed), needsSectorAlignment(desc->needsSectorAlignment)
{
    if (directory)
    {
        path = directory;
        // The Xbox tests the last character for '\' but the terminator for '/'.
        if (path[path.size() - 1] != '\\' && path[path.size()] != '/')
            path += '\\';
        path += desc->fileName;
    }
    else
    {
        path = desc->fileName;
    }
}

// 0x82B61770. Unloads a ready wavebank and closes its file; the Xbox reports a wave bank still held.
// The Xbox closes the file with CloseHandle when closeFile is unset; Music_Init always sets it.
AudioWavebank_c::~AudioWavebank_c()
{
    if (state == kWavebankReady)
    {
        loadRequest = 0;
        R1_Audio_AudioWavebank_c_Unload(this);
    }
    AudioSystem_c* system = AudioSystem_GetInstance();
    if (file != kNoWavebankFile && system->closeFile)
        system->closeFile(file);
}

// 0x82B610B0. Wanted wavebanks start their unused time over.
void AudioWavebank_SetLoadRequest(AudioWavebank_c* wavebank, bool load, bool keep)
{
    if (load)
    {
        wavebank->idleTime = 0.0f;
        wavebank->loadRequest = keep ? 2 : 1;
    }
    else
    {
        wavebank->loadRequest = 0;
    }
}

// 0x82B61878. The Xbox opens the file with CreateFileA when openFile is unset; Music_Init always sets it.
void R1_Audio_AudioWavebank_c_OpenFile(AudioWavebank_c* wavebank)
{
    wavebank->state = kWavebankOpening;
    AudioSystem_c* system = AudioSystem_GetInstance();
    if (system->openFile)
        system->openFile(wavebank->path.c_str(), R1_Audio_WavebankOpened, wavebank, wavebank->isStreamed != 0);
}

// 0x82B61598. Loads straight away when it's wanted; the Xbox warns when the file didn't open.
void R1_Audio_WavebankOpened(AssetFileReader* file, uint32_t size, void* userData)
{
    auto* wavebank = static_cast<AudioWavebank_c*>(userData);
    if (file == kNoWavebankFile)
    {
        wavebank->state = kWavebankError;
        return;
    }
    wavebank->file = file;
    wavebank->state = kWavebankOpen;
    wavebank->fileSize = size;
    if (wavebank->loadRequest == 1)
        R1_Audio_AudioWavebank_c_Load(wavebank);
}

// 0x82B61358. Streamed wavebanks go to XACT at once; the rest are read whole, making room first.
// The Xbox warns or reports each failure, and reads with ReadFile when readFile is unset.
void R1_Audio_AudioWavebank_c_Load(AudioWavebank_c* wavebank)
{
    AudioSystem_c* system = AudioSystem_GetInstance();
    if (wavebank->isStreamed)
    {
        XactStreamingParams params = {wavebank->file, 0, 0, system->streamingPacketSize};
        const int32_t result = system->xactEngine->CreateStreamingWaveBank(&params, &wavebank->xactWavebank);
        wavebank->state = result < 0 ? kWavebankError : kWavebankPreparing;
        return;
    }

    if (!AudioWavebankManager_MakeRoom(AudioWavebankManager_GetInstance(), wavebank->fileSize))
        return;
    const AllocInfo info = WavebankAllocInfo(wavebank->needsSectorAlignment ? 2 : 0, wavebank->needsSectorAlignment != 0);
    wavebank->wavebankData = Allocator_OrDefault(g_fileAllocator)->AllocObject(wavebank->fileSize, info);
    if (!wavebank->wavebankData)
        return;
    wavebank->state = kWavebankReading;
    if (system->readFile)
        system->readFile(wavebank->file, 0, wavebank->fileSize, wavebank->wavebankData, R1_Audio_WavebankLoaded, wavebank);
}

// 0x82B61120. Hands a whole read to XACT, or frees the data; the Xbox warns or reports each failure.
uint32_t R1_Audio_WavebankLoaded(AssetFileReader*, uint32_t size, void* userData)
{
    auto* wavebank = static_cast<AudioWavebank_c*>(userData);
    IXACTEngine* engine = AudioSystem_GetInstance()->xactEngine;
    if (engine && size == wavebank->fileSize &&
        engine->CreateInMemoryWaveBank(wavebank->wavebankData, wavebank->fileSize, 0, 0, &wavebank->xactWavebank) >= 0)
    {
        wavebank->state = kWavebankPreparing;
        return 0;
    }
    wavebank->state = kWavebankError;
    Allocator_OrDefault(g_fileAllocator)->Free(wavebank->wavebankData, WavebankAllocInfo(6, wavebank->needsSectorAlignment != 0));
    return 0;
}

// 0x82B61638. Destroys the wave bank and frees a whole read, back to open; the Xbox warns when XACT refuses.
void R1_Audio_AudioWavebank_c_Unload(AudioWavebank_c* wavebank)
{
    uint32_t state;
    wavebank->xactWavebank->GetState(&state);
    wavebank->state = kWavebankUnloading;
    wavebank->xactWavebank->Destroy();
    wavebank->xactWavebank = nullptr;
    if (!wavebank->isStreamed)
    {
        const AllocInfo info = wavebank->needsSectorAlignment ? WavebankAllocInfo(6, true) : WavebankAllocInfo(4, false);
        Allocator_OrDefault(g_fileAllocator)->Free(wavebank->wavebankData, info);
        wavebank->wavebankData = nullptr;
    }
    wavebank->state = kWavebankOpen;
}

// 0x82B61290. The Xbox reports invalid content and warns on other types.
void R1_Audio_AudioWavebank_c_ProcessNotification(AudioWavebank_c* wavebank, const XactNotification* notification)
{
    switch (notification->type)
    {
    case kNotifyWaveBankDestroyed:
        wavebank->wasDestroyed = 1;
        break;
    case kNotifyWaveBankPrepared:
        wavebank->state = kWavebankReady;
        wavebank->wasPrepared = 1;
        break;
    case kNotifyWaveBankInvalidContent:
        wavebank->hadInvalidContent = 1;
        break;
    default:
        break;
    }
}

// 0x8222E5C8. Opens, loads and unloads by what's wanted, counting the time a ready one goes unwanted.
// The Xbox reports a wavebank found in error or unloading.
void R1_Audio_AudioWavebank_c_Tick(AudioWavebank_c* wavebank, float frameTime)
{
    switch (wavebank->state)
    {
    case kWavebankToOpen:
        R1_Audio_AudioWavebank_c_OpenFile(wavebank);
        return;
    case kWavebankOpen:
        if (wavebank->loadRequest == 0)
            break;
        if (wavebank->loadRequest < 3)
            R1_Audio_AudioWavebank_c_Load(wavebank);
        return;
    case kWavebankReady:
        if (wavebank->loadRequest == 0)
        {
            R1_Audio_AudioWavebank_c_Unload(wavebank);
        }
        else if (wavebank->loadRequest == 1)
        {
            const float limit = AudioSystem_GetInstance()->wavebankUnloadDelay;
            if (limit > 0.0f && wavebank->idleTime > limit)
            {
                wavebank->loadRequest = 0;
                R1_Audio_AudioWavebank_c_Unload(wavebank);
            }
        }
        break;
    default:
        return;
    }
    wavebank->idleTime += frameTime;
}

// 0x8222E540
void R1_Audio_AudioSystem_c_TickWavebanks(AudioWavebankManager_c* manager, float frameTime)
{
    for (size_t i = 0; i < manager->wavebanks.size(); ++i)
        R1_Audio_AudioWavebank_c_Tick(manager->wavebanks[i], frameTime);
}

// 0x82B59F38. A null entry stands for a wavebank there was no memory for.
void AudioWavebankManager_AddWavebanks(AudioWavebankManager_c* manager, const AudioWavebankDesc* descs, uint32_t count,
                              const char* directory, AssetId id)
{
    manager->wavebanks.reserve(manager->wavebanks.size() + count);
    for (; count; --count, ++descs)
    {
        void* memory = R1_Audio_Alloc(sizeof(AudioWavebank_c)); // 0xA0 bytes on the Xbox
        manager->wavebanks.push_back(memory ? new (memory) AudioWavebank_c(descs, directory, id) : nullptr);
    }
}

// 0x82B59718. Null when no wavebank has the id.
AudioWavebank_c* AudioWavebankManager_FindById(AudioWavebankManager_c* manager, uint32_t wavebank)
{
    const auto it = std::find_if(manager->wavebanks.begin(), manager->wavebanks.end(),
                                 [wavebank](const AudioWavebank_c* item) { return item->id == wavebank; });
    return it != manager->wavebanks.end() ? *it : nullptr;
}

// 0x82B59800. The wavebank holding the XACT wave bank, or null.
AudioWavebank_c* AudioWavebankManager_FindByXactBank(AudioWavebankManager_c* manager,
                                                                            IXACTWaveBank* waveBank)
{
    const auto it = std::find_if(manager->wavebanks.begin(), manager->wavebanks.end(),
                                 [waveBank](const AudioWavebank_c* item) { return item->xactWavebank == waveBank; });
    return it != manager->wavebanks.end() ? *it : nullptr;
}

// 0x82B599A0. The Xbox warns about a notification for no known wavebank, unless it's a destroy.
void R1_Audio_AudioWavebankManager_c_ProcessNotification(AudioWavebankManager_c* manager,
                                                         const XactNotification* notification)
{
    if (AudioWavebank_c* wavebank =
            AudioWavebankManager_FindByXactBank(manager, notification->waveBank))
        R1_Audio_AudioWavebank_c_ProcessNotification(wavebank, notification);
}

// 0x82B58A00. Ready wavebanks first, the longest unused first, then the largest.
bool AudioWavebank_UnloadsBefore(const AudioWavebank_c* a, const AudioWavebank_c* b)
{
    if (a->state != kWavebankReady || b->state != kWavebankReady)
        return a->state == kWavebankReady;
    if (a->idleTime == b->idleTime)
        return b->fileSize < a->fileSize;
    return a->idleTime > b->idleTime;
}

// 0x82B59C60. True when size more bytes of whole reads fit under AudioSystem_c::wavebankMemoryLimit, unloading
// ready ones unused for over half a second, longest unused first, to make room.
bool AudioWavebankManager_MakeRoom(AudioWavebankManager_c* manager, uint32_t size)
{
    const uint32_t limit = AudioSystem_GetInstance()->wavebankMemoryLimit;
    if (!limit)
        return true;

    uint32_t used = 0;
    for (const AudioWavebank_c* wavebank : manager->wavebanks)
    {
        if (!wavebank->isStreamed && (wavebank->state == kWavebankReady || wavebank->state == kWavebankPreparing ||
                                 wavebank->state == kWavebankReading))
            used += wavebank->fileSize;
    }
    if (used + size <= limit)
        return true;

    std::stable_sort(manager->wavebanks.begin(), manager->wavebanks.end(), AudioWavebank_UnloadsBefore);
    for (AudioWavebank_c* wavebank : manager->wavebanks)
    {
        if (wavebank->state != kWavebankReady || wavebank->idleTime <= 0.5f)
            break;
        if (wavebank->isStreamed)
            continue;
        used -= wavebank->fileSize;
        R1_Audio_AudioWavebank_c_Unload(wavebank);
        wavebank->loadRequest = 0;
        if (used + size <= AudioSystem_GetInstance()->wavebankMemoryLimit)
            return true;
    }
    return false;
}

// 0x82B596D0 is the body of the defaulted destructor, which the deleting form 0x82B59950 calls.

// 0x82B59A08
void AudioWavebankManager_c::RequestWavebank(uint32_t wavebank, bool load, bool keep)
{
    if (wavebank == 0xFFFFFFFF)
    {
        for (size_t i = 0; i < wavebanks.size(); ++i)
            AudioWavebank_SetLoadRequest(wavebanks[i], load, keep);
    }
    else if (AudioWavebank_c* found = AudioWavebankManager_FindById(this, wavebank))
    {
        AudioWavebank_SetLoadRequest(found, load, keep);
    }
}

// 0x82B59AB8
bool AudioWavebankManager_c::IsWavebankReady(uint32_t wavebank)
{
    const AudioWavebank_c* found = AudioWavebankManager_FindById(this, wavebank);
    return found && found->state == kWavebankReady;
}

// 0x82B59E70
bool AudioWavebankManager_c::UnloadIdleWavebanks()
{
    const uint32_t limit = AudioSystem_GetInstance()->wavebankMemoryLimit;
    return !limit || AudioWavebankManager_MakeRoom(this, limit);
}

// 0x82B58CC0. The whole-read total, then a line per wavebank: loaded or failed ones, or all of them.
void AudioWavebankManager_c::PrintWavebanks(bool all)
{
    uint32_t total = 0;
    for (const AudioWavebank_c* wavebank : wavebanks)
    {
        if (!wavebank->isStreamed && (wavebank->state == kWavebankReady || wavebank->state == kWavebankPreparing ||
                                 wavebank->state == kWavebankReading))
            total += wavebank->fileSize;
    }

    char text[1024];
    AudioDebugText debug = {}; // the Xbox leaves all but colour and text unset
    debug.colour[0] = debug.colour[1] = debug.colour[2] = debug.colour[3] = 0xFF;
    debug.text = text;
    std::snprintf(text, sizeof(text), "Total in-memory wavebank size: %d bytes", total);
    R1_Audio_AudioSystem_c_InvokeDebugTextCallback(AudioSystem_GetInstance(), &debug);
    if (const uint32_t limit = AudioSystem_GetInstance()->wavebankMemoryLimit)
    {
        std::snprintf(text, sizeof(text), "(max %d bytes)", limit);
        R1_Audio_AudioSystem_c_InvokeDebugTextCallback(AudioSystem_GetInstance(), &debug);
    }

    for (const AudioWavebank_c* wavebank : wavebanks)
    {
        const int32_t state = wavebank->state;
        if (state != kWavebankReady && state != kWavebankPreparing && state != kWavebankReading &&
            state != kWavebankError && !all)
            continue;

        // Each state's first three AudioDebugText::colour bytes, as the Xbox sets them.
        const char* name = "???";
        uint8_t colour[3] = {0xFF, 0x00, 0x00};
        switch (state)
        {
        case kWavebankToOpen: name = "Not ready"; break;
        case kWavebankError: name = "ERROR!"; break;
        case kWavebankOpening: name = "Opening"; colour[1] = 0x80; break;
        case kWavebankOpen: name = "Waiting"; colour[0] = 0x00; colour[1] = 0x80; break;
        case kWavebankReading: name = "Reading"; colour[0] = 0x00; colour[1] = 0x80; break;
        case kWavebankPreparing: name = "Priming"; colour[0] = 0x00; colour[1] = 0x80; break;
        case kWavebankReady: name = "Ready"; colour[0] = 0x00; colour[1] = 0xFF; break;
        case kWavebankUnloading: name = "Unloading"; colour[2] = 0xFF; break;
        default: break;
        }
        debug.colour[0] = colour[0];
        debug.colour[1] = colour[1];
        debug.colour[2] = colour[2];
        debug.colour[3] = 0xFF;
        std::snprintf(text, sizeof(text), "%s (%s): %d bytes: %s - unused %.2fs", wavebank->name.c_str(),
                      wavebank->isStreamed ? "streaming" : "in-memory", wavebank->fileSize, name, wavebank->idleTime);
        R1_Audio_AudioSystem_c_InvokeDebugTextCallback(AudioSystem_GetInstance(), &debug);
    }
}

// 0x821BEB58. Drops the entries their tick reports idle.
void AudioCategoryManager_Tick(AudioCategoryManager_c* manager, float frameTime)
{
    for (auto it = manager->categories.begin(); it != manager->categories.end();)
        it = AudioCategoryEntry_Tick(&it->second, frameTime) ? std::next(it)
                                                                                 : manager->categories.erase(it);
}
