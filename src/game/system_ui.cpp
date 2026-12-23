#include "game/system_ui.h"

#include "core/io/io_command.h"
#include "core/string_util.h"
#include "game/game_mode.h"
#include "game/profiles.h"
#include "game/save_queue.h"
#include "libraries/xam.h"

int32_t g_systemUIState;
int32_t g_systemUIBlockers;        // 0x82DE8344
int32_t g_systemUIOpenCount;       // 0x82DE8348
uint8_t g_systemUIPausedGameplay; // 0x82DE834C
NotifyNode* g_systemUINotifyNode;
XOverlapped g_keyboardOverlapped;        // 0x82DE8354
Keyboard82DE8370 g_keyboardRequest;      // 0x82DE8370
MarketplaceRequest g_marketplaceRequest; // 0x82DE89C0

namespace
{
constexpr uint32_t kUiBusy = 5;         // what the Xam UI calls return while another UI is up
constexpr size_t kKeyboardTextSize = 256;
} // namespace

// 0x82284718
void SystemUI_ShowKeyboard(Profile* profile, const char16_t* defaultText, const char16_t* title,
                           const char16_t* description, char16_t* result, int32_t length, KeyboardCallback callback,
                           void* data)
{
    g_keyboardRequest.profile = profile;
    g_keyboardRequest.result = result;
    g_keyboardRequest.resultLength = length;
    g_keyboardRequest.callback = callback;
    g_keyboardRequest.callbackData = data;
    g_keyboardRequest.flags = 0;
    WString_CopyS(g_keyboardRequest.defaultText, kKeyboardTextSize, defaultText);
    WString_CopyS(g_keyboardRequest.title, kKeyboardTextSize, title);
    WString_CopyS(g_keyboardRequest.description, kKeyboardTextSize, description);
    g_keyboardOverlapped = {};
    *result = 0;
    if (g_systemUIState != 2)
        SystemUI_SetState(2);
}

// 0x8226F7C8. Shows the keyboard (2), device selector (4) or marketplace (6) and waits for them in the next state.
void SystemUI_Update()
{
    switch (g_systemUIState)
    {
    case 2:
    {
        const Keyboard82DE8370& keyboard = g_keyboardRequest;
        if (j_XamShowKeyboardUI(keyboard.profile->padIndex, keyboard.flags, keyboard.defaultText, keyboard.title,
                                keyboard.description, keyboard.result, keyboard.resultLength, &g_keyboardOverlapped) != kUiBusy
            && g_systemUIState != 3)
            SystemUI_SetState(3);
        break;
    }
    case 3:
    {
        if (g_keyboardOverlapped.state == kIoPending)
            return;
        void* data = g_keyboardRequest.callbackData;
        g_keyboardRequest.callback(XGetOverlappedResult_826F0620(&g_keyboardOverlapped) == 0, data);
        if (g_systemUIState != 0)
            SystemUI_SetState(0);
        break;
    }
    case 4:
    {
        SaveJob& job = g_saveJob;
        const int32_t user = job.profile ? job.profile->padIndex : 0;
        if (j_XamShowDeviceSelectorUI(user, job.contentType, job.contentFlags, job.requestedBytes, job.deviceOut, &job.overlapped) != kUiBusy
            && g_systemUIState != 5)
            SystemUI_SetState(5);
        break;
    }
    case 5:
        if (g_saveJob.overlapped.state != kIoPending)
            SystemUI_SetState(0);
        break;
    case 6:
    {
        // offerIdHigh and offerIdLow are read as one big-endian 64-bit offer id.
        const MarketplaceRequest& offer = g_marketplaceRequest;
        const uint64_t offerId = (static_cast<uint64_t>(static_cast<uint32_t>(offer.offerIdHigh)) << 32)
                               | static_cast<uint32_t>(offer.offerIdLow);
        if (XamShowMarketplaceUI_thunk(offer.profile->padIndex, offer.entryPoint, offerId, offer.contentCategories) == 0
            && g_systemUIState != 7)
            SystemUI_SetState(7);
        break;
    }
    }
}

// 0x822847B8
void SystemUI_OnNotify(const uint32_t* param)
{
    const uint32_t value = *param;
    if (g_systemUIState == 0)
    {
        if (value)
            SystemUI_SetState(1);
    }
    else if ((g_systemUIState == 1 || g_systemUIState == 7) && !value)
    {
        SystemUI_SetState(0);
    }
}

// 0x82284810. States 2, 4 and 6 set a blocking bit that states 3, 5 and 7 clear when they're left.
void SystemUI_SetState(int32_t state)
{
    int32_t blocked = g_systemUIBlockers;
    switch (g_systemUIState)
    {
    case 1:
        if (--g_systemUIOpenCount == 0 && g_systemUIPausedGameplay)
        {
            if (g_gameplayState == 2)
                Gameplay_Resume();
            g_systemUIPausedGameplay = 0;
        }
        break;
    case 3:
        blocked &= ~2;
        break;
    case 5:
        blocked &= ~4;
        break;
    case 7:
        blocked &= ~1;
        break;
    }
    g_systemUIBlockers = blocked;

    g_systemUIState = state;
    switch (state)
    {
    case 1:
        if (!g_systemUIOpenCount && !blocked && g_gameplayState != 2 && g_canPauseGameplay && !g_pauseBlockCount)
        {
            Gameplay_Pause();
            g_systemUIPausedGameplay = g_gameplayState == 2;
        }
        ++g_systemUIOpenCount;
        break;
    case 2:
        g_systemUIBlockers = blocked | 2;
        break;
    case 4:
        g_systemUIBlockers = blocked | 4;
        break;
    case 6:
        g_systemUIBlockers = blocked | 1;
        break;
    }
}
