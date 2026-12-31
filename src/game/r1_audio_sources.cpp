#include "game/r1_audio_sources.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>

#include "game/audio_main.h"
#include "game/entity.h"
#include "game/level_shapes.h"
#include "libraries/xaudio.h"

uint8_t g_printsSoundSources3d = 0; // 0x82DC13A4
uint8_t g_drawsSoundSources3d = 0;  // 0x82DC13A5
uint8_t g_drawsAudioPaths = 0;      // 0x82DC13A7

namespace
{
constexpr uint32_t kNoWorkspace = 0xFFFFFFFF;
constexpr uint32_t kX3DAudioCalculateDoppler = 0x20; // X3DAUDIO_CALCULATE_DOPPLER
constexpr float kDebugTextScale = 0.6f;               // flt_82D851CC

// The shapes the debug shape callback draws (AudioDebugShape::kind).
constexpr int32_t kShapeBall = 0;
constexpr int32_t kShapeLine = 1;
constexpr int32_t kShapeMarker = 2;
constexpr int32_t kShapeCone = 3;

// What CreateSound hands the system for a cue louder than its loudSoundThreshold; 24 bytes on the Xbox.
struct AudioLoudSoundRecord
{
    uint32_t frame;     // 0x00, the frame
    uint32_t tickCount; // 0x04, the tick count
    float position[3];  // 0x08, the position
    uint32_t loudness;  // 0x14, the loudness factor
};

// 0x82206D48. The distance between two points.
float Distance(const float* a, const float* b)
{
    const float x = a[0] - b[0];
    const float y = a[1] - b[1];
    const float z = a[2] - b[2];
    return std::sqrt(x * x + y * y + z * z);
}

// 0x822335A0 (Vector3_DistanceSq)
float DistanceSq(const float* a, const float* b)
{
    const float x = a[0] - b[0];
    const float y = a[1] - b[1];
    const float z = a[2] - b[2];
    return x * x + y * y + z * z;
}

// 0x82207028 (Vector3_Dot)
float Dot(const float* a, const float* b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

// 0x82223AD8 (Vector3_Copy)
void Copy3(float* out, const float* in)
{
    out[0] = in[0];
    out[1] = in[1];
    out[2] = in[2];
}

// 0x82239E58 (Vector3_IsNearZero)
bool IsNearZero(const float* v)
{
    return v[2] * v[2] + (v[0] * v[0] + v[1] * v[1]) < 9.9999994e-11f;
}

// 0x8223A280 (Vector3_NearlyEqual). Each component within epsilon, as Float_NearlyEqual (0x8223A310) checks them.
bool NearlyEqual(const float* a, const float* b, float epsilon)
{
    return std::fabs(a[0] - b[0]) <= epsilon && std::fabs(a[1] - b[1]) <= epsilon &&
           std::fabs(a[2] - b[2]) <= epsilon;
}

void SetColour(uint8_t* colour, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    colour[0] = r;
    colour[1] = g;
    colour[2] = b;
    colour[3] = a;
}

// A sphere or marker at the position, through the system's shape callback.
void DrawSphere(AudioSystem_c* system, const float* position, float radius, int32_t kind, uint8_t r, uint8_t g,
                uint8_t b, uint8_t a)
{
    AudioDebugShape shape = {};
    SetColour(shape.colour, r, g, b, a);
    Copy3(shape.position, position);
    shape.radius = radius;
    shape.kind = kind;
    AudioSystem_DrawDebugShape(system, &shape);
}

void DrawLine(AudioSystem_c* system, const float* from, const float* to, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    AudioDebugShape shape = {};
    SetColour(shape.colour, r, g, b, a);
    Copy3(shape.position, from);
    Copy3(shape.direction, to);
    shape.kind = kShapeLine;
    AudioSystem_DrawDebugShape(system, &shape);
}

void DrawDebugText(AudioSystem_c* system, const float* position, const char* text)
{
    AudioDebugText out = {};
    out.scale = kDebugTextScale;
    SetColour(out.colour, 0, 0xFF, 0, 0xFF);
    Copy3(out.position, position);
    out.text = text;
    AudioSystem_DrawWorldText(system, &out);
}

AudioCueInfo_c* CueInfo(const AudioCueInstance_c* cue)
{
    return cue->info;
}
} // namespace

// 0x82B5A1A0
const std::string* R1_Audio_AudioCueInstance_c_GetCueName(const AudioCueInstance_c* cue)
{
    return AudioCueInfo_GetName(CueInfo(cue));
}

// 0x82B5A1B0
uint32_t R1_Audio_AudioCueInstance_c_GetLoudnessFactor(const AudioCueInstance_c* cue)
{
    return AudioCueInfo_GetLoudness(CueInfo(cue));
}

// 0x82B5A1B8
uint32_t R1_Audio_AudioCueInstance_c_GetPriority(const AudioCueInstance_c* cue)
{
    return CueInfo(cue)->priority;
}

// 0x82B5A210
bool R1_Audio_AudioCueInstance_c_HasTag(const AudioCueInstance_c* cue, int32_t tag)
{
    return cue->tag == tag;
}

// 0x82B5A230
void R1_Audio_AudioCueInstance_c_ClearTag(AudioCueInstance_c* cue)
{
    cue->tag = -1;
}

// 0x82B5A3E0. The cue's culling, loudness and channel spheres around the position.
void AudioCueInstance_DebugDraw(AudioCueInstance_c* cue, const float* position)
{
    AudioSystem_c* system = AudioSystem_GetInstance();
    const AudioCueInfo_c* info = CueInfo(cue);
    const float scale = system->distanceScalar * AudioWorkspace_GetDistanceScalar(cue->workspace);
    AudioDebugShape shape = {};
    Copy3(shape.position, position);
    shape.kind = kShapeBall;
    if (system->usesCueDistances)
    {
        SetColour(shape.colour, 0, 0x80, 0, 0x40);
        shape.radius = system->distanceScalar * (AudioCueInfo_GetMinDistance(info) * AudioWorkspace_GetDistanceScalar(cue->workspace));
        AudioSystem_DrawDebugShape(AudioSystem_GetInstance(), &shape);
        SetColour(shape.colour, 0, 0xFF, 0, 0x40);
        shape.radius = system->distanceScalar * (AudioCueInfo_GetMaxDistance(info) * AudioWorkspace_GetDistanceScalar(cue->workspace));
    }
    else
    {
        SetColour(shape.colour, 0, 0xFF, 0, 0x40);
        shape.radius = scale;
    }
    AudioSystem_DrawDebugShape(AudioSystem_GetInstance(), &shape);

    if (static_cast<int32_t>(AudioCueInfo_GetLoudness(info)) > 0)
    {
        const float radius = AudioSystem_LoudnessToRadius(AudioSystem_GetInstance(), AudioCueInfo_GetLoudness(info));
        shape.radius = system->distanceScalar * (radius * AudioWorkspace_GetDistanceScalar(cue->workspace));
        SetColour(shape.colour, 0xFF, 0xFF, 0xFF, 0xFF);
        AudioSystem_DrawDebugShape(AudioSystem_GetInstance(), &shape);
    }
    if (static_cast<int32_t>(AudioCueInfo_GetConeLoudness(info)) <= 0)
        return;
    shape.radius = scale;
    SetColour(shape.colour, 0xFF, 0xFF, 0xFF, 0xFF);
    const float* angles;
    switch (info->channelCount)
    {
    case 1:
        angles = &system->channelAzimuths[0];
        break;
    case 2:
        angles = AudioSystem_GetStereoAzimuths(system);
        break;
    case 4:
        angles = AudioSystem_GetQuadAzimuths(system);
        break;
    case 6:
        angles = AudioSystem_GetSurroundAzimuths(system);
        break;
    default:
        return;
    }
    // One marker a channel, out along its speaker angle; the marker keeps the cue's culling scale.
    for (uint32_t i = 0; i < info->channelCount; ++i)
    {
        Copy3(shape.position, position);
        const float spread = AudioSystem_LoudnessToRadius(AudioSystem_GetInstance(), AudioCueInfo_GetConeLoudness(info));
        shape.position[0] = spread * Math_PolynomialSin(angles[i]) + shape.position[0];
        shape.position[2] = AudioSystem_LoudnessToRadius(AudioSystem_GetInstance(), AudioCueInfo_GetConeLoudness(info)) *
                             Math_PolynomialCos(angles[i]) + shape.position[2];
        AudioSystem_DrawDebugShape(AudioSystem_GetInstance(), &shape);
    }
}

// 0x82B49D30. A missing cue falls back to the system's missing sound cue (missingCue) when it has one.
// The Xbox warns either way.
AudioCueInfo_c* R1_Audio_AudioSystem_c_GetCueInfo(AudioSystem_c* system, uint32_t cue)
{
    const auto it = system->cues->find(cue);
    if (it != system->cues->end())
        return it->second;
    if (system->missingCue == -1)
        return nullptr;
    const auto missing = system->cues->find(static_cast<uint32_t>(system->missingCue));
    return missing != system->cues->end() ? missing->second : nullptr;
}

// 0x82B4AF18
void AudioSystem_AddLoudSoundRecord(AudioSystem_c* system, const void* record)
{
    system->loudSoundRecords.push_back(const_cast<void*>(record));
}

// 0x82B49350
void AudioSystem_DrawWorldText(AudioSystem_c* system, const AudioDebugText* text)
{
    if (system->drawWorldText)
        system->drawWorldText(text);
}

// 0x82B493B0
void AudioSystem_DrawDebugShape(AudioSystem_c* system, const AudioDebugShape* shape)
{
    if (system->drawDebugShape)
        system->drawDebugShape(shape);
}

// 0x82B493D8. Without the callback the Xbox returns whatever f1 held; here 0.
float AudioSystem_LoudnessToRadius(AudioSystem_c* system, uint32_t loudness)
{
    if (system->loudnessToRadius)
        return system->loudnessToRadius(loudness);
    return 0.0f;
}

// 0x82B49410. Reverb 0 at level 1 without the callback or while listenerReverbOnly is set.
void AudioSystem_GetReverbAt(AudioSystem_c* system, const float* position, uint32_t workspace,
                                       uint32_t* reverb, float* level)
{
    if (system->getReverb && !system->listenerReverbOnly)
    {
        system->getReverb(position, workspace, reinterpret_cast<int32_t*>(reverb), level);
        return;
    }
    *reverb = 0;
    *level = 1.0f;
}

// 0x82206D00
bool AudioSystem_IsUnderwater(AudioSystem_c* system, const float* position)
{
    return system->isUnderwater && system->isUnderwater(position);
}

// 0x821F5430. The doppler factor as a pitch; 0 for factors of 0 and 1. The Xbox's log is the natural one.
float AudioSystem_DopplerToPitch(AudioSystem_c*, float doppler)
{
    if (doppler == 1.0f || doppler == 0.0f)
        return 0.0f;
    return static_cast<float>(std::log(doppler * 44100.0f * 0.000022675737f)) * 39.86314f;
}

// 0x82B4FF98. A workspace the manager doesn't have yet is made; the Xbox warns on workspace -1.
void R1_Audio_AudioWorkspaceManager_c_AddSound(AudioWorkspaceManager_c* manager, uint32_t workspace, int32_t source,
                                               void* handle)
{
    if (workspace == kNoWorkspace)
        return;
    AudioWorkspace_c* found = AudioWorkspaceManager_FindWorkspace(manager, workspace);
    if (!found)
        found = manager->CreateWorkspaceObject(workspace);
    if (found)
        R1_Audio_AudioWorkspace_c_AddSound(found, source, handle);
}

// 0x82B62880. The Xbox writes the sound even when R1_Audio_Alloc fails.
void R1_Audio_AudioWorkspace_c_AddSound(AudioWorkspace_c* workspace, int32_t source, void* handle)
{
    auto* sound = static_cast<AudioWorkspaceSound*>(R1_Audio_Alloc(sizeof(AudioWorkspaceSound)));
    if (!sound)
        R1_Audio_OutOfMemory(workspace->system, nullptr);
    sound->source = source;
    sound->handle = handle;
    workspace->sounds.push_back(sound);
    if (workspace->usesLowPass)
        R1_Audio_AudioSoundSourceManager_c_EnableLowPassFiltering(workspace->sourceManager, sound->source, sound->handle,
                                                                  workspace->usesLowPass != 0);
}

// 0x822640B8. The Xbox warns on workspace -1 and on an unknown one.
void R1_Audio_AudioWorkspaceManager_c_RemoveSound(AudioWorkspaceManager_c* manager, uint32_t workspace,
                                                  int32_t source, void* handle)
{
    if (workspace == kNoWorkspace)
        return;
    if (AudioWorkspace_c* found = AudioWorkspaceManager_FindWorkspace(manager, workspace))
        R1_Audio_AudioWorkspace_c_RemoveSound(found, source, handle);
}

// 0x82264120. Frees the first sound with the handle; the Xbox warns on null entries and when none matches.
void R1_Audio_AudioWorkspace_c_RemoveSound(AudioWorkspace_c* workspace, int32_t, void* handle)
{
    for (auto it = workspace->sounds.begin(); it != workspace->sounds.end(); ++it)
    {
        AudioWorkspaceSound* sound = *it;
        if (sound && sound->handle == handle)
        {
            AudioSpecialEffect_dtor(sound);
            workspace->sounds.erase(it);
            return;
        }
    }
}

// 0x82B5E8D0
AudioSoundSource_c::AudioSoundSource_c(AudioWorkspace_c* workspace)
    : audioSystem(AudioSystem_GetInstance()), workspace(workspace), listenerManager(workspace->listenerManager), voiceManager(workspace->voiceManager),
      workspaceId(workspace->id), volume(1.0f)
{
    metresPerUnit = AudioSystem_GetMetresPerUnit(AudioSystem_GetInstance());
    speedOfSound = AudioSystem_GetSpeedOfSound(AudioSystem_GetInstance());
    connectionModel = static_cast<uint32_t>(AudioSystem_GetConnectionModel(audioSystem));
    if (!AudioSystem_UsesReverb(audioSystem) && connectionModel)
        connectionModel = 0;
}

// 0x821BF870. The Xbox warns while cues or loud sources are left.
AudioSoundSource_c::~AudioSoundSource_c() = default;

// 0x82B5DC88. A new listener reconnects every cue.
void AudioSoundSource_c::SetListener(int32_t listener)
{
    if (listener == -1 || listener == listenerId)
    {
        listenerId = listener;
        return;
    }
    listenerId = listener;
    R1_Audio_AudioSoundSource_c_UpdateAllCuesToListener(this);
}

// 0x82223C60
bool AudioSoundSource_c::HasSounds()
{
    return !cues.empty() || !loudSources.empty();
}

// 0x82B5CB98
void AudioSoundSource_c::PrintCues()
{
    for (auto& entry : cues)
        R1_Audio_AudioCueInstance_c_PrintStatus(entry.second);
    for (auto& entry : loudSources)
        entry.second->PrintCues();
}

// 0x82B5DF48. The Xbox warns when neither it nor a loud source has the sound.
void AudioSoundSource_c::PauseSound(void* handle, bool pause)
{
    if (AudioCueInstance_c* cue = R1_Audio_AudioSoundSource_c_FindCueInstance(this, handle))
    {
        R1_Audio_AudioCueInstance_c_Pause(cue, pause);
        return;
    }
    if (AudioSoundSource_c* loud = R1_Audio_AudioSoundSource_c_FindLoudSoundSource(this, handle))
        loud->PauseSound(handle, pause);
}

// 0x82B5DFC8
bool AudioSoundSource_c::IsSoundPaused(void* handle)
{
    if (AudioCueInstance_c* cue = R1_Audio_AudioSoundSource_c_FindCueInstance(this, handle))
        return R1_Audio_AudioCueInstance_c_IsPaused(cue);
    if (AudioSoundSource_c* loud = R1_Audio_AudioSoundSource_c_FindLoudSoundSource(this, handle))
        return loud->IsSoundPaused(handle);
    return false;
}

// 0x82B5DDD0. The Xbox warns on a null cue and when neither it nor a loud source has the sound.
bool AudioSoundSource_c::StopSound(void* handle, bool immediate)
{
    const auto it = cues.find(handle);
    if (it == cues.end())
    {
        if (AudioSoundSource_c* loud = R1_Audio_AudioSoundSource_c_FindLoudSoundSource(this, handle))
            return loud->StopSound(handle, immediate);
        return false;
    }
    if (!it->second)
        return false;
    R1_Audio_AudioCueInstance_c_Stop(it->second, immediate);
    return true;
}

// 0x82B5CF10. The Xbox steps twice for each loud source, skipping every other one.
void AudioSoundSource_c::StopAllSounds(bool immediate)
{
    for (auto& entry : cues)
        if (entry.second)
            R1_Audio_AudioCueInstance_c_Stop(entry.second, immediate);
    for (auto it = loudSources.begin(); it != loudSources.end();)
    {
        if (it->second)
            it->second->StopAllSounds(immediate);
        ++it;
        ++it;
    }
}

// 0x82B5E0D8. The Xbox warns when neither it nor a loud source has the sound.
uint32_t AudioSoundSource_c::GetSoundPriority(void* handle)
{
    if (AudioCueInstance_c* cue = R1_Audio_AudioSoundSource_c_FindCueInstance(this, handle))
        return R1_Audio_AudioCueInstance_c_GetPriority(cue);
    if (AudioSoundSource_c* loud = R1_Audio_AudioSoundSource_c_FindLoudSoundSource(this, handle))
        return loud->GetSoundPriority(handle);
    return 0;
}

// 0x82B5ED40. The first cue sets the channels; the Xbox warns when a later one has others.
void* AudioSoundSource_c::CreateSound(uint32_t cue, uint16_t flags, float delay, int32_t angle, bool distance,
                                      bool* created)
{
    AudioCueInfo_c* info = R1_Audio_AudioSystem_c_GetCueInfo(audioSystem, cue);
    if (!info)
        return kNoSound;
    if (!channelCount)
        channelCount = static_cast<int32_t>(info->channelCount);
    return R1_Audio_AudioSoundSource_c_CreateSound(this, info, flags, delay, angle, distance, created);
}

// 0x82B5C620
void R1_Audio_AudioSoundSource_c_SetOwnHandle(AudioSoundSource_c* source, int32_t handle)
{
    source->id = handle;
}

// 0x82B5C6D8. The handle of its first cue with the id, else a loud source's. The Xbox warns on null entries.
void* R1_Audio_AudioSoundSource_c_GetSoundHandle(AudioSoundSource_c* source, uint32_t cue)
{
    void* handle = kNoSound;
    for (auto& entry : source->cues)
    {
        if (entry.second && entry.second->cueId == cue)
        {
            handle = entry.first;
            break;
        }
    }
    if (handle != kNoSound)
        return handle;
    for (auto it = source->loudSources.begin(); it != source->loudSources.end() && handle == kNoSound; ++it)
        if (it->second)
            handle = R1_Audio_AudioSoundSource_c_GetSoundHandle(it->second, cue);
    return handle;
}

// 0x82B5C888. Counts the active cues with the id; the loud sources' counts are not added on the Xbox.
int32_t R1_Audio_AudioSoundSource_c_GetPlayingSoundInstances(AudioSoundSource_c* source, uint32_t cue)
{
    int32_t count = 0;
    for (auto& entry : source->cues)
        if (entry.second && entry.second->cueId == cue && !R1_Audio_AudioCueInstance_c_IsInactive(entry.second))
            ++count;
    for (auto& entry : source->loudSources)
        if (entry.second)
            R1_Audio_AudioSoundSource_c_GetPlayingSoundInstances(entry.second, cue);
    return count;
}

// 0x82B5CA10. Counts the inactive cues with the id; the loud sources' counts are not added on the Xbox.
int32_t R1_Audio_AudioSoundSource_c_GetStoppingSoundInstances(AudioSoundSource_c* source, uint32_t cue)
{
    int32_t count = 0;
    for (auto& entry : source->cues)
        if (entry.second && entry.second->cueId == cue && R1_Audio_AudioCueInstance_c_IsInactive(entry.second))
            ++count;
    for (auto& entry : source->loudSources)
        if (entry.second)
            R1_Audio_AudioSoundSource_c_GetStoppingSoundInstances(entry.second, cue);
    return count;
}

// 0x82B5CD78. The Xbox never steps past the first cue, so with one it scales that cue's volume forever.
void R1_Audio_AudioSoundSource_c_UpdateAllSoundVolumes(AudioSoundSource_c* source)
{
    float volume = 1.0f;
    if (source->workspaceId != kNoWorkspace)
        volume = AudioWorkspaceManager_GetInstance()->GetVolume(source->workspaceId);
    for (auto it = source->cues.begin(); it != source->cues.end();)
    {
        if (AudioCueInstance_c* cue = it->second)
            AudioCueInstance_SetVolume(cue, source->volume * AudioCueInstance_GetVolume(cue) * volume);
    }
    for (auto& entry : source->loudSources)
        if (entry.second)
            R1_Audio_AudioSoundSource_c_UpdateAllSoundVolumes(entry.second);
}

// 0x82B5D088. The Xbox spins on a null cue: it warns without stepping on.
void R1_Audio_AudioSoundSource_c_PauseAllSounds(AudioSoundSource_c* source, bool pause)
{
    for (auto it = source->cues.begin(); it != source->cues.end();)
    {
        if (it->second)
        {
            R1_Audio_AudioCueInstance_c_Pause(it->second, pause);
            ++it;
        }
    }
    for (auto& entry : source->loudSources)
        if (entry.second)
            R1_Audio_AudioSoundSource_c_PauseAllSounds(entry.second, pause);
}

// 0x82B5D1F0
AudioSoundSource_c* R1_Audio_AudioSoundSource_c_FindLoudSoundSource(AudioSoundSource_c* source, void* handle)
{
    const auto it = source->loudSources.find(handle);
    return it != source->loudSources.end() ? it->second : nullptr;
}

// 0x822230C8
AudioCueInstance_c* R1_Audio_AudioSoundSource_c_FindCueInstance(AudioSoundSource_c* source, void* handle)
{
    const auto it = source->cues.find(handle);
    return it != source->cues.end() ? it->second : nullptr;
}

// 0x82B5D290. The cue's state is neither not playing (0) nor destroying (7).
bool AudioSoundSource_IsSoundPlaying(AudioSoundSource_c* source, void* handle)
{
    if (AudioCueInstance_c* cue = R1_Audio_AudioSoundSource_c_FindCueInstance(source, handle))
        return AudioCueInstance_IsPlaying(cue);
    if (AudioSoundSource_c* loud = R1_Audio_AudioSoundSource_c_FindLoudSoundSource(source, handle))
        return AudioSoundSource_IsSoundPlaying(loud, handle);
    return false;
}

// 0x82B5D8A0
bool R1_Audio_AudioSoundSource_c_HasLoudSoundSource(AudioSoundSource_c* source, void* handle)
{
    return source->loudSources.find(handle) != source->loudSources.end();
}

// 0x82B5D3D8. The Xbox warns on null cues.
void R1_Audio_AudioSoundSource_c_UpdateAllCuesToListener(AudioSoundSource_c* source)
{
    for (auto& entry : source->cues)
    {
        AudioCueInstance_c* cue = entry.second;
        if (!cue)
            continue;
        R1_Audio_AudioCueInstance_c_ClearConnections(cue);
        R1_Audio_AudioCueInstance_c_CreateMainSubmixVoice(cue, source->listenerId, source->effectChain, source->secondEffectChain);
    }
}

// 0x82B5D4A8. The Xbox warns on null entries.
void R1_Audio_AudioSoundSource_c_SetAllCuesReverbVolume(AudioSoundSource_c* source, float volume)
{
    for (auto& entry : source->cues)
        if (entry.second)
            AudioCueInstance_SetReverbVolume(entry.second, volume);
    for (auto& entry : source->loudSources)
        if (entry.second)
            R1_Audio_AudioSoundSource_c_SetAllCuesReverbVolume(entry.second, volume);
}

// 0x82B5D618. The Xbox warns when neither it nor a loud source has the sound.
float R1_Audio_AudioSoundSource_c_GetSliderValue(AudioSoundSource_c* source, void* handle, const char* name)
{
    if (AudioCueInstance_c* cue = R1_Audio_AudioSoundSource_c_FindCueInstance(source, handle))
        return R1_Audio_AudioCueInstance_c_GetSliderValueFloat(cue, name);
    if (AudioSoundSource_c* loud = R1_Audio_AudioSoundSource_c_FindLoudSoundSource(source, handle))
        return R1_Audio_AudioSoundSource_c_GetSliderValue(loud, handle, name);
    return 0.0f;
}

// 0x82B5D6A8
float R1_Audio_AudioSoundSource_c_GetSoundDuration(AudioSoundSource_c* source, void* handle)
{
    if (AudioCueInstance_c* cue = R1_Audio_AudioSoundSource_c_FindCueInstance(source, handle))
        return R1_Audio_AudioCueInstance_c_GetDuration(cue);
    if (AudioSoundSource_c* loud = R1_Audio_AudioSoundSource_c_FindLoudSoundSource(source, handle))
        return R1_Audio_AudioSoundSource_c_GetSoundDuration(loud, handle);
    return 0.0f;
}

// 0x82B5D728. Its first cue, or a loud source's, from the soundbank with the cue's name.
AudioCueInstance_c* AudioSoundSource_FindSoundbankCue(AudioSoundSource_c* source,
                                                                            uint32_t soundbank,
                                                                            const std::string& name)
{
    for (auto& entry : source->cues)
    {
        AudioCueInstance_c* cue = entry.second;
        if (AudioCueInstance_GetSoundbankId(cue) == soundbank && *AudioCueInstance_GetSoundbankCueName(cue) == name)
            return cue;
    }
    for (auto& entry : source->loudSources)
        if (AudioCueInstance_c* found = AudioSoundSource_FindSoundbankCue(entry.second,
                                                                                              soundbank, name))
            return found;
    return nullptr;
}

// 0x82B5D910. Stops every cue with the tag, else asks the loud sources until one did. The Xbox warns on nulls.
bool R1_Audio_AudioSoundSource_c_StopSoundWithTag(AudioSoundSource_c* source, int32_t tag, bool immediate)
{
    bool stopped = false;
    for (auto& entry : source->cues)
    {
        if (entry.second && R1_Audio_AudioCueInstance_c_HasTag(entry.second, tag))
        {
            R1_Audio_AudioCueInstance_c_Stop(entry.second, immediate);
            stopped = true;
        }
    }
    if (stopped)
        return true;
    for (auto it = source->loudSources.begin(); it != source->loudSources.end() && !stopped; ++it)
        if (it->second)
            stopped = R1_Audio_AudioSoundSource_c_StopSoundWithTag(it->second, tag, immediate);
    return stopped;
}

// 0x82B5DAB8. The Xbox warns on null entries.
void R1_Audio_AudioSoundSource_c_ClearAllTags(AudioSoundSource_c* source)
{
    for (auto& entry : source->cues)
        if (entry.second)
            R1_Audio_AudioCueInstance_c_ClearTag(entry.second);
    for (auto& entry : source->loudSources)
        if (entry.second)
            R1_Audio_AudioSoundSource_c_ClearAllTags(entry.second);
}

// 0x82B5DC48. The handle becomes the one PlayPrepared gives.
void R1_Audio_AudioSoundSource_c_PlayPreparedSound(AudioSoundSource_c* source, void** handle)
{
    if (AudioCueInstance_c* cue = R1_Audio_AudioSoundSource_c_FindCueInstance(source, *handle))
        *handle = R1_Audio_AudioCueInstance_c_PlayPrepared(cue);
}

// 0x82B5DCB0. The Xbox warns when the cue is missing.
void R1_Audio_AudioSoundSource_c_EnableLowPassFiltering(AudioSoundSource_c* source, void* handle, bool enable)
{
    if (AudioCueInstance_c* cue = R1_Audio_AudioSoundSource_c_FindCueInstance(source, handle))
        R1_Audio_AudioCueInstance_c_EnableLowPassFiltering(cue, enable);
}

// 0x82B5DD18. The cue's volume times the source's and its workspace's, from it or a loud source.
// The Xbox warns when none has the sound.
void R1_Audio_AudioSoundSource_c_UpdateSoundVolume(AudioSoundSource_c* source, void* handle)
{
    AudioCueInstance_c* cue = R1_Audio_AudioSoundSource_c_FindCueInstance(source, handle);
    while (!cue)
    {
        source = R1_Audio_AudioSoundSource_c_FindLoudSoundSource(source, handle);
        if (!source)
            return;
        cue = R1_Audio_AudioSoundSource_c_FindCueInstance(source, handle);
    }
    float volume = 1.0f;
    if (source->workspaceId != kNoWorkspace)
        volume = AudioWorkspaceManager_GetInstance()->GetVolume(source->workspaceId);
    AudioCueInstance_SetVolume(cue, source->volume * AudioCueInstance_GetVolume(cue) * volume);
}

// 0x82B5E040. A loud source's volume is looked up but 0 returned on the Xbox; it warns when none has the sound.
float R1_Audio_AudioSoundSource_c_GetSoundVolume(AudioSoundSource_c* source, void* handle)
{
    if (AudioCueInstance_c* cue = R1_Audio_AudioSoundSource_c_FindCueInstance(source, handle))
        return AudioCueInstance_GetVolume(cue);
    if (AudioSoundSource_c* loud = R1_Audio_AudioSoundSource_c_FindLoudSoundSource(source, handle))
        R1_Audio_AudioSoundSource_c_GetSoundVolume(loud, handle);
    return 0.0f;
}

// 0x82B5E158. The Xbox warns when neither it nor a loud source has the sound.
uint32_t R1_Audio_AudioSoundSource_c_GetLoudnessFactor(AudioSoundSource_c* source, void* handle)
{
    if (AudioCueInstance_c* cue = R1_Audio_AudioSoundSource_c_FindCueInstance(source, handle))
        return R1_Audio_AudioCueInstance_c_GetLoudnessFactor(cue);
    if (AudioSoundSource_c* loud = R1_Audio_AudioSoundSource_c_FindLoudSoundSource(source, handle))
        return R1_Audio_AudioSoundSource_c_GetLoudnessFactor(loud, handle);
    return 0;
}

// 0x82B5E1D0. Tags the cue, here or down the loud sources. The Xbox warns when it's missing or null.
void R1_Audio_AudioSoundSource_c_TagSound(AudioSoundSource_c* source, void* handle, int32_t tag)
{
    for (;;)
    {
        const auto it = source->cues.find(handle);
        if (it != source->cues.end())
        {
            if (it->second)
                AudioCueInstance_SetTag(it->second, tag);
            return;
        }
        const auto loud = source->loudSources.find(handle);
        if (loud == source->loudSources.end() || !loud->second)
            return;
        source = loud->second;
    }
}

// 0x82B5E320
void R1_Audio_AudioSoundSource_c_GetSoundName(AudioSoundSource_c* source, void* handle, std::string* out)
{
    if (AudioCueInstance_c* cue = R1_Audio_AudioSoundSource_c_FindCueInstance(source, handle))
        *out = *R1_Audio_AudioCueInstance_c_GetCueName(cue);
}

// 0x82B5E370. Takes the cue out paused and unconnected. The Xbox warns when it's missing or null.
AudioCueInstance_c* R1_Audio_AudioSoundSource_c_DetachCue(AudioSoundSource_c* source, void* handle)
{
    const auto it = source->cues.find(handle);
    if (it == source->cues.end())
        return nullptr;
    AudioCueInstance_c* cue = it->second;
    if (!cue)
        return nullptr;
    source->cues.erase(it);
    R1_Audio_AudioCueInstance_c_Pause(cue, true);
    R1_Audio_AudioCueInstance_c_ClearConnections(cue);
    return cue;
}

// 0x82B5E770
void AudioSoundSource_TransferSound(AudioSoundSource_c* source, void* handle, AudioSoundSource_c* target)
{
    if (AudioCueInstance_c* cue = R1_Audio_AudioSoundSource_c_DetachCue(source, handle))
        target->AttachCue(handle, cue);
}

// 0x82B5E460
void R1_Audio_AudioSoundSource_c_DebugPrintLoudCues(AudioSoundSource_c* source, bool text, bool draw,
                                                    const float* position, std::string* out)
{
    for (auto& entry : source->cues)
    {
        if (draw)
            AudioCueInstance_DebugDraw(entry.second, position);
        if (text)
        {
            std::string line;
            R1_Audio_AudioCueInstance_c_GetDebugString(&line, entry.second);
            *out += line + " (LOUD)\n";
        }
    }
}

// 0x82B5E678. Deletes the cue and steps the iterator past it, forgetting its sound everywhere.
void R1_Audio_AudioSoundSource_c_DestroyCueAt(AudioSoundSource_c* source,
                                              std::map<void*, AudioCueInstance_c*>::iterator* it)
{
    AudioCueInstance_c* cue = (*it)->second;
    *it = source->cues.erase(*it);
    R1_Audio_AudioWorkspaceManager_c_RemoveSound(AudioWorkspaceManager_GetInstance(), source->workspaceId, source->id,
                                                 cue->handle);
    AudioSoundSourceManager_ForgetSoundHandle(source->workspace->sourceManager, cue->handle);
    R1_Audio_AudioSoundSourceManager_c_UnregisterSoundID(source->workspace->sourceManager, cue->cueId);
    delete cue;
}

// 0x82B50860. Whether any wavebank the cue plays from is streamed.
bool AudioCueInfo_IsStreamed(const AudioCueInfo_c* info)
{
    for (const AudioWavebank_c* wavebank : info->wavebanks)
    {
        if (wavebank && AudioWavebank_IsStreamed(wavebank))
            return true;
    }
    return false;
}

// 0x82B5A380. Whether the cue may keep going while its workspace is held: streamed, or stopped by range unprepared.
bool AudioCueInstance_SurvivesSuspend(const AudioCueInstance_c* cue)
{
    return AudioCueInfo_IsStreamed(cue->info) || ((cue->playFlags & 0x10) && !cue->xactCue);
}

// 0x82B5B178. Holding stops the cue for good, or for now when its info allows that; releasing restarts it.
void AudioCueInstance_SetSuspended(AudioCueInstance_c* cue, bool hold)
{
    if (hold)
    {
        if (AudioCueInfo_IsStreamed(cue->info))
            return;
        if (!(cue->info->flags & 1))
            R1_Audio_AudioCueInstance_c_Stop(cue, true);
        else if (!(cue->playFlags & 0x10))
            R1_Audio_AudioCueInstance_c_StopTemporarily(cue);
    }
    else if (cue->playFlags & 0x10)
    {
        R1_Audio_AudioCueInstance_c_Restart(cue);
    }
}

// 0x82B5E7C8. Holds every cue of the source, deleting the ones already destroying; true when none had to stop.
bool AudioSoundSource_SuspendCues(AudioSoundSource_c* source)
{
    bool stopped = false;
    for (auto it = source->cues.begin(); it != source->cues.end();)
    {
        AudioCueInstance_c* cue = it->second;
        if (!cue)
        {
            it = source->cues.erase(it);
            continue;
        }
        if (!AudioCueInstance_SurvivesSuspend(cue))
        {
            if (cue->state == 7)
            {
                R1_Audio_AudioSoundSource_c_DestroyCueAt(source, &it);
                continue;
            }
            AudioCueInstance_SetSuspended(cue, true);
            stopped = true;
        }
        ++it;
    }
    return !stopped;
}

// 0x82B5E570. Releases every cue of the source; on a source that isn't 3d,
// the unstreamed ones get a main submix voice again.
void AudioSoundSource_ResumeCues(AudioSoundSource_c* source)
{
    for (auto it = source->cues.begin(); it != source->cues.end();)
    {
        AudioCueInstance_c* cue = it->second;
        if (!cue)
        {
            it = source->cues.erase(it);
            continue;
        }
        if (!AudioCueInfo_IsStreamed(cue->info) && !source->Is3d())
            R1_Audio_AudioCueInstance_c_CreateMainSubmixVoice(cue, source->listenerId, source->effectChain, source->secondEffectChain);
        AudioCueInstance_SetSuspended(cue, false);
        ++it;
    }
}

// 0x82B5EAA0. An interactive cue (isInteractive) takes over the cue it already plays from the same soundbank
// and name. Initialise failing gives handle 0 on the Xbox.
void* R1_Audio_AudioSoundSource_c_CreateSound(AudioSoundSource_c* source, AudioCueInfo_c* info, uint16_t flags,
                                              float delay, int32_t angle, bool distance, bool* created)
{
    if (!info)
        return kNoSound;
    if (AudioCueInfo_IsInteractive(info))
    {
        if (AudioCueInstance_c* cue = AudioSoundSource_FindSoundbankCue(source, info->soundbankId,
                                                                                            *AudioCueInfo_GetSoundbankCueName(info)))
        {
            R1_Audio_AudioCueInstance_c_Change(cue, info);
            *created = false;
            return cue->handle;
        }
    }
    void* memory = R1_Audio_Alloc(sizeof(AudioCueInstance_c));
    AudioCueInstance_c* cue = memory ? new (memory) AudioCueInstance_c(info, source->workspace) : nullptr;
    if (!cue)
    {
        R1_Audio_OutOfMemory(source->audioSystem, nullptr);
        return kNoSound;
    }
    if (!R1_Audio_AudioCueInstance_c_Initialise(cue, flags, angle, distance, delay))
    {
        delete cue;
        return nullptr;
    }
    const int32_t threshold = AudioSystem_GetLoudSoundThreshold(source->audioSystem);
    const float* position = source->GetPosition();
    if (threshold >= 0 && position)
    {
        const uint32_t loudness = R1_Audio_AudioCueInstance_c_GetLoudnessFactor(cue);
        if (static_cast<int32_t>(loudness) > threshold)
        {
            auto* record = static_cast<AudioLoudSoundRecord*>(R1_Audio_Alloc(sizeof(AudioLoudSoundRecord)));
            record->frame = cue->createdFrame;
            record->tickCount = cue->createdTick;
            Copy3(record->position, position);
            record->loudness = loudness;
            AudioSystem_AddLoudSoundRecord(source->audioSystem, record);
        }
    }
    void* handle = cue->handle;
    source->cues[handle] = cue;
    if (handle != kNoSound && source->workspaceId != kNoWorkspace)
        R1_Audio_AudioWorkspaceManager_c_AddSound(AudioWorkspaceManager_GetInstance(), source->workspaceId, source->id, handle);
    return handle;
}

// 0x82207260
int32_t R1_Audio_AudioSoundSource_c_CountActiveCues(AudioSoundSource_c* source)
{
    int32_t count = 0;
    for (auto& entry : source->cues)
        if (!R1_Audio_AudioCueInstance_c_IsInactive(entry.second))
            ++count;
    return count;
}

// 0x822087B0. The Xbox warns on null entries.
void R1_Audio_AudioSoundSource_c_SetDistanceForCues(AudioSoundSource_c* source, float distance)
{
    for (auto& entry : source->cues)
        if (entry.second)
            AudioCueInstance_SetDistance(entry.second, distance);
}

// 0x82222248. Updates the loud sources, dropping those with nothing left; the Xbox doesn't delete them.
void R1_Audio_AudioSoundSource_c_UpdateLoudSounds(AudioSoundSource_c* source)
{
    for (auto it = source->loudSources.begin(); it != source->loudSources.end();)
    {
        AudioSoundSource_c* loud = it->second;
        if (loud)
        {
            loud->Update();
            if (!loud->HasSounds())
            {
                it = source->loudSources.erase(it);
                continue;
            }
        }
        ++it;
    }
}

// 0x82222430
void R1_Audio_AudioSoundSource_c_UpdateSounds(AudioSoundSource_c* source, bool skipLowPass)
{
    R1_Audio_AudioSoundSource_c_UpdatePlayingSounds(source, skipLowPass);
    R1_Audio_AudioSoundSource_c_UpdateLoudSounds(source);
}

// 0x82222468. Ticks each cue, deleting those that are done; the Xbox warns on null entries and drops them.
void R1_Audio_AudioSoundSource_c_UpdatePlayingSounds(AudioSoundSource_c* source, bool skipLowPass)
{
    auto it = source->cues.begin();
    if (it == source->cues.end())
        return;
    const float* position = source->GetPosition();
    AudioSystem_c* system = AudioSystem_GetInstance();
    do
    {
        AudioCueInstance_c* cue = it->second;
        if (!cue)
        {
            it = source->cues.erase(it);
            continue;
        }
        if (system && system->usesDoppler)
            AudioCueInstance_SetDopplerPitch(cue, source->GetDopplerPitch());
        if (!skipLowPass)
            R1_Audio_AudioCueInstance_c_EnableLowPassFiltering(
                cue, system && AudioSystem_IsUnderwater(system, position));
        if (R1_Audio_AudioCueInstance_c_Tick(cue, AudioSystem_GetFrameTime(AudioSystem_GetInstance())))
            ++it;
        else
            R1_Audio_AudioSoundSource_c_DestroyCueAt(source, &it);
    } while (it != source->cues.end());
}

// 0x82258998. The Xbox warns on null entries.
void R1_Audio_AudioSoundSource_c_SetAllCuesFilterLevel(AudioSoundSource_c* source, float level, float volume)
{
    for (auto& entry : source->cues)
        if (entry.second)
            R1_Audio_AudioCueInstance_c_SetFilterLevel(entry.second, level, volume);
    for (auto& entry : source->loudSources)
        if (entry.second)
            R1_Audio_AudioSoundSource_c_SetAllCuesFilterLevel(entry.second, level, volume);
}

// 0x82263BC0. The Xbox warns on null entries.
void R1_Audio_AudioSoundSource_c_ConnectAllCuesToSubmixVoices(AudioSoundSource_c* source, int32_t voice,
                                                              int32_t listener, uint32_t reverb)
{
    for (auto& entry : source->cues)
        if (entry.second)
            R1_Audio_AudioCueInstance_c_InitConnectionModel(entry.second, source->connectionModel, voice, source->secondEffectChain,
                                                            listener, reverb);
}

// 0x821ED9F0. Follows the listener's reverb owner's reverb and level, then updates the sounds.
void AudioSoundSource_UpdateSpeakerSource(AudioSoundSource_c* source)
{
    if (!AudioSystem_UsesListenerReverbOnly(source->audioSystem))
    {
        const int32_t owner = AudioListenerManager_GetReverbOwner(source->listenerManager, source->listenerId);
        const uint32_t reverb = static_cast<uint32_t>(AudioListenerManager_GetReverb(source->listenerManager, owner));
        const float level = AudioListenerManager_GetReverbLevel(source->listenerManager, owner);
        if (reverb != source->reverb)
        {
            source->lastReverb = source->reverb;
            source->reverb = reverb;
            if (R1_Audio_AudioSoundSource_c_CountActiveCues(source))
                R1_Audio_AudioSoundSource_c_UpdateAllCuesToListener(source);
        }
        if (level != source->reverbLevel)
        {
            source->reverbLevel = level;
            if (R1_Audio_AudioSoundSource_c_CountActiveCues(source))
                R1_Audio_AudioSoundSource_c_SetAllCuesReverbVolume(source, source->reverbLevel);
        }
    }
    R1_Audio_AudioSoundSource_c_UpdateSounds(source, false);
}

// 0x82B68D30. The members start as the header gives them.
AudioSoundSource3DPoint_c::AudioSoundSource3DPoint_c(AudioWorkspace_c* workspace) : AudioSoundSource_c(workspace)
{
}

// 0x82B68E28 is the body of the defaulted destructor, which the deleting form 0x82B692C0 calls.

// 0x82223C98
float AudioSoundSource3DPoint_c::GetDistance()
{
    return listenerId == -1 ? 0.0f : Distance(sourcePosition, listenerPosition);
}

// 0x822229A0. Culled only when culling is on and every cue, its loud ones included, is past its distance.
// The Xbox warns on null cues.
bool AudioSoundSource3DPoint_c::CheckSoundCulling()
{
    if (!cullsSounds || listenerId == -1 || !AudioSystem_GetInstance()->cullsSounds)
        return false;
    const float scalar = static_cast<float>(AudioSoundSourceManager_GetCullingScalar(workspace->sourceManager));
    const float distance = GetDistance();
    for (auto& entry : cues)
        if (entry.second && !R1_Audio_AudioCueInstance_c_DistanceCull(entry.second, scalar, distance))
            return false;
    for (auto& entry : loudSources)
    {
        AudioCueInstance_c* cue = R1_Audio_AudioSoundSource_c_FindCueInstance(entry.second, entry.first);
        if (cue && !R1_Audio_AudioCueInstance_c_DistanceCull(cue, scalar, distance))
            return false;
    }
    return true;
}

// 0x82222668
void AudioSoundSource3DPoint_c::Update()
{
    AudioSystem_c* system = audioSystem;
    if (followedEntity && system->getEntityFrame)
    {
        float position[3];
        system->getEntityFrame(followedEntity, soundPoint, position, sourceVelocity, sourceFront, sourceTop);
        SetPosition(position);
    }
    else
        listenerId = listenerManager->GetClosestListener(sourcePosition, listenerPosition);

    const bool culled = CheckSoundCulling();
    if (!culled)
    {
        dopplerPitch = 0.0f;
        if (system->usesDoppler)
        {
            X3DAudioEmitter emitter = {};
            Copy3(emitter.velocity, sourceVelocity);
            emitter.channelCount = 1;
            emitter.dopplerScaler = system->dopplerScale;
            if (X3DAudioListener* listener = AudioListenerManager_GetX3DListener(listenerManager, listenerId))
            {
                X3DAudioDspSettings dsp = {};
                X3DAudio_Calculate(system->x3dAudioHandle, listener, &emitter, kX3DAudioCalculateDoppler, &dsp);
                dopplerPitch = std::clamp(AudioSystem_DopplerToPitch(system, dsp.dopplerFactor), -12.0f, 12.0f);
            }
        }
        if (canShareCluster && !AudioSoundSource3DPoint_HasDefaultEmitter(this))
            canShareCluster = 0;
        if (listenerId != -1)
        {
            const float distance = Distance(sourcePosition, listenerPosition);
            R1_Audio_AudioSoundSource_c_SetDistanceForCues(this, distance);
            if (g_checksLoudSounds)
                R1_Audio_AudioSoundSource3DPoint_c_CheckLoudSounds(this, distance);
        }
        if (clusterId != -1 && R1_Audio_AudioSoundSource_c_CountActiveCues(this) > 0)
            AudioSubmixVoice_SetListener(voiceManager, clusterId, listenerId);
        AudioSoundSource3DPoint_UpdateReverb(this);
    }
    R1_Audio_AudioSoundSource_c_UpdateSounds(this, culled);
    if (!culled)
    {
        AudioSoundSource3DPoint_UpdateConeRadius(this);
        R1_Audio_AudioSoundSource3DPoint_c_AssignCluster(this);
        if (clusterId != -1)
        {
            float occlusion;
            uint8_t flag;
            float volume;
            AudioSubmixVoiceManager_GetClusterOcclusion(voiceManager, clusterId, &occlusion, &flag, &volume);
            if (flag)
            {
                R1_Audio_AudioSubmixVoiceManager_c_SetSubmixVoiceReverbVolume(voiceManager, clusterId, 0.0f);
                R1_Audio_AudioSoundSource_c_SetAllCuesReverbVolume(this, 1.0f);
            }
            else
            {
                AudioFilterState properties;
                R1_Audio_AudioSubmixVoiceManager_c_GetVariableFilterProperties(voiceManager, clusterId, &properties);
                if (std::fabs(lastFilterLevel - properties.filterLevel) > 0.01f)
                {
                    lastFilterLevel = properties.filterLevel;
                    R1_Audio_AudioSoundSource_c_SetAllCuesFilterLevel(this, properties.filterLevel, volume);
                }
            }
        }
    }
    AudioDebug_PrintSoundSource3D(this);
    hasMoved = 0;
}

// 0x82B693F0. A delay of -1 is the time the sound takes to reach the listener.
void* AudioSoundSource3DPoint_c::PrepareSound(uint32_t cue, uint16_t flags, float delay, int32_t angle,
                                              bool* created)
{
    if (delay == -1.0f)
        delay = R1_Audio_AudioSoundSource3DPoint_c_CalculateInitialDelay(this, sourcePosition);
    void* handle = CreateSound(cue, flags, delay, angle, true, created);
    listenerId = listenerManager->GetClosestListener(sourcePosition, listenerPosition);
    R1_Audio_AudioSoundSource3DPoint_c_UpdateMaxDistance(this);
    AudioCueInstance_c* instance = R1_Audio_AudioSoundSource_c_FindCueInstance(this, handle);
    if (!instance)
        return handle;
    const uint32_t loudness = R1_Audio_AudioCueInstance_c_GetLoudnessFactor(instance);
    if (loudness && !g_checksLoudSounds)
        loudnessRadius = AudioSystem_LoudnessToRadius(audioSystem, loudness);
    if (clusterId != -1)
    {
        if (loudness)
            R1_Audio_AudioSubmixVoiceManager_c_SetSubmixLoudness(voiceManager, clusterId, loudnessRadius);
        int32_t owner = -1;
        if (listenerId != -1 && AudioSystem_UsesReverb(audioSystem)) // the Xbox warns without a listener
            owner = AudioListenerManager_GetReverbOwner(listenerManager, listenerId);
        R1_Audio_AudioCueInstance_c_InitConnectionModel(instance, connectionModel, clusterId, secondEffectChain, owner, reverb);
    }
    return handle;
}

// 0x82B68E48
void AudioSoundSource3DPoint_c::Init(const float* position, uint32_t flags, AudioPath_c*, int32_t chain,
                                    int32_t chain2)
{
    SetFlags(flags);
    SetPosition(position);
    effectChain = chain;
    secondEffectChain = chain2;
}

// 0x82223A48
void AudioSoundSource3DPoint_c::SetPosition(const float* position)
{
    if (position[0] != sourcePosition[0] || position[1] != sourcePosition[1] || position[2] != sourcePosition[2])
        hasMoved = 1;
    Copy3(lastPosition, sourcePosition);
    Copy3(sourcePosition, position);
    listenerId = listenerManager->GetClosestListener(sourcePosition, listenerPosition);
}

// 0x82B68EA0. A cone keeps the source out of shared clusters.
void AudioSoundSource3DPoint_c::SetCone(float innerAngle, float innerVolume, float innerReverb, float innerLpf,
                                        float outerAngle, float outerVolume, float outerReverb, float outerLpf)
{
    cone.innerAngle = innerAngle;
    cone.outerAngle = outerAngle;
    cone.innerVolume = innerVolume;
    cone.outerVolume = outerVolume;
    cone.innerLpf = innerLpf;
    cone.outerLpf = outerLpf;
    cone.innerReverb = innerReverb;
    cone.outerReverb = outerReverb;
    canShareCluster = 0;
}

// 0x821C2208
void AudioSoundSource3DPoint_c::SetFront(const float* front)
{
    Copy3(sourceFront, front);
}

// 0x82B68F18
void AudioSoundSource3DPoint_c::SetTop(const float* top)
{
    Copy3(sourceTop, top);
}

// 0x82B68F28. The Xbox tests the top, not the velocity, before leaving shared clusters.
void AudioSoundSource3DPoint_c::SetVelocity(const float* velocity)
{
    Copy3(sourceVelocity, velocity);
    if (!IsNearZero(sourceTop))
        canShareCluster = 0;
}

// 0x82B69270
void AudioSoundSource3DPoint_c::SetEntity(Entity* entity, int32_t index)
{
    followedEntity = entity;
    soundPoint = index;
}

// 0x82B69280
void AudioSoundSource3DPoint_c::GetEntity(Entity** entity, int32_t* index)
{
    if (entity)
        *entity = followedEntity;
    if (index)
        *index = soundPoint;
}

// 0x82B69038. The inner and outer cones, when it has one.
void AudioSoundSource3DPoint_c::DebugDrawCone(float length)
{
    if (!(cone.innerAngle > 0.0f || cone.outerAngle < 6.2831855f || cone.innerVolume < 1.0f ||
          cone.outerVolume < 1.0f))
        return;
    AudioDebugShape shape = {};
    Copy3(shape.position, GetPosition());
    Copy3(shape.direction, GetFront());
    shape.radius = length;
    shape.kind = kShapeCone;
    SetColour(shape.colour, 0, 0xFF, 0xFF, 0xFF);
    shape.angle = cone.innerAngle;
    AudioSystem_DrawDebugShape(AudioSystem_GetInstance(), &shape);
    SetColour(shape.colour, 0, 0, 0xFF, 0xFF);
    shape.angle = cone.outerAngle;
    AudioSystem_DrawDebugShape(AudioSystem_GetInstance(), &shape);
}

// 0x82B698F0. Each cue's line, marked when loud, and the loud sources' cues, as text at the position.
void AudioSoundSource3DPoint_c::DebugPrintCues(bool text, bool draw)
{
    std::string lines;
    for (auto& entry : cues)
    {
        AudioCueInstance_c* cue = entry.second;
        if (draw)
            AudioCueInstance_DebugDraw(cue, sourcePosition);
        if (!text)
            continue;
        std::string line;
        R1_Audio_AudioCueInstance_c_GetDebugString(&line, cue);
        if (!g_checksLoudSounds && R1_Audio_AudioCueInstance_c_HasLoudnessFactor(cue))
            lines += line + " (LOUD)\n";
        else
            lines += line + "\n";
    }
    for (auto& entry : loudSources)
        R1_Audio_AudioSoundSource_c_DebugPrintLoudCues(entry.second, text, draw, sourcePosition, &lines);
    if (!text)
        return;
    AudioDebugText out = {};
    SetColour(out.colour, 0xFF, 0xFF, 0xFF, 0xFF);
    Copy3(out.position, sourcePosition);
    out.text = lines.c_str();
    AudioSystem_DrawWorldText(AudioSystem_GetInstance(), &out);
}

// 0x82B68F78
void AudioSoundSource3DPoint_c::SetFlags(uint32_t flags)
{
    cullsSounds = (flags & 1) == 0;
    canShareCluster = (flags & 4) == 0;
    allowsDestroyAll = (flags & 8) == 0;
}

// 0x82B69E78. The first cue sets the channels; the Xbox warns when a later one has others.
void AudioSoundSource3DPoint_c::AttachCue(void* handle, AudioCueInstance_c* cue)
{
    if (!channelCount)
        channelCount = static_cast<int32_t>(AudioCueInstance_GetChannelCount(cue));
    cues[handle] = cue;
    listenerId = listenerManager->GetClosestListener(sourcePosition, listenerPosition);
    R1_Audio_AudioSoundSource3DPoint_c_UpdateMaxDistance(this);
    R1_Audio_AudioCueInstance_c_Pause(cue, false);
}

// 0x821ED090
void AudioSoundSource3DPoint_c::ForgetCluster(int32_t cluster)
{
    if (clusterId == cluster)
        clusterId = -1;
}

// 0x82B69550
bool AudioSoundSource3DPoint_c::StopSound(void* handle, bool immediate)
{
    const bool stopped = AudioSoundSource_c::StopSound(handle, immediate);
    R1_Audio_AudioSoundSource3DPoint_c_UpdateMaxDistance(this);
    return stopped;
}

// 0x82B68E38
void AudioSoundSource3DPoint_c::StopAllSounds(bool immediate)
{
    maxDistance = 0.0f;
    AudioSoundSource_c::StopAllSounds(immediate);
}

// 0x82B69318. The largest culling distance of its cues; the Xbox warns on null entries.
void R1_Audio_AudioSoundSource3DPoint_c_UpdateMaxDistance(AudioSoundSource3DPoint_c* source)
{
    source->maxDistance = 0.0f;
    for (auto& entry : source->cues)
    {
        if (!entry.second)
            continue;
        const float distance = AudioCueInstance_GetMaxDistance(entry.second);
        if (source->maxDistance < distance)
            source->maxDistance = distance;
    }
}

// 0x82B68FA0. The Xbox warns without a listener or position.
float R1_Audio_AudioSoundSource3DPoint_c_CalculateInitialDelay(AudioSoundSource3DPoint_c* source,
                                                               const float* position)
{
    if (source->listenerId == -1 || !position)
        return 0.0f;
    return source->metresPerUnit * Distance(position, source->listenerPosition) / source->speedOfSound;
}

// 0x82B69F30
void R1_Audio_AudioSoundSource3DPoint_c_CheckLoudSounds(AudioSoundSource3DPoint_c* source, float distance)
{
    if (source->listenerId == -1)
        return;
    R1_Audio_AudioSoundSource3DPoint_c_CheckExistingLoudSounds(source, distance);
    R1_Audio_AudioSoundSource3DPoint_c_CheckForProspectiveLoudSounds(source, distance);
}

// 0x82B69740. A loud sound the listener left the sphere of comes back, and its source goes.
// The Xbox warns on null entries, a loudness of 0 and a sphere of 0.
void R1_Audio_AudioSoundSource3DPoint_c_CheckExistingLoudSounds(AudioSoundSource3DPoint_c* source, float distance)
{
    for (auto it = source->loudSources.begin(); it != source->loudSources.end();)
    {
        AudioSoundSource_c* loud = it->second;
        bool moved = false;
        if (loud)
        {
            R1_Audio_AudioSoundSource_c_SetDistanceForCues(loud, distance);
            void* handle = it->first;
            const uint32_t loudness = R1_Audio_AudioSoundSource_c_GetLoudnessFactor(loud, handle);
            if (loudness)
            {
                const float radius = AudioSystem_LoudnessToRadius(source->audioSystem, loudness);
                if (radius != 0.0f && distance > radius)
                {
                    AudioSoundSource_TransferSound(loud, handle, source);
                    delete loud;
                    moved = true;
                }
            }
        }
        if (moved)
            it = source->loudSources.erase(it);
        else
            ++it;
    }
}

// 0x82B69BB8. A loud cue the listener is inside the sphere of moves to its own multi channel source.
// The Xbox warns on null cues, and on other channel counts before using the null source.
void R1_Audio_AudioSoundSource3DPoint_c_CheckForProspectiveLoudSounds(AudioSoundSource3DPoint_c* source,
                                                                      float distance)
{
    for (auto it = source->cues.begin(); it != source->cues.end();)
    {
        AudioCueInstance_c* cue = it->second;
        const uint32_t loudness = cue ? R1_Audio_AudioCueInstance_c_GetLoudnessFactor(cue) : 0;
        const float radius = loudness ? AudioSystem_LoudnessToRadius(source->audioSystem, loudness) : 0.0f;
        if (!loudness || radius == 0.0f || distance > radius)
        {
            ++it;
            continue;
        }
        AudioSoundSourceMulti_c* loud = nullptr;
        const int32_t channels = static_cast<int32_t>(AudioCueInstance_GetChannelCount(cue));
        if (channels == 1 || channels == 2 || channels == 4 || channels == 6)
        {
            void* memory = R1_Audio_Alloc(sizeof(AudioSoundSourceMulti_c));
            loud = memory ? new (memory) AudioSoundSourceMulti_c(source->workspace, channels) : nullptr;
            if (!loud)
                R1_Audio_OutOfMemory(source->audioSystem, nullptr);
        }
        loud->SetListener(source->listenerId);
        R1_Audio_AudioCueInstance_c_Pause(cue, true);
        R1_Audio_AudioCueInstance_c_ClearConnections(cue);
        cue->volume = 1.0f;
        cue->distance = distance;
        void* handle = it->first;
        loud->AttachCue(handle, cue);
        source->loudSources[handle] = loud;
        it = source->cues.erase(it);
    }
}

// 0x82B69598. "+name (distance volume)" a line for each cue; the Xbox warns on null entries.
void R1_Audio_AudioSoundSource3DPoint_c_GetCueNames(AudioSoundSource3DPoint_c* source, std::string* out)
{
    for (auto& entry : source->cues)
    {
        AudioCueInstance_c* cue = entry.second;
        if (!cue)
            continue;
        *out += "+";
        *out += *R1_Audio_AudioCueInstance_c_GetCueName(cue);
        char volume[50];
        std::snprintf(volume, sizeof(volume), " (%f)", AudioCueInstance_GetDistanceVolume(cue));
        *out += volume;
        *out += "\n";
    }
}

// 0x8222DC80. Keeps the source's cluster while it is close enough, else makes a new one for it.
void R1_Audio_AudioSoundSource3DPoint_c_AssignCluster(AudioSoundSource3DPoint_c* source)
{
    if (R1_Audio_AudioSoundSource_c_CountActiveCues(source) == 0)
    {
        source->clusterId = -1;
        return;
    }
    bool kept = false;
    if (source->canShareCluster && source->clusterId != -1)
    {
        if (AudioSystem_UsesListenerReverbOnly(source->audioSystem) || source->lastReverb == source->reverb)
        {
            const float* centre = AudioCluster_GetPositionById(source->voiceManager, source->clusterId);
            const float radius = AudioSubmixVoiceManager_GetClusterMergeDistanceSq(source->voiceManager, source->clusterId);
            if (DistanceSq(source->sourcePosition, centre) <= radius ||
                AudioSubmixVoiceManager_GetClusterSoundCount(source->voiceManager, source->clusterId) == 1)
            {
                AudioSubmixVoiceManager_AddSoundToCluster(source->voiceManager, source->clusterId, source->sourcePosition,
                                                                        source->maxDistance, source->listenerId);
                kept = true;
            }
        }
        if (!kept)
            source->clusterId = -1;
    }
    if (!kept)
    {
        if (source->clusterId == -1)
        {
            source->lastReverb = source->reverb;
            int32_t owner = -1;
            const int32_t ids[1] = {-2};
            if (source->listenerId != -1 && AudioSystem_UsesReverb(source->audioSystem)) // the Xbox warns if none
                owner = AudioListenerManager_GetReverbOwner(source->listenerManager, source->listenerId);
            source->clusterId = R1_Audio_AudioSubmixVoiceManager_c_CreateCluster(
                source->voiceManager, ids, ids + 1, owner, source->reverb, source->channelCount, 1, source->effectChain);
            if (!AudioSystem_UsesListenerReverbOnly(source->audioSystem))
                R1_Audio_AudioSubmixVoiceManager_c_SetSubmixVoiceReverbVolume(source->voiceManager, source->clusterId,
                                                                              source->reverbLevel);
            if (source->clusterId != -1 && source->loudnessRadius > 0.0f)
                R1_Audio_AudioSubmixVoiceManager_c_SetSubmixLoudness(source->voiceManager, source->clusterId, source->loudnessRadius);
            R1_Audio_AudioSoundSource_c_ConnectAllCuesToSubmixVoices(source, source->clusterId, owner, source->reverb);
            if (source->clusterId != -1)
                AudioSubmixVoice_SetListener(source->voiceManager, source->clusterId, source->listenerId);
            AudioSubmixVoiceManager_AddSoundToNewCluster(source->voiceManager, source->clusterId,
                                                                             source->sourcePosition, source->maxDistance,
                                                                             source->listenerId, source->workspaceId);
            source->lastFilterIsFading = 0;
            source->lastFilterLevel = 0.0f;
            source->lastFilterFadeTime = 0;
            source->lastFilterFadeChange = 0;
            source->lastFilterFadeStart = 0;
        }
        else if (!source->canShareCluster)
            AudioSubmixVoiceManager_AddSoundToCluster(source->voiceManager, source->clusterId, source->sourcePosition,
                                                                    source->maxDistance, source->listenerId);
    }
    if (!source->canShareCluster && source->clusterId != -1 && !AudioSoundSource3DPoint_HasDefaultEmitter(source))
        AudioSubmixVoiceManager_SetClusterEmitter(source->voiceManager, source->clusterId, source->sourceVelocity,
                                                                         source->sourceFront, source->sourceTop,
                                                                         &source->cone, source->coneRadius);
}

// 0x82239D20. The default cone (flt_82D85CDC), no velocity and no loudness cone.
bool AudioSoundSource3DPoint_HasDefaultEmitter(const AudioSoundSource3DPoint_c* source)
{
    const X3DAudioCone& cone = source->cone;
    const bool defaultCone = cone.innerAngle == 0.0f && cone.innerLpf == 1.0f && cone.innerReverb == 1.0f &&
                             cone.innerVolume == 1.0f && cone.outerAngle == 6.2831855f && cone.outerLpf == 1.0f &&
                             cone.outerReverb == 1.0f && cone.outerVolume == 1.0f;
    return IsNearZero(source->sourceVelocity) && source->coneRadius == 0.0f && defaultCone;
}

// 0x821EDAD8. A new reverb at the position drops the cluster; a new level goes to it.
void AudioSoundSource3DPoint_UpdateReverb(AudioSoundSource3DPoint_c* source)
{
    source->lastReverb = source->reverb;
    if (AudioSystem_UsesListenerReverbOnly(source->audioSystem))
        return;
    float level;
    AudioSystem_GetReverbAt(source->audioSystem, source->sourcePosition, source->workspace->id, &source->reverb, &level);
    if (source->reverb != source->lastReverb)
    {
        source->clusterId = -1;
        return;
    }
    if (source->clusterId != -1 && level != source->reverbLevel)
    {
        source->reverbLevel = level;
        R1_Audio_AudioSubmixVoiceManager_c_SetSubmixVoiceReverbVolume(source->voiceManager, source->clusterId, level);
    }
}

// 0x8222E220. A cue with a loudness cone keeps the source out of shared clusters.
void AudioSoundSource3DPoint_UpdateConeRadius(AudioSoundSource3DPoint_c* source)
{
    for (auto& entry : source->cues)
    {
        const uint32_t loudness = CueInfo(entry.second)->coneLoudness;
        if (static_cast<int32_t>(loudness) <= 0)
            continue;
        source->coneRadius = AudioSystem_LoudnessToRadius(source->audioSystem, loudness);
        if (source->coneRadius != 0.0f)
            source->canShareCluster = 0;
    }
}

// 0x82209350. Its distance, listener, cluster, radius, occlusion and cues as text at its position.
void AudioDebug_PrintSoundSource3D(AudioSoundSource3DPoint_c* source)
{
    if (!g_printsSoundSources3d)
        return;
    AudioDebugText out = {};
    out.scale = kDebugTextScale;
    if (!source->cues.empty())
        SetColour(out.colour, 0xFF, 0xFF, 0, 0xFF);
    else
        SetColour(out.colour, 0xB0, 0, 0, 0xFF);
    std::string names;
    R1_Audio_AudioSoundSource3DPoint_c_GetCueNames(source, &names);
    const float radius = AudioSubmixVoiceManager_GetClusterMergeDistanceSq(source->voiceManager, source->clusterId) * source->metresPerUnit;
    const std::string kind = source->canShareCluster ? "Cluster" : "Submix";
    float occlusion;
    uint8_t flag;
    float volume;
    AudioSubmixVoiceManager_GetClusterOcclusion(source->voiceManager, source->clusterId, &occlusion, &flag, &volume);
    if (flag)
        occlusion = -occlusion;
    const char* moved = source->hasMoved ? "Moved" : "Still";
    char text[1024];
    std::snprintf(text, sizeof(text), "Dist:%fm\nListener:%d\n%s:%d\nRadius:%fm\nOcclusion:%f\n%s\n%s",
                  source->GetDistance() * source->metresPerUnit, source->listenerId, kind.c_str(), source->clusterId, radius,
                  occlusion, moved, names.c_str());
    Copy3(out.position, source->sourcePosition);
    out.text = text;
    AudioSystem_DrawWorldText(source->audioSystem, &out);
    if (g_drawsSoundSources3d)
        DrawSphere(source->audioSystem, source->sourcePosition, 15.0f, kShapeBall, 0xFF, 0xFF, 0xFF, 0x80);
}

// 0x82B68B28
AudioSoundSource3DLine_c::AudioSoundSource3DLine_c(AudioWorkspace_c* workspace) : AudioSoundSource3DPoint_c(workspace)
{
}

// 0x82B68B90. The Xbox releases the path without checking it.
AudioSoundSource3DLine_c::~AudioSoundSource3DLine_c()
{
    R1_Audio_AudioPath_c_Release(audioPath);
}

// 0x82226220. Moves 30% of the way toward the path's point closest to the listener, then updates as a point.
void AudioSoundSource3DLine_c::Update()
{
    if (listenerId == -1)
        listenerId = listenerManager->GetClosestListener(GetPosition(), listenerPosition);
    if (listenerId != -1)
    {
        const float* position = GetPosition();
        float closest[3];
        AudioPath_GetClosestPoint(audioPath, listenerPosition, closest);
        if (!NearlyEqual(closest, position, 0.001f))
        {
            for (int i = 0; i < 3; ++i)
                closest[i] = position[i] + (closest[i] - position[i]) * 0.3f;
            SetPosition(closest);
        }
    }
    AudioSoundSource3DPoint_c::Update();
}

// 0x82B68BD8. The position goes unused: the path places it.
void AudioSoundSource3DLine_c::Init(const float*, uint32_t flags, AudioPath_c* path, int32_t chain, int32_t chain2)
{
    SetFlags(flags | 4);
    SetPath(path);
    effectChain = chain;
    secondEffectChain = chain2;
}

// 0x82B68C30. The Xbox warns on a null path.
void AudioSoundSource3DLine_c::SetPath(AudioPath_c* path)
{
    if (!path)
        return;
    audioPath = path;
    R1_Audio_AudioPath_c_AddRef(path);
    listenerId = listenerManager->GetClosestListener(GetPosition(), listenerPosition);
    if (listenerId == -1)
        return;
    float closest[3];
    AudioPath_GetClosestPoint(path, listenerPosition, closest);
    SetPosition(closest);
}

// 0x82B68620
void AudioSoundSourceShared_c::Init(const float*, uint32_t flags, AudioPath_c*, int32_t chain, int32_t chain2)
{
    SetFlags(flags);
    effectChain = chain;
    secondEffectChain = chain2;
}

// 0x82B68930
void AudioSoundSourceShared_c::AttachCue(void* handle, AudioCueInstance_c* cue)
{
    if (!cue)
        return;
    R1_Audio_AudioCueInstance_c_CreateMainSubmixVoice(cue, listenerId, effectChain, secondEffectChain);
    R1_Audio_AudioCueInstance_c_Pause(cue, false);
    cues[handle] = cue;
}

// 0x82B686C8
AudioSoundSourceMulti_c::AudioSoundSourceMulti_c(AudioWorkspace_c* workspace, int32_t channels)
    : AudioSoundSourceShared_c(workspace)
{
    channelCount = channels;
}

// What Multi, Centre and LFE's PrepareSound share: no delay for -1, then the cue's main voice.
// The Xbox warns when the cue is missing.
template <class Source>
void* PrepareSpeakerSound(Source* source, uint32_t cue, uint16_t flags, float delay, int32_t angle, bool* created)
{
    if (delay == -1.0f)
        delay = 0.0f;
    void* handle = source->CreateSound(cue, flags, delay, angle, false, created);
    if (AudioCueInstance_c* instance = R1_Audio_AudioSoundSource_c_FindCueInstance(source, handle))
        R1_Audio_AudioCueInstance_c_CreateMainSubmixVoice(instance, source->listenerId, source->effectChain, source->secondEffectChain);
    return handle;
}

// 0x82B68870
void* AudioSoundSourceMulti_c::PrepareSound(uint32_t cue, uint16_t flags, float delay, int32_t angle, bool* created)
{
    return PrepareSpeakerSound(this, cue, flags, delay, angle, created);
}

// 0x82B68790. A cue with more channels than the source stops the Xbox: it warns and writes to address 0.
void* AudioSoundSourceMulti_c::CreateSound(uint32_t cue, uint16_t flags, float delay, int32_t angle, bool distance,
                                           bool* created)
{
    AudioCueInfo_c* info = R1_Audio_AudioSystem_c_GetCueInfo(audioSystem, cue);
    if (!info)
        return kNoSound;
    if (channelCount < static_cast<int32_t>(info->channelCount))
        std::abort();
    return R1_Audio_AudioSoundSource_c_CreateSound(this, info, flags, delay, angle, distance, created);
}

// 0x82B689A0
AudioSoundSourceCentre_c::AudioSoundSourceCentre_c(AudioWorkspace_c* workspace) : AudioSoundSourceShared_c(workspace)
{
    channelCount = 1;
    isCentre = 1;
}

// 0x82B68A10
void* AudioSoundSourceCentre_c::PrepareSound(uint32_t cue, uint16_t flags, float delay, int32_t angle, bool* created)
{
    return PrepareSpeakerSound(this, cue, flags, delay, angle, created);
}

// 0x82B684F0
AudioSoundSourceLFE_c::AudioSoundSourceLFE_c(AudioWorkspace_c* workspace) : AudioSoundSourceShared_c(workspace)
{
    channelCount = 1;
    isLfe = 1;
}

// 0x82B68560
void* AudioSoundSourceLFE_c::PrepareSound(uint32_t cue, uint16_t flags, float delay, int32_t angle, bool* created)
{
    return PrepareSpeakerSound(this, cue, flags, delay, angle, created);
}

// 0x82207050. The point of the segment closest to the point: 0 at a, 1 at b, 2 between them.
int32_t Vector3_ClosestPointOnSegment(const float* point, const float* a, const float* b, float* out)
{
    // 0x82207100 (Vector3_Subtract)
    const float edge[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const float toPoint[3] = {point[0] - a[0], point[1] - a[1], point[2] - a[2]};
    float t = Dot(toPoint, edge) / Dot(edge, edge);
    int32_t region;
    if (t <= 0.0f)
    {
        region = 0;
        t = 0.0f;
    }
    else if (t >= 1.0f)
    {
        region = 1;
        t = 1.0f;
    }
    else
        region = 2;
    // 0x82207138 (Vector3_MultiplyAdd)
    for (int i = 0; i < 3; ++i)
        out[i] = a[i] + edge[i] * t;
    return region;
}

// 0x8225B078. How far along the segment the position projects, from 0 to 1.
float R1_Audio_AudioPath_c_ProjectOntoSegment(AudioPath_c* path, const float* position, const float* a,
                                              const float* b)
{
    const float edge[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const float toPosition[3] = {position[0] - a[0], position[1] - a[1], position[2] - a[2]};
    const float length = Dot(edge, edge);
    float along = std::clamp(Dot(toPosition, edge), 0.0f, length);
    if (length != 0.0f)
        along /= length;
    path->lastVariableValue = along;
    return along;
}

// 0x82206D80. The path's point closest to the position, into out. Paths of behaviour 1 and 4 follow the position
// up and down between their ends, flagging an end it passed.
void AudioPath_GetClosestPoint(AudioPath_c* path, const float* position, float* out)
{
    if (!position)
        return;
    if (path->behaviour == 1 || path->behaviour == 4)
    {
        path->isBelowLowerEnd = 0;
        path->isAboveUpperEnd = 0;
        bool inside = true;
        if (path->lowerEndValue != -1.0f && position[1] < path->lowerEnd[1])
        {
            inside = false;
            path->isBelowLowerEnd = 1;
        }
        if (path->upperEndValue != -1.0f && position[1] > path->upperEnd[1])
        {
            inside = false;
            path->isAboveUpperEnd = 1;
        }
        if (inside)
        {
            const float before = path->centre[1];
            path->centre[1] = position[1];
            for (auto& point : path->positions)
                point[1] = point[1] - before + path->centre[1];
        }
    }
    const size_t count = path->positions.size();
    if (count)
    {
        float best = FLT_MAX;
        Copy3(out, path->positions[0].data());
        path->closestSegment = 0;
        for (size_t i = 0; i + 1 < count; ++i)
        {
            float closest[3];
            Vector3_ClosestPointOnSegment(position, path->positions[i].data(), path->positions[i + 1].data(), closest);
            const float distance = Distance(position, closest);
            if (distance < best)
            {
                best = distance;
                path->closestSegment = static_cast<int32_t>(i);
                Copy3(out, closest);
            }
        }
    }
    AudioPath_DebugPrint(path, position, out);
}

// 0x8223A658. Its nodes, links, centroid and the closest point. The Xbox traps on a path with no positions.
void AudioPath_DebugPrint(AudioPath_c* path, const float* position, const float* closest)
{
    if (!g_drawsAudioPaths || path->positions.empty())
        return;
    AudioSystem_c* system = path->system;
    const auto& points = path->positions;
    const int32_t last = static_cast<int32_t>(points.size()) - 1;
    char text[1024];
    for (int32_t i = 0; i < last; ++i)
    {
        DrawSphere(system, points[i].data(), 15.0f, kShapeMarker, 0xFF, 0xFF, 0xFF, 0x80);
        DrawLine(system, points[i].data(), points[i + 1].data(), 0, 0, 0xFF, 0xFF);
        std::snprintf(text, sizeof(text), "Node ID: %d", i);
        DrawDebugText(system, points[i].data(), text);
    }
    if (path->type == 1)
        DrawLine(system, points[0].data(), points[last].data(), 0, 0, 0xFF, 0xFF);
    DrawSphere(system, points[last].data(), 15.0f, kShapeMarker, 0xFF, 0xFF, 0xFF, 0x80);
    std::snprintf(text, sizeof(text), "Node ID: %d", last);
    DrawDebugText(system, points[last].data(), text);
    DrawSphere(system, path->centre, 15.0f, kShapeMarker, 0xFF, 0xFF, 0xFF, 0x80);
    std::snprintf(text, sizeof(text), "Centroid\nVar value: %f", path->lastVariableValue);
    DrawDebugText(system, path->centre, text);
    if (static_cast<uint32_t>(path->behaviour) >= 2 && closest)
        DrawSphere(system, closest, 10.0f, kShapeMarker, 0, 0, 0x90, 0xFF);
    if (position && path->closestSegment != -1)
    {
        const float below[3] = {position[0], position[1] - 1.0f, position[2]};
        DrawLine(system, points[path->closestSegment].data(), below, 0xFF, 0, 0xFF, 0xFF);
    }
}

// 0x821C1A60. Type 2 maps the position along its two points onto their values; types 3 and 4 project it onto the
// line from the centroid to the closest point, or give an end's value (-2 as -1). The Xbox warns on other types.
float R1_Audio_AudioPath_c_GetVarValue(AudioPath_c* path, const float* position)
{
    if (path->behaviour == 2)
    {
        const float first = path->nodeValues[0];
        const float second = path->nodeValues[1];
        float value;
        if (first > second)
            value = R1_Audio_AudioPath_c_ProjectOntoSegment(path, position, path->positions[1].data(),
                                                            path->positions[0].data()) * (first - second) + second;
        else
            value = R1_Audio_AudioPath_c_ProjectOntoSegment(path, position, path->positions[0].data(),
                                                            path->positions[1].data()) * (second - first) + first;
        AudioPath_DebugPrint(path, nullptr, nullptr);
        return value;
    }
    if (path->behaviour <= 2 || path->behaviour > 4)
        return 0.0f;
    float closest[3];
    AudioPath_GetClosestPoint(path, position, closest);
    if (!path->isBelowLowerEnd && !path->isAboveUpperEnd)
        return R1_Audio_AudioPath_c_ProjectOntoSegment(path, position, path->centre, closest);
    float value = path->isBelowLowerEnd ? path->lowerEndValue : path->upperEndValue;
    if (value == -2.0f)
        value = -1.0f;
    path->lastVariableValue = value;
    return value;
}

// 0x82B67178
void R1_Audio_AudioPath_c_AddRef(AudioPath_c* path)
{
    ++path->refCount;
}

// 0x82B67120. The last user of a path marked for delete deletes it.
void R1_Audio_AudioPath_c_Release(AudioPath_c* path)
{
    --path->refCount;
    if (path->refCount == 0 && path->isMarkedForDelete)
        delete path;
}

// 0x82B63878. The Xbox warns on an unknown id.
AudioPath_c* R1_Audio_AudioPathManager_c_GetAudioPath(AudioPathManager_c* manager, int32_t path)
{
    const auto it = manager->paths.find(path);
    return it != manager->paths.end() ? it->second : nullptr;
}
