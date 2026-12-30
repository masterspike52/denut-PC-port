#pragma once

#include <cstdint>
#include <span>
#include <vector>

// Turns what players share between the port's byte order and the Xbox's, which reNut and the service's files use.
// It takes strangers' data, so all of it is checked; safe on any thread.
namespace online
{
enum class Order
{
    ToXbox,
    FromXbox,
};

// A VehicleBlueprint, in place; false, with the data as it was, when the data is too short for its blocks.
bool TurnBlueprint(std::vector<uint8_t>& data, Order order);
// A ReplaySaveHeader and its chunks, which are packed again, so the size changes. False, with out as it was, when the
// game couldn't read it.
bool TurnReplay(std::span<const uint8_t> replay, Order order, std::vector<uint8_t>* out);
// What goes with a leaderboard's score: 0xBEEF, the sizes of the blueprint (0 for none) and the replay, then both.
bool TurnClip(std::span<const uint8_t> clip, Order order, std::vector<uint8_t>* out);
} // namespace online
