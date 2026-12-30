#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>

#include "assets/json.h"
#include "live.h"

// Talking to RexLiveless's server: requests, what its answers hold, and threads for those that may take long.
namespace online
{
using assets::Json;

// What scores and replays are posted under, "<name> <version>"; the server can turn old versions away by it.
constexpr const char* kBuild = "denut 1.0";

std::string HexOf(const void* data, size_t size);
std::string HexOf(uint64_t number); // 16 digits
bool ReadHex(std::string_view text, void* out, size_t size);
uint64_t NumberOf(std::string_view text); // of hexadecimal digits; 0 when it isn't one
std::string UrlOf(std::string_view text);  // as it goes in a request's path

// Members of an object that may lack them.
const Json* Member(const Json& object, std::string_view key, Json::Kind kind);
std::string Text(const Json& object, std::string_view key);
uint64_t Number(const Json& object, std::string_view key);

template <typename Each>
void ForEach(const Json& object, std::string_view key, Each&& each)
{
    const Json* const list = Member(object, key, Json::Kind::Array);
    for (size_t i = 0; list && i < list->Count(); ++i)
        each(list->At(i));
}

struct Reply
{
    int status = 0;
    Json body;
    std::string problem; // empty when it worked
};
struct FileReply
{
    int status = 0;
    std::string bytes;
    std::string problem;
};

// These wait for the answer. The account is live::Snapshot's.
Reply Ask(const rexglue_guide::LiveSnapshot& account, const char* method, const std::string& path,
          const std::string& body);
FileReply Fetch(const rexglue_guide::LiveSnapshot& account, const std::string& path);
Reply Store(const rexglue_guide::LiveSnapshot& account, const std::string& path, const std::string& bytes);

void Tell(const std::string& text); // the player, with a popup of the guide's

// Runs its jobs one after the other on a thread of its own, which lives as long as the process does.
class Worker
{
public:
    void Do(std::function<void()> job);

private:
    void Run();

    std::mutex m_mutex;
    std::condition_variable m_wake;
    std::deque<std::function<void()>> m_jobs;
    bool m_isRunning = false;
};
Worker& Reads();     // for what the player waits to see, all of it short
Worker& Transfers(); // for files
} // namespace online
