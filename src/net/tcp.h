#pragma once

#include <cstddef>
#include <cstdint>

#include "net/udp.h"

// The PC's TCP connections. Every call waits, but none for longer than the connection's time limit.
namespace net::tcp
{
struct Socket;

Socket* Connect(const udp::Endpoint& to, uint32_t milliseconds); // the time limit; null on failure
void Close(Socket* socket);
bool Send(Socket* socket, const void* data, size_t size); // all of it
// What has arrived, up to size; 0 once the other side has closed, and on failure.
size_t Receive(Socket* socket, void* data, size_t size);
} // namespace net::tcp
