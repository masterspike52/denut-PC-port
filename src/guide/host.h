#pragma once

#include <cstdint>
#include <functional>
#include <string>

// SolarCookies' Xbox 360 style guide (thirdparty/rexliveless) in denut: it has the achievements, their popups, the
// game's text entry, and the online account with its friends, messages and invites.
namespace guide
{
void Start(); // the player has a remembered account from then on

// The name is what the game knows them by, if it does. closed runs once the guide is gone.
void ShowGamercard(uint64_t xuid, const std::string& name, std::function<void()> closed);
} // namespace guide
