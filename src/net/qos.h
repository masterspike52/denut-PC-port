#pragma once

#include <cstdint>

#include "net/transport.h"

// The QoS look-ups' side of the service thread.
namespace net
{
void HandleQosPacket(const udp::Endpoint& from, const PacketHeader& header, const uint8_t* payload, uint32_t size);
uint32_t StepLookups(); // the milliseconds until it wants to run again
void AbortLookups();    // XNet is gone: what's still running completes without an answer
} // namespace net
