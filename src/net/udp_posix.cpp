#include "net/udp.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>

namespace net::udp
{
struct Socket
{
    int handle = -1;
    int wake[2] = {-1, -1}; // a pipe: Wake writes to it, and Wait reads it empty
};

namespace
{
using Clock = std::chrono::steady_clock;
constexpr auto kAdaptersKept = std::chrono::seconds(2);

std::mutex s_adaptersMutex;
std::vector<Adapter> s_adapters;
Clock::time_point s_adaptersRead{};
thread_local int32_t t_lastError = 0;

int32_t WinsockError(int error)
{
    switch (error)
    {
    case EACCES:
    case EPERM:
        return kErrorAccess;
    case EAGAIN:
        return kErrorWouldBlock;
    case ENOTSOCK:
    case EBADF:
        return kErrorNotSocket;
    case EMSGSIZE:
        return kErrorMessageSize;
    case ENOPROTOOPT:
        return kErrorNoOption;
    case EPROTONOSUPPORT:
        return kErrorNoProtocol;
    case EOPNOTSUPP:
        return kErrorNotSupported;
    case ENETDOWN:
    case ENETUNREACH:
        return kErrorNetworkDown;
    case EHOSTUNREACH:
        return kErrorHostUnreachable;
    case EADDRINUSE:
        return 10048; // WSAEADDRINUSE
    case EADDRNOTAVAIL:
        return 10049; // WSAEADDRNOTAVAIL
    default:
        return kErrorInvalid;
    }
}

bool Check(bool isDone)
{
    if (!isDone)
        t_lastError = WinsockError(errno);
    return isDone;
}

sockaddr_in ToNative(const Endpoint& endpoint)
{
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(endpoint.port);
    address.sin_addr.s_addr = htonl(endpoint.address);
    return address;
}

uint32_t AddressOf(const sockaddr* address)
{
    return address ? ntohl(reinterpret_cast<const sockaddr_in*>(address)->sin_addr.s_addr) : 0;
}

void SetFlags(int handle)
{
    ::fcntl(handle, F_SETFL, ::fcntl(handle, F_GETFL) | O_NONBLOCK);
    ::fcntl(handle, F_SETFD, FD_CLOEXEC);
}

#ifdef __APPLE__
constexpr uint64_t kUsualSpeed = 100'000'000;

// Which adapter has the way to other networks is only known to the system's routes, so all but the loopback count.
bool HasGateway(const std::string&)
{
    return true;
}

void ReadLink(const std::string&, Adapter* adapter)
{
    adapter->speed = kUsualSpeed;
}
#else
bool HasGateway(const std::string& name)
{
    std::ifstream routes("/proc/net/route");
    std::string line;
    std::getline(routes, line); // the columns' names
    while (std::getline(routes, line))
    {
        std::istringstream columns(line);
        std::string adapter;
        std::string destination;
        if (columns >> adapter >> destination && adapter == name && destination == "00000000")
            return true;
    }
    return false;
}

void ReadLink(const std::string& name, Adapter* adapter)
{
    constexpr uint64_t kMegabit = 1'000'000;
    constexpr uint64_t kUsualMegabits = 100; // wireless ones don't say
    const std::string folder = "/sys/class/net/" + name;
    int64_t megabits = 0;
    std::ifstream(folder + "/speed") >> megabits;
    adapter->wireless = ::access((folder + "/wireless").c_str(), F_OK) == 0;
    adapter->speed = (megabits > 0 ? static_cast<uint64_t>(megabits) : kUsualMegabits) * kMegabit;
}
#endif

std::vector<Adapter> ReadAdapters()
{
    std::vector<Adapter> adapters;
    ifaddrs* first = nullptr;
    if (::getifaddrs(&first) != 0)
        return adapters;
    for (const ifaddrs* it = first; it; it = it->ifa_next)
    {
        if (!it->ifa_addr || it->ifa_addr->sa_family != AF_INET || !(it->ifa_flags & IFF_UP) ||
            !(it->ifa_flags & IFF_RUNNING) || (it->ifa_flags & IFF_LOOPBACK))
            continue;
        Adapter adapter;
        adapter.address = AddressOf(it->ifa_addr);
        // Links of one or two addresses have no broadcast address of their own.
        const uint32_t hosts = ~AddressOf(it->ifa_netmask);
        adapter.broadcast = hosts < 3 || hosts == UINT32_MAX ? kEveryone : adapter.address | hosts;
        adapter.gateway = HasGateway(it->ifa_name);
        ReadLink(it->ifa_name, &adapter);
        adapters.push_back(adapter);
    }
    ::freeifaddrs(first);
    std::stable_sort(adapters.begin(), adapters.end(),
                     [](const Adapter& a, const Adapter& b) { return a.gateway && !b.gateway; });
    return adapters;
}
} // namespace

bool Startup()
{
    return true;
}

int32_t LastError()
{
    return t_lastError;
}

Socket* Open()
{
    const int handle = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (!Check(handle >= 0))
        return nullptr;
    auto* const socket = new Socket;
    socket->handle = handle;
    SetFlags(handle);
    if (!Check(::pipe(socket->wake) == 0))
    {
        Close(socket);
        return nullptr;
    }
    SetFlags(socket->wake[0]);
    SetFlags(socket->wake[1]);
    return socket;
}

void Close(Socket* socket)
{
    if (!socket)
        return;
    for (const int handle : {socket->handle, socket->wake[0], socket->wake[1]})
    {
        if (handle >= 0)
            ::close(handle);
    }
    delete socket;
}

bool Bind(Socket* socket, const Endpoint& endpoint, bool shared)
{
    const int on = shared ? 1 : 0;
    ::setsockopt(socket->handle, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
#ifdef __APPLE__
    ::setsockopt(socket->handle, SOL_SOCKET, SO_REUSEPORT, &on, sizeof(on)); // which it takes there for broadcasts
#endif
    const sockaddr_in address = ToNative(endpoint);
    return Check(::bind(socket->handle, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0);
}

bool AllowBroadcast(Socket* socket, bool allow)
{
    const int value = allow ? 1 : 0;
    return Check(::setsockopt(socket->handle, SOL_SOCKET, SO_BROADCAST, &value, sizeof(value)) == 0);
}

bool Send(Socket* socket, const Endpoint& to, const void* data, uint32_t size)
{
    const sockaddr_in address = ToNative(to);
    const auto send = [&]
    {
        return ::sendto(socket->handle, data, size, 0, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) >= 0;
    };
    // An answer that a machine was gone, to an earlier packet, makes one call fail.
    return Check(send() || (errno == ECONNREFUSED && send()));
}

bool Broadcast(Socket* socket, uint16_t port, const void* data, uint32_t size)
{
    // The limited broadcast address only reaches one adapter's network, so each gets its own.
    bool sent = false;
    t_lastError = kErrorNetworkDown;
    for (const Adapter& adapter : Adapters())
        sent |= Send(socket, {adapter.broadcast, port}, data, size);
    return sent;
}

int32_t Receive(Socket* socket, Endpoint* from, void* data, uint32_t size)
{
    for (;;)
    {
        sockaddr_in address{};
        iovec place = {data, size};
        msghdr message{};
        message.msg_name = &address;
        message.msg_namelen = sizeof(address);
        message.msg_iov = &place;
        message.msg_iovlen = 1;
        const ssize_t received = ::recvmsg(socket->handle, &message, 0);
        if (received < 0 && (errno == ECONNREFUSED || errno == EINTR))
            continue;
        from->address = ntohl(address.sin_addr.s_addr);
        from->port = ntohs(address.sin_port);
        if (!Check(received >= 0))
            return -1;
        if (message.msg_flags & MSG_TRUNC)
        {
            t_lastError = kErrorMessageSize;
            return -1;
        }
        return static_cast<int32_t>(received);
    }
}

void Wait(Socket* socket, uint32_t milliseconds)
{
    pollfd waits[2] = {{socket->handle, POLLIN, 0}, {socket->wake[0], POLLIN, 0}};
    ::poll(waits, 2, static_cast<int>(std::min<uint32_t>(milliseconds, INT32_MAX)));
    char read[64];
    while (::read(socket->wake[0], read, sizeof(read)) > 0)
    {
    }
}

void Wake(Socket* socket)
{
    const char any = 0;
    [[maybe_unused]] const ssize_t written = ::write(socket->wake[1], &any, 1); // a full pipe wakes it as well
}

std::vector<Adapter> Adapters()
{
    const std::lock_guard lock(s_adaptersMutex);
    const Clock::time_point now = Clock::now();
    if (s_adaptersRead == Clock::time_point{} || now - s_adaptersRead > kAdaptersKept)
    {
        s_adapters = ReadAdapters();
        s_adaptersRead = now;
    }
    return s_adapters;
}

uint32_t Resolve(const char* host)
{
    addrinfo wanted{};
    wanted.ai_family = AF_INET;
    addrinfo* found = nullptr;
    if (::getaddrinfo(host, nullptr, &wanted, &found) != 0 || !found)
        return 0;
    const uint32_t address = AddressOf(found->ai_addr);
    ::freeaddrinfo(found);
    return address;
}
} // namespace net::udp
