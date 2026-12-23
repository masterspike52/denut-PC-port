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
    uint16_t unused;
    XnKid session;
    uint64_t sender;      // its MachineId
    uint32_t association; // the sender's number for the association, or for the look-up a packet belongs to
    uint32_t echo;        // the receiver's
};
static_assert(sizeof(PacketHeader) == 32);
constexpr uint32_t kMaxPacket = 1400; // with the header; it fits one Ethernet frame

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
udp::Endpoint EndpointOf(const XnAddr& address); // where the machine last sent from, else as its XnAddr says
void LearnRoute(uint64_t machine, const udp::Endpoint& endpoint);

bool SendPacket(const udp::Endpoint& to, PacketType type, const XnKid& session, uint32_t association, uint32_t echo,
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
