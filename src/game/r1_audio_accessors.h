#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "game/r1_audio_sources.h"

// The R1 audio engine's one-line getters and setters. The Xbox build folded equal ones together, so a name can
// come from another class that shares the offset.

// AudioSystem_c
inline uint8_t AudioSoundSource_GetByte170(const AudioSystem_c* system) { return system->usesReverb; }         // 0x821B4DB0
inline uint8_t AudioSoundSource_GetByte171(const AudioSystem_c* system) { return system->listenerReverbOnly; } // 0x821EDAD0
inline const float* GetPtr_98(const AudioSystem_c* system) { return &system->channelAzimuths[1]; }             // 0x82B492C8
inline const float* GetPtr_A0_82B492D0(const AudioSystem_c* system) { return &system->channelAzimuths[3]; }    // 0x82B492D0
inline const float* GetPtr_B0(const AudioSystem_c* system) { return &system->channelAzimuths[7]; }             // 0x82B492D8
inline int32_t Get32_150(const AudioSystem_c* system) { return system->connectionModel; }                      // 0x82B49338
inline float GetF32_158(const AudioSystem_c* system) { return system->rearShares[0]; }                         // 0x82B49340
inline float GetF32_15C(const AudioSystem_c* system) { return system->rearShares[1]; }                         // 0x82B49348
inline int32_t Get32_174(const AudioSystem_c* system) { return system->loudSoundThreshold; }                   // 0x82B49408
inline float GetF32_17C(const AudioSystem_c* system) { return system->metresPerUnit; }                         // 0x82B49480
inline float GetF32_180(const AudioSystem_c* system) { return system->unk180; }                                // 0x82B49488
inline const float* GetPtr_184(const AudioSystem_c* system) { return system->speakerAngles; }                  // 0x82B49490
inline uint32_t Get32_144(const AudioSystem_c* system) { return system->reverbVoiceStage; }                    // 0x82B49498
inline uint8_t AudioSubmixVoice3d_GetByte1FC(const AudioSystem_c* system) { return system->zeroesCentre; } // 0x8223A380

// 0x82B49460. The viewport mode, -1 without the callback; the Xbox also passes the callback -1.
inline int32_t Class8200383C_vf10_helper(const AudioSystem_c* system)
{
    return system->getViewportMode ? system->getViewportMode() : -1;
}

// AudioCueInfo_c
inline AudioSoundbank_c* AudioCueInstance_GetField44(const AudioCueInfo_c* info) { return info->soundbank; } // 0x821D64E0
inline uint8_t AudioCueInstance_GetState(const AudioCueInfo_c* info) { return info->isInteractive; } // 0x82235C08
inline float GetF32_EC(const AudioCueInfo_c* info) { return info->maxDistance; }                     // 0x82223C90
inline const std::string* GetPtr_C(const AudioCueInfo_c* info) { return &info->name; }               // 0x82B50628
inline const std::string* GetPtr_28(const AudioCueInfo_c* info) { return &info->soundbankCueName; }  // 0x82B50630
inline const std::string* GetPtr_4C(const AudioCueInfo_c* info) { return &info->soundbankName; }     // 0x82B50638
inline float GetF32_E8(const AudioCueInfo_c* info) { return info->minDistance; }                     // 0x82B50640
inline float GetF32_1E4(const AudioCueInfo_c* info) { return info->interactiveValue; }               // 0x82B50648
inline uint32_t Get32_204(const AudioCueInfo_c* info) { return info->loudness; }                     // 0x82B50650
inline uint32_t Get32_208(const AudioCueInfo_c* info) { return info->coneLoudness; }                 // 0x82B50658
inline uint16_t GetU16_68(const AudioCueInfo_c* info) { return info->cueIndex; }                     // 0x82B50660
inline const uint32_t* GetPtr_22C(const AudioCueInfo_c* info) { return info->sendLevels; }           // 0x82B50668
inline const uint32_t* GetPtr_240(const AudioCueInfo_c* info) { return info->specialEffect; }        // 0x82B50670
inline const std::vector<std::string>* GetPtr_140(const AudioCueInfo_c* info) { return &info->sliders; } // 0x82B50678
inline const uint32_t* GetPtr_20C(const AudioCueInfo_c* info) { return info->sends; }             // 0x82B50680

// AudioCueInstance_c
inline void AudioSoundSource_SetVolume28(AudioCueInstance_c* cue, float value) { cue->volume = value; }   // 0x821D50A0
inline void AudioSoundSource_SetDistance(AudioCueInstance_c* cue, float value) { cue->distance = value; } // 0x82209F38
inline void AudioSoundSource_SetFloat150(AudioCueInstance_c* cue, float value) { cue->dopplerPitch = value; } // 0x82222D10

// 0x82B5A170. It plays, or is on its way to.
inline bool R1_Audio_shared_helper_82B5A170(const AudioCueInstance_c* cue)
{
    return cue->state != 0 && cue->state != 7;
}

inline uint32_t Class82005AE0_vf16_wrapper(const AudioCueInstance_c* cue) { return cue->info->soundbankId; } // 0x82B5A198
inline const std::string* GetPtr_28_wrapper(const AudioCueInstance_c* cue) { return &cue->info->soundbankCueName; } // 0x82B5A1A8
inline float GetF32_EC_wrapper(const AudioCueInstance_c* cue) { return GetF32_EC(cue->info); }      // 0x82B5A1C0
inline uint32_t Get32_E4_wrapper(const AudioCueInstance_c* cue) { return cue->info->channelCount; } // 0x82B5A1C8
inline float GetF32_28(const AudioCueInstance_c* cue) { return cue->volume; }                       // 0x82B5A200
inline float GetF32_30(const AudioCueInstance_c* cue) { return cue->distanceVolume; }               // 0x82B5A208
inline void Set32_164(AudioCueInstance_c* cue, int32_t tag) { cue->tag = tag; }                     // 0x82B5A228

// AudioSoundSource_c
inline uint8_t AudioSoundSource_GetByte17C(const AudioSoundSource_c* source) { return source->deletesWhenSilent; } // 0x82222D08
inline void SetF32_140(AudioSoundSource_c* source, float volume) { source->volume = volume; }          // 0x82B5C650
inline float GetF32_140(const AudioSoundSource_c* source) { return source->volume; }                   // 0x82B5C658
inline void Set8_17C(AudioSoundSource_c* source, uint8_t value) { source->deletesWhenSilent = value; } // 0x82B5C660
inline uint8_t GetU8_154(const AudioSoundSource_c* source) { return source->allowsDestroyAll; }        // 0x82B5C668

// The managers and a wavebank
inline int32_t Get32_364(const AudioSoundSourceManager_c* manager) { return manager->cullingScalar; } // 0x82B53588
inline uint8_t GetU8_58(const AudioWavebank_c* wavebank) { return wavebank->isStreamed; }             // 0x82B610E8

// 0x82B58B38
inline int32_t Class82005280_vf22_helper(const AudioWavebankManager_c* manager)
{
    return static_cast<int32_t>(manager->wavebanks.size());
}

// AudioWorkspace_c
inline void* AudioPathManager_GetField74(const AudioWorkspace_c* workspace) { return workspace->pathManager; } // 0x822300B8
inline uint8_t GetU8_5D(const AudioWorkspace_c* workspace) { return workspace->isPaused; }      // 0x82B61BA0
inline uint8_t GetU8_5C(const AudioWorkspace_c* workspace) { return workspace->isMuted; }       // 0x82B61BA8
inline void Set8_5C(AudioWorkspace_c* workspace, uint8_t muted) { workspace->isMuted = muted; } // 0x82B61BB0
inline float GetF32_60(const AudioWorkspace_c* workspace) { return workspace->distanceScalar; } // 0x82B61BD8
inline AudioListenerManager_c* Get32_68(const AudioWorkspace_c* workspace) { return workspace->listenerManager; } // 0x82B61C08
inline int32_t Get32_80(const AudioWorkspace_c* workspace) { return workspace->secondEffectChain; } // 0x82B61C10
inline uint8_t GetU8_85(const AudioWorkspace_c* workspace) { return workspace->updatesManagers; }   // 0x82B61C80

// 0x82B61BE0. The workspace's listeners.
inline int32_t Get32_98_wrapper(const AudioWorkspace_c* workspace)
{
    return static_cast<int32_t>(workspace->listenerManager->listeners.size());
}

// 0x82B61BE8. Its sound sources, the stopping ones too.
inline int32_t Class82005280_vf22_helper_82B61BE8(const AudioWorkspace_c* workspace)
{
    return static_cast<int32_t>(workspace->sourceManager->stoppingSources.size() + workspace->sourceManager->sources.size());
}

// 0x82B61BF0. The cues playing.
inline uint32_t Class82005280_util_82B61BF0(const AudioWorkspace_c* workspace)
{
    return workspace->sourceManager->soundCount;
}

// 0x82B61BF8. Its submix voices.
inline int32_t Class82005280_vf22_helper_82B61BF8(const AudioWorkspace_c* workspace)
{
    return static_cast<int32_t>(workspace->voiceManager->voices.size());
}

// 0x82B61C00. Its clusters.
inline int32_t Get32_98_wrapper_82B61C00(const AudioWorkspace_c* workspace)
{
    return static_cast<int32_t>(workspace->voiceManager->clusters.size());
}

// A listener
inline void Set32_98(AudioListener* listener, int32_t reverb) { listener->reverb = reverb; }   // 0x82B66F28
inline int32_t Get32_98(const AudioListener* listener) { return listener->reverb; }            // 0x82B66F30
inline void SetF32_9C(AudioListener* listener, float level) { listener->reverbLevel = level; } // 0x82B66F38
inline float GetF32_9C(const AudioListener* listener) { return listener->reverbLevel; }        // 0x82B66F40
inline void Set8_A0(AudioListener* listener, uint8_t enable) { listener->isEnabled = enable; } // 0x82B66F48
inline uint8_t GetU8_A0(const AudioListener* listener) { return listener->isEnabled; }         // 0x82B66F50

// The submix voices
// 0x821E5368
inline IXAudioSubmixVoice* AudioSubmixVoice_GetField14(const AudioSubmixVoice_c* voice)
{
    return voice->xaudioVoice;
}
inline int32_t Get32_674(const AudioSubmixVoice_c* voice) { return voice->refCount; }                // 0x82B6BC18
inline void SetF32_66C(AudioSubmixVoice_c* voice, float value) { voice->fadeInDistance = value; }    // 0x82B6BC20
inline int32_t Get32_6C0(const AudioCluster_c* cluster) { return cluster->lastSoundCount; }          // 0x82B6CE20
inline const float* Object_GetPtr6A4(const AudioCluster_c* cluster) { return cluster->position; }    // 0x821DEB90
inline float Object_GetFloat6C4(const AudioCluster_c* cluster) { return cluster->mergeDistanceSq; }  // 0x822440F0
inline void Set32_6C8(AudioCluster_c* cluster, int32_t id) { cluster->workspaceId = id; }            // 0x82271760
inline float Object_GetFloat6CC(const AudioCluster_c* cluster) { return cluster->currentOcclusion; } // 0x821EBE68
inline uint8_t Object_GetByte6D0(const AudioCluster_c* cluster) { return cluster->unk6D0; }          // 0x821EBE90
inline float Object_GetFloat6D4(const AudioCluster_c* cluster) { return cluster->occlusionVolume; }  // 0x8223A5C8

// 0x821C9E48. The velocity.
inline void Object_SetPair6D8(AudioCluster_c* cluster, const float* v) { std::copy_n(v, 3, cluster->velocity); }

// 0x8225EB38. The front.
inline void Object_SetPair6E4(AudioCluster_c* cluster, const float* v) { std::copy_n(v, 3, cluster->front); }

// 0x8225E938. The top.
inline void Object_SetPair6F0(AudioCluster_c* cluster, const float* v) { std::copy_n(v, 3, cluster->top); }

// 0x821C9B78
inline void Object_CopyField6FC(AudioCluster_c* cluster, const X3DAudioCone* cone) { cluster->cone = *cone; }

inline int32_t Object_GetField670(const AudioSubmixVoice_c* voice) { return voice->channelCount; } // 0x821EFFB8
inline const float* GetPtr_94(const AudioSystem_c* system) { return system->channelAzimuths; }     // 0x82264838
inline const float* Object_GetPtrC8(const AudioSystem_c* system) { return reinterpret_cast<const float*>(system->x3dAudioHandle); } // 0x8222E6E8
inline X3DAudioListener* Object_GetPtr10(AudioListener* listener) { return &listener->x3dListener; }     // 0x82202DB8

// A cue's info and its wavebanks
inline const uint32_t* Object_GetPtr2AC(const AudioCueInfo_c* info) { return info->lowPassSettings; } // 0x821F3DB0
inline float Object_GetFloat2BC(const AudioCueInfo_c* info) { return info->filterScale; }             // 0x821F41C8
inline const std::vector<AudioCueParam>* GetPtr_254(const AudioCueInfo_c* info) { return &info->ducks; } // 0x8226CCD8
inline uint32_t Get32_208_wrapper(const AudioCueInstance_c* cue) { return Get32_208(cue->info); } // 0x82239E90
inline bool Object_IsState6(const AudioWavebank_c* wavebank) { return wavebank->state == 6; }     // 0x82234450
inline void Object_ClearFloat34(AudioWavebank_c* wavebank) { wavebank->idleTime = 0.0f; }         // 0x82221D88

// 0x822562C0. The first notification queued.
inline void Object_GetField4Out(const AudioNotificationLink* list, AudioNotificationLink** out) { *out = list->next; }
