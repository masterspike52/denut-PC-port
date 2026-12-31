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
#include "game/net_linked_object.h"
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
LobbyNetObject* g_matchSettings;             // 0x82E19C0C
uint8_t g_isTeamGame;                        // 0x82E19C18
uint8_t g_isCoop;                            // 0x82E19C19
uint32_t g_vehicleType;                      // 0x82E19C14
ComponentOptionsVDT* g_componentOptions;     // 0x82E19C1C
MultiplayerInfo* g_multiplayerInfo;          // 0x82E29618
// 0x824AC5D8, the constructor of the live challenge data, starts these at 255 and 201 until the list loads.
uint32_t g_playerColours[8] = {255, 255, 255, 255, 255, 255, 255, 255}; // 0x82E282C0
uint32_t g_playerColourPaintAssets[8];
int32_t g_playerColourIndicators[8] = {201, 201, 201, 201, 201, 201, 201, 201}; // 0x82E28300
std::string g_playerColourNames[8];                                        // 0x82E28320
int32_t g_sideColours[2];                                                  // 0x82E28400
int32_t g_sideColourIndicators[2] = {201, 201};                                 // 0x82E28408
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

// Updates the session's player objects (class 1).
void MultiplayerSession_UpdatePlayers(MultiplayerSession* holder)
{
    for (auto& [key, object] : holder->netObjects->objectsByClass.at(1))
        static_cast<PlayerNetObject*>(object)->Update();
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
        Network_Update();
        MultiplayerSession_UpdatePlayers(g_slaveParty);
        PartyParty_UpdatePlayers();
    }
    g_isPumpingLeave = 0;
}

// 0x82266EB0
void PartyParty_UpdatePlayers()
{
    MultiplayerSession_UpdatePlayers(g_partyParty);
}

// 0x8224C4B8. g_lastPumpTime is the static's SystemClock seconds of the last update.
void Network_Update()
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
            g_ethernetConnected = XNetGetEthernetLinkStatus() & 1;
        }
        NetworkStats_ClearThisUpdate();
        Network_ReceiveAllPackets();
        Network_DeliverReceivedMessages();
        VoiceChat_Step(VoiceChat_GetInstance());
        NetworkSettings* const settings = g_currentNetworkSettings;
        if (!settings->hasAddress)
        {
            settings->addressStatus = XNetGetTitleXnAddr(&settings->address);
            settings->hasAddress = 1;
        }
        for (size_t i = 0; i < g_parties.size(); ++i)
            MultiplayerSession_Update(g_parties[i], elapsed);
        QosProbeManager_UpdateProbes(QosProbeManager_GetInstance());
        Network_SendToAllPeers();
        NetworkStats_AdvanceSecond();
        NetLinkStatsTable_Update(NetLinkStatsTable_Get());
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
        Network_Update();
        NetworkedObjects_MakeNetObjects();
        SlaveParty_Update();
        MultiplayerSession_UpdatePlayers(g_slaveParty);
        PartyParty_UpdatePlayers();
        if (g_isOnline)
            UIManager_Update(UIManager_Get());
        g_session.playersChanged = 0;
        if (!g_statsParty->mode && g_currentNetworkSettings->hasAddress)
            MultiplayerSession_EnterLiveMode(g_statsParty);
    }
    g_isPumpingLeave = 0;
}

// 0x824BC640
bool SlaveParty_HasNoPlayerInGarage(MultiplayerSession*)
{
    GameWorld* const world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    if (!world)
        return false;
    PitStopGarage* const garage = world->level->garage;
    if (!garage)
        return true;
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (player && Garage_IncludesPlayer(garage, player))
            return false;
    }
    return true;
}

// 0x821EBE98. The party's vtable is SlaveNetParty's, so its HasNoPlayerInGarage is called directly.
void NetworkedObjects_MakeNetObjects()
{
    if (g_networkedObjects.empty())
        return;
    MultiplayerSession* const party = g_slaveParty;
    const bool online = party->state != 0 && g_isOnline;
    const bool ask = party->state == 5 && g_makesNetObjects && SlaveParty_HasNoPlayerInGarage(party);
    for (Object* const object : g_networkedObjects)
    {
        MultiplayerObject* const net = object->netObject;
        bool suitable = false;
        if (ask)
        {
            WorldMessageSuitableForNetObject message;
            WorldMessage_Init(&message, kObjMsgObjectGetSuitableForNetObject);
            reinterpret_cast<WorldEntityObject*>(object)->HandleMessage(&message);
            suitable = message.wasAnswered ? message.isSuitable != 0 : true;
        }
        if (!online || net || !suitable)
            continue;
        const bool local = object->netObject ? NetObj_IsLocal(object->netObject) : object->isLocal != 0;
        if (!local)
            continue;
        auto* const created = static_cast<ObjNetObj*>(ObjectType_Class(object->type)->createNetObject(party));
        NetObj_SetLinkedObject(created, object);
        object->netObject = created;
        object->isNetworked = 1;
        created->OnObjectLinked();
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
    return static_cast<uint8_t>(MatchLobbyFields(g_matchSettings)->isTeamGame.GetLocalValue()) != 0;
}

// 0x8226D180
bool Multiplayer_IsCoopGame()
{
    if (!g_matchSettings)
        return g_isCoop != 0;
    return static_cast<uint8_t>(MatchLobbyFields(g_matchSettings)->isCoopGame.GetLocalValue()) != 0;
}

// 0x824B2008
uint32_t Multiplayer_GetVehicleType()
{
    if (!g_matchSettings)
        return g_vehicleType;
    return static_cast<uint8_t>(MatchLobbyFields(g_matchSettings)->vehicleType.GetLocalValue());
}

// 0x824B20C8
void Multiplayer_SetComponentOptions(ComponentOptionsVDT* options)
{
    if (g_matchSettings && options)
    {
        NetField_SetRefPtr(&MatchLobbyFields(g_matchSettings)->gameComponentOptions, options);
        return;
    }
    if (g_componentOptions)
        g_componentOptions->Destroy(1);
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
void ComponentOptionsVDT::Write(void*, BitStream* stream)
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
void ComponentOptionsVDT::Read(void*, BitStream* stream)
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
int32_t ComponentOptionsVDT::GetType()
{
    return 9;
}

// 0x824B6DF0
std::string ComponentOptionsVDT::FormatText(int32_t)
{
    std::ostringstream text;
    text << "gameLiveMenuStateComponentOptions_n::VDT_c - values { ";
    for (size_t i = 0; i < std::size(options); ++i)
        text << static_cast<unsigned long>(options[i]) << (i != std::size(options) - 1 ? ", " : "");
    text << " }";
    return text.str();
}

// 0x8227F910
void ComponentOptionsVDT::Destroy(int32_t flags)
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
bool Multiplayer_CanRewind()
{
    if (!g_isOnline || UIManager_Get()->isInLobby)
        return false;
    if (!g_lobby || LobbyNetObject_GetLoadState(g_lobby) < 4)
        return false;
    if (!Multiplayer_Get()->allowsRewind)
        return false;
    return !Multiplayer_IsCoopGame();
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
    return static_cast<uint8_t>(PartyFields(info->party)->seriesIndex.GetLocalValue());
}

// 0x8268CDE8. The sum of the machines' playerCount.
int32_t MultiplayerSession_CountPlayers(MultiplayerSession* party)
{
    int32_t total = 0;
    for (const auto& [key, value] : party->machines)
        total += value->playerCount;
    return total;
}

// 0x8268D060. Like MultiplayerSession_CountPlayers, counting only remote machines with linkState at 1, and the local
// one while the party is at 5.
int32_t MultiplayerSession_CountActivePlayers(MultiplayerSession* party)
{
    int32_t total = 0;
    for (const auto& [key, value] : party->machines)
    {
        const bool counted = value->AsRemote() ? value->AsRemote()->linkState == 1 : party->state == 5;
        if (counted)
            total += value->playerCount;
    }
    return total;
}

// 0x826A6BB8. The Xbox traps when the old session doesn't list the reference.
void MatchSearchRef_Set(MatchSearchRef* ref, MatchSearch* session)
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
    MatchSearchRef_Set(this, other.search);
}

MatchSearchRef& MatchSearchRef::operator=(const MatchSearchRef& other)
{
    if (this != &other)
        MatchSearchRef_Set(this, other.search);
    return *this;
}

MatchSearchRef::~MatchSearchRef()
{
    MatchSearchRef_Set(this, nullptr);
}

// 0x824D57B8
void MatchSearchRefs_Clear(std::vector<MatchSearchRef>* refs)
{
    for (MatchSearchRef& ref : *refs)
        MatchSearchRef_Set(&ref, nullptr);
    refs->clear();
}

// 0x826A6970
MatchSearchRef* MultiplayerSession_GetSearch(MatchSearchRef* out, MultiplayerSession* party)
{
    MatchSearch* const session = party->searches.empty() ? nullptr : party->searches.at(0).search;
    out->search = nullptr;
    MatchSearchRef_Set(out, session);
    return out;
}

// 0x826A69E8
bool MultiplayerSession_HasSearch(MultiplayerSession* party)
{
    MatchSearchRef ref;
    const bool found = MultiplayerSession_GetSearch(&ref, party)->search != nullptr;
    MatchSearchRef_Set(&ref, nullptr);
    return found;
}

// 0x826A7DC0
std::vector<std::shared_ptr<FoundMatch>>::iterator MatchSearch_FindMatchEntry(MatchSearch* session,
                                                                                        uint32_t id)
{
    return std::find_if(session->matches.begin(), session->matches.end(),
                        [id](const std::shared_ptr<FoundMatch>& match) { return match->matchNumber == id; });
}

// 0x826A7EC0
std::shared_ptr<FoundMatch> MatchSearch_FindMatch(MatchSearch* session, uint32_t id)
{
    const auto it = MatchSearch_FindMatchEntry(session, id);
    return it == session->matches.end() ? nullptr : *it;
}

// 0x826C0AB0
void PartyMover_SetStep(PartyMover* block, int32_t state)
{
    if (state == block->step)
        return;
    block->stepTime = SystemClock_GetInstance()->GetSeconds();
    block->step = state;
}

// 0x8269BF48
void PartyMatchProbes_Reset(PartyMatchProbes* block)
{
    block->localProbes.clear();
    block->remoteProbes.clear();
    block->state = 0;
    block->stateTime = SystemClock_GetInstance()->GetSeconds();
}

// 0x8269BFA0
void PartyMatchProbes_Start(PartyMatchProbes* block)
{
    MultiplayerSession* const party = block->party;
    if (!party->localMachine || !party->localMachine->isHost)
        return;
    PartyMatchProbes_Reset(block);
    if (!MultiplayerSession_HasSearch(block->searchParty))
        return;
    MatchSearchRef ref;
    MultiplayerSession_GetSearch(&ref, block->searchParty);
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
                const bool local = machine->IsLocalMachine();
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
                    NetMessage_SetResendInterval(message, kProbeResend);
                    NetMachine* const target = MultiplayerSession_FindMachineByKey(party, static_cast<uint32_t>(machineKey));
                    MultiplayerSession_SendMessage(party, message, NetMachine_GetPeer(target));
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
    MatchSearchRef_Set(&ref, nullptr);
}

// 0x8269D0B0
bool PartyMatchProbes_HandleMessage(PartyMatchProbes* block, int32_t machine, int32_t kind, uint32_t match,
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
void MultiplayerSession_SendToMachine(MultiplayerSession* party, PartyMessage* message, int32_t key)
{
    MultiplayerSession_SendMessage(party, message, NetMachine_GetPeer(MultiplayerSession_FindMachineByKey(party, static_cast<uint32_t>(key))));
}

// 0x8269CDC8. Starts a probe of each local match's host and takes the answers in; with report set, each answer goes
// to the host. True once none is still probing.
bool PartyMatchProbes_StepLocalProbes(PartyMatchProbes* block, bool report)
{
    bool finished = true;
    for (MatchProbe& probe : block->localProbes)
    {
        if (probe.state == kProbeNotStarted)
        {
            probe.qosProbe = QosProbeManager_FindOrCreatePeerProbe(QosProbeManager_GetInstance(), true, &probe.host,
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
                NetMessage_SetResendInterval(message, kProbeResend);
                MultiplayerSession_SendToMachine(block->party, message, MultiplayerSession_FindHost(block->party)->key);
            }
        }
        if (probe.state == kProbeRunning)
            finished = false;
    }
    return finished;
}

// 0x8269C670. Once every machine still in the party answered, or 10 s passed, scores each match of searchParty's Live
// session by the average and lowest answer, dropping those a machine couldn't reach.
void PartyMatchProbes_ScoreMatches(PartyMatchProbes* block)
{
    constexpr float kAnswerSeconds = 10.0f;
    MatchSearchRef ref;
    MultiplayerSession_GetSearch(&ref, block->searchParty);
    const bool expired = SystemClock_GetInstance()->GetSeconds() > block->stateTime + kAnswerSeconds;
    bool finished = true;
    for (auto it = block->remoteProbes.begin(); it != block->remoteProbes.end();)
    {
        if (!MultiplayerSession_FindMachineByKey(block->party, static_cast<uint32_t>(it->machineKey)))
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
        MatchSearchRef_Set(&ref, nullptr);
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
    MatchSearchRef_Set(&ref, nullptr);
}

// 0x8269BDF8. In state 0 a machine other than the host probes the matches the host asked it to, answering as it
// goes; the host's probes run in state 1 and its scores are taken in state 2.
void PartyMatchProbes_Step(PartyMatchProbes* block)
{
    switch (block->state)
    {
    case kProbesIdle:
    {
        block->remoteProbes.clear();
        const NetMachine* const local = block->party->localMachine;
        if ((local && local->isHost) || PartyMatchProbes_StepLocalProbes(block, true))
            block->localProbes.clear();
        break;
    }
    case kProbing:
        if (PartyMatchProbes_StepLocalProbes(block, false))
        {
            block->state = kCollectingProbes;
            block->stateTime = SystemClock_GetInstance()->GetSeconds();
        }
        break;
    case kCollectingProbes:
        PartyMatchProbes_ScoreMatches(block);
        break;
    case kProbesFinished:
        block->localProbes.clear();
        block->remoteProbes.clear();
        break;
    default:
        break;
    }
}

// 0x8268CF78. Like MultiplayerSession_CountPlayers, but a remote machine counts its link's playerCount, and not once it left.
int32_t MultiplayerSession_CountRemainingPlayers(MultiplayerSession* party)
{
    int32_t total = 0;
    for (const auto& [key, value] : party->machines)
    {
        if (value->IsLocalMachine())
        {
            total += value->playerCount;
            continue;
        }
        const NetMachine* const link = value->GetLink();
        if (link->linkState != 2)
            total += link->playerCount;
    }
    return total;
}

// 0x826A2DA8. The Xbox reads the context and the value without checking that they were found.
bool MultiplayerSession_SetLiveContext(MultiplayerSession* party, uint32_t userIndex, const std::string& context,
                             const std::string& value)
{
    LiveContext* const found = SlaveNetParty_FindLiveContextByName(party, context);
    const uint32_t id = found->id;
    const uint32_t setting = LiveSearch_FindValueByName(found, value)->id;
    const int32_t mode = party->mode;
    const bool set = party->session && (mode == 2 || mode == 1 || mode == 3);
    if (set)
        XUserSetContext(userIndex, id, setting);
    return set;
}

// 0x8268DA30. XUserSetProperty (0x826EFE78) is XUserSetPropertyEx without an overlapped.
bool MultiplayerSession_SetLiveProperty(MultiplayerSession* party, uint32_t user, uint32_t id, int32_t value)
{
    if (!party->session)
        return false;
    const int32_t mode = party->mode;
    if (mode == 2 || mode == 1 || mode == 3)
        XUserSetPropertyEx(user, id, sizeof(value), &value, nullptr);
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
std::string LiveContextValue_ToDebugString(const LiveContextValue* value, bool html)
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
std::string LiveContext_ToDebugString(const LiveContext* context, bool html)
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
    text << ", " << MatchSlots_ToString(&match->slots);
    text << match->name << ", ";
    text << "ID=" << static_cast<long>(static_cast<int32_t>(id));
    text << ", ";
    text << (type == 0 ? "syslink" : type == 1 ? "live" : "(unknown type)");
    if (match->isProbeAnswered)
    {
        text << ", CF" << static_cast<unsigned long>(match->constantFlags) << ", VF" << static_cast<unsigned long>(match->variableFlags)
             << ", NV" << static_cast<unsigned long>(static_cast<uint16_t>(match->protocolVersion));
    }
    if (match->roomScore == 0.0f && match->probeScore == 0.0f && FoundMatch_GetScore(match) == 0.0f)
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
        const auto total = static_cast<int32_t>(FoundMatch_GetScore(match) * 100.0f);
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
float FoundMatch_GetScore(const FoundMatch* match)
{
    if (!(match->unkAC + match->probeScore >= 0.3f))
        return 0.0f;
    const float score = ((match->roomScore + match->unkAC) * 0.5f + match->probeScore) * 0.5f;
    if (score < 0.0f)
        return 0.0f;
    return score <= 1.0f ? score : 1.0f;
}

// 0x8269A758. The block's state is 0 here, so it goes to 1 through a reset of its sub-state.
void PartyMover_StartMove(PartyMover* block, uint32_t gameMode)
{
    const NetMachine* const local = block->leader->localMachine;
    const bool up = block->follower->state && local && local->isHost;
    if (!up || block->joinUser == -1 || block->state)
        return;
    block->gameMode = gameMode;
    PartyMover_SetStep(block, 0);
    block->state = 1;
    PartyMover_SetStep(block, 1);
}

// 0x8268C768. Whether any 0x11A4 value has isHost set.
bool MultiplayerSession_HasHost(MultiplayerSession* party)
{
    for (const auto& [key, value] : party->machines)
    {
        if (value->isHost)
            return true;
    }
    return false;
}

// 0x826ABB00. Resets the party's state to its defaults.
void MultiplayerSession_ResetJoinRequest(MultiplayerSession* party)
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
void MultiplayerSession_ProbeJoinHost(MultiplayerSession* party)
{
    if (!party->joinProbe)
    {
        party->joinProbe = QosProbeManager_FindOrCreatePeerProbe(QosProbeManager_GetInstance(), false, &party->joinSession.hostAddress,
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
    MultiplayerSession_ResetJoinRequest(party);
    party->isJoinLost = 1;
}

// 0x8269E888. Gives a party with no mode and no session a mode 3 session; true when it did.
bool MultiplayerSession_EnterLocalMode(MultiplayerSession* party)
{
    const bool make = party->mode == 0 && !party->session && party->state == 0;
    if (make)
    {
        party->session = new LiveSession(party->name);
        party->mode = 3;
    }
    return make;
}

// 0x8269EAC8. Like MultiplayerSession_EnterLiveMode, for a mode 1 session.
bool MultiplayerSession_EnterSystemLinkMode(MultiplayerSession* party)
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
void MultiplayerSession_DeleteSearches(MultiplayerSession* party)
{
    for (auto it = party->allSearches.begin(); it != party->allSearches.end();)
    {
        MatchSearch* const session = *it++;
        delete session;
    }
}

// 0x82696D78. An idle party in a mode drops its sessions and its idle session wrapper, going back to no mode.
bool MultiplayerSession_LeaveMode(MultiplayerSession* party)
{
    const int32_t mode = party->mode;
    const bool drop = (mode == 1 || mode == 2 || mode == 3) && party->state == 0 && party->session &&
                      party->session->state == 0;
    if (drop)
    {
        MultiplayerSession_DeleteSearches(party);
        delete party->session;
        party->session = nullptr;
        party->mode = 0;
    }
    return drop;
}

// 0x82696B98. The party's 0x12B0 entry of the kind, or null.
NetVoiceRoute* MultiplayerSession_FindVoiceRoute(MultiplayerSession* party, uint32_t kind)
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
void MultiplayerSession_AddVoiceRoute(MultiplayerSession* party, const std::string& name)
{
    if (MultiplayerSession_FindVoiceRoute(party, 0))
        return;
    void* const block = Mem_Alloc(sizeof(NetVoiceRoute));
    party->voiceRoutes.push_back(block ? new (block) NetVoiceRoute(party, name) : nullptr);
}

// 0x82357230
int32_t LobbyNetObject_GetLoadState(MultiplayerObject* object)
{
    LobbyNetFields* const fields = LobbyFields(object);
    return NetObj_IsLocal(object) ? fields->targetLoadState.GetLocalValue() : fields->currentLoadState.GetLocalValue();
}

// 0x823D7378. The state of the game object's local or remote side.
int32_t LevelGameObject_GetLoadState(MultiplayerObject* object)
{
    LevelGameNetFields* const fields = LevelGameFields(object);
    return NetObj_IsLocal(object) ? fields->targetLoadState.GetLocalValue() : fields->currentLoadState.GetLocalValue();
}

// 0x823D7138. Bit widths from unk_8212207C: has, 3, four 16-bit values, a 24-bit time in ms, then two flags.
void LevelGameObject_ReadPlayerResult(PackedNetField* field, bool* has, int32_t* place, int32_t* score, int32_t* pair,
                              float* time, bool* finished, bool* stayed)
{
    static constexpr int32_t kWidths[8] = {1, 3, 16, 16, 16, 24, 1, 1};
    uint8_t bytes[10];
    field->CopyLocalBytes(bytes);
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
void LevelGameObject_ReadTeamResult(MultiplayerObject* game, int32_t side, int32_t* place, int32_t* score)
{
    static constexpr int32_t kWidths[2] = {1, 16};
    uint8_t bytes[16];
    LevelGameFields(game)->teamResults[side].CopyLocalBytes(bytes);
    BitStream stream{0, 0, bytes, 3, bytes, 3};
    uint32_t values[2];
    for (int i = 0; i < 2; ++i)
        values[i] = static_cast<uint32_t>(BitStream_ReadBitsChecked(&stream, kWidths[i]));
    *place = static_cast<int32_t>(values[0]);
    *score = static_cast<int32_t>(values[1]) - 100;
}

// 0x823D7D70. Bit widths from unk_821220F4.
void TeamScorerField_Read(PackedNetField* field, uint32_t* out)
{
    static constexpr int32_t kWidths[4] = {1, 5, 3, 1};
    uint8_t bytes[16];
    field->CopyLocalBytes(bytes);
    BitStream stream{0, 0, bytes, 2, bytes, 2};
    for (int i = 0; i < 4; ++i)
        out[i] = static_cast<uint32_t>(BitStream_ReadBitsChecked(&stream, kWidths[i]));
}

// 0x823D7E20. Bit widths from unk_821220F4.
void TeamScorerField_Write(NetField* field, const uint32_t* values)
{
    static constexpr int32_t kWidths[4] = {1, 5, 3, 1};
    uint8_t bytes[2] = {};
    BitStream stream{0, 0, bytes, 2, bytes, 2};
    for (int i = 0; i < 4; ++i)
        BitStream_WriteBits(&stream, values[i], kWidths[i]);
    NetField_SetBytes2(field, bytes);
}

// 0x824B2B48
uint32_t* NetPlayer_GetColour(uint32_t* out, const MultiplayerObject* player)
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
void AwardPointsField_Read(PackedNetField* field, uint32_t* out)
{
    static constexpr int32_t kWidths[3] = {1, 5, 3};
    uint8_t bytes[16];
    field->CopyLocalBytes(bytes);
    BitStream stream{0, 0, bytes, 2, bytes, 2};
    for (int i = 0; i < 3; ++i)
        out[i] = static_cast<uint32_t>(BitStream_ReadBitsChecked(&stream, kWidths[i]));
}

// 0x82699E08
NetworkSettings::NetworkSettings(uint32_t version)
    : protocolVersion(version), messageTypeCode(29, kMessageTypeWeights, true), classCode(20, kNetClassWeights, false)
{
    uint32_t bits = 0;
    for (uint32_t value = countedTypeCount; value; value >>= 1)
        ++bits;
    countedTypeBits = bits;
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
    return block->owner->IsLocalMachine();
}

// 0x82680558
MultiplayerObject* PartyNetObjects_Find(PartyNetObjects* objects, const NetObjKey* key)
{
    const auto it = objects->objects.find(*key);
    return it == objects->objects.end() ? nullptr : it->second;
}

// 0x8268EB50
void NetObjID_WriteBits(const NetObjKey* key, MultiplayerSession* party, BitStream* stream)
{
    NetClassId_Write(key->isValid ? key->classId : g_currentNetworkSettings->noClass, stream);
    if (!key->isValid)
        return;
    const uint16_t bits = party->netObjects->classes.at(key->classId).idBits;
    BitStream_WriteBits(stream, key->machineSlot, 4);
    BitStream_WriteBits(stream, key->index, bits);
}

// 0x8268EBE0
void NetObjID_ReadBits(NetObjKey* key, MultiplayerSession* party, BitStream* stream)
{
    key->classId = static_cast<uint16_t>(NetClassId_Read(stream));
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
bool MultiplayerSession_WasObjectDeleted(MultiplayerSession* party, NetObjKey key)
{
    for (const DeletedNetObject& entry : party->deletedObjects)
    {
        if (NetObjID_Equals(&key, &entry.key))
            return true;
    }
    return false;
}

// 0x82688920
void MultiplayerSession_RememberDeletedObject(MultiplayerSession* party, NetObjKey key)
{
    if (MultiplayerSession_WasObjectDeleted(party, key))
        return;
    party->deletedObjects.push_back({SystemClock_GetInstance()->GetSeconds(), key});
}

// 0x8268D740
bool MultiplayerSession_EnterLiveMode(MultiplayerSession* party)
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
void MultiplayerSession_SetMatchOver(MultiplayerSession* party)
{
    if (party->state < 1 || party->state > 5 || party->isMatchOver)
        return;
    party->isMatchOver = 1;
    for (NetVoiceRoute* entry : party->voiceRoutes)
        NetVoiceRoute_AssignTargets(entry);
}

// 0x826B1A58
void NetVoiceRoute_AssignTargets(NetVoiceRoute* list)
{
    const uint32_t count = list->party->isMatchOver ? 16 : 3;
    std::deque<uint32_t> keys;
    int32_t self = -1;
    for (VoiceRouteMachine& entry : list->machines)
    {
        VoiceRouteMachine_ResetTargets(&entry, count);
        const int32_t key = entry.machine->key;
        keys.push_back(static_cast<uint32_t>(key));
        if (entry.machine->IsLocalMachine())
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
                    entry.targets.at(j).machine = MultiplayerSession_FindMachineByKey(list->party, static_cast<uint32_t>(picks.at(j)));
            }
            break;
        }
        keys.pop_front();
        keys.push_back(front);
    }
}

// 0x826C1AD0
void VoiceRouteMachine_ResetTargets(VoiceRouteMachine* entry, uint32_t count)
{
    entry->targets.clear();
    entry->targets.resize(count);
    for (uint32_t i = 0; i < count; ++i)
        entry->targets.at(i).machine = nullptr;
    entry->targetCount = count;
}

// 0x826B1FB0
VoiceRouteMachine* NetVoiceRoute_FindMachine(NetVoiceRoute* route, NetMachine* machine)
{
    for (VoiceRouteMachine& entry : route->machines)
    {
        if (entry.machine == machine)
            return &entry;
    }
    return nullptr;
}

// 0x826940B8
MultiplayerObject* MultiplayerSession_FindMachinePlayer(MultiplayerSession* party, NetMachine* machine, uint8_t user)
{
    for (const auto& [key, object] : party->netObjects->objectsByClass.at(1))
    {
        if (NetPlayer_GetUserIndex(object) == user && object->fields->owner == machine)
            return object;
    }
    return nullptr;
}

// 0x826B18C8
void NetVoiceRoute_QueuePackets(NetVoiceRoute* route, NetMachine* machine, uint8_t user, const uint8_t* data, uint32_t count)
{
    constexpr uint32_t kPacketBytes = 10;
    if (!route->party->localMachine)
        return;
    VoiceRouteMachine* const entry = NetVoiceRoute_FindMachine(route, machine);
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
    MultiplayerObject* const player = MultiplayerSession_FindMachinePlayer(route->party, machine, user);
    if (!player)
        return;
    VoiceTalker* const talker = VoiceChat_FindTalker(VoiceChat_GetInstance(), player);
    if (!talker)
        return;
    VoiceTalker* const remote = talker->AsRemote();
    if (!remote)
        return;
    for (uint32_t j = 0; j < count; ++j)
    {
        VoicePacket packet;
        VoicePacket_Init(&packet, route, data + j * kPacketBytes, false);
        if (remote->isRegistered == 1)
            remote->queuedPackets.push_back(packet);
    }
}

// 0x826BE638
// 0x826BE690 is its deleting form.
VoiceMsg_c::~VoiceMsg_c() = default;

// 0x826C21E8, shared
int32_t VoiceMsg_c::GetType()
{
    return 20;
}

// 0x826C2318
void VoiceMsg_c::WriteFields(BitStream* stream)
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
void VoiceMsg_c::ReadFields(BitStream* stream)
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
void VoiceMsg_c::WriteTailFields(BitStream* stream)
{
    for (const PartyVoicePacket& packet : packets)
        BitStream_WriteBytes(stream, packet.bytes, sizeof(packet.bytes));
}

// 0x826C2428
void VoiceMsg_c::ReadTailFields(BitStream* stream)
{
    for (PartyVoicePacket& packet : packets)
        BitStream_ReadBytes(stream, packet.bytes, sizeof(packet.bytes));
}

// 0x826C25F0
std::string VoiceMsg_c::FormatMessageText(int32_t unk)
{
    std::ostringstream text;
    text << "VoiceMsg_c - slot=" << static_cast<unsigned long>(senderSlot)
         << ", channelId=" << static_cast<unsigned long>(routeKind)
         << ", num packets=" << static_cast<unsigned long>(packets.size());
    return text.str();
}

// 0x826C26A8
bool VoiceMsg_c::HandleForParty()
{
    for (const PartyVoicePacket& packet : packets)
    {
        NetVoiceRoute* const route = MultiplayerSession_FindVoiceRoute(party, 0);
        if (!route)
            continue;
        if (NetMachine* const machine = MultiplayerSession_FindMachineBySlot(party, senderSlot))
            NetVoiceRoute_QueuePackets(route, machine, static_cast<uint8_t>(packet.userIndex), packet.bytes, 1);
    }
    return true;
}

// 0x826BF6D0
NetMessage* VoiceMsg_c_Create()
{
    return new VoiceMsg_c;
}

// 0x821C9FC0
void NetVoiceRoute_SendPackets(NetVoiceRoute* route)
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
                    MultiplayerSession_SendMessage(route->party, message, NetMachine_GetPeer(target.machine));
                    message = nullptr;
                }
            }
            if (message)
                MultiplayerSession_SendMessage(route->party, message, NetMachine_GetPeer(target.machine));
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
int32_t SyncTimeMsg_c::GetType()
{
    return 23;
}

// 0x826C13D0. A reply sends the request's time plus how long it was held, then the host's clock.
void SyncTimeMsg_c::WriteFields(BitStream* stream)
{
    const uint64_t now = PartyClock_GetLocalTime() / 1000u;
    BitStream_WriteBits(stream, isRequest != 0, 1);
    if (isRequest)
    {
        requestTime = static_cast<int64_t>(now);
        BitStream_WriteBits(stream, static_cast<uint32_t>(now), kSyncTimeBits);
        return;
    }
    const int64_t held = static_cast<int32_t>(static_cast<int32_t>(now) - static_cast<int32_t>(requestArrivalTime));
    BitStream_WriteBits(stream, static_cast<uint32_t>(held + requestTime + kSyncTimeBias), kSyncTimeBits);
    const uint64_t clock = PartyClock_GetTime(&party->clock) / 1000u;
    BitStream_WriteBits(stream, static_cast<uint32_t>(clock), kSyncTimeBits);
}

// 0x826C14F0
void SyncTimeMsg_c::ReadFields(BitStream* stream)
{
    const uint64_t now = PartyClock_GetLocalTime() / 1000u;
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
std::string SyncTimeMsg_c::FormatMessageText(int32_t unk)
{
    return "SyncTimeMsg_c";
}

// 0x826C11F0. The host's clock is taken to be half a round trip old when it arrives.
bool SyncTimeMsg_c::HandleForParty()
{
    if (isRequest)
    {
        auto* const reply = new SyncTimeMsg_c;
        reply->isRequest = 0;
        reply->requestTime = requestTime;
        reply->replyArrivalTime = -1;
        reply->hostTime = -1;
        reply->requestArrivalTime = static_cast<int64_t>(PartyClock_GetLocalTime() / 1000u);
        NetMessage_SetResendInterval(reply, -1);
        MultiplayerSession_SendMessage(party, reply, peer);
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
        PartyClock_AskHost(&clock, true);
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
    clock.lastFoldTime = PartyClock_GetLocalTime();
    return true;
}

// 0x826BF920
NetMessage* SyncTimeMsg_c_Create()
{
    return new SyncTimeMsg_c;
}

// 0x8269ED90
void PartyClock_AskHost(PartyClock* clock, bool force)
{
    MultiplayerSession* const party = clock->party;
    const int32_t state = party->state;
    if (state < 1 || state > 5 || state == 2 || IsLocalHost(party))
        return;
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    if (!force && static_cast<uint32_t>(now - clock->lastAskTime) <= 2500)
        return;
    auto* const request = new SyncTimeMsg_c;
    NetMessage_SetResendInterval(request, -1);
    MultiplayerSession_SendMessage(party, request, NetMachine_GetPeer(MultiplayerSession_FindHost(party)));
    clock->lastAskTime = now;
}

// 0x8267BB18
void NetObj_SendCreateToAll(MultiplayerObject* object)
{
    if (NetObj_IsLocal(object))
    {
        for (const auto& [key, peer] : object->party->links)
        {
            if (peer->linkState == 1)
                NetObj_SendCreate(object, peer);
        }
    }
    object->isAnnounced = 1;
    object->tellsLinks = 1;
}

// 0x8267CDE8
void NetObj_SendCreate(MultiplayerObject* object, NetMachine* peer)
{
    object->createAcked[peer->peerSlot] = false;
    auto* const block = reinterpret_cast<NetFieldBlock*>(object->GetFields());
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
            if (owner && owner->AsPeers())
                owner->AsPeers()->updateCounts[peer->peerSlot] = 0;
        }
        block->peersGetUpdates[peer->peerSlot] = 0;
    }
    auto* const message = new CreateNetObjMsg_c(object, peer->key, true);
    NetMessage_SetResendInterval(message, 1000);
    MultiplayerSession_SendMessage(object->party, message, NetMachine_GetPeer(peer));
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
    desc->ReadValue(party, stream, &fieldValue);
}

// 0x8267A9F0
NetFieldState::~NetFieldState()
{
    NetFieldValue_Destroy(&fieldValue);
}

// 0x826ADCF0
void NetFieldState::Write(BitStream* stream)
{
    desc->WriteValue(party, stream, &fieldValue);
}

// 0x8268EF30
void NetClassId_Write(uint32_t value, BitStream* stream)
{
    const uint32_t start = 8 * stream->byteOffset + stream->bitOffset;
    HuffmanTree* const tree = &g_currentNetworkSettings->classCode;
    HuffmanSymbol symbol;
    HuffmanTree_EncodeSymbol(tree, HuffmanTree_MakeSymbol(&symbol, tree, value), stream);
    ++g_netValueCount;
    g_netValueBits += 8 * stream->byteOffset + stream->bitOffset - start;
}

// 0x8268EFB8
uint32_t NetClassId_Read(BitStream* stream)
{
    HuffmanTree* const tree = &g_currentNetworkSettings->classCode;
    const auto* const leaf = static_cast<HuffmanLeaf*>(HuffmanTree_DecodeSymbol(tree, tree->root, stream));
    HuffmanSymbol symbol;
    return HuffmanTree_MakeSymbol(&symbol, tree, leaf->symbol)->symbol;
}

// 0x82688688. Puts the field at the front of the party's dirty list unless it's on it already.
void MultiplayerSession_AddDirtyField(MultiplayerSession* party, NetField* field)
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
        NetFieldPeers* const peers = owner ? owner->AsPeers() : nullptr;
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
    if (owner && owner->AsPeers())
    {
        T& stored = *reinterpret_cast<T*>(&field->current.contents);
        if (value == stored)
            return;
        field->OnLocalChanging();
        stored = value;
        field->OnLocalChanged();
        if (field->desc->bypassesDirtyList)
            SendWhole(field);
        else
            MultiplayerSession_AddDirtyField(field->party, field);
        return;
    }
    if (owner && owner->AsDirect())
    {
        T& stored = *reinterpret_cast<T*>(&field->current.contents);
        if (value == stored)
            return;
        field->OnLocalChanging();
        stored = value;
    }
    else
    {
        NetFieldReceived* const pending = owner ? owner->AsReceived() : nullptr;
        if (!pending)
            return;
        T& stored = *reinterpret_cast<T*>(&pending->peerValues.contents[LocalPeer(field)]);
        if (value == stored)
            return;
        field->OnLocalChanging();
        stored = value;
    }
    field->OnLocalChanged();
    if (!field->desc->bypassesDirtyList)
        MultiplayerSession_AddDirtyField(field->party, field);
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
    if (owner && owner->AsPeers())
    {
        if (SameBytes(bytes, ValueBytes(&field->current), count))
            return;
        field->OnLocalChanging();
        NetFieldValue_SetBytes(&field->current, bytes);
        field->OnLocalChanged();
        if (field->desc->bypassesDirtyList)
            SendWhole(field);
        else
            MultiplayerSession_AddDirtyField(field->party, field);
        return;
    }
    if (owner && owner->AsDirect())
    {
        if (SameBytes(bytes, ValueBytes(&field->current), count))
            return;
        field->OnLocalChanging();
        NetFieldValue_SetBytes(&field->current, bytes);
    }
    else
    {
        NetFieldReceived* const pending = owner ? owner->AsReceived() : nullptr;
        if (!pending)
            return;
        const uint32_t peer = LocalPeer(field);
        if (SameBytes(bytes, PeerBytes(&pending->peerValues, peer), count))
            return;
        field->OnLocalChanging();
        NetFieldPeerValues_SetBytes(&pending->peerValues, peer, bytes);
    }
    field->OnLocalChanged();
    if (!field->desc->bypassesDirtyList)
        MultiplayerSession_AddDirtyField(field->party, field);
}
} // namespace

// 0x8235EDD8
const uint8_t* NetField_GetBytesForMachine(const NetField* field, const NetMachine* local)
{
    NetFieldOwner* const owner = field->owner;
    if (owner && owner->AsReceived())
        return PeerBytes(&owner->AsReceived()->peerValues, local->peerSlot);
    if (owner && owner->AsOwnerValues())
        return PeerBytes(&owner->AsOwnerValues()->peerValues, local->peerSlot);
    return ValueBytes(&field->current);
}

// 0x82356F28. The party is only read when the owner keeps values per peer.
const uint8_t* NetField_GetBytesForLocalMachine(const NetField* field)
{
    NetFieldOwner* const owner = field->owner;
    if ((owner && owner->AsReceived()) || (owner && owner->AsOwnerValues()))
        return NetField_GetBytesForMachine(field, field->party->localMachine);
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
        old->Destroy(1);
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
        old->Destroy(1);
    *slot = 0;
}
} // namespace

// 0x826871A8
void NetFieldPeerValues_SetObject(NetFieldPeerValues* values, uint32_t peer, NetFieldCounted* object)
{
    ReleaseCounted(&values->contents[peer]);
    RefPtr_AssignRaw(&values->contents[peer], object);
}

// 0x82686E58
void NetField_SetRefPtr(NetField* field, NetFieldCounted* object)
{
    NetFieldOwner* const owner = field->owner;
    uint32_t* const stored = &field->current.contents;
    if (owner && owner->AsPeers())
    {
        if (object != reinterpret_cast<NetFieldCounted*>(Caff_Pointer(*stored)))
        {
            field->OnLocalChanging();
            ReleaseCounted(stored);
            RefPtr_AssignRaw(stored, object);
            field->OnLocalChanged();
            if (field->desc->bypassesDirtyList)
                SendWhole(field);
            else
                MultiplayerSession_AddDirtyField(field->party, field);
        }
    }
    else if (owner && owner->AsDirect())
    {
        if (object != reinterpret_cast<NetFieldCounted*>(Caff_Pointer(*stored)))
        {
            field->OnLocalChanging();
            ReleaseCounted(stored);
            RefPtr_AssignRaw(stored, object);
            field->OnLocalChanged();
            if (!field->desc->bypassesDirtyList)
                MultiplayerSession_AddDirtyField(field->party, field);
        }
    }
    else if (NetFieldReceived* const pending = owner ? owner->AsReceived() : nullptr)
    {
        const uint32_t peer = LocalPeer(field);
        if (object != reinterpret_cast<NetFieldCounted*>(Caff_Pointer(pending->peerValues.contents[peer])))
        {
            field->OnLocalChanging();
            NetFieldPeerValues_SetObject(&pending->peerValues, peer, object);
            field->OnLocalChanged();
            if (!field->desc->bypassesDirtyList)
                MultiplayerSession_AddDirtyField(field->party, field);
        }
    }
    if (--object->referenceCount == 0)
        object->Destroy(1);
}

// 0x82361E38, the deleting destructor
// 0x82361E90. A kind 8 value releases its object as RefPtr_AssignRaw (0x8268BBA8) does with null.
void NetFieldValue_Destroy(NetFieldValue* value)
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
            object->Destroy(1);
        value->contents = 0;
    }
}

// 0x822B7F20. Up to four bytes are kept in the word, more at its address.
void NetFieldValue_SetBytes(NetFieldValue* value, const uint8_t* bytes)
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
void NetFieldPeerValues_SetBytes(NetFieldPeerValues* values, uint32_t peer, const uint8_t* bytes)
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
void NetField_SetPackedByte(NetField* field, const uint8_t* bytes)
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
void NetField_SetBytes6(NetField* field, const uint8_t* bytes)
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
    field->CopyLocalBytes(bytes);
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
    NetField_SetPackedByte(&static_cast<AvatarNetFields*>(object->fields)->hide, bytes);
}

// 0x8269EF28
uint64_t PartyClock_GetLocalTime()
{
    const uint64_t now = SystemClock_GetInstance()->GetMicroseconds();
    static const uint64_t s_start = now; // 0x82E2DE50
    return now - s_start;
}

// 0x8269EFA0. Each call moves at most half the time since the last into the offset.
uint64_t PartyClock_GetTime(PartyClock* clock)
{
    const uint64_t now = PartyClock_GetLocalTime();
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
void LevelGameObject_ScheduleStart(MultiplayerObject* game)
{
    const uint64_t milliseconds = PartyClock_GetTime(&game->party->clock) / 1000u;
    uint32_t delay = static_cast<uint32_t>(static_cast<int64_t>(NetLinkStatsTable_GetSlowestLatency(NetLinkStatsTable_Get())));
    if (delay <= 2500)
        delay = 2500;
    if (delay > 4000)
        delay = 4000;
    NetField_SetUIntInRange(&LevelGameFields(game)->startSyncTime, static_cast<uint32_t>(milliseconds) + delay);
}

// 0x823D6900. With a start time set, whether the party clock has reached it; without one, whether any player's
// 0x36C field is set.
bool LevelGameObject_CanStart(MultiplayerObject* game)
{
    MultiplayerSession* const party = game->party;
    const auto start = static_cast<uint32_t>(LevelGameFields(game)->startSyncTime.GetLocalValue());
    if (start)
        return PartyClock_GetTime(&party->clock) / 1000u >= start;
    MultiplayerObjectCursor cursor;
    for (NetPlayers_Begin(&cursor); !NetPlayers_IsAtEnd(&cursor); ++cursor.current)
    {
        if (static_cast<uint8_t>(SlavePlayerFields(cursor.current->second)->hasStartedChallenge.GetLocalValue()))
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
    LevelGameFields(game)->challengeGroup.CopyLocalBytes(bytes);
    BitStream stream{0, 0, bytes, 5, bytes, 5};
    for (int i = 0; i < 2; ++i)
        values[i] = BitStream_ReadBitsOrZero(&stream, kRoundWidths[i]);
}
} // namespace

// 0x824B2D08. The score and the pair go 100 up, 16 bits each.
void NetPlayer_SetScore(MultiplayerObject* player, int32_t score, const int32_t* pair)
{
    static constexpr int32_t kWidths[3] = {16, 16, 16}; // unk_82141FA4
    const uint32_t values[3] = {static_cast<uint32_t>(score + 100), static_cast<uint32_t>(pair[0] + 100),
                                static_cast<uint32_t>(pair[1] + 100)};
    uint8_t bytes[6] = {};
    BitStream stream{0, 0, bytes, 6, bytes, 6};
    for (int i = 0; i < 3; ++i)
        BitStream_WriteBits(&stream, values[i], kWidths[i]);
    NetField_SetBytes6(&SlavePlayerFields(player)->playerScore, bytes);
}

// 0x823D6A18. Packs the player value's result behind a set bit; the Xbox ignores unused.
void LevelGameObject_WritePlayerResult(MultiplayerObject* game, uint32_t value, int32_t place, int32_t score,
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
void LevelGameObject_ScheduleRound(MultiplayerObject* game, uint32_t round, bool now)
{
    uint32_t start = static_cast<uint32_t>(PartyClock_GetTime(&game->party->clock) / 1000u);
    if (!now)
    {
        uint32_t delay = static_cast<uint32_t>(static_cast<int64_t>(NetLinkStatsTable_GetSlowestLatency(NetLinkStatsTable_Get())));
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
uint32_t LevelGameObject_UpdateRound(MultiplayerObject* game)
{
    uint32_t values[2];
    ReadRound(game, values);
    if (values[0] > game->side)
    {
        if (PartyClock_GetTime(&game->party->clock) / 1000u >= values[1])
            game->side = values[0];
        return game->side;
    }
    bool raised = false;
    MultiplayerObjectCursor cursor;
    for (NetPlayers_Begin(&cursor); !NetPlayers_IsAtEnd(&cursor); ++cursor.current)
    {
        const auto round = static_cast<uint8_t>(SlavePlayerFields(cursor.current->second)->challengeGroup.GetLocalValue());
        if (round > game->side)
        {
            game->side = round;
            raised = true;
            break;
        }
    }
    if (NetObj_IsLocal(game) && raised)
        LevelGameObject_ScheduleRound(game, game->side, true);
    return game->side;
}

// 0x823D6FD0. Packs a set bit, the level's roundIndex and the winner into the finish field.
void LevelGameObject_WriteAwardPoints(MultiplayerObject* game, int32_t winner)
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
bool NetFieldPeerValues_SlotsEqual(const NetFieldPeerValues* a, uint32_t peerA, const NetFieldPeerValues* b,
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

// 0x826778E0. The peer's bit in the owner's AsPeers or AsOwnerValues block.
bool NetField_IsSendPending(NetField* field, NetMachine* machine)
{
    NetFieldOwner* const owner = field->owner;
    const uint8_t* bits;
    if (owner && owner->AsPeers())
        bits = owner->AsPeers()->pendingPeers;
    else if (owner && owner->AsOwnerValues())
        bits = owner->AsOwnerValues()->pendingPeers;
    else
        return false;
    const uint32_t peer = machine->peerSlot;
    return (bits[peer / 8] & (1 << (peer % 8))) != 0;
}

// 0x82679468. Whether the machine has the field's value: always for the local one.
bool NetField_HasReachedMachine(NetField* field, NetMachine* machine)
{
    NetFieldOwner* const owner = field->owner;
    if (owner && owner->AsPeers())
    {
        NetFieldPeers* const peers = owner->AsPeers();
        if (machine->IsLocalMachine())
            return true;
        const uint32_t peer = machine->peerSlot;
        if (NetField_IsSendPending(field, machine))
            return false;
        return peers->PeerValueEquals(peer, &field->current);
    }
    if (!owner || !owner->AsOwnerValues())
        return false;
    NetFieldOwnerValues* const values = owner->AsOwnerValues();
    if (machine->IsLocalMachine())
        return true;
    const uint32_t peer = machine->peerSlot;
    if (NetField_IsSendPending(field, machine))
        return false;
    return NetFieldPeerValues_SlotsEqual(&values->sentValues, peer, &values->peerValues, peer);
}

// 0x82679718. Whether every machine in the field's party has its value.
bool NetField_HasReachedAll(NetField* field)
{
    for (const auto& [key, machine] : field->party->machines)
    {
        if (!NetField_HasReachedMachine(field, machine))
            return false;
    }
    return true;
}

// 0x8267BBF0
bool NetObj_IsCreatedOnAllLinks(MultiplayerObject* object)
{
    bool all = true;
    for (const auto& [key, machine] : object->party->links)
        all = all && machine->linkState == 1 && object->createAcked[machine->peerSlot];
    return all;
}

// 0x8267BCE8
bool NetObj_HaveFieldsReachedAll(MultiplayerObject* object)
{
    const NetFieldBlockDesc* const desc = object->party->netObjects->classes.at(object->key.classId).fieldDescs;
    const auto* const block = reinterpret_cast<const NetFieldBlock*>(object->GetConstFields());
    bool all = true;
    for (uint32_t i = 0; i < desc->fieldCount; ++i)
    {
        if (desc->fields[i]->bypassesDirtyList)
            continue;
        NetField* const field = i < block->descs->fieldCount ? block->fields[i] : nullptr;
        NetFieldOwner* const owner = field->owner;
        if ((owner && owner->AsPeers()) || (owner && owner->AsOwnerValues()))
            all = all && NetField_HasReachedAll(field);
    }
    return all;
}

// 0x826B65B0
bool SessionArbitration_IsRunning(const SessionArbitration* object)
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
bool MultiplayerSession_CanMigrateHost(MultiplayerSession* party)
{
    const int32_t state = party->state;
    const NetMachine* const local = party->localMachine;
    if (state < 1 || state > 5 || !local || local->state != 1)
        return false;
    if (party->arbitration && SessionArbitration_IsRunning(party->arbitration))
        return false;
    return !party->isMatchOver;
}

// 0x82695848
bool MultiplayerSession_IsMigratingHost(MultiplayerSession* party)
{
    if (!MultiplayerSession_CanMigrateHost(party))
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
    field->CopyLocalBytes(bytes);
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
    field->CopyLocalBytes(bytes);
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
BitStream MigrationStream(uint8_t* bytes, uint32_t index)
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
void MigrationField_WriteFlag(NetField* field, uint32_t set)
{
    uint8_t bytes[0x50];
    field->CopyLocalBytes(bytes);
    BitStream stream{0, 0, bytes, kField25Size, bytes, kField25Size};
    BitStream_WriteBits(&stream, set, 1);
    NetField_SetBytes25(field, bytes);
}

// 0x82696160
void MigrationField_WriteBytes(NetField* field, uint32_t index, const void* data, int32_t count)
{
    uint8_t bytes[0x50];
    field->CopyLocalBytes(bytes);
    BitStream stream = MigrationStream(bytes, index);
    BitStream_WriteBytes(&stream, data, count);
    NetField_SetBytes25(field, bytes);
}

// 0x826BBC10
void MigrationField_ReadBytes(NetField* field, uint32_t index, void* out, int32_t count)
{
    uint8_t bytes[0x50];
    field->CopyLocalBytes(bytes);
    BitStream stream = MigrationStream(bytes, index);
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
void NetLinkStats_Reset(NetLinkStats* link, uint8_t isTotals, uint32_t key)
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
uint32_t PacketHistory_Sum(std::deque<uint32_t>::const_iterator first,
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
void NetLinkStats_AdjustSendRate(NetLinkStatsTable* links, NetLinkStats* link, uint64_t now)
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
void NetLinkStats_Roll(NetLinkStatsTable* links, NetLinkStats* link, uint64_t now)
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
    const uint32_t sent = PacketHistory_Sum(counts.reliableHistory.cbegin(), counts.reliableHistory.cend());
    const uint32_t lost = PacketHistory_Sum(counts.lostHistory.cbegin(), counts.lostHistory.cend());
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
    NetLinkStats_AdjustSendRate(links, link, now);
    link->packetRate = LinkRing_Put(counts.packetHistory, link->packetIndex, counts.packetCount);
    counts.packetCount = 0;
    link->byteRate = LinkRing_Put(link->byteHistory, link->byteIndex, link->byteCount);
    link->byteCount = 0;
}

// 0x82257F50. Once a second rolls every link and the totals, then takes any rate the busy peers have over the totals'
// off those above 5; each peer then earns sendRate a second in sendTokens, of which up to 2 whole go to sendsAllowed.
void NetLinkStatsTable_Update(NetLinkStatsTable* links)
{
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    links->updateInterval = now - links->lastUpdateTime;
    links->lastUpdateTime = now;
    if (now - links->lastRollTime >= 1000)
    {
        links->hasLossyLink = 0;
        for (auto& [key, link] : links->links)
            NetLinkStats_Roll(links, &link, now);
        NetLinkStats_Roll(links, links, now);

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
    NetLinkStats_Reset(this, 1, 0);
}

// 0x82D01460
NetLinkStatsTable::~NetLinkStatsTable() = default;

// 0x821BD070
NetLinkStatsTable* NetLinkStatsTable_Get()
{
    static NetLinkStatsTable s_links; // 0x82E2DF98
    return &s_links;
}

// 0x82672AB0
void NetLinkStatsTable_RemovePeer(NetLinkStatsTable* links, uint32_t peer)
{
    if (Network_FindPeer(peer)->isLoopback || Network_FindPeer(peer)->isBroadcast)
        return;
    const auto it = links->links.find(peer);
    links->sendRate = std::max(links->sendRate - it->second.sendRate, 5.0f);
    links->links.erase(it);
}

// 0x82672BB0
void NetLinkStatsTable_CountRoundTrip(NetLinkStatsTable* links, const NetMessage* ack)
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
void NetLinkStatsTable_CountPacket(NetLinkStatsTable* links, uint32_t peer, int32_t size, bool reliable)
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
float NetLinkStatsTable_GetLatency(const NetLinkStatsTable* links, uint32_t peer)
{
    return links->links.find(peer)->second.latency;
}

// 0x82672E08
uint32_t NetLinkStatsTable_GetSendsAllowed(const NetLinkStatsTable* links, uint32_t peer)
{
    return links->links.find(peer)->second.sendsAllowed;
}

// 0x82672E68
float NetLinkStatsTable_GetSlowestLatency(const NetLinkStatsTable* links)
{
    float slowest = 0.0f;
    for (const auto& [key, link] : links->links)
        slowest = std::max(slowest, link.latency);
    return slowest;
}

// 0x8236B028
void NetObj_SetLinkedObject(MultiplayerObject* object, Object* linked)
{
    object->linkedObject = linked;
}

// 0x823D7F58
MultiplayerObjectCursor* NetPlayers_Begin(MultiplayerObjectCursor* cursor)
{
    cursor->party = g_slaveParty;
    cursor->current = cursor->party->netObjects->objectsByClass.at(1).begin();
    return cursor;
}

// 0x82267030
bool NetPlayers_IsAtEnd(const MultiplayerObjectCursor* cursor)
{
    return cursor->current == cursor->party->netObjects->objectsByClass.at(1).end();
}

// 0x822B5100
MultiplayerObjectCursor* LocalNetPlayers_Begin(MultiplayerObjectCursor* cursor)
{
    cursor->party = g_slaveParty;
    cursor->current = cursor->party->netObjects->localObjectsByClass.at(1).begin();
    return cursor;
}

// 0x822B5180
bool LocalNetPlayers_IsAtEnd(const MultiplayerObjectCursor* cursor)
{
    return cursor->current == cursor->party->netObjects->localObjectsByClass.at(1).end();
}

// 0x82266F78
MultiplayerObjectMap& MultiplayerObjectMaps_Get(std::vector<MultiplayerObjectMap>& maps, uint32_t index)
{
    return maps.at(index);
}

// 0x82357FB8. Objects whose playerValue is 8 are skipped.
MultiplayerObject* NetPlayer_FindBySlot(int32_t slot)
{
    MultiplayerObjectCursor cursor;
    for (NetPlayers_Begin(&cursor); !NetPlayers_IsAtEnd(&cursor); ++cursor.current)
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
    for (NetPlayers_Begin(&cursor); !NetPlayers_IsAtEnd(&cursor); ++cursor.current)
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
uint64_t NetPlayer_GetXuid(MultiplayerObject* player)
{
    uint64_t xuid;
    PlayerObject(player)->xuid()->CopyLocalBytes(&xuid);
    return xuid;
}

// 0x826941B0. The Xbox reads each player's XUID field inline.
MultiplayerObject* MultiplayerSession_FindPlayerByXuid(MultiplayerSession* party, const uint64_t* xuid)
{
    for (const auto& entry : party->netObjects->objectsByClass.at(1))
    {
        if (NetPlayer_GetXuid(entry.second) == *xuid)
            return entry.second;
    }
    return nullptr;
}

// 0x82692D20
uint8_t NetPlayer_GetUserIndex(MultiplayerObject* player)
{
    return static_cast<uint8_t>(PlayerObject(player)->userIndex()->GetLocalValue());
}

// 0x82693270. The name stops at the first zero byte.
std::string NetPlayer_GetName(MultiplayerObject* player)
{
    constexpr uint32_t kNameBytes = 16;
    PlayerNetFields* const object = PlayerObject(player);
    std::string name;
    const uint8_t* const bytes = NetField_GetBytesForLocalMachine(object->gamerTag());
    for (uint32_t i = 0; i < kNameBytes && bytes[i]; ++i)
        name.push_back(static_cast<char>(bytes[i]));
    return name;
}

// 0x826932E0
bool NetPlayer_IsTalking(MultiplayerObject* player)
{
    VoiceChat* const voice = VoiceChat_GetInstance();
    const VoiceTalker* const talker = VoiceChat_FindTalker(voice, player);
    if (!talker || !talker->isRegistered)
        return false;
    if (NetObj_IsLocal(player))
        return VoiceChat_IsLocalUserTalking(voice, static_cast<uint8_t>(PlayerObject(player)->userIndex()->GetLocalValue()));
    const uint64_t xuid = NetPlayer_GetXuid(player);
    return VoiceChat_IsRemoteUserTalking(voice, &xuid);
}

// 0x82693B60
bool NetPlayer_IsHeardTalking(MultiplayerObject* player)
{
    if (Profiles_IsCommunicationBlocked())
        return false;
    const bool talking = NetPlayer_IsTalking(player);
    if (NetObj_IsLocal(player))
        return talking;
    if (!talking || NetPlayer_IsMuted(player, nullptr))
        return false;
    return !VoiceChat_HasPlayerMutedLocalUser(VoiceChat_GetInstance(), player);
}

// 0x826939F0. The map lookup is range-checked as the Xbox's is.
bool NetPlayer_IsMuted(MultiplayerObject* player, MultiplayerObject* other)
{
    constexpr int32_t kNotListed = 2;
    if (NetObj_IsLocal(player))
        return false;
    if (other)
    {
        const uint64_t xuid = NetPlayer_GetXuid(player);
        const int32_t user = static_cast<uint8_t>(PlayerObject(other)->userIndex()->GetLocalValue());
        return Profile_GetMuteStateForPad(user, &xuid) != kNotListed;
    }
    for (const auto& [key, entry] : player->party->netObjects->localObjectsByClass.at(1))
    {
        if (!static_cast<uint8_t>(PlayerObject(entry)->isAi()->GetLocalValue()) && NetPlayer_IsMuted(player, entry))
            return true;
    }
    return false;
}

// 0x8268C338
NetMachine* MultiplayerSession_FindMachineByPeer(MultiplayerSession* party, int32_t peer)
{
    for (const auto& [key, value] : party->machines)
    {
        if (value->peerId == peer)
            return value;
    }
    return nullptr;
}

// 0x8268C3F0
NetMachine* MultiplayerSession_FindMachineByKey(MultiplayerSession* party, uint32_t key)
{
    const auto it = party->machines.find(key);
    return it == party->machines.end() ? nullptr : it->second;
}

// 0x8268C498
NetMachine* MultiplayerSession_FindMachineBySlot(MultiplayerSession* party, uint32_t slot)
{
    for (const auto& [key, machine] : party->machines)
    {
        if (machine->peerSlot == slot)
            return machine;
    }
    return nullptr;
}

// 0x8268C608
int32_t NetMachine_GetPeer(NetMachine* peer)
{
    if (peer->peerId != -1)
        peer->IsLocalMachine();
    return peer->peerId;
}

// 0x823DF0A0. Makes the message's record on first use and sets how often it's sent.
void NetMessage_SetResendInterval(NetMessage* message, int32_t interval)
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
