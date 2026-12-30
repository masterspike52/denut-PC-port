#pragma once

#include <cstdint>
#include <vector>

// The PC's UDP sockets, behind names that don't clash with the game's own Winsock declarations.
namespace net::udp
{
// Winsock's error codes, which the Xbox shares.
constexpr int32_t kErrorAccess = 10013;         // WSAEACCES
constexpr int32_t kErrorInvalid = 10022;        // WSAEINVAL
constexpr int32_t kErrorWouldBlock = 10035;     // WSAEWOULDBLOCK
constexpr int32_t kErrorNotSocket = 10038;      // WSAENOTSOCK
constexpr int32_t kErrorMessageSize = 10040;    // WSAEMSGSIZE
constexpr int32_t kErrorNoOption = 10042;       // WSAENOPROTOOPT
constexpr int32_t kErrorNoProtocol = 10043;     // WSAEPROTONOSUPPORT
constexpr int32_t kErrorNotSupported = 10045;   // WSAEOPNOTSUPP
constexpr int32_t kErrorNetworkDown = 10050;    // WSAENETDOWN
constexpr int32_t kErrorHostUnreachable = 10065; // WSAEHOSTUNREACH
constexpr int32_t kErrorNotStarted = 10093;     // WSANOTINITIALISED

constexpr uint32_t kLoopback = 0x7F000001;
constexpr uint32_t kEveryone = 0xFFFFFFFF;

struct Endpoint // in the PC's byte order
{
    uint32_t address = 0;
    uint16_t port = 0;
};

struct Socket;

bool Startup();      // Winsock, once for the process
int32_t LastError(); // of this thread's last call that failed

Socket* Open(); // non-blocking and unbound; null on failure
void Close(Socket* socket);
// A shared address can be bound by several programs at once; one that isn't belongs to this socket alone.
bool Bind(Socket* socket, const Endpoint& endpoint, bool shared);
bool AllowBroadcast(Socket* socket, bool allow);
bool Send(Socket* socket, const Endpoint& to, const void* data, uint32_t size);
// To every network this PC is on; false when none took it.
bool Broadcast(Socket* socket, uint16_t port, const void* data, uint32_t size);
// The next packet's length, or -1. One that's longer than size is cut off and fails with kErrorMessageSize.
int32_t Receive(Socket* socket, Endpoint* from, void* data, uint32_t size);

// Waits until there's something to receive, Wake is called or the time is up. For one thread at a time.
void Wait(Socket* socket, uint32_t milliseconds);
void Wake(Socket* socket);

struct Adapter
{
    uint32_t address = 0;
    uint32_t broadcast = 0;
    bool gateway = false; // it leads to other networks
    bool wireless = false;
    uint64_t speed = 0; // bits per second
};
// The networks this PC is on now, the one with a gateway first. Cheap: they're read again only after a change.
std::vector<Adapter> Adapters();

uint32_t Resolve(const char* host); // the address of the name, which may take seconds; 0 when it has none
} // namespace net::udp
