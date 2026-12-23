#include "game/localization.h"

#include <bit>
#include <cstdlib>
#include <cstring>
#include <string>

#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/string_util.h"
#include "game/asset_handlers.h"
#include "game/content_albums.h"
#include "game/engine.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "platform/platform.h"

char g_languageName[kLanguageNameSize] = "not set";
char g_locTextDir[kLanguageNameSize] = "loctext\\";
int32_t g_languageIndex;

int32_t g_gameText;
LocTextReader g_challengeText;     // 0x82E19C34
LocTextReader g_dlcChallengeText;  // 0x82E19C58
LocTextReader g_ingameText;        // 0x82E19C7C
LocTextReader g_dlcIngameText;     // 0x82E19CA0
LocTextReader g_vehicleText;       // 0x82E19CC4
LocTextReader g_dlcVehicleText;    // 0x82E19CE8
LocTextReader g_blockText;         // 0x82E19D0C
LocTextReader g_buttonMenuText;    // 0x82E19D30
LocTextReader g_dlcButtonMenuText; // 0x82E19D54
LocTextReader g_multiplayerText;   // 0x82E19D78
LocTextReader g_liveChallengeText; // 0x82E19D9C
LocTextReader g_frontEndText;      // 0x82E19DC0
LocTextReader g_dlcFrontEndText;   // 0x82E19DE4
LocTextReader g_klungosDlcText;    // 0x82E19E08

std::map<std::string, std::map<uint32_t, std::u16string>> g_fallbackStrings; // 0x82E1BE20

namespace
{
// XDK XC_LANGUAGE_* values.
enum Language : uint32_t
{
    Language_English = 1,
    Language_Japanese,
    Language_German,
    Language_French,
    Language_Spanish,
    Language_Italian,
    Language_Korean,
    Language_TChinese,
    Language_Portuguese,
    Language_SChinese,
    Language_Polish,
    Language_Russian,
};

// XDK XC_LOCALE_* values that pick a language on their own.
enum Locale : uint32_t
{
    Locale_CzechRepublic = 9,
    Locale_Hungary = 16,
    Locale_Netherlands = 23,
    Locale_Norway = 25,
    Locale_SlovakRepublic = 29,
    Locale_Sweden = 32,
    Locale_GreatBritain = 35,
};

struct LanguageChoice
{
    const char* name;
    int32_t index;
};

// The shipped code inlines a truncating copy of the name in each case.
LanguageChoice ChooseLanguage(uint32_t language, uint32_t locale, uint32_t region)
{
    switch (locale)
    {
    case Locale_CzechRepublic:
    case Locale_SlovakRepublic:
        return {"czech", 16};
    case Locale_Hungary:
        return {"hungarian", 17};
    case Locale_Netherlands:
        return {"dutch", 14};
    case Locale_Norway:
        return {"norwegian", 13};
    case Locale_Sweden:
        return {"swedish", 12};
    default:
        break;
    }

    switch (language)
    {
    case Language_English:
        if (region == 2 || region == 3 || locale == Locale_GreatBritain)
            return {"english", 0};
        return {"englishus", 1};
    case Language_Japanese:
        return {"japanese", 11};
    case Language_German:
        return {"german", 3};
    case Language_French:
        return {"french", 2};
    case Language_Spanish:
        return {"spanish", 4};
    case Language_Italian:
        return {"italian", 6};
    case Language_Korean:
        return {"korean", 8};
    case Language_TChinese:
        return {"tradchinese", 9};
    case Language_Portuguese:
        return {"portuguese", 7};
    case Language_SChinese:
        return {"simpchinese", 10};
    case Language_Polish:
        return {"polish", 15};
    case Language_Russian:
        return {"russian", 18};
    default:
        return {"english", 0};
    }
}

constexpr int32_t kKeyLength = 2048;
constexpr int32_t kFullKeyLength = 256;

// The game's inlined random number: an LCG step, its low 23 bits as a float in [0, 1).
float RandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    return std::bit_cast<float>((g_randomSeed & 0x7FFFFFu) | 0x3F800000u) - 1.0f;
}

bool IsKeyChar(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

constexpr char16_t kEmptyText[1] = {}; // unk_82106F10
constexpr uint32_t kTableRecordSize = 6;

uint32_t ReadU32(const uint8_t* bytes)
{
    uint32_t value;
    std::memcpy(&value, bytes, sizeof(value));
    return value;
}

uint16_t ReadU16(const uint8_t* bytes)
{
    uint16_t value;
    std::memcpy(&value, bytes, sizeof(value));
    return value;
}

// As _wcsupr_s in the C locale.
void UppercaseText(char16_t* text, int32_t capacity)
{
    for (int32_t i = 0; i < capacity && text[i]; ++i)
    {
        if (text[i] >= u'a' && text[i] <= u'z')
            text[i] = static_cast<char16_t>(text[i] - (u'a' - u'A'));
    }
}
} // namespace

// 0x82A03BA0
uint16_t LocTextReader_HashName(const char* name)
{
    uint16_t hash = 0;
    for (; *name; ++name)
        hash = static_cast<uint16_t>(hash * 33 + static_cast<signed char>(*name));
    return hash;
}

// 0x82363C20. A binary search of the records by id; a missing id gives the empty string.
const char16_t* LocTextReader_FindString(const LocTextView* view, uint32_t id)
{
    if (!view || view->isDisabled)
        return kEmptyText;

    const uint8_t* low = view->records;
    uint32_t count = ReadU32(view->tableHeader + 4);
    const uint8_t* high = low + kTableRecordSize * count - kTableRecordSize;
    const uint8_t* found = nullptr;
    while (low <= high)
    {
        const uint32_t half = count >> 1;
        if (!half)
        {
            if (count && ReadU16(low) == id)
                found = low;
            break;
        }

        const uint32_t middle = (count & 1) ? half : half - 1;
        const uint8_t* record = low + kTableRecordSize * middle;
        const int32_t difference = static_cast<int32_t>(id) - ReadU16(record);
        if (difference == 0)
        {
            found = record;
            break;
        }
        if (difference > 0)
        {
            low = record + kTableRecordSize;
            count = half;
        }
        else
        {
            high = record - kTableRecordSize;
            count = (count & 1) ? half : half - 1;
        }
    }
    if (!found)
        return kEmptyText;
    return view->strings + ReadU32(found + 2);
}

// 0x823AA790. The key's text for the current language, or an empty string.
std::u16string LocTextMap_GetLanguageString(const std::string& key)
{
    const auto entry = g_fallbackStrings.find(key);
    if (entry == g_fallbackStrings.end())
        return {};
    const auto text = entry->second.find(static_cast<uint32_t>(g_languageIndex));
    if (text == entry->second.end())
        return {};
    return text->second;
}

// 0x82363A50. A name missing from the asset's records is looked up by its hash as the id.
bool LocTextReader_LookUp(void* data, const char* key, char16_t* out, int32_t capacity, int32_t uppercase)
{
    const auto* asset = static_cast<const LocTextAsset*>(data);
    const uint8_t* table = Caff_Pointer(asset->stringTable);

    LocTextView view{};
    view.tableHeader = table + ReadU32(table + 12);
    view.records = view.tableHeader + 8;
    view.strings = reinterpret_cast<const char16_t*>(view.records + kTableRecordSize * (ReadU32(view.tableHeader + 4) + 1));

    uint32_t id = LocTextReader_HashName(key);
    const auto* entries = reinterpret_cast<const LocTextEntry*>(Caff_Pointer(asset->entries));
    for (int32_t i = 0; i < asset->entryCount; ++i)
    {
        const auto* name = reinterpret_cast<const char*>(Caff_Pointer(entries[i].name));
        if (entries[i].nameHash == id && std::strcmp(key, name) == 0)
        {
            id = entries[i].stringId;
            break;
        }
    }

    const char16_t* text = LocTextReader_FindString(&view, id);
    if (*text)
    {
        WString_CopyS(out, static_cast<size_t>(capacity), text);
    }
    else
    {
        const std::u16string fallback = LocTextMap_GetLanguageString(key);
        if (fallback.empty())
        {
            *out = u'\0';
            return false;
        }
        WString_CopyS(out, static_cast<size_t>(capacity), fallback.c_str());
    }

    if (uppercase && static_cast<uint32_t>(g_languageIndex) < 2)
        UppercaseText(out, capacity);
    return true;
}

// 0x825D7E98. A section name of 32 characters or more is left empty, as the Xbox's strncpy_s leaves it.
void LocTextReader_Open(LocTextReader* reader, const AssetId* id, const char* section)
{
    reader->data = Asset_Get(id, 0);
    const size_t length = std::strlen(section);
    if (length < sizeof(reader->section))
        std::memcpy(reader->section, section, length + 1);
    else
        reader->section[0] = '\0';
}

// 0x825D7F28. A key of the form "name;N" looks up one of name1 to nameN at random.
bool LocTextReader_Get(LocTextReader* reader, const char* key, char16_t* out, int32_t capacity, int32_t uppercase)
{
    if (!reader->data || !key || !*key)
    {
        *out = u'\0';
        return false;
    }

    char name[kKeyLength];
    int32_t length = 0;
    while (length < kKeyLength && key[length] && key[length] != ';')
    {
        name[length] = key[length];
        ++length;
    }
    if (length == kKeyLength)
        name[kKeyLength - 1] = '\0';
    else
        name[length] = '\0';

    const char* lookup = key;
    char picked[kKeyLength];
    if (length < kKeyLength && key[length] == ';')
    {
        const int32_t count = std::atoi(&key[length + 1]);
        const float roll = RandomUnit();
        String_Printf(picked, sizeof(picked), "%s%i", name,
                      static_cast<int32_t>(roll * static_cast<float>(count) + 1.0f));
        lookup = picked;
    }
    return LocText_LookUpPrefixed(reader->data, reader->section, lookup, out, capacity, uppercase);
}

// 0x82363168. Drops the key's characters other than letters, digits and '_', then looks up "section__key".
bool LocText_LookUpPrefixed(void* data, const char* section, const char* key, char16_t* out, int32_t capacity,
                            int32_t uppercase)
{
    char filtered[kFullKeyLength];
    int32_t length = 0;
    for (const char* c = key; *c && length < kFullKeyLength - 1; ++c)
    {
        if (IsKeyChar(*c))
            filtered[length++] = *c;
    }
    filtered[length] = '\0';

    char full[kFullKeyLength];
    if (!*section)
        String_Printf(full, sizeof(full), "%s", filtered);
    else
        String_Printf(full, sizeof(full), "%s__%s", section, filtered);
    return LocTextReader_LookUp(data, full, out, capacity, uppercase);
}

// 0x824F9CF0. Opens every loctext reader once; the dlc1 button menu one only when its asset exists.
void GameText_Open()
{
    if (g_gameText)
        return;

    AssetId challenge, ingame, vehicle, vehicleBlock, buttonMenu, mpFrontEnd, frontEnd, dlc1ButtonMenu;
    AssetId dlcLiveChallenges, dlcIngame, dlcVehicle, dlcChallenge, dlcFrontEnd, klungosDlc;
    NamedAssets_Find("challenge_loctext", &challenge);
    NamedAssets_Find("ingame_loctext", &ingame);
    NamedAssets_Find("vehicle_loctext", &vehicle);
    NamedAssets_Find("vehicleblock_loctext", &vehicleBlock);
    NamedAssets_Find("buttonmenu_loctext", &buttonMenu);
    NamedAssets_Find("mpfrontend_loctext", &mpFrontEnd);
    NamedAssets_Find("frontend_loctext", &frontEnd);
    NamedAssets_Find("dlc1_buttonmenu_loctext", &dlc1ButtonMenu);
    NamedAssets_Find("dlc_livechallenges_loctext", &dlcLiveChallenges);
    NamedAssets_Find("dlc_ingame_loctext", &dlcIngame);
    NamedAssets_Find("dlc_vehicle_loctext", &dlcVehicle);
    NamedAssets_Find("dlc_challenge_loctext", &dlcChallenge);
    NamedAssets_Find("dlc_frontend_loctext", &dlcFrontEnd);
    NamedAssets_Find("klungosdlc_loctext", &klungosDlc);

    LocTextReader_Open(&g_challengeText, &challenge, "challenge");
    LocTextReader_Open(&g_klungosDlcText, &klungosDlc, "ingame");
    LocTextReader_Open(&g_ingameText, &ingame, "ingame");
    LocTextReader_Open(&g_vehicleText, &vehicle, "vehicle");
    LocTextReader_Open(&g_blockText, &vehicleBlock, "block");
    LocTextReader_Open(&g_buttonMenuText, &buttonMenu, "buttonmenu");
    if (dlc1ButtonMenu)
        LocTextReader_Open(&g_dlcButtonMenuText, &dlc1ButtonMenu, "dlc1buttonmenu");
    LocTextReader_Open(&g_dlcChallengeText, &dlcChallenge, "challenge");
    LocTextReader_Open(&g_dlcFrontEndText, &dlcFrontEnd, "frontend");
    LocTextReader_Open(&g_dlcIngameText, &dlcIngame, "ingame");
    LocTextReader_Open(&g_dlcVehicleText, &dlcVehicle, "vehicle");
    LocTextReader_Open(&g_multiplayerText, &mpFrontEnd, "frontend");
    LocTextReader_Open(&g_liveChallengeText, &dlcLiveChallenges, "");
    LocTextReader_Open(&g_frontEndText, &frontEnd, "frontend");
    g_gameText = 1;
}

// 0x824FA110. The button menu text, then the dlc1 one.
bool GameText_GetButtonMenu(const char* key, char16_t* out, int32_t capacity, int32_t uppercase)
{
    return LocTextReader_Get(&g_buttonMenuText, key, out, capacity, uppercase) ||
           LocTextReader_Get(&g_dlcButtonMenuText, key, out, capacity, uppercase);
}

// 0x824FA0A8. The vehicle text, then the dlc one.
bool GameText_GetVehicle(const char* key, char16_t* out, int32_t capacity)
{
    return LocTextReader_Get(&g_vehicleText, key, out, capacity, 1) ||
           LocTextReader_Get(&g_dlcVehicleText, key, out, capacity, 1);
}

// 0x824F9F20. The in-game text, then the dlc one.
bool GameText_GetIngame(const char* key, char16_t* out, int32_t capacity, int32_t uppercase)
{
    return LocTextReader_Get(&g_ingameText, key, out, capacity, uppercase) ||
           LocTextReader_Get(&g_dlcIngameText, key, out, capacity, uppercase);
}

// 0x824F9F90. The challenge text; then in a multiplayer game the live challenge text under "challenge__" and the key,
// then the dlc challenge text.
bool GameText_GetChallenge(const char* key, char16_t* out, int32_t capacity, int32_t uppercase)
{
    if (LocTextReader_Get(&g_challengeText, key, out, capacity, uppercase))
        return true;
    if (g_isOnline)
    {
        const std::string live = std::string("challenge__") + key;
        if (LocTextReader_Get(&g_liveChallengeText, live.c_str(), out, capacity, uppercase))
            return true;
    }
    return LocTextReader_Get(&g_dlcChallengeText, key, out, capacity, uppercase);
}

// 0x824FA180. The front end text, then the dlc one.
bool GameText_GetFrontEnd(const char* key, char16_t* out, int32_t capacity, int32_t uppercase)
{
    return LocTextReader_Get(&g_frontEndText, key, out, capacity, uppercase) ||
           LocTextReader_Get(&g_dlcFrontEndText, key, out, capacity, uppercase);
}

// 0x82363030
void Localization_BuildTextDir()
{
    String_CopyTruncated(g_locTextDir, kLanguageNameSize, "loctext\\");
    String_AppendTruncated(g_locTextDir, kLanguageNameSize, g_languageName);

    const size_t length = std::strlen(g_locTextDir);
    if (length + 1 < kLanguageNameSize)
    {
        g_locTextDir[length] = '\\';
        g_locTextDir[length + 1] = '\0';
    }
}

// 0x82363288
void Localization_Init(uint32_t language, uint32_t locale, uint32_t region)
{
    const LanguageChoice choice = ChooseLanguage(language, locale, region);
    String_CopyTruncated(g_languageName, kLanguageNameSize, choice.name);
    g_languageIndex = choice.index;
    Localization_BuildTextDir();

    char device[256];
    String_CopyTruncated(device, sizeof(device), "GAME:\\");
    char path[256];
    String_Printf(path, sizeof(path), "%s%s", device, g_locTextDir);

    // Any language but plain english falls back to it when its text folder is missing.
    if (std::strcmp(g_languageName, "english") == 0 || platform::DirectoryExists(path))
        return;

    String_CopyTruncated(g_languageName, kLanguageNameSize, "english");
    g_languageIndex = 0;
    Localization_BuildTextDir();
}

// 0x82334068
void String_FormatDate(char* out, const XSystemTime* date)
{
    constexpr size_t kDateSize = 32;
    const int day = date->day;
    const int month = date->month;
    const int year = date->year;
    if (g_languageIndex == 1)
        String_Printf(out, kDateSize, "%d/%d/%d", month, day, year);
    else if (g_languageIndex >= 8 && g_languageIndex <= 11)
        String_Printf(out, kDateSize, "%d/%d/%d", year, month, day);
    else
        String_Printf(out, kDateSize, "%d/%d/%d", day, month, year);
}
