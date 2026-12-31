#pragma once

#include <cstddef>
#include <cstdint>

#include "game/html_text.h"

struct XuiMessage;

// The "XuiClass_SpeechBubble" control on "XuiHtmlControl" (vtable 0x82120AC8), 4216 bytes on the Xbox: types its
// HTML text out a character at a time. Offsets in comments are the Xbox's.
struct SpeechBubble
{
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    SpeechBubble();                                     // 0x823B40C8
    virtual int32_t ObjectProc(XuiMessage* message);    // UIScene's 0x823AF840, HandleMessage
    virtual int32_t HandleMessage(XuiMessage* message); // 0x823B4068
    virtual ~SpeechBubble();                            // 0x823B41F0, its deleting form 0x823B41A0

    void* object;        // 0x04, its HTML control
    HtmlTextBuffer text; // 0x08, the text HtmlText_Build makes
    int32_t unk1038;     // 0x1038, the last extents word
    int32_t unk103C;     // 0x103C, the second extents word
    int32_t lineHeight;  // 0x1040, the line height
    int32_t isSetUp;     // 0x1044, set once SpeechBubble_SetTyping ran
    int32_t hasExtents;    // 0x1048, set once the extents are read
    float typeFraction;    // 0x104C, how much of the rest each step types, as a fraction
    int32_t isTyping;      // 0x1050, typing only runs while it's set
    float stepDelay;       // 0x1054, the delay before the next step
    float eraseDelay;      // 0x1058, while negative the text is taken back instead
    float startStepDelay;  // 0x105C, stepDelay again once the text is all taken back
    float startEraseDelay; // 0x1060, eraseDelay again then
    int32_t isErased;      // 0x1064, set once the text is all taken back
    int32_t isTyped;       // 0x1068, set once it's all typed
    int32_t allowsPrompt;  // 0x106C, likewise, and left set
    int32_t growsToText;   // 0x1070, a copy of its dialog scene's
    float shownCharacters; // 0x1074, the characters shown
};

// The text SpeechBubble_SetTyping starts a bubble on; only text is read.
struct SpeechBubbleText
{
    int32_t unk00;
    int32_t unk04;        // 0x04
    const char16_t* text; // 0x08, the text, or null to leave it
    int32_t unk0C;        // 0x0C
};

// How a bubble types, as SpeechBubble_SetTyping takes it.
struct SpeechBubbleTyping
{
    float typeFraction;    // 0x00, the bubble's, as the rest
    float startStepDelay;  // 0x04
    float startEraseDelay; // 0x08
    int32_t growsToText;   // 0x0C
};

extern int32_t g_speechBubbleCount; // how many bubbles there are
int32_t XuiClass_SpeechBubble_CreateInstance(void* object, void** instance);            // 0x823AF0D8
void XuiMessage_InitGetExtents(XuiMessage* message, int32_t* extents);                    // 0x823B3E88
void XuiMessage_InitSetTeletype(XuiMessage* message, int32_t* data, int32_t count); // 0x823B3EC0
void XuiMessage_InitSetRevealedLength(XuiMessage* message, int32_t* data, int32_t value); // 0x823B3E38
int32_t HtmlControl_SetRevealedLength(void* control, int32_t value);  // 0x823B4020, sends the control message 0x80E
int32_t HtmlControl_GetExtents(void* control, int32_t* extents); // 0x823B3F58, four words
int32_t HtmlControl_SetTeletype(void* control, int32_t count);   // 0x823B3FD8, the characters to show
void SpeechBubble_Update(SpeechBubble* bubble, float frameTime); // 0x823B44D0
// With a text, sets the typing up and shows the text in a speech style; either way marks the bubble set up.
void SpeechBubble_SetTyping(SpeechBubble* bubble, const SpeechBubbleText* text,
                            const SpeechBubbleTyping* typing); // 0x823B4258
int32_t SpeechBubble_ShowSpeech(SpeechBubble* bubble, const char16_t* text); // 0x823B42D8, how far the text scrolls
int32_t SpeechBubble_SetText(SpeechBubble* bubble, const char16_t* text, int32_t speech, int32_t big); // 0x823B43D0
// The first player's setting when they have made one, else whether the display is standard definition.
bool SpeechBubble_IsSpeechBig();
void SpeechBubble_SetSpeechBig(bool isBig); // keeps it in their game; the next line said has it
