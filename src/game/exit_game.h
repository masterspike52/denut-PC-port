#pragma once

#include "game/ui.h"

// EXIT GAME, which the Xbox's menus don't have: the last of the main menu's pages and of the pause menu's game settings.
constexpr const char16_t* kExitGameTitle = u"EXIT GAME";
constexpr const char* kExitGameIcon = "gamesettingsquitjiggygame";

// Asks whether to, and closes the game on a yes; onNo may be null.
void ExitGame_Ask(Profile* player, void* world, MessageBoxCallback onNo, void* noData);
