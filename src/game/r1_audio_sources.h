#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "game/r1_audio.h"

class IXACTCue;
struct XactNotification;
struct Entity;

// What a cue tells the game: its id, its sound handle and the context it was given.
using AudioCueCallback = void (*)(uint32_t cue, void* handle, void* context);
using AudioCueMarkerCallback = void (*)(uint32_t cue, void* handle, void* context, uint32_t marker);

// A marker XACT reported for a cue; vtable 0x820B8B34, 48 bytes on the Xbox.
class AudioCueMarker_c
{
public:
    AudioCueMarker_c(uint32_t tick, uint32_t frame, uint32_t marker, const std::string& cue); // 0x82B6A0D8
    virtual ~AudioCueMarker_c() = default; // 0x82B6A088, slot 0: the deleting destructor (body 0x82B69FE0)
    static void operator delete(void* block) { AudioSpecialEffect_dtor(block); }

    uint32_t tickCount;     // 0x04, the tick count
    uint32_t frame;         // 0x08, the frame
    int32_t framesLeft = 1; // 0x0C
    uint32_t markerValue;   // 0x10, the marker's value
    std::string cueName;    // 0x14, the cue's name
};

void AudioCueMarker_CountDown(AudioCueMarker_c* marker); // 0x82B69F80

// The variable filter state a cue keeps while it has no volume voice: what AudioSubmixVoice_c::GetFilterState copies.
struct AudioFilterState
{
    uint8_t isFading = 0;     // 0x00, fading
    float filterLevel = 0.0f; // 0x04, the setting
    float fadeTime = 0.0f;    // 0x08, the fade's time
    float fadeChange = 0.0f;  // 0x0C, the fade's change
    float fadeStart = 0.0f;   // 0x10, the setting the fade started at
};

// A secondary DSP effect value AudioSystem_c::getCueEffects hands UpdateSecondaryDSPEffect; 0x2C bytes on the Xbox.
struct AudioCueInstance_c_Effect
{
    uint32_t effectIndex;     // 0x00, the effect
    int32_t parameter;        // 0x04, its parameter
    uint32_t valueSource;     // 0x08, 0 constantValue, 1 the global variable, 2 the cue's slider
    float constantValue;      // 0x0C
    std::string variableName; // 0x10, the variable's name
};

// One playing cue: its XACT cue, its volume submix voice and its sliders; vtable 0x82000BE0, 0x200 bytes.
// state: 0 idle, 1 waiting for wavebanks, 2 deferred, 3 preparing, 4 prepared, 5 playing, 6 stopping, 7 destroying.
class AudioCueInstance_c
{
public:
    AudioCueInstance_c(AudioCueInfo_c* info, AudioWorkspace_c* workspace); // 0x82B5C1B0
    virtual ~AudioCueInstance_c(); // 0x822746D8, slot 0: the deleting destructor (body 0x821D41B8)
    static void operator delete(void* block) { AudioSpecialEffect_dtor(block); }

    AudioWorkspace_c* workspace;               // 0x04
    AudioListenerManager_c* listenerManager;   // 0x08
    AudioSubmixVoiceManager_c* voiceManager;   // 0x0C
    AudioSoundSourceManager_c* sourceManager;  // 0x10
    void* handle;                              // 0x14, the sound handle
    IXACTCue* xactCue = nullptr;               // 0x18
    int32_t state = 1;                         // 0x1C, the state
    uint32_t createdTick;                      // 0x20, the tick count it was made on
    uint32_t createdFrame;                     // 0x24, the frame it was made on
    float volume = 1.0f;                       // 0x28, the volume
    float lastVolume = 0.0f;                   // 0x2C, the volume Tick last gave the voice
    float distanceVolume = 1.0f;               // 0x30, the distance volume
    float lastDistanceVolume = 0.0f;           // 0x34, the distance volume Tick last gave the voice
    AudioCueInfo_c* info;                      // 0x38
    uint32_t cueId;                            // 0x3C, the cue id
    float distance = 0.0f;                     // 0x40, the distance
    AudioCueCallback onPrepared = nullptr;     // 0x44, called once XACT prepared the cue
    void* onPreparedContext = nullptr;         // 0x48, its context
    AudioCueCallback onStopped = nullptr;      // 0x4C, called when the cue stops while XACT runs
    void* onStoppedContext = nullptr;          // 0x50, its context
    AudioCueMarkerCallback onMarker = nullptr; // 0x54, called on each marker
    void* onMarkerContext = nullptr;           // 0x58, its context
    std::vector<AudioCueMarker_c*> markers;    // 0x5C
    std::map<std::string, float> sliders;      // 0xAC, the slider values; FLT_MAX until set
    int32_t mainVoice = -1;                    // 0x13C, the main submix voice
    int32_t volumeVoice = -1;                  // 0x140, the volume submix voice
    int32_t secondaryEffectChain = -1;         // 0x144, the secondary DSP effect chain
    uint8_t skipsSecondaryEffects = 0;         // 0x148, no secondary DSP effect chain
    uint8_t sendsReverb = 0;                   // 0x149, the reverb send is on
    uint8_t usesDistanceVolume = 0;            // 0x14A, Tick updates the distance volume
    uint8_t hasPitchSlider = 0;                // 0x14B, the cue has an STGA_Pitch slider
    float pitchOffset = 0.0f;                  // 0x14C
    float dopplerPitch = 0.0f;                 // 0x150, added to pitchOffset for STGA_Pitch
    uint16_t playFlags = 0; // 0x154, 1 play asked, 2 playing, 4 stopped, 0x10 stopped by range, 0x20 play failed
    uint16_t pauseCount = 0;            // 0x156, the pauses
    float waitedTime = 0.0f;            // 0x158, the time it waited
    float playDelay = 0.0f;             // 0x15C, the time it waits before playing
    uint32_t* duckIds = nullptr;        // 0x160, a duck for each of the cue's parameters
    int32_t tag = -1;                   // 0x164, the tag
    float effectAngle = 0.0f;           // 0x168, the special effect's angle
    uint8_t wasPrepared = 0;            // 0x16C, XACT reported it prepared
    uint8_t wasPlayed = 0;              // 0x16D, XACT reported it playing
    uint8_t wasStopped = 0;             // 0x16E, XACT reported it stopped
    uint8_t isXactCueGone = 0;          // 0x16F, XACT destroyed it unasked
    std::string unk170;                 // 0x170
    std::string unk18C;                 // 0x18C
    std::string unk1A8;                 // 0x1A8
    std::string unk1C4;                 // 0x1C4
    uint8_t hasLeftStopVariation = 0;   // 0x1E0, the interactive cue has not reached its stop variation
    uint8_t usesLowPass = 0;            // 0x1E1, low-pass filtering on
    AudioFilterState voiceFilter; // 0x1E4
    float filterLevel = 0.0f;           // 0x1F8, the filter level
    float occlusionVolume = 1.0f;       // 0x1FC, the occlusion volume
};

void* R1_Audio_AudioSystem_c_GetNextSoundHandle(AudioSystem_c* system); // 0x82B49078
uint32_t AudioSystem_GetFrame(AudioSystem_c* system); // 0x82B490C0, the frame; 0 without getFrame
void AudioSystem_SetSoundWorkspace(AudioSystem_c* system, void* handle,
                                                           uint32_t workspace); // 0x82B4C4C0
void AudioSystem_RegisterXactCue(AudioSystem_c* system, IXACTCue* xactCue,
                                                AudioCueInstance_c* cue); // 0x82B4C500
void AudioSystem_UnregisterXactCue(AudioSystem_c* system, IXACTCue* xactCue, AudioCueInstance_c* cue); // 0x82B4A300
void AudioSystem_ForgetSoundWorkspace(AudioSystem_c* system,
                                                                          void* handle); // 0x8225DB68
void AudioCueInstance_DeleteMarkers(AudioCueInstance_c* cue); // 0x821B47C0
bool AudioCueInfo_AreWavebanksReady(const AudioCueInfo_c* info); // 0x82234398, every wavebank ready
void AudioCueInfo_RequestWavebanks(AudioCueInfo_c* info);       // 0x82B50918, asks for the wavebanks
void AudioCueInfo_MarkWavebanksUsed(AudioCueInfo_c* info);       // 0x82221D98, marks the wavebanks used
float R1_Audio_EvaluateDistanceCurve(const AudioCueInfo_c* info, float distance); // 0x8223A448
bool AudioCategoryEntry_SetDuckTarget(AudioCategoryEntry_c* entry, uint32_t duck,
                                                      float target); // 0x821B43A0
void AudioCategoryManager_SetDuckTarget(AudioCategoryManager_c* manager, uint32_t duck,
                                             float target); // 0x821B4478

bool R1_Audio_AudioCueInstance_c_IsPaused(const AudioCueInstance_c* cue);              // 0x82B5A308
bool R1_Audio_AudioCueInstance_c_IsInactive(const AudioCueInstance_c* cue);            // 0x822023D0
bool R1_Audio_AudioCueInstance_c_HasLoudnessFactor(const AudioCueInstance_c* cue);     // 0x82B5A2D8
bool AudioCueInstance_HasToDeferPrepare(const AudioCueInstance_c* cue); // 0x82B5A240, defer
bool R1_Audio_AudioCueInstance_c_InteractiveStateIsStop(const AudioCueInstance_c* cue); // 0x82235B38
void R1_Audio_AudioCueInstance_c_QuarantineCue(AudioCueInstance_c* cue);               // 0x82B5A6E0
void R1_Audio_AudioCueInstance_c_Pause(AudioCueInstance_c* cue, bool pause);           // 0x82B5A7B8
void R1_Audio_AudioCueInstance_c_Stop(AudioCueInstance_c* cue, bool immediate);        // 0x82B5AA20
float R1_Audio_AudioCueInstance_c_GetDuration(const AudioCueInstance_c* cue);          // 0x82B5AC08
void R1_Audio_AudioCueInstance_c_StopTemporarily(AudioCueInstance_c* cue);             // 0x82B5AD00
void* R1_Audio_AudioCueInstance_c_Restart(AudioCueInstance_c* cue);                    // 0x82B5AE48
void R1_Audio_AudioCueInstance_c_PrintStatus(const AudioCueInstance_c* cue);           // 0x82B5AF60
bool R1_Audio_AudioCueInstance_c_GetSliderValue(AudioCueInstance_c* cue, const char* name, float* out); // 0x82B5B298
void R1_Audio_AudioCueInstance_c_Change(AudioCueInstance_c* cue, AudioCueInfo_c* info); // 0x82B5B400
std::string* R1_Audio_AudioCueInstance_c_GetDebugString(std::string* out, const AudioCueInstance_c* cue); // 0x82B5B4A0
bool R1_Audio_AudioCueInstance_c_Prepare(AudioCueInstance_c* cue);                     // 0x82B5B5C8
float R1_Audio_AudioCueInstance_c_GetSliderValueFloat(AudioCueInstance_c* cue, const char* name); // 0x82B5BA70
bool R1_Audio_AudioCueInstance_c_Initialise(AudioCueInstance_c* cue, uint16_t flags, int32_t angle, bool distance,
                                            float delay);                              // 0x82B5BA98
void R1_Audio_AudioCueInstance_c_CreateMainSubmixVoice(AudioCueInstance_c* cue, int32_t listener, int32_t chain,
                                                       int32_t chain2);                // 0x82B5BF88
void R1_Audio_AudioCueInstance_c_ProcessNotification(AudioCueInstance_c* cue,
                                                     const XactNotification* notification); // 0x821CC198
void R1_Audio_AudioCueInstance_c_EnableLowPassFiltering(AudioCueInstance_c* cue, bool enable); // 0x821F4148
void R1_Audio_AudioCueInstance_c_SetFilterLevel(AudioCueInstance_c* cue, float level, float volume); // 0x821F41D0
void R1_Audio_AudioCueInstance_c_ApplyFilter(AudioCueInstance_c* cue);                 // 0x82202E98
float AudioCueInstance_GetDistanceFilterLevel(const AudioCueInstance_c* cue); // 0x82202E30, the distance volume's filter level
void R1_Audio_AudioCueInstance_c_UpdateSecondaryDSPEffect(AudioCueInstance_c* cue);    // 0x82205708
void AudioSystem_GetCueEffects(AudioSystem_c* system,
                                                                 std::vector<AudioCueInstance_c_Effect*>* out); // 0x82235260
bool R1_Audio_AudioCueInstance_c_SetSliderValue(AudioCueInstance_c* cue, const char* name, float value); // 0x8220D520
bool R1_Audio_AudioCueInstance_c_Tick(AudioCueInstance_c* cue, float frameTime);       // 0x82221E10
bool R1_Audio_AudioCueInstance_c_DistanceCull(AudioCueInstance_c* cue, float scalar, float distance); // 0x82223910
void R1_Audio_AudioCueInstance_c_UpdateDistanceVolume(AudioCueInstance_c* cue);        // 0x82239E98
void* R1_Audio_AudioCueInstance_c_PlayPrepared(AudioCueInstance_c* cue);               // 0x8225A598
void R1_Audio_AudioCueInstance_c_DestroyXactCue(AudioCueInstance_c* cue);              // 0x8225D900
void R1_Audio_AudioCueInstance_c_InitConnectionModel(AudioCueInstance_c* cue, uint32_t model, int32_t voice,
                                                     int32_t chain, int32_t listener, uint32_t reverb); // 0x82263810
void R1_Audio_AudioCueInstance_c_ConnectToSubmixVoice(AudioCueInstance_c* cue);       // 0x82263AB0
void R1_Audio_AudioCueInstance_c_ClearConnections(AudioCueInstance_c* cue);           // 0x82263C98
void AudioCueInstance_SetReverbVolume(AudioCueInstance_c* cue,
                                                                                float volume); // 0x82B5A140

// The submix voice manager's members the cues use.
int32_t R1_Audio_AudioSubmixVoiceManager_c_CreateSubmixVoice(AudioSubmixVoiceManager_c* manager, const int32_t* ids,
                                                             const int32_t* idsEnd, int32_t listener, uint32_t reverb,
                                                             int32_t channels, uint8_t stage, int32_t chain,
                                                             const int32_t* sends, const int32_t* levels,
                                                             const AudioSpecialEffectDesc* effect); // 0x821CCC10
int32_t R1_Audio_AudioSubmixVoiceManager_c_CreateMultiVoice(AudioSubmixVoiceManager_c* manager, const int32_t* ids,
                                                               const int32_t* idsEnd, int32_t listener,
                                                               uint32_t reverb, int32_t channels, uint8_t stage,
                                                               int32_t chain, const int32_t* sends,
                                                               const int32_t* levels,
                                                               const AudioSpecialEffectDesc* effect); // 0x82B5BE00
void R1_Audio_AudioSubmixVoiceManager_c_FindConnectVoices(AudioSubmixVoiceManager_c* manager, const int32_t* ids,
                                                          const int32_t* idsEnd, int32_t listener, uint32_t reverb,
                                                          std::vector<AudioSubmixVoice_c*>* out); // 0x82252C48
bool R1_Audio_AudioSubmixVoiceManager_c_ConnectCue(AudioSubmixVoiceManager_c* manager, IXACTCue* cue,
                                                   const int32_t* ids, const int32_t* idsEnd, int32_t listener,
                                                   uint32_t reverb, int32_t channels, float volume); // 0x82252E18
AudioSubmixVoice_c* R1_Audio_AudioSubmixVoiceManager_c_FindSubmixVoice(AudioSubmixVoiceManager_c* manager,
                                                                       int32_t voice); // 0x82203040
AudioCluster_c* R1_Audio_AudioSubmixVoiceManager_c_FindCluster(AudioSubmixVoiceManager_c* manager,
                                                               int32_t cluster); // 0x82203100
bool AudioSubmixVoiceManager_HasVoice(AudioSubmixVoiceManager_c* manager,
                                                              int32_t voice); // 0x82B60B90, it exists
void R1_Audio_AudioSubmixVoiceManager_c_AddSubmixVoiceRef(AudioSubmixVoiceManager_c* manager, int32_t voice); // 0x821C0568
void R1_Audio_AudioSubmixVoiceManager_c_ReleaseSubmixVoice(AudioSubmixVoiceManager_c* manager,
                                                           int32_t voice); // 0x82264268
void R1_Audio_AudioSubmixVoiceManager_c_SetSubmixVoiceVolume(AudioSubmixVoiceManager_c* manager, int32_t voice,
                                                             float volume); // 0x82232ED0
void R1_Audio_AudioSubmixVoiceManager_c_SetSubmixVoiceReverbVolume(AudioSubmixVoiceManager_c* manager, int32_t voice,
                                                                   float volume); // 0x82263D98
// The voice's Update(0).
void AudioSubmixVoiceManager_UpdateSubmixVoice(AudioSubmixVoiceManager_c* manager, int32_t voice); // 0x82263B80
void R1_Audio_AudioSubmixVoiceManager_c_SetVariableFilterEnabled(AudioSubmixVoiceManager_c* manager, int32_t voice,
                                                                 bool enable); // 0x82263768
void R1_Audio_AudioSubmixVoiceManager_c_SetVariableFilter(AudioSubmixVoiceManager_c* manager, int32_t voice,
                                                          float value, bool fade); // 0x82202F88
void R1_Audio_AudioSubmixVoiceManager_c_GetVariableFilterProperties(AudioSubmixVoiceManager_c* manager,
                                                                    int32_t voice,
                                                                    AudioFilterState* out); // 0x82202DC0
void AudioSubmixVoice_SetListener(AudioSubmixVoiceManager_c* manager, int32_t voice, int32_t listener); // 0x82202378
void R1_Audio_AudioSubmixVoiceManager_c_UpdateSubmixVoiceEffect(AudioSubmixVoiceManager_c* manager, int32_t voice,
                                                                uint32_t effect, int32_t param,
                                                                float value); // 0x82B60AF8
void R1_Audio_AudioSubmixVoiceManager_c_SetSubmixLoudness(AudioSubmixVoiceManager_c* manager, int32_t voice,
                                                          float radius); // 0x82B60BE8
AudioSubmixVoiceReverb_c* R1_Audio_AudioDSPManager_c_GetReverbVoicePtrEx(AudioDSPManager_c* manager,
                                                                         int32_t reverb); // 0x82B5FB28

// The listener manager's lookups the cues use.
int32_t AudioListenerManager_GetReverbOwner(AudioListenerManager_c* manager, int32_t listener); // 0x82264840, its reverb owner
int32_t AudioListenerManager_GetReverb(AudioListenerManager_c* manager, int32_t listener); // 0x82B50388, its reverb
float AudioListenerManager_GetReverbLevel(AudioListenerManager_c* manager, int32_t listener);   // 0x82B502D0, its level

// The cue getters the sound sources use.
uint32_t R1_Audio_AudioCueInstance_c_GetLoudnessFactor(const AudioCueInstance_c* cue); // 0x82B5A1B0
uint32_t R1_Audio_AudioCueInstance_c_GetPriority(const AudioCueInstance_c* cue);       // 0x82B5A1B8
const std::string* R1_Audio_AudioCueInstance_c_GetCueName(const AudioCueInstance_c* cue); // 0x82B5A1A0
bool R1_Audio_AudioCueInstance_c_HasTag(const AudioCueInstance_c* cue, int32_t tag);  // 0x82B5A210
void R1_Audio_AudioCueInstance_c_ClearTag(AudioCueInstance_c* cue);                   // 0x82B5A230

// What a sound handle is when there is no sound: -1 on the Xbox.
inline void* const kNoSound = reinterpret_cast<void*>(intptr_t{-1});

class AudioPath_c;

// A sound source: the cues it plays by handle, and the sources it hands its loud cues to; vtable 0x820B4CB0,
// 0x180 bytes on the Xbox. Slots 2 to 6, 8 to 18, 22, 23 and 25 to 30 are pure on the Xbox.
class AudioSoundSource_c
{
public:
    explicit AudioSoundSource_c(AudioWorkspace_c* workspace); // 0x82B5E8D0
    virtual ~AudioSoundSource_c(); // 0x82B5EA50, slot 0: the deleting destructor (body 0x821BF870)
    static void operator delete(void* block) { AudioSpecialEffect_dtor(block); }

    virtual void SetListener(int32_t listener);  // 0x82B5DC88, a new listener reconnects every cue
    virtual float GetDistance() = 0;     // slot 2
    virtual bool CheckSoundCulling() = 0; // slot 3
    virtual const float* GetPosition() = 0;      // the position, null for none
    virtual void Update() = 0;              // the update
    virtual bool Is3d() = 0;
    virtual bool HasSounds();                  // 0x82223C60, it has cues or loud sources
    virtual void* PrepareSound(uint32_t cue, uint16_t flags, float delay, int32_t angle, bool* created) = 0; // slot 8
    virtual void Init(const float* position, uint32_t flags, AudioPath_c* path, int32_t chain, int32_t chain2) = 0;
    virtual void SetPosition(const float* position) = 0; // slot 10
    virtual void SetCone(float innerAngle, float innerVolume, float innerReverb, float innerLpf, float outerAngle,
                         float outerVolume, float outerReverb, float outerLpf) = 0; // slot 11
    virtual void SetFront(const float* front) = 0;
    virtual void SetTop(const float* top) = 0;
    virtual void SetVelocity(const float* velocity) = 0;
    virtual const X3DAudioCone* GetCone() = 0;
    virtual const float* GetFront() = 0; // the front
    virtual const float* GetTop() = 0; // the top
    virtual const float* GetVelocity() = 0; // the velocity
    virtual void SetEntity(Entity*, int32_t) {}                // 0x824E3AD0, does nothing
    virtual void GetEntity(Entity**, int32_t*) {}              // 0x824E3AD0, does nothing
    virtual bool IsFollowingEntity(const Entity*) { return false; }    // returns 0
    virtual void DebugDrawCone(float length) = 0;          // slot 22
    virtual void DebugPrintCues(bool text, bool draw) = 0; // slot 23
    virtual void PrintCues();                              // 0x82B5CB98
    virtual void SetFlags(uint32_t flags) = 0;
    virtual void SetPath(AudioPath_c* path) = 0;           // slot 26
    virtual bool IsCloserThan(AudioSoundSource_c* other) = 0;
    virtual bool IsFartherThan(AudioSoundSource_c* other) = 0;      // farther than the other
    virtual bool vf29() = 0;
    virtual void AttachCue(void* handle, AudioCueInstance_c* cue) = 0; // slot 30
    virtual void ForgetCluster(int32_t) {}                          // 0x824E3AD0, does nothing
    virtual void PauseSound(void* handle, bool pause);     // 0x82B5DF48
    virtual bool IsSoundPaused(void* handle);              // 0x82B5DFC8
    virtual bool StopSound(void* handle, bool immediate);  // 0x82B5DDD0
    virtual void StopAllSounds(bool immediate);            // 0x82B5CF10
    virtual uint32_t GetSoundPriority(void* handle);       // 0x82B5E0D8
    virtual void* CreateSound(uint32_t cue, uint16_t flags, float delay, int32_t angle, bool distance,
                              bool* created);              // 0x82B5ED40, kNoSound when it fails
    virtual float GetDopplerPitch() { return 0.0f; }                  // 0x82B6A3D0

    AudioSystem_c* audioSystem;                       // 0x04
    AudioWorkspace_c* workspace;                      // 0x08
    AudioListenerManager_c* listenerManager;          // 0x0C
    AudioSubmixVoiceManager_c* voiceManager;          // 0x10
    std::map<void*, AudioCueInstance_c*> cues;        // 0x14, the cues by sound handle
    std::map<void*, AudioSoundSource_c*> loudSources; // 0xA4, the sources its loud cues moved to
    int32_t listenerId = -1;                          // 0x134, the listener
    uint32_t workspaceId;                             // 0x138, the workspace's id
    int32_t id = -1;                                  // 0x13C, its id in the manager
    float volume;                                     // 0x140, the volume
    int32_t channelCount = 0;                         // 0x144, the channels
    uint8_t isCentre = 0;                             // 0x148, the centre channel's
    uint8_t isLfe = 0;                                // 0x149, the LFE's
    int32_t effectChain = -1;                         // 0x14C, the DSP effect chain
    int32_t secondEffectChain = -1;                   // 0x150, the second chain
    uint8_t allowsDestroyAll = 0;                     // 0x154, DestroyAllSoundSources may stop it; unset on the Xbox
    uint32_t reverb = 0;                              // 0x158, the reverb
    uint32_t lastReverb = 0;                          // 0x15C, the reverb before
    float reverbLevel = -1.0f;                        // 0x160, the reverb level
    uint32_t connectionModel;                         // 0x164, the connection model
    float metresPerUnit;                              // 0x168, the system's
    float speedOfSound;                                     // 0x16C, the system's
    uint8_t unk170 = 0;                               // 0x170
    float unk174 = 0.0f;                              // 0x174
    float loudnessRadius = 0.0f;                      // 0x178, the loudness radius
    uint8_t deletesWhenSilent = 0;                    // 0x17C, the manager deletes it once it has no sounds
};

void R1_Audio_AudioSoundSource_c_SetOwnHandle(AudioSoundSource_c* source, int32_t handle);          // 0x82B5C620
void* R1_Audio_AudioSoundSource_c_GetSoundHandle(AudioSoundSource_c* source, uint32_t cue);         // 0x82B5C6D8
int32_t R1_Audio_AudioSoundSource_c_GetPlayingSoundInstances(AudioSoundSource_c* source, uint32_t cue); // 0x82B5C888
int32_t R1_Audio_AudioSoundSource_c_GetStoppingSoundInstances(AudioSoundSource_c* source, uint32_t cue); // 0x82B5CA10
void R1_Audio_AudioSoundSource_c_UpdateAllSoundVolumes(AudioSoundSource_c* source);                // 0x82B5CD78
void R1_Audio_AudioSoundSource_c_PauseAllSounds(AudioSoundSource_c* source, bool pause);           // 0x82B5D088
AudioSoundSource_c* R1_Audio_AudioSoundSource_c_FindLoudSoundSource(AudioSoundSource_c* source, void* handle); // 0x82B5D1F0
AudioCueInstance_c* R1_Audio_AudioSoundSource_c_FindCueInstance(AudioSoundSource_c* source, void* handle); // 0x822230C8
bool AudioSoundSource_IsSoundPlaying(AudioSoundSource_c* source, void* handle); // 0x82B5D290, the sound plays
bool R1_Audio_AudioSoundSource_c_HasLoudSoundSource(AudioSoundSource_c* source, void* handle);    // 0x82B5D8A0
void R1_Audio_AudioSoundSource_c_UpdateAllCuesToListener(AudioSoundSource_c* source);             // 0x82B5D3D8
void R1_Audio_AudioSoundSource_c_SetAllCuesReverbVolume(AudioSoundSource_c* source, float volume); // 0x82B5D4A8
float R1_Audio_AudioSoundSource_c_GetSliderValue(AudioSoundSource_c* source, void* handle, const char* name); // 0x82B5D618
float R1_Audio_AudioSoundSource_c_GetSoundDuration(AudioSoundSource_c* source, void* handle);     // 0x82B5D6A8
AudioCueInstance_c* AudioSoundSource_FindSoundbankCue(AudioSoundSource_c* source,
                                                                            uint32_t soundbank,
                                                                            const std::string& name); // 0x82B5D728
bool R1_Audio_AudioSoundSource_c_StopSoundWithTag(AudioSoundSource_c* source, int32_t tag, bool immediate); // 0x82B5D910
void R1_Audio_AudioSoundSource_c_ClearAllTags(AudioSoundSource_c* source);                         // 0x82B5DAB8
void R1_Audio_AudioSoundSource_c_PlayPreparedSound(AudioSoundSource_c* source, void** handle);    // 0x82B5DC48
void R1_Audio_AudioSoundSource_c_EnableLowPassFiltering(AudioSoundSource_c* source, void* handle, bool enable); // 0x82B5DCB0
void R1_Audio_AudioSoundSource_c_UpdateSoundVolume(AudioSoundSource_c* source, void* handle);      // 0x82B5DD18
float R1_Audio_AudioSoundSource_c_GetSoundVolume(AudioSoundSource_c* source, void* handle);       // 0x82B5E040
uint32_t R1_Audio_AudioSoundSource_c_GetLoudnessFactor(AudioSoundSource_c* source, void* handle); // 0x82B5E158
void R1_Audio_AudioSoundSource_c_TagSound(AudioSoundSource_c* source, void* handle, int32_t tag); // 0x82B5E1D0
void R1_Audio_AudioSoundSource_c_GetSoundName(AudioSoundSource_c* source, void* handle, std::string* out); // 0x82B5E320
AudioCueInstance_c* R1_Audio_AudioSoundSource_c_DetachCue(AudioSoundSource_c* source, void* handle); // 0x82B5E370
void AudioSoundSource_TransferSound(AudioSoundSource_c* source, void* handle, AudioSoundSource_c* target); // 0x82B5E770, moves it
void R1_Audio_AudioSoundSource_c_DebugPrintLoudCues(AudioSoundSource_c* source, bool text, bool draw,
                                                    const float* position, std::string* out); // 0x82B5E460
void R1_Audio_AudioSoundSource_c_DestroyCueAt(AudioSoundSource_c* source,
                                              std::map<void*, AudioCueInstance_c*>::iterator* it); // 0x82B5E678
void* R1_Audio_AudioSoundSource_c_CreateSound(AudioSoundSource_c* source, AudioCueInfo_c* info, uint16_t flags,
                                              float delay, int32_t angle, bool distance, bool* created); // 0x82B5EAA0
bool AudioCueInfo_IsStreamed(const AudioCueInfo_c* info);          // 0x82B50860, plays from a streamed wavebank
bool AudioCueInstance_SurvivesSuspend(const AudioCueInstance_c* cue);  // 0x82B5A380
void AudioCueInstance_SetSuspended(AudioCueInstance_c* cue, bool hold); // 0x82B5B178
bool AudioSoundSource_SuspendCues(AudioSoundSource_c* source);     // 0x82B5E7C8
void AudioSoundSource_ResumeCues(AudioSoundSource_c* source);     // 0x82B5E570
int32_t R1_Audio_AudioSoundSource_c_CountActiveCues(AudioSoundSource_c* source);                   // 0x82207260
void R1_Audio_AudioSoundSource_c_SetDistanceForCues(AudioSoundSource_c* source, float distance);   // 0x822087B0
void R1_Audio_AudioSoundSource_c_UpdateLoudSounds(AudioSoundSource_c* source);                     // 0x82222248
void R1_Audio_AudioSoundSource_c_UpdateSounds(AudioSoundSource_c* source, bool skipLowPass);       // 0x82222430
void R1_Audio_AudioSoundSource_c_UpdatePlayingSounds(AudioSoundSource_c* source, bool skipLowPass); // 0x82222468
void R1_Audio_AudioSoundSource_c_SetAllCuesFilterLevel(AudioSoundSource_c* source, float level, float volume); // 0x82258998
void R1_Audio_AudioSoundSource_c_ConnectAllCuesToSubmixVoices(AudioSoundSource_c* source, int32_t voice,
                                                              int32_t listener, uint32_t reverb); // 0x82263BC0
void AudioCueInstance_DebugDraw(AudioCueInstance_c* cue, const float* position); // 0x82B5A3E0, the cue's debug spheres
void AudioSoundSource_UpdateSpeakerSource(AudioSoundSource_c* source);                // 0x821ED9F0, Multi, Centre and LFE's update

// A sound at a point; vtable 0x82005668, 0x21C bytes on the Xbox.
class AudioSoundSource3DPoint_c : public AudioSoundSource_c
{
public:
    explicit AudioSoundSource3DPoint_c(AudioWorkspace_c* workspace); // 0x82B68D30
    ~AudioSoundSource3DPoint_c() override = default; // 0x82B692C0, slot 0: the deleting destructor (body 0x82B68E28)

    float GetDistance() override;                          // 0x82223C98
    bool CheckSoundCulling() override;                     // 0x822229A0
    const float* GetPosition() override { return sourcePosition; } // 0x82223C88 (Object_GetPtr190)
    void Update() override;                                   // 0x82222668
    bool Is3d() override { return true; }
    void* PrepareSound(uint32_t cue, uint16_t flags, float delay, int32_t angle, bool* created) override; // 0x82B693F0
    void Init(const float* position, uint32_t flags, AudioPath_c* path, int32_t chain, int32_t chain2) override; // 0x82B68E48
    void SetPosition(const float* position) override;   // 0x82223A48
    void SetCone(float innerAngle, float innerVolume, float innerReverb, float innerLpf, float outerAngle,
                 float outerVolume, float outerReverb, float outerLpf) override; // 0x82B68EA0
    void SetFront(const float* front) override;             // 0x821C2208
    void SetTop(const float* top) override;               // 0x82B68F18
    void SetVelocity(const float* velocity) override;          // 0x82B68F28
    const X3DAudioCone* GetCone() override { return &cone; } // 0x82B69250
    const float* GetFront() override { return sourceFront; }    // 0x82B69258
    const float* GetTop() override { return sourceTop; }      // 0x82B69260
    const float* GetVelocity() override { return sourceVelocity; } // 0x82B69268
    void SetEntity(Entity* entity, int32_t index) override;        // 0x82B69270
    void GetEntity(Entity** entity, int32_t* index) override;      // 0x82B69280
    bool IsFollowingEntity(const Entity* entity) override { return followedEntity == entity; } // 0x82B692A8
    void DebugDrawCone(float length) override;                // 0x82B69038
    void DebugPrintCues(bool text, bool draw) override;       // 0x82B698F0
    void SetFlags(uint32_t flags) override;                       // 0x82B68F78
    void SetPath(AudioPath_c*) override {}                    // 0x824E3AD0, does nothing
    bool IsCloserThan(AudioSoundSource_c* other) override { return GetDistance() < other->GetDistance(); } // 0x82B69170
    bool IsFartherThan(AudioSoundSource_c* other) override { return GetDistance() > other->GetDistance(); } // 0x82B691E0
    bool vf29() override { return false; }
    void AttachCue(void* handle, AudioCueInstance_c* cue) override; // 0x82B69E78
    void ForgetCluster(int32_t cluster) override;                   // 0x821ED090
    bool StopSound(void* handle, bool immediate) override; // 0x82B69550
    void StopAllSounds(bool immediate) override;           // 0x82B68E38
    float GetDopplerPitch() override { return dopplerPitch; }         // 0x822288A8 (Object_GetFloat204)

    float listenerPosition[3] = {};   // 0x180, the closest listener's position
    uint8_t cullsSounds = 1;          // 0x18C, culling on
    uint8_t canShareCluster = 1;      // 0x18D, it may share a cluster
    float sourcePosition[3] = {};     // 0x190, the position
    float lastPosition[3] = {};       // 0x19C, the position before
    float maxDistance = 0.0f;         // 0x1A8, the largest culling distance of its cues
    int32_t clusterId = -1;           // 0x1AC, the cluster
    float sourceVelocity[3] = {};     // 0x1B0, the velocity
    float sourceFront[3] = {0, 0, 1}; // 0x1BC, the front (unk_820B83B4)
    float sourceTop[3] = {0, 1, 0};   // 0x1C8, the top (unk_820B83C0)
    X3DAudioCone cone = {0.0f, 6.2831855f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f}; // 0x1D4, flt_82D85CDC
    float coneRadius = 0.0f;          // 0x1F4, the loudness cone radius
    Entity* followedEntity = nullptr; // 0x1F8, the entity it follows
    int32_t soundPoint = -1;          // 0x1FC, its bone
    uint8_t hasMoved = 1;             // 0x200, moved since the last update
    float dopplerPitch = 0.0f;        // 0x204, the doppler pitch in semitones
    int32_t lastFilterIsFading = 0;               // 0x208
    float lastFilterLevel = 0.0f;     // 0x20C, the last filter level
    int32_t lastFilterFadeTime = 0;               // 0x210
    int32_t lastFilterFadeChange = 0;               // 0x214
    int32_t lastFilterFadeStart = 0;               // 0x218
};

void R1_Audio_AudioSoundSource3DPoint_c_UpdateMaxDistance(AudioSoundSource3DPoint_c* source); // 0x82B69318
float R1_Audio_AudioSoundSource3DPoint_c_CalculateInitialDelay(AudioSoundSource3DPoint_c* source,
                                                               const float* position); // 0x82B68FA0
void R1_Audio_AudioSoundSource3DPoint_c_CheckLoudSounds(AudioSoundSource3DPoint_c* source, float distance); // 0x82B69F30
void R1_Audio_AudioSoundSource3DPoint_c_CheckExistingLoudSounds(AudioSoundSource3DPoint_c* source,
                                                                float distance); // 0x82B69740
void R1_Audio_AudioSoundSource3DPoint_c_CheckForProspectiveLoudSounds(AudioSoundSource3DPoint_c* source,
                                                                      float distance); // 0x82B69BB8
void R1_Audio_AudioSoundSource3DPoint_c_GetCueNames(AudioSoundSource3DPoint_c* source, std::string* out); // 0x82B69598
void R1_Audio_AudioSoundSource3DPoint_c_AssignCluster(AudioSoundSource3DPoint_c* source); // 0x8222DC80
bool AudioSoundSource3DPoint_HasDefaultEmitter(const AudioSoundSource3DPoint_c* source); // 0x82239D20, no cone, velocity or radius
void AudioSoundSource3DPoint_UpdateReverb(AudioSoundSource3DPoint_c* source); // 0x821EDAD8, the reverb at its position
void AudioSoundSource3DPoint_UpdateConeRadius(AudioSoundSource3DPoint_c* source); // 0x8222E220
void AudioDebug_PrintSoundSource3D(AudioSoundSource3DPoint_c* source);     // 0x82209350

// A sound that follows a path, from its closest point to the listener; vtable 0x82005708, 0x220 bytes.
class AudioSoundSource3DLine_c : public AudioSoundSource3DPoint_c
{
public:
    explicit AudioSoundSource3DLine_c(AudioWorkspace_c* workspace); // 0x82B68B28
    ~AudioSoundSource3DLine_c() override; // 0x82B68CE0, slot 0: the deleting destructor (body 0x82B68B90)

    void SetListener(int32_t) override {}         // 0x824E3AD0, does nothing
    void Update() override;                  // 0x82226220
    void Init(const float* position, uint32_t flags, AudioPath_c* path, int32_t chain, int32_t chain2) override; // 0x82B68BD8
    void SetPath(AudioPath_c* path) override; // 0x82B68C30

    AudioPath_c* audioPath = nullptr; // 0x21C, the path
};

// The port's base for Multi, Centre and LFE: the slots the Xbox repeats in each of their vtables.
class AudioSoundSourceShared_c : public AudioSoundSource_c
{
public:
    using AudioSoundSource_c::AudioSoundSource_c;

    float GetDistance() override { return 0.0f; }               // 0x82B6A3D0
    bool CheckSoundCulling() override { return false; }
    const float* GetPosition() override { return nullptr; }
    void Update() override { AudioSoundSource_UpdateSpeakerSource(this); }            // 0x821ED9F0
    bool Is3d() override { return false; }
    void Init(const float* position, uint32_t flags, AudioPath_c* path, int32_t chain, int32_t chain2) override; // 0x82B68620
    void SetPosition(const float*) override {}
    void SetCone(float, float, float, float, float, float, float, float) override {}
    void SetFront(const float*) override {}
    void SetTop(const float*) override {}
    void SetVelocity(const float*) override {}
    const X3DAudioCone* GetCone() override { return nullptr; }
    const float* GetFront() override { return nullptr; }
    const float* GetTop() override { return nullptr; }
    const float* GetVelocity() override { return nullptr; }
    void DebugDrawCone(float) override {}
    void DebugPrintCues(bool, bool) override {}
    void SetFlags(uint32_t flags) override { allowsDestroyAll = (flags & 8) == 0; } // 0x82B68660
    void SetPath(AudioPath_c*) override {}
    bool IsCloserThan(AudioSoundSource_c*) override { return false; }
    bool IsFartherThan(AudioSoundSource_c*) override { return false; }
    bool vf29() override { return false; }
    void AttachCue(void* handle, AudioCueInstance_c* cue) override; // 0x82B68930
};

// A sound on 2, 4 or 6 channels; vtable 0x820055C8, 0x180 bytes.
class AudioSoundSourceMulti_c : public AudioSoundSourceShared_c
{
public:
    AudioSoundSourceMulti_c(AudioWorkspace_c* workspace, int32_t channels); // 0x82B686C8
    ~AudioSoundSourceMulti_c() override = default; // 0x82B68738, slot 0: the deleting destructor

    void* PrepareSound(uint32_t cue, uint16_t flags, float delay, int32_t angle, bool* created) override; // 0x82B68870
    void* CreateSound(uint32_t cue, uint16_t flags, float delay, int32_t angle, bool distance,
                      bool* created) override; // 0x82B68790
};

// The centre speaker; vtable 0x820057A8, 0x180 bytes.
class AudioSoundSourceCentre_c : public AudioSoundSourceShared_c
{
public:
    explicit AudioSoundSourceCentre_c(AudioWorkspace_c* workspace); // 0x82B689A0
    ~AudioSoundSourceCentre_c() override = default; // 0x82B68AD0, slot 0: the deleting destructor

    void* PrepareSound(uint32_t cue, uint16_t flags, float delay, int32_t angle, bool* created) override; // 0x82B68A10
};

// The LFE; vtable 0x82005848, 0x180 bytes.
class AudioSoundSourceLFE_c : public AudioSoundSourceShared_c
{
public:
    explicit AudioSoundSourceLFE_c(AudioWorkspace_c* workspace); // 0x82B684F0
    ~AudioSoundSourceLFE_c() override = default; // 0x82B68670, slot 0: the deleting destructor

    void* PrepareSound(uint32_t cue, uint16_t flags, float delay, int32_t angle, bool* created) override; // 0x82B68560
};

// A sound a priority list keeps; 8 bytes on the Xbox.
struct AudioPrioritySound
{
    int32_t source; // 0x00, the sound source
    void* handle;   // 0x04, the sound handle
};

// A registered listener and the sound source made for it; 8 bytes on the Xbox.
struct AudioListenerSource
{
    int32_t listener; // 0x00, the listener
    int32_t source;   // 0x04, its sound source
};

// A workspace's sound sources by id; vtable 0x82005D28, 0x370 bytes on the Xbox. Source -2 is whichever multi
// channel source plays the handle.
class AudioSoundSourceManager_c : public AudioSoundSourceManagerInterface
{
public:
    explicit AudioSoundSourceManager_c(AudioWorkspace_c* workspace); // 0x82B58318
    static void operator delete(void* block) { AudioSpecialEffect_dtor(block); }

    virtual int32_t GetCentreSource() { return centreSource; }   // 0x82B53560, the centre source
    virtual int32_t GetLfeSource() { return lfeSource; }      // 0x82B53568, the LFE source
    virtual int32_t GetStereoSource() { return stereoSource; }   // 0x82B53570, the 2 channel source
    virtual int32_t GetQuadSource() { return quadSource; }     // 0x82B53578, the 4 channel source
    virtual int32_t GetSurroundSource() { return surroundSource; } // 0x82B53580, the 6 channel source
    virtual int32_t CreateSoundSource(int32_t type);                    // 0x82B57648
    virtual bool DestroySoundSource(int32_t source);                    // 0x82B58548
    virtual void DestroyAllSoundSources();                              // 0x82B57790
    virtual void SetSoundSourcePosition(int32_t source, const float* position);   // 0x8222D6A0
    virtual void SetSoundSourceDirection(int32_t source, const float* direction); // 0x821CE480
    virtual void SetSoundSourceUp(int32_t source, const float* up);               // 0x82B55D18
    virtual void SetSoundSourceVelocity(int32_t source, const float* velocity);   // 0x82B55D88
    virtual void SetSoundSourceCone(int32_t source, float innerAngle, float innerVolume, float innerReverb,
                                    float innerLpf, float outerAngle, float outerVolume, float outerReverb,
                                    float outerLpf); // 0x82B55DF8
    virtual void InitSoundSource(int32_t source, const float* position, uint32_t flags, int32_t path, int32_t chain,
                      int32_t chain2); // 0x82B55BE8
    virtual void SetSoundSourceEntity(int32_t source, Entity* entity, int32_t index);   // 0x82B55C68
    virtual void GetSoundSourceEntity(int32_t source, Entity** entity, int32_t* index); // 0x82B55CC0
    virtual void StopEntitySounds(const Entity* entity);                            // 0x82B54A08
    virtual void PauseAll(bool pause);                                  // 0x82B55260
    virtual void SetSoundSourceVolume(int32_t source, float volume);    // 0x82B553E8
    virtual float GetSoundSourceVolume(int32_t source);                 // 0x82B55460
    virtual void* PlaySoundOnSource(int32_t source, uint32_t cue, uint16_t flags, float delay, int32_t angle); // 0x82B53378, plays
    virtual void* PrepareSound(int32_t source, uint32_t cue, uint16_t flags, float delay, int32_t angle); // 0x82B585A0
    virtual void PlayOneShotSound(uint32_t cue, const float* position, int32_t chain, int32_t chain2, uint32_t sourceFlags,
                      uint16_t flags, float delay, int32_t angle); // 0x82B587A0, a one-shot 3d sound
    virtual void* PlaySoundMulti(uint32_t cue, uint16_t flags, float delay, int32_t angle); // 0x82B566D0
    virtual void* PrepareSoundMulti(uint32_t cue, uint16_t flags, float delay, int32_t angle); // 0x82B53620
    virtual void* PlaySoundCentreChannel(uint32_t cue, uint16_t flags, float delay, int32_t angle); // 0x82B566D8
    virtual void* PrepareSoundCentreChannel(uint32_t cue, uint16_t flags, float delay, int32_t angle); // 0x82B53628
    virtual void* PlaySoundLfeChannel(uint32_t cue, uint16_t flags, float delay, int32_t angle); // 0x82B566E0
    virtual void* PrepareSoundLfeChannel(uint32_t cue, uint16_t flags, float delay, int32_t angle); // 0x82B53630
    virtual void PlaySoundCentreChannelSpecial(uint32_t cue, uint16_t flags, float delay, int32_t angle,
                                               const float* position, int32_t* source, void** handle); // 0x82B543D8
    virtual void PlayPreparedSound(int32_t source, void** handle);                // 0x82B55EA8
    virtual void StopAllSounds(bool immediate);                                            // 0x82B54CA0
    virtual bool StopSound(int32_t source, void* handle, bool immediate);              // 0x82B55EF8, stops it
    virtual void PauseSound(int32_t source, void* handle, bool pause);            // 0x82B55F68
    virtual void* FindSoundByID(int32_t source, uint32_t cue);                    // 0x82B54F90
    virtual int32_t GetSoundInstancesNum(const std::vector<int32_t>* sources, uint32_t cue, int32_t listener,
                                         bool stopping);                          // 0x82B54FE8
    virtual bool IsSoundPlaying(int32_t source, void* handle);                    // 0x82B55188
    virtual void SetSoundVolume(int32_t source, void* handle, float volume);      // 0x821E1738
    virtual float GetSoundVolume(int32_t source, void* handle);                   // 0x82B55358
    virtual void SetSliderValue(int32_t source, void* handle, const char* name, float value); // 0x822231D0
    virtual float GetSliderValue(int32_t source, void* handle, const char* name); // 0x82B55540
    virtual int32_t GetCueSoundCount(uint32_t cue);                                           // 0x82B55750, its sounds
    virtual void GetSoundName(int32_t source, void* handle, std::string* out);    // 0x82B557F0
    virtual float GetSoundDuration(int32_t source, void* handle);                 // 0x82B555B8
    virtual void SetOnStopped(int32_t source, void* handle, AudioCueCallback callback, void* context); // 0x82B558B0
    virtual void SetOnPrepared(int32_t source, void* handle, AudioCueCallback callback, void* context); // 0x82B55900
    virtual void SetOnMarker(int32_t source, void* handle, AudioCueMarkerCallback callback, void* context); // 0x82B55950
    virtual void UnregisterAllListeners();                                        // 0x82B57AE0
    virtual int32_t GetListenerSoundSource(int32_t listener);                     // 0x82B546A0
    virtual void TransferSound(void* handle, int32_t source, int32_t target);     // 0x82B55660
    virtual void AddPriority(int32_t priority);                                   // 0x82B57BD8
    virtual int32_t GetSoundState(int32_t source, void* handle);                           // 0x8222D5D8, the cue's state
    virtual void ForgetCluster(int32_t cluster);                                           // 0x821F0A80
    virtual ~AudioSoundSourceManager_c(); // 0x82B584F8, slot 53: the deleting destructor (body 0x82B57478)

    AudioSystem_c* system;                                               // 0x04
    AudioWorkspace_c* ownerWorkspace;                                    // 0x08
    int32_t nextSourceId = 0;                                            // 0x0C, the next id
    std::map<int32_t, AudioSoundSource_c*> sources;                      // 0x10, the playing sound sources
    std::vector<AudioSoundSource_c*> stoppingSources;                    // 0xA0, the stopping ones
    std::map<uint32_t, int32_t> cueCounts;                               // 0xF0, the sounds of each cue id
    uint32_t soundCount = 0;                                             // 0x180, the sounds playing
    std::map<const void*, int32_t> handleSources;                        // 0x184, sound handle to sound source id
    std::vector<int32_t> priorities;                                     // 0x214, the priorities, lowest first
    std::map<int32_t, std::vector<AudioPrioritySound*>*> prioritySounds; // 0x264, each priority's sounds
    int32_t lowestPriority = -1;                                         // 0x2F4, the lowest priority
    int32_t highestPriority = -1;                                        // 0x2F8, the highest
    std::vector<AudioListenerSource*> listenerSources;                   // 0x2FC
    int32_t centreSource;                                                // 0x34C, the centre source (type 3)
    int32_t lfeSource;                                                   // 0x350, the LFE source (type 6)
    int32_t stereoSource;                                                // 0x354, the 2 channel source (type 2)
    int32_t quadSource;                                                  // 0x358, the 4 channel source (type 4)
    int32_t surroundSource;                                              // 0x35C, the 6 channel source (type 5)
    uint8_t isPaused = 0;                                                // 0x360, paused
    int32_t cullingScalar = 1;                                           // 0x364, the culling scalar
    int32_t unk368 = 0;                                                  // 0x368
    int32_t unk36C = 0;                                                  // 0x36C
};

AudioSoundSource_c* R1_Audio_AudioSoundSourceManager_c_CreateSoundSourceObject(AudioSoundSourceManager_c* manager,
                                                                               int32_t type); // 0x82B53078
int32_t R1_Audio_AudioSoundSourceManager_c_GetNextHandleID(AudioSoundSourceManager_c* manager); // 0x82B53510
bool AudioSoundSourceManager_SuspendSounds(AudioSoundSourceManager_c* manager); // 0x82B55A00, some still stopping
void AudioSoundSourceManager_ResumeSounds(AudioSoundSourceManager_c* manager); // 0x82B55AC8
void AudioSoundSourceManager_CreateSpeakerSources(AudioSoundSourceManager_c* manager, AudioWorkspace_c* workspace); // 0x82B531D0
void* R1_Audio_AudioSoundSourceManager_c_PrepareSoundMultiDispatcher(AudioSoundSourceManager_c* manager, uint32_t cue,
                                                                    uint16_t flags, float delay, int32_t angle,
                                                                    int32_t kind); // 0x82B533E8
void* AudioSoundSourceManager_PlaySoundMultiDispatcher(AudioSoundSourceManager_c* manager, uint32_t cue, uint16_t flags, float delay,
                           int32_t angle, int32_t kind); // 0x82B562C0
AudioSoundSource_c* R1_Audio_AudioSoundSourceManager_c_FindSoundSource(AudioSoundSourceManager_c* manager,
                                                                       int32_t source); // 0x8222D538
AudioSoundSource_c* R1_Audio_AudioSoundSourceManager_c_FindMultiSoundSource(AudioSoundSourceManager_c* manager,
                                                                            void* handle); // 0x82B54D68
bool R1_Audio_AudioSoundSourceManager_c_IsSoundPaused(AudioSoundSourceManager_c* manager, int32_t source,
                                                      void* handle); // 0x82B55FD8
int32_t R1_Audio_AudioSoundSourceManager_c_Get3DSoundsNum(AudioSoundSourceManager_c* manager); // 0x82B547A8
bool R1_Audio_AudioSoundSourceManager_c_CanDestroySoundSource(AudioSoundSourceManager_c* manager,
                                                              int32_t source); // 0x82B54298
bool R1_Audio_AudioSoundSourceManager_c_DestroySoundSourceAlways(AudioSoundSourceManager_c* manager,
                                                                 int32_t source); // 0x82B576B0
bool R1_Audio_AudioSoundSourceManager_c_IsListenerRegistered(AudioSoundSourceManager_c* manager,
                                                             int32_t listener); // 0x82B54598
void R1_Audio_AudioSoundSourceManager_c_FindStopCandidates(AudioSoundSourceManager_c* manager, int32_t priority,
                                                           std::vector<AudioSoundSource_c*>* out, bool, bool,
                                                           bool); // 0x82B572B0
bool AudioSoundSourceManager_MakeRoomForSound(AudioSoundSourceManager_c* manager, AudioSoundSource_c* source, int32_t priority,
                            bool steal); // 0x82B57ED0, room for the sound
void AudioSoundSourceManager_RegisterSoundID(AudioSoundSourceManager_c* manager, uint32_t cue); // 0x82B58240, counts it
void R1_Audio_AudioSoundSourceManager_c_AddSoundToPriorityLists(AudioSoundSourceManager_c* manager, int32_t source,
                                                                void* handle, int32_t priority); // 0x82B57DB8
void R1_Audio_AudioSoundSourceManager_c_UnregisterSoundID(AudioSoundSourceManager_c* manager, uint32_t cue); // 0x82263490
void AudioSoundSourceManager_ForgetSoundHandle(AudioSoundSourceManager_c* manager, const void* handle); // 0x821CAA40, forgets it
void R1_Audio_AudioSoundSourceManager_c_UpdatePlayingSoundSources(AudioSoundSourceManager_c* manager); // 0x82222BC8
void R1_Audio_AudioSoundSourceManager_c_UpdateStoppingSoundSources(AudioSoundSourceManager_c* manager); // 0x821CADA0
void AudioSoundSourceManager_UpdateAll(AudioSoundSourceManager_c* manager); // 0x82251090
void R1_Audio_AudioSoundSourceManager_c_UpdateSoundVolume(AudioSoundSourceManager_c* manager, int32_t source,
                                                          void* handle); // 0x82B554C8
void R1_Audio_AudioSoundSourceManager_c_EnableLowPassFiltering(AudioSoundSourceManager_c* manager, int32_t source,
                                                               void* handle, bool enable); // 0x82B559A0
void AudioSoundSourceManager_DebugPrintCues(AudioSoundSourceManager_c* manager, bool text, bool draw); // 0x82B54890
bool R1_Audio_AudioSoundSourceManager_c_RegisterListener(AudioSoundSourceManager_c* manager, int32_t listener); // 0x82B578D8
bool R1_Audio_AudioSoundSourceManager_c_UnregisterListener(AudioSoundSourceManager_c* manager,
                                                           int32_t listener); // 0x82B579B0
void R1_Audio_AudioSoundSourceManager_c_SetSoundSourceListener(AudioSoundSourceManager_c* manager, int32_t source,
                                                               int32_t listener); // 0x82B551F0
int32_t AudioSoundSourceManager_GetSoundCueId(AudioSoundSourceManager_c* manager, int32_t source, const void* handle); // 0x82B55858
int32_t AudioSoundSource_GetSoundCueId(AudioSoundSource_c* source, void* handle); // 0x82B5DC10, the cue id
void AudioSoundSource_SetSoundVolume(AudioSoundSource_c* source, void* handle,
                                                              float volume); // 0x821E16A0
void AudioSoundSource_SetSliderValue(AudioSoundSource_c* source, void* handle,
                                                              const char* name, float value); // 0x82223168
void AudioSoundSource_SetOnStopped(AudioSoundSource_c* source, void* handle, AudioCueCallback callback,
                               void* context); // 0x82B5D2E8
void AudioSoundSource_SetOnPrepared(AudioSoundSource_c* source, void* handle, AudioCueCallback callback,
                               void* context); // 0x82B5D338
void AudioSoundSource_SetOnMarker(AudioSoundSource_c* source, void* handle, AudioCueMarkerCallback callback,
                               void* context); // 0x82B5D388
void AudioCueInstance_SetOnStopped(AudioCueInstance_c* cue, AudioCueCallback callback, void* context); // 0x82B5A1E0
void AudioCueInstance_SetOnPrepared(AudioCueInstance_c* cue, AudioCueCallback callback, void* context); // 0x82B5A1D0
void AudioCueInstance_SetOnMarker(AudioCueInstance_c* cue, AudioCueMarkerCallback callback,
                                        void* context); // 0x82B5A1F0
int32_t AudioSoundSource_GetSoundState(AudioSoundSource_c* source, void* handle); // 0x8222D630, the cue's state

// The engine's lookups and helpers the sound sources use.
AudioCueInfo_c* R1_Audio_AudioSystem_c_GetCueInfo(AudioSystem_c* system, uint32_t cue); // 0x82B49D30, else missingCue's
void AudioSystem_AddLoudSoundRecord(AudioSystem_c* system, const void* record); // 0x82B4AF18
void AudioSystem_DrawWorldText(AudioSystem_c* system, const AudioDebugText* text);   // 0x82B49350
void AudioSystem_DrawDebugShape(AudioSystem_c* system, const AudioDebugShape* shape); // 0x82B493B0
float AudioSystem_LoudnessToRadius(AudioSystem_c* system, uint32_t loudness); // 0x82B493D8, the loudness radius
void AudioSystem_GetReverbAt(AudioSystem_c* system, const float* position, uint32_t workspace,
                                       uint32_t* reverb, float* level); // 0x82B49410
bool AudioSystem_IsUnderwater(AudioSystem_c* system,
                                                            const float* position); // 0x82206D00, underwater
float AudioSystem_DopplerToPitch(AudioSystem_c* system, float doppler); // 0x821F5430, in semitones
void R1_Audio_AudioWorkspaceManager_c_AddSound(AudioWorkspaceManager_c* manager, uint32_t workspace, int32_t source,
                                               void* handle); // 0x82B4FF98
void R1_Audio_AudioWorkspace_c_AddSound(AudioWorkspace_c* workspace, int32_t source, void* handle); // 0x82B62880
void R1_Audio_AudioWorkspaceManager_c_RemoveSound(AudioWorkspaceManager_c* manager, uint32_t workspace,
                                                  int32_t source, void* handle); // 0x822640B8
void R1_Audio_AudioWorkspace_c_RemoveSound(AudioWorkspace_c* workspace, int32_t source, void* handle); // 0x82264120
AudioPath_c* R1_Audio_AudioPathManager_c_GetAudioPath(AudioPathManager_c* manager, int32_t path); // 0x82B63878

// The cluster calls the 3d sound sources make.
int32_t R1_Audio_AudioSubmixVoiceManager_c_CreateCluster(AudioSubmixVoiceManager_c* manager, const int32_t* ids,
                                                         const int32_t* idsEnd, int32_t listener, uint32_t reverb,
                                                         int32_t channels, uint8_t stage, int32_t chain); // 0x821D2480
const float* AudioCluster_GetPositionById(AudioSubmixVoiceManager_c* manager, int32_t cluster); // 0x821EEFC0
void AudioCluster_AddSound(AudioCluster_c* cluster, const float* position); // 0x82230950, adds a sound
void AudioSubmixVoiceManager_AddSoundToCluster(AudioSubmixVoiceManager_c* manager, int32_t cluster,
                                                             const float* position, float distance,
                                                             int32_t listener); // 0x822308E0
void AudioSubmixVoiceManager_AddSoundToNewCluster(AudioSubmixVoiceManager_c* manager,
                                                                      int32_t cluster, const float* position,
                                                                      float distance, int32_t listener,
                                                                      uint32_t workspace); // 0x82256858
void AudioSubmixVoiceManager_SetClusterEmitter(AudioSubmixVoiceManager_c* manager,
                                                                      int32_t cluster, const float* velocity,
                                                                      const float* front, const float* top,
                                                                      const X3DAudioCone* cone,
                                                                      float radius); // 0x82251E20
int32_t AudioSubmixVoiceManager_GetClusterSoundCount(AudioSubmixVoiceManager_c* manager,
                                                                         int32_t cluster); // 0x82B60AB8
float AudioSubmixVoiceManager_GetClusterMergeDistanceSq(AudioSubmixVoiceManager_c* manager, int32_t cluster); // 0x82236A48
void AudioSubmixVoiceManager_GetClusterOcclusion(AudioSubmixVoiceManager_c* manager, int32_t cluster, float* occlusion, uint8_t* flag,
                     float* volume); // 0x822014F8

// The path maths the 3d line sources and GetVarValue use.
int32_t Vector3_ClosestPointOnSegment(const float* point, const float* a, const float* b, float* out); // 0x82207050
float R1_Audio_AudioPath_c_ProjectOntoSegment(AudioPath_c* path, const float* position, const float* a,
                                              const float* b); // 0x8225B078
void AudioPath_GetClosestPoint(AudioPath_c* path, const float* position, float* out); // 0x82206D80, the closest point
void AudioPath_DebugPrint(AudioPath_c* path, const float* position, const float* closest); // 0x8223A658
float R1_Audio_AudioPath_c_GetVarValue(AudioPath_c* path, const float* position); // 0x821C1A60
void R1_Audio_AudioPath_c_AddRef(AudioPath_c* path);  // 0x82B67178
void R1_Audio_AudioPath_c_Release(AudioPath_c* path); // 0x82B67120
extern uint8_t g_printsSoundSources3d; // set: 3d sound sources print their state; nothing sets it
extern uint8_t g_drawsSoundSources3d;  // set: and draw a sphere
extern uint8_t g_drawsAudioPaths;      // set: paths draw themselves; nothing sets it

// The one-line getters and setters of the classes above.
#include "game/r1_audio_accessors.h"
