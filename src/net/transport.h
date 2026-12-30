#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "game/network.h"
#include "net/udp.h"

// XNet's part on the PC: machines, session keys and secure associations between them, over one UDP socket.
namespace net
{
enum class PacketType : uint8_t
{
    Connect = 1, // the sender's XnAddr and its proof of the session's key
    Accept,      // the sender's XnAddr
    Data,
    KeepAlive,
    Disconnect,
    QosProbe,
    QosReply,
    Search,
    SearchReply,
};

struct PacketHeader // both ends are PCs, so numbers go out as they are
{
    uint32_t magic;
    uint8_t version;
    PacketType type;
    uint16_t flags;
    XnKid session;
    uint64_t sender;      // its MachineId
    uint32_t association; // the sender's number for the association, or for the look-up a packet belongs to
    uint32_t echo;        // the receiver's
};
static_assert(sizeof(PacketHeader) == 32);
constexpr uint32_t kMaxPacket = 1400; // with the header; it fits one Ethernet frame, also with the relay's own
constexpr uint16_t kHearsYou = 1;     // a flag: the receiver's packets reach the sender without the relay

// How a packet came or goes: straight, or through the online service's relay to the player whose XUID is set. The
// endpoint's port is that player's own then.
struct Path
{
    udp::Endpoint endpoint;
    uint64_t player = 0;
};

// What XNetGetConnectStatus answers.
constexpr int32_t kStatusIdle = 0;
constexpr int32_t kStatusPending = 1;
constexpr int32_t kStatusConnected = 2;
constexpr int32_t kStatusLost = 3;

uint64_t NowMilliseconds();
uint64_t NowMicroseconds();
void FillRandom(void* bytes, size_t size);
bool SameBytes(const XnKid& a, const XnKid& b);

void Startup(); // counted: the game starts XNet twice
void Shutdown();
// Opens the UDP socket and starts the thread serving it. That waits for the first session or look-up, so that Windows
// doesn't ask about the firewall before then.
bool Open();
bool IsOpen();
void WakeService(); // has that thread step the look-ups and searches now

// This machine, new each time the game starts. Other machines tell it by the number in its XnAddr.
const XnAddr& LocalXnAddr();
uint64_t MachineId();
uint64_t MachineIdOf(const XnAddr& address);
// An answer came from the machine that way, so packets reach both ends by it.
void LearnRoute(uint64_t machine, const Path& path);

// The player signed in to the online service, 0 for none. The machine's XnAddr has it from the next session on, and
// that's how others find them through the relay.
void SetOnlinePlayer(uint64_t xuid);
struct Relay
{
    udp::Endpoint server; // no address when there's none
    uint8_t key[16];      // which shows it who registers
    uint32_t ownAddress;  // this PC's, as the internet sees it
    bool isOnlyWay;       // nothing goes straight, for tests
};
void SetRelay(const Relay& relay);

bool SendPacket(const Path& to, PacketType type, const XnKid& session, uint32_t association, uint32_t echo,
                const void* payload, uint32_t size);
// Every way the machine may be reached, unless it's known which one works.
bool SendToMachine(const XnAddr& to, PacketType type, const XnKid& session, uint32_t association, uint32_t echo,
                   const void* payload, uint32_t size);
bool BroadcastPacket(PacketType type, const XnKid& session, uint32_t association, const void* payload, uint32_t size);

// Machines may only connect to a session whose key is registered. Counted; the last unregister ends its associations.
bool RegisterKey(const XnKid& session, const XnKey& key);
void UnregisterKey(const XnKid& session);

struct QosListener
{
    bool enabled = false;
    bool disabled = false; // it answers, but to go away
    std::vector<uint8_t> data;
};
// XNetQosListen for the session; false when its key isn't registered or the data is too long.
bool SetListener(const XnKid& session, uint32_t flags, const uint8_t* data, uint32_t size);
std::optional<QosListener> FindListener(const XnKid& session);

// Secure addresses, as the XNet calls take them; the errors are Winsock's.
int32_t AddressOf(const XnAddr& machine, const XnKid& session, uint32_t* address);
int32_t MachineOf(uint32_t address, XnAddr* machine, XnKid* session);
int32_t Connect(uint32_t address);
int32_t Unregister(uint32_t address);
int32_t StatusOf(uint32_t address);
int32_t SendData(uint32_t address, const void* data, uint32_t size);

// Packets from connected machines are kept only while the game has its secure socket open.
void OpenInbox();
void CloseInbox();
struct ReceivedData
{
    uint32_t address; // the sender's secure address
    std::vector<uint8_t> data;
};
std::optional<ReceivedData> TakeReceived();
} // namespace net
