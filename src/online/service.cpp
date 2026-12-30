#include "online/service.h"

#include <charconv>
#include <cstdio>
#include <thread>
#include <utility>

#include "http.h"

namespace online
{
namespace
{
using rexglue_guide::LiveSnapshot;

constexpr int kFileTimeout = 30000; // milliseconds
constexpr const char* kJsonType = "application/json";
constexpr const char* kFileType = "application/octet-stream";

rexglue_guide::http::Endpoint EndpointOf(const LiveSnapshot& account)
{
    return {account.server_host, account.server_port, account.server_tls};
}

bool HasWorked(int status)
{
    return status >= 200 && status < 300;
}

Reply ReplyOf(const rexglue_guide::http::Response& answer)
{
    Reply reply;
    reply.status = answer.status;
    std::string why;
    if (!answer.status)
        reply.problem = "The online server can't be reached.";
    else if (!Json::Parse(answer.body, &reply.body, &why))
        reply.problem = "The online server's answer makes no sense.";
    else if (!HasWorked(answer.status))
        reply.problem = Text(reply.body, "error");
    if (reply.problem.empty() && !HasWorked(answer.status))
        reply.problem = "The online server has a problem.";
    return reply;
}
} // namespace

std::string HexOf(const void* data, size_t size)
{
    constexpr const char* kDigits = "0123456789ABCDEF";
    const auto* const bytes = static_cast<const uint8_t*>(data);
    std::string text;
    for (size_t i = 0; i < size; ++i)
    {
        text += kDigits[bytes[i] >> 4];
        text += kDigits[bytes[i] & 15];
    }
    return text;
}

std::string HexOf(uint64_t number)
{
    char text[24];
    std::snprintf(text, sizeof(text), "%016llX", static_cast<unsigned long long>(number));
    return text;
}

bool ReadHex(std::string_view text, void* out, size_t size)
{
    if (text.size() != 2 * size)
        return false;
    auto* const bytes = static_cast<uint8_t*>(out);
    for (size_t i = 0; i < size; ++i)
    {
        const char* const from = text.data() + 2 * i;
        const auto result = std::from_chars(from, from + 2, bytes[i], 16);
        if (result.ec != std::errc() || result.ptr != from + 2)
            return false;
    }
    return true;
}

uint64_t NumberOf(std::string_view text)
{
    uint64_t number = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), number, 16);
    return result.ec == std::errc() && result.ptr == text.data() + text.size() ? number : 0;
}

std::string UrlOf(std::string_view text)
{
    constexpr std::string_view kPlain = "-_.~";
    std::string url;
    for (const char c : text)
    {
        const bool isLetter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        if (isLetter || kPlain.find(c) != std::string_view::npos)
            url += c;
        else
            url += '%' + HexOf(&c, 1);
    }
    return url;
}

const Json* Member(const Json& object, std::string_view key, Json::Kind kind)
{
    const Json* const found = object.GetKind() == Json::Kind::Object ? object.Find(key) : nullptr;
    return found && found->GetKind() == kind ? found : nullptr;
}

std::string Text(const Json& object, std::string_view key)
{
    const Json* const found = Member(object, key, Json::Kind::String);
    return found ? found->Text() : std::string();
}

uint64_t Number(const Json& object, std::string_view key)
{
    uint64_t number = 0;
    if (const Json* const found = Member(object, key, Json::Kind::Number))
        found->GetUnsigned(&number);
    return number;
}

Reply Ask(const LiveSnapshot& account, const char* method, const std::string& path, const std::string& body)
{
    return ReplyOf(rexglue_guide::http::Request(EndpointOf(account), method, path, body, account.token));
}

FileReply Fetch(const LiveSnapshot& account, const std::string& path)
{
    rexglue_guide::http::Response answer = rexglue_guide::http::Request(EndpointOf(account), "GET", path, {},
                                                                       account.token, kJsonType, kFileTimeout);
    if (HasWorked(answer.status))
        return {answer.status, std::move(answer.body), {}};
    return {answer.status, {}, ReplyOf(answer).problem};
}

Reply Store(const LiveSnapshot& account, const std::string& path, const std::string& bytes)
{
    return ReplyOf(rexglue_guide::http::Request(EndpointOf(account), "PUT", path, bytes, account.token, kFileType,
                                                kFileTimeout));
}

void Tell(const std::string& text)
{
    rexglue_guide::live::Post([text](rexglue_guide::Backend& backend) {
        rexglue_guide::Notification notification;
        notification.text = text;
        if (backend.on_notification)
            backend.on_notification(notification);
    });
}

void Worker::Do(std::function<void()> job)
{
    const std::lock_guard lock(m_mutex);
    m_jobs.push_back(std::move(job));
    if (!std::exchange(m_isRunning, true))
        std::thread([this] { Run(); }).detach();
    m_wake.notify_one();
}

void Worker::Run()
{
    for (;;)
    {
        std::function<void()> job;
        {
            std::unique_lock lock(m_mutex);
            m_wake.wait(lock, [this] { return !m_jobs.empty(); });
            job = std::move(m_jobs.front());
            m_jobs.pop_front();
        }
        job();
    }
}

Worker& Reads()
{
    static auto* const worker = new Worker; // never deleted, as its thread uses it to the very end
    return *worker;
}

Worker& Transfers()
{
    static auto* const worker = new Worker;
    return *worker;
}
} // namespace online
