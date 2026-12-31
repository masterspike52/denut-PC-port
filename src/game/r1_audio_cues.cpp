#include "game/r1_audio_sources.h"

#include <algorithm>
#include <bit>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <new>

#include "core/memory.h"
#include "core/xmem.h"
#include "game/audio_main.h"
#include "libraries/xaudio.h"
#include "platform/platform.h"

namespace
{
constexpr uint16_t kCuePlayAsked = 1;
constexpr uint16_t kCuePlaying = 2;
constexpr uint16_t kCueStopped = 4;
constexpr uint16_t kCueRangeStopped = 0x10;
constexpr uint16_t kCuePlayFailed = 0x20;

constexpr int32_t kStateNotPlaying = 0;
constexpr int32_t kStateWaiting = 1;
constexpr int32_t kStateDeferred = 2;
constexpr int32_t kStatePreparing = 3;
constexpr int32_t kStatePrepared = 4;
constexpr int32_t kStatePlaying = 5;
constexpr int32_t kStateStopping = 6;
constexpr int32_t kStateDestroying = 7;

constexpr int32_t kXactInstanceLimit = static_cast<int32_t>(0x8AC70008); // XACTENGINE_E_INSTANCELIMITFAILTOPLAY
constexpr uint32_t kXactCueStopping = 0x10;                             // XACT_CUESTATE_STOPPING
constexpr uint32_t kXactCueStopped = 0x20;                              // XACT_CUESTATE_STOPPED
constexpr uint32_t kXactCuePaused = 0x40;                               // XACT_CUESTATE_PAUSED
constexpr uint8_t kNotifyCuePrepared = 1;
constexpr uint8_t kNotifyCuePlay = 2;
constexpr uint8_t kNotifyCueStop = 3;
constexpr uint8_t kNotifyCueDestroyed = 4;
constexpr uint8_t kNotifyMarker = 5;
constexpr uint32_t kSystemXactRunning = 2; // AudioSystem_c::status after InitXACT
constexpr uint32_t kSystemShuttingDown = 3;

constexpr char kPitchSlider[] = "STGA_Pitch";
constexpr int32_t kMasterVoice = -2; // a voice id FindConnectVoices turns into the master voice

// The cue's own destroyed notification, which Prepare registers.
XactNotificationDesc CueDestroyedDesc(IXACTCue* xactCue, AudioCueInstance_c* cue)
{
    XactNotificationDesc desc = {};
    desc.type = kNotifyCueDestroyed;
    desc.cue = xactCue;
    desc.cueIndex = 0xFFFF;
    desc.context = cue;
    return desc;
}

// AudioCueInfo_c::lowPassSettings as the cue reads it: a flag byte (the first word's top byte on the Xbox),
// then the filter level low-pass filtering keeps.
bool LowPassLocked(const AudioCueInfo_c* info)
{
    return (info->lowPassSettings[0] >> 24) != 0;
}
float LowPassLevel(const AudioCueInfo_c* info)
{
    return std::bit_cast<float>(info->lowPassSettings[1]);
}

// AudioCueInfo_c::specialEffect, the special effect the main submix voice is made with.
AudioSpecialEffectDesc CueEffect(const AudioCueInfo_c* info)
{
    const uint32_t* effect = AudioCueInfo_GetSpecialEffect(info);
    return {static_cast<int32_t>(effect[0]), static_cast<int32_t>(effect[1]), static_cast<int32_t>(effect[2]),
            std::bit_cast<float>(effect[3]), static_cast<int32_t>(effect[4])};
}

// The voice or cluster with the id; the Xbox looks in the voices first.
AudioSubmixVoice_c* FindVoiceOrCluster(AudioSubmixVoiceManager_c* manager, int32_t voice)
{
    if (AudioSubmixVoice_c* found = R1_Audio_AudioSubmixVoiceManager_c_FindSubmixVoice(manager, voice))
        return found;
    return R1_Audio_AudioSubmixVoiceManager_c_FindCluster(manager, voice);
}

// The same, looking in the clusters first.
AudioSubmixVoice_c* FindClusterOrVoice(AudioSubmixVoiceManager_c* manager, int32_t voice)
{
    if (AudioSubmixVoice_c* found = R1_Audio_AudioSubmixVoiceManager_c_FindCluster(manager, voice))
        return found;
    return R1_Audio_AudioSubmixVoiceManager_c_FindSubmixVoice(manager, voice);
}

// What both CreateSubmixVoice versions do once they have the voice. The Xbox keeps the voice in memory
// when Create fails; the id is used up either way.
template <class Voice>
int32_t AddSubmixVoice(AudioSubmixVoiceManager_c* manager, const int32_t* ids, const int32_t* idsEnd, int32_t listener,
                       uint32_t reverb, int32_t channels, uint8_t stage, int32_t chain, const int32_t* sends,
                       const int32_t* levels, const AudioSpecialEffectDesc* effect)
{
    void* memory = R1_Audio_Alloc(sizeof(Voice));
    Voice* voice = memory ? new (memory) Voice(manager->workspace) : nullptr;
    if (!voice)
    {
        R1_Audio_OutOfMemory(AudioSystem_GetInstance(), nullptr);
        return -1;
    }
    std::vector<AudioSubmixVoice_c*> outputs;
    R1_Audio_AudioSubmixVoiceManager_c_FindConnectVoices(manager, ids, idsEnd, listener, reverb, &outputs);
    int32_t id = -1;
    if (voice->Create(&outputs, channels, stage, chain, sends, levels, effect))
    {
        id = manager->nextVoiceId;
        manager->voices[id] = voice;
    }
    ++manager->nextVoiceId;
    return id;
}
} // namespace

// 0x82B69FE0 is the body of the defaulted destructor, which the deleting form 0x82B6A088 calls.

// 0x82B6A0D8
AudioCueMarker_c::AudioCueMarker_c(uint32_t tick, uint32_t frame, uint32_t marker, const std::string& cue)
    : tickCount(tick), frame(frame), markerValue(marker), cueName(cue)
{
}

// 0x82B69F80. Moves the countdown on by the frames since the marker came, stopping at 0.
void AudioCueMarker_CountDown(AudioCueMarker_c* marker)
{
    if (marker->framesLeft <= 0)
        return;
    const int32_t frame = static_cast<int32_t>(AudioSystem_GetFrame(AudioSystem_GetInstance()));
    marker->framesLeft += static_cast<int32_t>(marker->frame) - frame;
    if (marker->framesLeft < 0)
        marker->framesLeft = 0;
}

// 0x82B49078. The Xbox warns when the counter wraps.
void* R1_Audio_AudioSystem_c_GetNextSoundHandle(AudioSystem_c* system)
{
    return reinterpret_cast<void*>(static_cast<intptr_t>(system->nextSoundHandle++));
}

// 0x82B490C0
uint32_t AudioSystem_GetFrame(AudioSystem_c* system)
{
    if (!system->getFrame)
        return 0;
    AudioFrameInfo info;
    system->getFrame(&info);
    return info.frame;
}

// 0x82B4C4C0
void AudioSystem_SetSoundWorkspace(AudioSystem_c* system, void* handle, uint32_t workspace)
{
    (*system->cueWorkspaces)[handle] = workspace;
}

// 0x82B4C500
void AudioSystem_RegisterXactCue(AudioSystem_c* system, IXACTCue* xactCue, AudioCueInstance_c* cue)
{
    (*system->cueInstances)[xactCue] = cue;
}

// 0x82B4A300. Only while the XACT cue still maps to this cue.
void AudioSystem_UnregisterXactCue(AudioSystem_c* system, IXACTCue* xactCue, AudioCueInstance_c* cue)
{
    const auto it = system->cueInstances->find(xactCue);
    if (it != system->cueInstances->end() && it->second == cue)
        system->cueInstances->erase(it);
}

// 0x8225DB68
void AudioSystem_ForgetSoundWorkspace(AudioSystem_c* system, void* handle)
{
    system->cueWorkspaces->erase(handle);
}

// 0x82234398
bool AudioCueInfo_AreWavebanksReady(const AudioCueInfo_c* info)
{
    for (const AudioWavebank_c* wavebank : info->wavebanks)
        if (!wavebank || wavebank->state != 6) // AudioWavebank_IsReady
            return false;
    return true;
}

// 0x82B50918
void AudioCueInfo_RequestWavebanks(AudioCueInfo_c* info)
{
    for (AudioWavebank_c* wavebank : info->wavebanks)
        AudioWavebank_SetLoadRequest(wavebank, true, false);
}

// 0x82221D98
void AudioCueInfo_MarkWavebanksUsed(AudioCueInfo_c* info)
{
    for (AudioWavebank_c* wavebank : info->wavebanks)
        wavebank->idleTime = 0.0f; // AudioWavebank_ResetIdleTime
}

// 0x8223A448. Straight lines between the curve's points; 0 past maxDistance or the last point.
float R1_Audio_EvaluateDistanceCurve(const AudioCueInfo_c* info, float distance)
{
    if (distance > info->maxDistance)
        return 0.0f;
    float lowDistance = 0.0f;
    float highDistance = 0.0f;
    float high = 0.0f;
    float low = info->distanceCurve.empty() ? 1.0f : info->distanceCurve.front().volume;
    for (const AudioCuePair& point : info->distanceCurve)
    {
        if (distance < point.distance)
        {
            highDistance = point.distance;
            high = point.volume;
            break;
        }
        low = point.volume;
        lowDistance = point.distance;
    }
    if (highDistance > lowDistance)
        return std::fabs((distance - lowDistance) / (highDistance - lowDistance)) * (high - low) + low;
    return 0.0f;
}

// 0x821B43A0. Sets the duck's target; false when the category has no such duck.
bool AudioCategoryEntry_SetDuckTarget(AudioCategoryEntry_c* entry, uint32_t duck, float target)
{
    for (AudioCategoryDuck& record : entry->ducks)
    {
        if (record.id == duck)
        {
            record.targetVolume = target;
            return true;
        }
    }
    return false;
}

// 0x821B4478
void AudioCategoryManager_SetDuckTarget(AudioCategoryManager_c* manager, uint32_t duck, float target)
{
    for (auto& [name, entry] : manager->categories)
        if (AudioCategoryEntry_SetDuckTarget(&entry, duck, target))
            break;
}

// 0x82B5C1B0. Every slider the cue has starts unset (FLT_MAX). The Xbox traces the cue dword_82DC144C names.
AudioCueInstance_c::AudioCueInstance_c(AudioCueInfo_c* info, AudioWorkspace_c* workspace)
    : workspace(workspace), listenerManager(workspace->listenerManager), voiceManager(workspace->voiceManager), sourceManager(workspace->sourceManager),
      handle(R1_Audio_AudioSystem_c_GetNextSoundHandle(AudioSystem_GetInstance())), createdTick(platform::TickCount()),
      createdFrame(AudioSystem_GetFrame(AudioSystem_GetInstance())), info(info), cueId(info->id)
{
    AudioSystem_SetSoundWorkspace(AudioSystem_GetInstance(), handle, workspace->id);
    for (const std::string& name : *AudioCueInfo_GetSliders(info))
        sliders[name] = FLT_MAX;
    if (AudioCueInfo_IsInteractive(info))
        sliders[info->interactiveSlider] = FLT_MAX;
}

// 0x821D41B8
AudioCueInstance_c::~AudioCueInstance_c()
{
    state = kStateDestroying;
    R1_Audio_AudioCueInstance_c_ClearConnections(this);
    AudioCueInstance_DeleteMarkers(this);
    R1_Audio_AudioCueInstance_c_DestroyXactCue(this);
    AudioSystem_ForgetSoundWorkspace(AudioSystem_GetInstance(), handle);
}

// 0x821B47C0. Deletes the markers.
void AudioCueInstance_DeleteMarkers(AudioCueInstance_c* cue)
{
    for (auto it = cue->markers.begin(); it != cue->markers.end();)
    {
        delete *it;
        it = cue->markers.erase(it);
    }
}

// 0x82B5A308. The Xbox warns when XACT gives no state.
bool R1_Audio_AudioCueInstance_c_IsPaused(const AudioCueInstance_c* cue)
{
    uint32_t state = 0;
    if (!cue->xactCue || cue->xactCue->GetState(&state) < 0)
        return false;
    return (state & kXactCuePaused) != 0;
}

// 0x822023D0
bool R1_Audio_AudioCueInstance_c_IsInactive(const AudioCueInstance_c* cue)
{
    return cue->state == kStateNotPlaying || cue->state == kStateStopping || cue->state == kStateDestroying;
}

// 0x82B5A2D8
bool R1_Audio_AudioCueInstance_c_HasLoudnessFactor(const AudioCueInstance_c* cue)
{
    return AudioCueInfo_GetLoudness(cue->info) != 0;
}

// 0x82B5A240. Whether Prepare waits: too many cues prepared this frame and the cue hasn't waited long enough.
bool AudioCueInstance_HasToDeferPrepare(const AudioCueInstance_c* cue)
{
    const AudioSystem_c* system = AudioSystem_GetInstance();
    if ((cue->info->flags & 0x10) || !system->maxPreparesPerFrame || cue->waitedTime >= system->maxPrepareWait)
        return false;
    return system->preparesThisFrame >= system->maxPreparesPerFrame;
}

// 0x82235B38. An interactive cue playing its stop variation. The Xbox warns when XACT gives no properties.
bool R1_Audio_AudioCueInstance_c_InteractiveStateIsStop(const AudioCueInstance_c* cue)
{
    if (!AudioCueInfo_IsInteractive(cue->info) || !cue->xactCue)
        return false;
    XactCueInstanceProperties* properties = nullptr;
    bool stop = false;
    if (cue->xactCue->GetProperties(&properties) >= 0)
        stop = properties->variationIndex == 0xFFFF;
    if (properties)
        XMemFree(properties, properties->allocAttributes);
    return stop;
}

// 0x82B5A6E0. Lets the XACT cue go without destroying it. The Xbox warns when XACT refuses.
void R1_Audio_AudioCueInstance_c_QuarantineCue(AudioCueInstance_c* cue)
{
    if (!cue->xactCue)
        return;
    AudioSystem_c* system = AudioSystem_GetInstance();
    const XactNotificationDesc desc = CueDestroyedDesc(cue->xactCue, cue);
    system->xactEngine->UnRegisterNotification(&desc);
    AudioSystem_UnregisterXactCue(system, cue->xactCue, cue);
    cue->xactCue = nullptr;
    cue->isXactCueGone = 1;
    cue->state = kStateDestroying;
}

// 0x82B5A7B8. Pauses count up; an interactive cue is muted instead of paused. The Xbox warns when XACT refuses.
void R1_Audio_AudioCueInstance_c_Pause(AudioCueInstance_c* cue, bool pause)
{
    if (pause)
    {
        if (!cue->pauseCount && cue->xactCue)
        {
            if (AudioCueInfo_IsInteractive(cue->info))
            {
                R1_Audio_AudioSubmixVoiceManager_c_SetSubmixVoiceVolume(cue->voiceManager, cue->volumeVoice, 0.0f);
                AudioSubmixVoiceManager_UpdateSubmixVoice(cue->voiceManager, cue->volumeVoice);
            }
            else
            {
                cue->xactCue->Pause(true);
            }
        }
        ++cue->pauseCount;
        return;
    }
    if (!cue->pauseCount || --cue->pauseCount || !cue->xactCue)
        return;
    if (AudioCueInfo_IsInteractive(cue->info))
    {
        R1_Audio_AudioSubmixVoiceManager_c_SetSubmixVoiceVolume(cue->voiceManager, cue->volumeVoice, cue->distanceVolume * cue->volume);
        AudioSubmixVoiceManager_UpdateSubmixVoice(cue->voiceManager, cue->volumeVoice);
    }
    else
    {
        cue->xactCue->Pause(false);
    }
}

// 0x82B5AA20. A paused cue always stops at once. The Xbox warns when XACT refuses.
void R1_Audio_AudioCueInstance_c_Stop(AudioCueInstance_c* cue, bool immediate)
{
    if (cue->state == kStateWaiting || cue->state == kStateDeferred)
    {
        cue->state = kStateDestroying;
        cue->playFlags |= kCueStopped;
        return;
    }
    if (R1_Audio_AudioCueInstance_c_IsPaused(cue))
        immediate = true;
    if ((cue->playFlags & kCueStopped) && !immediate)
        return;
    cue->playFlags |= kCueStopped;
    if (cue->state == kStateDestroying)
        return;
    if (cue->xactCue)
    {
        cue->xactCue->Stop(immediate ? 1 : 0); // XACT_FLAG_STOP_IMMEDIATE
        cue->state = kStateStopping;
    }
    else
    {
        cue->state = kStateDestroying;
    }
}

// 0x82B5AC08. The longest track, in seconds; 0 without an XACT cue. The Xbox warns when XACT refuses.
float R1_Audio_AudioCueInstance_c_GetDuration(const AudioCueInstance_c* cue)
{
    float duration = 0.0f;
    XactCueInstanceProperties* properties = nullptr;
    if (!cue->xactCue || cue->xactCue->GetProperties(&properties) < 0)
        return duration;
    for (uint16_t i = 0; i < properties->numTracks; ++i)
    {
        const float seconds = static_cast<float>(properties->tracks[i].duration) * 0.001f;
        if (duration <= seconds)
            duration = seconds;
    }
    XMemFree(properties, properties->allocAttributes);
    return duration;
}

// 0x82B5AD00. Stopped out of range; Restart brings it back.
void R1_Audio_AudioCueInstance_c_StopTemporarily(AudioCueInstance_c* cue)
{
    if (cue->state >= kStatePreparing && cue->state <= kStatePlaying)
    {
        if (cue->xactCue)
            cue->xactCue->Stop(1);
    }
    else if (cue->state == kStateStopping)
    {
        R1_Audio_AudioCueInstance_c_Stop(cue, true);
    }
    cue->playFlags |= kCueRangeStopped;
}

// 0x82B5AE48. Once the XACT cue is gone, the cue waits for its wavebanks again.
void* R1_Audio_AudioCueInstance_c_Restart(AudioCueInstance_c* cue)
{
    if (!cue->xactCue)
    {
        cue->state = kStateWaiting;
        cue->playFlags &= ~kCueRangeStopped;
    }
    return cue->handle;
}

// 0x82B5AF60. A line of debug text, coloured by the state.
void R1_Audio_AudioCueInstance_c_PrintStatus(const AudioCueInstance_c* cue)
{
    struct StateText
    {
        const char* text;
        uint8_t colour[4];
    };
    static constexpr StateText kStates[] = {
        {"Not playing", {0xFF, 0x00, 0x00, 0xFF}},           {"Waiting for Wavebanks", {0xFF, 0x80, 0x00, 0xFF}},
        {"Deferred", {0x80, 0x80, 0x00, 0xFF}},              {"Preparing", {0xFF, 0x80, 0x00, 0xFF}},
        {"Prepared", {0x00, 0x80, 0x00, 0xFF}},              {"Playing", {0x00, 0xFF, 0x00, 0xFF}},
        {"Stopping", {0x00, 0x80, 0x00, 0xFF}},              {"Destroying", {0x80, 0x00, 0x00, 0xFF}},
    };
    static constexpr StateText kUnknown = {"??????", {0xFF, 0x00, 0x00, 0xFF}};
    const StateText& state =
        static_cast<uint32_t>(cue->state) <= kStateDestroying ? kStates[cue->state] : kUnknown;

    char line[1024];
    std::snprintf(line, sizeof(line), "%s (0x%08x):    %s%s%s, handle %d, scene %x, vol %.2f, dist vol %.2f",
                  AudioCueInfo_GetName(cue->info)->c_str(), cue->cueId, state.text,
                  R1_Audio_AudioCueInstance_c_IsPaused(cue) ? " (paused)" : "",
                  (cue->playFlags & kCueRangeStopped) ? " (range stopped)" : "",
                  static_cast<int>(reinterpret_cast<intptr_t>(cue->handle)), cue->workspace->id, cue->volume, cue->distanceVolume);
    AudioDebugText text = {};
    std::copy(std::begin(state.colour), std::end(state.colour), text.colour);
    text.text = line;
    R1_Audio_AudioSystem_c_InvokeDebugTextCallback(AudioSystem_GetInstance(), &text);
}

// 0x82B5B298. From XACT while the cue has an XACT cue, otherwise from sliders; 0 when missing.
// The Xbox warns on each miss.
bool R1_Audio_AudioCueInstance_c_GetSliderValue(AudioCueInstance_c* cue, const char* name, float* out)
{
    if (cue->xactCue)
    {
        const uint16_t index = cue->xactCue->GetVariableIndex(name);
        if (index != 0xFFFF && cue->xactCue->GetVariable(index, out) >= 0)
            return true;
    }
    else
    {
        const auto it = cue->sliders.find(name);
        if (it != cue->sliders.end())
        {
            *out = it->second;
            return true;
        }
    }
    *out = 0.0f;
    return false;
}

// 0x82B5BA70
float R1_Audio_AudioCueInstance_c_GetSliderValueFloat(AudioCueInstance_c* cue, const char* name)
{
    float value;
    R1_Audio_AudioCueInstance_c_GetSliderValue(cue, name, &value);
    return value;
}

// 0x82B5B400. An interactive cue moves to another cue's info and its slider value.
void R1_Audio_AudioCueInstance_c_Change(AudioCueInstance_c* cue, AudioCueInfo_c* info)
{
    if (!AudioCueInfo_IsInteractive(cue->info))
        return;
    cue->info = info;
    R1_Audio_AudioCueInstance_c_SetSliderValue(cue, info->interactiveSlider.c_str(), AudioCueInfo_GetInteractiveValue(info));
}

// 0x82B5B4A0. Two lines: the cue, its distance and volumes.
std::string* R1_Audio_AudioCueInstance_c_GetDebugString(std::string* out, const AudioCueInstance_c* cue)
{
    const float filter = std::max(cue->filterLevel, AudioCueInstance_GetDistanceFilterLevel(cue));
    const float decibels = cue->distanceVolume > 0.0f ? Audio_LinearToDecibels(cue->distanceVolume) : -96.0f; // flt_82066B6C
    char text[1024];
    std::snprintf(text, sizeof(text), "Cue : %s (%d):%.2fm\n[%.2f / %.2fdB] %s LPF : %.2f occVol : %f",
                  AudioCueInfo_GetName(cue->info)->c_str(), static_cast<int>(reinterpret_cast<intptr_t>(cue->handle)), cue->distance,
                  cue->distanceVolume, decibels, (cue->playFlags & kCueRangeStopped) ? "(Range Stopped)" : "", filter, cue->occlusionVolume);
    *out = text;
    return out;
}

// 0x82B5B5C8. Asks XACT for the cue unless too many were prepared this frame, then sets its sliders.
// The Xbox warns when XACT refuses.
bool R1_Audio_AudioCueInstance_c_Prepare(AudioCueInstance_c* cue)
{
    if (AudioCueInstance_HasToDeferPrepare(cue))
    {
        cue->state = kStateDeferred;
        return true;
    }
    AudioSystem_c* system = AudioSystem_GetInstance();
    AudioCueInfo_c* info = cue->info;
    const int32_t result = AudioCueInfo_GetSoundbank(info)->xactSoundbank->Prepare(AudioCueInfo_GetCueIndex(info), 0, 0, &cue->xactCue);
    if (result >= 0)
    {
        ++system->preparesThisFrame;
        cue->state = kStatePreparing;
        AudioCueInfo_MarkWavebanksUsed(info);
        AudioSystem_RegisterXactCue(system, cue->xactCue, cue);
        const XactNotificationDesc desc = CueDestroyedDesc(cue->xactCue, cue);
        system->xactEngine->RegisterNotification(&desc);
        if (cue->volumeVoice != -1)
            R1_Audio_AudioCueInstance_c_ConnectToSubmixVoice(cue);
        for (const auto& [name, value] : cue->sliders)
            if (value != FLT_MAX)
                R1_Audio_AudioCueInstance_c_SetSliderValue(cue, name.c_str(), value);
        if (AudioCueInfo_IsInteractive(info))
            R1_Audio_AudioCueInstance_c_SetSliderValue(cue, info->interactiveSlider.c_str(), AudioCueInfo_GetInteractiveValue(info));
        return true;
    }
    if (result == kXactInstanceLimit && (info->flags & 1))
    {
        R1_Audio_AudioCueInstance_c_DestroyXactCue(cue);
        cue->state = kStateDeferred;
        return true;
    }
    cue->state = kStateDestroying;
    return false;
}

// 0x82B5BA98. Prepares the cue, or asks for its wavebanks first; flags bit 0 drops the secondary effect
// chain, bit 1 the reverb send and bit 0x1000 sets the special effect's angle. The Xbox warns on a failure.
bool R1_Audio_AudioCueInstance_c_Initialise(AudioCueInstance_c* cue, uint16_t flags, int32_t angle, bool distance,
                                            float delay)
{
    if (AudioCueInfo_AreWavebanksReady(cue->info))
    {
        if (!R1_Audio_AudioCueInstance_c_Prepare(cue))
            return false;
    }
    else
    {
        if (!AudioSystem_GetInstance()->loadsWavebanksOnDemand)
            return false;
        AudioCueInfo_RequestWavebanks(cue->info);
        cue->state = kStateWaiting;
    }
    cue->skipsSecondaryEffects = flags & 1;
    cue->sendsReverb = !(flags & 2) && !(cue->info->flags & 2);
    cue->playDelay = delay;
    cue->usesDistanceVolume = distance;
    if (flags & 0x1000)
        cue->effectAngle = static_cast<float>(angle);
    if (cue->info->flags & 0x20)
    {
        cue->hasPitchSlider = 0;
    }
    else
    {
        float pitch;
        cue->hasPitchSlider = R1_Audio_AudioCueInstance_c_GetSliderValue(cue, kPitchSlider, &pitch);
    }
    return true;
}

// 0x82B5BF88. Makes the voice the cue's volume voice goes to, sending to the listener's reverb when there is one.
void R1_Audio_AudioCueInstance_c_CreateMainSubmixVoice(AudioCueInstance_c* cue, int32_t listener, int32_t chain,
                                                       int32_t chain2)
{
    if (!AudioSubmixVoiceManager_HasVoice(cue->workspace->voiceManager, cue->mainVoice))
        cue->mainVoice = -1;
    if (cue->mainVoice != -1)
        return;

    AudioCueInfo_c* info = cue->info;
    int32_t owner = -1;
    uint32_t reverb = 0;
    float level = 0.0f;
    if (listener != -1 && AudioSystem_UsesReverb(AudioSystem_GetInstance()) && info->channelCount <= 2 &&
        !(info->flags & 2))
    {
        owner = AudioListenerManager_GetReverbOwner(cue->listenerManager, listener);
        reverb = static_cast<uint32_t>(AudioListenerManager_GetReverb(cue->listenerManager, listener));
        level = AudioListenerManager_GetReverbLevel(cue->listenerManager, listener);
    }
    const int32_t ids[] = {kMasterVoice};
    AudioSpecialEffectDesc effect = CueEffect(info);
    if (effect.type == 1)
        effect.startAngle = static_cast<int32_t>(cue->effectAngle);
    const int32_t voice = R1_Audio_AudioSubmixVoiceManager_c_CreateMultiVoice(
        cue->voiceManager, ids, ids + 1, -1, 0, static_cast<int32_t>(info->channelCount), 1, chain,
        reinterpret_cast<const int32_t*>(AudioCueInfo_GetSends(info)), reinterpret_cast<const int32_t*>(AudioCueInfo_GetSendLevels(info)),
        &effect);
    AudioSubmixVoice_SetListener(cue->voiceManager, voice, listener);
    R1_Audio_AudioCueInstance_c_InitConnectionModel(cue, 1, voice, chain2, owner, reverb);
    cue->mainVoice = voice;
    if (cue->volumeVoice != -1)
        R1_Audio_AudioSubmixVoiceManager_c_SetSubmixVoiceReverbVolume(cue->voiceManager, cue->volumeVoice,
                                                                      cue->sendsReverb ? level : 0.0f);
}

// 0x821CC198. The Xbox warns on notifications it doesn't expect and on a cue XACT destroyed unasked.
void R1_Audio_AudioCueInstance_c_ProcessNotification(AudioCueInstance_c* cue, const XactNotification* notification)
{
    AudioSystem_c* system = AudioSystem_GetInstance();
    AudioCueInfo_c* info = cue->info;
    switch (notification->type)
    {
    case kNotifyCuePrepared:
        if (cue->state == kStatePreparing)
            cue->state = kStatePrepared;
        AudioCueInfo_MarkWavebanksUsed(info);
        if (cue->onPrepared)
            cue->onPrepared(info->id, cue->handle, cue->onPreparedContext);
        cue->wasPrepared = 1;
        return;
    case kNotifyCuePlay:
        cue->state = kStatePlaying;
        if (info->ducks.empty())
        {
            cue->duckIds = nullptr;
        }
        else
        {
            cue->duckIds = static_cast<uint32_t*>(Mem_Alloc(static_cast<uint32_t>(info->ducks.size() * 4))); // Mem_DefaultAlloc
            for (size_t i = 0; i < info->ducks.size(); ++i)
            {
                const AudioCueParam& param = info->ducks[i];
                cue->duckIds[i] = Audio_DuckCategory(param.category.c_str(), param.targetVolume, param.fadeInTime);
            }
        }
        cue->wasPlayed = 1;
        return;
    case kNotifyCueDestroyed:
        cue->isXactCueGone = 1;
        [[fallthrough]];
    case kNotifyCueStop:
        break;
    case kNotifyMarker:
    {
        if (cue->onMarker)
            cue->onMarker(info->id, cue->handle, cue->onMarkerContext, notification->marker);
        void* memory = R1_Audio_Alloc(sizeof(AudioCueMarker_c)); // 48 bytes on the Xbox
        const uint32_t frame = AudioSystem_GetFrame(system);
        cue->markers.push_back(memory ? new (memory) AudioCueMarker_c(platform::TickCount(), frame, notification->marker,
                                                                    *AudioCueInfo_GetSoundbankCueName(info))
                                    : nullptr);
        return;
    }
    default:
        return;
    }

    // A stop, or the destroy that takes its place.
    cue->wasStopped = 1;
    if (cue->duckIds)
    {
        for (size_t i = 0; i < info->ducks.size(); ++i)
            Audio_ReleaseDuck(cue->duckIds[i], info->ducks[i].fadeOutTime);
        Mem_Free(cue->duckIds); // Mem_FreeIfNotNull
        cue->duckIds = nullptr;
    }
    if (cue->onStopped && system->GetEngineStatus() == kSystemXactRunning)
        cue->onStopped(info->id, cue->handle, cue->onStoppedContext);

    const bool finished = (cue->playFlags & kCueStopped) || system->GetEngineStatus() == kSystemShuttingDown ||
                          notification->type == kNotifyCueDestroyed;
    if (!finished)
    {
        if ((cue->playFlags & kCuePlayFailed) && (info->flags & 1))
        {
            R1_Audio_AudioCueInstance_c_DestroyXactCue(cue);
            cue->playFlags &= ~(kCuePlayFailed | kCuePlaying);
            cue->state = kStateWaiting;
            return;
        }
        if (cue->playFlags & kCueRangeStopped)
        {
            R1_Audio_AudioCueInstance_c_DestroyXactCue(cue);
            cue->playFlags &= ~kCuePlaying;
            R1_Audio_AudioCueInstance_c_ClearConnections(cue);
            cue->state = kStatePlaying;
            return;
        }
        if (info->flags & 0x40)
        {
            // A looping cue starts again; a line pass from speaker 7 gets a new main voice.
            R1_Audio_AudioCueInstance_c_DestroyXactCue(cue);
            if (AudioCueInfo_GetSpecialEffect(info)[4] == 7 && AudioCueInfo_GetSpecialEffect(info)[0] == 3)
            {
                R1_Audio_AudioCueInstance_c_ClearConnections(cue);
                AudioSoundSource_c* source = R1_Audio_AudioSoundSourceManager_c_FindSoundSource(
                    cue->sourceManager, R1_Audio_AudioSoundSourceManager_c_FindSourceIdByHandle(cue->sourceManager, cue->handle));
                if (source)
                    R1_Audio_AudioCueInstance_c_CreateMainSubmixVoice(cue, source->listenerId, source->effectChain,
                                                                      source->secondEffectChain);
            }
            cue->playFlags &= ~kCuePlaying;
            cue->state = kStateWaiting;
            return;
        }
    }
    cue->state = kStateDestroying;
}

// 0x821F4148. Ignored while the cue's info locks low-pass filtering.
void R1_Audio_AudioCueInstance_c_EnableLowPassFiltering(AudioCueInstance_c* cue, bool enable)
{
    if (LowPassLocked(cue->info))
        return;
    cue->usesLowPass = enable;
    R1_Audio_AudioCueInstance_c_SetFilterLevel(cue, cue->filterLevel, cue->occlusionVolume);
}

// 0x821F41D0. The level is scaled by the cue's filterScale and kept within 0 to 1; bit 0x200 keeps the full volume.
void R1_Audio_AudioCueInstance_c_SetFilterLevel(AudioCueInstance_c* cue, float level, float volume)
{
    if (cue->info->flags & 0x200)
    {
        cue->occlusionVolume = 1.0f;
        return;
    }
    float scaled = 0.0f;
    if (cue->info->filterScale * level > 0.0f)
        scaled = cue->info->filterScale * level;
    if (scaled >= 1.0f)
        scaled = 1.0f;
    cue->filterLevel = scaled;
    cue->occlusionVolume = volume;
}

// 0x82202E30. A quarter of how far the distance volume is below 1.
float AudioCueInstance_GetDistanceFilterLevel(const AudioCueInstance_c* cue)
{
    const float volume = std::clamp(cue->distanceVolume, 0.0f, 1.0f);
    return (1.0f - volume) * 0.25f;
}

// 0x82202E98. The higher of the filter level and the distance's, at least the low-pass level while filtering.
void R1_Audio_AudioCueInstance_c_ApplyFilter(AudioCueInstance_c* cue)
{
    float level = cue->filterLevel;
    if (level <= AudioCueInstance_GetDistanceFilterLevel(cue))
        level = AudioCueInstance_GetDistanceFilterLevel(cue);
    if (cue->volumeVoice == -1)
        return;
    if (cue->usesLowPass && !(level > LowPassLevel(cue->info)))
        level = LowPassLevel(cue->info);
    R1_Audio_AudioSubmixVoiceManager_c_SetVariableFilter(cue->voiceManager, cue->volumeVoice, level, true);
}

// 0x82235260
void AudioSystem_GetCueEffects(AudioSystem_c* system,
                                                                 std::vector<AudioCueInstance_c_Effect*>* out)
{
    if (system->getCueEffects)
        system->getCueEffects(out);
}

// 0x82205708. Sets each effect value the game hands over, then frees it. The Xbox warns on a null entry
// and an unknown value source.
void R1_Audio_AudioCueInstance_c_UpdateSecondaryDSPEffect(AudioCueInstance_c* cue)
{
    std::vector<AudioCueInstance_c_Effect*> effects;
    AudioSystem_c* system = AudioSystem_GetInstance();
    AudioSystem_GetCueEffects(system, &effects);
    for (auto it = effects.begin(); it != effects.end();)
    {
        if (AudioCueInstance_c_Effect* effect = *it)
        {
            float value = 0.0f;
            if (effect->valueSource == 0)
                value = effect->constantValue;
            else if (effect->valueSource == 1)
                value = system->GlobalVariableGetValue(effect->variableName.c_str());
            else if (effect->valueSource == 2)
                R1_Audio_AudioCueInstance_c_GetSliderValue(cue, effect->variableName.c_str(), &value);
            R1_Audio_AudioSubmixVoiceManager_c_UpdateSubmixVoiceEffect(cue->voiceManager, cue->volumeVoice, effect->effectIndex,
                                                                       effect->parameter, value);
            effect->~AudioCueInstance_c_Effect();
            AudioSpecialEffect_dtor(effect);
        }
        it = effects.erase(it);
    }
}

// 0x8220D520. Stores the value, and gives it to XACT when it moved by more than 0.005.
// The Xbox warns when XACT refuses.
bool R1_Audio_AudioCueInstance_c_SetSliderValue(AudioCueInstance_c* cue, const char* name, float value)
{
    const auto it = cue->sliders.find(name);
    if (it == cue->sliders.end())
        return false;
    it->second = value;
    if (!cue->xactCue)
        return true;
    const uint16_t index = cue->xactCue->GetVariableIndex(name);
    if (index == 0xFFFF)
        return false;
    float current;
    if (cue->xactCue->GetVariable(index, &current) < 0)
        return false;
    if (std::fabs(current - value) > 0.005f && cue->xactCue->SetVariable(index, value) < 0)
        return false;
    return true;
}

// 0x82221E10. Updates the voice and the markers, then moves the cue on; false once it is done with.
// The Xbox warns on an unknown state and on wavebanks that never load.
bool R1_Audio_AudioCueInstance_c_Tick(AudioCueInstance_c* cue, float frameTime)
{
    AudioCueInfo_c* info = cue->info;
    AudioCueInfo_MarkWavebanksUsed(info);
    if (!(cue->playFlags & kCueRangeStopped) && cue->volumeVoice != -1)
    {
        if (cue->usesDistanceVolume)
            R1_Audio_AudioCueInstance_c_UpdateDistanceVolume(cue);
        if (cue->volume != cue->lastVolume || cue->distanceVolume != cue->lastDistanceVolume)
        {
            R1_Audio_AudioSubmixVoiceManager_c_SetSubmixVoiceVolume(cue->voiceManager, cue->volumeVoice, cue->distanceVolume * cue->volume);
            cue->lastVolume = cue->volume;
            cue->lastDistanceVolume = cue->distanceVolume;
        }
        if (cue->secondaryEffectChain != -1)
            R1_Audio_AudioCueInstance_c_UpdateSecondaryDSPEffect(cue);
        R1_Audio_AudioCueInstance_c_ApplyFilter(cue);
    }
    cue->tag = -1;
    for (AudioCueMarker_c* marker : cue->markers)
        AudioCueMarker_CountDown(marker);

    switch (cue->state)
    {
    case kStateNotPlaying:
        return false;
    case kStateWaiting:
    case kStateDeferred:
    {
        cue->waitedTime += frameTime;
        if (!AudioCueInfo_AreWavebanksReady(info))
        {
            if (!AudioSystem_GetInstance()->loadsWavebanksOnDemand)
                return false;
            AudioCueInfo_RequestWavebanks(info);
            return true;
        }
        if (cue->playFlags & kCueRangeStopped)
            return true;
        if (!R1_Audio_AudioCueInstance_c_Prepare(cue))
            return false;
        if (cue->state == kStatePreparing)
        {
            if (cue->playFlags & kCuePlayAsked)
                R1_Audio_AudioCueInstance_c_PlayPrepared(cue);
            if (const uint16_t pauses = cue->pauseCount)
            {
                cue->pauseCount = 0;
                R1_Audio_AudioCueInstance_c_Pause(cue, true);
                cue->pauseCount = pauses;
            }
        }
        return true;
    }
    case kStatePreparing:
        return true;
    case kStatePrepared:
        cue->waitedTime += frameTime;
        if ((cue->playFlags & kCuePlayAsked) && !(cue->playFlags & kCuePlaying))
            R1_Audio_AudioCueInstance_c_PlayPrepared(cue);
        return true;
    case kStatePlaying:
    case kStateStopping:
        if (cue->playFlags & kCueRangeStopped)
            return true;
        if (cue->duckIds && (info->flags & 0x80))
        {
            for (size_t i = 0; i < info->ducks.size(); ++i)
                AudioCategoryManager_SetDuckTarget(
                    AudioCategoryManager_GetInstance(), cue->duckIds[i],
                    -((1.0f - info->ducks[i].targetVolume) * cue->distanceVolume * cue->volume - 1.0f));
        }
        if (cue->hasLeftStopVariation)
        {
            if (R1_Audio_AudioCueInstance_c_InteractiveStateIsStop(cue) && (info->flags & 0x100))
                R1_Audio_AudioCueInstance_c_Stop(cue, false);
        }
        else if (!R1_Audio_AudioCueInstance_c_InteractiveStateIsStop(cue))
        {
            cue->hasLeftStopVariation = 1;
        }
        if (cue->hasPitchSlider == 1)
            R1_Audio_AudioCueInstance_c_SetSliderValue(cue, kPitchSlider, cue->dopplerPitch + cue->pitchOffset);
        return true;
    default: // kStateDestroying is done with
        return false;
    }
}

// 0x82223910. Stops a cue past its distance, for good or for a while; true while it is stopped by range.
bool R1_Audio_AudioCueInstance_c_DistanceCull(AudioCueInstance_c* cue, float scalar, float distance)
{
    if (cue->playFlags & kCueStopped)
        return false;
    AudioCueInfo_c* info = cue->info;
    if (distance > info->maxDistance / scalar)
    {
        if ((info->flags & 1) || (info->flags & 0x44))
        {
            if (info->flags & 0xC)
                return false;
            if (!(cue->playFlags & kCueRangeStopped))
                R1_Audio_AudioCueInstance_c_StopTemporarily(cue);
        }
        else
        {
            R1_Audio_AudioCueInstance_c_Stop(cue, true);
        }
        return true;
    }
    if (cue->playFlags & kCueRangeStopped)
        R1_Audio_AudioCueInstance_c_Restart(cue);
    return (cue->playFlags & kCueRangeStopped) != 0;
}

// 0x82239E98
void R1_Audio_AudioCueInstance_c_UpdateDistanceVolume(AudioCueInstance_c* cue)
{
    cue->distanceVolume = cue->state == kStateDestroying
                     ? 0.0f // flt_820B2650
                     : cue->occlusionVolume * R1_Audio_EvaluateDistanceCurve(cue->info, cue->distance);
}

// 0x8225A598. Plays the cue once it is prepared, has waited out its delay and has a volume voice;
// until then it only asks. Returns the handle, or 0 when it can't play. The Xbox warns on each failure.
void* R1_Audio_AudioCueInstance_c_PlayPrepared(AudioCueInstance_c* cue)
{
    if ((cue->playFlags & kCueStopped) || (cue->playFlags & kCueRangeStopped))
        return nullptr;
    cue->playFlags |= kCuePlayAsked;
    if (cue->state == kStateWaiting || cue->state == kStateDeferred || cue->waitedTime < cue->playDelay ||
        cue->volumeVoice == -1 || (cue->playFlags & kCuePlaying))
        return cue->handle;

    void* handle = nullptr;
    if (cue->xactCue)
    {
        const int32_t result = cue->xactCue->Play();
        if (result < 0)
        {
            cue->playFlags |= kCuePlayFailed;
            if (result == kXactInstanceLimit && (cue->info->flags & 1))
            {
                handle = cue->handle;
                cue->playFlags |= kCuePlaying;
            }
            else
            {
                cue->state = kStateDestroying;
                cue->playFlags |= kCueStopped;
            }
        }
        else
        {
            handle = cue->handle;
            cue->state = kStatePlaying;
            cue->playFlags |= kCuePlaying;
        }
    }
    else
    {
        cue->state = kStateDestroying;
        cue->playFlags |= kCueStopped;
    }
    cue->hasLeftStopVariation = !R1_Audio_AudioCueInstance_c_InteractiveStateIsStop(cue);
    return handle;
}

// 0x8225D900. The Xbox warns when XACT refuses and when XACT had destroyed the cue unasked.
void R1_Audio_AudioCueInstance_c_DestroyXactCue(AudioCueInstance_c* cue)
{
    if (cue->xactCue)
    {
        AudioSystem_c* system = AudioSystem_GetInstance();
        const XactNotificationDesc desc = CueDestroyedDesc(cue->xactCue, cue);
        system->xactEngine->UnRegisterNotification(&desc);
        AudioSystem_UnregisterXactCue(system, cue->xactCue, cue);
        if (cue->xactCue)
            cue->xactCue->Destroy();
    }
    cue->xactCue = nullptr;
}

// 0x82263810. Makes the cue's volume voice, sending to the voice given; model 0 sends no reverb, 1 and 2
// send to the listener's reverb, others warn on the Xbox and send nowhere.
void R1_Audio_AudioCueInstance_c_InitConnectionModel(AudioCueInstance_c* cue, uint32_t model, int32_t voice,
                                                     int32_t chain, int32_t listener, uint32_t reverb)
{
    int32_t ids[1] = {0};
    int32_t count = 0;
    int32_t owner = -1;
    uint32_t send = 0;
    if (model < 3)
    {
        if (model != 0)
        {
            owner = listener;
            send = reverb;
        }
        count = 1;
        ids[0] = voice;
    }
    R1_Audio_AudioCueInstance_c_ClearConnections(cue);
    if (cue->skipsSecondaryEffects)
        chain = -1;
    cue->secondaryEffectChain = chain;
    AudioSubmixVoiceManager_c* manager = cue->voiceManager;
    cue->volumeVoice = R1_Audio_AudioSubmixVoiceManager_c_CreateSubmixVoice(
        manager, ids, ids + count, owner, send, static_cast<int32_t>(cue->info->channelCount), 0, chain, manager->volumeVoiceSends,
        manager->volumeVoiceLevels, &manager->noSpecialEffect);
    R1_Audio_AudioSubmixVoiceManager_c_AddSubmixVoiceRef(manager, cue->volumeVoice);
    if (cue->volumeVoice != -1)
        R1_Audio_AudioSubmixVoiceManager_c_SetSubmixVoiceReverbVolume(manager, cue->volumeVoice, cue->sendsReverb ? 1.0f : 0.0f);
    R1_Audio_AudioSubmixVoiceManager_c_SetVariableFilterEnabled(manager, cue->volumeVoice, true);
    if (cue->voiceFilter.isFading)
    {
        // Picks the filter's fade up where the previous voice left it.
        R1_Audio_AudioSubmixVoiceManager_c_SetVariableFilter(manager, cue->volumeVoice, cue->voiceFilter.filterLevel, false);
        R1_Audio_AudioSubmixVoiceManager_c_SetVariableFilter(manager, cue->volumeVoice,
                                                             cue->voiceFilter.fadeStart + cue->voiceFilter.fadeChange, true);
    }
    else
    {
        R1_Audio_AudioCueInstance_c_EnableLowPassFiltering(cue, cue->usesLowPass);
    }
    if (cue->xactCue)
        R1_Audio_AudioCueInstance_c_ConnectToSubmixVoice(cue);
}

// 0x82263AB0. Sends the XACT cue's channels to the volume voice at the cue's volume.
void R1_Audio_AudioCueInstance_c_ConnectToSubmixVoice(AudioCueInstance_c* cue)
{
    if (cue->volumeVoice == -1)
        return;
    R1_Audio_AudioSubmixVoiceManager_c_SetSubmixVoiceVolume(cue->voiceManager, cue->volumeVoice, cue->distanceVolume * cue->volume);
    AudioSubmixVoiceManager_UpdateSubmixVoice(cue->voiceManager, cue->volumeVoice);
    const int32_t ids[] = {cue->volumeVoice};
    if (cue->xactCue)
        R1_Audio_AudioSubmixVoiceManager_c_ConnectCue(cue->voiceManager, cue->xactCue, ids, ids + 1, -1, 0,
                                                      static_cast<int32_t>(cue->info->channelCount), cue->volume);
}

// 0x82263C98. Keeps the volume voice's filter state, then lets the voice go.
void R1_Audio_AudioCueInstance_c_ClearConnections(AudioCueInstance_c* cue)
{
    if (cue->volumeVoice != -1)
    {
        R1_Audio_AudioSubmixVoiceManager_c_GetVariableFilterProperties(cue->voiceManager, cue->volumeVoice, &cue->voiceFilter);
        R1_Audio_AudioSubmixVoiceManager_c_ReleaseSubmixVoice(cue->voiceManager, cue->volumeVoice);
        cue->volumeVoice = -1;
    }
    cue->mainVoice = -1;
}

// 0x82B5A140. Silent while the cue's reverb send is off.
void AudioCueInstance_SetReverbVolume(AudioCueInstance_c* cue,
                                                                                float volume)
{
    if (cue->volumeVoice != -1)
        R1_Audio_AudioSubmixVoiceManager_c_SetSubmixVoiceReverbVolume(cue->voiceManager, cue->volumeVoice,
                                                                      cue->sendsReverb ? volume : 0.0f);
}

// 0x821CCC10. A volume voice (0x6A8 bytes on the Xbox); -1 when Create fails, which the Xbox warns on.
int32_t R1_Audio_AudioSubmixVoiceManager_c_CreateSubmixVoice(AudioSubmixVoiceManager_c* manager, const int32_t* ids,
                                                             const int32_t* idsEnd, int32_t listener, uint32_t reverb,
                                                             int32_t channels, uint8_t stage, int32_t chain,
                                                             const int32_t* sends, const int32_t* levels,
                                                             const AudioSpecialEffectDesc* effect)
{
    return AddSubmixVoice<AudioSubmixVoiceVolume_c>(manager, ids, idsEnd, listener, reverb, channels, stage, chain,
                                                    sends, levels, effect);
}

// 0x82B5BE00. The same with a multi voice (0x68C bytes on the Xbox).
int32_t R1_Audio_AudioSubmixVoiceManager_c_CreateMultiVoice(AudioSubmixVoiceManager_c* manager, const int32_t* ids,
                                                               const int32_t* idsEnd, int32_t listener,
                                                               uint32_t reverb, int32_t channels, uint8_t stage,
                                                               int32_t chain, const int32_t* sends,
                                                               const int32_t* levels, const AudioSpecialEffectDesc* effect)
{
    return AddSubmixVoice<AudioSubmixVoiceMulti_c>(manager, ids, idsEnd, listener, reverb, channels, stage, chain,
                                                   sends, levels, effect);
}

// 0x82252C48. The voices the ids name (-2 is the master voice, given as null), then the reverb voice: the listener's
// own with listenerReverbOnly set, otherwise the reverb preset's. The Xbox warns on unknown ids and null voices.
void R1_Audio_AudioSubmixVoiceManager_c_FindConnectVoices(AudioSubmixVoiceManager_c* manager, const int32_t* ids,
                                                          const int32_t* idsEnd, int32_t listener, uint32_t reverb,
                                                          std::vector<AudioSubmixVoice_c*>* out)
{
    out->reserve(static_cast<size_t>(idsEnd - ids) + 1);
    for (; ids != idsEnd; ++ids)
    {
        if (*ids == kMasterVoice)
        {
            out->push_back(nullptr);
            continue;
        }
        AudioSubmixVoice_c* voice = nullptr;
        if (const auto it = manager->voices.find(*ids); it != manager->voices.end())
            voice = it->second;
        else if (const auto cluster = manager->clusters.find(*ids); cluster != manager->clusters.end())
            voice = cluster->second;
        else
            continue;
        if (voice)
            out->push_back(voice);
    }

    AudioSubmixVoice_c* reverbVoice = nullptr;
    if (AudioSystem_UsesListenerReverbOnly(manager->system))
    {
        if (listener == -1)
            return;
        reverbVoice = AudioDSPManager_GetListenerReverbVoice(manager->workspace->dspManager, listener);
    }
    else
    {
        if (reverb < 2)
            return;
        reverbVoice = R1_Audio_AudioDSPManager_c_GetReverbVoicePtrEx(manager->workspace->dspManager, static_cast<int32_t>(reverb));
    }
    if (reverbVoice)
        out->push_back(reverbVoice);
}

// 0x82252E18. Points the XACT cue's output at up to three voices, every channel at the volume. A cue that
// is stopping or stopped is left; others are paused around the change. The Xbox warns on each failure.
bool R1_Audio_AudioSubmixVoiceManager_c_ConnectCue(AudioSubmixVoiceManager_c* manager, IXACTCue* cue,
                                                   const int32_t* ids, const int32_t* idsEnd, int32_t listener,
                                                   uint32_t reverb, int32_t channels, float volume)
{
    if (!cue)
        return false;
    std::vector<AudioSubmixVoice_c*> voices;
    R1_Audio_AudioSubmixVoiceManager_c_FindConnectVoices(manager, ids, idsEnd, listener, reverb, &voices);
    if (voices.empty() || voices.size() > 3)
        return false;

    XAudioChannelMapEntry entries[6];
    for (int32_t i = 0; i < channels; ++i)
    {
        entries[i].inputChannel = static_cast<uint8_t>(i);
        entries[i].outputChannel = static_cast<uint8_t>(i);
        entries[i].volume = volume;
    }
    XAudioChannelMap map;
    map.count = static_cast<uint8_t>(channels);
    map.entries = entries;
    XAudioVoiceOutputEntry outputs[3];
    for (size_t i = 0; i < voices.size(); ++i)
        outputs[i] = {voices[i]->xaudioVoice, &map}; // AudioSubmixVoice_GetXAudioVoice
    XAudioVoiceOutput output;
    output.count = static_cast<uint8_t>(voices.size());
    output.entries = outputs;

    uint32_t state = 0x20;
    cue->GetState(&state);
    if ((state & kXactCueStopped) || (state & kXactCueStopping))
        return false;
    const bool paused = (state & kXactCuePaused) != 0;
    cue->Pause(true);
    const bool connected = cue->SetOutputVoices(&output) >= 0;
    if (!paused)
        cue->Pause(false);
    return connected;
}

// 0x82203040. The Xbox warns on a null entry.
AudioSubmixVoice_c* R1_Audio_AudioSubmixVoiceManager_c_FindSubmixVoice(AudioSubmixVoiceManager_c* manager,
                                                                       int32_t voice)
{
    const auto it = manager->voices.find(voice);
    return it != manager->voices.end() ? it->second : nullptr;
}

// 0x82203100. The Xbox warns on a null entry.
AudioCluster_c* R1_Audio_AudioSubmixVoiceManager_c_FindCluster(AudioSubmixVoiceManager_c* manager, int32_t cluster)
{
    const auto it = manager->clusters.find(cluster);
    return it != manager->clusters.end() ? it->second : nullptr;
}

// 0x82B60B90
bool AudioSubmixVoiceManager_HasVoice(AudioSubmixVoiceManager_c* manager, int32_t voice)
{
    return FindVoiceOrCluster(manager, voice) != nullptr;
}

// 0x821C0568. The Xbox warns on an unknown id.
void R1_Audio_AudioSubmixVoiceManager_c_AddSubmixVoiceRef(AudioSubmixVoiceManager_c* manager, int32_t voice)
{
    if (AudioSubmixVoice_c* found = FindVoiceOrCluster(manager, voice))
        R1_Audio_AudioSubmixVoice_c_AddRef(found);
}

// 0x82264268. The Xbox warns on an unknown id.
void R1_Audio_AudioSubmixVoiceManager_c_ReleaseSubmixVoice(AudioSubmixVoiceManager_c* manager, int32_t voice)
{
    if (AudioSubmixVoice_c* found = FindVoiceOrCluster(manager, voice))
        R1_Audio_AudioSubmixVoice_c_Release(found);
}

// 0x82232ED0. The Xbox warns on an unknown id.
void R1_Audio_AudioSubmixVoiceManager_c_SetSubmixVoiceVolume(AudioSubmixVoiceManager_c* manager, int32_t voice,
                                                             float volume)
{
    if (AudioSubmixVoice_c* found = FindVoiceOrCluster(manager, voice))
        found->SetVolume(volume);
}

// 0x82263D98. The Xbox warns on an unknown id.
void R1_Audio_AudioSubmixVoiceManager_c_SetSubmixVoiceReverbVolume(AudioSubmixVoiceManager_c* manager, int32_t voice,
                                                                   float volume)
{
    if (AudioSubmixVoice_c* found = FindVoiceOrCluster(manager, voice))
        found->SetReverbVolume(volume);
}

// 0x82263B80
void AudioSubmixVoiceManager_UpdateSubmixVoice(AudioSubmixVoiceManager_c* manager, int32_t voice)
{
    if (AudioSubmixVoice_c* found = R1_Audio_AudioSubmixVoiceManager_c_FindSubmixVoice(manager, voice))
        found->Update(0.0f);
}

// 0x82263768. The Xbox warns on an unknown id.
void R1_Audio_AudioSubmixVoiceManager_c_SetVariableFilterEnabled(AudioSubmixVoiceManager_c* manager, int32_t voice,
                                                                 bool enable)
{
    if (AudioSubmixVoice_c* found = FindClusterOrVoice(manager, voice))
        R1_Audio_AudioSubmixVoice_c_SetVariableFilterEnabled(found, enable);
}

// 0x82202F88. The voice's unknown argument is whatever r4 held on the Xbox; the Xbox warns on an unknown id.
void R1_Audio_AudioSubmixVoiceManager_c_SetVariableFilter(AudioSubmixVoiceManager_c* manager, int32_t voice,
                                                          float value, bool fade)
{
    if (AudioSubmixVoice_c* found = FindClusterOrVoice(manager, voice))
        found->SetVariableFilter(value, 0, fade);
}

// 0x82202DC0. The Xbox warns on an unknown id.
void R1_Audio_AudioSubmixVoiceManager_c_GetVariableFilterProperties(AudioSubmixVoiceManager_c* manager,
                                                                    int32_t voice, AudioFilterState* out)
{
    if (AudioSubmixVoice_c* found = FindClusterOrVoice(manager, voice))
        found->GetFilterState(out);
}

// 0x82202378. Points the voice at the listener.
void AudioSubmixVoice_SetListener(AudioSubmixVoiceManager_c* manager, int32_t voice, int32_t listener)
{
    if (AudioSubmixVoice_c* found = R1_Audio_AudioSubmixVoiceManager_c_FindSubmixVoice(manager, voice))
        found->SetListener(listener);
}

// 0x82B60AF8. The Xbox warns on an unknown id.
void R1_Audio_AudioSubmixVoiceManager_c_UpdateSubmixVoiceEffect(AudioSubmixVoiceManager_c* manager, int32_t voice,
                                                                uint32_t effect, int32_t param, float value)
{
    if (AudioSubmixVoice_c* found = FindVoiceOrCluster(manager, voice))
        R1_Audio_AudioDSPManager_c_UpdateEffect(manager->workspace->dspManager, effect, param, value,
                                                AudioSubmixVoice_GetXAudioVoice(found), false);
}

// 0x82B60BE8. The Xbox warns on an unknown id.
void R1_Audio_AudioSubmixVoiceManager_c_SetSubmixLoudness(AudioSubmixVoiceManager_c* manager, int32_t voice,
                                                          float radius)
{
    if (AudioSubmixVoice_c* found = FindClusterOrVoice(manager, voice))
        AudioSubmixVoice_SetFadeInDistance(found, radius);
}

// 0x82B5FB28. The reverb voice on the preset, or a free one moved to it. The Xbox warns on null entries
// and when there is no voice to give.
AudioSubmixVoiceReverb_c* R1_Audio_AudioDSPManager_c_GetReverbVoicePtrEx(AudioDSPManager_c* manager, int32_t reverb)
{
    AudioSubmixVoiceReverb_c* free = nullptr;
    for (AudioSubmixVoiceReverb_c* voice : manager->reverbVoices)
    {
        if (!voice)
            continue;
        if (voice->GetReverb() == reverb)
            return voice;
        if (!free && !AudioSubmixVoice_GetRefCount(voice))
            free = voice;
    }
    if (free)
        free->SetReverb(reverb);
    return free;
}

// 0x82264840
int32_t AudioListenerManager_GetReverbOwner(AudioListenerManager_c* manager, int32_t listener)
{
    const AudioListener* found = AudioListenerManager_FindListener(manager, listener);
    return found ? found->reverbOwner : -1; // Objective_GetPoints
}

// 0x82B50388
int32_t AudioListenerManager_GetReverb(AudioListenerManager_c* manager, int32_t listener)
{
    const AudioListener* found = AudioListenerManager_FindListener(manager, listener);
    return found ? AudioListener_GetReverb(found) : 0;
}

// 0x82B502D0
float AudioListenerManager_GetReverbLevel(AudioListenerManager_c* manager, int32_t listener)
{
    const AudioListener* found = AudioListenerManager_FindListener(manager, listener);
    return found ? AudioListener_GetReverbLevel(found) : 0.0f;
}
