#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

#include "game/network.h"
#include "libraries/xnet.h"
#include "net/transport.h"
#include "net/udp.h"

// The game's sockets: the secure one, whose addresses are XNet's, and the plain one it broadcasts with on the LAN.
namespace
{
using namespace net;

constexpr int32_t kFamilyInternet = 2;   // AF_INET
constexpr int32_t kTypeDatagram = 2;     // SOCK_DGRAM
constexpr int32_t kProtocolUdp = 17;     // IPPROTO_UDP
constexpr int32_t kProtocolVdp = 254;    // IPPROTO_VDP
constexpr int32_t kLevelSocket = 0xFFFF; // SOL_SOCKET
constexpr int32_t kOptionBroadcast = 32; // SO_BROADCAST
constexpr uint32_t kEthernetActive = 1;  // the XNET_ETHERNET_LINK flags
constexpr uint32_t kEthernet100 = 2;
constexpr uint32_t kEthernet10 = 4;
constexpr uint32_t kEthernetFullDuplex = 8;
constexpr uint32_t kEthernetWireless = 0x20;
constexpr uint32_t kAddressNone = 1;     // the XNET_GET_XNADDR flags
constexpr uint32_t kAddressEthernet = 2;
constexpr uint32_t kAddressDhcp = 8;
constexpr uint32_t kAddressGateway = 0x20;
constexpr uint32_t kAddressDns = 0x40;
constexpr uint32_t kMaxBroadcast = 1400;

// Goes before each broadcast: Windows hands a sender its own ones back, and the Xbox doesn't.
struct BroadcastHeader
{
    uint32_t magic;
    uint32_t unused;
    uint64_t sender;
};
constexpr uint32_t kBroadcastMagic = 0x424E4E44; // "DNNB"

struct GameSocket
{
    std::shared_ptr<udp::Socket> plain; // null for a secure one
    uint32_t address = 0;
    uint16_t port = 0;
    bool waiting = false; // a plain one's bind is still to be done
};

std::mutex s_mutex;
std::map<uint32_t, GameSocket> s_sockets;
uint32_t s_nextSocket = 1;
uint32_t s_users = 0; // WSAStartup calls to undo
thread_local int32_t s_lastError = 0;

int32_t Fail(int32_t error)
{
    s_lastError = error;
    return -1;
}

int32_t FailLast()
{
    return Fail(udp::LastError());
}

bool Find(uint32_t socket, GameSocket* out)
{
    std::lock_guard lock(s_mutex);
    const auto found = s_sockets.find(socket);
    if (found == s_sockets.end())
        return false;
    *out = found->second;
    return true;
}

// Does the plain socket's bind that NetDll_bind_thunk put off.
bool BindNow(uint32_t socket)
{
    std::lock_guard lock(s_mutex);
    const auto found = s_sockets.find(socket);
    if (found == s_sockets.end() || !found->second.waiting)
        return true;
    GameSocket& entry = found->second;
    if (!udp::Bind(entry.plain.get(), {entry.address, entry.port}, true))
        return false;
    entry.waiting = false;
    return true;
}

std::vector<uint8_t> Gather(const WsaBuf* buffers, uint32_t count)
{
    std::vector<uint8_t> data;
    for (uint32_t i = 0; i < count; ++i)
        data.insert(data.end(), buffers[i].bytes, buffers[i].bytes + buffers[i].length);
    return data;
}

// Returns what fitted.
uint32_t Scatter(const WsaBuf* buffers, uint32_t count, const uint8_t* data, uint32_t size)
{
    uint32_t done = 0;
    for (uint32_t i = 0; i < count && done < size; ++i)
    {
        const uint32_t part = std::min(buffers[i].length, size - done);
        std::memcpy(buffers[i].bytes, data + done, part);
        done += part;
    }
    return done;
}
} // namespace

// 0x82A05530. Winsock itself starts with the first socket and stays up until the game exits.
int32_t WSAStartup(uint16_t version, WsaData* data)
{
    constexpr int32_t kSystemNotReady = 10091; // WSASYSNOTREADY
    if (!data)
        return 10014; // WSAEFAULT
    *data = {};
    data->version[0] = static_cast<uint8_t>(version);
    data->version[1] = static_cast<uint8_t>(version >> 8);
    if (!udp::Startup())
        return kSystemNotReady;
    std::lock_guard lock(s_mutex);
    ++s_users;
    return 0;
}

// 0x82A05540. The last one closes the sockets.
int32_t NetDll_WSACleanup_thunk()
{
    std::map<uint32_t, GameSocket> closed;
    {
        std::lock_guard lock(s_mutex);
        if (!s_users)
            return Fail(udp::kErrorNotStarted);
        if (--s_users)
            return 0;
        closed.swap(s_sockets);
    }
    net::CloseInbox();
    return 0;
}

// 0x821CB248
int32_t j_NetDll_WSAGetLastError()
{
    return s_lastError;
}

// 0x82A05548. Sockets never block here, which is how the game sets them.
uint32_t NetDll_socket_thunk(int32_t family, int32_t type, int32_t protocol)
{
    GameSocket socket;
    {
        std::lock_guard lock(s_mutex);
        if (!s_users)
        {
            Fail(udp::kErrorNotStarted);
            return kSocketError;
        }
    }
    if (family != kFamilyInternet || type != kTypeDatagram || (protocol != kProtocolUdp && protocol != kProtocolVdp))
    {
        Fail(udp::kErrorNoProtocol);
        return kSocketError;
    }
    if (protocol == kProtocolUdp)
    {
        socket.plain = std::shared_ptr<udp::Socket>(udp::Open(), udp::Close);
        if (!socket.plain)
        {
            FailLast();
            return kSocketError;
        }
    }
    else
    {
        net::OpenInbox();
    }
    std::lock_guard lock(s_mutex);
    const uint32_t handle = s_nextSocket++;
    s_sockets.emplace(handle, std::move(socket));
    return handle;
}

// 0x82A05580
int32_t NetDll_ioctlsocket_thunk(uint32_t socket, uint32_t command, uint32_t* value)
{
    GameSocket found;
    if (!Find(socket, &found))
        return Fail(udp::kErrorNotSocket);
    if (command != kFionbio || !value || !*value)
        return Fail(udp::kErrorNotSupported);
    return 0;
}

// 0x82A05598
int32_t setsockopt(uint32_t socket, int32_t level, int32_t option, const void* value, int32_t length)
{
    GameSocket found;
    if (!Find(socket, &found))
        return Fail(udp::kErrorNotSocket);
    if (level != kLevelSocket || option != kOptionBroadcast || !found.plain)
        return Fail(udp::kErrorNoOption);
    int32_t allow = 0;
    if (!value || length < static_cast<int32_t>(sizeof(allow)))
        return Fail(udp::kErrorInvalid);
    std::memcpy(&allow, value, sizeof(allow));
    return udp::AllowBroadcast(found.plain.get(), allow != 0) ? 0 : FailLast();
}

// 0x82A05608. A secure socket's port only marks the packets' sender. The game binds the plain one at startup, but
// Windows' firewall question should wait for network play, so that's put off until it sends or a session is there.
int32_t NetDll_bind_thunk(uint32_t socket, const SockAddrIn* address, int32_t length)
{
    if (!address || length < static_cast<int32_t>(sizeof(SockAddrIn)))
        return Fail(udp::kErrorInvalid);
    std::lock_guard lock(s_mutex);
    const auto found = s_sockets.find(socket);
    if (found == s_sockets.end())
        return Fail(udp::kErrorNotSocket);
    GameSocket& entry = found->second;
    entry.address = address->address;
    entry.port = address->port;
    entry.waiting = entry.plain != nullptr;
    return 0;
}

// 0x82A05720. The game's packets need no change for VDP: its clear part is just the first of the payload.
int32_t WSASendTo(uint32_t socket, WsaBuf* buffers, uint32_t count, uint32_t* sent, uint32_t, const SockAddrIn* to,
                  int32_t length, void*, void*)
{
    if (sent)
        *sent = 0;
    GameSocket found;
    if (!Find(socket, &found))
        return Fail(udp::kErrorNotSocket);
    if (!buffers || !to || length < static_cast<int32_t>(sizeof(SockAddrIn)))
        return Fail(udp::kErrorInvalid);
    const std::vector<uint8_t> data = Gather(buffers, count);
    const auto size = static_cast<uint32_t>(data.size());
    if (!found.plain)
    {
        if (const int32_t error = net::SendData(to->address, data.data(), size))
            return Fail(error);
    }
    else
    {
        if (!BindNow(socket))
            return FailLast();
        const BroadcastHeader header{kBroadcastMagic, 0, net::MachineId()};
        std::vector<uint8_t> packet(sizeof(header) + data.size());
        if (packet.size() > kMaxBroadcast)
            return Fail(udp::kErrorMessageSize);
        std::memcpy(packet.data(), &header, sizeof(header));
        std::copy(data.begin(), data.end(), packet.begin() + sizeof(header));
        const auto packetSize = static_cast<uint32_t>(packet.size());
        const bool done = to->address == udp::kEveryone
                              ? udp::Broadcast(found.plain.get(), to->port, packet.data(), packetSize)
                              : udp::Send(found.plain.get(), {to->address, to->port}, packet.data(), packetSize);
        if (!done)
            return FailLast();
    }
    if (sent)
        *sent = size;
    return 0;
}

// 0x821CB1E8. WSARecvFrom.
int32_t Socket_RecvFrom(uint32_t socket, WsaBuf* buffers, uint32_t count, uint32_t* received, uint32_t* flags,
                        SockAddrIn* from, int32_t* length, void*, void*)
{
    if (received)
        *received = 0;
    if (flags)
        *flags = 0;
    GameSocket found;
    if (!Find(socket, &found))
        return Fail(udp::kErrorNotSocket);
    if (!buffers)
        return Fail(udp::kErrorInvalid);

    std::vector<uint8_t> data;
    udp::Endpoint sender;
    if (!found.plain)
    {
        std::optional<net::ReceivedData> packet = net::TakeReceived();
        if (!packet)
            return Fail(udp::kErrorWouldBlock);
        data = std::move(packet->data);
        sender = {packet->address, found.port};
    }
    else
    {
        if (found.waiting && !net::IsOpen())
            return Fail(udp::kErrorWouldBlock);
        if (!BindNow(socket))
            return FailLast();
        uint8_t packet[2048];
        for (;;)
        {
            const int32_t size = udp::Receive(found.plain.get(), &sender, packet, sizeof(packet));
            if (size < 0)
                return FailLast();
            BroadcastHeader header;
            if (size < static_cast<int32_t>(sizeof(header)))
                continue;
            std::memcpy(&header, packet, sizeof(header));
            if (header.magic != kBroadcastMagic || header.sender == net::MachineId())
                continue;
            data.assign(packet + sizeof(header), packet + size);
            break;
        }
    }

    const auto size = static_cast<uint32_t>(data.size());
    const uint32_t copied = Scatter(buffers, count, data.data(), size);
    if (received)
        *received = copied;
    if (from && length && *length >= static_cast<int32_t>(sizeof(SockAddrIn)))
    {
        *from = {};
        from->family = static_cast<uint16_t>(kFamilyInternet);
        from->port = sender.port;
        from->address = sender.address;
        *length = sizeof(SockAddrIn);
    }
    return copied < size ? Fail(udp::kErrorMessageSize) : 0;
}

// 0x82A04F88. The limits it takes are the Xbox stack's; the PC's sockets have none that low.
int32_t XNetStartup(const XNetStartupParams*)
{
    net::Startup();
    return 0;
}

// 0x82A04F98
int32_t NetDll_XNetCleanup_thunk()
{
    net::Shutdown();
    return 0;
}

// 0x82A05190. XOnlineStartup, which also succeeds on an Xbox that's never been on Live.
int32_t ContentService_util_82A05190()
{
    return 0;
}

// 0x821BF598
uint32_t NetDll_XNetGetEthernetLinkStatus_thunk()
{
    constexpr uint64_t kFast = 100'000'000;
    const std::vector<udp::Adapter> adapters = udp::Adapters();
    if (adapters.empty())
        return 0;
    const udp::Adapter& adapter = adapters.front();
    return kEthernetActive | kEthernetFullDuplex | (adapter.speed >= kFast ? kEthernet100 : kEthernet10) |
           (adapter.wireless ? kEthernetWireless : 0);
}

// 0x82A050E8
uint32_t NetDll_XNetGetTitleXnAddr_thunk(XnAddr* addr)
{
    *addr = net::LocalXnAddr();
    const std::vector<udp::Adapter> adapters = udp::Adapters();
    if (adapters.empty())
        return kAddressNone;
    return kAddressEthernet | kAddressDhcp | (adapters.front().gateway ? kAddressGateway | kAddressDns : 0);
}

// 0x82A04FB0
int32_t NetDll_XNetXnAddrToInAddr_thunk(const XnAddr* xnAddr, const XnKid* session, uint32_t* address)
{
    return net::AddressOf(*xnAddr, *session, address);
}

// 0x82A04FE0
int32_t NetDll_XNetInAddrToXnAddr_thunk(uint32_t address, XnAddr* xnAddr, XnKid* session)
{
    return net::MachineOf(address, xnAddr, session);
}

// 0x82A05010
int32_t NetDll_XNetUnregisterInAddr_thunk(uint32_t address)
{
    return net::Unregister(address);
}

// 0x82A05020
int32_t NetDll_XNetConnect_thunk(uint32_t address)
{
    return net::Connect(address);
}

// 0x82A05030
int32_t NetDll_XNetGetConnectStatus_thunk(uint32_t address)
{
    return net::StatusOf(address);
}
