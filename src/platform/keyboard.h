#pragma once

#include <bitset>
#include <cstddef>
#include <string_view>

// The keyboard, for the mods' scripts: the game itself only knows controllers. Keys go by a letter's or number's own
// name, and by those in keyboard.cpp for the others.
namespace platform::keyboard
{
constexpr size_t kNoKey = ~size_t{0};
constexpr size_t kMostKeys = 80;
using Keys = std::bitset<kMostKeys>;

size_t KeyCount();
size_t Find(std::string_view name); // or kNoKey
const char* Name(size_t key);

// For the window's thread.
void Note(size_t key, bool isDown); // kNoKey is ignored
void LetGo();                       // of all of them, as another window gets their ends

// What's held now, and what went down since the last call, however short it was. Nothing while it's withheld.
void Take(Keys* held, Keys* pressed);
void Withhold(bool isWithheld);
} // namespace platform::keyboard
