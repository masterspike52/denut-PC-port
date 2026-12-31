#pragma once

#include <cstdint>
#include <deque>
#include <list>
#include <set>
#include <string>
#include <vector>

#include "game/audio_main.h"

class AssetFileReader;
struct Entity;
struct IoResult;
class MultiplayerObject;
struct NetVoiceRoute; // 0x826B1A58

extern int32_t g_audioReady;    // set once Music_Init has the audio managers up; Audio_Update waits for it
extern float g_compressorGain;  // compressor argument; nothing writes it
extern float g_compressorThreshold;      // -6.0; world_passes.cpp puts it in a pixel constant too
extern float g_compressorRatio; // 0.661
extern void* g_underwaterSound; // the "underwater" cue while it plays
extern bool g_isUnderwater;     // whether the underwater state is on; true at boot
extern int32_t g_listenerWaterStates[2][2]; // per listener: {recheck the water, under it}; Audio_Update sets {1, 0}

// The XDK's XHV voice engine; only the slots the game calls are declared.
class XhvVoiceEngine
{
public:
    virtual void AddRef() = 0;
    virtual void Release() = 0;
    virtual void vf2() = 0;
    virtual int32_t StartLocalProcessingModes(uint32_t user, const void* const* modes, uint32_t count) = 0; // StartLocalProcessingModes
    virtual void StopLocalProcessingModes() = 0;
    virtual int32_t StartRemoteProcessingModes(uint64_t xuid, const void* const* modes, uint32_t count) = 0; // StartRemoteProcessingModes
    virtual void StopRemoteProcessingModes() = 0;
    virtual void vf7() = 0;
    virtual int32_t RegisterLocalTalker(uint32_t user) = 0; // RegisterLocalTalker
    virtual int32_t UnregisterLocalTalker(uint32_t user) = 0; // UnregisterLocalTalker
    virtual int32_t RegisterRemoteTalker(uint64_t xuid, void* microphone, void* headset, void* speaker) = 0; // RegisterRemoteTalker
    virtual int32_t UnregisterRemoteTalker(uint64_t xuid) = 0; // UnregisterRemoteTalker
    virtual void GetRemoteTalkers() = 0;
    virtual int32_t IsHeadsetPresent(uint32_t user) = 0; // IsHeadsetPresent
    virtual int32_t IsLocalTalking(uint32_t user) = 0; // IsLocalTalking
    virtual void IsRemoteTalking() = 0;
    virtual void vf16() = 0;
    virtual void vf17() = 0;
    virtual void vf18() = 0;
    virtual int32_t GetLocalChatData(uint32_t user, uint8_t* data, uint32_t* size, uint32_t* packets) = 0; // GetLocalChatData
    virtual int32_t SetPlaybackPriority(uint64_t xuid, uint32_t user, int32_t priority) = 0; // SetPlaybackPriority
    virtual int32_t SubmitIncomingChatData(uint64_t xuid, const uint8_t* data, uint32_t* size) = 0; // SubmitIncomingChatData
};
extern const void* const kVoiceChatMode; // XHV_VOICECHAT_MODE, the XHV library's processing mode

// A 10-byte voice packet in a talker's queue, 40 bytes on the Xbox with vtable 0x821639B4.
struct VoicePacket // 0x826B7C98
{
    NetVoiceRoute* route = nullptr; // 0x08, the route it came through
    uint64_t expiryTime = 0;        // 0x10, SystemClock milliseconds after which it's stale
    uint8_t payload[10] = {};       // 0x18, the packet
};
// Makes the packet, stale after half a second when soon is set, else after two.
void VoicePacket_Init(VoicePacket* packet, NetVoiceRoute* route, const uint8_t* data,
                                 bool soon); // 0x826B7C98

struct VoiceChat; // 0x8226C170

// An entry of the voice list, vtable 0x82166358: AsLocal gives it as a local talker and AsRemote as a remote one, null
// when it isn't one. The local talker's fields past 0x58 are kept here so both are reached through the base.
class VoiceTalker
{
public:
    VoiceTalker(VoiceChat* voice, MultiplayerObject* player); // 0x826B6FA8
    virtual ~VoiceTalker(); // 0x826B70A8, the deleting destructor
    virtual VoiceTalker* AsLocal() = 0;
    virtual VoiceTalker* AsRemote() = 0;
    virtual bool IsLocal() = 0; // set for a local talker
    virtual std::string ToDebugString(bool html) = 0;
    virtual void TransferPackets() = 0; // moves its voice between the engine and the queue
    virtual void Register() = 0; // registers it with the engine
    virtual void Unregister() = 0; // unregisters it

    uint8_t unk04[4];
    std::deque<VoicePacket> queuedPackets; // 0x08, a local talker's packets to send, a remote one's to play
    std::list<MultiplayerObject*> netObjects; // 0x28, net objects of the talker's player; mute messages go to the first
    VoiceChat* voiceChat; // 0x44, the voice list it's on
    uint64_t talkerXuid; // 0x48, the talker's XUID
    uint8_t isRegistered = 0; // 0x50, set while registered with the engine; a talker without it isn't counted
    uint8_t unk51[7];
    union
    {
        uint64_t lastTalkTime = 0; // 0x58, a remote talker's: SystemClock milliseconds that 0x8268E308 measures from
        uint32_t userIndex;        // 0x58, a local talker's: its user index
    };
    std::set<uint64_t> mutedXuids;   // 0x5C, a local talker's: XUIDs of the remote talkers it muted
    std::set<uint64_t> mutedByXuids; // 0x7C, a local talker's: XUIDs of the remote talkers that muted it
};

// A talker on this console, vtable 0x82166318, 160 bytes on the Xbox.
class LocalVoiceTalker : public VoiceTalker
{
public:
    LocalVoiceTalker(VoiceChat* voice, MultiplayerObject* player);
    ~LocalVoiceTalker() override; // 0x826B82E0; 0x826B7F48 is its deleting form
    VoiceTalker* AsLocal() override; // 0x824E3AD0, shared: returns this
    VoiceTalker* AsRemote() override; // 0x826B9BC8, shared: returns null
    bool IsLocal() override;         // 0x826B9BD0, shared: returns true
    std::string ToDebugString(bool html) override; // 0x826B7490
    void TransferPackets() override; // 0x826B7638
    void Register() override; // 0x826B72B0
    void Unregister() override; // 0x826B73E0
};

// A talker on another console, vtable 0x82166338, 96 bytes on the Xbox.
class RemoteVoiceTalker : public VoiceTalker
{
public:
    RemoteVoiceTalker(VoiceChat* voice, MultiplayerObject* player);
    ~RemoteVoiceTalker() override; // 0x826B8220; 0x826B8288 is its deleting form
    VoiceTalker* AsLocal() override;
    VoiceTalker* AsRemote() override;
    bool IsLocal() override;
    std::string ToDebugString(bool html) override; // 0x826B7530
    void TransferPackets() override; // 0x826B77F8
    void Register() override; // 0x826B7340
    void Unregister() override; // 0x826B7438
};

// vtable 0x821644C8, a function-local static. On the Xbox, Music_Init puts the XHV voice engine in engine.
struct VoiceChat
{
    // 0x8268DB00 is its destructor.
    // 0x8268DAA8 is the deleting form.
    XhvVoiceEngine* engine = nullptr; // 0x04, the voice engine; the port never creates it
    void* workerThread = nullptr;     // 0x08, the engine's worker thread
    std::list<VoiceTalker*> talkers;  // 0x0C
};

// Steps the voice list: sets the routing again after a profile change, then transfers each registered talker's packets.
void VoiceChat_Step(VoiceChat* voice); // 0x8268E1B0
// Adds the player's net object to the talker with its XUID, making one when there's none.
void VoiceChat_AddPlayer(VoiceChat* voice, MultiplayerObject* player); // 0x8268DB68
// Drops the player's net object from the talker with its XUID, and the talker once it holds none.
void VoiceChat_RemovePlayer(VoiceChat* voice, MultiplayerObject* player); // 0x8268DDE0
void VoiceTalker_AddNetObject(VoiceTalker* talker, MultiplayerObject* player); // 0x826B7120
void VoiceTalker_RemoveNetObject(VoiceTalker* talker, MultiplayerObject* player); // 0x826B71A8
void VoiceTalker_DropStalePackets(VoiceTalker* talker); // 0x826B7A00, drops the stale packets at the front

void Audio_Update(); // 0x821BA060
void Music_Init();   // 0x82299C78
void* Audio_PlayCueHash(const uint32_t* cue, uint32_t workspace, float volume); // 0x82299E88
void* audioMainPlayHashPosDir(const uint32_t* cue, const float* position, const float* direction,
                              uint32_t workspace, float volume); // 0x82299F18
void* Audio_PrepareCueOnEntity(uint32_t cue, Entity* entity, int32_t index,
                                                 uint32_t workspace); // 0x822617A8
void* audioMainPlayHashAvatar(const uint32_t* cue, Entity* entity, int32_t index, float volume,
                              uint32_t workspace); // 0x82261718
VoiceChat* VoiceChat_GetInstance();                                      // 0x8226C170
// The voice list's talker with the player's XUID, or null.
VoiceTalker* VoiceChat_FindTalker(VoiceChat* voice, MultiplayerObject* player); // 0x8268E0A8
bool VoiceChat_IsLocalUserTalking(VoiceChat* voice, uint32_t user);                    // 0x8268E298
// Whether the remote talker with the key's XUID talked in the last 350 milliseconds.
bool VoiceChat_IsRemoteUserTalking(VoiceChat* voice, const uint64_t* xuid); // 0x8268E308
// Whether the player muted any local talker: its mutedByXuids has their remote talker's XUID.
bool VoiceChat_HasPlayerMutedLocalUser(VoiceChat* voice, MultiplayerObject* player); // 0x8268E788
bool VoiceTalker_IsMutedBy(const VoiceTalker* local, const VoiceTalker* remote); // 0x826B7ED8
// Sets each local talker's routing to each remote one: heard unless either muted the other, they share no party
// or a local profile lacks the communications privilege. Tells the remote talker's machine of a mute change.
void VoiceChat_UpdateRouting(VoiceChat* voice); // 0x8268E510
void VoiceTalker_SetMuted(VoiceTalker* local, VoiceTalker* remote, bool muted); // 0x826B7FA0
// Whether any of the local talker's net objects shares a party with one of the remote talker's.
bool VoiceTalker_SharesPartyWith(const VoiceTalker* local, const VoiceTalker* remote); // 0x826B7D18
bool VoiceTalker_IsInPartyOf(const VoiceTalker* remote, MultiplayerObject* object);     // 0x826B7DE8
// Adds or drops the XUID among those that muted the local talker, setting the routing again on a change.
void VoiceTalker_SetMutedBy(VoiceTalker* local, bool mute, const uint64_t* xuid); // 0x826B8358
// Takes the local talker's queued packets, 10 bytes each, emptying the queue; false when there are none.
bool VoiceTalker_TakeQueuedPackets(VoiceTalker* local, std::vector<uint8_t>* bytes,
                                          uint32_t* count); // 0x826B7B50
// Sends the local player's queued voice through the route, from the player's machine.
void VoiceChat_SendQueuedVoice(VoiceChat* voice, NetVoiceRoute* route,
                                   MultiplayerObject* player); // 0x8268E430

// Music_Init's callbacks for the audio engine.
float Audio_LoudnessToRadius(uint32_t value);                                              // 0x8229A0C0
void Audio_GetReverbAt(const float* position, uint32_t workspace, int32_t* reverb,
                                  float* reverbLevel);                                  // 0x8229A0D8
int32_t Audio_GetViewportMode();                                                 // 0x8229A2A8
bool Audio_IsPointUnderwater(const float* position);                               // 0x8229A2E8
void Audio_GetViewportListener(uint32_t viewport, float* position, float* velocity, float* forward, float* up,
                             int32_t* reverb, float* reverbLevel);                      // 0x8229A3F0
void Audio_GetEntitySoundFrame(Entity* entity, int32_t index, float* position, float* velocity, float* front,
                                  float* up);                                           // 0x8229A920
void Audio_OpenFile(const char* name, AudioFileOpened onOpened, void* userData,
                                  bool isStreamed);                                            // 0x8229AA98
void Audio_OnFileOpened(IoResult* result, void* userData);                     // 0x8229AB70
uint32_t meFileReadNow(AssetFileReader* reader, uint32_t offset, uint32_t size, void* buffer, AudioFileRead onRead,
                       void* userData);                                                 // 0x8229ABC8
uint32_t Audio_QueueFileRead(AssetFileReader* reader, uint32_t offset, uint32_t size, void* buffer,
                              void* context);                          // 0x82265C38
void meFileWasReadAsync(IoResult* result, void* userData);             // 0x8229ACA8
void Audio_CloseFile(AssetFileReader* reader);            // 0x8229AD50
void Audio_GetFrameInfo(AudioFrameInfo* out);                // 0x8229AEF8
void Vector3_Normalize(const float* in, float* out); // 0x829FBAB0
