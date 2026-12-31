#pragma once

#include <array>
#include <cstdarg>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "core/asset_id.h"
#include "core/caff.h"
#include "game/audio_main.h"

// The R1 audio engine: the game's layer over XACT and XAudio.

class AudioCategoryManager_c;
class AudioDSPManager_c;
class AudioListenerManager_c;
class AudioSoundSourceManager_c;
class AudioWavebankManager_c;
class IXACTEngine;
class IXAudioSubmixVoice;
class IXACTWaveBank;
struct AudioWavebankDesc;
struct AudioWorkspace_c;
struct XactNotification;
class AudioCueInfo_c;
class AudioCueInstance_c;
class AudioSoundbank_c;
class AudioWavebank_c;
class IXACTSoundBank;
struct AudioSoundbankDesc;

void AudioSpecialEffect_dtor(void* block); // 0x82B6A168, every R1 object's operator delete

// One global variable default in AudioSystemData.
struct AudioVariableInit
{
    CaffPtr<const char> name;
    float value;
    uint8_t hasDefault; // 0x08, LoadSystemData skips entries where it's 0
};
static_assert(sizeof(AudioVariableInit) == 0x0C);

// What AudioSystem_c::LoadSystemData reads, the asset Audio_LoadSystemData hands it.
struct AudioSystemData
{
    uint32_t settingsSize;                       // 0x00, the size of settings
    CaffPtr<const void> settings;                // 0x04, the XACT global settings InitXACT copies
    uint32_t variableCount;                      // 0x08, variables's count
    CaffPtr<const AudioVariableInit> variables;  // 0x0C
    uint32_t wavebankCount;                      // 0x10, wavebanks's count
    CaffPtr<const AudioWavebankDesc> wavebanks;  // 0x14, the wavebanks
    uint32_t soundbankCount;                     // 0x18, soundbanks's count
    CaffPtr<const AudioSoundbankDesc> soundbanks; // 0x1C, the soundbanks
};
static_assert(sizeof(AudioSystemData) == 0x20);

// A cue parameter in a cue's data.
struct AudioCueParamDesc
{
    CaffPtr<const char> category; // 0x00, its name
    float targetVolume;           // 0x04
    float fadeInTime;             // 0x08
    float fadeOutTime;            // 0x0C
};
static_assert(sizeof(AudioCueParamDesc) == 0x10);

// A point of a cue's distance volume curve; 8 bytes on the Xbox.
struct AudioCuePair
{
    float distance; // 0x00, the distance
    float volume;   // 0x04, the volume
};

// A soundbank's cue, as the soundbank asset lists it.
struct AudioCueDesc
{
    CaffPtr<const char> soundbankCueName;  // 0x00, the name the soundbank knows it by
    CaffPtr<const char> name;              // 0x04
    uint32_t id;                           // 0x08, the cue id
    uint16_t wavebankCount;                // 0x0C, wavebankIds's count
    CaffPtr<const uint32_t> wavebankIds;   // 0x10, the wavebank ids it plays from
    float minDistance;                     // 0x14
    float maxDistance;                     // 0x18
    CaffPtr<const char> unk1C;             // 0x1C
    uint32_t priority;                     // 0x20
    uint16_t unk24;                        // 0x24, 255 for none
    uint16_t channelCount;                 // 0x26
    uint8_t isInteractive;                 // 0x28
    float interactiveValue;                // 0x2C
    CaffPtr<const char> interactiveSlider; // 0x30
    uint32_t loudness;                     // 0x34
    uint32_t coneLoudness;                 // 0x38
    uint32_t sends[8];                     // 0x3C
    uint32_t sendLevels[5];                // 0x5C
    uint32_t sliderCount;                  // 0x70, sliders's count
    CaffPtr<const CaffPtr<const char>> sliders; // 0x74, names
    uint32_t distancePointCount;           // 0x78, distanceCurve's count
    CaffPtr<const AudioCuePair> distanceCurve; // 0x7C
    uint32_t duckCount;                    // 0x80, ducks's count
    CaffPtr<const AudioCueParamDesc> ducks; // 0x84
    uint32_t specialEffect[5];             // 0x88
    uint32_t flags;                        // 0x9C
    uint32_t lowPassSettings[4];           // 0xA0
    float filterScale;                     // 0xB0
};
static_assert(sizeof(AudioCueDesc) == 0xB4);

// The cue AudioSystem_c::AddCue adds, outside any soundbank; 0xAC bytes on the Xbox.
struct AudioCueDesc2
{
    const char* name;              // 0x00, the cue's name, hashed for its id
    const char* soundbankCueName;  // 0x04
    const char* soundbankName;     // 0x08, hashed for AudioCueInfo_c::soundbankId
    const char* unk0C;             // 0x0C
    uint32_t unk10;                // 0x10, 255 for none
    uint32_t priority;             // 0x14
    uint32_t channelCount;         // 0x18
    float maxDistance;             // 0x1C
    uint8_t isInteractive;         // 0x20
    float interactiveValue;        // 0x24
    const char* interactiveSlider; // 0x28
    AssetId assetId;               // 0x2C
    uint32_t loudness;             // 0x30
    uint32_t sends[8];             // 0x34
    uint32_t sendLevels[5];        // 0x54
    uint32_t sliderCount;          // 0x68, sliders's count
    const char* const* sliders; // 0x6C, names
    uint32_t distancePointCount;       // 0x70, distanceCurve's count
    const AudioCuePair* distanceCurve; // 0x74
    uint32_t specialEffect[5];         // 0x78
    uint32_t duckCount;                // 0x8C, ducks's count
    const AudioCueParamDesc* ducks;    // 0x90
    uint32_t unk94;                    // 0x94
    uint32_t lowPassSettings[4];       // 0x98
    float filterScale;                 // 0xA8
};

// A cue parameter as AudioCueInfo_c keeps it; 40 bytes on the Xbox.
struct AudioCueParam
{
    std::string category; // 0x00, the name
    float targetVolume;   // 0x1C
    float fadeInTime;     // 0x20
    float fadeOutTime;    // 0x24
};

// vtable 0x820B0E20; 0x2C0 bytes on the Xbox. A cue, by id in AudioSystem_c::cues.
// Each constructor leaves some members unset on the Xbox; here they start at 0.
class AudioCueInfo_c
{
public:
    AudioCueInfo_c(const AudioCueDesc* desc, AudioSoundbank_c* soundbank, AssetId assetId); // 0x82B52978
    explicit AudioCueInfo_c(const AudioCueDesc2* desc);                                  // 0x82B52418
    virtual ~AudioCueInfo_c() = default; // 0x82B51CF0, slot 0: the deleting destructor (body 0x82B51820)
    static void operator delete(void* block) { AudioSpecialEffect_dtor(block); }

    AssetId assetId = 0;          // 0x04
    uint32_t id = 0;              // 0x08, the cue id
    std::string name;             // 0x0C
    std::string soundbankCueName; // 0x28
    AudioSoundbank_c* soundbank = nullptr; // 0x44, the soundbank
    uint32_t soundbankId = 0;  // 0x48, the soundbank's id
    std::string soundbankName; // 0x4C, the soundbank's name
    uint16_t cueIndex = 0;     // 0x68, the cue's index in the soundbank, 0xFFFF when it has none
    std::vector<AudioWavebank_c*> wavebanks; // 0x6C, the wavebanks it plays from
    uint32_t flags = 0;        // 0xBC, bit 0 read by Audio_IsCueLooping, bit 31 by the prepare dispatcher
    std::string unkC0;         // 0xC0
    int32_t unkDC = 0;         // 0xDC
    uint32_t priority = 0;     // 0xE0
    uint32_t channelCount = 0; // 0xE4
    float minDistance = 0.0f;  // 0xE8
    float maxDistance = 0.0f;  // 0xEC, the distance past which it is culled
    std::vector<AudioCuePair> distanceCurve; // 0xF0, the distance volume curve
    std::vector<std::string> sliders;        // 0x140, names
    std::vector<uint32_t> sliderHashes;      // 0x190, sliders's hashes
    uint8_t isInteractive = 0;      // 0x1E0
    float interactiveValue = 0.0f;  // 0x1E4
    std::string interactiveSlider;  // 0x1E8
    uint32_t loudness = 0;          // 0x204
    uint32_t coneLoudness = 0;      // 0x208
    uint32_t sends[8] = {};         // 0x20C
    uint32_t sendLevels[5] = {};    // 0x22C
    uint32_t specialEffect[5] = {}; // 0x240
    std::vector<AudioCueParam> ducks;     // 0x254
    float unk2A4 = 0.0f;              // 0x2A4
    float unk2A8 = 0.0f;              // 0x2A8
    uint32_t lowPassSettings[4] = {}; // 0x2AC
    float filterScale = 0.0f;         // 0x2BC
};

// A soundbank in the AudioSystemData asset.
struct AudioSoundbankDesc
{
    uint32_t dataSize;                 // 0x00, soundbankData's size
    CaffPtr<const void> soundbankData; // 0x04, the XACT soundbank data
    CaffPtr<const char> name;          // 0x08, its name
    uint32_t id;                       // 0x0C, its id, 0xFFFFFFFF to hash the name
    uint32_t cueCount;                 // 0x10, cues's count
    CaffPtr<const AudioCueDesc> cues;  // 0x14, its cues
};
static_assert(sizeof(AudioSoundbankDesc) == 0x18);

// 0x2C bytes on the Xbox, no vtable. Holds a copy of the soundbank data XACT plays from.
class AudioSoundbank_c
{
public:
    AudioSoundbank_c(const AudioSoundbankDesc* desc, AssetId assetId); // 0x82B68220
    ~AudioSoundbank_c();                                               // 0x82B68418

    uint32_t id;                             // 0x00, the id
    AssetId assetId;                         // 0x04
    void* soundbankData = nullptr;           // 0x08, the data copy
    IXACTSoundBank* xactSoundbank = nullptr; // 0x0C
    std::string name;                        // 0x10, the name
};

// The links of a queued XACT notification; a list's head is one too, the first node's previous pointing back at it.
struct AudioNotificationLink
{
    AudioNotificationLink* previous = nullptr; // 0x00, the previous
    AudioNotificationLink* next = nullptr;     // 0x04, the next
};

// The managers' interfaces: all their slots but the destructor are pure. The listener and path managers share one.
class AudioSystemInterface // 0x820AE908
{
public:
    virtual ~AudioSystemInterface() = default; // 0x82B48E50, the deleting destructor
};
class AudioWorkspaceManagerInterface // 0x820B0588
{
public:
    virtual ~AudioWorkspaceManagerInterface() = default; // 0x82B4F380, the deleting destructor
};
class AudioSoundSourceManagerInterface // 0x820B0EB0
{
public:
    virtual ~AudioSoundSourceManagerInterface() = default; // 0x82B53030, the deleting destructor
};
class AudioWavebankManagerInterface // 0x820B2568
{
public:
    virtual ~AudioWavebankManagerInterface() = default; // 0x82B589B8, the deleting destructor
};
class AudioPathListenerInterface // 0x820B7584
{
public:
    virtual ~AudioPathListenerInterface() = default; // 0x82B631A0, the deleting destructor
};

// vtable 0x82005280; 0x200 bytes on the Xbox. AudioSystem_GetInstance makes the one instance.
class AudioSystem_c : public AudioSystemInterface
{
public:
    AudioSystem_c(); // 0x82B4A760

    virtual void Init(const AudioManagerConfig* config);                       // 0x82B4D058
    virtual void ShutDown();                                                        // 0x82B4D7A8, the shutdown
    virtual void LoadSystemData(const AudioSystemData* data, const char* directory, AssetId id); // 0x82B4D518
    virtual void UnloadAsset(AssetId id); // 0x82B4D630, unloads what the asset brought, or everything with XACT's asset
    virtual void Tick(float frameTime);                                        // 0x822511A0
    virtual uint32_t GetEngineStatus();                                               // 0x8230E408
    virtual void AddCue(const AudioCueDesc2* desc); // 0x82B4C540, adds a cue
    virtual void SetDefaultDistanceScalar(float value);                                      // 0x82B49320
    virtual float GetDefaultDistanceScalar();                                  // 0x821EBE60
    virtual void GlobalVariableSetValue(const char* name, float value); // 0x821C1C18
    virtual void GlobalVariableResetValue(const char* name);            // 0x82B4AAE0
    virtual float GlobalVariableGetValue(const char* name);             // 0x82B4ACC0
    virtual void SetMeterWorkspace(uint32_t value);                                  // 0x82B49328
    virtual uint32_t GetMeterWorkspace();                                       // 0x82B49330
    virtual void GetLoudSoundRecords(std::vector<void*>* out);                         // 0x82B4AF48, copies loudSoundRecords
    virtual uint32_t GetSoundChannelNum(uint32_t cue);                  // 0x82B49C78
    virtual bool IsCueAttachedToSlider(uint32_t cue, uint32_t slider);  // 0x82B49BB0
    virtual uint32_t GetSoundWorkspace(const void* handle);                          // 0x82222E90, the handle's workspace
    virtual int32_t GetSoundCueId(const void* handle);                           // 0x82B48EB0
    virtual bool IsSameCue(uint32_t cue, uint32_t cue2); // 0x82B4C408, same soundbank and same name
    virtual void vf20(uint32_t value);                                         // 0x82B492E0
    virtual void vf21(uint32_t value);                                         // 0x82B493D0
    virtual void PrintResourceStats();                                         // 0x82B4B160
    virtual void PrintVoiceStats();                                            // 0x82B4B450
    virtual void PrintSpeakerConfig();                                         // 0x82B4B038
    virtual void PrintCueTable();                                              // 0x82B4B8F8
    virtual void PrintVolumeInfo();                                            // 0x82B4BD18
    virtual uint32_t GetFirstCueId();                                          // 0x82B4BF20
    virtual uint32_t GetNextCueId(uint32_t cue);                               // 0x82B4BFC8
    virtual uint32_t GetRandomCueId();                                    // 0x82B4C0C0, a random cue's id
    virtual void PrintGlobalVariables();                                       // 0x82B4AD90
    virtual ~AudioSystem_c(); // 0x82B4D8E8, slot 31: the deleting destructor
    static void operator delete(void* block) { AudioSpecialEffect_dtor(block); }
    virtual void ResetGlobalVariables(); // 0x82B4ABC0, every global variable back to its default
    virtual void CheckClipping(); // 0x82B4B810, draws the level meters
    virtual void ResetPeakLevels(); // 0x82B4B888
    virtual void ToggleLoudSoundChecks(); // 0x82B48E98

    IXACTEngine* xactEngine = nullptr;  // 0x04, made by InitXACT
    AudioOpenFile openFile = nullptr;   // 0x08
    AudioReadFile readFile = nullptr;   // 0x0C
    AudioCloseFile closeFile = nullptr; // 0x10
    uint32_t unk14 = 0;                 // 0x14
    uint16_t streamingPacketSize = 0;   // 0x18, 64 when the config gives 0
    float wavebankUnloadDelay = 0.0f;   // 0x1C
    uint32_t wavebankMemoryLimit = 0;   // 0x20
    uint8_t loadsWavebanksOnDemand = 0; // 0x24
    AudioGetListener getListener = nullptr;       // 0x28
    AudioGetEntityFrame getEntityFrame = nullptr; // 0x2C
    uint8_t usesCueDistances = 0;     // 0x30
    uint8_t cullsSounds = 1;          // 0x31
    uint8_t usesDoppler = 1;          // 0x32
    float dopplerScale = 1.0f;        // 0x34
    uint8_t usesAllListeners = 1;     // 0x38
    float distanceScalar = 1.0f;      // 0x3C, scales X3DAudio's speed of sound
    uint32_t maxPreparesPerFrame = 0; // 0x40
    float maxPrepareWait = 0.0f;      // 0x44
    uint32_t preparesThisFrame = 0;   // 0x48, cleared by every running Tick
    int32_t missingCue = -1;          // 0x4C
    uint8_t makesFilterChain = 0;     // 0x50
    uint32_t status = 0;              // 0x54, the status: 1 after Init, 2 after InitXACT
    float systemVolume = 0.0f;        // 0x58
    uint8_t unk5C = 1;                // 0x5C
    AudioWavebankManager_c* wavebankManager = nullptr;   // 0x60
    std::vector<AudioSoundbank_c*>* soundbanks = nullptr; // 0x64, R1_Audio_GetSoundbankVector's object
    AudioCategoryManager_c* categoryManager = nullptr;   // 0x68, AudioCategoryManager_GetInstance's object
    AudioWorkspaceManager_c* workspaceManager = nullptr; // 0x6C
    std::recursive_mutex notificationLock;               // 0x70, an RTL_CRITICAL_SECTION on the Xbox
    AudioNotificationLink notifications;                 // 0x8C, the XACT notifications waiting for NotificationTick
    float channelAzimuths[13] = {};                      // 0x94, angles in radians set by the constructor
    uint8_t x3dAudioHandle[0x14] = {};                   // 0xC8, the X3DAudio handle
    std::map<uint32_t, AudioCueInfo_c*>* cues = nullptr; // 0xDC, by cue id
    std::map<const void*, AudioCueInstance_c*>* cueInstances = nullptr; // 0xE0, cue handle (the IXACTCue) to instance
    std::map<const void*, uint32_t>* cueWorkspaces = nullptr;     // 0xE4, cue handle to workspace
    std::vector<void*> loudSoundRecords;                       // 0xE8, R1 objects; reserved to max3dSounds by Init
    int32_t nextSoundHandle = 1;                               // 0x138
    int32_t unk13C = -1;                                       // 0x13C, set by vf20
    uint32_t unk140 = 16;                                      // 0x140
    uint32_t reverbVoiceStage = 0;                             // 0x144, set by InitXAudio
    uint32_t unk148 = 3;                                       // 0x148, set by vf21
    uint32_t meterWorkspace = 0;                               // 0x14C
    int32_t connectionModel = -1;                              // 0x150
    uint8_t usesPeakMeter = 0;                                 // 0x154
    float rearShares[4] = {};                                  // 0x158
    void* xactSettings = nullptr;                              // 0x168, InitXACT's copy of the global settings
    AssetId xactAsset = 0xFFFFFFFF;                            // 0x16C, the asset UnloadAsset shuts XACT down for
    uint8_t usesReverb = 1;                                    // 0x170
    uint8_t listenerReverbOnly = 1;                            // 0x171
    int32_t loudSoundThreshold = -1;                           // 0x174
    IXAudioSubmixVoice* masteringVoice = nullptr;              // 0x178, the voice with the compressor and peak meter
    float metresPerUnit = 0.0f;                                // 0x17C
    float speedOfSound = 0.0f;                                       // 0x180
    float speakerAngles[5] = {};                               // 0x184
    int32_t max3dSounds = 0;                                   // 0x198
    void (*onOutOfMemory)() = nullptr;                         // 0x19C, called first by R1_Audio_OutOfMemory
    AudioPrint printInfo = nullptr;                            // 0x1A0, R1_Audio_Info's
    AudioPrint printWarning = nullptr;                         // 0x1A4, R1_Audio_PrintWarning's
    AudioPrint printError = nullptr;                           // 0x1A8, R1_Audio_Warning's and R1_Audio_Error's
    AudioDebugTextCallback drawWorldText = nullptr;            // 0x1AC, text in the world
    AudioDebugTextCallback drawLevelMeterText = nullptr;       // 0x1B0, the level meters' text
    AudioDebugTextCallback printDebugText = nullptr;           // 0x1B4, the debug text output
    AudioDebugShapeCallback drawDebugShape = nullptr;          // 0x1B8, the debug shapes
    AudioGetFrame getFrame = nullptr;                          // 0x1BC
    AudioToFloat loudnessToRadius = nullptr;                   // 0x1C0
    AudioGetCueEffects getCueEffects = nullptr;                // 0x1C4, the secondary DSP effect values
    AudioGetListenerReverb getReverb = nullptr;                // 0x1C8
    AudioIsUnderwater isUnderwater = nullptr;                  // 0x1CC
    AudioGetViewportMode getViewportMode = nullptr;            // 0x1D0
    AudioAppendDebugText appendDebugText = nullptr;            // 0x1D4
    XactReadFile xactReadFile = nullptr;                       // 0x1D8
    XactGetOverlappedResult xactGetOverlappedResult = nullptr; // 0x1DC
    uint8_t prefixesPrints = 0;                                // 0x1E0, the prints say what kind they are
    std::map<std::string, float>* variableDefaults = nullptr; // 0x1E4, global variable values by name
    uint32_t lastFrame = 0xFFFFFFFF; // 0x1E8, Tick's last frame
    float unk1EC = 0.0f;             // 0x1EC
    int32_t unk1F0 = -1;             // 0x1F0
    float unk1F4 = 0.0f;             // 0x1F4
    uint32_t unk1F8 = 0;             // 0x1F8, cleared by Tick
    uint8_t zeroesCentre = 0;        // 0x1FC
};

// vtable 0x82003DF8; 0x9C bytes on the Xbox. The Xbox warns on every unknown workspace id.
class AudioWorkspaceManager_c : public AudioWorkspaceManagerInterface
{
public:
    AudioWorkspaceManager_c(); // 0x82B4FCD0
    // Null when it exists; this only jumps to 0x82B4FEC0.
    virtual AudioWorkspace_c* CreateWorkspaceObject(uint32_t workspace);            // 0x82B50008
    virtual uint32_t CreateWorkspace();                                             // 0x82B4FDB0, the new id
    virtual void DestroyWorkspace(uint32_t workspace);                              // 0x82B4FB40, at once
    virtual void StopAllSounds(int32_t workspace, uint32_t immediate);              // 0x82B4F538, -1 is every one
    virtual void PauseAllSounds(uint32_t workspace, bool pause);                    // 0x82B4F608
    virtual bool IsPaused(uint32_t workspace);                                      // 0x82B4F668
    virtual void SetVolume(uint32_t workspace, float volume);                       // 0x82B4F6D0
    virtual float GetVolume(uint32_t workspace);                                    // 0x821E1570
    virtual void Mute(uint32_t workspace, bool mute);                               // 0x82B4F730
    virtual bool IsMuted(uint32_t workspace);                                       // 0x82B4F790
    virtual void SetDistanceScalar(uint32_t workspace, float scalar);               // 0x82B4F7F8
    virtual float GetDistanceScalar(uint32_t workspace);                            // 0x82B4F858
    virtual void DebugPrintCues(uint32_t workspace, int32_t printsText, int32_t drawsShapes); // 0x82B4F8C0
    virtual void BeginOcclusionQueries(uint32_t workspace);  // 0x821BD168, Audio_BeginOcclusionQueries's
    virtual void* GetNextOcclusionQuery(uint32_t workspace); // 0x82259560, Audio_GetNextOcclusionQuery's, null once there are no more
    virtual void EndOcclusionQueries(uint32_t workspace);  // 0x82267710, Audio_EndOcclusionQueries's
    virtual ~AudioWorkspaceManager_c(); // 0x82B4FD60, slot 16: the deleting destructor
    virtual void Update(float frameTime);     // 0x822510C8, AudioSystem_c::Tick's
    virtual void EnableLowPassFiltering(uint32_t workspace, bool enable); // 0x82B4F910, the workspace's low-pass filtering
    virtual void SuspendWorkspace(uint32_t workspace);  // 0x82B4FA10, holds its cues and stops updating it
    virtual void ResumeWorkspace(uint32_t workspace);  // 0x82B4FA40, releases them and updates it again
    static void operator delete(void* block) { AudioSpecialEffect_dtor(block); }

    AudioSystem_c* system;                            // 0x04
    std::map<uint32_t, AudioWorkspace_c*> workspaces; // 0x08, by workspace id
    uint32_t nextWorkspaceId = 0;                     // 0x98, the next id CreateWorkspace tries
};

// Deletes the workspace at once; false when the id is unknown.
bool R1_Audio_AudioWorkspaceManager_c_DeleteWorkspace(AudioWorkspaceManager_c* manager, uint32_t workspace); // 0x82B4FA70

// A workspace, built in memory R1_Audio_Alloc gives, and torn down before that memory is freed.
AudioWorkspace_c* R1_Audio_AudioWorkspace_c_AudioWorkspace_c(void* memory, uint32_t workspace); // 0x82B62638
void R1_Audio_AudioWorkspace_c_DeleteAudioWorkspace_c(AudioWorkspace_c* workspace);             // 0x82B62090
void R1_Audio_UpdateManagers(AudioWorkspace_c* workspace, float frameTime);                     // 0x82251020

// XAudio's effect parameter, effect init and voice effect chain (library), as the Xbox lays them out.
union XAudioEffectParam
{
    float value[2];
    struct
    {
        void* buffer;
        uint32_t size;
    } data;
};
struct XAudioEffectInit
{
    uint8_t effectId;
    void* context;
};
struct XAudioVoiceEffectChain
{
    uint8_t effectCount;
    XAudioEffectInit** effectInit;
};

// What XAudio hands an effect's callbacks, and what an effect reports about itself (library).
struct XAudioEffectInfo
{
    uint8_t flags;       // 0x00
    uint16_t tailFrames; // 0x02
};
struct XAudioEffectCreateInfo
{
    uint32_t effectId;
    void* context;          // 0x04
    uint32_t channelCount;  // 0x08, the peak meter's channels
    uint32_t historyLength; // 0x0C, the peak meter's history length
};
class XAudioEffectAllocator
{
public:
    virtual void vf0() = 0;
    virtual void vf1() = 0;
    virtual void vf2() = 0;
    virtual void vf3() = 0;
    virtual void vf4() = 0;
    virtual void* Allocate(uint32_t size) = 0; // allocates
};

// An effect parameter's range and default; vtable 0x820B97C0, 0x14 bytes on the Xbox.
class AudioDSPEffectParam_c
{
public:
    AudioDSPEffectParam_c() = default;           // 0x82B6CF40
    virtual ~AudioDSPEffectParam_c() = default;  // 0x82B6CF88, slot 0: the deleting destructor
    static void operator delete(void* block) { AudioSpecialEffect_dtor(block); }

    float minValue = 0.0f;     // 0x04, the lowest value
    float maxValue = 0.0f;     // 0x08, the highest value
    float defaultValue = 0.0f; // 0x0C, the default
    uint8_t hasRange = 0;      // 0x10, set once the range is
};

void AudioDSPEffectParam_SetRange(AudioDSPEffectParam_c* param, float low, float high, float value); // 0x82B6CF70
void R1_Audio_AudioDSPEffectParam_c_Update(AudioDSPEffectParam_c* param, IXAudioSubmixVoice* voice,
                                           uint32_t effect, uint32_t index, float value);     // 0x821F3BC0
void AudioDSPEffectParam_UpdateToDefault(AudioDSPEffectParam_c* param, IXAudioSubmixVoice* voice,
                                                 uint32_t effect, uint32_t index);           // 0x82B6CFD0

// An effect XAudio runs on a voice, and its parameters; vtable 0x820B9198, 0x18 bytes on the Xbox.
class AudioDSPEffect_c
{
public:
    using GetSize = int32_t (*)(void* unk, uint32_t* size);
    using Create = int32_t (*)(const XAudioEffectCreateInfo* info, XAudioEffectAllocator* allocator, void** effect);

    AudioDSPEffect_c(uint32_t index, GetSize getSize, Create create); // 0x82B6BA38
    virtual ~AudioDSPEffect_c(); // 0x82B6B990, slot 0: the deleting destructor (body 0x82B6B858)
    virtual void UpdateParam(IXAudioSubmixVoice* voice, int32_t index, float value); // 0x8223DB10
    virtual void UpdateParamDefault(IXAudioSubmixVoice* voice, int32_t index);       // 0x82B6B730
    static void operator delete(void* block) { AudioSpecialEffect_dtor(block); }

    uint32_t chainIndex;                         // 0x04, its place in a voice's effect chain
    std::vector<AudioDSPEffectParam_c*>* params; // 0x08
    uint8_t isRegistered = 0;                    // 0x0C, registered with XAudio
    uint8_t effectId = 0;                        // 0x0D, the id XAudio gave it
    GetSize getSize;                             // 0x10
    Create create;                               // 0x14
};

void R1_Audio_AudioDSPEffect_c_AddParam(AudioDSPEffect_c* effect, float low, float high, float value); // 0x82B6BB00
void R1_Audio_AudioDSPEffect_c_SetEffectRegistered(AudioDSPEffect_c* effect, bool registered);         // 0x82B6B670
uint8_t AudioDSPEffect_GetEffectId(const AudioDSPEffect_c* effect);                                            // 0x82B6B728
void R1_Audio_AudioDSPEffect_c_UpdateAllParams(AudioDSPEffect_c* effect, IXAudioSubmixVoice* voice);   // 0x82B6B7E0
bool R1_Audio_AudioDSPEffect_c_IsEnabled(const AudioDSPEffect_c* effect, IXAudioSubmixVoice* voice);   // 0x8223DC90
void R1_Audio_AudioDSPEffect_c_SetEnabled(const AudioDSPEffect_c* effect, IXAudioSubmixVoice* voice,
                                          bool enable);                                               // 0x821B5AD0

// The variable filter effect: its 0 to 1 setting maps to a cutoff frequency; vtable 0x82003698.
class AudioVariableFilterEffect : public AudioDSPEffect_c
{
public:
    AudioVariableFilterEffect(uint32_t index, GetSize getSize, Create create); // 0x82B6BBA8
    ~AudioVariableFilterEffect() override = default; // 0x82B6B9E0, slot 0: the deleting destructor
    void UpdateParam(IXAudioSubmixVoice* voice, int32_t index, float value) override; // 0x8223DBC0
};

float AudioVariableFilterEffect_InterpolateFreqTable(float setting); // 0x8223E778

// The filter XAudio runs for AudioVariableFilterEffect: a state variable filter; vtable 0x82003774, 0x54 bytes.
class AudioVariableFilter
{
public:
    explicit AudioVariableFilter(void* owner); // 0x821BF748
    virtual int32_t AddRef();                                                  // 0x82B6B4A8, adds a reference
    virtual int32_t Release();                                                  // 0x821BD578, drops one
    virtual int32_t GetInfo(XAudioEffectInfo* info);                            // 0x821B4AB0
    virtual int32_t GetParam(uint8_t index, uint32_t type, XAudioEffectParam* value); // 0x821F3B18
    virtual int32_t SetFilterParameter(uint8_t index, uint32_t type, const float* value); // 0x82234B28
    virtual int32_t GetContext(void** out);                                        // 0x82B6A658
    virtual int32_t Process(void* context);                                 // 0x82B6B258

    void* context;                   // 0x04
    int32_t refCount = 1;            // 0x08, references
    float cutoffFrequency = 5000.0f; // 0x0C, the cutoff frequency
    float resonance = 1.0f;          // 0x10, the resonance
    int32_t filterType = -1;         // 0x14, below 0 low-pass, 0 band-pass, above 0 high-pass
    uint8_t resetsState = 0;         // 0x18, set: Process clears the state first
    float damping = 1.0f;            // 0x1C, 1 / resonance
    float lowPassState[6] = {};      // 0x20, the low-pass state per channel
    float bandPassState[6] = {};     // 0x38, the band-pass state per channel
    float frequencyCoefficient;      // 0x50, 2 sin(pi cutoffFrequency / 48000)
};

// The quantiser XAudio runs for the second DSP effect; vtable 0x82003DD8, 0x14 bytes.
class AudioBitQuantiser
{
public:
    explicit AudioBitQuantiser(void* owner); // 0x82B6B5A0
    virtual int32_t AddRef();                                                  // 0x82B6B4A8, adds a reference
    virtual int32_t Release();                                                  // 0x821BD578, drops one
    virtual int32_t GetInfo(XAudioEffectInfo* info);                            // 0x82B6B350
    virtual int32_t GetParam(uint8_t index, uint32_t type, XAudioEffectParam* value); // 0x82B6B368
    virtual int32_t SetParam(uint8_t index, uint32_t type, const float* value);       // 0x82B6B3F0
    virtual int32_t GetContext(void** out);                                        // 0x82B6A658
    virtual int32_t Process(void* context);                                 // 0x82B6B4D0

    void* context;            // 0x04
    int32_t refCount = 1;     // 0x08, references
    float levelCount;         // 0x0C, the levels: 2 to the power of the bits
    float holdSamples = 0.0f; // 0x10, the samples each value is held for
};

float Math_Exp2(float x); // 0x829FBBB0
int32_t AudioVariableFilter_GetSize(void* unk, uint32_t* size);                                      // 0x821B56B8
int32_t AudioVariableFilter_Create(const XAudioEffectCreateInfo* info, XAudioEffectAllocator* allocator,
                                 void** effect);                                      // 0x821C0FB0
int32_t AudioBitQuantiser_GetSize(void* unk, uint32_t* size);                 // 0x82B6B4C0
int32_t AudioBitQuantiser_Create(const XAudioEffectCreateInfo* info, XAudioEffectAllocator* allocator,
                             void** effect);                                          // 0x82B6B600

// The mastering voice's compressor (XAudio effect 7); vtable 0x820B8EC8, 0x50 bytes.
class AudioCompressor
{
public:
    explicit AudioCompressor(void* owner); // 0x82B6ABC0
    virtual int32_t AddRef();                                                  // 0x82B6B4A8, adds a reference
    virtual int32_t Release();                                                  // 0x821BD578, drops one
    virtual int32_t GetInfo(XAudioEffectInfo* info);                            // 0x82B6B350
    virtual int32_t GetParam(uint8_t index, uint32_t type, XAudioEffectParam* value); // 0x82B6A7E8
    virtual int32_t SetParam(uint8_t index, uint32_t type, const float* value);       // 0x82B6A900
    virtual int32_t GetContext(void** out);                                        // 0x82B6A658
    virtual int32_t Process(void* context);                                 // 0x82B6A678

    void* context;                    // 0x04
    int32_t refCount = 1;             // 0x08, references
    float linearThreshold;            // 0x0C, the threshold, linear (parameter 0)
    float thresholdDecibels = -32.0f; // 0x10, the threshold in dB (parameter 1)
    float ratio = 0.7f;               // 0x14, the ratio (parameter 2)
    float gainDecibels = 0.0f;        // 0x18, the gain in dB (parameter 6)
    float linearGain;                 // 0x1C, the gain, linear (parameter 5)
    float attack = 0.025f;            // 0x20, the attack (parameter 3)
    float release = 1.0f;             // 0x24, the release (parameter 4)
    float window = 0.02f;             // 0x28, the envelope window in seconds (parameter 7)
    int32_t restartsState = 0;        // 0x2C, set: Process restarts its state and leaves each channel's first 2 samples
    float lastEnvelope = 0.0f;        // 0x30, the envelope
    float lastGain = 0.0f;            // 0x34, the last gain
    float smoothedGain = 0.0f;        // 0x38, the smoothed gain
    float attackCoefficient;          // 0x3C, the attack coefficient
    float releaseCoefficient;         // 0x40, the release coefficient
    float slope;                      // 0x44, 1 - 1 / ratio
    float windowSamples;              // 0x48, window in samples
    float windowSamplesLessOne;       // 0x4C, windowSamples - 1
};

int32_t AudioCompressor_GetSize(void* unk, uint32_t* size); // 0x82B6A668
int32_t AudioCompressor_Create(const XAudioEffectCreateInfo* info, XAudioEffectAllocator* allocator,
                             void** effect);              // 0x82B6ACE8

// The mastering voice's peak meter (XAudio effect 6): clipped samples, peak and RMS per channel and frame,
// over historyLength frames; vtable 0x82003C84, 0x30 bytes.
class AudioPeakMeter
{
public:
    AudioPeakMeter() = default;
    virtual int32_t AddRef();                                                  // 0x82702EF8, adds a reference
    virtual int32_t Release();                                                  // 0x82B6AEC0, drops one
    virtual int32_t GetInfo(XAudioEffectInfo* info);                            // 0x82B6B350
    virtual int32_t GetParam(uint8_t index, uint32_t type, XAudioEffectParam* value); // 0x82B6AD58
    virtual int32_t SetParam(uint8_t index, uint32_t type, const float* value);       // 0x82B6B110
    virtual int32_t GetContext(void** out);                                        // 0x82656BD8
    virtual int32_t Process(void* context);                                 // 0x82B6AFB8
    virtual int32_t Init(const XAudioEffectCreateInfo* info, XAudioEffectAllocator* allocator); // 0x82B6AEE8

    int32_t refCount = 1;                             // 0x04, references
    uint32_t effectId = 0;                               // 0x08
    void* context = nullptr;                          // 0x0C
    uint32_t channelCount = 0;                        // 0x10, the channels
    uint32_t historyLength = 0;                       // 0x14, the frames kept
    uint32_t framesProcessed = 0;                     // 0x18, the frames processed
    float* clippedSamples = nullptr;                  // 0x1C, clipped samples, channelCount a frame
    float* peaks = nullptr;                           // 0x20, peaks
    float* rmsLevels = nullptr;                       // 0x24, RMS levels
    uint8_t isReady = 0;                              // 0x29, set once framesProcessed reaches channelCount
    XAudioEffectAllocator* effectAllocator = nullptr; // 0x2C
};

int32_t AudioPeakMeter_GetSize(void* info, uint32_t* size); // 0x82B6AE98, info is an XAudioEffectCreateInfo
int32_t AudioPeakMeter_Create(const XAudioEffectCreateInfo* info, XAudioEffectAllocator* allocator,
                             void** effect);                                      // 0x82B6B1A8

// A chain of effects the DSP manager made for a voice; 0x14 bytes on the Xbox.
struct AudioEffectChain
{
    int32_t id;                        // 0x00, its id
    XAudioEffectInit* effects;         // 0x04
    XAudioEffectInit** effectPointers; // 0x08
    XAudioVoiceEffectChain voiceChain; // 0x0C, what XAudio reads
};

// The 48-byte I3DL2 reverb settings (library layout) of the DSP manager's presets.
struct AudioReverbSettings
{
    int32_t room;
    int32_t roomHF;
    float roomRolloffFactor;
    float decayTime;
    float decayHFRatio;
    int32_t reflections;
    float reflectionsDelay;
    int32_t reverb;
    float reverbDelay;
    float diffusion;
    float density;
    float hfReference;
};
constexpr int kReverbPresetCount = 39;
extern const AudioReverbSettings kReverbPresets[kReverbPresetCount]; // 0x820B5060

class AudioSubmixVoiceReverb_c;

// The DSP manager's interface; vtable 0x820B5858.
class AudioDSPManagerInterface
{
public:
    virtual void ResetReverbParamsTable() = 0;
    virtual void RefreshReverbVoices() = 0;
    virtual int32_t CreateDSPChain(const std::vector<uint32_t>* effects) = 0;
    virtual void SetReverbParamsTable(const AudioReverbSettings* table) = 0;
    virtual void GetReverbParamsTable(AudioReverbSettings* out) = 0;
    virtual void RefreshReverbVoicesWithType(int32_t type) = 0;
    virtual ~AudioDSPManagerInterface() = default; // 0x82B5EE00, slot 6: the deleting destructor
};

// A workspace's effects, effect chains and reverb voices; vtable 0x820B6158, 0x8C8 bytes on the Xbox.
class AudioDSPManager_c : public AudioDSPManagerInterface
{
public:
    explicit AudioDSPManager_c(AudioWorkspace_c* workspace); // 0x82B60468
    void ResetReverbParamsTable() override;                 // 0x82B5EFD0, back to kReverbPresets
    void RefreshReverbVoices() override; // 0x82B5FDB8
    int32_t CreateDSPChain(const std::vector<uint32_t>* effects) override; // 0x82B607E0
    void SetReverbParamsTable(const AudioReverbSettings* table) override; // 0x82B5EF28
    void GetReverbParamsTable(AudioReverbSettings* out) override;         // 0x82B5EF80
    void RefreshReverbVoicesWithType(int32_t type) override;              // 0x82B5FCA0
    ~AudioDSPManager_c() override; // 0x82B60418, slot 6: the deleting destructor (body 0x82B60138)
    static void operator delete(void* block) { AudioSpecialEffect_dtor(block); }

    AudioSystem_c* system;                                            // 0x04, the system its warnings go to
    AudioWorkspace_c* workspace;                                      // 0x08
    int32_t nextChainId = 0;                                          // 0x0C, the next chain id
    std::vector<AudioDSPEffect_c*> dspEffects;                        // 0x10
    std::vector<AudioEffectChain*> chains;                        // 0x60
    std::vector<AudioSubmixVoiceReverb_c*> reverbVoices;              // 0xB0
    int32_t reverbVoiceCount = 1;                                     // 0x100, the reverb voices Init makes
    const AudioReverbSettings* reverbPresets = kReverbPresets;        // 0x104
    AudioReverbSettings customReverbPresets[kReverbPresetCount] = {}; // 0x108, SetReverbParamsTable's copy
    float peakMeterLevels[20] = {}; // 0x858, GetPeakLevels' copy of the peak meter: 2 unknown, then 6 each of
                           // clipping (0x860), peak (0x878) and RMS (0x890), in channel order
    float heldPeaks[8] = {};  // 0x8A8, the held peaks ResetPeakLevels zeroes; 6 and 7 are the left and right mixes
};

void R1_Audio_AudioDSPManager_c_Init(AudioDSPManager_c* manager, uint8_t stage); // 0x82B60698
void R1_Audio_AudioDSPManager_c_UpdateEffect(AudioDSPManager_c* manager, uint32_t effect, int32_t param, float value,
                                             IXAudioSubmixVoice* voice, bool defaults); // 0x821E2908
void R1_Audio_AudioDSPManager_c_Update(AudioDSPManager_c* manager, float frameTime);   // 0x821CAC90
bool R1_Audio_AudioDSPManager_c_AssignReverbVoiceToOwner(AudioDSPManager_c* manager, int32_t owner); // 0x82B5FEA8
AudioSubmixVoiceReverb_c* R1_Audio_AudioDSPManager_c_GetOwnedReverbVoice(AudioDSPManager_c* manager,
                                                                         int32_t owner); // 0x821BEDD0
void R1_Audio_AudioDSPManager_c_UpdateReverbVoice(AudioDSPManager_c* manager, int32_t owner, int32_t reverb,
                                                  float reverbLevel); // 0x821BEEE0
void R1_Audio_AudioDSPManager_c_RemoveOwner(AudioDSPManager_c* manager, int32_t owner); // 0x82B60028
XAudioVoiceEffectChain* R1_Audio_AudioDSPManager_c_GetEffectChain(AudioDSPManager_c* manager, int32_t id); // 0x82264880
const AudioReverbSettings* R1_Audio_AudioDSPManager_c_GetReverbParams(const AudioDSPManager_c* manager,
                                                                      int32_t index); // 0x82B5EE90
const char* R1_Audio_AudioDSPManager_c_GetReverbName(const AudioDSPManager_c* manager, int32_t id); // 0x82B5EEC8
void R1_Audio_AudioDSPManager_c_FormatReverbDebugText(AudioDSPManager_c* manager, char* text,
                                                      uint32_t size); // 0x8226E740
extern uint8_t g_printsReverb; // 0x82DC13AB, set: FormatReverbDebugText writes; nothing sets it
void R1_Audio_AudioDSPManager_c_SetEffectEnabled(AudioDSPManager_c* manager, uint32_t effect,
                                                 IXAudioSubmixVoice* voice, bool enable); // 0x82B5FAE8

// The reverb voices' effect chain: XAudio's effect 3 alone; kReverbEffectIndex is its place in the chain.
extern const XAudioVoiceEffectChain kReverbVoiceEffectChain; // 0x820B5820
extern const uint8_t kReverbEffectIndex;
const XAudioVoiceEffectChain* AudioDSPManager_GetReverbVoiceChain(const AudioDSPManager_c* manager); // 0x82B5EE80

// What AudioOcclusionQueue queues: a cluster's entry; 0x50 bytes on the Xbox.
struct AudioOcclusionQuery
{
    float listenerPosition[3] = {}; // 0x00, the listener's position
    float clusterPosition[3] = {};  // 0x0C, the cluster's; compared with listenerPosition when hasPositions is set
    uint8_t hasPositions = 0;       // 0x18
    float occlusion = 0.0f;         // 0x1C, the occlusion, eased towards targetOcclusion
    float targetOcclusion = 0.0f;   // 0x20
    float volume = 1.0f;            // 0x24, eased towards targetVolume
    float targetVolume = 1.0f;      // 0x28
    uint8_t unk2C = 0;              // 0x2C
    uint8_t unk2D = 0;              // 0x2D
    uint8_t isReleased = 0;         // 0x2E, 1: AudioOcclusionQueue_DeleteReleased deletes it
    uint8_t isFar = 0;              // 0x2F, clusterPosition is further than farDistanceSq from listenerPosition
    uint8_t hasNearHit = 0;         // 0x30
    float nearHit[3] = {};          // 0x34
    uint8_t hasFarHit = 0;          // 0x40
    float farHit[3] = {};           // 0x44
};

// A queue the submix voice manager walks through, 20 entries at most a step; vtable 0x820032E0.
class AudioOcclusionQueue
{
public:
    AudioOcclusionQueue() = default; // 0x82B6C830
    virtual ~AudioOcclusionQueue();  // 0x82B6C898, slot 0: the deleting destructor (body 0x82B6C6E8)
    static void operator delete(void* block) { AudioSpecialEffect_dtor(block); }

    uint8_t isWalking = 0;                    // 0x04, a walk is running
    int32_t stepsPerWalk = 3;                 // 0x08, the steps a walk gets
    int32_t stepsLeft = 3;                    // 0x0C, the steps left
    int32_t activeQueryCount = 0;                        // 0x10, zeroed with the queue
    float farDistanceSq = 2500.0f;            // 0x14, the squared distance that counts as moved
    std::deque<AudioOcclusionQuery*> queries; // 0x18
};

// X3DAudio's (library) cone, listener, distance curve, emitter and DSP settings, as the Xbox lays them out.
struct X3DAudioCone
{
    float innerAngle;
    float outerAngle;
    float innerVolume;
    float outerVolume;
    float innerLpf;
    float outerLpf;
    float innerReverb;
    float outerReverb;
};
struct X3DAudioListener
{
    float orientFront[3];
    float orientTop[3];
    float position[3];
    float velocity[3];
    X3DAudioCone* cone;
};
struct X3DAudioDistanceCurvePoint
{
    float distance;
    float dspSetting;
};
struct X3DAudioDistanceCurve
{
    const X3DAudioDistanceCurvePoint* points;
    uint32_t pointCount;
};
struct X3DAudioEmitter
{
    const X3DAudioCone* cone;
    float orientFront[3];
    float orientTop[3];
    float position[3];
    float velocity[3];
    float innerRadius;
    float innerRadiusAngle;
    uint32_t channelCount;
    float channelRadius;
    const float* channelAzimuths;
    const X3DAudioDistanceCurve* volumeCurve;
    const X3DAudioDistanceCurve* lfeCurve;
    const X3DAudioDistanceCurve* lpfDirectCurve;
    const X3DAudioDistanceCurve* lpfReverbCurve;
    const X3DAudioDistanceCurve* reverbCurve;
    float curveDistanceScaler;
    float dopplerScaler;
};
struct X3DAudioDspSettings
{
    float* matrixCoefficients;
    float* delayTimes;
    uint32_t srcChannelCount;
    uint32_t dstChannelCount;
    float lpfDirectCoefficient;
    float lpfReverbCoefficient;
    float reverbLevel;
    float dopplerFactor;
    float emitterToListenerAngle;
    float emitterToListenerDistance;
    float emitterVelocityComponent;
    float listenerVelocityComponent;
};

// XAudio's (library) channel maps, voice outputs and submix voice setup, as the Xbox lays them out.
struct XAudioChannelMapEntry
{
    uint8_t inputChannel = 0;  // 0x00
    uint8_t outputChannel = 0; // 0x01
    float volume = 0.0f;
};
struct XAudioChannelMap
{
    uint8_t count = 0;
    XAudioChannelMapEntry* entries = nullptr;
};
struct XAudioVoiceOutputEntry
{
    IXAudioSubmixVoice* voice;
    XAudioChannelMap* map;
};
struct XAudioVoiceOutput
{
    uint8_t count;
    XAudioVoiceOutputEntry* entries;
};
struct XAudioVoiceOutputVolumeEntry
{
    uint8_t index;
    XAudioChannelMap* map;
};
struct XAudioVoiceOutputVolume
{
    uint8_t count;
    XAudioVoiceOutputVolumeEntry* entries;
};
struct XAudioSubmixVoiceInit
{
    uint8_t unk00 = 0;
    uint8_t channelCount = 0;
    uint8_t unk02[6] = {};
    uint8_t maxOutputs = 0;    // 0x08, the outputs
    uint8_t maxMapEntries = 0; // 0x09, 6 a channel at most
    uint8_t stage = 0;         // 0x0A, the stage
    const XAudioVoiceEffectChain* effectChain = nullptr;
    const XAudioVoiceOutput* output = nullptr;
};

// The special effect a submix voice is made with: its type, angle and speaker.
struct AudioSpecialEffectDesc
{
    int32_t type;       // 0x00, below 2 a line pass, 3 a speaker
    int32_t startAngle; // 0x04, the angle the line pass starts at, in degrees
    int32_t unk08;      // 0x08
    float duration;     // 0x0C, the line pass's duration
    int32_t speaker;    // 0x10, the speaker index; 6 picks one at random
};

// A speaker a special effect fades.
struct AudioSpecialEffectSpeaker
{
    int32_t speaker;   // 0x00, the speaker
    float startVolume; // 0x04, the volume it starts at
    float endVolume;   // 0x08, the volume it ends at
    float volume;      // 0x0C, the volume now
};

// A special effect on a mono voice's speakers; vtable 0x820B97AC, 0x7C bytes on the Xbox.
class AudioSpecialEffect
{
public:
    explicit AudioSpecialEffect(const AudioSpecialEffectDesc* desc); // 0x82B6CE28
    virtual ~AudioSpecialEffect() = default; // 0x82B6CEF8, slot 0: the deleting destructor (body 0x82B6CEE8)
    virtual void Start() {}                                          // pure on the Xbox
    virtual void CalculateSpeakerVolumes(XAudioChannelMapEntry*) {} // pure on the Xbox
    virtual void FillChannelMap(XAudioChannelMapEntry*) {}                     // pure on the Xbox
    static void operator delete(void* block) { AudioSpecialEffect_dtor(block); }

    AudioSystem_c* system;           // 0x04
    AudioSpecialEffectDesc settings; // 0x08
    float elapsedTime = 0.0f;        // 0x1C, the time it has run
    uint8_t isStarted = 0;           // 0x20, started
    uint8_t isFinished = 0;          // 0x21, finished
    AudioSpecialEffectSpeaker speakers[4] = {}; // 0x24, two speakers it enters through, two it leaves through
    float speakerAngles[6];                // 0x64, the speaker angles, then 360
};

// A sound passing from one side to the other; vtable 0x820B991C, 0x7C bytes on the Xbox.
class AudioSpecialEffectLinePass_c : public AudioSpecialEffect
{
public:
    explicit AudioSpecialEffectLinePass_c(const AudioSpecialEffectDesc* desc); // 0x82B6CFD8
    ~AudioSpecialEffectLinePass_c() override = default; // 0x82B6D4B8, slot 0: the deleting destructor
    void Start() override;                                                  // 0x82B6D038
    void CalculateSpeakerVolumes(XAudioChannelMapEntry* entries) override; // 0x82B6D258
    void FillChannelMap(XAudioChannelMapEntry* entries) override;                     // 0x82B6D1B0
};

// A sound from one speaker; vtable 0x820B9AF4, 0x80 bytes on the Xbox.
class AudioSpecialEffectUseSpeaker_c : public AudioSpecialEffect
{
public:
    explicit AudioSpecialEffectUseSpeaker_c(const AudioSpecialEffectDesc* desc); // 0x82B6D510
    ~AudioSpecialEffectUseSpeaker_c() override = default; // 0x82B6D720, slot 0: the deleting destructor
    void FillChannelMap(XAudioChannelMapEntry* entries) override;     // 0x82B6D5D8

    int32_t speaker; // 0x7C, the speaker; -1 none, -2 a random pair, -3 the front pair
};

bool AudioSpecialEffect_IsRunning(const AudioSpecialEffect* effect); // 0x821C3270, started and unfinished

// A speaker a submix voice's channel goes to, and how loud.
struct AudioSpeakerVolume
{
    int32_t inputChannel; // 0x00, the input channel; -1 none
    float volume;         // 0x04, the volume; -2 and -3 are filled in from the system's rearShares
};

// The base of submix voices: an XAudio submix voice and its channel maps; vtable 0x820B94C0.
// Slots 1 to 20, 23 and 24 are pure on the Xbox; here they default to what most voices do.
class AudioSubmixVoice_c
{
public:
    explicit AudioSubmixVoice_c(AudioWorkspace_c* workspace); // 0x821D63B0
    virtual ~AudioSubmixVoice_c(); // 0x82B6BC60, slot 0: the deleting destructor (body 0x821CCFE0)
    virtual void UpdateSpatialVolumes(const float*, const float*, const float*, const float*, const X3DAudioCone*, float) {}
    virtual void Update(float) {}                   // AudioSubmixVoiceManager_c::Update's
    virtual float GetVolume() { return 1.0f; }         // 0x82B6A130
    virtual float GetMaxDistance() { return 0.0f; }         // 0x82B6A140
    virtual float GetEmitterRadius() { return 0.0f; }         // 0x82B6A140 as well
    virtual int32_t GetListener() { return listenerId; } // 0x82B6D7B0
    virtual void UpdateVolumeMaps() {}
    virtual void RefreshVolume() {}
    virtual int32_t GetReverb() { return 0; }
    virtual bool IsReverbVoice() { return false; }          // true for a reverb voice
    virtual bool Create(const std::vector<AudioSubmixVoice_c*>*, uint8_t) { return false; } // slot 11
    virtual bool Create(const std::vector<AudioSubmixVoice_c*>*, int32_t, uint8_t, int32_t, const int32_t*,
                        const int32_t*, const AudioSpecialEffectDesc*) { return false; }           // slot 12
    virtual void SetReverb(int32_t) {}
    virtual void vf14() {}
    virtual void ExtendMaxDistance(float) {}
    virtual void SetEmitterRadius(float) {}
    virtual void SetListener(int32_t listener) { listenerId = listener; } // 0x82B6D7B8
    virtual void SetVolume(float) {}
    virtual void SetReverbVolume(float) {}
    virtual void SetMasterVolume(float) {}
    virtual void SetVariableFilter(float value, uint32_t unk, bool fade); // 0x82B6BC28
    virtual void GetFilterState(void*) {}                    // 0x824E3AD0, does nothing
    virtual void BuildChannelMaps() {}
    virtual void SetVolumesFromDspSettings(const X3DAudioDspSettings*) {}
    static void operator delete(void* block) { AudioSpecialEffect_dtor(block); }

    AudioSystem_c* system;                           // 0x04
    AudioWorkspace_c* workspace;                     // 0x08
    AudioDSPManager_c* dspManager;                   // 0x0C, read by 0x82A6B488
    AudioListenerManager_c* listenerManager;         // 0x10, read by AudioWorkspace_GetListenerManager
    IXAudioSubmixVoice* xaudioVoice = nullptr;       // 0x14, the XAudio voice
    std::vector<AudioSubmixVoice_c*> outputVoices;   // 0x18, the voices it outputs to; null is the master voice
    XAudioChannelMapEntry masterMapEntries[36] = {}; // 0x68
    XAudioChannelMap masterMap;                      // 0x188, masterMapEntries's: Create's map to the master voice
    XAudioChannelMapEntry voiceMapEntries[36] = {};  // 0x190
    XAudioChannelMap voiceMap;                       // 0x2B0, voiceMapEntries's: Create's map to other voices
    XAudioChannelMap masterVolumeMap;                // 0x2B8, masterVolumes's: the master voice's volumes
    XAudioChannelMapEntry masterVolumes[36] = {};    // 0x2C0
    XAudioChannelMap voiceVolumeMap;                 // 0x3E0, voiceVolumes's: other voices' volumes
    XAudioChannelMapEntry voiceVolumes[36] = {};     // 0x3E8
    XAudioChannelMap reverbVolumeMap;                // 0x508, reverbVolumes's: reverb voices' volumes
    XAudioChannelMapEntry reverbVolumes[36] = {};    // 0x510
    const float* channelAzimuths = nullptr;          // 0x630, from the system's channelAzimuths
    int32_t listenerId = -1;                         // 0x634, the listener
    AudioSpeakerVolume speakers[6] = {};         // 0x638
    AudioSpecialEffect* specialEffect = nullptr;     // 0x668, the special effect
    float fadeInDistance = 0.0f;                     // 0x66C, above 0 a 3d voice fades in from this distance
    int32_t channelCount = 0;                        // 0x670, the channels
    int32_t refCount = 0;                            // 0x674, its users; it can go while 0
    uint8_t isOwned = 0;                             // 0x678, a reverb voice's: owned
    int32_t owner = -1;                              // 0x67C, the owner
    float unk680 = 2.0f;                             // 0x680
};

int32_t R1_Audio_AudioSubmixVoice_c_SetChannelNum(AudioSubmixVoice_c* voice, int32_t channels); // 0x82263E28
void R1_Audio_AudioSubmixVoice_c_PrepareChannelMapData(AudioSubmixVoice_c* voice, int32_t channels,
                                                       const int32_t* sends, const int32_t* levels,
                                                       const AudioSpecialEffectDesc* effect); // 0x82272040
int32_t R1_Audio_AudioSubmixVoice_c_AddRef(AudioSubmixVoice_c* voice);  // 0x821C0500
int32_t R1_Audio_AudioSubmixVoice_c_Release(AudioSubmixVoice_c* voice); // 0x82264308
bool R1_Audio_AudioSubmixVoice_c_CanBeDeleted(AudioSubmixVoice_c* voice); // 0x822079B8
void R1_Audio_AudioSubmixVoice_c_SetVariableFilterEnabled(AudioSubmixVoice_c* voice, bool enable); // 0x82271768
bool R1_Audio_ReverbVoice_IsOwnedBy(const AudioSubmixVoice_c* voice, int32_t owner); // 0x821BEDA8
void R1_Audio_ReverbVoice_SetOwner(AudioSubmixVoice_c* voice, int32_t owner);      // 0x82B6BBF0
void R1_Audio_ReverbVoice_ClearOwner(AudioSubmixVoice_c* voice);                   // 0x82B6BC00
uint8_t AudioSubmixVoice_IsOwned(const AudioSubmixVoice_c* voice);                                // 0x82B6BBE8

// A submix voice with a volume, a reverb send and a fading filter; vtable 0x82004920, 0x6A8 bytes on the Xbox.
class AudioSubmixVoiceVolume_c : public AudioSubmixVoice_c
{
public:
    explicit AudioSubmixVoiceVolume_c(AudioWorkspace_c* workspace); // 0x821BF7F8
    ~AudioSubmixVoiceVolume_c() override = default; // 0x821B8168, slot 0: the deleting destructor
    void Update(float frameTime) override;        // 0x82207A60
    void UpdateVolumeMaps() override;                       // 0x821EFF20
    void RefreshVolume() override { SetVolume(voiceVolume); } // 0x82B6A150
    using AudioSubmixVoice_c::Create;
    bool Create(const std::vector<AudioSubmixVoice_c*>* outputs, int32_t channels, uint8_t stage, int32_t chain,
                const int32_t* sends, const int32_t* levels, const AudioSpecialEffectDesc* effect) override; // 0x821CCA28
    void SetVolume(float volume) override;                // 0x8223CA80
    void SetReverbVolume(float reverb) override;                // 0x821B5B28
    void SetVariableFilter(float value, uint32_t unk, bool fade) override; // 0x822351B0
    void GetFilterState(void* out) override; // 0x82272C20, copies isFilterFading to filterFadeStart
    void BuildChannelMaps() override;          // 0x821C0EF0

    float voiceVolume = 1.0f;       // 0x684, the volume
    float lastVolume = -1.0f;       // 0x688, the volume Update last gave XAudio
    float reverbVolume = 1.0f;      // 0x68C, the reverb volume
    float lastReverbVolume = -1.0f; // 0x690, the reverb volume Update last gave XAudio
    uint8_t isFilterFading = 0;     // 0x694, the filter is fading
    float filterLevel = 0.0f;       // 0x698, the filter setting
    float filterFadeTime = 0.0f;    // 0x69C, the fade's time
    float filterFadeChange = 0.0f;  // 0x6A0, the fade's change
    float filterFadeStart = 0.0f;   // 0x6A4, the setting the fade started at
};

// A submix voice a special effect can drive; vtable 0x82004780.
class AudioSubmixVoiceMulti_c : public AudioSubmixVoice_c
{
public:
    explicit AudioSubmixVoiceMulti_c(AudioWorkspace_c* workspace); // 0x82B6A1B8
    ~AudioSubmixVoiceMulti_c() override = default; // 0x82B6A418, slot 0: the deleting destructor
    void Update(float frameTime) override;              // 0x82250DC0
    float GetVolume() override { return 1.0f; }            // 0x82B6A3C0
    float GetMaxDistance() override { return 0.0f; }            // 0x82B6A3D0
    float GetEmitterRadius() override { return 0.0f; }            // 0x82B6A3D0 as well
    void UpdateVolumeMaps() override;                             // 0x82B6A330
    using AudioSubmixVoice_c::Create;
    bool Create(const std::vector<AudioSubmixVoice_c*>* outputs, int32_t channels, uint8_t stage, int32_t chain,
                const int32_t* sends, const int32_t* levels, const AudioSpecialEffectDesc* effect) override; // 0x82B6A470
    void SetMasterVolume(float volume) override;                // 0x82B6A3E0
    void BuildChannelMaps() override;                            // 0x82B6A208

    float voiceVolume = 1.0f; // 0x684, the volume
    float lastVolume = 1.0f;  // 0x688, the volume before
};

// A submix voice X3DAudio positions; vtable 0x820B9B98, 0x6A4 bytes on the Xbox.
class AudioSubmixVoice3d_c : public AudioSubmixVoice_c
{
public:
    explicit AudioSubmixVoice3d_c(AudioWorkspace_c* workspace); // 0x82266B78
    ~AudioSubmixVoice3d_c() override = default; // 0x82B6D7F0, slot 0: the deleting destructor (body 0x822765D0)
    void UpdateSpatialVolumes(const float* position, const float* velocity, const float* front, const float* top,
             const X3DAudioCone* cone, float scale) override; // 0x82224090
    float GetMaxDistance() override { return maxDistance; }   // 0x82B6D7A0
    float GetEmitterRadius() override { return emitterRadius; } // 0x82B6D7A8
    int32_t GetReverb() override { return reverb; }      // 0x82B6D7C0
    using AudioSubmixVoice_c::Create;
    bool Create(const std::vector<AudioSubmixVoice_c*>* outputs, int32_t channels, uint8_t stage, int32_t chain,
                const int32_t* sends, const int32_t* levels, const AudioSpecialEffectDesc* effect) override; // 0x8225A368
    void SetReverb(int32_t value) override { reverb = value; }        // 0x82271798
    void ExtendMaxDistance(float distance) override;                          // 0x8223B800
    void SetEmitterRadius(float radius) override { emitterRadius = radius; } // 0x821C9CF8
    void SetReverbVolume(float value) override;                             // 0x82B6D778
    void SetMasterVolume(float volume) override;                            // 0x82B6D7C8
    void BuildChannelMaps() override;                                        // 0x82265938
    void SetVolumesFromDspSettings(const X3DAudioDspSettings* settings) override;     // 0x82244E30
    virtual void SetFadedVolumesFromDspSettings(const X3DAudioDspSettings* settings, const float* position,
                      const float* listener);                  // 0x821EFFC0

    float maxDistance = 0.0f;   // 0x684, the maximum distance
    float emitterRadius = 0.0f; // 0x688, the emitter radius
    float directLowPass = 0.0f; // 0x68C, 1 - X3DAudio's direct low-pass coefficient
    float reverbLowPass = 0.0f; // 0x690, 1 - X3DAudio's reverb low-pass coefficient
    float reverbLevel = 0.0f;   // 0x694, X3DAudio's reverb level
    float reverbScale = 1.0f;   // 0x698, scales the reverb level
    int32_t reverb = 0;         // 0x69C
    float voiceVolume = 1.0f;   // 0x6A0, the volume
};

X3DAudioListener* AudioListenerManager_GetX3DListener(AudioListenerManager_c* manager, int32_t listener); // 0x82203260
int32_t AudioListenerManager_GetListenerIdAt(const AudioListenerManager_c* manager, uint32_t index); // 0x8223A5D0

// A 3d voice the sounds near each other share; vtable 0x820047E8, 0x734 bytes on the Xbox.
class AudioCluster_c : public AudioSubmixVoice3d_c
{
public:
    explicit AudioCluster_c(AudioWorkspace_c* workspace); // 0x821CCD98
    ~AudioCluster_c() override; // 0x821B3540, slot 0: the deleting destructor (body 0x821B34E8)
    void Update(float frameTime) override; // 0x82207C68
    void GetFilterState(void* out) override;      // 0x821EBE70, copies isFilterFading to filterFadeStart

    float position[3];                   // 0x6A4, the position
    float positionSum[3];                // 0x6B0, the sum of its sounds' positions; ResetAllClusters zeroes it
    int32_t soundCount = 0;              // 0x6BC, its sounds; ResetAllClusters moves it to lastSoundCount
    int32_t lastSoundCount = 0;          // 0x6C0
    float mergeDistanceSq = 0.0f;        // 0x6C4, the squared distance to the listener over 156.25
    int32_t workspaceId;                 // 0x6C8, the workspace's id
    float currentOcclusion = 0.0f;       // 0x6CC, the occlusion
    uint8_t unk6D0 = 0;                  // 0x6D0
    float occlusionVolume = 1.0f;        // 0x6D4
    float velocity[3];                   // 0x6D8, the velocity
    float front[3];                      // 0x6E4, the front
    float top[3];                        // 0x6F0, the top
    X3DAudioCone cone;                   // 0x6FC
    AudioOcclusionQuery* occlusionQuery; // 0x71C, its entry in the submix voice manager's queue
    int32_t isFilterFading = 0;          // 0x720
    float filterLevel = 0.0f;            // 0x724, the occlusion, at least directLowPass and at most 1
    int32_t filterFadeTime = 0;          // 0x728
    int32_t filterFadeChange = 0;        // 0x72C
    int32_t filterFadeStart = 0;         // 0x730
};

void AudioCluster_UpdatePosition(AudioCluster_c* cluster); // 0x82207170

// A reverb voice: two XAudio reverbs it crossfades between; vtable 0x820048B8, 0xB4C bytes on the Xbox.
class AudioSubmixVoiceReverb_c : public AudioSubmixVoice_c
{
public:
    explicit AudioSubmixVoiceReverb_c(AudioWorkspace_c* workspace); // 0x82B6BCB0
    ~AudioSubmixVoiceReverb_c() override; // 0x82B6BF20, slot 0: the deleting destructor (body 0x82B6BE98)
    void Update(float frameTime) override;       // 0x821CAAB8
    float GetVolume() override { return 1.0f; }     // 0x82B6BE08
    float GetMaxDistance() override { return 0.0f; }     // 0x82B6BE20
    float GetEmitterRadius() override { return 0.0f; }     // 0x82B6BE20 as well
    int32_t GetListener() override { return -1; }     // 0x82B6BE30
    void UpdateVolumeMaps() override;                      // 0x82B6BE38
    int32_t GetReverb() override { return preset; } // 0x82B6BE18
    bool IsReverbVoice() override { return true; }     // 0x826B9BD0
    bool Create(const std::vector<AudioSubmixVoice_c*>* outputs, uint8_t stage) override; // 0x82B6BF70
    using AudioSubmixVoice_c::Create;
    void SetReverb(int32_t reverb) override;              // 0x821BEA10
    void SetListener(int32_t) override {}
    void SetVolume(float level) override;                 // 0x821BEB10
    void BuildChannelMaps() override;                            // 0x82B6BD30

    XAudioChannelMapEntry firstMapEntries[36] = {};  // 0x684
    XAudioChannelMap firstMap;                       // 0x7A4, firstMapEntries's: Create's map to firstReverb
    XAudioChannelMapEntry secondMapEntries[36] = {}; // 0x7AC
    XAudioChannelMap secondMap;                      // 0x8CC, secondMapEntries's: Create's map to secondReverb
    XAudioChannelMap firstVolumeMap;                 // 0x8D4, firstVolumes's: firstReverb's volumes
    XAudioChannelMapEntry firstVolumes[36] = {};     // 0x8DC
    XAudioChannelMap secondVolumeMap;                // 0x9FC, secondVolumes's: secondReverb's volumes
    XAudioChannelMapEntry secondVolumes[36] = {};    // 0xA04
    IXAudioSubmixVoice* firstReverb = nullptr;       // 0xB24, the first reverb
    IXAudioSubmixVoice* secondReverb = nullptr;      // 0xB28, the second reverb
    int32_t preset = 0;                              // 0xB2C, the reverb preset
    int32_t targetPreset = 0;                        // 0xB30, the preset the fade goes to
    float firstShare = 1.0f;                         // 0xB34, firstReverb's share
    float secondShare = 0.0f;                        // 0xB38, secondReverb's share
    float reverbLevel = 1.0f;                        // 0xB3C, the level
    float lastLevel = 0.0f;                          // 0xB40, the level Update last gave XAudio
    uint8_t isFading = 0;                            // 0xB44, fading
    uint8_t hasPendingPreset = 0;                    // 0xB45, another preset waits for the fade
    float fadeStep = 0.0f;                           // 0xB48, the fade's step
};

// A workspace's submix voices and clusters; vtable 0x820B6C48, 0x1F0 bytes on the Xbox.
class AudioSubmixVoiceManager_c
{
public:
    explicit AudioSubmixVoiceManager_c(AudioWorkspace_c* workspace); // 0x82B60F58
    virtual ~AudioSubmixVoiceManager_c(); // 0x82B61060, slot 0: the deleting destructor (body 0x82B60D60)
    static void operator delete(void* block) { AudioSpecialEffect_dtor(block); }

    AudioSystem_c* system;                                          // 0x04
    AudioWorkspace_c* workspace;                                    // 0x08
    std::map<int32_t, AudioCluster_c*> clusters;                    // 0x0C, the clusters
    std::map<int32_t, AudioSubmixVoice_c*> voices;                  // 0x9C, the submix voices
    int32_t nextVoiceId = 0;                                        // 0x12C, the next voice id
    int32_t volumeVoiceSends[8] = {};                               // 0x130, the sends of a cue's volume voice
    int32_t volumeVoiceLevels[5] = {100, 100, 100, 100, 100};       // 0x150, its levels
    AudioSpecialEffectDesc noSpecialEffect = {-1, 0, -1, 0.0f, -1}; // 0x164, its special effect: none
    AudioOcclusionQueue occlusionQueue;                             // 0x178
};

// A sound a workspace tracks: the sound source and its cue handle.
struct AudioWorkspaceSound
{
    int32_t source; // 0x00, the sound source
    void* handle;   // 0x04, the cue handle
};

// A workspace; 0x88 bytes on the Xbox. R1_Audio_AudioWorkspace_c_AudioWorkspace_c builds it.
struct AudioWorkspace_c
{
    AudioSystem_c* system;                    // 0x00, the system its warnings go to
    uint32_t id;                              // 0x04, its id
    std::vector<AudioWorkspaceSound*> sounds; // 0x08, the sounds
    float volume;                             // 0x58, the volume
    uint8_t isMuted;                          // 0x5C, muted
    uint8_t isPaused;                         // 0x5D, paused
    float distanceScalar;                     // 0x60, the distance scalar
    uint8_t usesLowPass;                      // 0x64, low-pass filtering on
    AudioListenerManager_c* listenerManager;  // 0x68, read by AudioWorkspace_GetListenerManager
    AudioSoundSourceManager_c* sourceManager; // 0x6C, read by 0x828032E0
    AudioSubmixVoiceManager_c* voiceManager;  // 0x70, read by 0x828032F0
    void* pathManager;                        // 0x74, the AudioPathManager_c
    AudioDSPManager_c* dspManager;            // 0x78, read by 0x82A6B488
    int32_t effectChain;                      // 0x7C
    int32_t secondEffectChain;                // 0x80
    uint8_t isDestroyed;                      // 0x84, set, the workspace manager's Update deletes it
    uint8_t updatesManagers;                  // 0x85, that updates its managers while set
};

// A listener; vtable 0x820B7C44, 0xA4 bytes on the Xbox.
class AudioListener
{
public:
    AudioListener(AudioWorkspace_c* workspace, int32_t id, int32_t owner, int32_t reverb,
                  float reverbLevel);    // 0x82B66DC0
    virtual ~AudioListener(); // 0x82B66F58, slot 0: the deleting destructor
    static void operator delete(void* block) { AudioSpecialEffect_dtor(block); }

    AudioDSPManager_c* dspManager; // 0x04, the workspace's DSP manager
    AudioWorkspace_c* workspace;   // 0x08
    int32_t id;                    // 0x0C, its id
    X3DAudioListener x3dListener;  // 0x10
    X3DAudioCone cone;             // 0x44, x3dListener's cone
    float front[3];                // 0x64, the front
    float top[3];                  // 0x70, the top
    float position[3];             // 0x7C, the position
    float velocity[3];             // 0x88, the velocity
    int32_t reverbOwner;           // 0x94, the reverb voice's owner; -1 when the DSP manager gave none
    int32_t reverb;                // 0x98, the reverb UpdateReverbVoice gets
    float reverbLevel;             // 0x9C, its level
    uint8_t isEnabled;             // 0xA0, AudioListenerManager_c::UpdateListeners updates it while set
    uint8_t listenerReverbOnly;    // 0xA1, AudioSystem_c::listenerReverbOnly when it was built
    uint8_t hasMoved;              // 0xA2, moved or turned at the last update
};

// vtable 0x8200383C; 0xA0 bytes on the Xbox. The listeners by id.
class AudioListenerManager_c : public AudioPathListenerInterface
{
public:
    explicit AudioListenerManager_c(AudioWorkspace_c* workspace); // 0x82B50558
    virtual int32_t AddListener(int32_t owner, int32_t reverb, float reverbLevel); // 0x82B50010, with the next id
    virtual void RemoveListener(int32_t listener);                                    // 0x821BA298, removes it
    virtual void SetListenerFrameAndReverb(int32_t listener, const float* front, const float* top, const float* position,
                     const float* velocity, int32_t reverb, float reverbLevel); // 0x82B50318
    virtual void SetListenerReverb(int32_t listener, int32_t reverb);                    // 0x82B501D8
    virtual void SetListenerReverbLevel(int32_t listener, float reverbLevel);                 // 0x82B50218
    virtual const float* GetListenerPosition(int32_t listener); // 0x82202F48, the listener's position; null when unknown
    virtual int32_t GetClosestListener(const float* position, float* closest); // 0x82223AF8, -1 when none
    virtual void EnableListener(int32_t listener, bool enable);                       // 0x82B50258
    virtual bool IsListenerEnabled(int32_t listener);                                    // 0x82B50298
    virtual ~AudioListenerManager_c(); // 0x82B505D8, slot 9: the deleting destructor (body 0x82B50430)
    virtual int32_t AddListenerWithId(int32_t listener, int32_t owner, int32_t reverb,
                         float reverbLevel); // 0x821B9E18, -1 when the id is taken
    virtual void UpdateListeners();                     // 0x822585D0, updates every listener
    static void operator delete(void* block) { AudioSpecialEffect_dtor(block); }

    AudioSystem_c* system;                       // 0x04
    AudioWorkspace_c* workspace;                 // 0x08
    std::map<int32_t, AudioListener*> listeners; // 0x0C
    int32_t nextListenerId = 0;                  // 0x9C, the next id AddListener gives; AddListenerWithId adds 2
};

// One point AudioPath_c::Init takes: a position and its value.
struct AudioPathNodeDesc
{
    float position[3];   // 0x00
    float variableValue; // 0x0C
};

// What AudioPathManager_c's Add functions gather for CreateAvailablePaths: 0x14, 8 and 0x20 bytes on the Xbox.
struct AudioPathNodeInfo
{
    float position[3];   // 0x00
    int32_t behaviour;   // 0x0C
    float variableValue; // 0x10
};
struct AudioPathLinkInfo
{
    int32_t firstNode;  // 0x00
    int32_t secondNode; // 0x04
};
struct AudioPathGroupInfo
{
    float firstEnd[3];     // 0x00, the first end
    int32_t firstEndKind;  // 0x0C, its kind: 1 and 3 give the end values -2 and 1, others 0
    float secondEnd[3];    // 0x10, the second end
    int32_t secondEndKind; // 0x1C, its kind; -1 until AddAudioPathEnd sets the second end
};

// A path of positions that sets a value; vtable 0x820B7D64, 0x100 bytes on the Xbox.
class AudioPath_c
{
public:
    AudioPath_c(); // 0x82B67D08
    virtual ~AudioPath_c() = default; // 0x82B672E0, slot 0: the deleting destructor (body 0x82B67298)
    static void operator delete(void* block) { AudioSpecialEffect_dtor(block); }

    AudioSystem_c* system;  // 0x04
    int32_t type = -1;      // 0x08, the type
    int32_t behaviour = -1; // 0x0C, the behaviour
    std::vector<std::array<float, 3>> positions; // 0x10, the positions
    std::vector<float> nodeValues;  // 0x60, each position's value
    int32_t closestSegment = -1;    // 0xB0
    float positionSum[3] = {};      // 0xB4, the positions' sum
    float centre[3] = {};           // 0xC0, their centre
    float lowerEnd[3] = {};         // 0xCC, the lower end
    float lowerEndValue = -1.0f;    // 0xD8, its value
    uint8_t isBelowLowerEnd = 0;    // 0xDC
    float upperEnd[3] = {};         // 0xE0, the upper end
    float upperEndValue = -1.0f;    // 0xEC, its value
    uint8_t isAboveUpperEnd = 0;    // 0xF0
    float lastVariableValue = 0.0f; // 0xF4, the last value GetVarValue gave from an end
    int32_t refCount = 0;           // 0xF8, the users; the path is deleted at once while it's 0
    uint8_t isMarkedForDelete = 0;  // 0xFC, marked for delete
};

bool R1_Audio_AudioPath_c_Init(AudioPath_c* path, const AudioPathNodeDesc* nodes, int32_t count, int32_t type,
                               int32_t behaviour, const AudioPathGroupInfo* ends);         // 0x82B67ED0
void R1_Audio_AudioPath_c_SetType(AudioPath_c* path, int32_t type);                        // 0x82B670B8
void R1_Audio_AudioPath_c_SetBehaviour(AudioPath_c* path, int32_t behaviour);              // 0x82B670E8
bool R1_Audio_AudioPath_c_IsUnreferenced(const AudioPath_c* path);                         // 0x82B67158
void R1_Audio_AudioPath_c_MarkForDelete(AudioPath_c* path);                                // 0x82B67168
void R1_Audio_AudioPath_c_AddNode(AudioPath_c* path, const float* position, float value);  // 0x82B680E8

// vtable 0x82003438; 0x24C bytes on the Xbox. The Xbox warns on unknown path ids and null entries.
class AudioPathManager_c : public AudioPathListenerInterface
{
public:
    explicit AudioPathManager_c(AudioWorkspace_c* workspace); // 0x82B64E60
    virtual bool CreateAudioPath(int32_t path, int32_t type, int32_t behaviour, const AudioPathNodeDesc* nodes,
                                 int32_t count, const AudioPathGroupInfo* ends); // 0x82B64FC8
    virtual void DestroyAudioPath(int32_t path);                                 // 0x82B645F8
    virtual void AddAudioNodeSimple(int32_t path, const float* position, float value); // 0x82B639C8
    virtual void AddAudioNode(const float* position, int32_t behaviour, float variableValue, int32_t unk3, int32_t node,
                     int32_t group); // 0x82B650E8, unk3 goes unused
    virtual void AddAudioLink(int32_t group, int32_t firstNode, int32_t secondNode);                  // 0x82B65260
    virtual void AddAudioPathEnd(const float* position, int32_t kind, int32_t unk, int32_t group); // 0x82B653B0, unk goes unused
    virtual void CreateAvailablePaths();                                         // 0x82B65BD0
    virtual void DestroyAllAudioPaths();                                         // 0x82B646E8
    virtual float GetVariableValue(int32_t path, const float* position);         // 0x821C1978
    virtual ~AudioPathManager_c(); // 0x82B64F78, slot 9: the deleting destructor (body 0x82B64CF0)
    static void operator delete(void* block) { AudioSpecialEffect_dtor(block); }

    AudioSystem_c* system;                                               // 0x04
    AudioWorkspace_c* workspace;                                         // 0x08
    std::map<int32_t, AudioPath_c*> paths;                               // 0x0C, the paths
    std::map<int32_t, std::map<int32_t, AudioPathNodeInfo*>> nodeGroups; // 0x9C, node groups
    std::map<int32_t, std::vector<AudioPathLinkInfo*>> linkGroups;       // 0x12C, link groups
    std::map<int32_t, AudioPathGroupInfo*> groupEnds;                    // 0x1BC, group ends
};

void R1_Audio_AudioPathManager_c_ProcessPath(AudioPathManager_c* manager, int32_t group,
                                             std::map<int32_t, AudioPathNodeInfo*>* nodes,
                                             std::vector<AudioPathLinkInfo*>* links,
                                             const AudioPathGroupInfo* ends); // 0x82B654B0

// One duck on a category: its volume goes from startVolume to targetVolume over duration seconds. 24 bytes on the Xbox.
struct AudioCategoryDuck
{
    uint32_t id;            // 0x00, the id AudioCategoryManager_c's DuckCategory and DuckAndPauseCategory return
    float targetVolume;     // 0x04, the target volume
    float startVolume;      // 0x08, the start volume
    float duration;         // 0x0C, the duration
    float elapsedTime;      // 0x10, the time so far
    uint8_t pausesWhenDone; // 0x14, pause the category once the duck is done
};

// vtable 0x820B0580; 0x88 bytes on the Xbox. A category's fade and ducks.
class AudioCategoryEntry_c
{
public:
    AudioCategoryEntry_c() = default; // 0x82B66BF8
    AudioCategoryEntry_c(const AudioCategoryEntry_c&) = default; // 0x82B4EA58
    virtual ~AudioCategoryEntry_c() = default; // 0x82B4EAE8, slot 0: the deleting destructor (body 0x82B667C0)

    std::string name;          // 0x04, the category's name
    float fadeTarget = 1.0f;   // 0x20, the fade's target
    float fadeStart = 1.0f;    // 0x24, the fade's start
    float fadeDuration = 0.0f; // 0x28, the fade's duration
    float fadeTime = 0.0f;     // 0x2C, the fade's time so far
    float volume = 1.0f;       // 0x30, the volume last given XACT
    uint8_t isPaused = 0;      // 0x34, paused
    std::vector<AudioCategoryDuck> ducks; // 0x38
};

// vtable 0x820B0564; 0x98 bytes on the Xbox. Fades and ducks XACT's categories by name.
class AudioCategoryManager_c
{
public:
    AudioCategoryManager_c() = default; // 0x82B4EB38
    virtual void FadeCategory(const char* category, float target, float duration);       // 0x82B4F010, fades it
    virtual uint32_t DuckCategory(const char* category, float target, float duration);   // 0x82B4F128, adds a duck
    virtual uint32_t DuckAndPauseCategory(const char* category, float duration);                 // 0x82B4F258
    virtual void ReleaseDuck(uint32_t duck, float duration);                            // 0x82B4DF10, releases a duck
    virtual void Stop(const char* category, bool immediate);                    // 0x82B4D988
    virtual void PrintVolumes();                                                         // 0x82B4DD00, prints each category
    virtual ~AudioCategoryManager_c() = default; // 0x82B4EBB8, slot 6: the deleting destructor (body 0x82B4EA10)
    static void operator delete(void* block) { AudioSpecialEffect_dtor(block); }

    std::map<std::string, AudioCategoryEntry_c> categories; // 0x04, a set ordered by the entries' names on the Xbox
    uint32_t nextDuckId = 0;                                // 0x94, the next duck id
};

// One wavebank in the AudioSystemData asset.
struct AudioWavebankDesc
{
    CaffPtr<const char> name;     // 0x00, its name
    CaffPtr<const char> fileName; // 0x04, its file, under the directory LoadSystemData is given
    uint32_t id;                  // 0x08, its id
    uint8_t isStreamed;           // 0x0C, streamed rather than read whole
    uint8_t needsSectorAlignment; // 0x0D, its data wants 2048-byte alignment
};
static_assert(sizeof(AudioWavebankDesc) == 0x10);

// vtable 0x820B73DC; 0xA0 bytes on the Xbox. state is the state: 0 to open, 1 error, 2 opening, 3 open,
// 4 reading, 5 preparing, 6 ready and 7 unloading.
class AudioWavebank_c
{
public:
    AudioWavebank_c(const AudioWavebankDesc* desc, const char* directory, AssetId assetId); // 0x82B619C0
    virtual ~AudioWavebank_c(); // 0x82B61970, slot 0: the deleting destructor (body 0x82B61770)
    static void operator delete(void* block) { AudioSpecialEffect_dtor(block); }

    std::string name;                      // 0x04, the name
    uint32_t id;                           // 0x20, the id
    AssetId assetId;                       // 0x24
    IXACTWaveBank* xactWavebank = nullptr; // 0x28
    int32_t loadRequest = 0;               // 0x2C, wanted: 0 no, 1 until unused for wavebankUnloadDelay, 2 yes
    int32_t state = 0;                     // 0x30, the state
    float idleTime = 0.0f;                 // 0x34, seconds since it was last wanted
    std::string path;                      // 0x38, the file's path
    AssetFileReader* file = reinterpret_cast<AssetFileReader*>(~uintptr_t{0}); // 0x54, the open file, or -1
    uint8_t isStreamed;            // 0x58, streamed
    uint8_t needsSectorAlignment;  // 0x59, its data 2048-byte aligned
    void* wavebankData = nullptr;  // 0x5C, the data of one read whole
    uint32_t fileSize = 0;         // 0x60, the file's size
    uint8_t wasPrepared = 0;       // 0x64, XACT reported it prepared
    uint8_t wasDestroyed = 0;      // 0x65, XACT reported it destroyed
    uint8_t hadInvalidContent = 0; // 0x66, XACT reported invalid streamed content
    std::string unk68;             // 0x68
    std::string unk84;             // 0x84
};

// vtable 0x820B263C; 0x54 bytes on the Xbox.
class AudioWavebankManager_c : public AudioWavebankManagerInterface
{
public:
    AudioWavebankManager_c() = default; // 0x82B59EC0
    virtual void RequestWavebank(uint32_t wavebank, bool load, bool keep); // 0x82B59A08, wavebank 0xFFFFFFFF is every one
    virtual bool IsWavebankReady(uint32_t wavebank);                       // 0x82B59AB8, ready
    virtual bool UnloadIdleWavebanks();                                        // 0x82B59E70
    virtual void PrintWavebanks(bool all);                     // 0x82B58CC0
    virtual ~AudioWavebankManager_c() = default; // 0x82B59950, slot 4: the deleting destructor (body 0x82B596D0)
    static void operator delete(void* block) { AudioSpecialEffect_dtor(block); }

    std::vector<AudioWavebank_c*> wavebanks; // 0x04, the destructor leaves the wavebanks
};

extern AudioSystem_c* g_audioSystemInstance;                // AudioSystem_GetInstance's instance
extern AudioWorkspaceManager_c* g_workspaceManagerInstance; // AudioWorkspaceManager_GetInstance's
extern AudioCategoryManager_c* g_categoryManagerInstance;   // AudioCategoryManager_GetInstance's
extern AudioWavebankManager_c* g_wavebankManagerInstance;   // AudioWavebankManager_GetInstance's
extern std::vector<AudioSoundbank_c*>* g_soundbanks; // R1_Audio_GetSoundbankVector's
extern uint8_t g_audioDisabled;    // set: Tick does nothing
extern uint8_t g_checksLoudSounds; // flipped by AudioSystem_c::ToggleLoudSoundChecks

void* R1_Audio_Alloc(uint32_t size);                                         // 0x821BF920
void R1_Audio_OutOfMemory(AudioSystem_c* system, const char* message);       // 0x82B49100
extern uint8_t g_printsWarnings; // 0x82DC13B0, set: R1_Audio_PrintWarning and R1_Audio_Error print; nothing sets it
void R1_Audio_VPrintf(AudioSystem_c* system, const char* format, va_list args, AudioPrint print,
                      const char* prefix);                                   // 0x82B48F18
void R1_Audio_Warning(AudioSystem_c* system, int32_t severity, const char* format, ...); // 0x82B48FA0
void R1_Audio_Info(AudioSystem_c* system, const char* format, ...);          // 0x82B495F0
void R1_Audio_PrintWarning(AudioSystem_c* system, const char* format, ...); // 0x82B49660
void R1_Audio_Error(AudioSystem_c* system, const char* format, ...);         // 0x82B496E0
void R1_Audio_ReportErrorCode(AudioSystem_c* system, const char* message);   // 0x82B49760
AudioSystem_c* AudioSystem_GetInstance();                                     // 0x82222610
float AudioSystem_GetFrameTime(AudioSystem_c* system); // 0x822223F0, the frame time; 0 without getFrame
AudioWorkspaceManager_c* AudioWorkspaceManager_GetInstance();                           // 0x82222D18
AudioCategoryManager_c* AudioCategoryManager_GetInstance();                            // 0x82272818
AudioWavebankManager_c* AudioWavebankManager_GetInstance();                            // 0x82274E60
void R1_Audio_AudioWorkspaceManager_c_DestroyManager();                      // 0x82B4F3C8
void R1_Audio_AudioWavebankManager_c_DestroyManager();                       // 0x82B58A68
void AudioCategoryManager_DestroyManager();                                             // 0x82B4D938, the category manager's
void AudioCategoryManager_Tick(AudioCategoryManager_c* manager, float frameTime); // 0x821BEB58
void R1_Audio_AudioSystem_c_TickWavebanks(AudioWavebankManager_c* manager, float frameTime); // 0x8222E540
void AudioWavebankManager_AddWavebanks(AudioWavebankManager_c* manager, const AudioWavebankDesc* descs, uint32_t count,
                              const char* directory, AssetId id);         // 0x82B59F38
AudioWavebank_c* AudioWavebankManager_FindById(AudioWavebankManager_c* manager, uint32_t wavebank); // 0x82B59718
bool AudioWavebankManager_MakeRoom(AudioWavebankManager_c* manager, uint32_t size); // 0x82B59C60, room for size
bool AudioWavebank_UnloadsBefore(const AudioWavebank_c* a, const AudioWavebank_c* b); // 0x82B58A00
AudioWavebank_c* AudioWavebankManager_FindByXactBank(AudioWavebankManager_c* manager,
                                                                            IXACTWaveBank* waveBank); // 0x82B59800
void R1_Audio_AudioWavebankManager_c_ProcessNotification(AudioWavebankManager_c* manager,
                                                         const XactNotification* notification); // 0x82B599A0
void AudioWavebank_SetLoadRequest(AudioWavebank_c* wavebank, bool load, bool keep);  // 0x82B610B0
void R1_Audio_AudioWavebank_c_Tick(AudioWavebank_c* wavebank, float frameTime); // 0x8222E5C8
void R1_Audio_AudioWavebank_c_OpenFile(AudioWavebank_c* wavebank);             // 0x82B61878
void R1_Audio_WavebankOpened(AssetFileReader* file, uint32_t size, void* userData); // 0x82B61598
void R1_Audio_AudioWavebank_c_Load(AudioWavebank_c* wavebank);                 // 0x82B61358
uint32_t R1_Audio_WavebankLoaded(AssetFileReader* file, uint32_t size, void* userData); // 0x82B61120
void R1_Audio_AudioWavebank_c_Unload(AudioWavebank_c* wavebank);               // 0x82B61638
void R1_Audio_AudioWavebank_c_ProcessNotification(AudioWavebank_c* wavebank,
                                                  const XactNotification* notification); // 0x82B61290
void R1_Audio_AudioCategoryEntry_c_SetName(AudioCategoryEntry_c* entry, const char* name); // 0x82B66810
void R1_Audio_AudioCategoryEntry_c_FadeVolumeTo(AudioCategoryEntry_c* entry, float target, float duration); // 0x82B660C0
uint32_t AudioCategoryEntry_AddDuck(AudioCategoryEntry_c* entry, float target, float duration, bool pause,
                                       uint32_t id);                         // 0x82B66D60
bool AudioCategoryEntry_ReleaseDuck(AudioCategoryEntry_c* entry, uint32_t duck, float duration); // 0x82B66550
bool AudioCategoryEntry_Tick(AudioCategoryEntry_c* entry, float frameTime); // 0x821B6140
void R1_Audio_AudioCategoryEntry_c_SetPauseImmediate(AudioCategoryEntry_c* entry, bool pause); // 0x82B66268
bool R1_Audio_AudioCategoryEntry_c_SetVolumeImmediate(AudioCategoryEntry_c* entry, float volume); // 0x82B66140
void AudioCategoryEntry_PrintVolume(const AudioCategoryEntry_c* entry);        // 0x82B663A0
float Audio_LinearToDecibels(float volume);                                  // 0x82B497B0
void R1_Audio_AudioSystem_c_InvokeDebugTextCallback(AudioSystem_c* system, const AudioDebugText* text); // 0x82B49390
void AudioSystem_DeleteLoudSoundRecords(AudioSystem_c* system);                          // 0x821B94B8
std::vector<AudioSoundbank_c*>* R1_Audio_GetSoundbankVector();               // 0x82B62E20
std::vector<AudioSoundbank_c*>* AudioSoundbanks_Construct(void* memory); // 0x82B62DB8
void R1_Audio_DestroySoundbankVector();                                      // 0x82B62A80
void AudioSoundbanks_Add(std::vector<AudioSoundbank_c*>* soundbanks, const AudioSoundbankDesc* descs,
                                       uint32_t count, AssetId id);          // 0x82B62E90
void AudioSystem_AddSoundbankCue(AudioSystem_c* system, const AudioCueDesc* desc,
                                                       AudioSoundbank_c* soundbank, AssetId id); // 0x82B4C5D0
void R1_Audio_AudioSoundbank_c_Stop(AudioSoundbank_c* soundbank);            // 0x82B68190
void AudioSoundbanks_StopAsset(std::vector<AudioSoundbank_c*>* soundbanks, AssetId id);       // 0x82B62960
void AudioSoundbanks_RemoveAsset(std::vector<AudioSoundbank_c*>* soundbanks, AssetId id);         // 0x82B63038
void AudioWavebankManager_RemoveAsset(AudioWavebankManager_c* manager, AssetId id);                    // 0x82B59FD0
bool R1_Audio_AudioSoundbank_c_GetStateString(const AudioSoundbank_c* soundbank, std::string* out); // 0x82B68388
AudioCueParam* AudioCueParam_InitFromDesc(AudioCueParam* param, const AudioCueParamDesc* desc);   // 0x82B67028
void AudioNotificationList_Init(AudioNotificationLink* list);                    // 0x82270BE8
void R1_Audio_AudioSystem_c_InitXACT(AudioSystem_c* system, const void* settings, uint32_t size, AssetId id); // 0x82B4C9C0
AudioWavebank_c* AudioWavebankManager_FindByFile(AudioWavebankManager_c* manager,
                                                                 const void* file); // 0x821B14A0
uint32_t AudioSystem_OnXactReadDone(AssetFileReader* file, uint32_t size,
                                                           void* overlapped); // 0x82B492C0
int32_t AudioSystem_ReadXactFile(void* file, void* buffer, uint32_t size, uint32_t* read,
                                                 void* overlapped); // 0x82B4AF90
void R1_Audio_AudioSystem_c_ShutDownXACT(AudioSystem_c* system);             // 0x82B4CBC8
void R1_Audio_AudioSystem_c_NotificationTick(AudioSystem_c* system, bool doWork); // 0x821DA270
void R1_Audio_AudioSystem_c_DispatchCueNotification(AudioSystem_c* system, const XactNotification* notification); // 0x822568D8
AudioCueInstance_c* R1_Audio_AudioSystem_c_FindCueByHandle(AudioSystem_c* system, const void* handle); // 0x82256A40
void AudioNotificationLink_Unlink(AudioNotificationLink* node);  // 0x82C62888, unlinks it
void R1_Audio_audioSystemNotificationCallback(const XactNotification* notification); // 0x8224D070
void AudioNotificationList_Append(AudioNotificationLink* list, AudioNotificationLink* node); // 0x821B7970
void R1_Audio_AudioSystem_c_RegisterNotifications(AudioSystem_c* system);    // 0x82B4C2F8
void R1_Audio_AudioSystem_c_UnregisterNotifications(AudioSystem_c* system);  // 0x82B4C380
void R1_Audio_AudioSystem_c_RegisterNotification(AudioSystem_c* system, uint8_t type);   // 0x82B4A980
void R1_Audio_AudioSystem_c_UnregisterNotification(AudioSystem_c* system, uint8_t type); // 0x82B4AA30
bool AudioWorkspaceManager_HasPlayingSounds(AudioWorkspaceManager_c* manager); // 0x82B4F480
void AudioCategoryManager_Clear(AudioCategoryManager_c* manager);  // 0x82B4E118
void AudioVariableDefaults_Clear(std::map<std::string, float>* values);                    // 0x821B49B8, empties it
void R1_Audio_AudioSystem_c_BuildDebugText(AudioSystem_c* system);           // 0x821C7F80
void AudioDebug_PrintSoundSources(const AudioSoundSourceManager_c* manager, char* text, uint32_t size); // 0x821BA470
void R1_Audio_FormatVoiceStatsText(const AudioSubmixVoiceManager_c* manager, char* text, uint32_t size); // 0x8226E708
AudioSubmixVoiceManager_c* R1_Audio_AudioSubmixVoiceManager_c_GetManager(uint32_t workspace); // 0x821C7F18
extern uint8_t g_printsSoundSources; // set: AudioDebug_PrintSoundSources prints; nothing sets it
extern uint8_t g_printsVoiceStats;   // set: R1_Audio_FormatVoiceStatsText prints; nothing sets it
AudioWorkspace_c* AudioWorkspaceManager_FindWorkspace(AudioWorkspaceManager_c* manager, uint32_t workspace); // 0x82222DF0
AudioCueInfo_c* AudioSystem_FindCueInfo(AudioSystem_c* system, uint32_t cue); // 0x8222D170
AudioListenerManager_c* R1_Audio_AudioListenerManager_c_GetManager(uint32_t workspace);       // 0x8223DF38
AudioSoundSourceManager_c* R1_Audio_AudioSoundSourceManager_c_GetManager(uint32_t workspace); // 0x82222D88
int32_t AudioEmitter_GetSourceId(void* handle);                                              // 0x82222F40
int32_t R1_Audio_AudioSoundSourceManager_c_FindSourceIdByHandle(AudioSoundSourceManager_c* manager,
                                                                const void* handle);          // 0x82222FA0
AudioDSPManager_c* R1_Audio_AudioDSPManager_c_GetManager(uint32_t workspace);                 // 0x821C8118
void R1_Audio_AudioDSPManager_c_ResetPeakLevels(AudioDSPManager_c* manager, IXAudioSubmixVoice* voice); // 0x82B5F150
void R1_Audio_AudioDSPManager_c_GetPeakLevels(AudioDSPManager_c* manager, IXAudioSubmixVoice* voice);   // 0x82B5F518
void R1_Audio_AudioDSPManager_c_DrawLevelMeters(AudioDSPManager_c* manager);                           // 0x82B5F620
float AudioDSPManager_GetDownmixLevel(const AudioDSPManager_c* manager, float level, float level2, float level3,
                             float level4);                                                             // 0x82B5F040
void AudioSystem_DrawLevelMeterText(AudioSystem_c* system, const AudioDebugText* text);                        // 0x82B49370
extern uint8_t g_drawsLevelMeters; // set: DrawLevelMeters draws; CheckClipping sets it for its call
void R1_Audio_AudioWorkspace_c_StopAllSounds(AudioWorkspace_c* workspace, uint32_t immediate);        // 0x82B61C88
void R1_Audio_AudioWorkspace_c_PauseAllSounds(AudioWorkspace_c* workspace, bool pause);               // 0x82B61D80
void R1_Audio_AudioWorkspace_c_SetVolume(AudioWorkspace_c* workspace, float volume);                  // 0x82B61E78
float AudioWorkspace_GetAudibleVolume(const AudioWorkspace_c* workspace);                                      // 0x821D4C08
void R1_Audio_AudioWorkspace_c_SetDistanceScalar(AudioWorkspace_c* workspace, float scalar);          // 0x82B61BB8
void AudioWorkspace_DebugPrintCues(AudioWorkspace_c* workspace, int32_t printsText, int32_t drawsShapes); // 0x82B61B98
void AudioWorkspace_BeginOcclusionQueries(AudioWorkspace_c* workspace);                                          // 0x821BD160
void* AudioWorkspace_GetNextOcclusionQuery(AudioWorkspace_c* workspace);                                         // 0x82259598
void AudioWorkspace_EndOcclusionQueries(AudioWorkspace_c* workspace);                                          // 0x82267748
void AudioWorkspace_EnableLowPassFiltering(AudioWorkspace_c* workspace, bool enable);                             // 0x82B61FA0
void AudioWorkspace_Suspend(AudioWorkspace_c* workspace);                                          // 0x82B61C18
void AudioWorkspace_Resume(AudioWorkspace_c* workspace);                                          // 0x82B61C68
void AudioSystem_PumpXact(AudioSystem_c* system);                                       // 0x82B4C658
void AudioSubmixVoiceManager_BeginOcclusionQueries(AudioSubmixVoiceManager_c* manager);                          // 0x82B60A28
void AudioSubmixVoiceManager_EndOcclusionQueries(AudioSubmixVoiceManager_c* manager);                          // 0x82B60A38
void AudioOcclusionQueue_BeginWalk(AudioOcclusionQueue* queue);                                  // 0x821BD128
AudioOcclusionQuery* AudioOcclusionQueue_GetNext(AudioOcclusionQueue* queue);                  // 0x821DB360
bool AudioOcclusionQueue_EndWalk(AudioOcclusionQueue* queue);                                  // 0x82267750
void AudioOcclusionQueue_DeleteReleased(AudioOcclusionQueue* queue);                                                // 0x821DB4A8
void AudioOcclusionQueue_DeleteQueuedItems(AudioOcclusionQueue* queue);                               // 0x82B6C578
void R1_Audio_AudioSubmixVoiceManager_c_Update(AudioSubmixVoiceManager_c* manager, float frameTime); // 0x82207E50
void R1_Audio_AudioSubmixVoiceManager_c_ResetAllClusters(AudioSubmixVoiceManager_c* manager);     // 0x82238FC8
void AudioCluster_Reset(AudioCluster_c* cluster);                                      // 0x82239080
AudioOcclusionQuery* AudioOcclusionQueue_AllocQuery(AudioOcclusionQueue* queue); // 0x8225CE78
void AudioOcclusionQueue_ReleaseQuery(AudioOcclusionQueue* queue, AudioOcclusionQuery** entry);               // 0x82271CB8
AudioOcclusionQuery* AudioSubmixVoiceManager_AllocOcclusionQuery(
    AudioSubmixVoiceManager_c* manager);                                                            // 0x821B4AD0
void AudioSubmixVoiceManager_ReleaseOcclusionQuery(AudioSubmixVoiceManager_c* manager, AudioOcclusionQuery** entry); // 0x821B27A0
AudioListener* AudioListenerManager_FindListener(AudioListenerManager_c* manager, int32_t listener); // 0x822031C0
void AudioListener_UpdateFromGame(AudioListener* listener);                                 // 0x82258670
bool Vector3_IsDifferent(const float* a, const float* b);                        // 0x821BEF60
void AudioListener_SetFrame(AudioListener* listener, const float* front, const float* top, const float* position,
                          const float* velocity);                                                 // 0x821BEF98
void AudioPointerVector_Clear(std::vector<void*>* vector);                                      // 0x821C0E88
void R1_Audio_AudioDSPManager_c_EnableCompressor(IXAudioSubmixVoice* manager, bool enable);   // 0x82B5F4C8
void R1_Audio_AudioDSPManager_c_EnableBitQuantiseEffect(IXAudioSubmixVoice* manager, bool enable); // 0x82B5F290
void R1_Audio_AudioDSPManager_c_SetBitQuantiseEffect(IXAudioSubmixVoice* manager, float a, float b); // 0x82B5F1D0
struct XAudioEffectTableEntry;
void R1_Audio_GetEffectTable(const XAudioEffectTableEntry** table, uint32_t* count); // 0x82B5EE48
const XAudioVoiceEffectChain* R1_Audio_GetMasteringEffectChain(uint8_t meter);   // 0x82B5EE60
void R1_Audio_AudioSystem_c_InitXAudio(AudioSystem_c* system, uint8_t unk, uint32_t reverbVoiceStage, uint32_t unk3); // 0x82B494C0
void R1_Audio_AudioDSPManager_c_SetCompressor(IXAudioSubmixVoice* manager, float gain, float threshold, float ratio,
                                              float attack, float release, float window);            // 0x82B5F2E0
void* audioPrepare2d(uint32_t cue, uint32_t workspace);                                     // 0x82B487C8
void* Audio_PrepareCueAtPosition(uint32_t cue, const float* position,
                                                          uint32_t workspace); // 0x82B48810
void* Audio_PrepareCueOnPath(uint32_t cue, int32_t path,
                                                          uint32_t workspace); // 0x82B48858
void* audioCuePlayPrepared(void* handle);                                                   // 0x82B48DB8
AudioPathManager_c* R1_Audio_AudioPathManager_c_GetManager(uint32_t workspace);             // 0x821C1850
AudioPathManager_c* Audio_GetPathManager(uint32_t workspace);           // 0x82272C80
AudioListenerManager_c* Audio_GetListenerManager(uint32_t workspace);   // 0x821B4AC8
AudioSoundSourceManager_c* Audio_GetSoundSourceManager(uint32_t workspace); // 0x8223AC58
AudioSubmixVoiceReverb_c* AudioDSPManager_GetListenerReverbVoice(AudioDSPManager_c* manager,
                                                                           int32_t owner); // 0x82272C78
void Vector3_Copy_thisadj(const AudioPath_c* path, float* out);                             // 0x82B67118
const char* AudioSoundbank_GetName(const AudioSoundbank_c* soundbank); // 0x82B68170
bool AudioWavebank_HasFile(const AudioWavebank_c* wavebank, const void* file);                  // 0x82544178
bool AudioCueInfo_AreWavebanksUsable(const AudioCueInfo_c* cue);         // 0x82B507A8
bool R1_Audio_audioCuePrepareDispatcher_IsAudible(const AudioCueInfo_c* cue, const float* position, Entity* entity,
                                                  int32_t index, const AudioWorkspace_c* workspace); // 0x8223DFA0
void AudioSoundSourceManager_SetDeletesWhenSilent(AudioSoundSourceManager_c* manager, int32_t source,
                                                        uint8_t deleteWhenDone); // 0x82B55620
void AudioEmitter_SetSliderValue(void* handle, const char* name, float value);   // 0x82223038
void* R1_Audio_audioCuePrepareDispatcher(uint32_t cue, const float* position, Entity* entity, int32_t index,
                                         int32_t path, const char* slider, int32_t unk, uint32_t workspace,
                                         float sliderValue, int32_t kind);                  // 0x8223FB90
void* R1_Audio_audioCuePlayDispatcher(uint32_t cue, const float* position, Entity* entity, int32_t index, int32_t path,
                                      const char* slider, int32_t unk, uint32_t workspace, float sliderValue,
                                      int32_t kind);                                        // 0x82B50AD8
void* Audio_PlayCue2d(uint32_t cue, uint32_t workspace);            // 0x82B488A0
void Audio_SetSoundVolume(void* handle, float volume);                                      // 0x821ED008
bool Audio_IsCueLooping(uint32_t cue);                                                    // 0x821B4008

// The cues, sound sources and their manager.
#include "game/r1_audio_sources.h"
