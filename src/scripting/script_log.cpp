#include "scripting/script_log.h"

#include <algorithm>
#include <chrono>
#include <deque>
#include <string>

#include "game/display.h"
#include "platform/platform.h"
#include "platform/storage.h"
#include "scripting/script_draw.h"

namespace scripting
{
namespace
{
using Clock = std::chrono::steady_clock;

struct Notice
{
    std::string text;
    Clock::time_point end;
};

std::string s_log;
bool s_isLogWritten = true;
Clock::time_point s_nextWrite;
std::deque<Notice> s_notices;
} // namespace

void Log(std::string_view mod, std::string_view text)
{
    constexpr size_t kMostLetters = 1 << 20;
    if (s_log.size() > kMostLetters)
    {
        const size_t line = s_log.find('\n', s_log.size() / 2);
        s_log.erase(0, line == std::string::npos ? line : line + 1);
    }
    s_log.append("[").append(mod).append("] ").append(text).append("\n");
    s_isLogWritten = false;
}

void Notify(std::string_view text, float seconds)
{
    constexpr size_t kMostNotices = 6;
    const auto length = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(seconds));
    s_notices.push_back({std::string(text), Clock::now() + length});
    if (s_notices.size() > kMostNotices)
        s_notices.pop_front();
}

void Log_Update()
{
    const Clock::time_point now = Clock::now();
    std::erase_if(s_notices, [&](const Notice& notice) { return notice.end <= now; });
    if (s_isLogWritten || now < s_nextWrite)
        return;
    s_isLogWritten = true;
    s_nextWrite = now + std::chrono::seconds(1);
    platform::DoOnDiskThread([text = s_log]
                             { platform::WriteWholeFile(platform::UserFolder() + "\\scripts.log", text.data(), text.size()); });
}

bool Notices_Any()
{
    return !s_notices.empty();
}

void Notices_Draw()
{
    constexpr float kLeft = 24.0f;
    constexpr float kTop = 72.0f; // below the frame rate counter
    constexpr float kLetterHeight = 18.0f;
    constexpr float kEdge = 6.0f;
    constexpr uint32_t kWhite = 0xFFFFFF00;
    constexpr uint32_t kDark = 0x10142000;
    if (s_notices.empty())
        return;
    const Clock::time_point now = Clock::now();
    DrawList list;
    float y = kTop;
    for (const Notice& notice : s_notices)
    {
        const float left = std::chrono::duration<float>(notice.end - now).count();
        const float opacity = std::clamp(left * 2.0f, 0.0f, 1.0f); // it fades out in the last half second
        DrawCommand text = Draw_Text(notice.text, kLeft + kEdge, y + kEdge, kLetterHeight,
                                     kWhite | static_cast<uint32_t>(opacity * 255.0f));
        const float width = std::min(Draw_TextWidth(text.text, kLetterHeight), Layout_Width() - 2.0f * (kLeft + kEdge));
        list.push_back(Draw_Rect(kLeft, y, width + 2.0f * kEdge, kLetterHeight + 2.0f * kEdge,
                                 kDark | static_cast<uint32_t>(opacity * 200.0f)));
        list.push_back(std::move(text));
        y += kLetterHeight + 3.0f * kEdge;
    }
    Draw_Run(list);
}
} // namespace scripting
