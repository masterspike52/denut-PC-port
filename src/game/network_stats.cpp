#include <algorithm>
#include <cstring>
#include <iterator>

#include "core/memory.h"
#include "core/system_clock.h"
#include "game/net_message.h"
#include "game/network.h"

namespace
{
constexpr int32_t kStatPeer = 2;
constexpr int32_t kStatMissed = 33;    // a sequence number that never arrived
constexpr int32_t kStatRepeat = 34;    // one that arrived again
constexpr int32_t kStatOutside = 35;   // one outside the window
constexpr int32_t kStatPeak = 43;
constexpr size_t kCaptureSize = 2400;

using StatRows = int32_t[25][48];

// Rows 0 and 1 count, row 2 sums the flagged, then 11 seconds of counts and 11 of flagged sums.
void AddStat(StatRows& rows, int32_t stat, int32_t value, int32_t flagged)
{
    rows[0][stat] += value;
    rows[1][stat] += value;
    rows[2][stat] += flagged;
    rows[3 + g_networkStatsRow][stat] += value;
    rows[14 + g_networkStatsRow][stat] += flagged;
}

void KeepPeak(StatRows& rows, int32_t stat, int32_t value)
{
    if (value > rows[0][stat])
        rows[0][stat] = value;
    if (value > rows[1][stat])
    {
        rows[1][stat] = value;
        rows[2][stat] = 0;
    }
    if (value > rows[3 + g_networkStatsRow][stat])
    {
        rows[3 + g_networkStatsRow][stat] = value;
        rows[14 + g_networkStatsRow][stat] = 0;
    }
}

// Everything but row 0, this update's.
void ClearRecent(StatRows& rows)
{
    for (int32_t row = 1; row < 25; ++row)
        std::fill(std::begin(rows[row]), std::end(rows[row]), 0);
}

void ClearRow(StatRows& rows, int32_t row)
{
    std::fill(std::begin(rows[row]), std::end(rows[row]), 0);
}

uint8_t* Received(PeerSequenceState* state)
{
    return reinterpret_cast<uint8_t*>(state + 1);
}

uint32_t SequenceCount(int32_t type)
{
    return 1u << g_messageSequenceBits[type];
}
} // namespace

int32_t g_networkStats[25][48];
uint32_t g_hasSequenceState;
uint32_t g_networkStatsEnabled;
int32_t g_networkStatsRow;
uint32_t g_networkStatsSecond;
uint32_t g_readingPeer;
int32_t g_statsMessageTypeCount;
int32_t (*g_messageTypeStats)[25][48];
char (*g_messageTypeNames)[65];
uint32_t g_ignoresAcks;
uint32_t g_keepsAckedMessages;
uint32_t g_statsCountPeerZero = 1;
uint32_t g_statsOnlyOnePeer;
int32_t g_statsPeer;
int32_t g_statsExcludedKind;
uint32_t g_captureDisabled;
uint16_t g_nextCaptureNumber;
int32_t g_lastCaptureNumber = -1;
float flt_82D89578 = 5.0f;
float flt_82D8957C = 5.0f;
float flt_82D89580 = 5.0f;
float flt_82D89584 = 50.0f;
float flt_82D89588 = 50.0f;

// 0x826752E8. Walks the record's ring of packet numbers from the oldest.
bool MultiplayerPrompts_util_826752E8(const NetMessage* message, int32_t packet)
{
    const NetMessageResendRecord* const record = message->resendRecord;
    uint32_t i = static_cast<uint32_t>(record->oldestPacket);
    if (record->packetNumbers[i] == packet)
        return true;
    while (i != static_cast<uint32_t>(record->newestPacket))
    {
        i = i + 1 < 20 ? i + 1 : 0;
        if (record->packetNumbers[i] == packet)
            return true;
    }
    return false;
}

// 0x82675350
NetMessage* MultiplayerPrompts_util_helper_82675350(BitStream* stream, int32_t peer)
{
    const int32_t type = g_readMessageType(stream);
    if (type < 0 || type >= g_messageTypeCount)
        return nullptr;
    if (peer == SharedVf0_util_8226BDB0() && !g_messageAllowsBroadcast[type])
        return nullptr;
    NetMessage* (*const make)() = g_messageCreators[type];
    return make ? make() : nullptr;
}

// 0x826753E0. Each received window starts with the quarter ahead of the newest marked.
PeerSequenceState** SharedVf0_util_helper_826753E0()
{
    g_hasSequenceState = 1;
    size_t size = sizeof(PeerSequenceState*) * g_messageTypeCount;
    for (int32_t type = 0; type < g_messageTypeCount; ++type)
    {
        if (g_messageSequenceBits[type] > 0)
            size += ((SequenceCount(type) + 7) >> 3) + sizeof(PeerSequenceState);
    }
    auto* const block = static_cast<uint8_t*>(Mem_Alloc(static_cast<uint32_t>(size)));
    auto* const table = reinterpret_cast<PeerSequenceState**>(block);
    uint8_t* next = block + sizeof(PeerSequenceState*) * g_messageTypeCount;
    for (int32_t type = 0; type < g_messageTypeCount; ++type)
    {
        if (g_messageSequenceBits[type] <= 0)
        {
            table[type] = nullptr;
            continue;
        }
        auto* const state = reinterpret_cast<PeerSequenceState*>(next);
        table[type] = state;
        const uint32_t count = SequenceCount(type);
        state->nextToSend = 0;
        state->newestAcked = count - 1;
        state->oldestQueued = 0;
        state->newestReceived = count - 1;
        uint32_t ahead = (count >> 2) + state->newestReceived;
        if (ahead >= count)
            ahead -= count;
        const int32_t bytes = static_cast<int32_t>((count + 7) >> 3);
        const int32_t aheadByte = static_cast<int32_t>(ahead >> 3);
        uint8_t* const received = Received(state);
        for (int32_t i = 0; i < bytes; ++i)
        {
            if (i < aheadByte)
                received[i] = 0;
            else if (i == aheadByte)
                received[i] = static_cast<uint8_t>(0xFF << ((ahead & 7) + 1));
            else
                received[i] = 0xFF;
        }
        next = received + bytes;
    }
    return table;
}

// 0x82675548
void MultiplayerPrompts_util_helper_82675548(int32_t peer, int32_t type, uint8_t missed)
{
    for (; missed; missed >>= 1)
    {
        if (missed & 1)
        {
            MultiplayerPrompts_util_82675C90(peer, kStatPeer, kStatMissed, 1, 0);
            MultiplayerPrompts_util_82675DB0(type, kStatMissed, 1, 0);
        }
    }
}

// 0x826755C0. Clears the bits from a quarter ahead of the old newest to a quarter ahead of the new one.
void MultiplayerPrompts_util_helper_826755C0(PeerSequenceState** state, int32_t type, uint32_t sequence)
{
    PeerSequenceState* const numbers = state[type];
    uint8_t* const received = Received(numbers);
    const uint32_t count = SequenceCount(type);
    const uint32_t old = numbers->newestReceived;
    numbers->newestReceived = sequence;
    uint32_t from = (count >> 2) + old;
    if (from >= count)
        from -= count;
    uint32_t to = (count >> 2) + sequence;
    if (to >= count)
        to -= count;
    const int32_t peer = static_cast<int32_t>(g_readingPeer);
    const uint32_t fromByte = from >> 3;
    const uint32_t toByte = to >> 3;
    const uint32_t fromBit = from & 7;
    const uint32_t toBit = to & 7;
    const bool split = fromByte != toByte || toBit < fromBit;
    uint32_t i = fromByte;
    if (split)
    {
        const auto keep = static_cast<uint8_t>((1 << (fromBit + 1)) - 1);
        MultiplayerPrompts_util_helper_82675548(peer, type, static_cast<uint8_t>(~(received[fromByte] | keep)));
        i = fromByte + 1;
        received[fromByte] &= keep;
    }
    if (i > toByte)
    {
        for (const uint32_t bytes = (count + 7) >> 3; i != bytes; ++i)
        {
            MultiplayerPrompts_util_helper_82675548(peer, type, static_cast<uint8_t>(~received[i]));
            received[i] = 0;
        }
        i = 0;
    }
    for (; i != toByte; ++i)
    {
        MultiplayerPrompts_util_helper_82675548(peer, type, static_cast<uint8_t>(~received[i]));
        received[i] = 0;
    }
    if (split)
    {
        const auto keep = static_cast<uint8_t>(0xFF << (toBit + 1));
        MultiplayerPrompts_util_helper_82675548(peer, type, static_cast<uint8_t>(~(received[toByte] | keep)));
        received[toByte] &= keep;
    }
    if (fromByte == toByte && toBit > fromBit)
    {
        const auto keep = static_cast<uint8_t>(((1 << (fromBit + 1)) - 1) | (0xFF << (toBit + 1)));
        MultiplayerPrompts_util_helper_82675548(peer, type, static_cast<uint8_t>(~(received[toByte] | keep)));
        received[toByte] &= keep;
    }
}

// 0x826757B0. Lowers each type's oldest still out to the sequenced messages on the list that are older.
void MultiplayerPrompts_util_826757B0(PeerSequenceState** state, const IntrusiveList* list)
{
    for (NetMessage* message = list->first; message; message = message->next)
    {
        if (g_messageSequenceBits[message->vf1()] <= 0 || !message->hasSequence)
            continue;
        const uint32_t sequence = message->sequence;
        const int32_t type = message->vf1();
        PeerSequenceState* const numbers = state[type];
        const uint32_t count = 1u << g_messageSequenceBits[type];
        const uint32_t oldest = numbers->oldestQueued;
        uint32_t behind = numbers->nextToSend - (count >> 1);
        if (behind > count)
            behind += count;
        if (oldest <= behind)
        {
            if (sequence >= behind || sequence < oldest)
                numbers->oldestQueued = sequence;
        }
        else if (sequence >= behind && sequence < oldest)
        {
            numbers->oldestQueued = sequence;
        }
    }
}

// 0x82675890. The window runs from half behind the newest to a quarter ahead of it.
bool MultiplayerPrompts_util_82675890(PeerSequenceState** state, int32_t type, uint32_t sequence)
{
    PeerSequenceState* const numbers = state[type];
    uint8_t* const received = Received(numbers);
    if (received[sequence >> 3] & (1 << (sequence & 7)))
    {
        MultiplayerPrompts_util_82675C90(static_cast<int32_t>(g_readingPeer), kStatPeer, kStatRepeat, 1, 0);
        MultiplayerPrompts_util_82675DB0(type, kStatRepeat, 1, 0);
        return false;
    }
    const uint32_t newest = numbers->newestReceived;
    const uint32_t count = SequenceCount(type);
    uint32_t ahead = (count >> 2) + newest;
    if (ahead >= count)
        ahead -= count;
    uint32_t behind = newest - (count >> 1);
    if (behind >= count)
        behind += count;
    const bool inside = ahead <= behind ? sequence > behind || sequence <= ahead
                                        : sequence > behind && sequence <= ahead;
    if (!inside)
    {
        MultiplayerPrompts_util_82675C90(static_cast<int32_t>(g_readingPeer), kStatPeer, kStatOutside, 1, 0);
        MultiplayerPrompts_util_82675DB0(type, kStatOutside, 1, 0);
        return false;
    }
    received[sequence >> 3] |= static_cast<uint8_t>(1 << (sequence & 7));
    const bool newer = ahead <= newest ? sequence > newest || sequence <= ahead
                                       : sequence > newest && sequence <= ahead;
    if (newer)
        MultiplayerPrompts_util_helper_826755C0(state, type, sequence);
    return true;
}

// 0x82675A00
bool MultiplayerPrompts_util_82675A00(int32_t peer, int32_t kind)
{
    if (!g_networkStatsEnabled || (!g_statsCountPeerZero && !peer) || (g_statsOnlyOnePeer && peer != g_statsPeer))
        return false;
    if (g_statsExcludedKind == 1)
        return kind != 1;
    if (g_statsExcludedKind == 2)
        return kind != 2;
    return true;
}

// 0x82675A78
void Network_InitSessions_helper_82675A78()
{
    flt_82D89588 = 0.0f;
    flt_82D89578 = 0.0f;
    flt_82D8957C = 0.0f;
    flt_82D89580 = 0.0f;
    flt_82D89584 = 0.0f;
    ClearRecent(g_networkStats);
    for (int32_t type = 0; type < g_statsMessageTypeCount; ++type)
        ClearRecent(g_messageTypeStats[type]);
}

// 0x82675B50. Row 0 starts as whatever Mem_Alloc hands back.
void Network_InitSessions_helper_82675B50(int32_t count)
{
    g_statsMessageTypeCount = count;
    g_messageTypeStats = static_cast<int32_t(*)[25][48]>(Mem_Alloc(static_cast<uint32_t>(sizeof(StatRows) * count)));
    g_messageTypeNames = static_cast<char(*)[65]>(Mem_Alloc(static_cast<uint32_t>(65 * count)));
    for (int32_t type = 0; type < g_statsMessageTypeCount; ++type)
    {
        ClearRecent(g_messageTypeStats[type]);
        g_messageTypeNames[type][0] = '\0';
    }
}

// 0x8225FBF0
void MultiplayerPrompts_util_helper_8225FBF0()
{
    ClearRow(g_networkStats, 0);
    for (const auto& [id, peer] : g_netPeers)
        ClearRow(peer->stats, 0);
    for (int32_t type = 0; type < g_statsMessageTypeCount; ++type)
        ClearRow(g_messageTypeStats[type], 0);
}

// 0x821D3190
void MultiplayerPrompts_util_helper_821D3190()
{
    const uint32_t second = static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds() / 1000);
    if (second == g_networkStatsSecond)
        return;
    g_networkStatsSecond = second;
    g_networkStatsRow = (g_networkStatsRow + 1) % 11;
    const int32_t count = 3 + g_networkStatsRow;
    const int32_t flagged = 14 + g_networkStatsRow;
    ClearRow(g_networkStats, count);
    ClearRow(g_networkStats, flagged);
    for (const auto& [id, peer] : g_netPeers)
    {
        ClearRow(peer->stats, count);
        ClearRow(peer->stats, flagged);
    }
    for (int32_t type = 0; type < g_statsMessageTypeCount; ++type)
    {
        ClearRow(g_messageTypeStats[type], count);
        ClearRow(g_messageTypeStats[type], flagged);
    }
}

// 0x82675C20
void Network_InitSessions_helper_82675C20(int32_t type, const char* name)
{
    if (type < 0 || type >= g_statsMessageTypeCount)
        return;
    std::strncpy(g_messageTypeNames[type], name, 64);
    g_messageTypeNames[type][64] = '\0';
}

// 0x82675C90
void MultiplayerPrompts_util_82675C90(int32_t peer, int32_t kind, int32_t stat, int32_t value, int32_t flagged)
{
    if (!MultiplayerPrompts_util_82675A00(peer, kind))
        return;
    AddStat(Network_FindPeer(static_cast<uint32_t>(peer))->stats, stat, value, flagged);
    AddStat(g_networkStats, stat, value, flagged);
}

// 0x82675DB0
void MultiplayerPrompts_util_82675DB0(int32_t type, int32_t stat, int32_t value, int32_t flagged)
{
    if (g_networkStatsEnabled && type < g_statsMessageTypeCount)
        AddStat(g_messageTypeStats[type], stat, value, flagged);
}

// 0x82675E70
void MultiplayerPrompts_shared_82675E70(int32_t peer, int32_t kind, int32_t value)
{
    if (!MultiplayerPrompts_util_82675A00(peer, kind))
        return;
    KeepPeak(Network_FindPeer(static_cast<uint32_t>(peer))->stats, kStatPeak, value);
    KeepPeak(g_networkStats, kStatPeak, value);
}

// 0x82675F70
PacketCapture* MultiplayerPrompts_shared_82675F70()
{
    static PacketCapture s_capture; // 0x82E2B7A8
    return &s_capture;
}

// 0x82675FF8. A sent packet keeps the bytes written so far, a received one the whole buffer.
void MultiplayerPrompts_shared_82675FF8(PacketCapture* capture, const BitStream* stream, int32_t peer, int32_t relayedPeer,
                                        int32_t kind, bool sent, bool isSplit, uint64_t now)
{
    if (g_captureDisabled)
        return;
    const uint32_t size = sent ? stream->byteOffset + (stream->bitOffset != 0) : stream->size;
    auto* const copy = static_cast<uint8_t*>(Mem_Alloc(size));
    std::memcpy(copy, stream->bytes, size);
    CapturedPacket packet;
    packet.bytes = copy;
    packet.stream = {0, 0, copy, size, copy, size};
    packet.peer = peer;
    packet.relayedPeer = relayedPeer;
    packet.statKind = kind;
    packet.wasSent = sent;
    packet.isSplit = isSplit;
    packet.time = now;
    const uint16_t number = g_nextCaptureNumber;
    g_nextCaptureNumber = number == 0xFFFF ? 0 : static_cast<uint16_t>(number + 1);
    capture->packets[number] = packet;
    if (capture->packets.size() == 1)
        capture->oldest = capture->packets.begin();
    if (capture->packets.size() > kCaptureSize)
    {
        const auto oldest = capture->oldest;
        const uint16_t next = oldest->first == 0xFFFF ? 0 : static_cast<uint16_t>(oldest->first + 1);
        capture->oldest = capture->packets.find(next);
        if (oldest->second.bytes)
            Mem_Free(oldest->second.bytes);
        capture->packets.erase(oldest);
    }
    g_lastCaptureNumber = number;
}

// 0x82676910
PacketCapture::PacketCapture() = default;

// 0x82676370. The copies of the bytes aren't freed.
// 0x82D01518, the atexit thunk to it
PacketCapture::~PacketCapture() = default;
