#include "net/tcp.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>

namespace net::tcp
{
struct Socket
{
    int handle = -1;
};

namespace
{
// Writing to a connection the other side has closed must fail, not end the game.
#ifdef __APPLE__
constexpr int kSendFlags = 0; // where the socket itself is told
#else
constexpr int kSendFlags = MSG_NOSIGNAL;
#endif

bool WaitForConnection(int handle, uint32_t milliseconds)
{
    pollfd wait = {handle, POLLOUT, 0};
    int error = 0;
    socklen_t size = sizeof(error);
    return ::poll(&wait, 1, static_cast<int>(milliseconds)) > 0 &&
           ::getsockopt(handle, SOL_SOCKET, SO_ERROR, &error, &size) == 0 && !error;
}
} // namespace

Socket* Connect(const udp::Endpoint& to, uint32_t milliseconds)
{
    const int handle = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (handle < 0)
        return nullptr;
    auto* const socket = new Socket{handle};
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(to.port);
    address.sin_addr.s_addr = htonl(to.address);

    ::fcntl(handle, F_SETFD, FD_CLOEXEC);
    const int flags = ::fcntl(handle, F_GETFL);
    ::fcntl(handle, F_SETFL, flags | O_NONBLOCK);
    const bool isDone = ::connect(handle, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0;
    if (!isDone && (errno != EINPROGRESS || !WaitForConnection(handle, milliseconds)))
    {
        Close(socket);
        return nullptr;
    }
    ::fcntl(handle, F_SETFL, flags);

    timeval limit{};
    limit.tv_sec = static_cast<decltype(limit.tv_sec)>(milliseconds / 1000);
    limit.tv_usec = static_cast<decltype(limit.tv_usec)>(milliseconds % 1000 * 1000);
    const int on = 1;
    ::setsockopt(handle, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
    ::setsockopt(handle, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
    ::setsockopt(handle, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
#ifdef __APPLE__
    ::setsockopt(handle, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#endif
    return socket;
}

void Close(Socket* socket)
{
    if (!socket)
        return;
    ::close(socket->handle);
    delete socket;
}

bool Send(Socket* socket, const void* data, size_t size)
{
    const auto* bytes = static_cast<const char*>(data);
    while (size)
    {
        const ssize_t sent = ::send(socket->handle, bytes, size, kSendFlags);
        if (sent < 0 && errno == EINTR)
            continue;
        if (sent <= 0)
            return false;
        bytes += sent;
        size -= static_cast<size_t>(sent);
    }
    return true;
}

size_t Receive(Socket* socket, void* data, size_t size)
{
    for (;;)
    {
        const ssize_t received = ::recv(socket->handle, data, size, 0);
        if (received < 0 && errno == EINTR)
            continue;
        return received > 0 ? static_cast<size_t>(received) : 0;
    }
}
} // namespace net::tcp
