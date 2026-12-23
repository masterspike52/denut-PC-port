#include "net/qos.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <vector>

#include "game/network.h"
#include "platform/platform.h"

// XNet's QoS: a probe is a pair of packets, answered in kind. The first gives the round trip, and how far apart the
// pair arrives gives the bandwidth.
namespace net
{
namespace
{
constexpr uint8_t kInfoComplete = 1; // the XNET_XNQOSINFO flags
constexpr uint8_t kInfoContacted = 2;
constexpr uint8_t kInfoDisabled = 4;
constexpr uint8_t kInfoData = 8;

// XNetStartup's defaults, and the sizes and rates XNetQosLookup documents.
constexpr uint64_t kProbeTimeout = 2'000'000; // microseconds
constexpr uint32_t kProbeRetries = 3;
constexpr uint32_t kProbePacket = 100;
constexpr uint32_t kDefaultRate = 64000; // bits per second
constexpr uint32_t kLowestRate = 4000;
constexpr uint32_t kMaxData = 256;
constexpr uint32_t kMaxHosts = 256;
constexpr uint32_t kIdleWait = 200;

struct ProbeBody
{
    uint32_t target; // the host's index in the look-up
    uint32_t probe;
    uint32_t half;
    uint32_t unused;
    uint64_t sent;     // on the asker's clock, in microseconds
    uint64_t received; // on the host's
};
static_assert(sizeof(ProbeBody) == 32);
struct ReplyBody
{
    ProbeBody probe;
    uint32_t disabled;
    uint32_t size; // of the data after it
};
static_assert(sizeof(ReplyBody) == 40);
constexpr uint32_t kProbePayload = kProbePacket - static_cast<uint32_t>(sizeof(PacketHeader));

struct Probe
{
    bool answered[2] = {};
    uint64_t hostTime[2] = {};
    uint64_t ownTime[2] = {};
};

struct Target
{
    XnAddr host;
    XnKid session;
    std::vector<Probe> probes; // the ones sent
    uint32_t allowed;          // how many may be sent before the next time-out
    uint32_t retries = 0;
    uint64_t lastSent = 0;
    std::vector<uint32_t> roundTrips; // microseconds
    std::vector<uint32_t> up;         // bits per second
    std::vector<uint32_t> down;
    uint8_t flags = 0;
};

struct Lookup
{
    uint32_t id;
    uint32_t wanted; // answers per host
    uint64_t interval; // microseconds between probes
    platform::Event* event;
    std::unique_ptr<std::byte[]> block; // the XnQos the game reads, then each host's data
    XnQos* results;
    uint8_t* data;
    std::vector<Target> targets;
};

struct State
{
    std::mutex mutex;
    std::vector<std::unique_ptr<Lookup>> lookups;
    uint32_t nextId = 0;
};

State& TheState()
{
    static State* const s_state = new State; // the service thread may outlive static objects
    return *s_state;
}

template <typename T>
T Median(std::vector<T> values)
{
    if (values.empty())
        return 0;
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

uint16_t ToMilliseconds(uint32_t microseconds)
{
    return static_cast<uint16_t>(std::min<uint32_t>((microseconds + 999) / 1000, 0xFFFF));
}

// Puts what's known of the host where the game polls it; the flags go last, as they say what may be read.
void Publish(Lookup& lookup, size_t index)
{
    const Target& target = lookup.targets[index];
    XnQosInfo& info = lookup.results->infos[index];
    info.probesSent = static_cast<uint16_t>(target.probes.size());
    info.probesAnswered = static_cast<uint16_t>(target.roundTrips.size());
    if (!target.roundTrips.empty())
    {
        info.minRoundTripMs = ToMilliseconds(*std::min_element(target.roundTrips.begin(), target.roundTrips.end()));
        info.medianRoundTripMs = ToMilliseconds(Median(target.roundTrips));
    }
    info.upBitsPerSecond = Median(target.up);
    info.downBitsPerSecond = Median(target.down);
    std::atomic_ref<uint8_t>(info.flags).store(target.flags, std::memory_order_release);
}

void Complete(Lookup& lookup, size_t index)
{
    lookup.targets[index].flags |= kInfoComplete;
    Publish(lookup, index);
    std::atomic_ref<uint32_t>(lookup.results->pendingCount).fetch_sub(1, std::memory_order_release);
    if (lookup.event)
        platform::SetEvent(lookup.event);
}

void SendProbe(const Lookup& lookup, size_t index)
{
    const Target& target = lookup.targets[index];
    const udp::Endpoint to = EndpointOf(target.host);
    uint8_t payload[kProbePayload] = {};
    ProbeBody body{};
    body.target = static_cast<uint32_t>(index);
    body.probe = static_cast<uint32_t>(target.probes.size()) - 1;
    for (uint32_t half = 0; half < 2; ++half)
    {
        body.half = half;
        body.sent = NowMicroseconds();
        std::memcpy(payload, &body, sizeof(body));
        SendPacket(to, PacketType::QosProbe, target.session, lookup.id, 0, payload, sizeof(payload));
    }
}

void AnswerProbe(const udp::Endpoint& from, const PacketHeader& header, const uint8_t* payload, uint32_t size)
{
    ReplyBody reply{};
    if (size < sizeof(reply.probe))
        return;
    const uint64_t now = NowMicroseconds();
    const std::optional<QosListener> listener = FindListener(header.session);
    if (!listener)
        return;
    std::memcpy(&reply.probe, payload, sizeof(reply.probe));
    reply.probe.received = now;
    reply.disabled = listener->disabled;
    reply.size = static_cast<uint32_t>(listener->data.size());
    std::vector<uint8_t> out(std::max<size_t>(sizeof(reply) + listener->data.size(), kProbePayload));
    std::memcpy(out.data(), &reply, sizeof(reply));
    if (!listener->data.empty())
        std::memcpy(out.data() + sizeof(reply), listener->data.data(), listener->data.size());
    SendPacket(from, PacketType::QosReply, header.session, 0, header.association, out.data(),
               static_cast<uint32_t>(out.size()));
}

uint32_t BitsPerSecond(uint32_t bytes, uint64_t gap)
{
    const uint64_t bits = static_cast<uint64_t>(bytes) * 8 * 1'000'000;
    return static_cast<uint32_t>(std::min<uint64_t>(bits / std::max<uint64_t>(gap, 1), 1'000'000'000));
}

void TakeReply(const udp::Endpoint& from, const PacketHeader& header, const uint8_t* payload, uint32_t size)
{
    const uint64_t now = NowMicroseconds();
    ReplyBody reply;
    if (size < sizeof(reply))
        return;
    std::memcpy(&reply, payload, sizeof(reply));
    if (reply.size > size - sizeof(reply) || reply.size > kMaxData || reply.probe.half > 1)
        return;

    State& s = TheState();
    std::lock_guard lock(s.mutex);
    const auto found = std::find_if(s.lookups.begin(), s.lookups.end(),
                                    [&](const auto& lookup) { return lookup->id == header.echo; });
    if (found == s.lookups.end() || reply.probe.target >= (*found)->targets.size())
        return;
    Lookup& lookup = **found;
    const size_t index = reply.probe.target;
    Target& target = lookup.targets[index];
    if ((target.flags & kInfoComplete) || !SameBytes(target.session, header.session) ||
        MachineIdOf(target.host) != header.sender || reply.probe.probe >= target.probes.size())
        return;
    Probe& probe = target.probes[reply.probe.probe];
    const uint32_t half = reply.probe.half;
    if (probe.answered[half])
        return;
    probe.answered[half] = true;
    probe.hostTime[half] = reply.probe.received;
    probe.ownTime[half] = now;
    if (!probe.answered[half ^ 1])
        target.roundTrips.push_back(static_cast<uint32_t>(std::min<uint64_t>(now - reply.probe.sent, 0xFFFFFFFF)));
    else if (probe.hostTime[1] > probe.hostTime[0] && probe.ownTime[1] > probe.ownTime[0])
    {
        target.up.push_back(BitsPerSecond(kProbePacket, probe.hostTime[1] - probe.hostTime[0]));
        target.down.push_back(BitsPerSecond(size + static_cast<uint32_t>(sizeof(PacketHeader)),
                                            probe.ownTime[1] - probe.ownTime[0]));
    }

    const bool first = !(target.flags & kInfoContacted);
    if (first)
    {
        LearnRoute(header.sender, from);
        target.flags |= kInfoContacted;
        if (reply.disabled)
            target.flags |= kInfoDisabled;
        if (reply.size)
        {
            XnQosInfo& info = lookup.results->infos[index];
            info.hostData = lookup.data + index * kMaxData;
            info.dataSize = static_cast<uint16_t>(reply.size);
            std::memcpy(info.hostData, payload + sizeof(reply), reply.size);
            target.flags |= kInfoData;
        }
    }
    // A host that says go away is asked no more.
    if (reply.disabled || target.roundTrips.size() >= lookup.wanted)
    {
        // The last pair's other half still counts towards the bandwidth.
        if (reply.disabled || (probe.answered[0] && probe.answered[1]))
        {
            Complete(lookup, index);
            return;
        }
    }
    Publish(lookup, index);
    if (first && lookup.event)
        platform::SetEvent(lookup.event);
}
} // namespace

void HandleQosPacket(const udp::Endpoint& from, const PacketHeader& header, const uint8_t* payload, uint32_t size)
{
    if (header.type == PacketType::QosProbe)
        AnswerProbe(from, header, payload, size);
    else
        TakeReply(from, header, payload, size);
}

uint32_t StepLookups()
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    const uint64_t now = NowMicroseconds();
    uint64_t wait = kIdleWait * 1000ull;
    for (const auto& lookup : s.lookups)
    {
        for (size_t i = 0; i < lookup->targets.size(); ++i)
        {
            Target& target = lookup->targets[i];
            if (target.flags & kInfoComplete)
                continue;
            const uint64_t since = target.lastSent ? now - target.lastSent : UINT64_MAX;
            if (target.probes.size() < target.allowed)
            {
                if (since < lookup->interval)
                {
                    wait = std::min(wait, lookup->interval - since);
                    continue;
                }
                target.probes.emplace_back();
                target.lastSent = now;
                SendProbe(*lookup, i);
                Publish(*lookup, i);
                wait = std::min(wait, lookup->interval);
            }
            else if (since >= kProbeTimeout)
            {
                const size_t answered = target.roundTrips.size();
                if (answered >= lookup->wanted || target.retries >= kProbeRetries)
                {
                    Complete(*lookup, i);
                    continue;
                }
                ++target.retries;
                target.allowed += lookup->wanted - static_cast<uint32_t>(answered);
                wait = 0;
            }
        }
    }
    return static_cast<uint32_t>((wait + 999) / 1000);
}

void AbortLookups()
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    for (const auto& lookup : s.lookups)
    {
        for (size_t i = 0; i < lookup->targets.size(); ++i)
        {
            if (!(lookup->targets[i].flags & kInfoComplete))
                Complete(*lookup, i);
        }
    }
}
} // namespace net

// 0x82A05040
int32_t XNetQosListen(const XnKid* id, const uint8_t* data, uint32_t size, uint32_t, uint32_t flags)
{
    return net::SetListener(*id, flags, data, size) ? 0 : net::udp::kErrorInvalid;
}

// 0x82A05060. The keys aren't needed, as probes aren't encrypted here. A PC has no security gateways to probe.
int32_t XNetQosLookup(uint32_t hosts, XnAddr** addrs, XnKid** ids, XnKey**, uint32_t inAddrs, const uint32_t*,
                      const uint32_t*, uint32_t probes, uint32_t bitsPerSec, uint32_t, void* event, XnQos** qos)
{
    using namespace net;
    if (!qos)
        return udp::kErrorInvalid;
    *qos = nullptr;
    if (!hosts || hosts > kMaxHosts || !addrs || !ids || inAddrs)
        return udp::kErrorInvalid;
    if (!Open())
        return udp::kErrorNetworkDown;

    auto lookup = std::make_unique<Lookup>();
    lookup->wanted = std::clamp(probes, 1u, 0xFFFFu / (kProbeRetries + 1));
    const uint32_t rate = std::max(bitsPerSec ? bitsPerSec : kDefaultRate, kLowestRate);
    lookup->interval = 2ull * kProbePacket * 8 * 1'000'000 / rate;
    lookup->event = static_cast<platform::Event*>(event);
    const size_t dataOffset = offsetof(XnQos, infos) + hosts * sizeof(XnQosInfo);
    lookup->block = std::make_unique<std::byte[]>(dataOffset + hosts * kMaxData);
    lookup->results = new (lookup->block.get()) XnQos;
    lookup->results->addressCount = hosts;
    lookup->results->pendingCount = hosts;
    lookup->data = reinterpret_cast<uint8_t*>(lookup->block.get() + dataOffset);
    lookup->targets.resize(hosts);
    for (uint32_t i = 0; i < hosts; ++i)
    {
        if (i)
            new (lookup->results->infos + i) XnQosInfo;
        Target& target = lookup->targets[i];
        target.host = *addrs[i];
        target.session = *ids[i];
        target.allowed = lookup->wanted;
    }

    *qos = lookup->results;
    {
        State& s = TheState();
        std::lock_guard lock(s.mutex);
        lookup->id = ++s.nextId;
        s.lookups.push_back(std::move(lookup));
    }
    WakeService();
    return 0;
}

// 0x82A050C0. The service is Live's, so there's nobody to probe.
int32_t NetDll_XNetQosServiceLookup_thunk(uint32_t, void*, XnQos** qos)
{
    if (qos)
        *qos = nullptr;
    return net::udp::kErrorHostUnreachable;
}

// 0x82A050D8
int32_t NetDll_XNetQosRelease_thunk(void* qos)
{
    net::State& s = net::TheState();
    std::lock_guard lock(s.mutex);
    const size_t released = std::erase_if(s.lookups, [qos](const auto& lookup) { return lookup->results == qos; });
    return released ? 0 : net::udp::kErrorInvalid;
}
