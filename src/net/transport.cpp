#include "net/transport.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <utility>

#include "net/qos.h"
#include "net/session_search.h"
#include "platform/platform.h"

namespace net
{
namespace
{
constexpr uint32_t kMagic = 0x54554E44; // "DNUT"
constexpr uint8_t kVersion = 1;
// Several copies of the game on one PC take a port each.
constexpr uint16_t kFirstPort = 31074;
constexpr uint16_t kPorts = 8;

constexpr uint64_t kConnectTimeout = 10000;
constexpr uint64_t kConnectRetry = 250;
constexpr uint64_t kKeepAlive = 1000;
constexpr uint64_t kSilenceTimeout = 10000;
constexpr size_t kMaxQueued = 64;    // packets waiting for one association to connect
constexpr size_t kMaxReceived = 512; // packets the game hasn't read yet
constexpr uint32_t kIdleWait = 200;
constexpr uint32_t kBusyWait = 50;
constexpr uint32_t kMaxQosData = 256; // XNetStartup's default

// Where XNADDR keeps things: ina, inaOnline, wPortOnline, abEnet and abOnline.
constexpr size_t kAddressOffset = 0;
constexpr size_t kPortOffset = 8;
constexpr size_t kEnetOffset = 10;
constexpr size_t kMachineOffset = 16;

struct ConnectBody
{
    XnAddr from;
    uint8_t proof[8];
};
static_assert(sizeof(ConnectBody) == 44);

struct Key
{
    XnKid session;
    XnKey key;
    uint32_t users;
    QosListener listener;
};

struct Association
{
    uint32_t address; // the secure address the game knows it by
    uint32_t id;
    uint32_t peerId = 0; // the other machine's id for it, once connected
    XnAddr machine;
    uint64_t machineId;
    XnKid session;
    bool started = false;
    bool connected = false;
    uint64_t startTime = 0;
    uint64_t lastSent = 0;
    uint64_t lastHeard = 0;
    std::vector<std::vector<uint8_t>> queued;
};

struct State
{
    std::mutex mutex;
    uint32_t users = 0;
    bool stopping = false;
    udp::Socket* socket = nullptr;
    void* thread = nullptr;

    bool hasIdentity = false;
    XnAddr address{};
    uint64_t machineId = 0;
    uint16_t port = 0;
    udp::Socket* reservation = nullptr; // holds the port on this PC until the socket opens

    std::map<uint64_t, udp::Endpoint> routes;
    std::vector<Key> keys;
    std::vector<std::unique_ptr<Association>> associations;
    uint32_t nextAddress = 0x00010001;
    uint32_t nextId = 0;

    bool inboxOpen = false;
    std::deque<ReceivedData> inbox;
};

// Never destroyed, as the service thread may still run while the process exits.
State& TheState()
{
    static State* const s_state = new State;
    return *s_state;
}

void ProofOf(const XnKid& session, const XnKey& key, uint8_t* proof)
{
    uint64_t hash = 0xCBF29CE484222325; // FNV-1a
    const auto add = [&hash](const uint8_t* bytes, size_t size) {
        for (size_t i = 0; i < size; ++i)
            hash = (hash ^ bytes[i]) * 0x100000001B3;
    };
    add(key.bytes, sizeof(key.bytes));
    add(session.bytes, sizeof(session.bytes));
    std::memcpy(proof, &hash, sizeof(hash));
}

void MakeIdentity(State& s)
{
    if (s.hasIdentity)
        return;
    s.hasIdentity = true;
    for (uint16_t i = 0; i < kPorts && !s.reservation; ++i)
    {
        udp::Socket* const socket = udp::Open();
        if (!socket)
            break;
        const uint16_t port = static_cast<uint16_t>(kFirstPort + i);
        if (udp::Bind(socket, {udp::kLoopback, port}, false))
        {
            s.reservation = socket;
            s.port = port;
        }
        else
        {
            udp::Close(socket);
        }
    }

    const std::vector<udp::Adapter> adapters = udp::Adapters();
    const uint32_t ip = adapters.empty() ? 0 : adapters.front().address;
    uint8_t* const bytes = s.address.bytes;
    for (size_t i = 0; i < 4; ++i)
        bytes[kAddressOffset + i] = static_cast<uint8_t>(ip >> (24 - 8 * i));
    bytes[kPortOffset] = static_cast<uint8_t>(s.port >> 8);
    bytes[kPortOffset + 1] = static_cast<uint8_t>(s.port);
    // A made-up, locally administered Ethernet address: the PC's own is nobody else's business.
    FillRandom(bytes + kEnetOffset, 6);
    bytes[kEnetOffset] = static_cast<uint8_t>((bytes[kEnetOffset] & 0xFC) | 2);
    do
    {
        FillRandom(&s.machineId, sizeof(s.machineId));
    } while (!s.machineId);
    std::memcpy(bytes + kMachineOffset, &s.machineId, sizeof(s.machineId));
    FillRandom(&s.nextId, sizeof(s.nextId));
}

udp::Endpoint EndpointOf(State& s, const XnAddr& address)
{
    const auto route = s.routes.find(MachineIdOf(address));
    if (route != s.routes.end())
        return route->second;
    const uint8_t* const bytes = address.bytes;
    udp::Endpoint endpoint;
    for (size_t i = 0; i < 4; ++i)
        endpoint.address = endpoint.address << 8 | bytes[kAddressOffset + i];
    endpoint.port = static_cast<uint16_t>(bytes[kPortOffset] << 8 | bytes[kPortOffset + 1]);
    return endpoint;
}

// The packet in buffer, which holds kMaxPacket bytes; its length, or 0 when it's too long.
uint32_t BuildPacket(State& s, uint8_t* buffer, PacketType type, const XnKid& session, uint32_t association,
                     uint32_t echo, const void* payload, uint32_t size)
{
    if (size > kMaxPacket - sizeof(PacketHeader))
        return 0;
    MakeIdentity(s);
    const PacketHeader header{kMagic, kVersion, type, 0, session, s.machineId, association, echo};
    std::memcpy(buffer, &header, sizeof(header));
    if (size)
        std::memcpy(buffer + sizeof(header), payload, size);
    return static_cast<uint32_t>(sizeof(header)) + size;
}

bool Send(State& s, const udp::Endpoint& to, PacketType type, const XnKid& session, uint32_t association,
          uint32_t echo, const void* payload, uint32_t size)
{
    uint8_t buffer[kMaxPacket];
    const uint32_t length = BuildPacket(s, buffer, type, session, association, echo, payload, size);
    return length && s.socket && udp::Send(s.socket, to, buffer, length);
}

bool Send(State& s, Association& association, PacketType type, const void* payload, uint32_t size)
{
    association.lastSent = NowMilliseconds();
    return Send(s, EndpointOf(s, association.machine), type, association.session, association.id, association.peerId,
                payload, size);
}

Key* FindKey(State& s, const XnKid& session)
{
    const auto found =
        std::find_if(s.keys.begin(), s.keys.end(), [&](const Key& key) { return SameBytes(key.session, session); });
    return found == s.keys.end() ? nullptr : &*found;
}

Association* FindAssociation(State& s, uint32_t address)
{
    for (const auto& association : s.associations)
    {
        if (association->address == address)
            return association.get();
    }
    return nullptr;
}

Association* FindAssociation(State& s, uint64_t machine, const XnKid& session)
{
    for (const auto& association : s.associations)
    {
        if (association->machineId == machine && SameBytes(association->session, session))
            return association.get();
    }
    return nullptr;
}

Association* AddAssociation(State& s, const XnAddr& machine, const XnKid& session)
{
    auto association = std::make_unique<Association>();
    association->address = s.nextAddress++;
    if (!++s.nextId)
        ++s.nextId;
    association->id = s.nextId;
    association->machine = machine;
    association->machineId = MachineIdOf(machine);
    association->session = session;
    s.associations.push_back(std::move(association));
    return s.associations.back().get();
}

// Its address then reads as lost for good, as XNet has it.
void Remove(State& s, const Association* association)
{
    std::erase_if(s.associations, [association](const auto& entry) { return entry.get() == association; });
}

void SendConnect(State& s, Association& association)
{
    const Key* const key = FindKey(s, association.session);
    if (!key)
        return;
    ConnectBody body;
    body.from = s.address;
    ProofOf(key->session, key->key, body.proof);
    Send(s, association, PacketType::Connect, &body, sizeof(body));
}

void Start(State& s, Association& association)
{
    association.started = true;
    association.startTime = NowMilliseconds();
    SendConnect(s, association);
    if (s.socket)
        udp::Wake(s.socket);
}

void MarkConnected(State& s, Association& association, uint32_t peerId)
{
    association.started = true;
    association.connected = true;
    association.peerId = peerId;
    association.lastHeard = NowMilliseconds();
    const std::vector<std::vector<uint8_t>> queued = std::move(association.queued);
    association.queued.clear();
    for (const std::vector<uint8_t>& data : queued)
        Send(s, association, PacketType::Data, data.data(), static_cast<uint32_t>(data.size()));
}

void HandleConnect(State& s, const udp::Endpoint& from, const PacketHeader& header, const uint8_t* payload,
                   uint32_t size)
{
    ConnectBody body;
    if (size < sizeof(body) || !header.association)
        return;
    std::memcpy(&body, payload, sizeof(body));
    const Key* const key = FindKey(s, header.session);
    if (!key || MachineIdOf(body.from) != header.sender)
        return;
    uint8_t proof[sizeof(body.proof)];
    ProofOf(key->session, key->key, proof);
    if (std::memcmp(proof, body.proof, sizeof(proof)) != 0)
        return;

    s.routes[header.sender] = from;
    Association* association = FindAssociation(s, header.sender, header.session);
    if (association && association->peerId && association->peerId != header.association)
    {
        // The other side dropped the one it had and starts over, so this end's is lost.
        Remove(s, association);
        association = nullptr;
    }
    if (!association)
        association = AddAssociation(s, body.from, header.session);
    association->peerId = header.association;
    association->lastHeard = NowMilliseconds();
    // The answer goes out before anything that was waiting, which the other side couldn't take yet.
    Send(s, *association, PacketType::Accept, nullptr, 0);
    if (!association->connected)
        MarkConnected(s, *association, header.association);
}

void HandleData(State& s, const udp::Endpoint& from, const PacketHeader& header, const uint8_t* payload, uint32_t size)
{
    Association* const association = FindAssociation(s, header.sender, header.session);
    if (!association || (association->peerId && association->peerId != header.association))
    {
        Send(s, from, PacketType::Disconnect, header.session, 0, header.association, nullptr, 0);
        return;
    }
    if (!association->connected)
        return;
    association->lastHeard = NowMilliseconds();
    s.routes[header.sender] = from;
    if (header.type != PacketType::Data || !s.inboxOpen || s.inbox.size() >= kMaxReceived)
        return;
    s.inbox.push_back({association->address, std::vector<uint8_t>(payload, payload + size)});
}

void HandlePacket(State& s, const udp::Endpoint& from, const PacketHeader& header, const uint8_t* payload,
                  uint32_t size)
{
    std::lock_guard lock(s.mutex);
    switch (header.type)
    {
    case PacketType::Connect:
        HandleConnect(s, from, header, payload, size);
        break;
    case PacketType::Accept:
    {
        Association* const association = FindAssociation(s, header.sender, header.session);
        if (!association || !header.association || association->id != header.echo)
            break;
        s.routes[header.sender] = from;
        if (!association->connected)
            MarkConnected(s, *association, header.association);
        break;
    }
    case PacketType::Data:
    case PacketType::KeepAlive:
        HandleData(s, from, header, payload, size);
        break;
    case PacketType::Disconnect:
    {
        const Association* const association = FindAssociation(s, header.sender, header.session);
        if (association && ((header.echo && association->id == header.echo) ||
                            (header.association && association->peerId == header.association)))
            Remove(s, association);
        break;
    }
    default:
        break;
    }
}

uint32_t StepAssociations(State& s)
{
    std::lock_guard lock(s.mutex);
    const uint64_t now = NowMilliseconds();
    uint32_t wait = kIdleWait;
    for (size_t i = 0; i < s.associations.size();)
    {
        Association& association = *s.associations[i];
        if (association.started && !association.connected)
        {
            wait = kBusyWait;
            if (now - association.startTime >= kConnectTimeout)
            {
                Remove(s, &association);
                continue;
            }
            if (now - association.lastSent >= kConnectRetry)
                SendConnect(s, association);
        }
        else if (association.connected)
        {
            if (now - association.lastHeard >= kSilenceTimeout)
            {
                Send(s, association, PacketType::Disconnect, nullptr, 0);
                Remove(s, &association);
                continue;
            }
            if (now - association.lastSent >= kKeepAlive)
                Send(s, association, PacketType::KeepAlive, nullptr, 0);
        }
        ++i;
    }
    return wait;
}

uint32_t ServiceThread(void* param)
{
    State& s = TheState();
    auto* const socket = static_cast<udp::Socket*>(param);
    std::vector<uint8_t> buffer(2048);
    for (;;)
    {
        {
            std::lock_guard lock(s.mutex);
            if (s.stopping)
                return 0;
        }
        const uint32_t wait = std::min({StepAssociations(s), StepLookups(), StepSearches()});
        udp::Wait(socket, wait);
        udp::Endpoint from;
        int32_t received;
        while ((received = udp::Receive(socket, &from, buffer.data(), static_cast<uint32_t>(buffer.size()))) >= 0)
        {
            PacketHeader header;
            if (received < static_cast<int32_t>(sizeof(header)))
                continue;
            std::memcpy(&header, buffer.data(), sizeof(header));
            // A broadcast comes back to its sender too.
            if (header.magic != kMagic || header.version != kVersion || header.sender == MachineId())
                continue;
            const uint8_t* const payload = buffer.data() + sizeof(header);
            const uint32_t size = static_cast<uint32_t>(received) - static_cast<uint32_t>(sizeof(header));
            if (header.type == PacketType::QosProbe || header.type == PacketType::QosReply)
                HandleQosPacket(from, header, payload, size);
            else if (header.type == PacketType::Search || header.type == PacketType::SearchReply)
                HandleSearchPacket(from, header, payload, size);
            else
                HandlePacket(s, from, header, payload, size);
        }
    }
}
} // namespace

uint64_t NowMicroseconds()
{
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count());
}

uint64_t NowMilliseconds()
{
    return NowMicroseconds() / 1000;
}

void FillRandom(void* bytes, size_t size)
{
    std::random_device random;
    auto* const out = static_cast<uint8_t*>(bytes);
    for (size_t i = 0; i < size; ++i)
        out[i] = static_cast<uint8_t>(random());
}

bool SameBytes(const XnKid& a, const XnKid& b)
{
    return std::memcmp(a.bytes, b.bytes, sizeof(a.bytes)) == 0;
}

void Startup()
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    ++s.users;
}

void Shutdown()
{
    State& s = TheState();
    void* thread = nullptr;
    {
        std::lock_guard lock(s.mutex);
        if (!s.users || --s.users || !s.socket)
            return;
        for (const auto& association : s.associations)
        {
            if (association->started)
                Send(s, *association, PacketType::Disconnect, nullptr, 0);
        }
        s.stopping = true;
        thread = s.thread;
        udp::Wake(s.socket);
    }
    platform::WaitGameThread(thread);
    platform::CloseGameThread(thread);
    {
        std::lock_guard lock(s.mutex);
        udp::Close(s.socket);
        s.socket = nullptr;
        s.thread = nullptr;
        s.stopping = false;
        s.associations.clear();
        s.keys.clear();
        s.inbox.clear();
    }
    AbortLookups();
    AbortSearches();
}

bool Open()
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    if (!s.users || s.stopping)
        return false;
    if (s.socket)
        return true;
    MakeIdentity(s);
    udp::Socket* const socket = udp::Open();
    if (!socket)
        return false;
    udp::Close(s.reservation);
    s.reservation = nullptr;
    if (!udp::Bind(socket, {0, s.port}, false) || !udp::AllowBroadcast(socket, true))
    {
        udp::Close(socket);
        return false;
    }
    uint32_t threadId = 0;
    s.thread = platform::CreateGameThread(ServiceThread, socket, &threadId);
    if (!s.thread)
    {
        udp::Close(socket);
        return false;
    }
    s.socket = socket;
    platform::ResumeGameThread(s.thread);
    return true;
}

bool IsOpen()
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    return s.socket != nullptr;
}

void WakeService()
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    if (s.socket)
        udp::Wake(s.socket);
}

const XnAddr& LocalXnAddr()
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    MakeIdentity(s);
    return s.address;
}

uint64_t MachineId()
{
    return MachineIdOf(LocalXnAddr());
}

uint64_t MachineIdOf(const XnAddr& address)
{
    uint64_t machine;
    std::memcpy(&machine, address.bytes + kMachineOffset, sizeof(machine));
    return machine;
}

udp::Endpoint EndpointOf(const XnAddr& address)
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    return EndpointOf(s, address);
}

void LearnRoute(uint64_t machine, const udp::Endpoint& endpoint)
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    s.routes[machine] = endpoint;
}

bool SendPacket(const udp::Endpoint& to, PacketType type, const XnKid& session, uint32_t association, uint32_t echo,
                const void* payload, uint32_t size)
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    return Send(s, to, type, session, association, echo, payload, size);
}

bool BroadcastPacket(PacketType type, const XnKid& session, uint32_t association, const void* payload, uint32_t size)
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    uint8_t buffer[kMaxPacket];
    const uint32_t length = BuildPacket(s, buffer, type, session, association, 0, payload, size);
    if (!length || !s.socket)
        return false;
    bool sent = false;
    for (uint16_t i = 0; i < kPorts; ++i)
        sent = udp::Broadcast(s.socket, static_cast<uint16_t>(kFirstPort + i), buffer, length) || sent;
    return sent;
}

bool RegisterKey(const XnKid& session, const XnKey& key)
{
    if (!Open())
        return false;
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    if (Key* const known = FindKey(s, session))
    {
        known->key = key;
        ++known->users;
        return true;
    }
    s.keys.push_back({session, key, 1, {}});
    return true;
}

void UnregisterKey(const XnKid& session)
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    Key* const key = FindKey(s, session);
    if (!key || --key->users)
        return;
    for (const auto& association : s.associations)
    {
        if (association->started && SameBytes(association->session, session))
            Send(s, *association, PacketType::Disconnect, nullptr, 0);
    }
    std::erase_if(s.associations, [&](const auto& entry) { return SameBytes(entry->session, session); });
    std::erase_if(s.keys, [&](const Key& entry) { return SameBytes(entry.session, session); });
}

// The XNET_QOS_LISTEN flags: 1 enable, 2 disable, 4 set the data, 8 set the bandwidth and 0x10 release. The bandwidth
// isn't limited, as answers to a LAN's few probes are small.
bool SetListener(const XnKid& session, uint32_t flags, const uint8_t* data, uint32_t size)
{
    constexpr uint32_t kEnable = 1;
    constexpr uint32_t kDisable = 2;
    constexpr uint32_t kSetData = 4;
    constexpr uint32_t kRelease = 0x10;
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    Key* const key = FindKey(s, session);
    if (!key || ((flags & kSetData) && (size > kMaxQosData || (size && !data))))
        return false;
    if (flags & kRelease)
    {
        key->listener = {};
        return true;
    }
    if (flags & (kEnable | kDisable))
    {
        key->listener.enabled = true;
        key->listener.disabled = (flags & kDisable) != 0;
    }
    if (flags & kSetData)
        key->listener.data.assign(data, data + size);
    return true;
}

std::optional<QosListener> FindListener(const XnKid& session)
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    const Key* const key = FindKey(s, session);
    if (!key || !key->listener.enabled)
        return std::nullopt;
    return key->listener;
}

int32_t AddressOf(const XnAddr& machine, const XnKid& session, uint32_t* address)
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    MakeIdentity(s);
    if (MachineIdOf(machine) == s.machineId)
    {
        *address = udp::kLoopback;
        return 0;
    }
    if (!MachineIdOf(machine) || !FindKey(s, session))
        return udp::kErrorInvalid;
    const Association* association = FindAssociation(s, MachineIdOf(machine), session);
    if (!association)
        association = AddAssociation(s, machine, session);
    *address = association->address;
    return 0;
}

int32_t MachineOf(uint32_t address, XnAddr* machine, XnKid* session)
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    if (address == udp::kLoopback)
    {
        MakeIdentity(s);
        if (machine)
            *machine = s.address;
        if (session)
            *session = {};
        return 0;
    }
    const Association* const association = FindAssociation(s, address);
    if (!association)
        return udp::kErrorInvalid;
    if (machine)
        *machine = association->machine;
    if (session)
        *session = association->session;
    return 0;
}

int32_t Connect(uint32_t address)
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    if (address == udp::kLoopback)
        return 0;
    Association* const association = FindAssociation(s, address);
    if (!association)
        return udp::kErrorInvalid;
    if (!association->started)
        Start(s, *association);
    return 0;
}

int32_t Unregister(uint32_t address)
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    if (address == udp::kLoopback)
        return 0;
    Association* const association = FindAssociation(s, address);
    if (!association)
        return udp::kErrorInvalid;
    if (association->started)
        Send(s, *association, PacketType::Disconnect, nullptr, 0);
    Remove(s, association);
    return 0;
}

int32_t StatusOf(uint32_t address)
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    if (address == udp::kLoopback)
        return kStatusConnected;
    const Association* const association = FindAssociation(s, address);
    if (!association)
        return kStatusLost;
    if (!association->started)
        return kStatusIdle;
    return association->connected ? kStatusConnected : kStatusPending;
}

int32_t SendData(uint32_t address, const void* data, uint32_t size)
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    const auto* const bytes = static_cast<const uint8_t*>(data);
    if (size > kMaxPacket - sizeof(PacketHeader))
        return udp::kErrorMessageSize;
    if (address == udp::kLoopback)
    {
        if (s.inboxOpen && s.inbox.size() < kMaxReceived)
            s.inbox.push_back({address, std::vector<uint8_t>(bytes, bytes + size)});
        return 0;
    }
    Association* const association = FindAssociation(s, address);
    if (!association)
        return udp::kErrorHostUnreachable;
    if (!association->started)
        Start(s, *association);
    if (!association->connected)
    {
        if (association->queued.size() >= kMaxQueued)
            return udp::kErrorWouldBlock;
        association->queued.emplace_back(bytes, bytes + size);
        return 0;
    }
    // One that couldn't leave now is as good as lost on the way, which the game's own resends cover.
    Send(s, *association, PacketType::Data, bytes, size);
    return 0;
}

void OpenInbox()
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    s.inboxOpen = true;
}

void CloseInbox()
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    s.inboxOpen = false;
    s.inbox.clear();
}

std::optional<ReceivedData> TakeReceived()
{
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    if (s.inbox.empty())
        return std::nullopt;
    ReceivedData received = std::move(s.inbox.front());
    s.inbox.pop_front();
    return received;
}
} // namespace net
