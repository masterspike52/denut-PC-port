#pragma once

#include <cstdint>

#include "net/transport.h"

// The session searches' side of the service thread: asking the LAN, and answering for the sessions hosted here.
namespace net
{
void HandleSearchPacket(const udp::Endpoint& from, const PacketHeader& header, const uint8_t* payload, uint32_t size);
uint32_t StepSearches(); // the milliseconds until it wants to run again
void AbortSearches();    // XNet is gone: the running ones end with what they found
} // namespace net
