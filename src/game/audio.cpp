#include "game/audio.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>

#include "core/allocator.h"
#include "core/asset_id.h"
#include "core/frame_timer.h"
#include "core/io/asset_database.h"
#include "core/io/asset_loader.h"
#include "core/io/async_file_system.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/io/io_command.h"
#include "core/math.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "core/system_clock.h"
#include "core/vector_constants.h"
#include "game/audio_main.h"
#include "game/camera.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/frontend.h"
#include "game/game_main.h"
#include "game/game_mode.h"
#include "game/level_script.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/net_message.h"
#include "game/profiles.h"
#include "game/r1_audio.h"

int32_t g_audioReady;   // 0x82E18254
float g_compressorGain; // 0x82E18250
float flt_82D9CF8C = -6.0f;
float g_compressorRatio = 0.661f;    // 0x82D9D3D4
void* g_underwaterSound;             // 0x82E18258
bool g_isUnderwater = true;          // 0x82D8A701
int32_t g_listenerWaterStates[2][2]; // 0x82DE97B0

namespace
{
constexpr int kAudioViewportCount = 2;
constexpr uint32_t kCameraUnderwaterFlags = 0xA0;
constexpr int32_t kUnderwaterReverb = 24;
constexpr float kUnderwaterDepth = 1.5f;
constexpr float kEmbeddedListenerOffset = -2.0f; // 0x821029EC
constexpr Vec4 kForward{kVecNegUnitZ.x, kVecNegUnitZ.y, kVecNegUnitZ.z, kVecNegUnitZ.w}; // v68
constexpr Vec4 kUp{kVecNegUnitY.x, kVecNegUnitY.y, kVecNegUnitY.z, kVecNegUnitY.w};      // v69

// 12 bytes on the Xbox; never freed.
struct AudioOpenContext
{
    AudioFileOpened onOpened;
    void* userData;
    AssetFileReader* reader;
};

// 16 bytes on the Xbox, from the file allocator.
struct AudioReadContext
{
    AudioFileRead onRead;
    void* userData;
    AssetFileReader* reader;
    uint32_t size;
};

GameWorld* CurrentLevel()
{
    return g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
}

uint32_t CameraCount()
{
    uint32_t count = 0;
    for (Camera* camera : g_viewportCameras)
    {
        if (camera)
            ++count;
    }
    return count;
}

// Inlined into the listener callbacks: the level water's height over a point, when there is water to ask.
bool LevelWaterHeight(GameWorld* level, const Vec4& point, float* height)
{
    if (level->isTearingDown || g_pendingUnloads + g_pendingLoads)
        return false;
    return level->water && Common_util_8221D328(level->water, &point.x, height, nullptr, 0);
}

float ReverbLevel(const GameWorld* level, int32_t reverb)
{
    return level->reverbLevels ? level->reverbLevels[reverb] : 0.0f;
}

Vec4 LoadVector3(const float* v)
{
    return Vec4{v[0], v[1], v[2], 0.0f};
}
} // namespace

// 0x82299C78
void Music_Init()
{
    AudioManagerConfig config;
    config.openFile = Music_Init_callback_8229AA98;
    config.readFile = meFileReadNow;
    config.closeFile = Music_Init_callback_8229AD50;
    config.unk0C = 0;
    config.streamingPacketSize = 64;
    config.unk1C = 2;
    config.connectionModel = 0;
    config.usesPeakMeter = 0;
    config.loudSoundThreshold = -1;
    config.getListener = UsesStr_player_embedded;
    config.getFrame = Music_Init_callback_8229AEF8;
    config.loudnessToRadius = Music_Init_callback;
    config.getReverb = Music_Init_callback_8229A0D8;
    config.isUnderwater = Music_Init_callback_8229A2E8;
    config.getViewportMode = Music_Init_callback_8229A2A8;
    config.cullsSounds = 1;
    config.usesCueDistances = 1;
    config.usesAllListeners = 1;
    config.usesDoppler = 1;
    config.dopplerScale = 0.075f;
    config.usesReverb = 1;
    config.listenerReverbOnly = 1;
    config.loadsWavebanksOnDemand = 1;
    config.wavebankUnloadDelay = 0.0f;
    config.wavebankMemoryLimit = 0x8000000; // 0x1000000 on the Xbox, which had it unload sounds and read them again
    config.maxPreparesPerFrame = 20;
    config.maxPrepareWait = 0.25f;
    config.makesFilterChain = 1;
    config.getEntityFrame = Music_Init_callback_8229A920;
    config.zeroesCentre = 0;
    Audio_CreateManagers(&config);

    // Skipped: the Xbox creates the XHV voice-chat engine here (0x82C53458, 30 remote and 4 local talkers).
    // Common_util_8226C170's engine stays null, as it does on the Xbox when the create fails.

    AssetId id = g_audioSettings->audioAsset;
    if (void* data = Asset_Get(&id, 0))
    {
        Music_Init_helper(data, nullptr, id);
        Asset_Release(data);
    }

    R1_Audio_AudioDSPManager_c_SetCompressor_thunk(g_compressorGain, flt_82D9CF8C, g_compressorRatio, 0.001f, 0.5f, 0.02f);
    R1_Audio_AudioDSPManager_c_EnableCompressor_thunk(true);
    g_audioReady = 1;
}

// 0x821BA060
void Audio_Update()
{
    if (!g_audioReady)
        return;

    for (auto& pair : g_listenerWaterStates)
    {
        pair[0] = 1;
        pair[1] = 0;
    }

    if (!AudioSystem_Vf5())
        return;

    GameWorld* const level = CurrentLevel();
    const uint32_t workspace = level ? level->audioWorkspace : 0;

    // Outside split screen, a viewport camera with either of the 0xA0 flags turns the "underwater" mix on.
    bool underwater = false;
    uint32_t viewport = 0;
    for (; viewport < CameraCount(); ++viewport)
    {
        if (workspace)
            Audio_Update_helper(viewport, 0, workspace);
        if (!CameraSystem_IsSplitScreen() && g_viewportCameras[viewport] &&
            (g_viewportCameras[viewport]->flags & kCameraUnderwaterFlags))
            underwater = true;
    }
    for (; viewport < kAudioViewportCount; ++viewport)
        Audio_Update_helper_821BA250(viewport, workspace);

    if (underwater != g_isUnderwater)
    {
        if (underwater)
        {
            Common_util_822740A0("underwater", 0.0f);
            uint32_t cue = g_audioSettings->underwaterCue;
            if (cue)
            {
                void* const handle = Audio_PlayCueHash(&cue, level->audioWorkspace, 1.0f);
                Common_util_822617F0(nullptr, &cue, nullptr, nullptr, level->audioWorkspace, false, nullptr, 1.0f);
                g_underwaterSound = handle;
            }
        }
        else
        {
            Common_util_822740A0("underwater", 1.0f);
            LevelScript_ReleaseHandle(g_underwaterSound);
            Audio_StopCue(g_underwaterSound, 0);
        }
        g_isUnderwater = underwater;
    }

    AudioSystem_Vf4(g_frameTime);
}

// 0x82299E88. The Xbox prints a debug message when the prepare or the play fails.
void* Audio_PlayCueHash(const uint32_t* cue, uint32_t workspace, float volume)
{
    void* handle = audioPrepare2d(*cue, workspace);
    if (!handle)
        return nullptr;
    Common_util_821ED008(handle, volume);
    return audioCuePlayPrepared(handle);
}

// 0x82299F18. Plays a cue at a position, turned to the direction when there is one. The Xbox prints a debug
// message when the cue doesn't exist.
void* audioMainPlayHashPosDir(const uint32_t* cue, const float* position, const float* direction,
                              uint32_t workspace, float volume)
{
    void* const handle = R1_Audio_audioCuePrepareDispatcher_wrapper_82B48810(*cue, position, workspace);
    if (!handle)
        return nullptr;
    Common_util_821ED008(handle, volume);
    if (direction)
        Common_util_8224ADE8(handle, direction);
    return audioCuePlayPrepared(handle);
}

// 0x822617A8. Prepares a cue on one of the entity's sound points.
void* R1_Audio_audioCuePrepareDispatcher_wrapper(uint32_t cue, Entity* entity, int32_t index, uint32_t workspace)
{
    return R1_Audio_audioCuePrepareDispatcher(cue, nullptr, entity, index, -1, nullptr, 8, workspace, 0.0f, 8);
}

// 0x82261718. Plays a cue on one of the entity's sound points. The Xbox prints a debug message when the cue
// doesn't exist.
void* audioMainPlayHashAvatar(const uint32_t* cue, Entity* entity, int32_t index, float volume, uint32_t workspace)
{
    void* const handle = R1_Audio_audioCuePrepareDispatcher_wrapper(*cue, entity, index, workspace);
    if (!handle)
        return nullptr;
    Common_util_821ED008(handle, volume);
    return audioCuePlayPrepared(handle);
}

// 0x8226C170. A function-local static; the Xbox registers its destructor with atexit.
VoiceChat* Common_util_8226C170()
{
    // Stands in for the Xbox's voice engine: it takes no talkers, and nobody has a headset or speaks.
    class SilentVoiceEngine : public XhvVoiceEngine
    {
        void vf0() override {}
        void vf1() override {}
        void vf2() override {}
        int32_t vf3(uint32_t, const void* const*, uint32_t) override { return kNone; }
        void vf4() override {}
        int32_t vf5(uint64_t, const void* const*, uint32_t) override { return kNone; }
        void vf6() override {}
        void vf7() override {}
        int32_t vf8(uint32_t) override { return kNone; }
        int32_t vf9(uint32_t) override { return kNone; }
        int32_t vf10(uint64_t, void*, void*, void*) override { return kNone; }
        int32_t vf11(uint64_t) override { return kNone; }
        void vf12() override {}
        int32_t vf13(uint32_t) override { return 0; }
        int32_t vf14(uint32_t) override { return 0; }
        void vf15() override {}
        void vf16() override {}
        void vf17() override {}
        void vf18() override {}
        int32_t vf19(uint32_t, uint8_t*, uint32_t*, uint32_t*) override { return kNone; }
        int32_t vf20(uint64_t, uint32_t, int32_t) override { return kNone; }
        int32_t vf21(uint64_t, const uint8_t*, uint32_t*) override { return kNone; }

        enum : int32_t
        {
            kNone = -1 // any result but 0 is a failure
        };
    };
    static SilentVoiceEngine silent;
    static VoiceChat instance{.engine = &silent};
    return &instance;
}

const void* const kVoiceChatMode = nullptr; // 0x820D6CB4

// 0x826B6FA8
VoiceTalker::VoiceTalker(VoiceChat* voice, MultiplayerObject* player)
    : voiceChat(voice), talkerXuid(Common_util_826933A0(player))
{
}

// 0x826B70A8, the deleting form
VoiceTalker::~VoiceTalker() = default;

LocalVoiceTalker::LocalVoiceTalker(VoiceChat* voice, MultiplayerObject* player) : VoiceTalker(voice, player)
{
    userIndex = MultiplayerPrompts_util_helper_82692D20(player);
}

// 0x826B82E0
// 0x826B7F48 is its deleting form.
LocalVoiceTalker::~LocalVoiceTalker()
{
    LocalVoiceTalker::vf7();
}

VoiceTalker* LocalVoiceTalker::vf1()
{
    return this;
}

VoiceTalker* LocalVoiceTalker::vf2()
{
    return nullptr;
}

bool LocalVoiceTalker::vf3()
{
    return true;
}

// 0x826B7490
std::string LocalVoiceTalker::ToDebugString(bool html)
{
    std::ostringstream out;
    out << (html ? "<font color=blue>LOCALTALKER</font>{UserIndex=" : "LOCALTALKER: {UserIndex=")
        << static_cast<unsigned long>(userIndex) << "}";
    return out.str();
}

// 0x826B7638. While the headset talks, takes the engine's 10-byte packets into the queue, else empties it.
void LocalVoiceTalker::vf5()
{
    if (isRegistered)
    {
        VoiceChat* const voice = Common_util_8226C170();
        if (LocalVoiceTalker_util(voice, userIndex))
        {
            for (;;)
            {
                uint8_t data[10];
                uint32_t size = sizeof(data);
                uint32_t packets = 0;
                if (voice->engine->vf19(userIndex, data, &size, &packets) != 0)
                    break;
                VoicePacket packet;
                LocalVoiceTalker_util_826B7C98(&packet, nullptr, data, true);
                queuedPackets.push_back(packet);
            }
        }
        else
            queuedPackets.clear();
        const bool headset = voice->engine->vf13(userIndex) != 0;
        for (MultiplayerObject* object : netObjects)
            NetField_SetBool(PlayerFields(object)->hasHeadset(), headset);
    }
    LocalVoiceTalker_util_826B7A00(this);
}

// 0x826B72B0
void LocalVoiceTalker::vf6()
{
    if (isRegistered)
        return;
    XhvVoiceEngine* const engine = Common_util_8226C170()->engine;
    if (engine->vf8(userIndex) != 0)
        return;
    const void* const modes[] = {kVoiceChatMode};
    engine->vf3(userIndex, modes, 1);
    isRegistered = 1;
}

// 0x826B73E0
void LocalVoiceTalker::vf7()
{
    if (!isRegistered)
        return;
    Common_util_8226C170()->engine->vf9(userIndex);
    isRegistered = 0;
}

RemoteVoiceTalker::RemoteVoiceTalker(VoiceChat* voice, MultiplayerObject* player) : VoiceTalker(voice, player)
{
}

// 0x826B8220
// 0x826B8288 is its deleting form.
RemoteVoiceTalker::~RemoteVoiceTalker()
{
    RemoteVoiceTalker::vf7();
}

VoiceTalker* RemoteVoiceTalker::vf1()
{
    return nullptr;
}

VoiceTalker* RemoteVoiceTalker::vf2()
{
    return this;
}

bool RemoteVoiceTalker::vf3()
{
    return false;
}

// 0x826B7530. The XUID's bytes in the Xbox's order, high first.
std::string RemoteVoiceTalker::ToDebugString(bool html)
{
    char xuid[32];
    std::snprintf(xuid, sizeof(xuid), "0x%016llX", static_cast<unsigned long long>(talkerXuid));
    std::ostringstream out;
    out << (html ? "<font color=blue>REMOTETALKER</font>{XUID=" : "REMOTETALKER: {XUID=") << xuid << "}";
    return out.str();
}

// 0x826B77F8. Hands the queued packets that came from one of its objects' parties to the engine, stopping when it
// takes none; the others are dropped.
void RemoteVoiceTalker::vf5()
{
    if (isRegistered && !queuedPackets.empty())
    {
        auto it = queuedPackets.begin();
        while (it != queuedPackets.end())
        {
            bool known = false;
            for (MultiplayerObject* object : netObjects)
            {
                if (object->party->partyId == it->route->party->partyId)
                    known = true;
            }
            if (known)
            {
                lastTalkTime = SystemClock_GetInstance()->GetMilliseconds();
                uint32_t size = sizeof(it->payload);
                if (voiceChat->engine->vf21(talkerXuid, it->payload, &size) == 0 && size == 0)
                    break;
            }
            it = queuedPackets.erase(it);
        }
    }
    LocalVoiceTalker_util_826B7A00(this);
}

// 0x826B7340
void RemoteVoiceTalker::vf6()
{
    if (isRegistered)
        return;
    XhvVoiceEngine* const engine = Common_util_8226C170()->engine;
    if (engine->vf10(talkerXuid, nullptr, nullptr, nullptr) != 0)
        return;
    const void* const modes[] = {kVoiceChatMode};
    engine->vf5(talkerXuid, modes, 1);
    isRegistered = 1;
}

// 0x826B7438
void RemoteVoiceTalker::vf7()
{
    if (!isRegistered)
        return;
    Common_util_8226C170()->engine->vf11(talkerXuid);
    isRegistered = 0;
}

// 0x826B7A00
void LocalVoiceTalker_util_826B7A00(VoiceTalker* talker)
{
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    while (!talker->queuedPackets.empty() && now > talker->queuedPackets.front().expiryTime)
        talker->queuedPackets.pop_front();
}

// 0x826B7120
void Common_shared_helper_826B7120(VoiceTalker* talker, MultiplayerObject* player)
{
    talker->netObjects.push_back(player);
    talker->vf6();
}

// 0x826B71A8
void PlayerNetObject_util_helper_826B71A8(VoiceTalker* talker, MultiplayerObject* player)
{
    const auto it = std::find(talker->netObjects.begin(), talker->netObjects.end(), player);
    if (it != talker->netObjects.end())
        talker->netObjects.erase(it);
}

// 0x8268DB68
void Common_shared_helper_8268DB68(VoiceChat* voice, MultiplayerObject* player)
{
    const uint64_t xuid = Common_util_826933A0(player);
    for (VoiceTalker* talker : voice->talkers)
    {
        if (talker->talkerXuid == xuid)
        {
            Common_shared_helper_826B7120(talker, player);
            Common_util_8268E510(voice);
            return;
        }
    }
    VoiceTalker* talker;
    if (NetObj_IsLocal(player))
        talker = new LocalVoiceTalker(voice, player);
    else
        talker = new RemoteVoiceTalker(voice, player);
    Common_shared_helper_826B7120(talker, player);
    voice->talkers.push_back(talker);
    Common_util_8268E510(voice);
}

// 0x8268DDE0. A remote talker leaving is unmuted for, and unlisted by, every local one first.
void PlayerNetObject_util_helper(VoiceChat* voice, MultiplayerObject* player)
{
    const uint64_t xuid = Common_util_826933A0(player);
    for (auto it = voice->talkers.begin(); it != voice->talkers.end(); ++it)
    {
        VoiceTalker* const talker = *it;
        if (talker->talkerXuid != xuid)
            continue;
        PlayerNetObject_util_helper_826B71A8(talker, player);
        if (!talker->netObjects.empty())
            return;
        voice->talkers.erase(it);
        if (VoiceTalker* const remote = talker->vf2())
        {
            for (VoiceTalker* entry : voice->talkers)
            {
                VoiceTalker* const local = entry->vf1();
                if (!local)
                    continue;
                if (PlayerNetObject_util_826B7ED8(local, remote))
                    FnTable82166A18_util_826B8358(local, false, &remote->talkerXuid);
                local->mutedXuids.erase(remote->talkerXuid);
            }
        }
        delete talker;
        Common_util_8268E510(voice);
        return;
    }
}

// 0x8268E1B0
void MultiplayerPrompts_util_helper_8268E1B0(VoiceChat* voice)
{
    if (g_haveVoiceRightsChanged)
    {
        Common_util_8268E510(Common_util_8226C170());
        g_haveVoiceRightsChanged = 0;
    }
    for (VoiceTalker* talker : voice->talkers)
    {
        if (talker->isRegistered)
            talker->vf5();
    }
}

// 0x8268E0A8. The player's XUID is read again for each talker.
VoiceTalker* FnTable82166A18_util(VoiceChat* voice, MultiplayerObject* player)
{
    for (VoiceTalker* talker : voice->talkers)
    {
        if (talker->talkerXuid == Common_util_826933A0(player))
            return talker;
    }
    return nullptr;
}

// 0x8268E298
bool LocalVoiceTalker_util(VoiceChat* voice, uint32_t user)
{
    return voice->engine->vf13(user) && voice->engine->vf14(user) != 0;
}

// 0x8268E308
bool FnTable8211623C_util_helper_8268E308(VoiceChat* voice, const uint64_t* xuid)
{
    constexpr uint64_t kTalkingMilliseconds = 350;
    for (VoiceTalker* talker : voice->talkers)
    {
        VoiceTalker* const remote = talker->vf2();
        if (remote && remote->talkerXuid == *xuid)
            return SystemClock_GetInstance()->GetMilliseconds() - remote->lastTalkTime < kTalkingMilliseconds;
    }
    return false;
}

// 0x8268E788
bool Common_util_helper_8268E788(VoiceChat* voice, MultiplayerObject* player)
{
    VoiceTalker* const talker = FnTable82166A18_util(voice, player);
    if (!talker || !talker->vf2())
        return false;
    VoiceTalker* const remote = talker->vf2();
    if (!remote || !remote->isRegistered)
        return false;
    for (VoiceTalker* entry : voice->talkers)
    {
        const VoiceTalker* const local = entry->vf1();
        if (local && local->isRegistered && PlayerNetObject_util_826B7ED8(local, remote))
            return true;
    }
    return false;
}

// 0x826B7ED8
bool PlayerNetObject_util_826B7ED8(const VoiceTalker* local, const VoiceTalker* remote)
{
    return local->mutedByXuids.find(remote->talkerXuid) != local->mutedByXuids.end();
}

// 0x8268E510
void Common_util_8268E510(VoiceChat* voice)
{
    constexpr int32_t kNotMuted = 2;       // what Class82152810_util_826C9278 gives for a XUID off the mute list
    constexpr int32_t kPriorityMax = 0;    // XHV_PLAYBACK_PRIORITY_MAX
    constexpr int32_t kPriorityNever = -1; // XHV_PLAYBACK_PRIORITY_NEVER
    for (VoiceTalker* entry : voice->talkers)
    {
        VoiceTalker* const local = entry->vf1();
        if (!local || !local->isRegistered)
            continue;
        for (VoiceTalker* other : voice->talkers)
        {
            VoiceTalker* const remote = other->vf2();
            if (!remote || !remote->isRegistered)
                continue;
            Profile* const profile = Profile_FindLocal(static_cast<int32_t>(local->userIndex));
            const int32_t status = profile ? Class82152810_util_826C9278(profile, &remote->talkerXuid) : kNotMuted;
            const bool muted = status != kNotMuted;
            Common_util_helper_826B7FA0(local, remote, muted);
            const bool heard = !muted && !PlayerNetObject_util_826B7ED8(local, remote) &&
                               Common_util_helper_826B7D18(local, remote) && !FnTable8211623C_util_826C9448();
            voice->engine->vf20(remote->talkerXuid, local->userIndex, heard ? kPriorityMax : kPriorityNever);
        }
    }
}

// 0x826B7FA0. The Xbox traps when the remote talker has no net object.
void Common_util_helper_826B7FA0(VoiceTalker* local, VoiceTalker* remote, bool muted)
{
    const bool listed = local->mutedXuids.find(remote->talkerXuid) != local->mutedXuids.end();
    if (listed == muted)
        return;
    MultiplayerObject* const object = remote->netObjects.front();
    auto* const message = new TalkerMuteMessage(muted, local->talkerXuid);
    Common_util_823DF0A0(message, -1);
    SlaveNetParty_util_8269B7F0(object->party, message, object);
    if (muted)
        local->mutedXuids.insert(remote->talkerXuid);
    else
        local->mutedXuids.erase(remote->talkerXuid);
}

// 0x826B7D18
bool Common_util_helper_826B7D18(const VoiceTalker* local, const VoiceTalker* remote)
{
    for (MultiplayerObject* object : local->netObjects)
    {
        if (Common_util_helper_826B7DE8(remote, object))
            return true;
    }
    return false;
}

// 0x826B7DE8
bool Common_util_helper_826B7DE8(const VoiceTalker* remote, MultiplayerObject* object)
{
    for (MultiplayerObject* other : remote->netObjects)
    {
        if (object->party->partyId == other->party->partyId && object->vf15())
            return true;
    }
    return false;
}

// 0x826B8358
void FnTable82166A18_util_826B8358(VoiceTalker* local, bool mute, const uint64_t* xuid)
{
    const bool changed = mute ? local->mutedByXuids.insert(*xuid).second : local->mutedByXuids.erase(*xuid) != 0;
    if (changed)
        Common_util_8268E510(Common_util_8226C170());
}

// 0x826B7C98
void LocalVoiceTalker_util_826B7C98(VoicePacket* packet, NetVoiceRoute* route, const uint8_t* data, bool soon)
{
    packet->route = route;
    packet->expiryTime = SystemClock_GetInstance()->GetMilliseconds() + (soon ? 500 : 2000);
    std::memcpy(packet->payload, data, sizeof(packet->payload));
}

// 0x826B7B50
bool FnTable8211623C_util_helper_826B7B50(VoiceTalker* local, std::vector<uint8_t>* bytes, uint32_t* count)
{
    constexpr size_t kPacketBytes = sizeof(VoicePacket::payload);
    *count = static_cast<uint32_t>(local->queuedPackets.size());
    if (!*count)
        return false;
    bytes->resize(kPacketBytes * *count);
    size_t at = 0;
    for (const VoicePacket& packet : local->queuedPackets)
    {
        std::memcpy(bytes->data() + at, packet.payload, kPacketBytes);
        at += kPacketBytes;
    }
    local->queuedPackets.clear();
    return true;
}

// 0x8268E430
void FnTable8211623C_util_8268E430(VoiceChat* voice, NetVoiceRoute* route, MultiplayerObject* player)
{
    VoiceTalker* const talker = FnTable82166A18_util(voice, player);
    if (!talker)
        return;
    VoiceTalker* const local = talker->vf1();
    if (!local)
        return;
    NetMachine* const machine = route->party->localMachine;
    if (!machine)
        return;
    std::vector<uint8_t> bytes;
    uint32_t count = 0;
    if (FnTable8211623C_util_helper_826B7B50(local, &bytes, &count))
        VoiceMsg_util(route, machine, MultiplayerPrompts_util_helper_82692D20(player), bytes.data(), count);
}

// 0x8229A0C0
float Music_Init_callback(uint32_t value)
{
    return static_cast<float>(value);
}

// 0x8229A0D8. The reverb at a position: the level's underwater one when its water is over the closest listener.
void Music_Init_callback_8229A0D8(const float* position, uint32_t workspace, int32_t* reverb, float* reverbLevel)
{
    *reverbLevel = 1.0f;
    GameWorld* const level = CurrentLevel();
    if (!level || level->audioWorkspace != workspace)
    {
        *reverb = 1;
        return;
    }

    const int32_t index =
        j_R1_Audio_AudioListenerManager_c_GetManager(workspace)->GetClosestListener(position, nullptr);
    int32_t* const state = g_listenerWaterStates[index];
    if (state[0])
    {
        float height = 0.0f;
        const Vec4 point = LoadVector3(j_R1_Audio_AudioListenerManager_c_GetManager(workspace)->vf5(index));
        if (LevelWaterHeight(level, point, &height))
            state[1] = height > point.y;
        state[0] = 0;
    }

    *reverb = state[1] ? kUnderwaterReverb : static_cast<int32_t>(level->reverb.zoneReverb);
    *reverbLevel = ReverbLevel(level, *reverb);
}

// 0x8229A2A8. 0 with any viewport camera, else -1.
int32_t Music_Init_callback_8229A2A8()
{
    return CameraCount() ? 0 : -1;
}

// 0x8229A2E8. Whether a point is underwater: always while the underwater mix is on, else 1.5 below the level's water.
bool Music_Init_callback_8229A2E8(const float* position)
{
    if (g_isUnderwater)
        return true;
    if (!position)
        return false;
    const Vec4 point = LoadVector3(position);
    GameWorld* const level = CurrentLevel();
    float height = 0.0f;
    if (!level || !LevelWaterHeight(level, point, &height))
        return false;
    return point.y + kUnderwaterDepth < height;
}

// 0x8229A3F0. A viewport's listener: its camera's frame, plus the reverb of its surroundings.
void UsesStr_player_embedded(uint32_t viewport, float* position, float* velocity, float* forward, float* up,
                             int32_t* reverb, float* reverbLevel)
{
    Camera* const camera = g_viewportCameras[viewport];
    if (camera)
    {
        if (position)
        {
            // With the "player_embedded" camera the listener sits 2 units back from the camera's lookAt.
            Vec4 point = camera->position;
            if (!String_CompareCaseless(g_currentCamera ? g_currentCamera->name : "", "player_embedded"))
            {
                Vec4 direction;
                entityMindPlayer_util_8221E908(camera, &direction);
                const Vec4 d = Vec3_Normalize(direction);
                point = Vec4{d.x * kEmbeddedListenerOffset + camera->lookAt.x, d.y * kEmbeddedListenerOffset + camera->lookAt.y,
                             d.z * kEmbeddedListenerOffset + camera->lookAt.z, d.w * kEmbeddedListenerOffset + camera->lookAt.w};
            }
            Vector3_Store(position, point);
        }
        if (velocity)
            Vector3_Store(velocity, camera->velocity);

        Vec4 orientation;
        Common_util_82261F10(camera, &orientation);
        if (forward)
            Vector3_Store(forward, Vec3_Normalize(Quat_Rotate(orientation, kForward)));
        if (up)
            Vector3_Store(up, Vec3_Normalize(Quat_Rotate(orientation, kUp)));
    }
    else
    {
        if (position)
            Vector3_Zero(position);
        if (velocity)
            Vector3_Zero(velocity);
        if (forward)
            Vector3_Set(forward, 0.0f, 0.0f, -1.0f);
        if (up)
            Vector3_Set(up, 0.0f, -1.0f, 0.0f);
    }

    GameWorld* const level = CurrentLevel();
    if (!level)
        return;

    // Outside split screen the camera's own water check picks the underwater reverb.
    int32_t chosen;
    if (CameraCount() <= 1)
    {
        if (camera)
        {
            float height = 0.0f;
            const Vec4 point = camera->position;
            if (LevelWaterHeight(level, point, &height) && height > point.y)
            {
                *reverb = kUnderwaterReverb;
                *reverbLevel = ReverbLevel(level, kUnderwaterReverb);
                return;
            }
        }
        chosen = static_cast<int32_t>(level->reverb.zoneReverb);
    }
    else
    {
        chosen = static_cast<int32_t>(level->reverb.defaultReverb);
    }
    *reverb = chosen;
    *reverbLevel = ReverbLevel(level, chosen);
}

// 0x829FBAB0. Normalises a 3-vector; a zero vector stays zero.
// The Xbox uses a reciprocal square root estimate refined once.
void Music_Init_callback_helper_829FBAB0(const float* in, float* out)
{
    const float lengthSq = in[0] * in[0] + in[1] * in[1] + in[2] * in[2];
    const float scale = lengthSq == 0.0f ? 0.0f : 1.0f / std::sqrt(lengthSq);
    out[0] = in[0] * scale;
    out[1] = in[1] * scale;
    out[2] = in[2] * scale;
}

// 0x8229A920. Where an entity's sound comes from: one of its sound points, plus its heading.
void Music_Init_callback_8229A920(Entity* entity, int32_t index, float* position, float* velocity, float* front,
                                  float* up)
{
    if (position)
    {
        const EntityAudioPoint& point = Entity_AudioPoints(entity)[index];
        Vec4 out;
        if (point.modelNode)
        {
            const auto* bones = static_cast<const EntityBones*>(
                entity->world && entity->model
                    ? reinterpret_cast<const ModelInstance*>(entity->model)->boneSlots[entity->world->frameIndex]
                    : nullptr);
            Common_util_821EE470(static_cast<const EntityAudioPoint10*>(point.modelNode), &entity->transform, bones, &out);
        }
        else if (point.bone == 0xFFFF)
        {
            out = entity->position;
        }
        else
        {
            Common_util_82220750(entity, point.bone, &out);
        }
        Vector3_Store(position, out);
    }
    if (front)
    {
        Vec4 heading;
        Music_Init_callback_helper(entity, index, &heading);
        Vector3_Store(front, heading);
        front[1] = 0.0f;
        Music_Init_callback_helper_829FBAB0(front, front);
    }
    if (velocity)
        Vector3_Store(velocity, entity->velocity);
    if (up)
        Vector3_Set(up, 0.0f, 1.0f, 0.0f);
}

// 0x8229AA98. Opens a "%08x" asset id for the engine; the callback gets the reader and its size once it's open.
void Music_Init_callback_8229AA98(const char* name, AudioFileOpened onOpened, void* userData, bool isStreamed)
{
    AssetId id = 0;
    if (name)
        std::sscanf(name, "%08x", &id);

    auto* context = static_cast<AudioOpenContext*>(Mem_Alloc(sizeof(AudioOpenContext)));
    context->onOpened = onOpened;
    context->userData = userData;
    AssetFileReader* const reader = Music_Init_callback_helper_8228F880(&id, !isStreamed);
    context->reader = reader;

    auto* request = static_cast<AssetRequestData*>(Mem_AllocZeroed(sizeof(AssetRequestData)));
    request->callback = Music_Init_callback_8229AB70;
    request->callbackData = context;
    request->id = id;
    if (reader)
        reader->Open(meFileReadNow_helper_8228F930, request);
    IoThread_Kick();
}

// 0x8229AB70
void Music_Init_callback_8229AB70(IoResult*, void* userData)
{
    auto* context = static_cast<AudioOpenContext*>(userData);
    context->onOpened(context->reader, context->reader->FileSize(), context->userData);
}

// 0x8229ABC8. A read the engine waits on; a closed reader or no memory calls back at once with 0 bytes.
// The Xbox prints a debug message when the context can't be allocated.
uint32_t meFileReadNow(AssetFileReader* reader, uint32_t offset, uint32_t size, void* buffer, AudioFileRead onRead,
                       void* userData)
{
    if (reader->IsOpen())
    {
        const uint32_t type = 0;
        AllocInfo info;
        AllocInfo_Init(&info, &type);
        auto* context = static_cast<AudioReadContext*>(
            Allocator_OrDefault(g_fileAllocator)->AllocObject(sizeof(AudioReadContext), info));
        if (context)
        {
            context->onRead = onRead;
            context->userData = userData;
            context->reader = reader;
            context->size = size;
            return meFileReadNow_helper(reader, offset, size, buffer, context);
        }
    }
    return onRead(reader, 0, userData);
}

// 0x82265C38. Reads into the buffer, or with no size completes at once through a zeroed result.
uint32_t meFileReadNow_helper(AssetFileReader* reader, uint32_t offset, uint32_t size, void* buffer, void* context)
{
    auto* request = static_cast<AssetRequestData*>(Mem_Alloc(sizeof(AssetRequestData)));
    std::memset(request, 0, sizeof(AssetRequestData));
    request->callbackData = context;
    request->callback = meFileWasReadAsync;
    if (size)
    {
        reader->Read(offset, size, buffer, nullptr, nullptr, meFileReadNow_helper_8228F930, request);
    }
    else
    {
        IoResult result{};
        meFileReadNow_helper_8228F930(&result, request);
        result.state = 3;
    }
    IoThread_Kick();
    return 0;
}

// 0x8229ACA8. Hands the engine the bytes read, 0 when the read failed, then frees the context.
// The Xbox prints a debug message when the read failed.
void meFileWasReadAsync(IoResult* result, void* userData)
{
    auto* context = static_cast<AudioReadContext*>(userData);
    const uint32_t size = result->status ? 0 : context->size;
    context->onRead(context->reader, size, context->userData);
    const uint32_t type = 4;
    AllocInfo info;
    AllocInfo_Init(&info, &type);
    Allocator_OrDefault(g_fileAllocator)->Free(context, info);
}

// 0x8229AD50. Closes the reader, then gives it back to its database.
void Music_Init_callback_8229AD50(AssetFileReader* reader)
{
    auto* request = static_cast<AssetRequestData*>(Mem_AllocZeroed(sizeof(AssetRequestData)));
    reader->Close(meFileReadNow_helper_8228F930, request);
    if (reader->IsOpen())
        reader->Close(nullptr, nullptr);
    reader->database->vf19(reader);
    IoThread_Kick();
}

// 0x8229AEF8
void Music_Init_callback_8229AEF8(AudioFrameInfo* out)
{
    out->frame = g_frameCount;
    out->frameTime = g_previousFrameTime;
    out->unk08 = 1.0f;
}
