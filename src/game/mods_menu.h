#pragma once

#include <cstdint>

struct GameListItem;

// The MODS page of the main and pause menus: the mods folder's mods. Those with scripts only go on and off at once,
// those that change the game's files from the next start on.
int32_t ModsMenu_Count(); // at least one row, which says so when there are no mods
void ModsMenu_GetText(int32_t index, char16_t* text, int32_t size);
void ModsMenu_Step(int32_t index); // on or off, and keeps it

constexpr const char16_t* kModsTitle = u"MODS";
void ModsMenu_SetIcon(GameListItem* item, int32_t column); // the page's own, for the menus' toolbars
