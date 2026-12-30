#include "game/multiplayer.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <new>
#include <sstream>

#include "core/asset_id.h"
#include "core/bit_stream.h"
#include "core/caff.h"
#include "core/memory.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/system_clock.h"
#include "game/audio.h"
#include "game/avatar_net_fields.h"
#include "game/challenges.h"
#include "game/entity.h"
#include "game/live_search.h"
#include "game/live_session.h"
#include "game/mp_prompts.h"
#include "game/named_assets.h"
#include "game/net_game_fields.h"
#include "game/network.h"
#include "game/objects.h"
#include "game/party_slave.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/xam.h"
#include "libraries/xnet.h"

uint8_t g_isNetworkReady;                    // 0x82D99B54
MultiplayerSession* g_slaveParty;            // 0x82D99B58
MultiplayerSession* g_partyParty;            // 0x82D99B5C
MultiplayerSession* g_statsParty;            // 0x82D99B60
uint8_t g_canMakeNetEntities = 1;            // 0x82D99B64
uint8_t g_isPumpingLeave;                    // 0x82D99B65
uint8_t g_canPumpNetwork = 1;                // 0x82D99B66
uint8_t g_isOnline;                          // 0x82E19934
LobbyNetObject* g_lobby;                     // 0x82E19938
uint8_t g_partyBlocksPause;                  // 0x82E19935
uint8_t g_tookOverLobby;                     // 0x82E1993C
uint8_t g_makesNetObjects;                   // 0x82E1993D
uint8_t g_isLeavePending;                    // 0x82E1993F
int32_t g_leaveReason;                       // 0x82E19940
CurrentLiveChallenge* g_liveChallenge;       // 0x82E19C10
MultiplayerByteSourceOwner* g_matchSettings; // 0x82E19C0C
uint8_t g_isTeamGame;                        // 0x82E19C18
uint8_t g_isCoop;                            // 0x82E19C19
uint32_t g_vehicleType;                      // 0x82E19C14
ComponentOptionsVDT* g_componentOptions;     // 0x82E19C1C
MultiplayerInfo* g_multiplayerInfo;          // 0x82E29618
// 0x824AC5D8, the constructor of the live challenge data, starts these at 255 and 201 until the list loads.
uint32_t g_playerColours[8] = {255, 255, 255, 255, 255, 255, 255, 255}; // 0x82E282C0
uint32_t dword_82E282E0[8];
int32_t g_playerColourFlags[8] = {201, 201, 201, 201, 201, 201, 201, 201}; // 0x82E28300
std::string g_playerColourNames[8];                                        // 0x82E28320
int32_t g_sideColours[2];                                                  // 0x82E28400
int32_t g_sideColourFlags[2] = {201, 201};                                 // 0x82E28408
std::u16string g_banjosBearsName;                                          // 0x82E28410
std::u16string g_gruntysGangName;                                          // 0x82E2842C
// 0x82CF0628, its static initializer
uint32_t g_protocolVersion = AssetId_FromName("Mar  7 2009#10:50:40#Tue Feb  3 15:58:38 2009", 0) & 0xFFFF; // 0x82E2881C
// 0x82CF0660, its static initializer
NetworkSettings g_networkSettings{g_protocolVersion}; // 0x82E28820
NetworkSettings* g_currentNetworkSettings;            // 0x82E1710C
std::vector<MultiplayerSession*> g_parties;           // 0x82E29344
uint32_t g_netValueBits;                              // 0x82E2E1AC
uint32_t g_netValueCount;                             // 0x82E2E1B0
NetObjMap g_netObjects;                               // 0x82E1B428

namespace
{
// 0x82101FA8: the message types' weights.
constexpr uint32_t kMessageTypeWeights[29] = {1,    1,    0x1FC4, 0x19F8, 1, 8,      0x10D1, 1, 0x18, 8,
                                         7,    0x88, 0xFD9,  0x47D,  0x6B9B, 0x32, 0x32,   0x32, 1, 1,
                                         0xF5ED, 1,  1,      0xC,    4,      1,    1,      1,    1};
// 0x82102020: the other code's weights.
constexpr uint32_t kNetClassWeights[20] = {0x3E,  0x11E8, 1,     1,     1,     1,    1,    1,    0x11B, 0x5927,
                                         0x454, 0x29D,  0x7D0, 0x8AF, 1,     0xC8, 0x14, 0x21, 0x32,  1};
constexpr uint32_t kGameTypeContext = 0x800A;
constexpr uint32_t kGameModeContext = 0x800B; // X_CONTEXT_GAME_MODE
constexpr int32_t kProbesIdle = 0;     // PartyMatchProbes::state
constexpr int32_t kProbing = 1;
constexpr int32_t kCollectingProbes = 2;
constexpr int32_t kProbesFinished = 3;
constexpr int32_t kNothingToProbe = 3;
constexpr int32_t kProbeNotStarted = 0; // MatchProbe::state
constexpr int32_t kProbeRunning = 1;
constexpr int32_t kQosComplete = 4;     // LiveQosProbe::state
constexpr int32_t kQosLookupFailed = 5;
constexpr int32_t kQosAnswered = 1;     // LiveQosProbe::result
constexpr int32_t kProbeResend = 500; // milliseconds
constexpr int32_t kProbeRequest = 0;  // PartyQosMessage::kind
constexpr int32_t kProbeResult = 1;
constexpr int32_t kProbeDone = 2;      // MatchProbe::state
constexpr int32_t kProbeFailed = 3;
constexpr uint32_t kOptionDefaults[5] = {1, 1, 1, 1, 1}; // 0x82101A64
constexpr int32_t kOptionWidths[5] = {2, 2, 1, 1, 1};    // 0x82101F8C, in bits

// Calls vf16 on every object in the second map of the holder's list.
void CallVf16OnObjects(MultiplayerSession* holder)
{
    for (auto& [key, object] : holder->netObjects->objectsByClass.at(1))
        object->vf16();
}
} // namespace

// 0x823588A8
void MultiplayerLeave_Pump()
{
    if (!g_isNetworkReady || g_isPumpingLeave || !g_canPumpNetwork || g_slaveParty->isLeaving)
        return;

    UIManager* manager = UIManager_Get();
    const bool busy = g_isOnline && manager->isInLobby;
    if (busy && !Game_IsLoading())
        return;

    g_isPumpingLeave = 1;
    if (g_isNetworkReady)
    {
        g_canMakeNetEntities = 0;
        MultiplayerPrompts_util();
        CallVf16OnObjects(g_slaveParty);
        MultiplayerPrompts_util_82266EB0();
    }
    g_isPumpingLeave = 0;
}

// 0x82266EB0
void MultiplayerPrompts_util_82266EB0()
{
    CallVf16OnObjects(g_partyParty);
}

// 0x8224C4B8. g_lastPumpTime is the static's SystemClock seconds of the last update.
void MultiplayerPrompts_util()
{
    constexpr float kStep = 1.0f / 35.0f;
    constexpr float kLinkCheck = 0.5f;
    static float g_lastPumpTime = SystemClock_GetInstance()->GetSeconds(); // 0x82E30A30
    const float elapsed = SystemClock_GetInstance()->GetSeconds() - g_lastPumpTime;
    if (elapsed < kStep)
        return;
    if (!g_parties.empty())
    {
        const float seconds = SystemClock_GetInstance()->GetSeconds();
        if (seconds - g_lastLinkCheckTime > kLinkCheck)
        {
            g_lastLinkCheckTime = seconds;
            g_ethernetConnected = NetDll_XNetGetEthernetLinkStatus_thunk() & 1;
        }
        MultiplayerPrompts_util_helper_8225FBF0();
        MultiplayerPrompts_util_helper_8266EE08();
        MultiplayerPrompts_util_helper_8266EF68();
        MultiplayerPrompts_util_helper_8268E1B0(Common_util_8226C170());
        NetworkSettings* const settings = g_currentNetworkSettings;
        if (!settings->hasAddress)
        {
            settings->addressStatus = NetDll_XNetGetTitleXnAddr_thunk(&settings->address);
            settings->hasAddress = 1;
        }
        for (size_t i = 0; i < g_parties.size(); ++i)
            SharedVf0_util(g_parties[i], elapsed);
        MultiplayerPrompts_util_helper(SharedVf0_util_82252B38());
        MultiplayerPrompts_util_helper_8266D1A8();
        MultiplayerPrompts_util_helper_821D3190();
        MultiplayerPrompts_util_82257F50(WorldHook4_util());
    }
    g_lastPumpTime = SystemClock_GetInstance()->GetSeconds();
}

// 0x821CF670
void MultiplayerPrompts_Update()
{
    g_isPumpingLeave = 1;
    if (g_isNetworkReady)
    {
        g_canMakeNetEntities = 1;
        MultiplayerPrompts_util();
        MultiplayerPrompts_Update_helper();
        MultiplayerPrompts_Update_helper_8226BED8();
        CallVf16OnObjects(g_slaveParty);
        MultiplayerPrompts_util_82266EB0();
        if (g_isOnline)
            MultiplayerPrompts_Update_helper_824C5678(UIManager_Get());
        g_session.playersChanged = 0;
        if (!g_statsParty->mode && g_currentNetworkSettings->hasAddress)
            MultiplayerPrompts_util_8268D740(g_statsParty);
    }
    g_isPumpingLeave = 0;
}

// 0x824BC640
bool SlaveNetParty_vf26(MultiplayerSession*)
{
    GameWorld* const world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    if (!world)
        return false;
    Challenges* const challenges = world->level->challenges;
    if (!challenges)
        return true;
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (player && Challenges_Includes(challenges, player))
            return false;
    }
    return true;
}

// 0x821EBE98. The party's vtable is SlaveNetParty's, so its vf26 is called directly.
void MultiplayerPrompts_Update_helper()
{
    if (g_networkedObjects.empty())
        return;
    MultiplayerSession* const party = g_slaveParty;
    const bool online = party->state != 0 && g_isOnline;
    const bool ask = party->state == 5 && g_makesNetObjects && SlaveNetParty_vf26(party);
    for (Object* const object : g_networkedObjects)
    {
        MultiplayerObject* const net = object->netObject;
        bool suitable = false;
        if (ask)
        {
            WorldMessageSuitableForNetObject message;
            WorldMessage_Init(&message, kObjMsgObjectGetSuitableForNetObject);
            reinterpret_cast<WorldEntityObject*>(object)->vf3(&message);
            suitable = message.wasAnswered ? message.isSuitable != 0 : true;
        }
        if (!online || net || !suitable)
            continue;
        const bool local = object->netObject ? NetObj_IsLocal(object->netObject) : object->isLocal != 0;
        if (!local)
            continue;
        MultiplayerObject* const created = ObjectType_Class(object->type)->createNetObject(party);
        NetObj_SetLinkedObject(created, object);
        object->netObject = created;
        object->isNetworked = 1;
        created->vf19();
    }
}

// 0x824B1FA8. Null while g_isOnline and the UI manager's isInLobby are both set.
CurrentLiveChallenge* Multiplayer_Get()
{
    UIManager* manager = UIManager_Get();
    const bool busy = g_isOnline && manager->isInLobby;
    return busy ? nullptr : g_liveChallenge;
}

// 0x824B2068
bool Multiplayer_IsTeamGame()
{
    if (!g_matchSettings)
        return g_isTeamGame != 0;
    return static_cast<uint8_t>(MatchLobbyFields(g_matchSettings)->isTeamGame.vf14()) != 0;
}

// 0x8226D180
bool Common_util_8226D180()
{
    if (!g_matchSettings)
        return g_isCoop != 0;
    return static_cast<uint8_t>(MatchLobbyFields(g_matchSettings)->isCoopGame.vf14()) != 0;
}

// 0x824B2008
uint32_t Class82159308_util_824B2008()
{
    if (!g_matchSettings)
        return g_vehicleType;
    return static_cast<uint8_t>(MatchLobbyFields(g_matchSettings)->vehicleType.vf14());
}

// 0x824B20C8
void SlaveNetParty_util_824B20C8(ComponentOptionsVDT* options)
{
    if (g_matchSettings && options)
    {
        NetField_SetRefPtr(&MatchLobbyFields(g_matchSettings)->gameComponentOptions, options);
        return;
    }
    if (g_componentOptions)
        g_componentOptions->vf4(1);
    g_componentOptions = options;
}

void* ComponentOptionsVDT::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void ComponentOptionsVDT::operator delete(void* block)
{
    if (block)
        Mem_Free(block);
}

ComponentOptionsVDT::ComponentOptionsVDT()
{
    referenceCount = 1;
}

// 0x824B6C40. One bit when every value is its default, else a bit per value and the value when it isn't.
void ComponentOptionsVDT::vf0(void*, BitStream* stream)
{
    const bool defaults = std::equal(std::begin(options), std::end(options), std::begin(kOptionDefaults));
    BitStream_WriteBits(stream, defaults, 1);
    if (defaults)
        return;
    for (size_t i = 0; i < std::size(options); ++i)
    {
        const bool same = options[i] == kOptionDefaults[i];
        BitStream_WriteBits(stream, same, 1);
        if (!same)
            BitStream_WriteBits(stream, options[i], kOptionWidths[i]);
    }
}

// 0x824B6D20
void ComponentOptionsVDT::vf1(void*, BitStream* stream)
{
    if (BitStream_ReadBool(stream))
    {
        std::copy(std::begin(kOptionDefaults), std::end(kOptionDefaults), options);
        return;
    }
    for (size_t i = 0; i < std::size(options); ++i)
        options[i] = BitStream_ReadBool(stream) ? kOptionDefaults[i] : BitStream_ReadBitsOrZero(stream, kOptionWidths[i]);
}

// 0x826BCC98
int32_t ComponentOptionsVDT::vf2()
{
    return 9;
}

// 0x824B6DF0
std::string ComponentOptionsVDT::vf3(int32_t)
{
    std::ostringstream text;
    text << "gameLiveMenuStateComponentOptions_n::VDT_c - values { ";
    for (size_t i = 0; i < std::size(options); ++i)
        text << static_cast<unsigned long>(options[i]) << (i != std::size(options) - 1 ? ", " : "");
    text << " }";
    return text.str();
}

// 0x8227F910
void ComponentOptionsVDT::vf4(int32_t flags)
{
    if (flags & 1)
        delete this;
    else
        this->~ComponentOptionsVDT();
}

// 0x824B7208
ComponentOptionsVDT* ComponentOptionsVDT_Create()
{
    auto* const options = new ComponentOptionsVDT;
    std::copy(std::begin(kOptionDefaults), std::end(kOptionDefaults), options->options);
    return options;
}

// 0x821B4CD0
bool Common_util_821B4CD0()
{
    if (!g_isOnline || UIManager_Get()->isInLobby)
        return false;
    if (!g_lobby || Common_util_82357230(g_lobby) < 4)
        return false;
    if (!Multiplayer_Get()->unkE0)
        return false;
    return !Common_util_8226D180();
}

// 0x824E3B80. The info lives at 0x82E2B920 on the Xbox, built on the first call.
MultiplayerInfo* Multiplayer_GetInfo()
{
    if (!g_multiplayerInfo)
    {
        static MultiplayerInfo s_info = [] {
            MultiplayerInfo info{};
            info.party = g_partyParty;
            info.slaveParty = g_slaveParty;
            info.seriesType = 4;
            return info;
        }();
        g_multiplayerInfo = &s_info;
    }
    return g_multiplayerInfo;
}

// 0x824E4640
uint8_t Multiplayer_GetRound(MultiplayerInfo* info)
{
    return static_cast<uint8_t>(PartyFields(info->party)->seriesIndex.vf14());
}

// 0x8268CDE8. The sum of the machines' playerCount.
int32_t Common_util_8268CDE8(MultiplayerSession* party)
{
    int32_t total = 0;
    for (const auto& [key, value] : party->machines)
        total += value->playerCount;
    return total;
}

// 0x8268D060. Like Common_util_8268CDE8, counting only machines whose vf2 link has linkState at 1, or, without one,
// all of them while the party is at 5.
int32_t MultiplayerPrompts_util_8268D060(MultiplayerSession* party)
{
    int32_t total = 0;
    for (const auto& [key, value] : party->machines)
    {
        const bool counted = value->vf2() ? value->vf2()->linkState == 1 : party->state == 5;
        if (counted)
            total += value->playerCount;
    }
    return total;
}

// 0x826A6BB8. The Xbox traps when the old session doesn't list the reference.
void MatchSearch_util_826A6BB8(MatchSearchRef* ref, MatchSearch* session)
{
    if (ref->search == session)
        return;
    if (MatchSearch* const old = ref->search)
    {
        std::vector<MatchSearchRef*>& refs = old->references;
        const auto found = std::find(refs.begin(), refs.end(), ref);
        if (found == refs.end())
            std::abort();
        refs.erase(found);
    }
    ref->search = session;
    if (session)
        session->references.push_back(ref);
}

MatchSearchRef::MatchSearchRef(const MatchSearchRef& other)
{
    MatchSearch_util_826A6BB8(this, other.search);
}

MatchSearchRef& MatchSearchRef::operator=(const MatchSearchRef& other)
{
    if (this != &other)
        MatchSearch_util_826A6BB8(this, other.search);
    return *this;
}

MatchSearchRef::~MatchSearchRef()
{
    MatchSearch_util_826A6BB8(this, nullptr);
}

// 0x824D57B8
void Class82150178_util_824D57B8(std::vector<MatchSearchRef>* refs)
{
    for (MatchSearchRef& ref : *refs)
        MatchSearch_util_826A6BB8(&ref, nullptr);
    refs->clear();
}

// 0x826A6970
MatchSearchRef* MatchSearch_util_826A6970(MatchSearchRef* out, MultiplayerSession* party)
{
    MatchSearch* const session = party->searches.empty() ? nullptr : party->searches.at(0).search;
    out->search = nullptr;
    MatchSearch_util_826A6BB8(out, session);
    return out;
}

// 0x826A69E8
bool MatchSearch_util_826A69E8(MultiplayerSession* party)
{
    MatchSearchRef ref;
    const bool found = MatchSearch_util_826A6970(&ref, party)->search != nullptr;
    MatchSearch_util_826A6BB8(&ref, nullptr);
    return found;
}

// 0x826A7DC0
std::vector<std::shared_ptr<FoundMatch>>::iterator MatchSearch_vf24_helper_826A7DC0(MatchSearch* session,
                                                                                        uint32_t id)
{
    return std::find_if(session->matches.begin(), session->matches.end(),
                        [id](const std::shared_ptr<FoundMatch>& match) { return match->matchNumber == id; });
}

// 0x826A7EC0
std::shared_ptr<FoundMatch> MatchSearch_vf24_helper_826A7EC0(MatchSearch* session, uint32_t id)
{
    const auto it = MatchSearch_vf24_helper_826A7DC0(session, id);
    return it == session->matches.end() ? nullptr : *it;
}

// 0x826C0AB0
void SharedVf0_util_826C0AB0(PartyMover* block, int32_t state)
{
    if (state == block->step)
        return;
    block->stepTime = SystemClock_GetInstance()->GetSeconds();
    block->step = state;
}

// 0x8269BF48
void Group824D1940_8269BF48(PartyMatchProbes* block)
{
    block->localProbes.clear();
    block->remoteProbes.clear();
    block->state = 0;
    block->stateTime = SystemClock_GetInstance()->GetSeconds();
}

// 0x8269BFA0
void UsesStr_INTERNAL_Failed_MM_as_someThingFailed_tr_helper(PartyMatchProbes* block)
{
    MultiplayerSession* const party = block->party;
    if (!party->localMachine || !party->localMachine->isHost)
        return;
    Group824D1940_8269BF48(block);
    if (!MatchSearch_util_826A69E8(block->searchParty))
        return;
    MatchSearchRef ref;
    MatchSearch_util_826A6970(&ref, block->searchParty);
    MatchSearch* const session = ref.search;
    if (session->searchState > 1)
    {
        int32_t state = kProbing;
        if (session->matches.empty())
        {
            block->localProbes.clear();
            block->remoteProbes.clear();
            state = kNothingToProbe;
        }
        else
        {
            const size_t players = party->netObjects->objectsByClass.at(1).size();
            for (auto it = session->matches.begin(); it != session->matches.end();)
            {
                FoundMatch* const match = it->get();
                const uint32_t room = match->slots.publicSlots - match->slots.publicSlotsTaken;
                if (!match->slots.hasSlots || room < players)
                {
                    it = session->matches.erase(it);
                    continue;
                }
                const float score = (static_cast<float>(players) + 2.0f) / static_cast<float>(room);
                match->roomScore = std::clamp(score, 0.0f, 1.0f);
                ++it;
            }
            for (const auto& [key, machine] : party->activeMachines)
            {
                const int32_t machineKey = machine->key;
                const bool local = machine->vf4();
                MachineMatchProbes entry;
                entry.machineKey = machineKey;
                for (const std::shared_ptr<FoundMatch>& match : session->matches)
                {
                    MatchProbe probe;
                    probe.matchNumber = match->matchNumber;
                    probe.host = match->host;
                    std::memcpy(probe.sessionId.bytes, match->sessionId.data(), sizeof(probe.sessionId.bytes));
                    probe.sessionKey = match->sessionKey;
                    entry.probes.push_back(probe);
                    if (local)
                        continue;
                    auto* const message = new PartyQosMessage;
                    message->kind = 0;
                    message->matchId = match->matchNumber;
                    message->hostAddress = match->host;
                    message->sessionId = probe.sessionId;
                    message->sessionKey = match->sessionKey;
                    Common_util_823DF0A0(message, kProbeResend);
                    NetMachine* const target = Common_util_8268C3F0(party, static_cast<uint32_t>(machineKey));
                    Common_util_8269B890(party, message, Common_util_8268C608(target));
                }
                if (local)
                    block->localProbes = entry.probes;
                else
                    block->remoteProbes.push_back(entry);
            }
        }
        block->state = state;
        block->stateTime = SystemClock_GetInstance()->GetSeconds();
    }
    MatchSearch_util_826A6BB8(&ref, nullptr);
}

// 0x8269D0B0
bool FnTable82165218_27_helper(PartyMatchProbes* block, int32_t machine, int32_t kind, uint32_t match,
                               float quality, const XnAddr* host, const XnKid* id, const XnKey* key)
{
    if (kind == kProbeRequest)
    {
        const bool listed = std::any_of(block->localProbes.begin(), block->localProbes.end(), [host](const auto& probe) {
            return std::memcmp(probe.host.bytes, host->bytes, sizeof(host->bytes)) == 0;
        });
        if (!listed)
        {
            MatchProbe probe;
            probe.matchNumber = match;
            probe.host = *host;
            probe.sessionId = *id;
            probe.sessionKey = *key;
            block->localProbes.push_back(probe);
        }
        return true;
    }
    if (kind != kProbeResult)
        return true;
    for (MachineMatchProbes& entry : block->remoteProbes)
    {
        if (entry.machineKey != machine)
            continue;
        for (MatchProbe& probe : entry.probes)
        {
            if (probe.matchNumber != match)
                continue;
            if (quality <= 0.0f)
            {
                probe.state = kProbeFailed;
            }
            else
            {
                probe.quality = quality;
                probe.state = kProbeDone;
            }
            return true;
        }
        return true;
    }
    return true;
}

// 0x8269B798
void SharedVf0_util_helper_8269B798(MultiplayerSession* party, PartyMessage* message, int32_t key)
{
    Common_util_8269B890(party, message, Common_util_8268C608(Common_util_8268C3F0(party, static_cast<uint32_t>(key))));
}

// 0x8269CDC8. Starts a probe of each local match's host and takes the answers in; with report set, each answer goes
// to the host. True once none is still probing.
bool SharedVf0_util_helper_8269CDC8(PartyMatchProbes* block, bool report)
{
    bool finished = true;
    for (MatchProbe& probe : block->localProbes)
    {
        if (probe.state == kProbeNotStarted)
        {
            probe.qosProbe = QosProbeManager_FindOrCreatePeerProbe(SharedVf0_util_82252B38(), true, &probe.host,
                                                              &probe.sessionId, &probe.sessionKey);
            probe.state = kProbeRunning;
        }
        else if (probe.state == kProbeRunning)
        {
            const LiveQosProbe* const qos = probe.qosProbe.get();
            if (qos->state == kQosComplete || qos->state == kQosLookupFailed)
            {
                if (qos->result == kQosAnswered)
                {
                    probe.quality = LiveQosProbe_CalcPingQuality(qos);
                    probe.state = kProbeDone;
                }
                else
                {
                    probe.quality = 0.0f;
                    probe.state = kProbeFailed;
                }
            }
            if (report && probe.state != kProbeRunning)
            {
                auto* const message = new PartyQosMessage;
                message->kind = kProbeResult;
                message->matchId = probe.matchNumber;
                message->quality = probe.quality;
                Common_util_823DF0A0(message, kProbeResend);
                SharedVf0_util_helper_8269B798(block->party, message, Common_util_8268C6B8(block->party)->key);
            }
        }
        if (probe.state == kProbeRunning)
            finished = false;
    }
    return finished;
}

// 0x8269C670. Once every machine still in the party answered, or 10 s passed, scores each match of searchParty's Live
// session by the average and lowest answer, dropping those a machine couldn't reach.
void SharedVf0_util_helper_8269C670(PartyMatchProbes* block)
{
    constexpr float kAnswerSeconds = 10.0f;
    MatchSearchRef ref;
    MatchSearch_util_826A6970(&ref, block->searchParty);
    const bool expired = SystemClock_GetInstance()->GetSeconds() > block->stateTime + kAnswerSeconds;
    bool finished = true;
    for (auto it = block->remoteProbes.begin(); it != block->remoteProbes.end();)
    {
        if (!Common_util_8268C3F0(block->party, static_cast<uint32_t>(it->machineKey)))
        {
            it = block->remoteProbes.erase(it);
            continue;
        }
        for (MatchProbe& probe : it->probes)
        {
            if (probe.state != kProbeNotStarted && probe.state != kProbeRunning)
                continue;
            if (expired)
                probe.state = kProbeFailed;
            else
                finished = false;
        }
        ++it;
    }
    if (!finished)
    {
        MatchSearch_util_826A6BB8(&ref, nullptr);
        return;
    }
    // The Xbox reads the session without checking there is one.
    if (MatchSearch* const session = ref.search)
    {
        for (auto it = session->matches.begin(); it != session->matches.end();)
        {
            FoundMatch* const match = it->get();
            bool unreached = false;
            int32_t answers = 0;
            float total = 0.0f;
            float lowest = 1.0f;
            const auto take = [&](const std::vector<MatchProbe>& probes) {
                const auto found = std::find_if(probes.begin(), probes.end(),
                                                [match](const auto& probe) { return probe.matchNumber == match->matchNumber; });
                if (found == probes.end() || found->quality <= 0.0f)
                {
                    unreached = true;
                    return;
                }
                ++answers;
                total += found->quality;
                if (lowest >= found->quality)
                    lowest = found->quality;
            };
            for (const MachineMatchProbes& entry : block->remoteProbes)
                take(entry.probes);
            take(block->localProbes);
            if (unreached)
            {
                it = session->matches.erase(it);
                continue;
            }
            match->probeScore = std::clamp((total / static_cast<float>(answers) + lowest) * 0.5f, 0.0f, 1.0f);
            ++it;
        }
    }
    block->localProbes.clear();
    block->remoteProbes.clear();
    block->state = kProbesFinished;
    block->stateTime = SystemClock_GetInstance()->GetSeconds();
    MatchSearch_util_826A6BB8(&ref, nullptr);
}

// 0x8269BDF8. In state 0 a machine other than the host probes the matches the host asked it to, answering as it
// goes; the host's probes run in state 1 and its scores are taken in state 2.
void SharedVf0_util_helper_8269BDF8(PartyMatchProbes* block)
{
    switch (block->state)
    {
    case kProbesIdle:
    {
        block->remoteProbes.clear();
        const NetMachine* const local = block->party->localMachine;
        if ((local && local->isHost) || SharedVf0_util_helper_8269CDC8(block, true))
            block->localProbes.clear();
        break;
    }
    case kProbing:
        if (SharedVf0_util_helper_8269CDC8(block, false))
        {
            block->state = kCollectingProbes;
            block->stateTime = SystemClock_GetInstance()->GetSeconds();
        }
        break;
    case kCollectingProbes:
        SharedVf0_util_helper_8269C670(block);
        break;
    case kProbesFinished:
        block->localProbes.clear();
        block->remoteProbes.clear();
        break;
    default:
        break;
    }
}

// 0x8268CF78. Like Common_util_8268CDE8, but a remote machine counts its link's playerCount, and not once it left.
int32_t Group824AD130_8268CF78(MultiplayerSession* party)
{
    int32_t total = 0;
    for (const auto& [key, value] : party->machines)
    {
        if (value->vf4())
        {
            total += value->playerCount;
            continue;
        }
        const NetMachine* const link = value->vf3();
        if (link->linkState != 2)
            total += link->playerCount;
    }
    return total;
}

// 0x826A2DA8. The Xbox reads the context and the value without checking that they were found.
bool SharedVf0_util_826A2DA8(MultiplayerSession* party, uint32_t userIndex, const std::string& context,
                             const std::string& value)
{
    LiveContext* const found = SlaveNetParty_FindLiveContextByName(party, context);
    const uint32_t id = found->id;
    const uint32_t setting = LiveSearch_FindValueByName(found, value)->id;
    const int32_t mode = party->mode;
    const bool set = party->session && (mode == 2 || mode == 1 || mode == 3);
    if (set)
        SharedVf0_util_826EFDE0(userIndex, id, setting);
    return set;
}

// 0x8268DA30. XUserSetProperty (0x826EFE78) is XUserSetPropertyEx without an overlapped.
bool Group824AD130_8268DA30(MultiplayerSession* party, uint32_t user, uint32_t id, int32_t value)
{
    if (!party->session)
        return false;
    const int32_t mode = party->mode;
    if (mode == 2 || mode == 1 || mode == 3)
        Presence_util_826EFDE8(user, id, sizeof(value), &value, nullptr);
    return true;
}

// 0x826A2C80
void SlaveNetParty_AddLiveContext(MultiplayerSession* party, uint32_t id, const std::string& name)
{
    LiveContext context{};
    context.id = id;
    context.name = name;
    party->liveContexts.push_back(context);
}

// 0x826A2E30. Null when there's none.
LiveContext* SlaveNetParty_FindLiveContextByName(MultiplayerSession* party, const std::string& name)
{
    for (LiveContext& context : party->liveContexts)
    {
        if (context.name == name)
            return &context;
    }
    return nullptr;
}

// 0x826A3010. Null when there's none.
LiveContextValue* LiveSearch_FindValueByName(LiveContext* context, const std::string& name)
{
    for (LiveContextValue& value : context->values)
    {
        if (value.name == name)
            return &value;
    }
    return nullptr;
}

// 0x826A2F40
LiveContext* SlaveNetParty_FindLiveContextById(MultiplayerSession* party, uint32_t id)
{
    for (LiveContext& context : party->liveContexts)
    {
        if (context.id == id)
            return &context;
    }
    return nullptr;
}

// 0x826A3120
LiveContextValue* LiveSearch_FindValueById(LiveContext* context, uint32_t id)
{
    for (LiveContextValue& value : context->values)
    {
        if (value.id == id)
            return &value;
    }
    return nullptr;
}

// 0x826A4178
// 0x826A41E0, the deleting form
LiveContextValue::~LiveContextValue() = default;

// 0x826A4238
// 0x826A42C0, the deleting form
LiveContext::~LiveContext() = default;

// 0x826A31F0
std::string Class821654B0_ToString(const LiveContextValue* value, bool html)
{
    std::ostringstream text;
    if (html)
        text << "<font color=blue>CVAL</font>{" << static_cast<unsigned long>(value->id) << ", <font color=green>"
             << value->name << "</font>}";
    else
        text << "CVAL[" << static_cast<unsigned long>(value->id) << ", " << value->name << "]";
    return text.str();
}

// 0x826A32D0
std::string Class821654AC_ToString(const LiveContext* context, bool html)
{
    std::ostringstream text;
    if (html)
        text << "<font color=blue>CTX</font>{" << static_cast<unsigned long>(context->id) << ", <font color=green>"
             << context->name << "</font>}";
    else
        text << "CTX[" << static_cast<unsigned long>(context->id) << ", " << context->name << "]";
    return text.str();
}

// 0x826AB1B8
std::string FoundMatch_GetContextValueStringByName(const FoundMatch* match, const std::string& name)
{
    for (const auto& [contextId, valueId] : match->contexts)
    {
        LiveContext* const context = SlaveNetParty_FindLiveContextById(match->party, contextId);
        if (context->name == name)
            return LiveSearch_FindValueById(context, valueId)->name;
    }
    return {};
}

// 0x826AA840
bool FoundMatch_FindGameTypeContext(const FoundMatch* match, uint32_t* value)
{
    for (const auto& [contextId, valueId] : match->contexts)
    {
        if (contextId == kGameTypeContext)
        {
            *value = valueId;
            return true;
        }
    }
    return false;
}

// 0x826AA910
std::string FoundMatch_ToDebugString(const FoundMatch* match)
{
    std::ostringstream text;
    const int32_t type = match->isLive;
    const uint32_t id = match->matchNumber;
    text << "MATCH[";
    text << ", " << UsesStr_PS_invalid(&match->slots);
    text << match->name << ", ";
    text << "ID=" << static_cast<long>(static_cast<int32_t>(id));
    text << ", ";
    text << (type == 0 ? "syslink" : type == 1 ? "live" : "(unknown type)");
    if (match->isProbeAnswered)
    {
        text << ", CF" << static_cast<unsigned long>(match->constantFlags) << ", VF" << static_cast<unsigned long>(match->variableFlags)
             << ", NV" << static_cast<unsigned long>(static_cast<uint16_t>(match->protocolVersion));
    }
    if (match->roomScore == 0.0f && match->probeScore == 0.0f && Group826AB148(match) == 0.0f)
    {
        text << ", LQ=";
        if (match->isProbed == 1)
        {
            if (match->isWorthTrying)
                text << "[" << static_cast<long>(static_cast<int32_t>(match->pingQuality * 100.0f)) << "]";
            else
                text << "[Can't connect]";
        }
        else
        {
            text << (match->hasConnected == 1 ? "[Waiting, Connected]" : "[Waiting]");
        }
    }
    else
    {
        const auto total = static_cast<int32_t>(Group826AB148(match) * 100.0f);
        const auto quality = static_cast<int32_t>(match->probeScore * 100.0f);
        const auto probe = static_cast<int32_t>(match->roomScore * 100.0f);
        text << ", (P=" << static_cast<long>(probe) << ", Q=" << static_cast<long>(quality)
             << ", T=" << static_cast<long>(total) << ")";
    }
    for (const auto& [contextId, valueId] : match->contexts)
    {
        if (contextId == kGameModeContext)
        {
            LiveContext* const context = SlaveNetParty_FindLiveContextById(match->party, kGameModeContext);
            text << ", Mode = " << LiveSearch_FindValueById(context, valueId)->name;
        }
    }
    text << "]";
    return text.str();
}

// 0x826AB148
float Group826AB148(const FoundMatch* match)
{
    if (!(match->unkAC + match->probeScore >= 0.3f))
        return 0.0f;
    const float score = ((match->roomScore + match->unkAC) * 0.5f + match->probeScore) * 0.5f;
    if (score < 0.0f)
        return 0.0f;
    return score <= 1.0f ? score : 1.0f;
}

// 0x8269A758. The block's state is 0 here, so it goes to 1 through a reset of its sub-state.
void Group824AD130_8269A758(PartyMover* block, uint32_t gameMode)
{
    const NetMachine* const local = block->leader->localMachine;
    const bool up = block->follower->state && local && local->isHost;
    if (!up || block->joinUser == -1 || block->state)
        return;
    block->gameMode = gameMode;
    SharedVf0_util_826C0AB0(block, 0);
    block->state = 1;
    SharedVf0_util_826C0AB0(block, 1);
}

// 0x8268C768. Whether any 0x11A4 value has isHost set.
bool Common_util_8268C768(MultiplayerSession* party)
{
    for (const auto& [key, value] : party->machines)
    {
        if (value->isHost)
            return true;
    }
    return false;
}

// 0x826ABB00. Resets the party's state to its defaults.
void Class8214D970_util_826ABB00(MultiplayerSession* party)
{
    party->isJoinPending = 0;
    party->joinSession = {};
    party->forcesJoin = 0;
    party->joinSlots.hasSlots = 0;
    party->joinSlots.publicSlotsTaken = 0;
    party->joinSlots.privateSlotsTaken = 0;
    party->joinSlots.publicSlots = 0;
    party->joinSlots.privateSlots = 0;
    party->joinConstantFlags = 0;
    party->joinVariableFlags = 0;
    party->joinVersion = -1;
    party->joinProbe.reset();
    party->joinUser = 4;
    party->isJoinLost = 0;
}

// 0x826ABB90. Probes the host of the session to join for its slots; once the probe ends, a good answer fills them
// in, and anything else resets the join and has message 41 shown.
void UsesStr_playertwoareyousureguest_helper_826ABB90(MultiplayerSession* party)
{
    if (!party->joinProbe)
    {
        party->joinProbe = QosProbeManager_FindOrCreatePeerProbe(SharedVf0_util_82252B38(), false, &party->joinSession.hostAddress,
                                                           &party->joinSession.sessionId, &party->joinSession.sessionKey);
    }
    const LiveQosProbe* const probe = party->joinProbe.get();
    if (probe->state != 4 && probe->state != 5)
        return;
    if (probe->state == 4 && probe->result == 1 && probe->hasHostData == 1 && probe->slots.hasSlots)
    {
        party->joinSlots.hasSlots = probe->slots.hasSlots;
        party->joinSlots.publicSlotsTaken = probe->slots.publicSlotsTaken;
        party->joinSlots.privateSlotsTaken = probe->slots.privateSlotsTaken;
        party->joinSlots.publicSlots = probe->slots.publicSlots;
        party->joinSlots.privateSlots = probe->slots.privateSlots;
        party->joinConstantFlags = probe->constantFlags;
        party->joinVariableFlags = probe->variableFlags;
        party->joinVersion = probe->protocolVersion;
        party->joinProbe.reset();
        return;
    }
    Class8214D970_util_826ABB00(party);
    party->isJoinLost = 1;
}

// 0x8269E888. Gives a party with no mode and no session a mode 3 session; true when it did.
bool UsesStr_playertwoareyousureguest_helper_8269E888(MultiplayerSession* party)
{
    const bool make = party->mode == 0 && !party->session && party->state == 0;
    if (make)
    {
        party->session = new LiveSession(party->name);
        party->mode = 3;
    }
    return make;
}

// 0x8269EAC8. Like MultiplayerPrompts_util_8268D740, for a mode 1 session.
bool SharedVf0_util_helper_8269EAC8(MultiplayerSession* party)
{
    const bool make = party->mode == 0 && !party->session && g_currentNetworkSettings->hasAddress == 1 && party->state == 0;
    if (make)
    {
        party->session = new LiveSession(party->name);
        party->mode = 1;
    }
    return make;
}

// 0x826A6A38. Deletes every session or search made for the party; each takes itself out of allSearches as it goes.
void Class82150178_util_helper_826A6A38(MultiplayerSession* party)
{
    for (auto it = party->allSearches.begin(); it != party->allSearches.end();)
    {
        MatchSearch* const session = *it++;
        delete session;
    }
}

// 0x82696D78. An idle party in a mode drops its sessions and its idle session wrapper, going back to no mode.
bool Class82150178_util_82696D78(MultiplayerSession* party)
{
    const int32_t mode = party->mode;
    const bool drop = (mode == 1 || mode == 2 || mode == 3) && party->state == 0 && party->session &&
                      party->session->state == 0;
    if (drop)
    {
        Class82150178_util_helper_826A6A38(party);
        delete party->session;
        party->session = nullptr;
        party->mode = 0;
    }
    return drop;
}

// 0x82696B98. The party's 0x12B0 entry of the kind, or null.
NetVoiceRoute* FnTable8211623C_util_82696B98(MultiplayerSession* party, uint32_t kind)
{
    for (NetVoiceRoute* entry : party->voiceRoutes)
    {
        if (entry->kind == kind)
            return entry;
    }
    return nullptr;
}

NetVoiceRoute::NetVoiceRoute(MultiplayerSession* party, const std::string& name) : party(party), name(name) {}

// 0x826B1708
// 0x826B16B0, the deleting destructor
NetVoiceRoute::~NetVoiceRoute() = default;

// 0x826968A0
void UsesStr_live_networkenum_helper_826968A0(MultiplayerSession* party, const std::string& name)
{
    if (FnTable8211623C_util_82696B98(party, 0))
        return;
    void* const block = Mem_Alloc(sizeof(NetVoiceRoute));
    party->voiceRoutes.push_back(block ? new (block) NetVoiceRoute(party, name) : nullptr);
}

// 0x82357230
int32_t Common_util_82357230(MultiplayerObject* object)
{
    LobbyNetFields* const fields = LobbyFields(object);
    return NetObj_IsLocal(object) ? fields->targetLoadState.vf14() : fields->currentLoadState.vf14();
}

// 0x823D7378. The state of the game object's local or remote side.
int32_t WorldHook4_util_823D7378(MultiplayerObject* object)
{
    LevelGameNetFields* const fields = LevelGameFields(object);
    return NetObj_IsLocal(object) ? fields->targetLoadState.vf14() : fields->currentLoadState.vf14();
}

// 0x823D7138. Bit widths from unk_8212207C: has, 3, four 16-bit values, a 24-bit time in ms, then two flags.
void WorldHook4_util_823D7138(PackedNetField* field, bool* has, int32_t* place, int32_t* score, int32_t* pair,
                              float* time, bool* finished, bool* stayed)
{
    static constexpr int32_t kWidths[8] = {1, 3, 16, 16, 16, 24, 1, 1};
    uint8_t bytes[10];
    field->vf15(bytes);
    BitStream stream{0, 0, bytes, sizeof(bytes), bytes, sizeof(bytes)};
    uint32_t values[8];
    for (int i = 0; i < 8; ++i)
        values[i] = static_cast<uint32_t>(BitStream_ReadBitsChecked(&stream, kWidths[i]));
    *place = static_cast<int32_t>(values[1]);
    *score = static_cast<int32_t>(values[2]) - 100;
    pair[0] = static_cast<int32_t>(values[3]) - 100;
    pair[1] = static_cast<int32_t>(values[4]) - 100;
    *has = values[0] != 0;
    *time = static_cast<float>(static_cast<int64_t>(values[5])) * 0.001f;
    *finished = values[6] != 0;
    *stayed = values[7] != 0;
}

// 0x823D6B60. Bit widths from dword_82122040: 1, then 16.
void WorldHook4_util_823D6B60(MultiplayerObject* game, int32_t side, int32_t* place, int32_t* score)
{
    static constexpr int32_t kWidths[2] = {1, 16};
    uint8_t bytes[16];
    LevelGameFields(game)->teamResults[side].vf15(bytes);
    BitStream stream{0, 0, bytes, 3, bytes, 3};
    uint32_t values[2];
    for (int i = 0; i < 2; ++i)
        values[i] = static_cast<uint32_t>(BitStream_ReadBitsChecked(&stream, kWidths[i]));
    *place = static_cast<int32_t>(values[0]);
    *score = static_cast<int32_t>(values[1]) - 100;
}

// 0x823D7D70. Bit widths from unk_821220F4.
void TeamScorerField_util(PackedNetField* field, uint32_t* out)
{
    static constexpr int32_t kWidths[4] = {1, 5, 3, 1};
    uint8_t bytes[16];
    field->vf15(bytes);
    BitStream stream{0, 0, bytes, 2, bytes, 2};
    for (int i = 0; i < 4; ++i)
        out[i] = static_cast<uint32_t>(BitStream_ReadBitsChecked(&stream, kWidths[i]));
}

// 0x823D7E20. Bit widths from unk_821220F4.
void TeamScorerField_util_823D7E20(NetField* field, const uint32_t* values)
{
    static constexpr int32_t kWidths[4] = {1, 5, 3, 1};
    uint8_t bytes[2] = {};
    BitStream stream{0, 0, bytes, 2, bytes, 2};
    for (int i = 0; i < 4; ++i)
        BitStream_WriteBits(&stream, values[i], kWidths[i]);
    NetField_SetBytes2(field, bytes);
}

// 0x824B2B48
uint32_t* Common_util_824B2B48(uint32_t* out, const MultiplayerObject* player)
{
    constexpr uint32_t kOnlineColour = 0xFF80FFFF;
    if (g_isOnline && UIManager_Get()->isInLobby)
        *out = kOnlineColour;
    else if (Multiplayer_IsTeamGame())
        *out = g_playerColours[g_sideColours[player->side]];
    else
        *out = g_playerColours[player->colour];
    return out;
}

// 0x823D7EA8. Bit widths from unk_82122130.
void Unreferenced_helper_823D7EA8(PackedNetField* field, uint32_t* out)
{
    static constexpr int32_t kWidths[3] = {1, 5, 3};
    uint8_t bytes[16];
    field->vf15(bytes);
    BitStream stream{0, 0, bytes, 2, bytes, 2};
    for (int i = 0; i < 3; ++i)
        out[i] = static_cast<uint32_t>(BitStream_ReadBitsChecked(&stream, kWidths[i]));
}

// 0x82699E08
NetworkSettings::NetworkSettings(uint32_t version)
    : protocolVersion(version), messageTypeCode(29, kMessageTypeWeights, true), classCode(20, kNetClassWeights, false)
{
    uint32_t bits = 0;
    for (uint32_t value = unk3C; value; value >>= 1)
        ++bits;
    unk44 = bits;
}

// 0x82D00EE8, the atexit destructor
// 0x824B4118, the deleting destructor
NetworkSettings::~NetworkSettings() {}

// 0x822B51F0. Keys compare by a value built from their fields, or from g_currentNetworkSettings's noClass without
// isValid.
bool NetObjKey_Less(const NetObjKey* a, const NetObjKey* b)
{
    const auto value = [](const NetObjKey* key) {
        if (key->isValid)
            return ((static_cast<uint32_t>(key->classId) << 4 | key->machineSlot) << 9) | key->index;
        return g_currentNetworkSettings->noClass << 13;
    };
    return value(a) < value(b);
}

// 0x8267EE30
bool NetObj_IsLocal(MultiplayerObject* object)
{
    NetFieldBlock* block = object->fields;
    if (!block || !block->owner)
        return false;
    return block->owner->vf4();
}

// 0x82680558
MultiplayerObject* Class821638AC_FindNetObj(PartyNetObjects* objects, const NetObjKey* key)
{
    const auto it = objects->objects.find(*key);
    return it == objects->objects.end() ? nullptr : it->second;
}

// 0x8268EB50
void NetObjID_WriteBits(const NetObjKey* key, MultiplayerSession* party, BitStream* stream)
{
    JoinReplyMsg_util_8268EF30(key->isValid ? key->classId : g_currentNetworkSettings->noClass, stream);
    if (!key->isValid)
        return;
    const uint16_t bits = party->netObjects->classes.at(key->classId).idBits;
    BitStream_WriteBits(stream, key->machineSlot, 4);
    BitStream_WriteBits(stream, key->index, bits);
}

// 0x8268EBE0
void NetObjID_ReadBits(NetObjKey* key, MultiplayerSession* party, BitStream* stream)
{
    key->classId = static_cast<uint16_t>(Common_util_helper_8268EFB8(stream));
    if (key->classId == g_currentNetworkSettings->noClass)
    {
        key->isValid = 0;
        key->machineSlot = 0x8000;
        key->index = 0x8000;
        key->classId = 0x8000;
        return;
    }
    key->isValid = 1;
    key->machineSlot = static_cast<uint16_t>(BitStream_ReadBitsOrZero(stream, 4));
    const uint16_t bits = party->netObjects->classes.at(key->classId).idBits;
    key->index = static_cast<uint16_t>(BitStream_ReadBitsOrZero(stream, bits));
}

// 0x8268ECE0
bool NetObjID_Equals(const NetObjKey* a, const NetObjKey* b)
{
    return a->isValid == b->isValid && a->machineSlot == b->machineSlot && a->classId == b->classId && a->index == b->index;
}

// 0x8268ED58
std::string NetObjID_ToStringWithMachineName(const NetObjKey* key, bool html, MultiplayerSession* party)
{
    char text[512];
    if (key->isValid)
    {
        const std::string& name = party->netObjects->classes.at(key->classId).name;
        if (html)
            std::snprintf(text, sizeof(text), "<font color=blue>NETOBJID</font>{%i, <font color=green>%s</font>, %i}",
                          key->machineSlot, name.c_str(), key->index);
        else
            std::snprintf(text, sizeof(text), "NETOBJID{%i, %s, %i}", key->machineSlot, name.c_str(), key->index);
    }
    else if (html)
        std::snprintf(text, sizeof(text), "<font color=blue>NETOBJID</font>{INVALID}");
    else
        std::snprintf(text, sizeof(text), "NETOBJID{INVALID}");
    return text;
}

// 0x8268EE20
std::string NetObjID_ToString(const NetObjKey* key, bool html)
{
    char text[512];
    if (key->isValid)
    {
        if (html)
            std::snprintf(text, sizeof(text), "<font color=blue>NETOBJID</font>{%i, <font color=green>%i</font>, %i}",
                          key->machineSlot, key->classId, key->index);
        else
            std::snprintf(text, sizeof(text), "NETOBJID{%i, %i, %i}", key->machineSlot, key->classId, key->index);
    }
    else if (html)
        std::snprintf(text, sizeof(text), "<font color=blue>NETOBJID</font>{INVALID}");
    else
        std::snprintf(text, sizeof(text), "NETOBJID{INVALID}");
    return text;
}

// 0x82688848
bool CreateNetObjMsg_shared(MultiplayerSession* party, NetObjKey key)
{
    for (const DeletedNetObject& entry : party->deletedObjects)
    {
        if (NetObjID_Equals(&key, &entry.key))
            return true;
    }
    return false;
}

// 0x82688920
void CreateNetObjMsg_c_vf27_helper(MultiplayerSession* party, NetObjKey key)
{
    if (CreateNetObjMsg_shared(party, key))
        return;
    party->deletedObjects.push_back({SystemClock_GetInstance()->GetSeconds(), key});
}

// 0x8268D740
bool MultiplayerPrompts_util_8268D740(MultiplayerSession* party)
{
    const bool make = party->mode == 0 && !party->session && g_currentNetworkSettings->hasAddress == 1 && party->state == 0;
    if (make)
    {
        party->session = new LiveSession(party->name);
        party->mode = 2;
    }
    return make;
}

// 0x8269E788
void WorldHook4_shared_8269E788(MultiplayerSession* party)
{
    if (party->state < 1 || party->state > 5 || party->isMatchOver)
        return;
    party->isMatchOver = 1;
    for (NetVoiceRoute* entry : party->voiceRoutes)
        NetMachine_util_826B1A58(entry);
}

// 0x826B1A58
void NetMachine_util_826B1A58(NetVoiceRoute* list)
{
    const uint32_t count = list->party->isMatchOver ? 16 : 3;
    std::deque<uint32_t> keys;
    int32_t self = -1;
    for (VoiceRouteMachine& entry : list->machines)
    {
        NetMachine_util_826C1AD0(&entry, count);
        const int32_t key = entry.machine->key;
        keys.push_back(static_cast<uint32_t>(key));
        if (entry.machine->vf4())
            self = key;
    }
    if (self == -1)
        return;
    const uint32_t total = static_cast<uint32_t>(keys.size());
    std::sort(keys.begin(), keys.end());
    for (uint32_t turn = total; turn; --turn)
    {
        const uint32_t front = keys.at(0);
        uint32_t place = 0xFFFFFFFF;
        for (uint32_t i = 0; i < total; ++i)
        {
            if (keys.at(i) == static_cast<uint32_t>(self))
            {
                place = i;
                break;
            }
        }
        auto picks = std::vector<int32_t>(count);
        for (uint32_t j = 0, k = place * count + 1; j < count; ++j, ++k)
        {
            picks.at(j) = -1;
            if (k < total)
                picks.at(j) = static_cast<int32_t>(keys.at(k));
        }
        for (VoiceRouteMachine& entry : list->machines)
        {
            if (static_cast<uint32_t>(entry.machine->key) != front)
                continue;
            for (uint32_t j = 0; j < count; ++j)
            {
                if (picks.at(j) != -1)
                    entry.targets.at(j).machine = Common_util_8268C3F0(list->party, static_cast<uint32_t>(picks.at(j)));
            }
            break;
        }
        keys.pop_front();
        keys.push_back(front);
    }
}

// 0x826C1AD0
void NetMachine_util_826C1AD0(VoiceRouteMachine* entry, uint32_t count)
{
    entry->targets.clear();
    entry->targets.resize(count);
    for (uint32_t i = 0; i < count; ++i)
        entry->targets.at(i).machine = nullptr;
    entry->targetCount = count;
}

// 0x826B1FB0
VoiceRouteMachine* VoiceMsg_util_helper_826B1FB0(NetVoiceRoute* route, NetMachine* machine)
{
    for (VoiceRouteMachine& entry : route->machines)
    {
        if (entry.machine == machine)
            return &entry;
    }
    return nullptr;
}

// 0x826940B8
MultiplayerObject* VoiceMsg_util_helper(MultiplayerSession* party, NetMachine* machine, uint8_t user)
{
    for (const auto& [key, object] : party->netObjects->objectsByClass.at(1))
    {
        if (MultiplayerPrompts_util_helper_82692D20(object) == user && object->fields->owner == machine)
            return object;
    }
    return nullptr;
}

// 0x826B18C8
void VoiceMsg_util(NetVoiceRoute* route, NetMachine* machine, uint8_t user, const uint8_t* data, uint32_t count)
{
    constexpr uint32_t kPacketBytes = 10;
    if (!route->party->localMachine)
        return;
    VoiceRouteMachine* const entry = VoiceMsg_util_helper_826B1FB0(route, machine);
    if (!entry)
        return;
    for (uint32_t i = 0; i < entry->targetCount; ++i)
    {
        VoiceTarget& target = entry->targets.at(i);
        if (!target.machine)
            continue;
        for (uint32_t j = 0; j < count; ++j)
        {
            PartyVoicePacket packet;
            packet.userIndex = user;
            if (data)
                std::memcpy(packet.bytes, data + j * kPacketBytes, kPacketBytes);
            target.packets.push_back(packet);
        }
    }
    MultiplayerObject* const player = VoiceMsg_util_helper(route->party, machine, user);
    if (!player)
        return;
    VoiceTalker* const talker = FnTable82166A18_util(Common_util_8226C170(), player);
    if (!talker)
        return;
    VoiceTalker* const remote = talker->vf2();
    if (!remote)
        return;
    for (uint32_t j = 0; j < count; ++j)
    {
        VoicePacket packet;
        LocalVoiceTalker_util_826B7C98(&packet, route, data + j * kPacketBytes, false);
        if (remote->isRegistered == 1)
            remote->queuedPackets.push_back(packet);
    }
}

// 0x826BE638
// 0x826BE690 is its deleting form.
VoiceMsg_c::~VoiceMsg_c() = default;

// 0x826C21E8, shared
int32_t VoiceMsg_c::vf1()
{
    return 20;
}

// 0x826C2318
void VoiceMsg_c::vf20(BitStream* stream)
{
    BitStream_WriteBits(stream, senderSlot, 4);
    BitStream_WriteBits(stream, routeKind, 2);
    for (const PartyVoicePacket& packet : packets)
    {
        BitStream_WriteBits(stream, 1, 1);
        BitStream_WriteBits(stream, packet.userIndex, 2);
    }
    BitStream_WriteBits(stream, 0, 1);
}

// 0x826C21F0
void VoiceMsg_c::vf21(BitStream* stream)
{
    senderSlot = BitStream_ReadBitsOrZero(stream, 4);
    routeKind = BitStream_ReadBitsOrZero(stream, 2);
    while (BitStream_ReadBitsOrZero(stream, 1))
    {
        PartyVoicePacket packet;
        packet.userIndex = BitStream_ReadBitsOrZero(stream, 2);
        packets.push_back(packet);
    }
}

// 0x826C2518
void VoiceMsg_c::vf22(BitStream* stream)
{
    for (const PartyVoicePacket& packet : packets)
        BitStream_WriteBytes(stream, packet.bytes, sizeof(packet.bytes));
}

// 0x826C2428
void VoiceMsg_c::vf23(BitStream* stream)
{
    for (PartyVoicePacket& packet : packets)
        BitStream_ReadBytes(stream, packet.bytes, sizeof(packet.bytes));
}

// 0x826C25F0
std::string VoiceMsg_c::vf24(int32_t unk)
{
    std::ostringstream text;
    text << "VoiceMsg_c - slot=" << static_cast<unsigned long>(senderSlot)
         << ", channelId=" << static_cast<unsigned long>(routeKind)
         << ", num packets=" << static_cast<unsigned long>(packets.size());
    return text.str();
}

// 0x826C26A8
bool VoiceMsg_c::vf27()
{
    for (const PartyVoicePacket& packet : packets)
    {
        NetVoiceRoute* const route = FnTable8211623C_util_82696B98(party, 0);
        if (!route)
            continue;
        if (NetMachine* const machine = Common_util_8268C498(party, senderSlot))
            VoiceMsg_util(route, machine, static_cast<uint8_t>(packet.userIndex), packet.bytes, 1);
    }
    return true;
}

// 0x826BF6D0
NetMessage* VoiceMsg_c_Create()
{
    return new VoiceMsg_c;
}

// 0x821C9FC0
void SharedVf0_util_helper(NetVoiceRoute* route)
{
    constexpr size_t kPacketsPerMessage = 10;
    for (VoiceRouteMachine& entry : route->machines)
    {
        for (uint32_t i = 0; i < entry.targetCount; ++i)
        {
            VoiceTarget& target = entry.targets.at(i);
            if (!target.machine)
                continue;
            VoiceMsg_c* message = nullptr;
            while (!target.packets.empty())
            {
                if (!message)
                {
                    message = new VoiceMsg_c;
                    message->senderSlot = entry.machine->peerSlot;
                    message->routeKind = route->kind;
                }
                message->packets.push_back(target.packets.front());
                target.packets.pop_front();
                if (message->packets.size() >= kPacketsPerMessage)
                {
                    Common_util_8269B890(route->party, message, Common_util_8268C608(target.machine));
                    message = nullptr;
                }
            }
            if (message)
                Common_util_8269B890(route->party, message, Common_util_8268C608(target.machine));
        }
    }
}

namespace
{
constexpr int64_t kSyncTimeBias = 100000; // added to the requester's send time on the wire
constexpr int32_t kSyncTimeBits = 30;

bool IsLocalHost(const MultiplayerSession* party)
{
    return party->localMachine && party->localMachine->isHost;
}
} // namespace

// 0x826C1668, shared
SyncTimeMsg_c::~SyncTimeMsg_c() = default;

// 0x826C13C8
int32_t SyncTimeMsg_c::vf1()
{
    return 23;
}

// 0x826C13D0. A reply sends the request's time plus how long it was held, then the host's clock.
void SyncTimeMsg_c::vf20(BitStream* stream)
{
    const uint64_t now = Class82166918_util() / 1000u;
    BitStream_WriteBits(stream, isRequest != 0, 1);
    if (isRequest)
    {
        requestTime = static_cast<int64_t>(now);
        BitStream_WriteBits(stream, static_cast<uint32_t>(now), kSyncTimeBits);
        return;
    }
    const int64_t held = static_cast<int32_t>(static_cast<int32_t>(now) - static_cast<int32_t>(requestArrivalTime));
    BitStream_WriteBits(stream, static_cast<uint32_t>(held + requestTime + kSyncTimeBias), kSyncTimeBits);
    const uint64_t clock = WorldHook4_util_8269EFA0(&party->clock) / 1000u;
    BitStream_WriteBits(stream, static_cast<uint32_t>(clock), kSyncTimeBits);
}

// 0x826C14F0
void SyncTimeMsg_c::vf21(BitStream* stream)
{
    const uint64_t now = Class82166918_util() / 1000u;
    isRequest = BitStream_ReadBool(stream);
    if (isRequest)
    {
        requestTime = BitStream_ReadBitsOrZero(stream, kSyncTimeBits);
        replyArrivalTime = -1;
        requestArrivalTime = static_cast<int64_t>(now);
        hostTime = -1;
        return;
    }
    const uint32_t sent = BitStream_ReadBitsOrZero(stream, kSyncTimeBits);
    replyArrivalTime = static_cast<int64_t>(now);
    requestTime = static_cast<int64_t>(sent) - kSyncTimeBias;
    hostTime = BitStream_ReadBitsOrZero(stream, kSyncTimeBits);
    requestArrivalTime = -1;
}

// 0x826C1630
std::string SyncTimeMsg_c::vf24(int32_t unk)
{
    return "SyncTimeMsg_c";
}

// 0x826C11F0. The host's clock is taken to be half a round trip old when it arrives.
bool SyncTimeMsg_c::vf27()
{
    if (isRequest)
    {
        auto* const reply = new SyncTimeMsg_c;
        reply->isRequest = 0;
        reply->requestTime = requestTime;
        reply->replyArrivalTime = -1;
        reply->hostTime = -1;
        reply->requestArrivalTime = static_cast<int64_t>(Class82166918_util() / 1000u);
        Common_util_823DF0A0(reply, -1);
        Common_util_8269B890(party, reply, peer);
        return true;
    }
    if (IsLocalHost(party))
        return true;
    const int64_t offset = ((replyArrivalTime - requestTime) / 2 + hostTime - replyArrivalTime) * 1000;
    PartyClock& clock = party->clock;
    if (IsLocalHost(clock.party))
        return true;
    // A PC that was loading while the answer waited can't tell the host's time from it, so it asks again.
    constexpr int64_t kSlowAnswer = 500;
    constexpr int32_t kMostSlowAnswers = 8;
    if (replyArrivalTime - requestTime > kSlowAnswer && clock.slowAnswers < kMostSlowAnswers)
    {
        ++clock.slowAnswers;
        JoinReplyMsg_util_8269ED90(&clock, true);
        return true;
    }
    clock.slowAnswers = 0;
    if (!clock.isSynced)
    {
        clock.offset = offset;
        clock.pendingCorrection = 0;
        clock.isSynced = 1;
        clock.lastFoldTime = 0;
        return true;
    }
    clock.pendingCorrection = offset - clock.offset;
    clock.lastFoldTime = Class82166918_util();
    return true;
}

// 0x826BF920
NetMessage* SyncTimeMsg_c_Create()
{
    return new SyncTimeMsg_c;
}

// 0x8269ED90
void JoinReplyMsg_util_8269ED90(PartyClock* clock, bool force)
{
    MultiplayerSession* const party = clock->party;
    const int32_t state = party->state;
    if (state < 1 || state > 5 || state == 2 || IsLocalHost(party))
        return;
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    if (!force && static_cast<uint32_t>(now - clock->lastAskTime) <= 2500)
        return;
    auto* const request = new SyncTimeMsg_c;
    Common_util_823DF0A0(request, -1);
    Common_util_8269B890(party, request, Common_util_8268C608(Common_util_8268C6B8(party)));
    clock->lastAskTime = now;
}

// 0x8267BB18
void Common_util_8267BB18(MultiplayerObject* object)
{
    if (NetObj_IsLocal(object))
    {
        for (const auto& [key, peer] : object->party->links)
        {
            if (peer->linkState == 1)
                ObjectFieldCodec_util_8267CDE8(object, peer);
        }
    }
    object->unk5D = 1;
    object->tellsLinks = 1;
}

// 0x8267CDE8
void ObjectFieldCodec_util_8267CDE8(MultiplayerObject* object, NetMachine* peer)
{
    object->createAcked[peer->peerSlot] = false;
    auto* const block = reinterpret_cast<NetFieldBlock*>(object->vf2());
    NetFieldBlockDesc* const descs = block->descs;
    if (descs->clearsPeerStates)
    {
        const uint32_t count = descs->fieldCount;
        for (uint32_t i = 0; i < count; ++i)
        {
            if (!descs->fields[i]->bypassesDirtyList)
                continue;
            NetField* const field = i < block->descs->fieldCount ? block->fields[i] : nullptr;
            NetFieldOwner* const owner = field->owner;
            if (owner && owner->vf1())
                owner->vf1()->updateCounts[peer->peerSlot] = 0;
        }
        block->peersGetUpdates[peer->peerSlot] = 0;
    }
    auto* const message = new CreateNetObjMsg_c(object, peer->key, true);
    Common_util_823DF0A0(message, 1000);
    Common_util_8269B890(object->party, message, Common_util_8268C608(peer));
}

void* NetFieldState::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void NetFieldState::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x826ADD18
NetFieldState::NetFieldState(MultiplayerSession* party, int32_t peer, BitStream* stream, NetFieldDesc* desc)
    : party(party), desc(desc), peer(peer)
{
    desc->vf2(party, stream, &fieldValue);
}

// 0x8267A9F0
NetFieldState::~NetFieldState()
{
    Class82116C18_Dtor(&fieldValue);
}

// 0x826ADCF0
void NetFieldState::vf1(BitStream* stream)
{
    desc->vf1(party, stream, &fieldValue);
}

// 0x8268EF30
void JoinReplyMsg_util_8268EF30(uint32_t value, BitStream* stream)
{
    const uint32_t start = 8 * stream->byteOffset + stream->bitOffset;
    HuffmanTree* const tree = &g_currentNetworkSettings->classCode;
    HuffmanSymbol symbol;
    HuffmanTree_EncodeSymbol(tree, Common_util_82696E60(&symbol, tree, value), stream);
    ++g_netValueCount;
    g_netValueBits += 8 * stream->byteOffset + stream->bitOffset - start;
}

// 0x8268EFB8
uint32_t Common_util_helper_8268EFB8(BitStream* stream)
{
    HuffmanTree* const tree = &g_currentNetworkSettings->classCode;
    const auto* const leaf = static_cast<HuffmanLeaf*>(HuffmanTree_DecodeSymbol(tree, tree->root, stream));
    HuffmanSymbol symbol;
    return Common_util_82696E60(&symbol, tree, leaf->symbol)->symbol;
}

// 0x82688688. Puts the field at the front of the party's dirty list unless it's on it already.
void WorldHook4_util_82688688(MultiplayerSession* party, NetField* field)
{
    if (field->nextDirty || field->previousDirty || party->dirtyFields == field)
        return;
    field->nextDirty = party->dirtyFields;
    if (party->dirtyFields)
        party->dirtyFields->previousDirty = field;
    party->dirtyFields = field;
}

namespace
{
constexpr uint32_t kSendWhole = 3;

uint32_t LocalPeer(const NetField* field)
{
    return field->party->localMachine->peerSlot;
}

// Every peer gets the field whole: the block's per peer words are cleared and its bytes set, and every field of
// the description's root chain marks each peer with kSendWhole.
void SendWhole(NetField* field)
{
    NetFieldBlock* const block = field->block;
    for (int i = 0; i < kNetPeers; ++i)
    {
        block->updateWaits[i] = 0;
        block->peersGetUpdates[i] = 1;
    }
    const NetFieldDesc* desc = field->desc;
    while (desc->parent)
        desc = desc->parent;
    for (; desc; desc = desc->next)
    {
        NetField* const sibling = desc->index < block->descs->fieldCount ? block->fields[desc->index] : nullptr;
        NetFieldOwner* const owner = sibling->owner;
        NetFieldPeers* const peers = owner ? owner->vf1() : nullptr;
        for (uint32_t& state : peers->updateCounts)
            state = kSendWhole;
    }
}

// The template of the scalar sets: the owning side sets the value and sends it, a direct side only sets it, and
// any other side queues it for this machine's peer slot.
template <typename T>
void SetScalar(NetField* field, T value)
{
    NetFieldOwner* const owner = field->owner;
    if (owner && owner->vf1())
    {
        T& stored = *reinterpret_cast<T*>(&field->current.contents);
        if (value == stored)
            return;
        field->vf9();
        stored = value;
        field->vf11();
        if (field->desc->bypassesDirtyList)
            SendWhole(field);
        else
            WorldHook4_util_82688688(field->party, field);
        return;
    }
    if (owner && owner->vf3())
    {
        T& stored = *reinterpret_cast<T*>(&field->current.contents);
        if (value == stored)
            return;
        field->vf9();
        stored = value;
    }
    else
    {
        NetFieldPending* const pending = owner ? owner->vf4() : nullptr;
        if (!pending)
            return;
        T& stored = *reinterpret_cast<T*>(&pending->peerValues.contents[LocalPeer(field)]);
        if (value == stored)
            return;
        field->vf9();
        stored = value;
    }
    field->vf11();
    if (!field->desc->bypassesDirtyList)
        WorldHook4_util_82688688(field->party, field);
}

const uint8_t* ValueBytes(const NetFieldValue* value)
{
    return value->byteCount > 4 ? Caff_Pointer(value->contents) : reinterpret_cast<const uint8_t*>(&value->contents);
}

const uint8_t* PeerBytes(const NetFieldPeerValues* values, uint32_t peer)
{
    return values->byteCount > 4 ? Caff_Pointer(values->contents[peer])
                             : reinterpret_cast<const uint8_t*>(&values->contents[peer]);
}

// Compares up to the first byte that differs, as the Xbox does.
bool SameBytes(const uint8_t* a, const uint8_t* b, size_t count)
{
    return std::memcmp(a, b, count) == 0;
}

// The template of the byte array sets, count bytes at a time.
void SetBytes(NetField* field, const uint8_t* bytes, size_t count)
{
    NetFieldOwner* const owner = field->owner;
    if (owner && owner->vf1())
    {
        if (SameBytes(bytes, ValueBytes(&field->current), count))
            return;
        field->vf9();
        memcpy_wrapper_822B7F20(&field->current, bytes);
        field->vf11();
        if (field->desc->bypassesDirtyList)
            SendWhole(field);
        else
            WorldHook4_util_82688688(field->party, field);
        return;
    }
    if (owner && owner->vf3())
    {
        if (SameBytes(bytes, ValueBytes(&field->current), count))
            return;
        field->vf9();
        memcpy_wrapper_822B7F20(&field->current, bytes);
    }
    else
    {
        NetFieldPending* const pending = owner ? owner->vf4() : nullptr;
        if (!pending)
            return;
        const uint32_t peer = LocalPeer(field);
        if (SameBytes(bytes, PeerBytes(&pending->peerValues, peer), count))
            return;
        field->vf9();
        WorldHook4_util_822B7E38(&pending->peerValues, peer, bytes);
    }
    field->vf11();
    if (!field->desc->bypassesDirtyList)
        WorldHook4_util_82688688(field->party, field);
}
} // namespace

// 0x8235EDD8
const uint8_t* SharedVf14_util_8235EDD8(const NetField* field, const NetMachine* local)
{
    NetFieldOwner* const owner = field->owner;
    if (owner && owner->vf4())
        return PeerBytes(&owner->vf4()->peerValues, local->peerSlot);
    if (owner && owner->vf5())
        return PeerBytes(&owner->vf5()->peerValues, local->peerSlot);
    return ValueBytes(&field->current);
}

// 0x82356F28. The party is only read when the owner keeps values per peer.
const uint8_t* SharedVf16_util(const NetField* field)
{
    NetFieldOwner* const owner = field->owner;
    if ((owner && owner->vf4()) || (owner && owner->vf5()))
        return SharedVf14_util_8235EDD8(field, field->party->localMachine);
    return ValueBytes(&field->current);
}

// 0x82686AD0
void NetField_SetBool(NetField* field, bool value)
{
    SetScalar<uint8_t>(field, value ? 1 : 0);
}

// 0x8268FC18. Values outside the description's range are dropped.
void NetField_SetByteInRange(NetField* field, uint8_t value)
{
    if (value < field->desc->minByte || value > field->desc->maxByte)
        return;
    SetScalar<uint8_t>(field, value);
}

// 0x8268FF48. Values outside the description's range are dropped.
void NetField_SetUIntInRange(NetField* field, uint32_t value)
{
    if (value < field->desc->minWord || value > field->desc->maxWord)
        return;
    SetScalar<uint32_t>(field, value);
}

// 0x8268BBA8
void RefPtr_AssignRaw(uint32_t* slot, NetFieldCounted* object)
{
    auto* const old = reinterpret_cast<NetFieldCounted*>(Caff_Pointer(*slot));
    if (old && --old->referenceCount == 0)
        old->vf4(1);
    if (object)
        ++object->referenceCount;
    *slot = Caff_Address(object);
}

namespace
{
void ReleaseCounted(uint32_t* slot)
{
    auto* const old = reinterpret_cast<NetFieldCounted*>(Caff_Pointer(*slot));
    if (old && --old->referenceCount == 0)
        old->vf4(1);
    *slot = 0;
}
} // namespace

// 0x826871A8
void Common_util_helper_826871A8(NetFieldPeerValues* values, uint32_t peer, NetFieldCounted* object)
{
    ReleaseCounted(&values->contents[peer]);
    RefPtr_AssignRaw(&values->contents[peer], object);
}

// 0x82686E58
void NetField_SetRefPtr(NetField* field, NetFieldCounted* object)
{
    NetFieldOwner* const owner = field->owner;
    uint32_t* const stored = &field->current.contents;
    if (owner && owner->vf1())
    {
        if (object != reinterpret_cast<NetFieldCounted*>(Caff_Pointer(*stored)))
        {
            field->vf9();
            ReleaseCounted(stored);
            RefPtr_AssignRaw(stored, object);
            field->vf11();
            if (field->desc->bypassesDirtyList)
                SendWhole(field);
            else
                WorldHook4_util_82688688(field->party, field);
        }
    }
    else if (owner && owner->vf3())
    {
        if (object != reinterpret_cast<NetFieldCounted*>(Caff_Pointer(*stored)))
        {
            field->vf9();
            ReleaseCounted(stored);
            RefPtr_AssignRaw(stored, object);
            field->vf11();
            if (!field->desc->bypassesDirtyList)
                WorldHook4_util_82688688(field->party, field);
        }
    }
    else if (NetFieldPending* const pending = owner ? owner->vf4() : nullptr)
    {
        const uint32_t peer = LocalPeer(field);
        if (object != reinterpret_cast<NetFieldCounted*>(Caff_Pointer(pending->peerValues.contents[peer])))
        {
            field->vf9();
            Common_util_helper_826871A8(&pending->peerValues, peer, object);
            field->vf11();
            if (!field->desc->bypassesDirtyList)
                WorldHook4_util_82688688(field->party, field);
        }
    }
    if (--object->referenceCount == 0)
        object->vf4(1);
}

// 0x82361E38, the deleting destructor
// 0x82361E90. A kind 8 value releases its object as RefPtr_AssignRaw (0x8268BBA8) does with null.
void Class82116C18_Dtor(NetFieldValue* value)
{
    if (value->kind == 7)
    {
        if (value->byteCount > 4 && value->contents)
            Mem_Free(Caff_Pointer(value->contents));
        value->contents = 0;
    }
    else if (value->kind == 8)
    {
        auto* const object = reinterpret_cast<NetFieldCounted*>(Caff_Pointer(value->contents));
        if (object && --object->referenceCount == 0)
            object->vf4(1);
        value->contents = 0;
    }
}

// 0x822B7F20. Up to four bytes are kept in the word, more at its address.
void memcpy_wrapper_822B7F20(NetFieldValue* value, const uint8_t* bytes)
{
    if (value->byteCount > 4)
    {
        std::memcpy(Caff_Pointer(value->contents), bytes, value->byteCount);
        return;
    }
    uint32_t word = 0;
    std::memcpy(&word, bytes, value->byteCount);
    value->contents = word;
}

// 0x822B7E38. Likewise for the peer's slot.
void WorldHook4_util_822B7E38(NetFieldPeerValues* values, uint32_t peer, const uint8_t* bytes)
{
    if (values->byteCount > 4)
    {
        std::memcpy(Caff_Pointer(values->contents[peer]), bytes, values->byteCount);
        return;
    }
    uint32_t word = 0;
    std::memcpy(&word, bytes, values->byteCount);
    values->contents[peer] = word;
}

// 0x822B5270
void EntityAvatarTerroriumMudMonster_util_822B5270(NetField* field, const uint8_t* bytes)
{
    SetBytes(field, bytes, 1);
}

// 0x82696558
void NetField_SetBytes1(NetField* field, const uint8_t* bytes)
{
    SetBytes(field, bytes, 1);
}

// 0x823D8328
void NetField_SetBytes2(NetField* field, const uint8_t* bytes)
{
    SetBytes(field, bytes, 2);
}

// 0x823D7FD8
void NetField_SetBytes3(NetField* field, const uint8_t* bytes)
{
    SetBytes(field, bytes, 3);
}

// 0x8250A238
void NetField_SetBytes4(NetField* field, const uint8_t* bytes)
{
    SetBytes(field, bytes, 4);
}

// 0x823D89C8
void NetField_SetBytes5(NetField* field, const uint8_t* bytes)
{
    SetBytes(field, bytes, 5);
}

// 0x822B5F98
void WorldHook4_util_822B5F98(NetField* field, const uint8_t* bytes)
{
    SetBytes(field, bytes, 6);
}

// 0x826944F8
void NetField_SetBytes8(NetField* field, const uint8_t* bytes)
{
    SetBytes(field, bytes, 8);
}

// 0x823D8678
void NetField_SetBytes10(NetField* field, const uint8_t* bytes)
{
    SetBytes(field, bytes, 10);
}

// 0x82694840
void NetField_SetBytes16(NetField* field, const uint8_t* bytes)
{
    SetBytes(field, bytes, 16);
}

// 0x824D11A8
void NetField_SetBytes62(NetField* field, const uint8_t* bytes)
{
    SetBytes(field, bytes, 62);
}

// 0x824CF2E8
void NetField_SetBytes64(NetField* field, const uint8_t* bytes)
{
    SetBytes(field, bytes, 64);
}

// 0x822B42E8. Bit widths from unk_82110B54; a set sign bit is positive.
void NetField_ReadPosition(NetField* field, float* out)
{
    static constexpr int32_t kWidths[6] = {1, 15, 1, 15, 1, 15};
    constexpr float kUnit = 0.03125f;
    uint8_t bytes[16];
    field->vf15(bytes);
    BitStream stream{0, 0, bytes, 6, bytes, 6};
    int32_t values[6];
    for (int i = 0; i < 6; ++i)
        values[i] = static_cast<int32_t>(BitStream_ReadBitsChecked(&stream, kWidths[i]));
    out[2] = static_cast<float>((2 * values[4] - 1) * values[5]) * kUnit;
    out[1] = static_cast<float>((2 * values[2] - 1) * values[3]) * kUnit;
    out[0] = static_cast<float>((2 * values[0] - 1) * values[1]) * kUnit;
}

// 0x822B2200. Bit widths from unk_82110BCC, one each.
void NetObj_WriteStateBits(MultiplayerObject* object, bool isGone, bool isHidden, bool vanishes, bool showsScore)
{
    const uint32_t values[4] = {isHidden ? 1u : 0u, vanishes ? 1u : 0u, isGone ? 1u : 0u, showsScore ? 1u : 0u};
    uint8_t bytes[16];
    bytes[0] = 0;
    BitStream stream{0, 0, bytes, 1, bytes, 1};
    for (const uint32_t value : values)
        BitStream_WriteBits(&stream, value, 1);
    EntityAvatarTerroriumMudMonster_util_822B5270(&static_cast<AvatarNetFields*>(object->fields)->hide, bytes);
}

// 0x8269EF28
uint64_t Class82166918_util()
{
    const uint64_t now = SystemClock_GetInstance()->GetMicroseconds();
    static const uint64_t s_start = now; // 0x82E2DE50
    return now - s_start;
}

// 0x8269EFA0. Each call moves at most half the time since the last into the offset.
uint64_t WorldHook4_util_8269EFA0(PartyClock* clock)
{
    const uint64_t now = Class82166918_util();
    if (clock->pendingCorrection != 0)
    {
        int64_t step = static_cast<int64_t>(now - clock->lastFoldTime) / 2;
        clock->lastFoldTime = now;
        if (step != 0)
        {
            if (clock->pendingCorrection > 0)
            {
                step = std::min(step, clock->pendingCorrection);
                clock->pendingCorrection -= step;
                clock->offset += step;
            }
            else
            {
                step = std::min(step, -clock->pendingCorrection);
                clock->pendingCorrection += step;
                clock->offset -= step;
            }
        }
    }
    clock->lastTime = static_cast<uint64_t>(clock->offset) + now;
    return clock->lastTime;
}

// 0x823D6860
void WorldHook4_util_823D6860(MultiplayerObject* game)
{
    const uint64_t milliseconds = WorldHook4_util_8269EFA0(&game->party->clock) / 1000u;
    uint32_t delay = static_cast<uint32_t>(static_cast<int64_t>(WorldHook4_util_82672E68(WorldHook4_util())));
    if (delay <= 2500)
        delay = 2500;
    if (delay > 4000)
        delay = 4000;
    NetField_SetUIntInRange(&LevelGameFields(game)->startSyncTime, static_cast<uint32_t>(milliseconds) + delay);
}

// 0x823D6900. With a start time set, whether the party clock has reached it; without one, whether any player's
// 0x36C field is set.
bool WorldHook4_util_823D6900(MultiplayerObject* game)
{
    MultiplayerSession* const party = game->party;
    const auto start = static_cast<uint32_t>(LevelGameFields(game)->startSyncTime.vf14());
    if (start)
        return WorldHook4_util_8269EFA0(&party->clock) / 1000u >= start;
    MultiplayerObjectCursor cursor;
    for (Common_util_823D7F58(&cursor); !Common_util_82267030(&cursor); ++cursor.current)
    {
        if (static_cast<uint8_t>(SlavePlayerFields(cursor.current->second)->hasStartedChallenge.vf14()))
            return true;
    }
    return false;
}

namespace
{
constexpr int32_t kRoundWidths[2] = {5, 30};                   // unk_821220B8
constexpr int32_t kScoreWidths[8] = {1, 3, 16, 16, 16, 24, 1, 1}; // unk_8212207C

// The game's round and its start time, from the round field.
void ReadRound(MultiplayerObject* game, uint32_t* values)
{
    uint8_t bytes[16];
    LevelGameFields(game)->challengeGroup.vf15(bytes);
    BitStream stream{0, 0, bytes, 5, bytes, 5};
    for (int i = 0; i < 2; ++i)
        values[i] = BitStream_ReadBitsOrZero(&stream, kRoundWidths[i]);
}
} // namespace

// 0x824B2D08. The score and the pair go 100 up, 16 bits each.
void WorldHook4_helper_824B2D08(MultiplayerObject* player, int32_t score, const int32_t* pair)
{
    static constexpr int32_t kWidths[3] = {16, 16, 16}; // unk_82141FA4
    const uint32_t values[3] = {static_cast<uint32_t>(score + 100), static_cast<uint32_t>(pair[0] + 100),
                                static_cast<uint32_t>(pair[1] + 100)};
    uint8_t bytes[6] = {};
    BitStream stream{0, 0, bytes, 6, bytes, 6};
    for (int i = 0; i < 3; ++i)
        BitStream_WriteBits(&stream, values[i], kWidths[i]);
    WorldHook4_util_822B5F98(&SlavePlayerFields(player)->playerScore, bytes);
}

// 0x823D6A18. Packs the player value's result behind a set bit; the Xbox ignores unused.
void WorldHook4_helper_823D6A18(MultiplayerObject* game, uint32_t value, int32_t place, int32_t score,
                                const int32_t* pair, float time, bool unused, bool finished, bool active)
{
    (void)unused;
    uint32_t ms = static_cast<uint32_t>(static_cast<int64_t>(time * 1000.0f));
    if (ms > 0xFFFFFF)
        ms = 0xFFFFFF;
    const uint32_t values[8] = {1,
                                static_cast<uint32_t>(place),
                                static_cast<uint32_t>(score + 100),
                                static_cast<uint32_t>(pair[0] + 100),
                                static_cast<uint32_t>(pair[1] + 100),
                                ms,
                                finished ? 1u : 0u,
                                active ? 1u : 0u};
    uint8_t bytes[10] = {};
    BitStream stream{0, 0, bytes, 10, bytes, 10};
    for (int i = 0; i < 8; ++i)
        BitStream_WriteBits(&stream, values[i], kScoreWidths[i]);
    NetField_SetBytes10(&LevelGameFields(game)->playerResults[value], bytes);
}

// 0x823D6C60. Sets the round and when it starts: now, or later by the slowest link clamped to 1 to 4 seconds.
void WorldHook4_shared(MultiplayerObject* game, uint32_t round, bool now)
{
    uint32_t start = static_cast<uint32_t>(WorldHook4_util_8269EFA0(&game->party->clock) / 1000u);
    if (!now)
    {
        uint32_t delay = static_cast<uint32_t>(static_cast<int64_t>(WorldHook4_util_82672E68(WorldHook4_util())));
        if (delay <= 1000)
            delay = 1000;
        if (delay > 4000)
            delay = 4000;
        start += delay;
    }
    const uint32_t values[2] = {round, start};
    uint8_t bytes[5] = {};
    BitStream stream{0, 0, bytes, 5, bytes, 5};
    for (int i = 0; i < 2; ++i)
        BitStream_WriteBits(&stream, values[i], kRoundWidths[i]);
    NetField_SetBytes5(&LevelGameFields(game)->challengeGroup, bytes);
}

// 0x823D6D68. Takes a later round once its start time comes, or a player's later round at once; the local game
// object then passes that on.
uint32_t WorldHook4_helper_823D6D68(MultiplayerObject* game)
{
    uint32_t values[2];
    ReadRound(game, values);
    if (values[0] > game->side)
    {
        if (WorldHook4_util_8269EFA0(&game->party->clock) / 1000u >= values[1])
            game->side = values[0];
        return game->side;
    }
    bool raised = false;
    MultiplayerObjectCursor cursor;
    for (Common_util_823D7F58(&cursor); !Common_util_82267030(&cursor); ++cursor.current)
    {
        const auto round = static_cast<uint8_t>(SlavePlayerFields(cursor.current->second)->challengeGroup.vf14());
        if (round > game->side)
        {
            game->side = round;
            raised = true;
            break;
        }
    }
    if (NetObj_IsLocal(game) && raised)
        WorldHook4_shared(game, game->side, true);
    return game->side;
}

// 0x823D6FD0. Packs a set bit, the level's roundIndex and the winner into the finish field.
void WorldHook4_helper_823D6FD0(MultiplayerObject* game, int32_t winner)
{
    static constexpr int32_t kWidths[3] = {1, 5, 3}; // unk_82122130
    const uint32_t values[3] = {1, static_cast<uint32_t>(static_cast<LevelGameObject*>(game)->gameLevel->roundIndex),
                                static_cast<uint32_t>(winner)};
    uint8_t bytes[2] = {};
    BitStream stream{0, 0, bytes, 2, bytes, 2};
    for (int i = 0; i < 3; ++i)
        BitStream_WriteBits(&stream, values[i], kWidths[i]);
    NetField_SetBytes2(&LevelGameFields(game)->awardPoints, bytes);
}

// 0x8267A460. Whether the two peers' values match, by the kind.
bool WorldHook4_util_8267A460(const NetFieldPeerValues* a, uint32_t peerA, const NetFieldPeerValues* b,
                              uint32_t peerB)
{
    const uint32_t kind = a->kind;
    if (kind != b->kind || kind > 8)
        return false;
    const uint32_t& left = a->contents[peerA];
    const uint32_t& right = b->contents[peerB];
    switch (kind)
    {
    case 0:
    case 1:
    case 2:
        return *reinterpret_cast<const uint8_t*>(&right) == *reinterpret_cast<const uint8_t*>(&left);
    case 5:
        return *reinterpret_cast<const float*>(&left) == *reinterpret_cast<const float*>(&right);
    case 7:
        if (a->byteCount != b->byteCount)
            return false;
        if (a->byteCount <= 4)
            return right == left;
        return std::memcmp(PeerBytes(a, peerA), PeerBytes(b, peerB), a->byteCount) == 0;
    default:
        return right == left;
    }
}

// 0x826778E0. The peer's bit in the owner's vf1 or vf5 block.
bool WorldHook4_util_826778E0(NetField* field, NetMachine* machine)
{
    NetFieldOwner* const owner = field->owner;
    const uint8_t* bits;
    if (owner && owner->vf1())
        bits = owner->vf1()->pendingPeers;
    else if (owner && owner->vf5())
        bits = owner->vf5()->pendingPeers;
    else
        return false;
    const uint32_t peer = machine->peerSlot;
    return (bits[peer / 8] & (1 << (peer % 8))) != 0;
}

// 0x82679468. Whether the machine has the field's value: always for the local one.
bool WorldHook4_util_82679468(NetField* field, NetMachine* machine)
{
    NetFieldOwner* const owner = field->owner;
    if (owner && owner->vf1())
    {
        NetFieldPeers* const peers = owner->vf1();
        if (machine->vf4())
            return true;
        const uint32_t peer = machine->peerSlot;
        if (WorldHook4_util_826778E0(field, machine))
            return false;
        return peers->vf23(peer, &field->current);
    }
    if (!owner || !owner->vf5())
        return false;
    NetFieldOwnerValues* const values = owner->vf5();
    if (machine->vf4())
        return true;
    const uint32_t peer = machine->peerSlot;
    if (WorldHook4_util_826778E0(field, machine))
        return false;
    return WorldHook4_util_8267A460(&values->sentValues, peer, &values->peerValues, peer);
}

// 0x82679718. Whether every machine in the field's party has its value.
bool Common_util_82679718(NetField* field)
{
    for (const auto& [key, machine] : field->party->machines)
    {
        if (!WorldHook4_util_82679468(field, machine))
            return false;
    }
    return true;
}

// 0x8267BBF0
bool Common_util_8267BBF0(MultiplayerObject* object)
{
    bool all = true;
    for (const auto& [key, machine] : object->party->links)
        all = all && machine->linkState == 1 && object->createAcked[machine->peerSlot];
    return all;
}

// 0x8267BCE8
bool MultiplayerPrompts_util_8267BCE8(MultiplayerObject* object)
{
    const NetFieldBlockDesc* const desc = object->party->netObjects->classes.at(object->key.classId).fieldDescs;
    const auto* const block = reinterpret_cast<const NetFieldBlock*>(object->vf1());
    bool all = true;
    for (uint32_t i = 0; i < desc->fieldCount; ++i)
    {
        if (desc->fields[i]->bypassesDirtyList)
            continue;
        NetField* const field = i < block->descs->fieldCount ? block->fields[i] : nullptr;
        NetFieldOwner* const owner = field->owner;
        if ((owner && owner->vf1()) || (owner && owner->vf5()))
            all = all && Common_util_82679718(field);
    }
    return all;
}

// 0x826B65B0
bool JoinMsg_util_826B65B0(const SessionArbitration* object)
{
    switch (object->state)
    {
    case 1:
    case 2:
    case 3:
    case 4:
    case 5:
    case 6:
    case 7:
    case 8:
    case 10:
        return true;
    default:
        return false;
    }
}

// 0x82695D20
bool SharedVf0_util_82695D20(MultiplayerSession* party)
{
    const int32_t state = party->state;
    const NetMachine* const local = party->localMachine;
    if (state < 1 || state > 5 || !local || local->state != 1)
        return false;
    if (party->arbitration && JoinMsg_util_826B65B0(party->arbitration))
        return false;
    return !party->isMatchOver;
}

// 0x82695848
bool MultiplayerPrompts_util_82695848(MultiplayerSession* party)
{
    if (!SharedVf0_util_82695D20(party))
        return false;
    NetField* const field = party->localMachine->hostMigration->machine->fields->migrationState();
    return NetField1_ReadField(field, 0) != 0;
}

namespace
{
// Only the first three entries have widths: 3, then 1 and 1.
constexpr uint32_t kField1Offsets[15] = {0, 3, 4, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5}; // dword_82164924
constexpr int32_t kField1Widths[15] = {3, 1, 1};                                        // dword_821648E8
} // namespace

// 0x82695F58
uint32_t NetField1_ReadField(NetField* field, uint32_t index)
{
    uint8_t bytes[16];
    field->vf15(bytes);
    uint8_t* const start = bytes + (kField1Offsets[index] >> 3);
    BitStream stream{0, 0, start, 1, start, 1};
    if (const uint32_t skip = kField1Offsets[index] & 7)
        BitStream_ReadBitsChecked(&stream, static_cast<int32_t>(skip));
    return static_cast<uint32_t>(BitStream_ReadBitsChecked(&stream, kField1Widths[index]));
}

// 0x82696020
void NetField1_WriteField(NetField* field, uint32_t value, uint32_t index)
{
    uint8_t bytes[16];
    field->vf15(bytes);
    uint8_t* const start = bytes + (kField1Offsets[index] >> 3);
    BitStream stream{0, 0, start, 1, start, 1};
    if (const uint32_t skip = kField1Offsets[index] & 7)
        BitStream_ReadBits(&stream, static_cast<int32_t>(skip));
    BitStream_WriteBits(&stream, value, kField1Widths[index]);
    NetField_SetBytes1(field, bytes);
}

namespace
{
constexpr uint32_t kField25Size = 25;
constexpr uint32_t kField25Offsets[4] = {0, 1, 65, 193}; // dword_82164960, in bits

// Inlined on the Xbox: a stream over the field's bytes from the entry's byte, its bits below skipped.
BitStream Field25Stream(uint8_t* bytes, uint32_t index)
{
    uint8_t* const start = bytes + (kField25Offsets[index] >> 3);
    BitStream stream{0, 0, start, kField25Size, start, kField25Size};
    if (const uint32_t skip = kField25Offsets[index] & 7)
        BitStream_ReadBits(&stream, static_cast<int32_t>(skip));
    return stream;
}
} // namespace

// 0x82696210
void NetField_SetBytes25(NetField* field, const uint8_t* bytes)
{
    SetBytes(field, bytes, kField25Size);
}

// 0x826960D0
void SharedVf0_shared_826960D0(NetField* field, uint32_t set)
{
    uint8_t bytes[0x50];
    field->vf15(bytes);
    BitStream stream{0, 0, bytes, kField25Size, bytes, kField25Size};
    BitStream_WriteBits(&stream, set, 1);
    NetField_SetBytes25(field, bytes);
}

// 0x82696160
void NetField25_WriteBytes(NetField* field, uint32_t index, const void* data, int32_t count)
{
    uint8_t bytes[0x50];
    field->vf15(bytes);
    BitStream stream = Field25Stream(bytes, index);
    BitStream_WriteBytes(&stream, data, count);
    NetField_SetBytes25(field, bytes);
}

// 0x826BBC10
void SharedVf0_util_helper_826BBC10(NetField* field, uint32_t index, void* out, int32_t count)
{
    uint8_t bytes[0x50];
    field->vf15(bytes);
    BitStream stream = Field25Stream(bytes, index);
    BitStream_ReadBytes(&stream, out, count);
}

// 0x82CF0428, its static initializer.
// 0x82D00D70, its destructor at exit.
std::map<std::string, uint32_t> g_livePartyParams; // 0x82E1BE84

namespace
{
// An entry of the live party params assets, 68 bytes.
struct LivePartyParam
{
    char name[64];   // 0x00, the name
    uint32_t dialog; // 0x40, the dialog id
};
static_assert(sizeof(LivePartyParam) == 0x44);

void LoadPartyParams(const char* assetName)
{
    AssetId id = 0;
    NamedAssets_Find(assetName, &id);
    void* const data = Asset_Get(&id, 0);
    const auto* const params = static_cast<const LivePartyParam*>(data);
    const uint32_t count = Asset_GetSize(data) / sizeof(LivePartyParam);
    for (uint32_t i = 0; i < count; ++i)
        g_livePartyParams[std::string(params[i].name)] = params[i].dialog;
    Asset_Release(data);
}
} // namespace

// 0x823E9850
void Live_LoadPartyParams()
{
    LoadPartyParams("live_partyparams");
    LoadPartyParams("dlc_live_partyparams");
}

// 0x823E9958
uint32_t LivePartyParams_Get(const std::string& name)
{
    const auto it = g_livePartyParams.find(name);
    return it == g_livePartyParams.end() ? 0 : it->second;
}

// 0x82672A48
LinkPacketCounts::~LinkPacketCounts() = default;

// 0x826729E0
NetLinkStats::NetLinkStats() = default;

// 0x82672F20
void SharedVf0_util_82672F20(NetLinkStats* link, uint8_t isTotals, uint32_t key)
{
    link->isTotals = isTotals;
    link->peerKey = key;
    link->roundTripSum = 0;
    link->roundTripCount = 0;
    link->latencies.clear();
    for (int i = 0; i < 2; ++i)
        link->latencies.push_back(300.0f);
    link->latencyIndex = 0;
    link->packetCounts.lostCount = 0;
    link->packetCounts.packetCount = 0;
    link->packetCounts.reliableCount = 0;
    link->latency = 500.0f;
    link->packetCounts.packetHistory.clear();
    link->packetCounts.lossRatios.clear();
    link->packetIndex = 0;
    link->lossIndex = 0;
    link->packetRate = 0.0f;
    link->lossRatio = 0.0f;
    link->sendRate = link->isTotals ? 0.0f : 10.0f;
    link->lastRaiseTime = SystemClock_GetInstance()->GetMilliseconds();
    link->lastDropTime = 0;
    link->sendsAllowed = 0;
    link->lastSendTime = SystemClock_GetInstance()->GetMilliseconds();
    link->lastRefillTime = SystemClock_GetInstance()->GetMilliseconds();
    link->sendTokens = 0.0f;
    link->byteCount = 0;
    link->byteHistory.clear();
    link->byteRate = 0.0f;
    link->byteIndex = 0;
}

// 0x82674D30
uint32_t SharedVf0_util_helper_82674D30(std::deque<uint32_t>::const_iterator first,
                                        std::deque<uint32_t>::const_iterator last)
{
    uint32_t sum = 0;
    for (; first != last; ++first)
        sum += *first;
    return sum;
}

namespace
{
// A two-entry rolling average: the value goes in at index (appended while the ring is short), index steps 0, 1,
// 0, ... and the mean comes back.
template <typename T>
float LinkRing_Put(std::vector<T>& ring, uint32_t& index, T value)
{
    if (index == ring.size())
        ring.push_back(value);
    else
        ring.at(index) = value;
    float sum = 0.0f;
    for (size_t i = 0; i < ring.size(); ++i)
        sum += static_cast<float>(ring.at(i));
    index = index + 1 == 2 ? 0 : index + 1;
    return sum / static_cast<float>(ring.size());
}
} // namespace

// 0x821B65F8. Without packetCount the rate decays by 5%; a loss ratio over 0.08 on a peer drops it to 5 and sets
// hasLossyLink; otherwise it backs off 20% when latency passes 350 ms, or grows by up to 10% every 5 seconds.
void SharedVf0_util_helper_821B65F8(NetLinkStatsTable* links, NetLinkStats* link, uint64_t now)
{
    const float rate = link->sendRate;
    float latency = 300.0f;
    if (rate > 0.0f)
    {
        const double over = static_cast<double>(link->latency - (1000.0f / rate + 33.0f));
        latency = static_cast<float>(std::min(std::max(over, 0.0), 1000.0));
    }
    if (!link->packetCounts.packetCount)
    {
        link->sendRate = rate * 0.95f;
    }
    else
    {
        const bool steady = !(link->lossRatio > 0.08f) || link->isTotals;
        const uint64_t sinceDrop = now - link->lastDropTime;
        if (!steady)
        {
            link->sendRate = 5.0f;
            links->hasLossyLink = 1;
        }
        else if (!(latency > 350.0f))
        {
            if (now - link->lastRaiseTime >= 5000 && sinceDrop >= 5000)
            {
                link->lastRaiseTime = now;
                const double load = std::min(std::max(static_cast<double>(latency * 0.0028571428f), 0.0), 1.0);
                link->sendRate = (1.0f - static_cast<float>(load)) * (rate * 0.1f) + rate;
            }
        }
        else if (sinceDrop >= 5000)
        {
            link->lastDropTime = now;
            link->sendRate = rate * 0.8f;
        }
    }
    // The totals' 0x13C is their map's size on the Xbox: the peer count.
    const uint32_t peers = link->isTotals ? static_cast<uint32_t>(links->links.size()) : 1;
    const double low = static_cast<double>(5 * peers);
    const double high = static_cast<double>(15 * peers);
    link->sendRate = static_cast<float>(std::min(std::max(static_cast<double>(link->sendRate), low), high));
}

// 0x821B67D8
void SharedVf0_util_821B67D8(NetLinkStatsTable* links, NetLinkStats* link, uint64_t now)
{
    if (link->roundTripCount)
    {
        link->latencies.at(link->latencyIndex) = static_cast<float>(link->roundTripSum) / static_cast<float>(link->roundTripCount);
        float sum = 0.0f;
        for (size_t i = 0; i < link->latencies.size(); ++i)
            sum += link->latencies.at(i);
        link->roundTripSum = 0;
        link->roundTripCount = 0;
        link->latencyIndex = link->latencyIndex + 1 == 2 ? 0 : link->latencyIndex + 1;
        link->latency = sum / static_cast<float>(link->latencies.size());
    }
    LinkPacketCounts& counts = link->packetCounts;
    counts.reliableHistory.push_back(counts.reliableCount);
    if (counts.reliableHistory.size() >= 3)
        counts.lostHistory.push_back(counts.lostCount);
    const uint32_t sent = SharedVf0_util_helper_82674D30(counts.reliableHistory.cbegin(), counts.reliableHistory.cend());
    const uint32_t lost = SharedVf0_util_helper_82674D30(counts.lostHistory.cbegin(), counts.lostHistory.cend());
    if (sent)
    {
        const float ratio = static_cast<float>(lost >= 3 ? lost : 0) / static_cast<float>(sent);
        const float clamped = static_cast<float>(std::min(std::max(static_cast<double>(ratio), 0.0), 1.0));
        link->lossRatio = LinkRing_Put(counts.lossRatios, link->lossIndex, clamped);
    }
    if (counts.reliableHistory.size() > 3)
        counts.reliableHistory.pop_front();
    if (counts.lostHistory.size() > 3)
        counts.lostHistory.pop_front();
    counts.lostCount = 0;
    counts.reliableCount = 0;
    SharedVf0_util_helper_821B65F8(links, link, now);
    link->packetRate = LinkRing_Put(counts.packetHistory, link->packetIndex, counts.packetCount);
    counts.packetCount = 0;
    link->byteRate = LinkRing_Put(link->byteHistory, link->byteIndex, link->byteCount);
    link->byteCount = 0;
}

// 0x82257F50. Once a second rolls every link and the totals, then takes any rate the busy peers have over the totals'
// off those above 5; each peer then earns sendRate a second in sendTokens, of which up to 2 whole go to sendsAllowed.
void MultiplayerPrompts_util_82257F50(NetLinkStatsTable* links)
{
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    links->updateInterval = now - links->lastUpdateTime;
    links->lastUpdateTime = now;
    if (now - links->lastRollTime >= 1000)
    {
        links->hasLossyLink = 0;
        for (auto& [key, link] : links->links)
            SharedVf0_util_821B67D8(links, &link, now);
        SharedVf0_util_821B67D8(links, links, now);

        float active = 0.0f;
        float total = 0.0f;
        uint32_t above = 0;
        for (auto& [key, link] : links->links)
        {
            // The ring's newest entry: the one before packetIndex.
            const uint32_t newest = link.packetIndex ? link.packetIndex - 1 : 1;
            if (link.packetCounts.packetHistory.at(newest))
                active += link.sendRate;
            total += link.sendRate;
            if (link.sendRate > 5.0f)
                ++above;
        }
        if (active < links->sendRate)
        {
            if (links->hasLossyLink)
                links->sendRate = total + 1.0f;
        }
        else
        {
            const float excess = active - links->sendRate;
            if (excess > 0.0f)
            {
                const float share = excess / static_cast<float>(above);
                for (auto& [key, link] : links->links)
                {
                    if (!(link.sendRate > 5.0f))
                        continue;
                    const double rate = link.sendRate - share;
                    const double low = rate - 5.0 >= 0.0 ? rate : 5.0;
                    link.sendRate = static_cast<float>(low - 15.0 >= 0.0 ? 15.0 : low);
                }
            }
        }
        links->lastRollTime = now;
    }

    for (auto& [key, link] : links->links)
    {
        if (link.sendRate > 0.0f)
        {
            const uint32_t elapsed = static_cast<uint32_t>(now - link.lastRefillTime);
            link.sendTokens += static_cast<float>(elapsed) * 0.001f * link.sendRate;
            link.sendsAllowed = static_cast<uint32_t>(static_cast<int64_t>(link.sendTokens));
            link.sendTokens -= static_cast<float>(link.sendsAllowed);
            if (link.sendsAllowed > 2)
                link.sendsAllowed = 2;
        }
        else
        {
            link.sendsAllowed = 0;
        }
        link.lastRefillTime = now;
    }
}

// 0x826728C8
NetLinkStatsTable::NetLinkStatsTable()
{
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    lastRollTime = now;
    hasLossyLink = 0;
    lastUpdateTime = now;
    updateInterval = 33;
    SharedVf0_util_82672F20(this, 1, 0);
}

// 0x82D01460
NetLinkStatsTable::~NetLinkStatsTable() = default;

// 0x821BD070
NetLinkStatsTable* WorldHook4_util()
{
    static NetLinkStatsTable s_links; // 0x82E2DF98
    return &s_links;
}

// 0x82672AB0
void SharedVf0_util_helper_82672AB0(NetLinkStatsTable* links, uint32_t peer)
{
    if (Network_FindPeer(peer)->isLoopback || Network_FindPeer(peer)->isBroadcast)
        return;
    const auto it = links->links.find(peer);
    links->sendRate = std::max(links->sendRate - it->second.sendRate, 5.0f);
    links->links.erase(it);
}

// 0x82672BB0
void MultiplayerPrompts_util_82672BB0(NetLinkStatsTable* links, const NetMessage* ack)
{
    const int32_t target = ack->peer;
    if (Network_FindPeer(target)->isLoopback || Network_FindPeer(target)->isBroadcast)
        return;
    NetLinkStats& link = links->links.find(static_cast<uint32_t>(target))->second;
    const uint32_t roundTrip =
        static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds()) - static_cast<uint32_t>(ack->lastSentTime);
    link.roundTripSum += roundTrip;
    ++link.roundTripCount;
    links->roundTripSum += roundTrip;
    ++links->roundTripCount;
}

// 0x82672C90
void MultiplayerPrompts_util_82672C90(NetLinkStatsTable* links, uint32_t peer, int32_t size, bool reliable)
{
    if (Network_FindPeer(peer)->isLoopback || Network_FindPeer(peer)->isBroadcast)
        return;
    NetLinkStats& link = links->links.find(peer)->second;
    ++link.packetCounts.packetCount;
    ++links->packetCounts.packetCount;
    if (reliable)
    {
        ++link.packetCounts.reliableCount;
        ++g_reliablePacketsSent;
        ++links->packetCounts.reliableCount;
    }
    link.byteCount += size + 44;
    links->byteCount += size + 44;
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    link.lastSendTime = now;
    links->lastSendTime = now;
}

// 0x82672DA8
float MultiplayerPrompts_util_82672DA8(const NetLinkStatsTable* links, uint32_t peer)
{
    return links->links.find(peer)->second.latency;
}

// 0x82672E08
uint32_t MultiplayerPrompts_util_helper_82672E08(const NetLinkStatsTable* links, uint32_t peer)
{
    return links->links.find(peer)->second.sendsAllowed;
}

// 0x82672E68
float WorldHook4_util_82672E68(const NetLinkStatsTable* links)
{
    float slowest = 0.0f;
    for (const auto& [key, link] : links->links)
        slowest = std::max(slowest, link.latency);
    return slowest;
}

// 0x8236B028
void NetObj_SetLinkedObject(MultiplayerObject* object, Object* linked)
{
    object->vf23(1);
    object->linkedObject = linked;
    object->vf23(0);
}

// 0x823D7F58
MultiplayerObjectCursor* Common_util_823D7F58(MultiplayerObjectCursor* cursor)
{
    cursor->party = g_slaveParty;
    cursor->current = cursor->party->netObjects->objectsByClass.at(1).begin();
    return cursor;
}

// 0x82267030
bool Common_util_82267030(const MultiplayerObjectCursor* cursor)
{
    return cursor->current == cursor->party->netObjects->objectsByClass.at(1).end();
}

// 0x822B5100
MultiplayerObjectCursor* Common_util_822B5100(MultiplayerObjectCursor* cursor)
{
    cursor->party = g_slaveParty;
    cursor->current = cursor->party->netObjects->localObjectsByClass.at(1).begin();
    return cursor;
}

// 0x822B5180
bool Common_util_822B5180(const MultiplayerObjectCursor* cursor)
{
    return cursor->current == cursor->party->netObjects->localObjectsByClass.at(1).end();
}

// 0x82266F78
MultiplayerObjectMap& Common_util_82266F78(std::vector<MultiplayerObjectMap>& maps, uint32_t index)
{
    return maps.at(index);
}

// 0x82357FB8. Objects whose playerValue is 8 are skipped.
MultiplayerObject* NetPlayer_FindBySlot(int32_t slot)
{
    MultiplayerObjectCursor cursor;
    for (Common_util_823D7F58(&cursor); !Common_util_82267030(&cursor); ++cursor.current)
    {
        MultiplayerObject* object = cursor.current->second;
        if (object->playerValue != 8 && object->playerValue == slot)
            return object;
    }
    return nullptr;
}

// 0x823580A8
MultiplayerObject* NetPlayer_FindByProfile(const Profile* profile)
{
    MultiplayerObjectCursor cursor;
    for (Common_util_823D7F58(&cursor); !Common_util_82267030(&cursor); ++cursor.current)
    {
        MultiplayerObject* object = cursor.current->second;
        if (object->profile->profileKey == profile->profileKey)
            return object;
    }
    return nullptr;
}

namespace
{
PlayerNetFields* PlayerObject(MultiplayerObject* player)
{
    return PlayerFields(player);
}
} // namespace

// 0x826933A0
uint64_t Common_util_826933A0(MultiplayerObject* player)
{
    uint64_t xuid;
    PlayerObject(player)->xuid()->vf15(&xuid);
    return xuid;
}

// 0x826941B0. The Xbox reads each player's XUID field inline.
MultiplayerObject* Class82152810_util_826941B0(MultiplayerSession* party, const uint64_t* xuid)
{
    for (const auto& entry : party->netObjects->objectsByClass.at(1))
    {
        if (Common_util_826933A0(entry.second) == *xuid)
            return entry.second;
    }
    return nullptr;
}

// 0x82692D20
uint8_t MultiplayerPrompts_util_helper_82692D20(MultiplayerObject* player)
{
    return static_cast<uint8_t>(PlayerObject(player)->userIndex()->vf14());
}

// 0x82693270. The name stops at the first zero byte.
std::string Common_util_82693270(MultiplayerObject* player)
{
    constexpr uint32_t kNameBytes = 16;
    PlayerNetFields* const object = PlayerObject(player);
    std::string name;
    const uint8_t* const bytes = SharedVf16_util(object->gamerTag());
    for (uint32_t i = 0; i < kNameBytes && bytes[i]; ++i)
        name.push_back(static_cast<char>(bytes[i]));
    return name;
}

// 0x826932E0
bool FnTable8211623C_util_826932E0(MultiplayerObject* player)
{
    VoiceChat* const voice = Common_util_8226C170();
    const VoiceTalker* const talker = FnTable82166A18_util(voice, player);
    if (!talker || !talker->isRegistered)
        return false;
    if (NetObj_IsLocal(player))
        return LocalVoiceTalker_util(voice, static_cast<uint8_t>(PlayerObject(player)->userIndex()->vf14()));
    const uint64_t xuid = Common_util_826933A0(player);
    return FnTable8211623C_util_helper_8268E308(voice, &xuid);
}

// 0x82693B60
bool Common_util_82693B60(MultiplayerObject* player)
{
    if (FnTable8211623C_util_826C9448())
        return false;
    const bool talking = FnTable8211623C_util_826932E0(player);
    if (NetObj_IsLocal(player))
        return talking;
    if (!talking || Common_util_826939F0(player, nullptr))
        return false;
    return !Common_util_helper_8268E788(Common_util_8226C170(), player);
}

// 0x826939F0. The map lookup is range-checked as the Xbox's is.
bool Common_util_826939F0(MultiplayerObject* player, MultiplayerObject* other)
{
    constexpr int32_t kNotListed = 2;
    if (NetObj_IsLocal(player))
        return false;
    if (other)
    {
        const uint64_t xuid = Common_util_826933A0(player);
        const int32_t user = static_cast<uint8_t>(PlayerObject(other)->userIndex()->vf14());
        return Class82152810_util_826C9220(user, &xuid) != kNotListed;
    }
    for (const auto& [key, entry] : player->party->netObjects->localObjectsByClass.at(1))
    {
        if (!static_cast<uint8_t>(PlayerObject(entry)->isAi()->vf14()) && Common_util_826939F0(player, entry))
            return true;
    }
    return false;
}

// 0x8268C338
NetMachine* Common_util_8268C338(MultiplayerSession* party, int32_t peer)
{
    for (const auto& [key, value] : party->machines)
    {
        if (value->peerId == peer)
            return value;
    }
    return nullptr;
}

// 0x8268C3F0
NetMachine* Common_util_8268C3F0(MultiplayerSession* party, uint32_t key)
{
    const auto it = party->machines.find(key);
    return it == party->machines.end() ? nullptr : it->second;
}

// 0x8268C498
NetMachine* Common_util_8268C498(MultiplayerSession* party, uint32_t slot)
{
    for (const auto& [key, machine] : party->machines)
    {
        if (machine->peerSlot == slot)
            return machine;
    }
    return nullptr;
}

// 0x8268C608
int32_t Common_util_8268C608(NetMachine* peer)
{
    if (peer->peerId != -1)
        peer->vf4();
    return peer->peerId;
}

// 0x823DF0A0. Makes the message's record on first use and sets how often it's sent.
void Common_util_823DF0A0(NetMessage* message, int32_t interval)
{
    if (!message->resendRecord)
    {
        auto* const record = static_cast<NetMessageResendRecord*>(Mem_Alloc(sizeof(NetMessageResendRecord)));
        if (record)
        {
            record->sendInterval = -1;
            record->nextSendTime = -1;
            record->sendDuration = -1;
            record->giveUpTime = -1;
            record->sendCount = 0;
            record->oldestPacket = -1;
            record->newestPacket = -1;
        }
        message->resendRecord = record;
    }
    if (message->resendRecord)
    {
        message->resendRecord->sendInterval = interval;
        message->resendRecord->sendDuration = -1;
    }
}
