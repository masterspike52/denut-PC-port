#include "game/exit_game.h"

#include "platform/window.h"

namespace
{
bool Exit(void*, Profile*)
{
    platform::CloseGame();
}
} // namespace

void ExitGame_Ask(Profile* player, void* world, MessageBoxCallback onNo, void* noData)
{
    MessageBox_ShowYesNo(player, world, u"Are you sure you want to exit the game?", "confirm", Exit, nullptr, "cancel", onNo,
                         noData, nullptr, nullptr, 0);
}
