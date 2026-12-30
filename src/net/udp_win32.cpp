#include "net/udp.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <mstcpip.h>
#include <mswsock.h>
#include <netioapi.h>

#include <algorithm>
#include <atomic>
#include <mutex>

namespace net::udp
{
struct Socket
{
    SOCKET handle = INVALID_SOCKET;
    WSAEVENT readable = WSA_INVALID_EVENT;
    HANDLE wake = nullptr; // auto-reset
};

namespace
{
std::mutex s_adaptersMutex;
std::vector<Adapter> s_adapters;
std::atomic<bool> s_adaptersStale{true};
bool s_watching = false;

sockaddr_in ToNative(const Endpoint& endpoint)
{
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(endpoint.port);
    address.sin_addr.s_addr = htonl(endpoint.address);
    return address;
}

void NETIOAPI_API_ OnAddressChange(PVOID, PMIB_UNICASTIPADDRESS_ROW, MIB_NOTIFICATION_TYPE)
{
    s_adaptersStale = true;
}

std::vector<Adapter> ReadAdapters()
{
    std::vector<Adapter> adapters;
    constexpr ULONG kFlags =
        GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_INCLUDE_GATEWAYS;
    ULONG size = 16 * 1024;
    std::vector<uint64_t> buffer;
    IP_ADAPTER_ADDRESSES* first = nullptr;
    ULONG error = ERROR_BUFFER_OVERFLOW;
    for (int tries = 0; tries < 3 && error == ERROR_BUFFER_OVERFLOW; ++tries)
    {
        buffer.resize(size / sizeof(uint64_t) + 1);
        first = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
        error = GetAdaptersAddresses(AF_INET, kFlags, nullptr, first, &size);
    }
    if (error != NO_ERROR)
        return adapters;
    for (const IP_ADAPTER_ADDRESSES* it = first; it; it = it->Next)
    {
        if (it->OperStatus != IfOperStatusUp || it->IfType == IF_TYPE_SOFTWARE_LOOPBACK)
            continue;
        for (const IP_ADAPTER_UNICAST_ADDRESS* unicast = it->FirstUnicastAddress; unicast; unicast = unicast->Next)
        {
            const auto* const native = reinterpret_cast<const sockaddr_in*>(unicast->Address.lpSockaddr);
            if (!native || native->sin_family != AF_INET)
                continue;
            const uint32_t hostBits = 32u - std::min<uint32_t>(unicast->OnLinkPrefixLength, 32);
            Adapter adapter;
            adapter.address = ntohl(native->sin_addr.s_addr);
            // Links of one or two addresses have no broadcast address of their own.
            adapter.broadcast =
                hostBits < 2 || hostBits == 32 ? kEveryone : adapter.address | ((1u << hostBits) - 1);
            adapter.gateway = it->FirstGatewayAddress != nullptr;
            adapter.wireless = it->IfType == IF_TYPE_IEEE80211;
            adapter.speed = it->TransmitLinkSpeed;
            adapters.push_back(adapter);
        }
    }
    std::stable_sort(adapters.begin(), adapters.end(),
                     [](const Adapter& a, const Adapter& b) { return a.gateway && !b.gateway; });
    return adapters;
}
} // namespace

bool Startup()
{
    static const bool s_started = [] {
        WSADATA data;
        return ::WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    return s_started;
}

int32_t LastError()
{
    return ::WSAGetLastError();
}

Socket* Open()
{
    if (!Startup())
        return nullptr;
    const SOCKET handle = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (handle == INVALID_SOCKET)
        return nullptr;
    u_long nonBlocking = 1;
    ::ioctlsocket(handle, FIONBIO, &nonBlocking);
    // Else a packet to a machine that's gone makes the next receive fail.
    BOOL reportResets = FALSE;
    DWORD returned = 0;
    ::WSAIoctl(handle, SIO_UDP_CONNRESET, &reportResets, sizeof(reportResets), nullptr, 0, &returned, nullptr, nullptr);
    auto* const socket = new Socket;
    socket->handle = handle;
    socket->readable = ::WSACreateEvent();
    socket->wake = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
    return socket;
}

void Close(Socket* socket)
{
    if (!socket)
        return;
    ::closesocket(socket->handle);
    if (socket->readable != WSA_INVALID_EVENT)
        ::WSACloseEvent(socket->readable);
    if (socket->wake)
        ::CloseHandle(socket->wake);
    delete socket;
}

bool Bind(Socket* socket, const Endpoint& endpoint, bool shared)
{
    const BOOL on = TRUE;
    ::setsockopt(socket->handle, SOL_SOCKET, shared ? SO_REUSEADDR : SO_EXCLUSIVEADDRUSE,
                 reinterpret_cast<const char*>(&on), sizeof(on));
    const sockaddr_in address = ToNative(endpoint);
    return ::bind(socket->handle, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0;
}

bool AllowBroadcast(Socket* socket, bool allow)
{
    const BOOL value = allow ? TRUE : FALSE;
    return ::setsockopt(socket->handle, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&value),
                        sizeof(value)) == 0;
}

bool Send(Socket* socket, const Endpoint& to, const void* data, uint32_t size)
{
    const sockaddr_in address = ToNative(to);
    return ::sendto(socket->handle, static_cast<const char*>(data), static_cast<int>(size), 0,
                    reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != SOCKET_ERROR;
}

bool Broadcast(Socket* socket, uint16_t port, const void* data, uint32_t size)
{
    // The limited broadcast address only reaches one adapter's network, so each gets its own.
    const std::vector<Adapter> adapters = Adapters();
    bool sent = false;
    int error = WSAENETDOWN;
    for (const Adapter& adapter : adapters)
    {
        if (Send(socket, {adapter.broadcast, port}, data, size))
            sent = true;
        else
            error = ::WSAGetLastError();
    }
    if (!sent)
        ::WSASetLastError(error);
    return sent;
}

int32_t Receive(Socket* socket, Endpoint* from, void* data, uint32_t size)
{
    for (;;)
    {
        sockaddr_in address{};
        int length = sizeof(address);
        const int received = ::recvfrom(socket->handle, static_cast<char*>(data), static_cast<int>(size), 0,
                                        reinterpret_cast<sockaddr*>(&address), &length);
        if (received == SOCKET_ERROR && ::WSAGetLastError() == WSAECONNRESET)
            continue;
        from->address = ntohl(address.sin_addr.s_addr);
        from->port = ntohs(address.sin_port);
        return received == SOCKET_ERROR ? -1 : received;
    }
}

void Wait(Socket* socket, uint32_t milliseconds)
{
    // Selecting again also signals the event at once when packets already wait.
    ::WSAEventSelect(socket->handle, socket->readable, FD_READ);
    const HANDLE events[2] = {socket->readable, socket->wake};
    ::WaitForMultipleObjects(2, events, FALSE, milliseconds);
    ::WSAResetEvent(socket->readable);
}

void Wake(Socket* socket)
{
    ::SetEvent(socket->wake);
}

std::vector<Adapter> Adapters()
{
    std::lock_guard lock(s_adaptersMutex);
    if (!s_watching)
    {
        HANDLE watch = nullptr;
        s_watching = ::NotifyUnicastIpAddressChange(AF_INET, OnAddressChange, nullptr, FALSE, &watch) == NO_ERROR;
    }
    if (s_adaptersStale.exchange(!s_watching))
        s_adapters = ReadAdapters();
    return s_adapters;
}

uint32_t Resolve(const char* host)
{
    addrinfo wanted{};
    wanted.ai_family = AF_INET;
    addrinfo* found = nullptr;
    if (!Startup() || ::getaddrinfo(host, nullptr, &wanted, &found) != 0 || !found)
        return 0;
    const uint32_t address = ntohl(reinterpret_cast<const sockaddr_in*>(found->ai_addr)->sin_addr.s_addr);
    ::freeaddrinfo(found);
    return address;
}
} // namespace net::udp
