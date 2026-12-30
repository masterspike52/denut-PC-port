#include "net/tcp.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>

namespace net::tcp
{
struct Socket
{
    SOCKET handle = INVALID_SOCKET;
};

namespace
{
constexpr size_t kMostAtOnce = 1 << 20;

bool WaitForConnection(SOCKET handle, uint32_t milliseconds)
{
    fd_set connected;
    fd_set failed;
    FD_ZERO(&connected);
    FD_ZERO(&failed);
    FD_SET(handle, &connected);
    FD_SET(handle, &failed);
    const timeval limit = {static_cast<long>(milliseconds / 1000), static_cast<long>(milliseconds % 1000 * 1000)};
    return ::select(0, nullptr, &connected, &failed, &limit) > 0 && FD_ISSET(handle, &connected);
}
} // namespace

Socket* Connect(const udp::Endpoint& to, uint32_t milliseconds)
{
    if (!udp::Startup())
        return nullptr;
    const SOCKET handle = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (handle == INVALID_SOCKET)
        return nullptr;
    auto* const socket = new Socket{handle};
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(to.port);
    address.sin_addr.s_addr = htonl(to.address);

    u_long nonBlocking = 1;
    ::ioctlsocket(handle, FIONBIO, &nonBlocking);
    const bool isDone = ::connect(handle, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0;
    if (!isDone && (::WSAGetLastError() != WSAEWOULDBLOCK || !WaitForConnection(handle, milliseconds)))
    {
        Close(socket);
        return nullptr;
    }
    nonBlocking = 0;
    ::ioctlsocket(handle, FIONBIO, &nonBlocking);

    const DWORD limit = milliseconds;
    const BOOL on = TRUE;
    ::setsockopt(handle, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&limit), sizeof(limit));
    ::setsockopt(handle, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&limit), sizeof(limit));
    ::setsockopt(handle, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof(on));
    return socket;
}

void Close(Socket* socket)
{
    if (!socket)
        return;
    ::closesocket(socket->handle);
    delete socket;
}

bool Send(Socket* socket, const void* data, size_t size)
{
    const auto* bytes = static_cast<const char*>(data);
    while (size)
    {
        const int sent = ::send(socket->handle, bytes, static_cast<int>(std::min(size, kMostAtOnce)), 0);
        if (sent <= 0)
            return false;
        bytes += sent;
        size -= static_cast<size_t>(sent);
    }
    return true;
}

size_t Receive(Socket* socket, void* data, size_t size)
{
    const int received =
        ::recv(socket->handle, static_cast<char*>(data), static_cast<int>(std::min(size, kMostAtOnce)), 0);
    return received > 0 ? static_cast<size_t>(received) : 0;
}
} // namespace net::tcp
