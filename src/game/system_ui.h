#pragma once

#include <cstdint>

#include "game/achievements.h"

struct NotifyNode;
struct Profile;

using KeyboardCallback = void (*)(bool success, void* data);

// What SystemUI_ShowKeyboard fills for system UI state 2.
struct SystemKeyboardRequest
{
    Profile* profile;          // 0x00, whose pad index the keyboard is shown to
    uint32_t flags;            // 0x04, flags, always 0
    char16_t defaultText[256]; // 0x08, default text
    char16_t title[256];       // 0x208, title
    char16_t description[256]; // 0x408, description
    char16_t* result;          // 0x608, result
    int32_t resultLength;      // 0x60C, result length
    KeyboardCallback callback; // 0x610, called once state 3 finishes
    void* callbackData;        // 0x614
};

// What DlcCorrupt_OnYes fills before entering system UI state 6.
struct MarketplaceRequest // 0x82DE89C0
{
    Profile* profile;          // 0x00
    int32_t entryPoint;        // 0x04
    int32_t offerIdHigh;       // 0x08, -1
    int32_t offerIdLow;        // 0x0C
    int32_t contentCategories; // 0x10, -1
};

extern int32_t g_systemUIState; // 0x82DE8340
extern MarketplaceRequest g_marketplaceRequest;
extern int32_t g_systemUIBlockers;        // blocking bits: 1 from state 6, 2 from state 2, 4 from state 4
extern int32_t g_systemUIOpenCount;       // times state 1 has been entered and not left
extern uint8_t g_systemUIPausedGameplay;  // set when entering state 1 paused the game
extern NotifyNode* g_systemUINotifyNode; // 0x82DE8350
extern XOverlapped g_keyboardOverlapped; // the keyboard's
extern SystemKeyboardRequest g_keyboardRequest;

void SystemUI_OnNotify(const uint32_t* param); // 0x822847B8
void SystemUI_SetState(int32_t state);         // 0x82284810
void SystemUI_ShowKeyboard(Profile* profile, const char16_t* defaultText, const char16_t* title,
                           const char16_t* description, char16_t* result, int32_t length, KeyboardCallback callback,
                           void* data); // 0x82284718
void SystemUI_Update();                 // 0x8226F7C8
