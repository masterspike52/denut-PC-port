#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "game/r1_audio_sources.h"

// The R1 audio engine's one-line getters and setters. The Xbox build folded equal ones together, so a name can
// come from another class that shares the offset.

// AudioSystem_c
inline uint8_t AudioSystem_UsesReverb(const AudioSystem_c* system) { return system->usesReverb; }         // 0x821B4DB0
inline uint8_t AudioSystem_UsesListenerReverbOnly(const AudioSystem_c* system) { return system->listenerReverbOnly; } // 0x821EDAD0
inline const float* AudioSystem_GetStereoAzimuths(const AudioSystem_c* system) { return &system->channelAzimuths[1]; }             // 0x82B492C8
inline const float* AudioSystem_GetQuadAzimuths(const AudioSystem_c* system) { return &system->channelAzimuths[3]; }    // 0x82B492D0
inline const float* AudioSystem_GetSurroundAzimuths(const AudioSystem_c* system) { return &system->channelAzimuths[7]; }             // 0x82B492D8
inline int32_t AudioSystem_GetConnectionModel(const AudioSystem_c* system) { return system->connectionModel; }                      // 0x82B49338
inline float AudioSystem_GetBackLeftShare(const AudioSystem_c* system) { return system->rearShares[0]; }                         // 0x82B49340
inline float AudioSystem_GetBackRightShare(const AudioSystem_c* system) { return system->rearShares[1]; }                         // 0x82B49348
inline int32_t AudioSystem_GetLoudSoundThreshold(const AudioSystem_c* system) { return system->loudSoundThreshold; }                   // 0x82B49408
inline float AudioSystem_GetMetresPerUnit(const AudioSystem_c* system) { return system->metresPerUnit; }                         // 0x82B49480
inline float AudioSystem_GetSpeedOfSound(const AudioSystem_c* system) { return system->speedOfSound; }                                // 0x82B49488
inline const float* AudioSystem_GetSpeakerAngles(const AudioSystem_c* system) { return system->speakerAngles; }                  // 0x82B49490
inline uint32_t AudioSystem_GetReverbVoiceStage(const AudioSystem_c* system) { return system->reverbVoiceStage; }                    // 0x82B49498
inline uint8_t AudioSystem_ZeroesCentre(const AudioSystem_c* system) { return system->zeroesCentre; } // 0x8223A380

// 0x82B49460. The viewport mode, -1 without the callback; the Xbox also passes the callback -1.
inline int32_t AudioSystem_GetViewportMode(const AudioSystem_c* system)
{
    return system->getViewportMode ? system->getViewportMode() : -1;
}

// AudioCueInfo_c
inline AudioSoundbank_c* AudioCueInfo_GetSoundbank(const AudioCueInfo_c* info) { return info->soundbank; } // 0x821D64E0
inline uint8_t AudioCueInfo_IsInteractive(const AudioCueInfo_c* info) { return info->isInteractive; } // 0x82235C08
inline float AudioCueInfo_GetMaxDistance(const AudioCueInfo_c* info) { return info->maxDistance; }                     // 0x82223C90
inline const std::string* AudioCueInfo_GetName(const AudioCueInfo_c* info) { return &info->name; }               // 0x82B50628
inline const std::string* AudioCueInfo_GetSoundbankCueName(const AudioCueInfo_c* info) { return &info->soundbankCueName; }  // 0x82B50630
inline const std::string* AudioCueInfo_GetSoundbankName(const AudioCueInfo_c* info) { return &info->soundbankName; }     // 0x82B50638
inline float AudioCueInfo_GetMinDistance(const AudioCueInfo_c* info) { return info->minDistance; }                     // 0x82B50640
inline float AudioCueInfo_GetInteractiveValue(const AudioCueInfo_c* info) { return info->interactiveValue; }               // 0x82B50648
inline uint32_t AudioCueInfo_GetLoudness(const AudioCueInfo_c* info) { return info->loudness; }                     // 0x82B50650
inline uint32_t AudioCueInfo_GetConeLoudness(const AudioCueInfo_c* info) { return info->coneLoudness; }                 // 0x82B50658
inline uint16_t AudioCueInfo_GetCueIndex(const AudioCueInfo_c* info) { return info->cueIndex; }                     // 0x82B50660
inline const uint32_t* AudioCueInfo_GetSendLevels(const AudioCueInfo_c* info) { return info->sendLevels; }           // 0x82B50668
inline const uint32_t* AudioCueInfo_GetSpecialEffect(const AudioCueInfo_c* info) { return info->specialEffect; }        // 0x82B50670
inline const std::vector<std::string>* AudioCueInfo_GetSliders(const AudioCueInfo_c* info) { return &info->sliders; } // 0x82B50678
inline const uint32_t* AudioCueInfo_GetSends(const AudioCueInfo_c* info) { return info->sends; }             // 0x82B50680

// AudioCueInstance_c
inline void AudioCueInstance_SetVolume(AudioCueInstance_c* cue, float value) { cue->volume = value; }   // 0x821D50A0
inline void AudioCueInstance_SetDistance(AudioCueInstance_c* cue, float value) { cue->distance = value; } // 0x82209F38
inline void AudioCueInstance_SetDopplerPitch(AudioCueInstance_c* cue, float value) { cue->dopplerPitch = value; } // 0x82222D10

// 0x82B5A170. It plays, or is on its way to.
inline bool AudioCueInstance_IsPlaying(const AudioCueInstance_c* cue)
{
    return cue->state != 0 && cue->state != 7;
}

inline uint32_t AudioCueInstance_GetSoundbankId(const AudioCueInstance_c* cue) { return cue->info->soundbankId; } // 0x82B5A198
inline const std::string* AudioCueInstance_GetSoundbankCueName(const AudioCueInstance_c* cue) { return &cue->info->soundbankCueName; } // 0x82B5A1A8
inline float AudioCueInstance_GetMaxDistance(const AudioCueInstance_c* cue) { return AudioCueInfo_GetMaxDistance(cue->info); }      // 0x82B5A1C0
inline uint32_t AudioCueInstance_GetChannelCount(const AudioCueInstance_c* cue) { return cue->info->channelCount; } // 0x82B5A1C8
inline float AudioCueInstance_GetVolume(const AudioCueInstance_c* cue) { return cue->volume; }                       // 0x82B5A200
inline float AudioCueInstance_GetDistanceVolume(const AudioCueInstance_c* cue) { return cue->distanceVolume; }               // 0x82B5A208
inline void AudioCueInstance_SetTag(AudioCueInstance_c* cue, int32_t tag) { cue->tag = tag; }                     // 0x82B5A228

// AudioSoundSource_c
inline uint8_t AudioSoundSource_DeletesWhenSilent(const AudioSoundSource_c* source) { return source->deletesWhenSilent; } // 0x82222D08
inline void AudioSoundSource_SetVolume(AudioSoundSource_c* source, float volume) { source->volume = volume; }          // 0x82B5C650
inline float AudioSoundSource_GetVolume(const AudioSoundSource_c* source) { return source->volume; }                   // 0x82B5C658
inline void AudioSoundSource_SetDeletesWhenSilent(AudioSoundSource_c* source, uint8_t value) { source->deletesWhenSilent = value; } // 0x82B5C660
inline uint8_t AudioSoundSource_AllowsDestroyAll(const AudioSoundSource_c* source) { return source->allowsDestroyAll; }        // 0x82B5C668

// The managers and a wavebank
inline int32_t AudioSoundSourceManager_GetCullingScalar(const AudioSoundSourceManager_c* manager) { return manager->cullingScalar; } // 0x82B53588
inline uint8_t AudioWavebank_IsStreamed(const AudioWavebank_c* wavebank) { return wavebank->isStreamed; }             // 0x82B610E8

// 0x82B58B38
inline int32_t AudioWavebankManager_CountWavebanks(const AudioWavebankManager_c* manager)
{
    return static_cast<int32_t>(manager->wavebanks.size());
}

// AudioWorkspace_c
inline void* AudioWorkspace_GetPathManager(const AudioWorkspace_c* workspace) { return workspace->pathManager; } // 0x822300B8
inline uint8_t AudioWorkspace_IsPaused(const AudioWorkspace_c* workspace) { return workspace->isPaused; }      // 0x82B61BA0
inline uint8_t AudioWorkspace_IsMuted(const AudioWorkspace_c* workspace) { return workspace->isMuted; }       // 0x82B61BA8
inline void AudioWorkspace_SetMuted(AudioWorkspace_c* workspace, uint8_t muted) { workspace->isMuted = muted; } // 0x82B61BB0
inline float AudioWorkspace_GetDistanceScalar(const AudioWorkspace_c* workspace) { return workspace->distanceScalar; } // 0x82B61BD8
inline AudioListenerManager_c* AudioWorkspace_GetListenerManager(const AudioWorkspace_c* workspace) { return workspace->listenerManager; } // 0x82B61C08
inline int32_t AudioWorkspace_GetSecondEffectChain(const AudioWorkspace_c* workspace) { return workspace->secondEffectChain; } // 0x82B61C10
inline uint8_t AudioWorkspace_UpdatesManagers(const AudioWorkspace_c* workspace) { return workspace->updatesManagers; }   // 0x82B61C80

// 0x82B61BE0. The workspace's listeners.
inline int32_t AudioWorkspace_CountListeners(const AudioWorkspace_c* workspace)
{
    return static_cast<int32_t>(workspace->listenerManager->listeners.size());
}

// 0x82B61BE8. Its sound sources, the stopping ones too.
inline int32_t AudioWorkspace_CountSoundSources(const AudioWorkspace_c* workspace)
{
    return static_cast<int32_t>(workspace->sourceManager->stoppingSources.size() + workspace->sourceManager->sources.size());
}

// 0x82B61BF0. The cues playing.
inline uint32_t AudioWorkspace_CountSounds(const AudioWorkspace_c* workspace)
{
    return workspace->sourceManager->soundCount;
}

// 0x82B61BF8. Its submix voices.
inline int32_t AudioWorkspace_CountSubmixVoices(const AudioWorkspace_c* workspace)
{
    return static_cast<int32_t>(workspace->voiceManager->voices.size());
}

// 0x82B61C00. Its clusters.
inline int32_t AudioWorkspace_CountClusters(const AudioWorkspace_c* workspace)
{
    return static_cast<int32_t>(workspace->voiceManager->clusters.size());
}

// A listener
inline void AudioListener_SetReverb(AudioListener* listener, int32_t reverb) { listener->reverb = reverb; }   // 0x82B66F28
inline int32_t AudioListener_GetReverb(const AudioListener* listener) { return listener->reverb; }            // 0x82B66F30
inline void AudioListener_SetReverbLevel(AudioListener* listener, float level) { listener->reverbLevel = level; } // 0x82B66F38
inline float AudioListener_GetReverbLevel(const AudioListener* listener) { return listener->reverbLevel; }        // 0x82B66F40
inline void AudioListener_SetEnabled(AudioListener* listener, uint8_t enable) { listener->isEnabled = enable; } // 0x82B66F48
inline uint8_t AudioListener_IsEnabled(const AudioListener* listener) { return listener->isEnabled; }         // 0x82B66F50

// The submix voices
// 0x821E5368
inline IXAudioSubmixVoice* AudioSubmixVoice_GetXAudioVoice(const AudioSubmixVoice_c* voice)
{
    return voice->xaudioVoice;
}
inline int32_t AudioSubmixVoice_GetRefCount(const AudioSubmixVoice_c* voice) { return voice->refCount; }                // 0x82B6BC18
inline void AudioSubmixVoice_SetFadeInDistance(AudioSubmixVoice_c* voice, float value) { voice->fadeInDistance = value; }    // 0x82B6BC20
inline int32_t AudioCluster_GetLastSoundCount(const AudioCluster_c* cluster) { return cluster->lastSoundCount; }          // 0x82B6CE20
inline const float* AudioCluster_GetPosition(const AudioCluster_c* cluster) { return cluster->position; }    // 0x821DEB90
inline float AudioCluster_GetMergeDistanceSq(const AudioCluster_c* cluster) { return cluster->mergeDistanceSq; }  // 0x822440F0
inline void AudioCluster_SetWorkspaceId(AudioCluster_c* cluster, int32_t id) { cluster->workspaceId = id; }            // 0x82271760
inline float AudioCluster_GetOcclusion(const AudioCluster_c* cluster) { return cluster->currentOcclusion; } // 0x821EBE68
inline uint8_t Object_GetByte6D0(const AudioCluster_c* cluster) { return cluster->unk6D0; }          // 0x821EBE90
inline float AudioCluster_GetOcclusionVolume(const AudioCluster_c* cluster) { return cluster->occlusionVolume; }  // 0x8223A5C8

// 0x821C9E48. The velocity.
inline void AudioCluster_SetVelocity(AudioCluster_c* cluster, const float* v) { std::copy_n(v, 3, cluster->velocity); }

// 0x8225EB38. The front.
inline void AudioCluster_SetFront(AudioCluster_c* cluster, const float* v) { std::copy_n(v, 3, cluster->front); }

// 0x8225E938. The top.
inline void AudioCluster_SetTop(AudioCluster_c* cluster, const float* v) { std::copy_n(v, 3, cluster->top); }

// 0x821C9B78
inline void AudioCluster_SetCone(AudioCluster_c* cluster, const X3DAudioCone* cone) { cluster->cone = *cone; }

inline int32_t AudioSubmixVoice_GetChannelCount(const AudioSubmixVoice_c* voice) { return voice->channelCount; } // 0x821EFFB8
inline const float* AudioSystem_GetMonoAzimuths(const AudioSystem_c* system) { return system->channelAzimuths; }     // 0x82264838
inline const float* AudioSystem_GetX3dAudioHandle(const AudioSystem_c* system) { return reinterpret_cast<const float*>(system->x3dAudioHandle); } // 0x8222E6E8
inline X3DAudioListener* AudioListener_GetX3dListener(AudioListener* listener) { return &listener->x3dListener; }     // 0x82202DB8

// A cue's info and its wavebanks
inline const uint32_t* AudioCueInfo_GetLowPassSettings(const AudioCueInfo_c* info) { return info->lowPassSettings; } // 0x821F3DB0
inline float AudioCueInfo_GetFilterScale(const AudioCueInfo_c* info) { return info->filterScale; }             // 0x821F41C8
inline const std::vector<AudioCueParam>* AudioCueInfo_GetDucks(const AudioCueInfo_c* info) { return &info->ducks; } // 0x8226CCD8
inline uint32_t AudioCueInstance_GetConeLoudness(const AudioCueInstance_c* cue) { return AudioCueInfo_GetConeLoudness(cue->info); } // 0x82239E90
inline bool AudioWavebank_IsReady(const AudioWavebank_c* wavebank) { return wavebank->state == 6; }     // 0x82234450
inline void AudioWavebank_ResetIdleTime(AudioWavebank_c* wavebank) { wavebank->idleTime = 0.0f; }         // 0x82221D88

// 0x822562C0. The first notification queued.
inline void Object_GetField4Out(const AudioNotificationLink* list, AudioNotificationLink** out) { *out = list->next; }
