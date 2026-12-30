#pragma once

#include <string_view>

// What scripts print and the errors in them, for whoever writes a mod: in user\scripts.log, anew with each start of the
// game. Notices show in the picture's corner for a while.
namespace scripting
{
void Log(std::string_view mod, std::string_view text);
void Notify(std::string_view text, float seconds = 6.0f);

void Log_Update(); // writes the file, at most once a second
bool Notices_Any();
void Notices_Draw();
} // namespace scripting
