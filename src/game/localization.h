#pragma once

#include <cstdint>
#include <map>
#include <string>

#include "core/asset_id.h"

constexpr int kLanguageNameSize = 128;

// A loctext asset and the section its keys are looked up in; 36 bytes on the Xbox.
struct LocTextReader
{
    void* data;       // 0x00, the loctext asset
    char section[32]; // 0x04
};

// GameText_Open opens them all from the named loctext assets.
extern int32_t g_gameText;                // 0x82E19C30, set once the readers are open
extern LocTextReader g_challengeText;     // "challenge_loctext", section "challenge"
extern LocTextReader g_dlcChallengeText;  // "dlc_challenge_loctext", section "challenge"
extern LocTextReader g_ingameText;        // "ingame_loctext", section "ingame"
extern LocTextReader g_dlcIngameText;     // "dlc_ingame_loctext", section "ingame"
extern LocTextReader g_vehicleText;       // "vehicle_loctext", section "vehicle"
extern LocTextReader g_dlcVehicleText;    // "dlc_vehicle_loctext", section "vehicle"
extern LocTextReader g_blockText;         // "vehicleblock_loctext", section "block"
extern LocTextReader g_buttonMenuText;    // "buttonmenu_loctext", section "buttonmenu"
extern LocTextReader g_dlcButtonMenuText; // "dlc1_buttonmenu_loctext", section "dlc1buttonmenu", when present
extern LocTextReader g_multiplayerText;   // "mpfrontend_loctext", section "frontend"
extern LocTextReader g_liveChallengeText; // "dlc_livechallenges_loctext", no section
extern LocTextReader g_frontEndText;      // "frontend_loctext", section "frontend"
extern LocTextReader g_dlcFrontEndText;   // "dlc_frontend_loctext", section "frontend"
extern LocTextReader g_klungosDlcText;    // "klungosdlc_loctext", section "ingame"

void LocTextReader_Open(LocTextReader* reader, const AssetId* id, const char* section); // 0x825D7E98
bool LocTextReader_Get(LocTextReader* reader, const char* key, char16_t* out, int32_t capacity,
                       int32_t uppercase); // 0x825D7F28
bool LocText_LookUpPrefixed(void* data, const char* section, const char* key, char16_t* out, int32_t capacity,
                            int32_t uppercase); // 0x82363168
void GameText_Open();                                                                     // 0x824F9CF0
bool GameText_GetButtonMenu(const char* key, char16_t* out, int32_t capacity, int32_t uppercase); // 0x824FA110
bool GameText_GetIngame(const char* key, char16_t* out, int32_t capacity, int32_t uppercase);     // 0x824F9F20
bool GameText_GetVehicle(const char* key, char16_t* out, int32_t capacity);                // 0x824FA0A8
bool GameText_GetFrontEnd(const char* key, char16_t* out, int32_t capacity, int32_t uppercase);  // 0x824FA180
bool GameText_GetChallenge(const char* key, char16_t* out, int32_t capacity, int32_t uppercase); // 0x824F9F90

// A view of a loctext asset's string table, built on the stack by LocTextReader_LookUp.
struct LocTextView
{
    const uint8_t* tableHeader; // 0x00, the table's header
    const uint8_t* records;     // 0x04, its 6-byte records: a u16 id, then the string's offset in characters
    const char16_t* strings;    // 0x08, the strings
    uint32_t isDisabled;        // 0x0C, nonzero makes every lookup empty
    uint32_t unk10;             // 0x10
};

// Per key, text per language index; nothing in the game adds to it.
extern std::map<std::string, std::map<uint32_t, std::u16string>> g_fallbackStrings; // 0x82E1BE20

uint16_t LocTextReader_HashName(const char* name);                     // 0x82A03BA0
const char16_t* LocTextReader_FindString(const LocTextView* view, uint32_t id); // 0x82363C20
std::u16string LocTextMap_GetLanguageString(const std::string& key);   // 0x823AA790
// 0x82363A50
bool LocTextReader_LookUp(void* data, const char* key, char16_t* out, int32_t capacity, int32_t uppercase);

extern char g_languageName[kLanguageNameSize]; // 0x82D99F68, "not set" until Localization_Init
extern char g_locTextDir[kLanguageNameSize];   // 0x82D99FE8, "loctext\<language>\"
extern int32_t g_languageIndex;                // 0x82D9A068

void Localization_BuildTextDir(); // 0x82363030
void Localization_Init(uint32_t language, uint32_t locale, uint32_t region); // 0x82363288

struct XSystemTime;
// The date as "D/M/Y" into 32 characters: language 1 puts the month first and 8 to 11 the year.
void String_FormatDate(char* out, const XSystemTime* date); // 0x82334068
