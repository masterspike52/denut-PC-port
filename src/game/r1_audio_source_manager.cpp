#include "game/r1_audio_sources.h"

#include <algorithm>
#include <new>
#include <vector>

#include "game/entity.h"

namespace
{
constexpr uint32_t kNoWorkspace = 0xFFFFFFFF;

// Source -2 is whichever multi channel source plays the handle.
constexpr int32_t kMultiSoundSource = -2;

// The source a call names: a multi channel one by handle for -2, else by id.
AudioSoundSource_c* FindSource(AudioSoundSourceManager_c* manager, int32_t source, void* handle)
{
    if (source == kMultiSoundSource)
        return R1_Audio_AudioSoundSourceManager_c_FindMultiSoundSource(manager, handle);
    return R1_Audio_AudioSoundSourceManager_c_FindSoundSource(manager, source);
}

// StdSortPtr_Sort (0x82B56678) with IsFartherThan: the farthest source first.
void SortFarthestFirst(std::vector<AudioSoundSource_c*>* sources)
{
    std::stable_sort(sources->begin(), sources->end(),
                     [](AudioSoundSource_c* a, AudioSoundSource_c* b) { return a->IsFartherThan(b); });
}

// Stops the tagged sounds of the farthest candidate; true when one stopped.
bool StopFarthestCandidate(std::vector<AudioSoundSource_c*>* candidates)
{
    SortFarthestFirst(candidates);
    AudioSoundSource_c* farthest = candidates->front();
    const bool stopped = R1_Audio_AudioSoundSource_c_StopSoundWithTag(farthest, 0, true);
    R1_Audio_AudioSoundSource_c_ClearAllTags(farthest);
    return stopped;
}
} // namespace

// 0x82B58318
AudioSoundSourceManager_c::AudioSoundSourceManager_c(AudioWorkspace_c* workspace)
{
    system = AudioSystem_GetInstance();
    ownerWorkspace = workspace;
    AudioSoundSourceManager_CreateSpeakerSources(this, workspace);
}

// 0x82B57478. The Xbox leaves the priority lists and the listener infos allocated.
AudioSoundSourceManager_c::~AudioSoundSourceManager_c()
{
    for (auto it = sources.begin(); it != sources.end();)
    {
        delete it->second;
        it = sources.erase(it);
    }
    for (auto it = stoppingSources.begin(); it != stoppingSources.end();)
    {
        delete *it;
        it = stoppingSources.erase(it);
    }
}

// 0x82B531D0. The speaker sources every workspace has, on the workspace's second chain.
void AudioSoundSourceManager_CreateSpeakerSources(AudioSoundSourceManager_c* manager, AudioWorkspace_c* workspace)
{
    const int32_t chain2 = workspace->secondEffectChain;
    manager->centreSource = manager->CreateSoundSource(3);
    manager->InitSoundSource(manager->centreSource, nullptr, 0, -1, -1, chain2);
    manager->lfeSource = manager->CreateSoundSource(6);
    manager->InitSoundSource(manager->lfeSource, nullptr, 0, -1, -1, chain2);
    manager->stereoSource = manager->CreateSoundSource(2);
    manager->InitSoundSource(manager->stereoSource, nullptr, 0, -1, -1, chain2);
    manager->quadSource = manager->CreateSoundSource(4);
    manager->InitSoundSource(manager->quadSource, nullptr, 0, -1, -1, chain2);
    manager->surroundSource = manager->CreateSoundSource(5);
    manager->InitSoundSource(manager->surroundSource, nullptr, 0, -1, -1, chain2);
}

// 0x82B53078. Types: 0 point, 1 line, 2, 4 and 5 multi (2, 4 and 6 channels), 3 centre, 6 LFE.
// The Xbox warns on a type past 7; type 7 reports running out of memory.
AudioSoundSource_c* R1_Audio_AudioSoundSourceManager_c_CreateSoundSourceObject(AudioSoundSourceManager_c* manager,
                                                                               int32_t type)
{
    if (static_cast<uint32_t>(type) > 7)
        return nullptr;
    AudioWorkspace_c* workspace = manager->ownerWorkspace;
    AudioSoundSource_c* source = nullptr;
    void* memory;
    switch (type)
    {
    case 0:
        memory = R1_Audio_Alloc(sizeof(AudioSoundSource3DPoint_c));
        source = memory ? new (memory) AudioSoundSource3DPoint_c(workspace) : nullptr;
        break;
    case 1:
        memory = R1_Audio_Alloc(sizeof(AudioSoundSource3DLine_c));
        source = memory ? new (memory) AudioSoundSource3DLine_c(workspace) : nullptr;
        break;
    case 2:
        memory = R1_Audio_Alloc(sizeof(AudioSoundSourceMulti_c));
        source = memory ? new (memory) AudioSoundSourceMulti_c(workspace, 2) : nullptr;
        break;
    case 3:
        memory = R1_Audio_Alloc(sizeof(AudioSoundSourceCentre_c));
        source = memory ? new (memory) AudioSoundSourceCentre_c(workspace) : nullptr;
        break;
    case 4:
        memory = R1_Audio_Alloc(sizeof(AudioSoundSourceMulti_c));
        source = memory ? new (memory) AudioSoundSourceMulti_c(workspace, 4) : nullptr;
        break;
    case 5:
        memory = R1_Audio_Alloc(sizeof(AudioSoundSourceMulti_c));
        source = memory ? new (memory) AudioSoundSourceMulti_c(workspace, 6) : nullptr;
        break;
    case 6:
        memory = R1_Audio_Alloc(sizeof(AudioSoundSourceLFE_c));
        source = memory ? new (memory) AudioSoundSourceLFE_c(workspace) : nullptr;
        break;
    default:
        break;
    }
    if (!source)
        R1_Audio_OutOfMemory(manager->system, nullptr);
    return source;
}

// 0x82B53510. The Xbox warns when the id wraps around.
int32_t R1_Audio_AudioSoundSourceManager_c_GetNextHandleID(AudioSoundSourceManager_c* manager)
{
    return manager->nextSourceId++;
}

// 0x82B57648
int32_t AudioSoundSourceManager_c::CreateSoundSource(int32_t type)
{
    if (g_audioDisabled)
        return -1;
    AudioSoundSource_c* source = R1_Audio_AudioSoundSourceManager_c_CreateSoundSourceObject(this, type);
    if (!source)
        return -1;
    const int32_t id = R1_Audio_AudioSoundSourceManager_c_GetNextHandleID(this);
    R1_Audio_AudioSoundSource_c_SetOwnHandle(source, id);
    sources[id] = source;
    return id;
}

// 0x82B58548. The Xbox warns when the source may not be destroyed.
bool AudioSoundSourceManager_c::DestroySoundSource(int32_t source)
{
    if (!R1_Audio_AudioSoundSourceManager_c_CanDestroySoundSource(this, source))
        return false;
    return R1_Audio_AudioSoundSourceManager_c_DestroySoundSourceAlways(this, source);
}

// 0x82B57790. Moves every source it may stop to the stopping ones.
void AudioSoundSourceManager_c::DestroyAllSoundSources()
{
    for (auto it = sources.begin(); it != sources.end();)
    {
        AudioSoundSource_c* source = it->second;
        if (R1_Audio_AudioSoundSourceManager_c_CanDestroySoundSource(this, it->first) && AudioSoundSource_AllowsDestroyAll(source))
        {
            source->StopAllSounds(false);
            stoppingSources.push_back(source);
            it = sources.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

// 0x82B54298. The speaker sources and the listeners' sources stay; the Xbox warns on a null listener info.
bool R1_Audio_AudioSoundSourceManager_c_CanDestroySoundSource(AudioSoundSourceManager_c* manager, int32_t source)
{
    if (source == manager->centreSource || source == manager->lfeSource || source == manager->stereoSource ||
        source == manager->quadSource || source == manager->surroundSource)
        return false;
    for (const AudioListenerSource* info : manager->listenerSources)
    {
        if (info && info->source == source)
            return false;
    }
    return true;
}

// 0x82B576B0. The Xbox warns on an unknown id or a null source.
bool R1_Audio_AudioSoundSourceManager_c_DestroySoundSourceAlways(AudioSoundSourceManager_c* manager, int32_t source)
{
    const auto it = manager->sources.find(source);
    if (it == manager->sources.end())
        return false;
    AudioSoundSource_c* found = it->second;
    if (!found)
        return false;
    manager->sources.erase(it);
    manager->stoppingSources.push_back(found);
    return true;
}

// 0x8222D538
AudioSoundSource_c* R1_Audio_AudioSoundSourceManager_c_FindSoundSource(AudioSoundSourceManager_c* manager,
                                                                       int32_t source)
{
    const auto it = manager->sources.find(source);
    return it != manager->sources.end() ? it->second : nullptr;
}

// 0x82B55A00. Holds the cues of every playing source; true while some still had to stop.
bool AudioSoundSourceManager_SuspendSounds(AudioSoundSourceManager_c* manager)
{
    bool stopping = false;
    for (const auto& [id, source] : manager->sources)
    {
        if (source && !AudioSoundSource_SuspendCues(source))
            stopping = true;
    }
    return stopping;
}

// 0x82B55AC8. Releases the cues of every playing source.
void AudioSoundSourceManager_ResumeSounds(AudioSoundSourceManager_c* manager)
{
    for (const auto& [id, source] : manager->sources)
    {
        if (source)
            AudioSoundSource_ResumeCues(source);
    }
}

// 0x82B54D68. The 2, 4 and 6 channel sources in turn; the Xbox warns when none plays the handle.
AudioSoundSource_c* R1_Audio_AudioSoundSourceManager_c_FindMultiSoundSource(AudioSoundSourceManager_c* manager,
                                                                            void* handle)
{
    const int32_t sources[] = {manager->GetStereoSource(), manager->GetQuadSource(), manager->GetSurroundSource()};
    for (const int32_t id : sources)
    {
        const auto it = manager->sources.find(id);
        if (it != manager->sources.end() && AudioSoundSource_IsSoundPlaying(it->second, handle))
            return it->second;
    }
    return nullptr;
}

// 0x8222D6A0. The Xbox warns on a missing source, as do the setters after it.
void AudioSoundSourceManager_c::SetSoundSourcePosition(int32_t source, const float* position)
{
    if (AudioSoundSource_c* found = R1_Audio_AudioSoundSourceManager_c_FindSoundSource(this, source))
        found->SetPosition(position);
}

// 0x821CE480
void AudioSoundSourceManager_c::SetSoundSourceDirection(int32_t source, const float* direction)
{
    if (AudioSoundSource_c* found = R1_Audio_AudioSoundSourceManager_c_FindSoundSource(this, source))
        found->SetFront(direction);
}

// 0x82B55D18
void AudioSoundSourceManager_c::SetSoundSourceUp(int32_t source, const float* up)
{
    if (AudioSoundSource_c* found = R1_Audio_AudioSoundSourceManager_c_FindSoundSource(this, source))
        found->SetTop(up);
}

// 0x82B55D88
void AudioSoundSourceManager_c::SetSoundSourceVelocity(int32_t source, const float* velocity)
{
    if (AudioSoundSource_c* found = R1_Audio_AudioSoundSourceManager_c_FindSoundSource(this, source))
        found->SetVelocity(velocity);
}

// 0x82B55DF8
void AudioSoundSourceManager_c::SetSoundSourceCone(int32_t source, float innerAngle, float innerVolume,
                                                   float innerReverb, float innerLpf, float outerAngle,
                                                   float outerVolume, float outerReverb, float outerLpf)
{
    if (AudioSoundSource_c* found = R1_Audio_AudioSoundSourceManager_c_FindSoundSource(this, source))
        found->SetCone(innerAngle, innerVolume, innerReverb, innerLpf, outerAngle, outerVolume, outerReverb,
                       outerLpf);
}

// 0x82B55BE8. Path -1 is none.
void AudioSoundSourceManager_c::InitSoundSource(int32_t source, const float* position, uint32_t flags, int32_t path,
                                     int32_t chain, int32_t chain2)
{
    AudioSoundSource_c* found = R1_Audio_AudioSoundSourceManager_c_FindSoundSource(this, source);
    if (!found)
        return;
    AudioPath_c* audioPath = nullptr;
    if (path != -1)
        audioPath = R1_Audio_AudioPathManager_c_GetAudioPath(
            static_cast<AudioPathManager_c*>(AudioWorkspace_GetPathManager(ownerWorkspace)), path);
    found->Init(position, flags, audioPath, chain, chain2);
}

// 0x82B55C68
void AudioSoundSourceManager_c::SetSoundSourceEntity(int32_t source, Entity* entity, int32_t index)
{
    if (AudioSoundSource_c* found = R1_Audio_AudioSoundSourceManager_c_FindSoundSource(this, source))
        found->SetEntity(entity, index);
}

// 0x82B55CC0
void AudioSoundSourceManager_c::GetSoundSourceEntity(int32_t source, Entity** entity, int32_t* index)
{
    if (AudioSoundSource_c* found = R1_Audio_AudioSoundSourceManager_c_FindSoundSource(this, source))
        found->GetEntity(entity, index);
}

// 0x82B54A08. Every source following the entity stops and lets go of it.
void AudioSoundSourceManager_c::StopEntitySounds(const Entity* entity)
{
    if (!entity)
        return;
    for (const auto& [id, source] : sources)
    {
        if (source->IsFollowingEntity(entity))
        {
            source->StopAllSounds(false);
            source->SetEntity(nullptr, -1);
        }
    }
    for (AudioSoundSource_c* source : stoppingSources)
    {
        if (source->IsFollowingEntity(entity))
        {
            source->StopAllSounds(false);
            source->SetEntity(nullptr, -1);
        }
    }
}

// 0x82B55260. The Xbox warns on a null source.
void AudioSoundSourceManager_c::PauseAll(bool pause)
{
    if (static_cast<bool>(isPaused) == pause)
        return;
    for (const auto& [id, source] : sources)
    {
        if (source)
            R1_Audio_AudioSoundSource_c_PauseAllSounds(source, pause);
    }
    isPaused = pause;
}

// 0x82B553E8. The Xbox warns on a missing source.
void AudioSoundSourceManager_c::SetSoundSourceVolume(int32_t source, float volume)
{
    AudioSoundSource_c* found = R1_Audio_AudioSoundSourceManager_c_FindSoundSource(this, source);
    if (!found)
        return;
    AudioSoundSource_SetVolume(found, volume);
    R1_Audio_AudioSoundSource_c_UpdateAllSoundVolumes(found);
}

// 0x82B55460. The Xbox warns on a missing source.
float AudioSoundSourceManager_c::GetSoundSourceVolume(int32_t source)
{
    AudioSoundSource_c* found = R1_Audio_AudioSoundSourceManager_c_FindSoundSource(this, source);
    return found ? AudioSoundSource_GetVolume(found) : 0.0f;
}

// 0x82B53378
void* AudioSoundSourceManager_c::PlaySoundOnSource(int32_t source, uint32_t cue, uint16_t flags, float delay, int32_t angle)
{
    void* handle = PrepareSound(source, cue, flags, delay, angle);
    if (handle != kNoSound)
        PlayPreparedSound(source, &handle);
    return handle;
}

// 0x82B585A0. A 3d source first makes room among the 3d sounds; the Xbox warns on an unknown or null source.
void* AudioSoundSourceManager_c::PrepareSound(int32_t source, uint32_t cue, uint16_t flags, float delay,
                                              int32_t angle)
{
    if (g_audioDisabled)
        return kNoSound;
    const auto it = sources.find(source);
    if (it == sources.end() || !it->second)
        return kNoSound;
    AudioSoundSource_c* found = it->second;

    bool room = true;
    bool listed = false;
    int32_t priority = -1;
    if (found->Is3d())
    {
        if (AudioCueInfo_c* info = R1_Audio_AudioSystem_c_GetCueInfo(system, cue))
        {
            priority = static_cast<int32_t>(info->priority);
            const bool steal = info->unkDC == -1;
            room = AudioSoundSourceManager_MakeRoomForSound(this, found, priority, steal);
            listed = room && !steal;
        }
    }
    if (!room)
        return kNoSound;

    bool created = true;
    void* handle = found->PrepareSound(cue, flags, delay, angle, &created);
    if (handle != kNoSound && created)
    {
        AudioSoundSourceManager_RegisterSoundID(this, cue);
        handleSources[handle] = source;
    }
    if (listed)
        R1_Audio_AudioSoundSourceManager_c_AddSoundToPriorityLists(this, source, handle, priority);
    return handle;
}

// 0x82B587A0. A point source of its own that the manager deletes once its sounds end.
// The Xbox leaks the source when the cue is unknown.
void AudioSoundSourceManager_c::PlayOneShotSound(uint32_t cue, const float* position, int32_t chain, int32_t chain2,
                                     uint32_t sourceFlags, uint16_t flags, float delay, int32_t angle)
{
    if (g_audioDisabled)
        return;
    void* memory = R1_Audio_Alloc(sizeof(AudioSoundSource3DPoint_c));
    AudioSoundSource3DPoint_c* source = memory ? new (memory) AudioSoundSource3DPoint_c(ownerWorkspace) : nullptr;
    if (!source)
    {
        R1_Audio_OutOfMemory(system, nullptr);
        return;
    }
    const int32_t id = R1_Audio_AudioSoundSourceManager_c_GetNextHandleID(this);
    R1_Audio_AudioSoundSource_c_SetOwnHandle(source, id);
    AudioSoundSource_SetDeletesWhenSilent(source, 1);
    source->Init(position, sourceFlags, nullptr, chain, chain2);

    AudioCueInfo_c* info = R1_Audio_AudioSystem_c_GetCueInfo(system, cue);
    if (!info)
        return;
    const int32_t priority = static_cast<int32_t>(info->priority);
    const bool steal = info->unkDC == -1;
    const bool room = AudioSoundSourceManager_MakeRoomForSound(this, source, priority, steal);
    if (!room)
    {
        delete source;
        return;
    }

    bool created = true;
    void* handle = source->PrepareSound(cue, flags, delay, angle, &created);
    if (handle != kNoSound)
    {
        R1_Audio_AudioSoundSource_c_PlayPreparedSound(source, &handle);
        if (handle != kNoSound && created)
        {
            AudioSoundSourceManager_RegisterSoundID(this, cue);
            handleSources[handle] = id;
        }
    }
    if (!steal)
        R1_Audio_AudioSoundSourceManager_c_AddSoundToPriorityLists(this, id, handle, priority);
    sources[id] = source;
}

// 0x82B533E8. The speaker source for the cue's channels; kind 3 asks for the centre speaker. The Xbox warns on
// another channel count, and for kind 6 calls GetLfeSource and plays on the 2 channel source anyway.
void* R1_Audio_AudioSoundSourceManager_c_PrepareSoundMultiDispatcher(AudioSoundSourceManager_c* manager, uint32_t cue,
                                                                    uint16_t flags, float delay, int32_t angle,
                                                                    int32_t kind)
{
    if (g_audioDisabled)
        return kNoSound;
    AudioCueInfo_c* info = R1_Audio_AudioSystem_c_GetCueInfo(manager->system, cue);
    if (!info)
        return kNoSound;
    int32_t source;
    switch (info->channelCount)
    {
    case 1:
        if (kind == 3)
        {
            source = manager->GetCentreSource();
        }
        else
        {
            if (kind == 6)
                manager->GetLfeSource();
            source = manager->GetStereoSource();
        }
        break;
    case 2:
        source = manager->GetStereoSource();
        break;
    case 4:
        source = manager->GetQuadSource();
        break;
    case 6:
        source = manager->GetSurroundSource();
        break;
    default:
        return kNoSound;
    }
    if (source == -1)
        return kNoSound;
    return manager->PrepareSound(source, cue, flags, delay, angle);
}

// 0x82B562C0
void* AudioSoundSourceManager_PlaySoundMultiDispatcher(AudioSoundSourceManager_c* manager, uint32_t cue, uint16_t flags, float delay,
                           int32_t angle, int32_t kind)
{
    void* handle = R1_Audio_AudioSoundSourceManager_c_PrepareSoundMultiDispatcher(manager, cue, flags, delay, angle,
                                                                                 kind);
    if (handle == kNoSound)
        return handle;
    manager->PlayPreparedSound(R1_Audio_AudioSoundSourceManager_c_FindSourceIdByHandle(manager, handle), &handle);
    return handle;
}

// 0x82B566D0
void* AudioSoundSourceManager_c::PlaySoundMulti(uint32_t cue, uint16_t flags, float delay, int32_t angle)
{
    return AudioSoundSourceManager_PlaySoundMultiDispatcher(this, cue, flags, delay, angle, 9);
}

// 0x82B53620
void* AudioSoundSourceManager_c::PrepareSoundMulti(uint32_t cue, uint16_t flags, float delay, int32_t angle)
{
    return R1_Audio_AudioSoundSourceManager_c_PrepareSoundMultiDispatcher(this, cue, flags, delay, angle, 9);
}

// 0x82B566D8
void* AudioSoundSourceManager_c::PlaySoundCentreChannel(uint32_t cue, uint16_t flags, float delay, int32_t angle)
{
    return AudioSoundSourceManager_PlaySoundMultiDispatcher(this, cue, flags, delay, angle, 3);
}

// 0x82B53628
void* AudioSoundSourceManager_c::PrepareSoundCentreChannel(uint32_t cue, uint16_t flags, float delay, int32_t angle)
{
    return R1_Audio_AudioSoundSourceManager_c_PrepareSoundMultiDispatcher(this, cue, flags, delay, angle, 3);
}

// 0x82B566E0
void* AudioSoundSourceManager_c::PlaySoundLfeChannel(uint32_t cue, uint16_t flags, float delay, int32_t angle)
{
    return AudioSoundSourceManager_PlaySoundMultiDispatcher(this, cue, flags, delay, angle, 6);
}

// 0x82B53630
void* AudioSoundSourceManager_c::PrepareSoundLfeChannel(uint32_t cue, uint16_t flags, float delay, int32_t angle)
{
    return R1_Audio_AudioSoundSourceManager_c_PrepareSoundMultiDispatcher(this, cue, flags, delay, angle, 6);
}

// 0x82B543D8. Plays on the source of the listener closest to the position, else on the centre speaker.
// The Xbox warns on a null listener info.
void AudioSoundSourceManager_c::PlaySoundCentreChannelSpecial(uint32_t cue, uint16_t flags, float delay,
                                                              int32_t angle, const float* position, int32_t* source,
                                                              void** handle)
{
    if (g_audioDisabled)
        return;
    *source = -1;
    float closest = 3.4028235e38f;
    for (const AudioListenerSource* info : listenerSources)
    {
        if (!info)
            continue;
        const float* listener = ownerWorkspace->listenerManager->GetListenerPosition(info->listener);
        if (!listener)
            continue;
        const float x = listener[0] - position[0];
        const float y = listener[1] - position[1];
        const float z = listener[2] - position[2];
        const float distance = x * x + y * y + z * z;
        if (distance < closest)
        {
            closest = distance;
            *source = info->source;
        }
    }
    if (*source == -1)
        *source = centreSource;
    *handle = PlaySoundOnSource(*source, cue, flags, delay, angle);
}

// 0x82B55EA8
void AudioSoundSourceManager_c::PlayPreparedSound(int32_t source, void** handle)
{
    if (AudioSoundSource_c* found = FindSource(this, source, *handle))
        R1_Audio_AudioSoundSource_c_PlayPreparedSound(found, handle);
}

// 0x82B54CA0
void AudioSoundSourceManager_c::StopAllSounds(bool immediate)
{
    for (const auto& [id, source] : sources)
    {
        if (source)
            source->StopAllSounds(immediate);
    }
}

// 0x82B55EF8. False when the source is unknown.
bool AudioSoundSourceManager_c::StopSound(int32_t source, void* handle, bool immediate)
{
    AudioSoundSource_c* found = FindSource(this, source, handle);
    return found ? found->StopSound(handle, immediate) : false;
}

// 0x82B55F68. The Xbox warns on a missing source.
void AudioSoundSourceManager_c::PauseSound(int32_t source, void* handle, bool pause)
{
    if (AudioSoundSource_c* found = FindSource(this, source, handle))
        found->PauseSound(handle, pause);
}

// 0x82B55FD8
bool R1_Audio_AudioSoundSourceManager_c_IsSoundPaused(AudioSoundSourceManager_c* manager, int32_t source,
                                                      void* handle)
{
    AudioSoundSource_c* found = FindSource(manager, source, handle);
    return found ? found->IsSoundPaused(handle) : false;
}

// 0x82B54F90. The Xbox warns on a missing source.
void* AudioSoundSourceManager_c::FindSoundByID(int32_t source, uint32_t cue)
{
    AudioSoundSource_c* found = R1_Audio_AudioSoundSourceManager_c_FindSoundSource(this, source);
    return found ? R1_Audio_AudioSoundSource_c_GetSoundHandle(found, cue) : kNoSound;
}

// 0x82B54FE8. The cue's sounds on the sources, and on the listener's source unless it is -1.
// The Xbox warns on a -1 id or a missing source.
int32_t AudioSoundSourceManager_c::GetSoundInstancesNum(const std::vector<int32_t>* sources, uint32_t cue,
                                                        int32_t listener, bool stopping)
{
    int32_t count = 0;
    const auto add = [&](int32_t id) {
        if (AudioSoundSource_c* found = R1_Audio_AudioSoundSourceManager_c_FindSoundSource(this, id))
            count += stopping ? R1_Audio_AudioSoundSource_c_GetStoppingSoundInstances(found, cue)
                              : R1_Audio_AudioSoundSource_c_GetPlayingSoundInstances(found, cue);
    };
    for (const int32_t id : *sources)
    {
        if (id != -1)
            add(id);
    }
    if (listener != -1)
        add(GetListenerSoundSource(listener));
    return count;
}

// 0x82B55188. The Xbox warns on a missing source.
bool AudioSoundSourceManager_c::IsSoundPlaying(int32_t source, void* handle)
{
    AudioSoundSource_c* found = FindSource(this, source, handle);
    return found ? AudioSoundSource_IsSoundPlaying(found, handle) : false;
}

// 0x821E1738. The Xbox warns on a missing source.
void AudioSoundSourceManager_c::SetSoundVolume(int32_t source, void* handle, float volume)
{
    if (AudioSoundSource_c* found = FindSource(this, source, handle))
        AudioSoundSource_SetSoundVolume(found, handle, volume);
}

// 0x821E16A0. The cue's volume, scaled by its source's and its workspace's, following loud sources to the cue.
void AudioSoundSource_SetSoundVolume(AudioSoundSource_c* source, void* handle, float volume)
{
    AudioCueInstance_c* cue;
    while (!(cue = R1_Audio_AudioSoundSource_c_FindCueInstance(source, handle)))
    {
        source = R1_Audio_AudioSoundSource_c_FindLoudSoundSource(source, handle);
        if (!source)
            return;
    }
    float workspace = 1.0f;
    if (source->workspaceId != kNoWorkspace)
        workspace = AudioWorkspaceManager_GetInstance()->GetVolume(source->workspaceId);
    AudioCueInstance_SetVolume(cue, source->volume * workspace * volume);
}

// 0x82B55358. The Xbox warns on a missing source.
float AudioSoundSourceManager_c::GetSoundVolume(int32_t source, void* handle)
{
    AudioSoundSource_c* found = FindSource(this, source, handle);
    return found ? R1_Audio_AudioSoundSource_c_GetSoundVolume(found, handle) : 0.0f;
}

// 0x822231D0. The Xbox warns on a missing source.
void AudioSoundSourceManager_c::SetSliderValue(int32_t source, void* handle, const char* name, float value)
{
    if (AudioSoundSource_c* found = FindSource(this, source, handle))
        AudioSoundSource_SetSliderValue(found, handle, name, value);
}

// 0x82223168. Follows loud sources to the cue.
void AudioSoundSource_SetSliderValue(AudioSoundSource_c* source, void* handle,
                                                              const char* name, float value)
{
    AudioCueInstance_c* cue;
    while (!(cue = R1_Audio_AudioSoundSource_c_FindCueInstance(source, handle)))
    {
        source = R1_Audio_AudioSoundSource_c_FindLoudSoundSource(source, handle);
        if (!source)
            return;
    }
    R1_Audio_AudioCueInstance_c_SetSliderValue(cue, name, value);
}

// 0x82B55540
float AudioSoundSourceManager_c::GetSliderValue(int32_t source, void* handle, const char* name)
{
    AudioSoundSource_c* found = FindSource(this, source, handle);
    return found ? R1_Audio_AudioSoundSource_c_GetSliderValue(found, handle, name) : 0.0f;
}

// 0x82B55750
int32_t AudioSoundSourceManager_c::GetCueSoundCount(uint32_t cue)
{
    const auto it = cueCounts.find(cue);
    return it != cueCounts.end() ? it->second : 0;
}

// 0x82B557F0. The Xbox warns on a missing source.
void AudioSoundSourceManager_c::GetSoundName(int32_t source, void* handle, std::string* out)
{
    if (AudioSoundSource_c* found = FindSource(this, source, handle))
        R1_Audio_AudioSoundSource_c_GetSoundName(found, handle, out);
}

// 0x82B555B8
float AudioSoundSourceManager_c::GetSoundDuration(int32_t source, void* handle)
{
    AudioSoundSource_c* found = FindSource(this, source, handle);
    return found ? R1_Audio_AudioSoundSource_c_GetSoundDuration(found, handle) : 0.0f;
}

// 0x82B558B0
void AudioSoundSourceManager_c::SetOnStopped(int32_t source, void* handle, AudioCueCallback callback, void* context)
{
    if (AudioSoundSource_c* found = FindSource(this, source, handle))
        AudioSoundSource_SetOnStopped(found, handle, callback, context);
}

// 0x82B55900
void AudioSoundSourceManager_c::SetOnPrepared(int32_t source, void* handle, AudioCueCallback callback, void* context)
{
    if (AudioSoundSource_c* found = FindSource(this, source, handle))
        AudioSoundSource_SetOnPrepared(found, handle, callback, context);
}

// 0x82B55950
void AudioSoundSourceManager_c::SetOnMarker(int32_t source, void* handle, AudioCueMarkerCallback callback, void* context)
{
    if (AudioSoundSource_c* found = FindSource(this, source, handle))
        AudioSoundSource_SetOnMarker(found, handle, callback, context);
}

// 0x82B5D2E8
void AudioSoundSource_SetOnStopped(AudioSoundSource_c* source, void* handle, AudioCueCallback callback, void* context)
{
    if (AudioCueInstance_c* cue = R1_Audio_AudioSoundSource_c_FindCueInstance(source, handle))
        AudioCueInstance_SetOnStopped(cue, callback, context);
}

// 0x82B5D338
void AudioSoundSource_SetOnPrepared(AudioSoundSource_c* source, void* handle, AudioCueCallback callback, void* context)
{
    if (AudioCueInstance_c* cue = R1_Audio_AudioSoundSource_c_FindCueInstance(source, handle))
        AudioCueInstance_SetOnPrepared(cue, callback, context);
}

// 0x82B5D388
void AudioSoundSource_SetOnMarker(AudioSoundSource_c* source, void* handle, AudioCueMarkerCallback callback,
                               void* context)
{
    if (AudioCueInstance_c* cue = R1_Audio_AudioSoundSource_c_FindCueInstance(source, handle))
        AudioCueInstance_SetOnMarker(cue, callback, context);
}

// 0x82B5A1E0
void AudioCueInstance_SetOnStopped(AudioCueInstance_c* cue, AudioCueCallback callback, void* context)
{
    cue->onStopped = callback;
    cue->onStoppedContext = context;
}

// 0x82B5A1D0
void AudioCueInstance_SetOnPrepared(AudioCueInstance_c* cue, AudioCueCallback callback, void* context)
{
    cue->onPrepared = callback;
    cue->onPreparedContext = context;
}

// 0x82B5A1F0
void AudioCueInstance_SetOnMarker(AudioCueInstance_c* cue, AudioCueMarkerCallback callback, void* context)
{
    cue->onMarker = callback;
    cue->onMarkerContext = context;
}

// 0x82B57AE0. The Xbox warns on a null listener info.
void AudioSoundSourceManager_c::UnregisterAllListeners()
{
    for (auto it = listenerSources.begin(); it != listenerSources.end();)
    {
        if (AudioListenerSource* info = *it)
        {
            R1_Audio_AudioSoundSourceManager_c_DestroySoundSourceAlways(this, info->source);
            AudioSpecialEffect_dtor(info);
        }
        it = listenerSources.erase(it);
    }
}

// 0x82B546A0. -1 when the listener has none; the Xbox warns on a null listener info.
int32_t AudioSoundSourceManager_c::GetListenerSoundSource(int32_t listener)
{
    for (const AudioListenerSource* info : listenerSources)
    {
        if (info && info->listener == listener)
            return info->source;
    }
    return -1;
}

// 0x82B55660. Moves a playing sound to another source; the Xbox warns when a source is missing or the target is -2.
void AudioSoundSourceManager_c::TransferSound(void* handle, int32_t source, int32_t target)
{
    AudioSoundSource_c* from = FindSource(this, source, handle);
    if (!from || !AudioSoundSource_IsSoundPlaying(from, handle) || target == kMultiSoundSource)
        return;
    if (AudioSoundSource_c* to = R1_Audio_AudioSoundSourceManager_c_FindSoundSource(this, target))
        AudioSoundSource_TransferSound(from, handle, to);
}

// 0x82B57BD8. A new priority and its empty sound list; the Xbox warns when it exists.
void AudioSoundSourceManager_c::AddPriority(int32_t priority)
{
    if (std::find(priorities.begin(), priorities.end(), priority) != priorities.end())
        return;
    priorities.push_back(priority);
    std::sort(priorities.begin(), priorities.end());
    auto* sounds = new (std::nothrow) std::vector<AudioPrioritySound*>();
    if (!sounds)
    {
        R1_Audio_OutOfMemory(system, nullptr);
        return;
    }
    prioritySounds.insert({priority, sounds});
    if (priority < lowestPriority || lowestPriority == -1)
        lowestPriority = priority;
    if (priority > highestPriority || highestPriority == -1)
        highestPriority = priority;
}

// 0x8222D5D8. 0 when the source is unknown.
int32_t AudioSoundSourceManager_c::GetSoundState(int32_t source, void* handle)
{
    AudioSoundSource_c* found = FindSource(this, source, handle);
    return found ? AudioSoundSource_GetSoundState(found, handle) : 0;
}

// 0x8222D630. The cue's state, following loud sources to it; 0 when none has it.
int32_t AudioSoundSource_GetSoundState(AudioSoundSource_c* source, void* handle)
{
    while (source)
    {
        if (AudioCueInstance_c* cue = R1_Audio_AudioSoundSource_c_FindCueInstance(source, handle))
            return cue->state;
        source = R1_Audio_AudioSoundSource_c_FindLoudSoundSource(source, handle);
    }
    return 0;
}

// 0x821F0A80
void AudioSoundSourceManager_c::ForgetCluster(int32_t cluster)
{
    for (const auto& [id, source] : sources)
        source->ForgetCluster(cluster);
}

// 0x82B547A8. The active cues of the 3d sources; the Xbox warns on a null source.
int32_t R1_Audio_AudioSoundSourceManager_c_Get3DSoundsNum(AudioSoundSourceManager_c* manager)
{
    int32_t count = 0;
    for (const auto& [id, source] : manager->sources)
    {
        if (source && source->Is3d())
            count += R1_Audio_AudioSoundSource_c_CountActiveCues(source);
    }
    return count;
}

// 0x82B54598. The Xbox warns on a null listener info.
bool R1_Audio_AudioSoundSourceManager_c_IsListenerRegistered(AudioSoundSourceManager_c* manager, int32_t listener)
{
    for (const AudioListenerSource* info : manager->listenerSources)
    {
        if (info && info->listener == listener)
            return true;
    }
    return false;
}

// 0x82B572B0. Tags 0 on each sound of the priority's list that has no loud source and adds its source.
// The Xbox warns on an unknown priority or a null entry.
void R1_Audio_AudioSoundSourceManager_c_FindStopCandidates(AudioSoundSourceManager_c* manager, int32_t priority,
                                                           std::vector<AudioSoundSource_c*>* out, bool, bool, bool)
{
    const auto it = manager->prioritySounds.find(priority);
    if (it == manager->prioritySounds.end() || !it->second)
        return;
    for (const AudioPrioritySound* sound : *it->second)
    {
        if (!sound)
            continue;
        AudioSoundSource_c* source = R1_Audio_AudioSoundSourceManager_c_FindSoundSource(manager, sound->source);
        if (source && !R1_Audio_AudioSoundSource_c_HasLoudSoundSource(source, sound->handle))
        {
            R1_Audio_AudioSoundSource_c_TagSound(source, sound->handle, 0);
            out->push_back(source);
        }
    }
}

// 0x82B57ED0. Room for one more 3d sound: stops the farthest sound of each higher priority, from the highest down,
// then with steal one of the same priority. The Xbox traps when every priority is higher; the loop stops there.
bool AudioSoundSourceManager_MakeRoomForSound(AudioSoundSourceManager_c* manager, AudioSoundSource_c* source, int32_t priority,
                            bool steal)
{
    (void)source;
    const int32_t limit = manager->system->max3dSounds;
    if (limit <= 0 || R1_Audio_AudioSoundSourceManager_c_Get3DSoundsNum(manager) < limit)
        return true;

    bool room = false;
    std::vector<AudioSoundSource_c*> candidates;
    if (manager->highestPriority > priority)
    {
        for (size_t i = manager->priorities.size(); i-- > 0;)
        {
            const int32_t higher = manager->priorities[i];
            if (higher <= priority)
                break;
            R1_Audio_AudioSoundSourceManager_c_FindStopCandidates(manager, higher, &candidates, false, false, false);
            if (!candidates.empty())
                room = StopFarthestCandidate(&candidates);
        }
    }
    if (!room && steal)
    {
        R1_Audio_AudioSoundSourceManager_c_FindStopCandidates(manager, priority, &candidates, false, false, false);
        if (!candidates.empty())
            room = StopFarthestCandidate(&candidates);
    }
    return room;
}

// 0x82B58240
void AudioSoundSourceManager_RegisterSoundID(AudioSoundSourceManager_c* manager, uint32_t cue)
{
    ++manager->cueCounts[cue];
    ++manager->soundCount;
}

// 0x82B57DB8. Only while the system limits the 3d sounds; the Xbox warns on an unknown priority or a null list.
void R1_Audio_AudioSoundSourceManager_c_AddSoundToPriorityLists(AudioSoundSourceManager_c* manager, int32_t source,
                                                                void* handle, int32_t priority)
{
    if (priority == -1 || manager->system->max3dSounds <= 0)
        return;
    const auto it = manager->prioritySounds.find(priority);
    if (it == manager->prioritySounds.end() || !it->second)
        return;
    auto* sound = static_cast<AudioPrioritySound*>(R1_Audio_Alloc(sizeof(AudioPrioritySound)));
    if (!sound)
    {
        R1_Audio_OutOfMemory(manager->system, nullptr);
        return;
    }
    sound->source = source;
    sound->handle = handle;
    it->second->push_back(sound);
}

// 0x82263490. The Xbox warns on an unknown id or a count already at 0.
void R1_Audio_AudioSoundSourceManager_c_UnregisterSoundID(AudioSoundSourceManager_c* manager, uint32_t cue)
{
    const auto it = manager->cueCounts.find(cue);
    if (it == manager->cueCounts.end() || it->second <= 0)
        return;
    --it->second;
    --manager->soundCount;
    if (it->second == 0)
        manager->cueCounts.erase(it);
}

// 0x821CAA40
void AudioSoundSourceManager_ForgetSoundHandle(AudioSoundSourceManager_c* manager, const void* handle)
{
    const auto it = manager->handleSources.find(handle);
    if (it != manager->handleSources.end())
        manager->handleSources.erase(it);
}

// 0x82222BC8. Updates each source and deletes the one-shot ones with nothing left; the Xbox warns on a null source.
void R1_Audio_AudioSoundSourceManager_c_UpdatePlayingSoundSources(AudioSoundSourceManager_c* manager)
{
    for (auto it = manager->sources.begin(); it != manager->sources.end();)
    {
        AudioSoundSource_c* source = it->second;
        bool done = false;
        if (source)
        {
            source->Update();
            done = AudioSoundSource_DeletesWhenSilent(source) && !source->HasSounds();
        }
        if (done)
        {
            delete source;
            it = manager->sources.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

// 0x821CADA0. Deletes each stopping source once it has nothing left.
// The Xbox warns on a null entry and never moves past it, as here.
void R1_Audio_AudioSoundSourceManager_c_UpdateStoppingSoundSources(AudioSoundSourceManager_c* manager)
{
    for (auto it = manager->stoppingSources.begin(); it != manager->stoppingSources.end();)
    {
        AudioSoundSource_c* source = *it;
        if (!source)
            continue;
        source->Update();
        if (source->HasSounds())
        {
            ++it;
            continue;
        }
        delete source;
        it = manager->stoppingSources.erase(it);
    }
}

// 0x82251090
void AudioSoundSourceManager_UpdateAll(AudioSoundSourceManager_c* manager)
{
    R1_Audio_AudioSoundSourceManager_c_UpdatePlayingSoundSources(manager);
    R1_Audio_AudioSoundSourceManager_c_UpdateStoppingSoundSources(manager);
}

// 0x82B554C8. The Xbox warns on a missing source.
void R1_Audio_AudioSoundSourceManager_c_UpdateSoundVolume(AudioSoundSourceManager_c* manager, int32_t source,
                                                          void* handle)
{
    if (AudioSoundSource_c* found = FindSource(manager, source, handle))
        R1_Audio_AudioSoundSource_c_UpdateSoundVolume(found, handle);
}

// 0x82B559A0
void R1_Audio_AudioSoundSourceManager_c_EnableLowPassFiltering(AudioSoundSourceManager_c* manager, int32_t source,
                                                               void* handle, bool enable)
{
    if (AudioSoundSource_c* found = FindSource(manager, source, handle))
        R1_Audio_AudioSoundSource_c_EnableLowPassFiltering(found, handle, enable);
}

// 0x82B54890
void AudioSoundSourceManager_DebugPrintCues(AudioSoundSourceManager_c* manager, bool text, bool draw)
{
    for (const auto& [id, source] : manager->sources)
        source->DebugPrintCues(text, draw);
}

// 0x82B578D8. A centre speaker source for the listener; the Xbox warns when it is registered or the source fails.
bool R1_Audio_AudioSoundSourceManager_c_RegisterListener(AudioSoundSourceManager_c* manager, int32_t listener)
{
    if (R1_Audio_AudioSoundSourceManager_c_IsListenerRegistered(manager, listener))
        return false;
    auto* info = static_cast<AudioListenerSource*>(R1_Audio_Alloc(sizeof(AudioListenerSource)));
    if (!info)
    {
        R1_Audio_OutOfMemory(manager->system, nullptr);
        return false;
    }
    info->listener = listener;
    info->source = manager->CreateSoundSource(3);
    if (info->source == -1)
    {
        AudioSpecialEffect_dtor(info);
        return false;
    }
    R1_Audio_AudioSoundSourceManager_c_SetSoundSourceListener(manager, info->source, listener);
    manager->listenerSources.push_back(info);
    return true;
}

// 0x82B579B0. The Xbox warns on a null listener info.
bool R1_Audio_AudioSoundSourceManager_c_UnregisterListener(AudioSoundSourceManager_c* manager, int32_t listener)
{
    for (auto it = manager->listenerSources.begin(); it != manager->listenerSources.end(); ++it)
    {
        AudioListenerSource* info = *it;
        if (info && info->listener == listener)
        {
            R1_Audio_AudioSoundSourceManager_c_DestroySoundSourceAlways(manager, info->source);
            AudioSpecialEffect_dtor(info);
            manager->listenerSources.erase(it);
            return true;
        }
    }
    return false;
}

// 0x82B551F0. The Xbox warns on a missing source.
void R1_Audio_AudioSoundSourceManager_c_SetSoundSourceListener(AudioSoundSourceManager_c* manager, int32_t source,
                                                               int32_t listener)
{
    if (AudioSoundSource_c* found = R1_Audio_AudioSoundSourceManager_c_FindSoundSource(manager, source))
        found->SetListener(listener);
}

// 0x82B55858. -1 when the source is unknown.
int32_t AudioSoundSourceManager_GetSoundCueId(AudioSoundSourceManager_c* manager, int32_t source, const void* handle)
{
    void* sound = const_cast<void*>(handle);
    AudioSoundSource_c* found = FindSource(manager, source, sound);
    return found ? AudioSoundSource_GetSoundCueId(found, sound) : -1;
}

// 0x82B5DC10. -1 when the source has no such cue.
int32_t AudioSoundSource_GetSoundCueId(AudioSoundSource_c* source, void* handle)
{
    AudioCueInstance_c* cue = R1_Audio_AudioSoundSource_c_FindCueInstance(source, handle);
    return cue ? static_cast<int32_t>(cue->cueId) : -1; // 0x82A69490 reads cueId
}

// 0x821D2480. A cluster on the voices the ids name, with the manager's volume voice sends; -1 when it fails.
// The Xbox counts the id even then and leaks the cluster; it warns on the failure.
int32_t R1_Audio_AudioSubmixVoiceManager_c_CreateCluster(AudioSubmixVoiceManager_c* manager, const int32_t* ids,
                                                         const int32_t* idsEnd, int32_t listener, uint32_t reverb,
                                                         int32_t channels, uint8_t stage, int32_t chain)
{
    void* memory = R1_Audio_Alloc(sizeof(AudioCluster_c));
    AudioCluster_c* cluster = memory ? new (memory) AudioCluster_c(manager->workspace) : nullptr;
    if (!cluster)
    {
        R1_Audio_OutOfMemory(manager->system, nullptr);
        return -1;
    }
    int32_t id = -1;
    std::vector<AudioSubmixVoice_c*> voices;
    R1_Audio_AudioSubmixVoiceManager_c_FindConnectVoices(manager, ids, idsEnd, listener, reverb, &voices);
    if (cluster->Create(&voices, channels, stage, chain, manager->volumeVoiceSends, manager->volumeVoiceLevels, &manager->noSpecialEffect))
    {
        cluster->SetReverb(static_cast<int32_t>(reverb));
        id = manager->nextVoiceId;
        manager->clusters[id] = cluster;
    }
    ++manager->nextVoiceId;
    return id;
}

// 0x821EEFC0. The cluster's position, null when it is unknown.
const float* AudioCluster_GetPositionById(AudioSubmixVoiceManager_c* manager, int32_t cluster)
{
    AudioCluster_c* found = R1_Audio_AudioSubmixVoiceManager_c_FindCluster(manager, cluster);
    return found ? found->position : nullptr;
}

// 0x82230950. A sound's position joins the sum; a cluster of several sounds has no velocity.
void AudioCluster_AddSound(AudioCluster_c* cluster, const float* position)
{
    cluster->positionSum[0] += position[0];
    cluster->positionSum[1] += position[1];
    cluster->positionSum[2] += position[2];
    ++cluster->soundCount;
    cluster->velocity[0] = 0.0f;
    cluster->velocity[1] = 0.0f;
    cluster->velocity[2] = 0.0f;
}

// 0x822308E0
void AudioSubmixVoiceManager_AddSoundToCluster(AudioSubmixVoiceManager_c* manager, int32_t cluster,
                                                             const float* position, float distance, int32_t listener)
{
    AudioCluster_c* found = R1_Audio_AudioSubmixVoiceManager_c_FindCluster(manager, cluster);
    if (!found)
        return;
    AudioCluster_AddSound(found, position);
    found->ExtendMaxDistance(distance);
    found->SetListener(listener);
}

// 0x82256858
void AudioSubmixVoiceManager_AddSoundToNewCluster(AudioSubmixVoiceManager_c* manager,
                                                                      int32_t cluster, const float* position,
                                                                      float distance, int32_t listener,
                                                                      uint32_t workspace)
{
    AudioCluster_c* found = R1_Audio_AudioSubmixVoiceManager_c_FindCluster(manager, cluster);
    if (!found)
        return;
    AudioCluster_AddSound(found, position);
    found->ExtendMaxDistance(distance);
    found->SetListener(listener);
    found->workspaceId = static_cast<int32_t>(workspace);
}

// 0x82251E20. A lone sound's emitter.
void AudioSubmixVoiceManager_SetClusterEmitter(AudioSubmixVoiceManager_c* manager,
                                                                      int32_t cluster, const float* velocity,
                                                                      const float* front, const float* top,
                                                                      const X3DAudioCone* cone, float radius)
{
    AudioCluster_c* found = R1_Audio_AudioSubmixVoiceManager_c_FindCluster(manager, cluster);
    if (!found)
        return;
    std::copy(velocity, velocity + 3, found->velocity);
    std::copy(front, front + 3, found->front);
    std::copy(top, top + 3, found->top);
    found->cone = *cone;
    found->SetEmitterRadius(radius);
}

// 0x82B60AB8. The cluster's sounds at the last reset, 0 when it is unknown.
int32_t AudioSubmixVoiceManager_GetClusterSoundCount(AudioSubmixVoiceManager_c* manager,
                                                                         int32_t cluster)
{
    AudioCluster_c* found = R1_Audio_AudioSubmixVoiceManager_c_FindCluster(manager, cluster);
    return found ? AudioCluster_GetLastSoundCount(found) : 0;
}

// 0x82236A48
float AudioSubmixVoiceManager_GetClusterMergeDistanceSq(AudioSubmixVoiceManager_c* manager, int32_t cluster)
{
    AudioCluster_c* found = R1_Audio_AudioSubmixVoiceManager_c_FindCluster(manager, cluster);
    return found ? found->mergeDistanceSq : 0.0f;
}

// 0x822014F8. 0, 0 and 1 when the cluster is unknown.
void AudioSubmixVoiceManager_GetClusterOcclusion(AudioSubmixVoiceManager_c* manager, int32_t cluster, float* occlusion, uint8_t* flag,
                     float* volume)
{
    if (AudioCluster_c* found = R1_Audio_AudioSubmixVoiceManager_c_FindCluster(manager, cluster))
    {
        *occlusion = found->currentOcclusion;
        *flag = found->unk6D0;
        *volume = found->occlusionVolume;
    }
    else
    {
        *occlusion = 0.0f;
        *flag = 0;
        *volume = 1.0f;
    }
}
