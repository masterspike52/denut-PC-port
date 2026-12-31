#include "game/combo_lock.h"

#include "core/string_util.h"
#include "game/ingame_view.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "libraries/xui.h"

namespace
{
constexpr uint32_t kMessageNotify = 14;
constexpr uint32_t kMessageKey = 36; // its data starts with the key code
constexpr int32_t kNotifyFocus = 2;
constexpr uint32_t kKeyThumbUp = 0x5820;   // VK_PAD_LTHUMB_UP
constexpr uint32_t kKeyThumbDown = 0x5821; // VK_PAD_LTHUMB_DOWN
constexpr int32_t kFocusSound = 2;         // frontend sound 2
constexpr uint8_t kLastDigit = 9;
constexpr int32_t kTextSize = 32;
} // namespace

// 0x825B00A0
int32_t ComboLock_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new ComboLock();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825B0278 is ComboLock's deleting dtor: UIScene's, then Mem_Free.

// 0x825B0130. Focusing a reel selects it; the left stick turns the selected reel's digit round.
int32_t ComboLock::ProcessMessage(XuiMessage* message)
{
    if (message->id == kMessageNotify)
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        if (notify->kind == kNotifyFocus)
        {
            if (hadSelectionChange)
                Audio_PlayCueFromTable(g_frontendSounds, kFocusSound);
            for (uint8_t reel = 0; reel < kComboLockReels; ++reel)
            {
                if (reels[reel] == notify->source)
                {
                    focusedReel = reel;
                    break;
                }
            }
            return 0;
        }
    }
    if (message->id != kMessageKey)
        return UIScene::ProcessMessage(message);

    const uint32_t key = *static_cast<const uint32_t*>(message->payload);
    uint8_t& digit = state->digits[focusedReel];
    if (key == kKeyThumbUp)
        digit = digit + 1 > kLastDigit ? 0 : static_cast<uint8_t>(digit + 1);
    else if (key == kKeyThumbDown)
        digit = digit == 0 ? kLastDigit : static_cast<uint8_t>(digit - 1);
    else
        return 0;
    ComboLock_UpdateDigitTexts(this, focusedReel);
    message->isHandled = 1;
    return 0;
}

// 0x825B02D0
int32_t ComboLock::OnInit(const void* data)
{
    state = static_cast<ComboLockState*>(const_cast<void*>(data));
    state->isOpen = 1;
    state->wantsClose = 0;
    state->outcome = 0;
    char16_t text[kTextSize];
    for (uint8_t reel = 0; reel < kComboLockReels; ++reel)
    {
        WString_Printf(text, kTextSize, u"Reel%i", reel);
        XuiElementGetChildById(object, text, &reels[reel]);
    }
    XuiElementGetChildById(object, u"title", &titleText);
    GameText_GetIngame("combolock_title", text, kTextSize, 1);
    XuiTextElement_SetText(titleText, text);
    ComboLock_UpdateDigitTexts(this, kComboLockReels);
    return 1;
}

// 0x825B0398
void ComboLock::OnDestroy()
{
    state->isOpen = 0;
    state->wantsClose = 0;
}

// 0x825B03B0. Closes itself once its opener asks.
void ComboLock::Update(float)
{
    if (!state->wantsClose)
        return;
    Profile* const player = userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(userIndex);
    IngameView_HideFullViewport(g_app->layoutStack, player);
}

// 0x825B0418
void ComboLock_UpdateDigitTexts(ComboLock* scene, uint8_t reel)
{
    const uint8_t first = reel == kComboLockReels ? 0 : reel;
    const uint8_t end = reel == kComboLockReels ? kComboLockReels : static_cast<uint8_t>(reel + 1);
    char16_t text[kTextSize];
    for (uint8_t i = first; i < end; ++i)
    {
        WString_Printf(text, kTextSize, u"%i", scene->state->digits[i]);
        XuiControlSetText_Inline(scene->reels[i], text);
    }
}
