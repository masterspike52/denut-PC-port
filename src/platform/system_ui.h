#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// The port's own windows for what the Xbox's system UI showed over the game: typing, achievements and their popups.
// Each runs on a thread of its own, and works with a pad, a keyboard and a mouse.
namespace platform
{
// While held, pads and keystrokes read to the game as untouched, and after that until every button is let go.
void HoldInput(bool hold);

struct TextEntry
{
    std::u16string title;
    std::u16string description;
    std::u16string text;   // to start with
    uint32_t capacity = 0; // characters at most
};
// done gets whether the player accepted the text, and the text.
void ShowTextEntry(TextEntry entry, std::function<void(bool accepted, const std::u16string& text)> done);

struct AchievementRow
{
    std::u16string name;
    std::u16string description;
    uint32_t score = 0;
    bool earned = false;
    std::string image; // a PNG file's path; one that isn't there leaves the space empty
};
void ShowAchievementList(std::u16string title, std::vector<AchievementRow> rows, std::function<void()> closed);

// A popup that goes away by itself; several wait for each other.
void ShowToast(std::u16string title, std::u16string text, std::string image);
void SetToastPosition(uint32_t position); // XNOTIFYUI_POS: 1 top, 2 bottom, 4 left, 8 right, else centred
} // namespace platform
