#include <cstdint>
#include <iterator>
#include <string>

#include "game/multiplayer.h"

// The texts of the network settings' reasons: why an ownership change was refused, and why a session was left.

namespace
{
// The reason's text in a table that starts at first, or nothing.
template <size_t Count>
std::string Text(const char* const (&texts)[Count], uint32_t first, uint32_t reason)
{
    return reason - first < Count ? texts[reason - first] : "";
}

constexpr uint32_t kFirstWorldOwnershipReason = 6;
constexpr uint32_t kFirstGameOwnershipReason = 10;
constexpr uint32_t kFirstWorldLeaveReason = 22;
constexpr uint32_t kFirstGameLeaveReason = 28;

constexpr const char* kOwnershipReasons[] = {
    "Granted",
    "Default refused at base level",
    "Object not found",
    "Object not local",
    "CanSetVars set to false",
    "Cant transfer ownership of global netobj",
};

constexpr const char* kWorldOwnershipReasons[] = {
    "Avatar is being force warped",
    "Avatar is inactive",
    "Avatar is being carried",
    "Avatar rigid body has attachments",
};

constexpr const char* kGameOwnershipReasons[] = {
    "Vehicle is in car park",
    "Vehicle has empty blocks list",
    "Vehicle deactivated",
    "Vehicle has a block that cannot transfer ownership",
    "Vehicle has a block that is not known about by all machines",
    "Vehicle is being driven",
    "Vehicle is attached",
    "Vehicle is synching projectiles",
    "Vehicle participating in destruction derby",
    "Disallowed by game type",
    "Banjo challenge participant",
    "Gruntbot with buggy",
    "Vehicle block controls have controlling actor",
    "Projectiles are not allowed to transfer",
    "Buggies are not allowed to transfer",
    "Hoops are not allowed to transfer",
    "Non netobj for block left",
};

constexpr const char* kLeaveReasons[] = {
    "Unknown leave reason",
    "Session create failed - probably given bad parameters",
    "Asked to create machine with a slotId which we already know about but not MUID",
    "asked to create a machine with a MUID which is known but bad slotId",
    "party system: connected in state 'PARTY_JOIN_SUB_STATE_LEAVE'",
    "party system: bad vars",
    "connectOk==false in XOMATCH_STATE_CREATED",
    "connectOk==false in XOMATCH_STATE_JOINED",
    "owner leave and can't migrate as we weren't joined properly (or we've started to leave)",
    "migration failed during tick",
    "failure to force start migration",
    "we want to migrate but we're not in a valid state to start it",
    "bad local state to start migration - probably not joined properly or already migrating",
    "The global netobj timed out before anyone claimed it",
    "We've been asked to delete the global netobj",
    "arbitration: failed",
    "rejected from match in join reply message",
    "timeout connecting to owner",
    "timeout connecting to others",
    "Timed out waiting for global net obj on join",
    "leaving current session as we're joining a party session and game says this is ok",
    "Connection failure",
};

constexpr const char* kWorldLeaveReasons[] = {
    "liveMainRelease()",
    "Jumping scene",
    "Group net object destroyed",
    "Invalid profile",
    "Profiles changed",
    "Migration during arbitration",
};

constexpr const char* kGameLeaveReasons[] = {
    "Bad state for carpark",
    "Leave carpark to join other",
    "Party join failed",
    "Main profile changed",
    "New party session",
    "Leave un-necessary modes",
    "Finish game",
    "Leave multiplayer menu",
    "Quit pause screen",
    "Leave lobby",
    "MatchMaking failed",
    "Manual boot",
    "Party up",
    "Finished stats",
    "Pressed B on main MP menu",
    "Would like to rejoin current party, but user content unavailable",
    "Leave game to merge during MM",
    "No party during matchmaking",
    "Player left the broadphase",
    "Client cancelled matchmaking",
};

static_assert(std::size(kOwnershipReasons) == kFirstWorldOwnershipReason);
static_assert(kFirstWorldOwnershipReason + std::size(kWorldOwnershipReasons) == kFirstGameOwnershipReason);
static_assert(std::size(kLeaveReasons) == kFirstWorldLeaveReason);
static_assert(kFirstWorldLeaveReason + std::size(kWorldLeaveReasons) == kFirstGameLeaveReason);
} // namespace

// 0x8269A0B8
// 0x82D01630, the static's atexit destructor
NetPriorityOrigin* NetworkSettings_GetBasePriorityOrigin()
{
    static NetPriorityOrigin origin;
    return &origin;
}

// 0x8269A138
std::string NetworkSettings_GetBaseOwnershipReasonText(uint32_t reason)
{
    return Text(kOwnershipReasons, 0, reason);
}

// 0x8235BBA8
std::string NetworkSettings_GetWorldOwnershipReasonText(uint32_t reason)
{
    if (reason < kFirstWorldOwnershipReason)
        return NetworkSettings_GetBaseOwnershipReasonText(reason);
    return Text(kWorldOwnershipReasons, kFirstWorldOwnershipReason, reason);
}

// 0x824BC218
std::string NetworkSettings::GetOwnershipReasonText(uint32_t reason) const
{
    if (reason < kFirstGameOwnershipReason)
        return NetworkSettings_GetWorldOwnershipReasonText(reason);
    return Text(kGameOwnershipReasons, kFirstGameOwnershipReason, reason);
}

// 0x8269A1E0
std::string NetworkSettings_GetBaseLeaveReasonText(uint32_t reason)
{
    return Text(kLeaveReasons, 0, reason);
}

// 0x8235BC48
std::string NetworkSettings_GetWorldLeaveReasonText(uint32_t reason)
{
    if (reason < kFirstWorldLeaveReason)
        return NetworkSettings_GetBaseLeaveReasonText(reason);
    return Text(kWorldLeaveReasons, kFirstWorldLeaveReason, reason);
}

// 0x824BC368
std::string NetworkSettings::GetLeaveReasonText(uint32_t reason) const
{
    if (reason < kFirstGameLeaveReason)
        return NetworkSettings_GetWorldLeaveReasonText(reason);
    return Text(kGameLeaveReasons, kFirstGameLeaveReason, reason);
}
