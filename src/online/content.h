#pragma once

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// The photos players share with everyone, and the replays and blueprints they send each other, on RexLiveless's content
// server. All of it is in the Xbox's byte order there. The calls wait for the answer, so they belong on a Worker.
namespace online::content
{
enum class Kind : int32_t
{
    Photo = 1,
    Replay = 2,
    Blueprint = 3,
};

// What the game keeps with an item: how many there are of each and what they mean depends on the kind.
struct Values
{
    std::vector<int32_t> fields; // the ids of all of them
    std::vector<int32_t> numbers;
    std::vector<uint64_t> players;
    std::vector<std::string> texts;
    std::vector<uint8_t> blob; // a photo's or replay's picture, or the blueprint itself
};
struct Item
{
    int32_t id = 0;
    uint64_t sender = 0;
    std::string date; // "2026-12-29T18:00:00.000Z"
    uint32_t size = 0; // of its file
    uint32_t downloads = 0;
    float rating = 0.0f;
    uint32_t ratings = 0;
    Values values;
};
struct Page
{
    std::vector<Item> items;
    uint32_t total = 0;
};

struct PhotoFilter // each only counts when it's there
{
    std::optional<int32_t> picture;
    std::optional<int32_t> vehicle;
    std::optional<int32_t> level;
    std::string text; // in the author's name or the description
    std::string since; // a date like an item's, or the start of one
    std::optional<float> lowest;
    std::optional<float> highest;
    std::optional<std::vector<uint64_t>> senders;

    bool operator==(const PhotoFilter&) const = default;
};

using Bytes = std::vector<uint8_t>;

// The new item's id. A file of that size has to follow before anyone sees it.
std::optional<int32_t> Create(Kind kind, const Values& values, uint32_t fileSize);
bool SendFile(int32_t id, const Bytes& file, std::atomic<uint32_t>* moved);
std::optional<Bytes> GetFile(int32_t id, uint32_t size, std::atomic<uint32_t>* moved);

std::optional<Page> Inbox(Kind kind, uint64_t player, uint32_t first, uint32_t count); // replays or blueprints
std::optional<Page> Photos(const PhotoFilter& filter, uint32_t first, uint32_t count);

bool Take(Kind kind, int32_t id); // out of the player's inbox
bool Rate(int32_t id, int32_t score);
bool Report(int32_t id); // to the server's admins
} // namespace online::content
