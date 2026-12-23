#include "game/speech_bubble.h"

#include <cstring>

#include "core/inline_array.h"
#include "core/memory.h"
#include "game/app.h"
#include "game/display.h"
#include "game/profiles.h"
#include "game/session.h"
#include "libraries/xui.h"

namespace
{
constexpr uint32_t kGetExtentsMessage = 0x7FE;
constexpr uint32_t kSetTeletypeMessage = 0x7FF;
constexpr uint32_t kMessage80E = 0x80E;
constexpr int32_t kLineHeight = 31;
constexpr float kMinStep = 1.0f;
constexpr float kEndMargin = 0.4f; // flt_82100528
constexpr int kSpeechSettingsByte = 131; // in the first player's flag set 0
constexpr uint8_t kSpeechSizeSet = 0x02;
constexpr uint8_t kSpeechSizeBig = 0x04;

enum HtmlStyle
{
    Style_SpeechBig,
    Style_Speech,
    Style_InfoBig,
    Style_InfoSmall,
};

// The first player's setting when they have made one, else whether the display is standard definition.
bool UseBigSpeech()
{
    const Profile* player = g_session.hasFirstPlayer ? g_session.players[0] : nullptr;
    if (player)
    {
        const uint8_t settings = player->flags->data[kSpeechSettingsByte];
        if (settings & kSpeechSizeSet)
            return (settings & kSpeechSizeBig) != 0;
    }
    return g_displaySettings.hiDef == 0;
}

// Shows none of the built text yet and restarts the typing.
int32_t ShowBuiltText(SpeechBubble* bubble)
{
    XuiControlSetText(bubble->object, bubble->text.text);
    const int32_t result = HtmlControl_SetTeletype(bubble->object, 0);
    bubble->hasExtents = 0;
    bubble->isTyping = 0;
    bubble->isErased = 0;
    bubble->stepDelay = 0.0f;
    bubble->isTyped = 0;
    bubble->eraseDelay = 0.0f;
    bubble->allowsPrompt = 0;
    bubble->shownCharacters = 0.0f;
    return result;
}
} // namespace

int32_t g_speechBubbleCount; // 0x82E1A0C4

void* SpeechBubble::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void SpeechBubble::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x823AF0D8
int32_t XuiClass_SpeechBubble_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const bubble = new SpeechBubble();
    if (!bubble)
        return static_cast<int32_t>(0x8007000Eu); // E_OUTOFMEMORY
    bubble->object = object;
    *instance = bubble;
    return 0;
}

// 0x823B40C8. The Xbox leaves growsToText unset.
SpeechBubble::SpeechBubble()
{
    object = nullptr;
    text.text[0] = 0;
    ++g_speechBubbleCount;
    InlineArray_Init(&text.glyphs, sizeof(char16_t), 4, 0);
    InlineArray_Init(&text.openTags, sizeof(char16_t*), 16, 0);
    text.unk1028 = 38;
    text.resources = nullptr;
    unk1038 = 0;
    unk103C = 0;
    lineHeight = 0;
    isSetUp = 0;
    hasExtents = 0;
    typeFraction = 0.125f;
    isTyping = 0;
    stepDelay = 0.0f;
    eraseDelay = 0.0f;
    startStepDelay = 0.0f;
    startEraseDelay = 0.0f;
    isErased = 0;
    isTyped = 0;
    allowsPrompt = 0;
    growsToText = 0;
    shownCharacters = 0.0f;
}

// 0x823B41A0 is the deleting form: this, then operator delete's Mem_Free.
// 0x823B41F0. One whose control was set up has let go of its text at message 10 already.
SpeechBubble::~SpeechBubble()
{
    if (!text.resources)
        HtmlTextBuffer_Release(&text);
    InlineArray_Free(&text.glyphs);
    InlineArray_Free(&text.openTags);
    --g_speechBubbleCount;
}

// The vtable holds UIScene's ObjectProc, which hands the message to slot 1.
int32_t SpeechBubble::ObjectProc(XuiMessage* message)
{
    return HandleMessage(message);
}

// 0x823B4068
int32_t SpeechBubble::HandleMessage(XuiMessage* message)
{
    constexpr uint32_t kMessageDestroy = 10;
    constexpr uint32_t kMessageInit = 19;
    constexpr uint32_t kMessage36 = 36;
    switch (message->id)
    {
    case kMessageInit:
        text.resources = object;
        break;
    case kMessageDestroy:
        HtmlTextBuffer_Release(&text);
        break;
    case kMessage36:
        message->isHandled = 1;
        break;
    default:
        break;
    }
    return 0;
}

// 0x823B3E88. Message 0x7FE, whose 16 bytes of data take the control's extents.
void SpeechBubble_XuiMessage(XuiMessage* message, int32_t* extents)
{
    XuiObject_XuiMessage_82A661E0(message, kGetExtentsMessage);
    XuiObject_XuiMessageSetData(message, extents, 4 * sizeof(int32_t));
}

// 0x823B3EC0. Message 0x7FF, with the character count as its data.
void SpeechBubble_XuiMessage_823B3EC0(XuiMessage* message, int32_t* data, int32_t count)
{
    XuiObject_XuiMessage_82A661E0(message, kSetTeletypeMessage);
    XuiObject_XuiMessageSetData(message, data, sizeof(int32_t));
    *data = count;
}

// 0x823B3E38. Message 0x80E, with the value as its data.
void WorldHook4_util_helper_823B3E38(XuiMessage* message, int32_t* data, int32_t value)
{
    XuiObject_XuiMessage_82A661E0(message, kMessage80E);
    XuiObject_XuiMessageSetData(message, data, sizeof(int32_t));
    *data = value;
}

// 0x823B4020. Sends the control's outer object message 0x80E with the value.
int32_t WorldHook4_util_823B4020(void* control, int32_t value)
{
    int32_t data[4];
    XuiMessage message;
    WorldHook4_util_helper_823B3E38(&message, data, value);
    return XuiSendMessage(XuiGetOuter(control), &message);
}

// 0x823B3F58
int32_t HtmlControl_GetExtents(void* control, int32_t* extents)
{
    int32_t data[4];
    XuiMessage message;
    SpeechBubble_XuiMessage(&message, data);
    const int32_t result = XuiSendMessage(XuiGetOuter(control), &message);
    if (result < 0)
        return result;
    std::memcpy(extents, data, sizeof(data));
    return 0;
}

// 0x823B3FD8
int32_t HtmlControl_SetTeletype(void* control, int32_t count)
{
    int32_t data[4];
    XuiMessage message;
    SpeechBubble_XuiMessage_823B3EC0(&message, data, count);
    return XuiSendMessage(XuiGetOuter(control), &message);
}

// 0x823B4258
void SpeechBubble_SetTyping(SpeechBubble* bubble, const SpeechBubbleText* text, const SpeechBubbleTyping* typing)
{
    if (text->text)
    {
        bubble->startStepDelay = typing->startStepDelay;
        bubble->isTyping = 0;
        bubble->growsToText = typing->growsToText;
        bubble->startEraseDelay = typing->startEraseDelay;
        bubble->stepDelay = 0.0f;
        bubble->eraseDelay = 0.0f;
        bubble->typeFraction = typing->typeFraction;
        SpeechBubble_SetText(bubble, text->text, 1, 1);
    }
    bubble->isSetUp = 1;
}

// 0x823B42D8. Sets the text in a speech style.
int32_t SpeechBubble_ShowSpeech(SpeechBubble* bubble, const char16_t* text)
{
    HtmlText_Build(&bubble->text, text, 0, 1, UseBigSpeech() ? Style_SpeechBig : Style_Speech);
    ShowBuiltText(bubble);
    XuiHtmlInfo info;
    XuiHtmlControl_GetInfo(bubble->object, &info);
    return info.maxScroll;
}

// 0x823B43D0. Sets the text in a speech style, or else the big or small info one.
int32_t SpeechBubble_SetText(SpeechBubble* bubble, const char16_t* text, int32_t speech, int32_t big)
{
    int32_t style;
    if (speech)
        style = UseBigSpeech() ? Style_SpeechBig : Style_Speech;
    else
        style = big ? Style_InfoBig : Style_InfoSmall;
    HtmlText_Build(&bubble->text, text, 0, 1, style);
    return ShowBuiltText(bubble);
}

// 0x823B44D0. Each time the delay runs out, types a step of the rest of the text, or takes a step back.
void SpeechBubble_Update(SpeechBubble* bubble, float frameTime)
{
    if (!bubble->hasExtents)
    {
        int32_t extents[4];
        HtmlControl_GetExtents(bubble->object, extents);
        bubble->lineHeight = kLineHeight;
        bubble->unk1038 = extents[3];
        XuiHtmlControl_SetLineHeight(bubble->object, kLineHeight);
        bubble->hasExtents = 1;
        bubble->unk103C = extents[1];
    }
    if (!bubble->isTyping)
        return;
    bubble->stepDelay -= frameTime;
    if (bubble->stepDelay >= 0.0f)
        return;

    const bool back = bubble->eraseDelay < 0.0f;
    XuiHtmlInfo info;
    XuiHtmlControl_GetInfo(bubble->object, &info);
    const float total = static_cast<float>(info.maxScroll);
    const float shown = bubble->shownCharacters;
    const float rest = total - shown;
    float step = bubble->typeFraction * (back ? shown : rest);
    if (step < kMinStep)
        step = kMinStep;

    bool finished = false;
    if (rest > kEndMargin && !back)
    {
        bubble->shownCharacters = shown + step;
        finished = bubble->shownCharacters > total;
    }
    else
    {
        bubble->eraseDelay -= frameTime;
        if (!back)
        {
            finished = true;
        }
        else
        {
            bubble->shownCharacters = shown - step;
            if (bubble->shownCharacters < kEndMargin)
            {
                bubble->isErased = 1;
                bubble->isTyped = 0;
                bubble->shownCharacters = 0.0f;
                bubble->stepDelay = bubble->startStepDelay;
                bubble->eraseDelay = bubble->startEraseDelay;
            }
        }
    }
    if (finished)
    {
        bubble->shownCharacters = total;
        bubble->allowsPrompt = 1;
        bubble->isTyped = 1;
        bubble->isErased = 0;
    }
    HtmlControl_SetTeletype(bubble->object, static_cast<int32_t>(bubble->shownCharacters));
}
