#include <algorithm>
#include <cstring>
#include <iterator>

#include "game/huffman.h"
#include "game/live_challenges.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/net_message.h"
#include "game/net_object_factories.h"
#include "game/network.h"
#include "game/network_enum.h"
#include "game/party_party.h"
#include "game/party_slave.h"
#include "game/replay_download.h"

uint8_t g_networkInitialised; // 0x82E19C28, set once Network_InitSessions has run; nothing reads it

namespace
{
// The parties are Network_InitSessions' statics on the Xbox, at 0x82E2E338, 0x82E297D0 and 0x82E2F630.
PartyNetParty& PartyParty()
{
    // 0x82D00F60, its destructor at exit
    static PartyNetParty party(0, "Party");
    return party;
}

SlaveNetParty& SlaveParty()
{
    // 0x82D00F48, its destructor at exit
    static SlaveNetParty slave(1, "Slave");
    return slave;
}

StatsNetParty& StatsParty()
{
    // 0x82D00F30, its destructor at exit
    static StatsNetParty stats(2, "Stats");
    return stats;
}
} // namespace

// 0x824B4180
void Network_InitSessions()
{
    UsesStr_objNetObj_c();
    UsesStr_banjoactorNetObj_c();
    g_networkSettings.unk94 = 0.1f;
    g_networkSettings.isDebugMode = 0;
    std::fill(std::begin(g_networkSettings.unk98), std::end(g_networkSettings.unk98), 0.0f);
    std::memset(g_networkSettings.unk16C, 0, sizeof(g_networkSettings.unk16C));
    g_currentNetworkSettings = &g_networkSettings;
    Network_InitSessions_helper_82699F20();
    PartyNetParty& party = PartyParty();
    SlaveNetParty& slave = SlaveParty();
    StatsNetParty& stats = StatsParty();
    party.vf0();
    slave.vf0();
    stats.vf0();
    g_networkStatsEnabled = 0;
    Live_Init();
    UsesStr_livechallenges_loctext();
    g_networkInitialised = 1;
    Common_util_821BCFB8();
    Common_util_8226C0B8();
    Network_util_824E6CC8();
}

// 0x82358768. With the heap out the code stays null; the Xbox traps when it's made with no records.
bool Live_Init()
{
    g_partyParty = &PartyParty();
    g_slaveParty = &SlaveParty();
    g_statsParty = &StatsParty();
    UsesStr_live_networkenum_helper_8235BD10(g_partyParty);
    g_networkEnumCount = 0;
    AssetId id;
    NamedAssets_Find("live_networkenum", &id);
    Live_LoadNetworkEnumAsset(&id);
    NamedAssets_Find("dlc_live_networkenum", &id);
    Live_LoadNetworkEnumAsset(&id);
    g_networkEnumHuffman = new HuffmanTree(static_cast<uint32_t>(g_networkEnumWeights.size()), &g_networkEnumWeights.at(0), false);
    Live_LoadPartyParams();
    UsesStr_live_networkenum_helper_826968A0(g_slaveParty, "Main");
    UsesStr_live_networkenum_helper_826968A0(g_partyParty, "Main");
    g_isNetworkReady = 1;
    return true;
}
