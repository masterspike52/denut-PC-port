#pragma once
// State shared between the Guide (its drawing thread) and the game's threads.

#include <functional>

#include "backend.h"

namespace rexglue_guide::live {

constexpr int kMaxUsers = 4;

// A player's signed-in account and friends as of the last sync (user index
// 0-3). Safe on any thread. Online play goes through player 1's (user 0).
LiveSnapshot Snapshot(int user = 0);

// Player 1 signed in and talking to the server.
bool Online();

// Runs work on the Guide's thread with player 1's backend, next frame.
void Post(std::function<void(Backend&)> work);

// Guide side.
void Attach(int user, Backend* backend);
void Pump();

}  // namespace rexglue_guide::live
