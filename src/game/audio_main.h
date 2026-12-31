#pragma once

#include <cstdint>
#include <vector>

#include "core/asset_id.h"

class AssetFileReader;
struct AudioWorkspace_c;
struct Entity;
struct WorldAudioPath;

// The game's callbacks for the R1 audio engine; the engine side calls them.
using AudioFileOpened = void (*)(AssetFileReader* reader, uint32_t size, void* userData);
using AudioFileRead = uint32_t (*)(AssetFileReader* reader, uint32_t size, void* userData);
using AudioOpenFile = void (*)(const char* name, AudioFileOpened onOpened, void* userData, bool unk);
using AudioReadFile = uint32_t (*)(AssetFileReader* reader, uint32_t offset, uint32_t size, void* buffer,
                                   AudioFileRead onRead, void* userData);
using AudioCloseFile = void (*)(AssetFileReader* reader);
// XACT's file IO callbacks (XACT_READFILE_CALLBACK, XACT_GETOVERLAPPEDRESULT_CALLBACK).
using XactReadFile = int32_t (*)(void* file, void* buffer, uint32_t size, uint32_t* read, void* overlapped);
using XactGetOverlappedResult = int32_t (*)(void* file, void* overlapped, uint32_t* transferred, int32_t wait);
using AudioGetListener = void (*)(uint32_t viewport, float* position, float* unk, float* forward, float* up,
                                  int32_t* unk2, float* unk3);
struct AudioFrameInfo
{
    uint32_t frame;
    float frameTime;
    float unk08;
};
using AudioGetFrame = void (*)(AudioFrameInfo* out);
using AudioToFloat = float (*)(uint32_t value);
struct AudioCueInstance_c_Effect;
using AudioGetCueEffects = void (*)(std::vector<AudioCueInstance_c_Effect*>* out); // the engine frees them
using AudioGetListenerReverb = void (*)(const float* position, uint32_t workspace, int32_t* unk, float* unk2);
using AudioIsUnderwater = bool (*)(const float* position);
using AudioGetViewportMode = int32_t (*)();
using AudioGetEntityFrame = void (*)(Entity* entity, int32_t index, float* position, float* unk, float* unk2,
                                     float* up);

// The text the engine's debug output hands its callback; 0x2C bytes on the Xbox.
struct AudioDebugText
{
    float scale;       // 0x00
    uint8_t colour[4]; // 0x04, a colour
    float position[3]; // 0x08, the position, for text in the world
    uint8_t unk14[0xC];
    float screenX;    // 0x20
    float screenY;    // 0x24
    const char* text; // 0x28, the text
};
using AudioDebugTextCallback = void (*)(const AudioDebugText* text);

// A debug shape the engine hands its draw callback; kind 0 is a sphere, 3 a cone. 0x38 bytes on the Xbox.
struct AudioDebugShape
{
    float unk00;        // 0x00
    uint8_t colour[4];  // 0x04, a colour
    float position[3];  // 0x08, the position
    float direction[3]; // 0x14, a cone's direction
    float unk20[3];     // 0x20
    float radius;       // 0x2C, a sphere's radius or a cone's length
    float angle;        // 0x30, a cone's angle
    int32_t kind;       // 0x34, the shape
};
using AudioDebugShapeCallback = void (*)(const AudioDebugShape* shape);
using AudioAppendDebugText = void (*)(char* text, uint32_t size); // adds to BuildDebugText's text
using AudioPrint = int (*)(const char* format, ...); // where the engine's info, warnings and errors go

// 0x82B49170. 224 bytes on the Xbox; the defaults are its constructor's.
struct AudioManagerConfig
{
    AudioOpenFile openFile = nullptr;   // 0x00
    AudioReadFile readFile = nullptr;   // 0x04
    AudioCloseFile closeFile = nullptr; // 0x08
    uint32_t unk0C = 0;
    XactReadFile xactReadFile = nullptr;            // 0x10, InitXACT uses these two over its own when both are set
    XactGetOverlappedResult xactGetOverlappedResult = nullptr; // 0x14
    uint16_t streamingPacketSize = 80; // 0x18
    uint32_t unk1C = 16;
    uint32_t unk20 = 4;
    uint32_t reverbVoiceStage = 2;   // 0x24
    int32_t connectionModel = -1;    // 0x28
    uint8_t usesPeakMeter = 0;       // 0x2C
    float rearShares[4] = {};        // 0x30
    uint32_t max3dSounds = 0;        // 0x40
    int32_t loudSoundThreshold = -1; // 0x44
    int32_t unk48 = -1;
    AudioGetListener getListener = nullptr; // 0x4C
    void (*onOutOfMemory)() = nullptr;      // 0x50, called when the engine runs out of memory
    AudioDebugTextCallback drawWorldText = nullptr;      // 0x54, text in the world
    AudioDebugTextCallback drawLevelMeterText = nullptr; // 0x58, the level meters' text
    AudioDebugTextCallback printDebugText = nullptr;     // 0x5C, the Xbox constructor leaves it unset
    AudioDebugShapeCallback drawDebugShape = nullptr;    // 0x60
    AudioGetFrame getFrame = nullptr;                    // 0x64
    AudioToFloat loudnessToRadius = nullptr;             // 0x68
    AudioGetCueEffects getCueEffects = nullptr;          // 0x6C
    AudioGetListenerReverb getReverb = nullptr;          // 0x70
    AudioIsUnderwater isUnderwater;                 // 0x74, not set by the constructor
    AudioGetViewportMode getViewportMode = nullptr; // 0x78
    AudioAppendDebugText appendDebugText = nullptr; // 0x7C
    uint8_t cullsSounds = 1;                        // 0x80
    uint8_t usesCueDistances = 0;                   // 0x81
    float distanceScalar = 1.0f;                    // 0x84
    float metresPerUnit = 0.01f;                    // 0x88
    float unk8C = 250.0f;
    uint8_t usesAllListeners = 1;                             // 0x90
    uint8_t usesDoppler = 0;                                  // 0x91
    float dopplerScale = 1.0f;                                // 0x94
    uint8_t usesReverb = 1;                                   // 0x98
    uint8_t listenerReverbOnly = 1;                           // 0x99
    uint8_t loadsWavebanksOnDemand = 0;                       // 0x9A
    float wavebankUnloadDelay = 0.0f;                         // 0x9C
    uint32_t wavebankMemoryLimit = 0;                         // 0xA0
    uint8_t prefixesPrints = 0;                               // 0xA4
    AudioPrint printInfo = nullptr;                           // 0xA8, info
    AudioPrint printWarning = nullptr;                        // 0xAC, warnings
    AudioPrint printError = nullptr;                          // 0xB0, errors, and R1_Audio_Warning's
    uint32_t missingCue = 0;                                  // 0xB4
    uint32_t maxPreparesPerFrame = 0;                         // 0xB8
    float maxPrepareWait = 0.0f;                              // 0xBC
    float firstSpeakerAngle = 0.0f;                           // 0xC0
    float speakerAngles[4] = {45.0f, 135.0f, 225.0f, 315.0f}; // 0xC4
    uint8_t makesFilterChain = 0;                             // 0xD4
    AudioGetEntityFrame getEntityFrame = nullptr;             // 0xD8
    uint8_t zeroesCentre; // 0xDC, not set by the constructor
};

class AudioCategoryManager_c;
class AudioSystem_c;
class AudioWorkspaceManager_c;

extern AudioSystem_c* g_audioSystem;           // made by Audio_CreateManagers
extern AudioWorkspaceManager_c* g_audioWorkspaceManager;
extern AudioCategoryManager_c* g_audioCategoryManager;
extern float g_sfxVolume;    // the Sfx volume Settings_ApplyBrightnessAndVolumes last set
extern float g_speechVolume; // the Speech volume
extern float g_musicVolume;  // the Music volume

// Thin wrappers over the engine's objects.
void Audio_BeginOcclusionQueries(uint32_t workspace);                          // 0x8226F7A8
void* Audio_GetNextOcclusionQuery(uint32_t workspace);                                    // 0x82259C28, null once there's no more
void Audio_EndOcclusionQueries(uint32_t workspace);                                     // 0x821B8AB0
bool Audio_IsSystemInitialised();                                                         // 0x821B8A80
void Audio_TickSystem(float frameTime);                                          // 0x821B8A98
void Audio_AddListener(uint32_t viewport, int32_t owner, uint32_t workspace);    // 0x821BA000
void Audio_RemoveListener(uint32_t viewport, uint32_t workspace);       // 0x821BA250
void Audio_SetGlobalVariable(const char* name, float value);                       // 0x822740A0
void meTickPath(uint32_t* workspace, WorldAudioPath* node);                     // 0x8239FA98
struct GameWorld;
bool sceneSfxCreatePath(GameWorld* world, int32_t path, const char* name, bool loop); // 0x8239F8E8
void sceneSfxPlayOnPath(GameWorld* world, int32_t path, const uint32_t* cue);         // 0x82238ED0
void Audio_CreateManagers(const AudioManagerConfig* config);           // 0x82B48640
void Audio_LoadSystemData(void* data, const char* directory, AssetId id); // 0x82B486A0
void Audio_StopCue(void* handle, int32_t immediate);                   // 0x82B48A78
bool Audio_IsSameCue(uint32_t cue, uint32_t cue2); // 0x82B48C80, same soundbank and same name
uint32_t Audio_GetSoundWorkspace(void* handle);                             // 0x82B488E8, the sound's workspace
int32_t Audio_GetSoundCue(void* handle);                        // 0x82B48B80, a sound's cue or -1
// Plays the handle's cue again from the start in the same workspace; false when it has none or didn't start.
bool Audio_RestartSound(void** handle); // 0x82299FA8
void Audio_SetSoundPosition(void* handle, const float* position);       // 0x82205A78, moves its source
void Audio_SetSoundDirection(void* handle, const float* direction);                 // 0x8224ADE8, turns its source
bool Audio_CueExists(uint32_t cue);                                              // 0x82245920
int32_t AudioEmitter_IsHandlePlaying(void* handle);                             // 0x822261A0
float Audio_GetSoundSliderValue(void* handle, const char* name);                 // 0x82B48AF8
bool Audio_UnloadIdleWavebanks();                                                     // 0x82B48D48
void Audio_PauseWorkspaceSounds(uint32_t workspace, bool pause);        // 0x82B48708
AudioWorkspace_c* SceneSfx_LoadBank(uint32_t workspace);                // 0x82B486C8
void Audio_DestroyWorkspace(uint32_t workspace);                        // 0x82B486E8
void Audio_StopWorkspaceSounds(int32_t workspace, uint32_t immediate);  // 0x82B48748
void Audio_SuspendWorkspace(uint32_t workspace);               // 0x82B48788, holds its cues
void Audio_ResumeWorkspace(uint32_t workspace);             // 0x82B487A8, releases them
void Audio_ResetGlobalVariables();                                   // 0x82B48D10
void Audio_PauseSound(void* handle, bool pause);                        // 0x82B48988
bool Audio_IsSoundPaused(void* handle); // 0x82B48A08, true when paused
void Audio_FadeCategory(const char* category, float target, float duration);            // 0x82B48CB0, fades it
uint32_t Audio_DuckCategory(const char* category, float target, float duration); // 0x82B48CD0, adds a duck
void Audio_ReleaseDuck(uint32_t duck, float duration);                     // 0x82B48CF0, releases it
void Audio_EnableCompressor(bool enable);            // 0x82B48D98
void Audio_SetCompressor(float gain, float threshold, float ratio, float attack, float release,
                                                    float window);            // 0x82B48DA8
void Audio_SetBitQuantiser(float a, float b); // 0x82B48D78
void Audio_EnableBitQuantiser(bool enable);   // 0x82B48D88
bool Audio_IsWorkspacePaused(uint32_t workspace);                             // 0x82B48728
float Audio_LinearToDecibelsThunk(float volume);                              // 0x82B48CA0
// Gives the entity and index the sound source of the handle's sound follows.
void Audio_GetSoundEntity(void* handle, Entity** entity,
                                                                  int32_t* index); // 0x82B48908
// Has the sound source follow the entity.
void Audio_AttachSoundToEntity(void* handle, Entity* entity, int32_t index,
                                                                  uint32_t workspace); // 0x82B48BA0
void Audio_StopEntitySounds(const Entity* entity);                      // 0x82B48C48
void AudioWorkspaceManager_StopEntitySounds(AudioWorkspaceManager_c* manager, const Entity* entity); // 0x82B4F950
