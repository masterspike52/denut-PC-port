#pragma once

#include <cstdint>

#include "game/audio_main.h"

// XACT, XAudio and X3DAudio, the Xbox's sound libraries: what the game calls of them, not decompiled code.

class IXACTCue;
class IXACTEngine;
class IXAudioSubmixVoice;
class XAudioEffectAllocator;
struct X3DAudioDspSettings;
struct X3DAudioEmitter;
struct X3DAudioListener;
struct XAudioEffectCreateInfo;
struct XAudioSubmixVoiceInit;
struct XAudioVoiceEffectChain;
struct XAudioVoiceOutput;
struct XAudioVoiceOutputVolume;
union XAudioEffectParam;

// XACT's wave bank, in the Xbox IXACTWaveBank slot order; AudioWavebank_c::xactWavebank.
class IXACTWaveBank
{
public:
    virtual int32_t Destroy() = 0;
    virtual void GetNumWaves() = 0;
    virtual void GetWaveIndex() = 0;
    virtual void GetWaveProperties() = 0;
    virtual void Prepare() = 0;
    virtual void Play() = 0;
    virtual void Stop() = 0;
    virtual int32_t GetState(uint32_t* state) = 0;
};

// XACT's sound bank, in the Xbox IXACTSoundBank slot order; AudioSoundbank_c::xactSoundbank.
class IXACTSoundBank
{
public:
    virtual uint16_t GetCueIndex(const char* name) = 0;
    virtual void GetNumCues() = 0;
    virtual void GetCueProperties() = 0;
    virtual int32_t Prepare(uint16_t cue, uint32_t flags, int32_t timeOffset, IXACTCue** out) = 0;
    virtual void Play() = 0;
    virtual int32_t Stop(uint16_t cue, uint32_t flags) = 0;
    virtual int32_t Destroy() = 0;
    virtual int32_t GetState(uint32_t* state) = 0;
};

// XACT_WAVEBANK_STREAMING_PARAMETERS.
struct XactStreamingParams
{
    void* file;
    uint32_t offset;
    uint32_t flags;
    uint16_t packetSize;
};

// XACT_TRACK_PROPERTIES and XACT_CUE_INSTANCE_PROPERTIES; XACT allocates the latter with XMemAlloc.
struct XactTrackProperties
{
    uint32_t duration; // in milliseconds
    uint16_t numVariations;
    uint8_t numChannels;
    uint16_t waveVariation;
    uint8_t loopCount;
};
struct XactCueInstanceProperties
{
    uint32_t allocAttributes;
    char friendlyName[0xFF];
    int32_t interactive;
    uint16_t iaVariableIndex;
    uint16_t numVariations;
    uint8_t maxInstances;
    uint8_t currentInstances;
    uint16_t variationIndex; // 0xFFFF: the interactive variation that stops the cue
    uint8_t weight;
    float iaVariableMin;
    float iaVariableMax;
    int32_t linger;
    uint16_t category;
    uint8_t priority;
    int16_t pitch;
    float volume;
    uint16_t numTracks;
    XactTrackProperties tracks[1];
};

// XACT's cue, in the Xbox IXACTCue slot order.
class IXACTCue
{
public:
    virtual int32_t Play() = 0;
    virtual int32_t Stop(uint32_t flags) = 0;
    virtual int32_t GetState(uint32_t* state) = 0; // bit 6: paused
    virtual int32_t Destroy() = 0;
    virtual void vf4() = 0;
    virtual void vf5() = 0;
    virtual void vf6() = 0;
    virtual void vf7() = 0;
    virtual void vf8() = 0;
    virtual uint16_t GetVariableIndex(const char* name) = 0; // 0xFFFF when unknown
    virtual int32_t SetVariable(uint16_t index, float value) = 0;
    virtual int32_t GetVariable(uint16_t index, float* value) = 0;
    virtual int32_t Pause(bool pause) = 0;
    virtual int32_t GetProperties(XactCueInstanceProperties** properties) = 0;
    virtual int32_t SetOutputVoices(const XAudioVoiceOutput* output) = 0;
};

// XACT_NOTIFICATION. The Xbox packs it into 29 bytes, the wave bank sharing +9 with the cue fields.
struct XactNotification
{
    uint8_t type;
    int32_t timeStamp;
    void* context;
    IXACTWaveBank* waveBank;
    uint16_t cueIndex;
    IXACTSoundBank* soundBank;
    IXACTCue* cue;
    uint32_t marker; // a marker notification's value, at +19 on the Xbox
};

// XACT_NOTIFICATION_DESCRIPTION, packed on the Xbox.
struct XactNotificationDesc
{
    uint8_t type;
    uint8_t flags;
    IXACTSoundBank* soundBank;
    IXACTWaveBank* waveBank;
    IXACTCue* cue;
    void* wave;
    uint16_t cueIndex;
    void* context;
};

// XACT_RUNTIME_PARAMETERS, the part the game fills.
struct XactRuntimeParams
{
    uint32_t lookAheadTime;
    void* globalSettingsBuffer;
    uint32_t globalSettingsBufferSize;
    uint32_t globalSettingsFlags;
    uint32_t globalSettingsAllocAttributes;
    XactReadFile readFileCallback;
    XactGetOverlappedResult getOverlappedResultCallback;
    void (*notificationCallback)(const XactNotification* notification);
};

// The OVERLAPPED XACT hands its read callback; internalHigh is the bytes read, -1 while pending.
struct XactOverlapped
{
    uintptr_t internal;
    uintptr_t internalHigh;
    uint32_t offset;
    uint32_t offsetHigh;
    void* event;
};

// XACT's engine, in the Xbox IXACTEngine slot order; AudioSystem_c::xactEngine.
class IXACTEngine
{
public:
    virtual uint32_t AddRef() = 0;
    virtual uint32_t Release() = 0;
    virtual int32_t GetFinalMixFormat(void* format) = 0;
    virtual int32_t Initialize(const XactRuntimeParams* params) = 0;
    virtual int32_t ShutDown() = 0;
    virtual int32_t DoWork() = 0;
    virtual int32_t CreateSoundBank(const void* buffer, uint32_t size, uint32_t flags, uint32_t allocAttributes,
                                    IXACTSoundBank** soundBank) = 0;
    virtual int32_t CreateInMemoryWaveBank(const void* buffer, uint32_t size, uint32_t flags,
                                           uint32_t allocAttributes, IXACTWaveBank** waveBank) = 0;
    virtual int32_t CreateStreamingWaveBank(const XactStreamingParams* params, IXACTWaveBank** waveBank) = 0;
    virtual void PrepareWave() = 0;
    virtual void PrepareInMemoryWave() = 0;
    virtual void PrepareStreamingWave() = 0;
    virtual int32_t RegisterNotification(const XactNotificationDesc* desc) = 0;
    virtual int32_t UnRegisterNotification(const XactNotificationDesc* desc) = 0;
    virtual uint16_t GetCategory(const char* name) = 0;
    virtual int32_t Stop(uint16_t category, uint32_t flags) = 0;
    virtual int32_t SetVolume(uint16_t category, float volume) = 0;
    virtual int32_t Pause(uint16_t category, bool pause) = 0;
    virtual uint16_t GetGlobalVariableIndex(const char* name) = 0;
    virtual int32_t SetGlobalVariable(uint16_t index, float value) = 0;
    virtual int32_t GetGlobalVariable(uint16_t index, float* value) = 0;
};
int32_t XACTCreateEngine(uint32_t flags, IXACTEngine** engine); // 0x826D9218

// XAudio's queries, which the voice stats print.
struct XAudioDriverPerformance
{
    uint64_t ticksMin;
    uint64_t ticksAverage;
    uint64_t ticksMax;
    uint64_t ticks;
    uint64_t ticksPerSecond;
    uint64_t framesProcessed;
};
struct XAudioVoiceCounts
{
    int32_t total;
    int32_t submix;
    int32_t source;
    int32_t pcm;
    int32_t xma;
    int32_t xmaSamplesReady;
    int32_t xmaSamplesUsed;
};
void XAudioQueryDriverPerformance(XAudioDriverPerformance* out); // 0x8264DC68
void XAudioGetVoiceCounts(XAudioVoiceCounts* out);                // 0x8264BF30
int32_t XAudioGetSpeakerConfig(uint32_t* config);                      // 0x82D0313C

// XAudio's effect registration: the bytes 1, 0, 0, 1, then the table XAudio writes the ids to.
struct XAudioEffectTableEntry
{
    uint8_t effectId;
    int32_t (*getSize)(void* unk, uint32_t* size);
    int32_t (*create)(const XAudioEffectCreateInfo* info, XAudioEffectAllocator* allocator, void** effect);
};
struct XAudioEffectRegistration
{
    uint8_t unk00[4] = {1, 0, 0, 1};
    void* table;
};
int32_t XAudioRegisterEffect(XAudioEffectRegistration* registration); // 0x8264BE00, registers
int32_t XAudioUnregisterEffect(XAudioEffectRegistration* registration); // 0x8264BE98, unregisters

// XAudioInitialize's parameters and XAudioGetMasteringVoice; the game's effect table names XAudio's built-in
// effects 0 to 3 by their callbacks.
struct XAudioEffectTable
{
    uint8_t count;
    const XAudioEffectTableEntry* entries;
};
struct XAudioMasteringVoiceInit
{
    const XAudioVoiceEffectChain* effectChain;
    uint32_t unk04;
    uint32_t unk08;
};
struct XAudioEngineInit
{
    uint8_t unk00;
    uint8_t unk01;
    uint8_t unk02;
    uint8_t unk03;
    const XAudioEffectTable* effects;
    const XAudioMasteringVoiceInit* masteringVoice;
};
int32_t XAudioInitialize(const XAudioEngineInit* init);    // 0x8264BBF0, XAudioInitialize
void XAudioShutDown();                                     // 0x8264BD00
int32_t XAudioGetMasteringVoice(IXAudioSubmixVoice** voice);        // 0x8264BD80, XAudioGetMasteringVoice
int32_t SourceEffect_GetSize(void* unk, uint32_t* size);             // 0x82274A18, effect 0
int32_t SourceEffect_Create(const XAudioEffectCreateInfo* info, XAudioEffectAllocator* allocator,
                         void** effect);                         // 0x821B7E50, effect 0
int32_t OutputMatrixEffect_GetSize(void* unk, uint32_t* size);        // 0x822615C0, effect 1
int32_t OutputMatrixEffect_Create(const XAudioEffectCreateInfo* info, XAudioEffectAllocator* allocator,
                              void** effect);                    // 0x821D1CF0, effect 1
int32_t DriverEffect_GetSize(void* unk, uint32_t* size);        // 0x8264F998, effect 2
int32_t DriverEffect_Create(const XAudioEffectCreateInfo* info, XAudioEffectAllocator* allocator,
                             void** effect);                     // 0x8264F9A8, effect 2
int32_t ReverbEffect_GetSize(void* unk, uint32_t* size);        // 0x8264FD28, effect 3
int32_t ReverbEffect_Create(const XAudioEffectCreateInfo* info, XAudioEffectAllocator* allocator,
                            void** effect);                      // 0x8264FD40, effect 3

// The samples XAudio hands an effect: 256 frames a channel, channel after channel.
struct XAudioEffectBuffer
{
    uint8_t unk00;
    uint8_t channelCount;
    uint8_t unk02[6];
    float* samples;
};
int32_t XAudioEffect_GetFrameBuffer(void* context, XAudioEffectBuffer* buffer); // 0x8264E7B0

// XAudio's locked voice calls (XAudioLock around the voice's vtable slot).
int32_t GlobalLock_Control(uint32_t operation); // 0x82201CE0, XAudio's lock: 0x10001 takes it, 0x10003 drops it
int32_t AudioDSP_GetEffectState(IXAudioSubmixVoice* voice, uint32_t effect, uint8_t* enabled); // 0x82234910
int32_t AudioDSP_SetEffectState(IXAudioSubmixVoice* voice, uint32_t effect, bool enable);      // 0x821C2C80
int32_t AudioDSP_GetEffectParam(IXAudioSubmixVoice* voice, uint32_t effect, uint32_t param, uint32_t type,
                           XAudioEffectParam* value); // 0x821F3CD0
int32_t AudioDSP_SetEffectParam(IXAudioSubmixVoice* voice, uint32_t effect, uint32_t param, uint32_t type,
                           const XAudioEffectParam* value); // 0x821F3D40
int32_t XAudioVoice_Release(IXAudioSubmixVoice* voice);    // 0x821DFD90
int32_t XAudioVoice_SetOutputVolume(IXAudioSubmixVoice* voice, const XAudioVoiceOutputVolume* volume); // 0x82224038
int32_t XAudioCreateSubmixVoice(const XAudioSubmixVoiceInit* init, IXAudioSubmixVoice** voice);    // 0x821D1AE0
int32_t XAudioVoice_GetState(IXAudioSubmixVoice* voice, uint8_t* state);                        // 0x821D5590
int32_t XAudioSourceVoice_SetVolume(void* voice, float volume); // 0x82231668, a movie's voice

void X3DAudio_Calculate(const void* instance, const X3DAudioListener* listener, const X3DAudioEmitter* emitter,
                        uint32_t flags, X3DAudioDspSettings* settings);                // 0x82203550
int32_t X3DAudio_Initialize(uint32_t speakerMask, float speedOfSound, void* instance); // 0x826D9028
