#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "game/network.h"
#include "net/sessions.h"

// The game's sessions with RexLiveless, SolarCookies' online service: listing those here, finding others' and invites.
// The guide has the account. One thread talks to the service, so nothing here waits, and it's safe on any thread.
namespace online
{
constexpr const char* kPresence = "Playing on denut"; // what friends see, and how denut's players are told from reNut's

void Start();         // once the guide is there; the game knows a remembered account from then on
void AccountChanged(); // the guide's: signed in or out, or online or not

struct Friend
{
    std::string name;
    uint64_t xuid = 0;
    bool isOnline = false;
    bool isHere = false; // on denut, so that the two can play together
    std::string presence;
    uint32_t title = 0;
    XnKid session{}; // the one they're in, all zeros when there's none
    bool isJoinable = false;
    bool isInvited = false; // by this player, a short time ago
};
std::vector<Friend> Friends(); // those online first, by name
bool IsOnline();

// Called on the client's thread, with why it failed, or nothing when it worked.
using Done = std::function<void(const std::string& problem)>;
void SendInvites(const std::vector<uint64_t>& players, Done done); // to the session this player is in
// Has the game join, once the session is found.
void JoinSession(const XnKid& session, uint64_t inviter, bool isInvite, Done done);
std::optional<XInviteInfo> AcceptedInvite(); // what the game asks for after it's told

// The sessions of players elsewhere, for the game's searches. Found nothing when it isn't online.
using Found = std::function<void(std::vector<net::Advert>)>;
void FindSessions(Found found);
void FindSession(const XnKid& id, Found found);

std::string TextOf(const XnKid& session);
bool ReadSession(const std::string& text, XnKid* session);
} // namespace online
