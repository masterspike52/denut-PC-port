#pragma once

#include <cstdint>

#include "game/app.h"

struct SpeechBubble;

// The LoadingTips scene (scene 101, vtable 0x8214D778), 2272 bytes on the Xbox: a speech bubble with a new tip
// every ten seconds while a level loads. Offsets are the Xbox's.
struct LoadingTips : UIScene
{
    LoadingTips(); // 0x82565B38
    ~LoadingTips() override; // 0x82565C28, its deleting form
    int32_t OnInit(const void* data) override; // 0x82565C90

    uint8_t unkB1[0xF];
    void* tipsText = nullptr;             // 0xC0, "tipsText"
    void* loadingText = nullptr;          // 0xC4, "loadingText"
    void* onlineNotice = nullptr;         // 0xC8, "onlineNotice"
    float nextTipTime = 0.0f;             // 0xCC, counts down to the next tip
    SpeechBubble* speechBubble = nullptr; // 0xD0, its speech bubble
    char16_t tipPrefix[256] = {};         // 0xD4, "loadingtip_prefix"
    char16_t tipPostfix[256] = {};        // 0x2D4, "loadingtip_postfix"
    char16_t noticePrefix[256] = {};      // 0x4D4, "onlinenotice_prefix"
    char16_t noticePostfix[256] = {};     // 0x6D4, "onlinenotice_postfix"
    uint8_t unk8D4[0xC];
};

int32_t LoadingTips_CreateInstance(void* object, void** instance); // 0x82565AB8
// The "XuiClass_SpeechBubble" instance of the object.
SpeechBubble* SpeechBubble_FromObject(void* object); // 0x82565A40

extern void* g_speechBubbleClass;     // the XuiClass_SpeechBubble class
extern void* g_speechBubbleBaseClass; // the XuiHtmlControl class, with it
