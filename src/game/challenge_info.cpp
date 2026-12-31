#include "game/challenge_info.h"

#include <memory>
#include <string>

#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/string_util.h"
#include "game/achievements.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/entity.h"
#include "game/ingame_scenes.h"
#include "game/localization.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/world_challenges.h"
#include "game/worlds.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);
constexpr int32_t kChallengeInfoScene = 55;
constexpr int32_t kChallengeInfoDLCScene = 56;
constexpr uint32_t kKeySize = 64;
constexpr int32_t kTextSize = 2048;
constexpr int32_t kNameSize = 80;
constexpr uint32_t kScoreSize = 32;
constexpr int32_t kRatings = 3;
constexpr int32_t kRankByTime = 0;
constexpr int32_t kRankByScore = 1;
constexpr float kCounterTimeScale = 0.0001f; // a time counter holds ten-thousandths of a second
constexpr float kFadePerSecond = 2.0f;
constexpr const char* kSection = "challengeinfo"; // off_82D8C00C[0]

template <typename Scene, typename... Args>
int32_t CreateScene(void* object, void** instance, Args... args)
{
    *instance = nullptr;
    auto* const scene = new Scene(args...);
    if (!scene)
        return kEOutOfMemory;
    scene->object = object;
    *instance = scene;
    return 0;
}

// The first type 1 record, or null at a type 0 record that ends the list.
const ChallengeGameRecord* FindChallengeRecord(const ChallengeGameRecord* record)
{
    for (; record; record = reinterpret_cast<const ChallengeGameRecord*>(
                       reinterpret_cast<const uint8_t*>(record) + record->size))
    {
        if (!record->type)
            break;
        if (record->type == 1)
            return record;
    }
    return nullptr;
}

// The first player's game flag; 0 is never set.
bool FirstHasFlag(int32_t flag)
{
    if (!flag)
        return false;
    const auto bit = static_cast<uint32_t>(flag);
    return (g_session.players[0]->flags->data[bit >> 3] & (1u << (bit & 7))) != 0;
}

// The Xbox prints "<section>_<text>" into 64 bytes with "%s_%ls"; the texts are ASCII, narrowed one by one here.
void LocalizeText(void* element, char16_t* text)
{
    std::string key = std::string(kSection) + "_";
    for (const char16_t* c = XuiTextElement_GetText(element); *c; ++c)
        key += static_cast<char>(*c);
    if (key.size() > kKeySize - 1)
        key.resize(kKeySize - 1);
    GameText_GetIngame(key.c_str(), text, kTextSize, 1);
    XuiTextElement_SetText(element, text);
    text[0] = 0;
}

// Lights the ratings the first player has and shows the best of the highest one; every other rating icon shrinks
// to nothing. Inlined in both scenes on the Xbox, which doesn't check the type 1 record was found.
void ShowRatings(const ChallengeGameRecord* records, bool skip, void* const* icons, void* best,
                 void* const* ratings)
{
    int32_t rated = -1;
    if (!skip)
    {
        if (FirstHasFlag(WorldChallenges_FindNotesFlag(records)))
        {
            rated = 0;
            XuiElementSetOpacity(icons[0], 1.0f);
        }
        if (FirstHasFlag(WorldChallenges_FindJiggyFlag(records)))
        {
            rated = 1;
            XuiElementSetOpacity(icons[1], 1.0f);
        }
        if (FirstHasFlag(WorldChallenges_FindTrophyFlag(records)))
        {
            rated = 2;
            XuiElementSetOpacity(icons[2], 1.0f);
        }
        const int32_t counter = rated > -1 ? WorldChallenges_FindGameCounter(FindChallengeRecord(records)->bestResultCounterName) : 0;
        if (counter)
        {
            const ChallengeGameRecord* const record = FindChallengeRecord(records);
            const auto value = static_cast<uint32_t>(g_session.players[0]->counters[counter]);
            char16_t score[kScoreSize] = {};
            if (record->rankMode == kRankByTime)
            {
                // With timeLimit set the counter is what's left of it.
                float seconds = static_cast<float>(value) * kCounterTimeScale;
                if (record->timeLimit != 0.0f)
                    seconds = record->timeLimit - seconds;
                char time[kScoreSize] = "";
                String_AppendTimeMinSec(time, sizeof(time), seconds, 0);
                WString_Printf(score, kScoreSize, u"%hs", time);
            }
            else if (record->rankMode == kRankByScore)
            {
                WString_Printf(score, kScoreSize, u"%u", value);
            }
            XuiTextElement_SetText(best, score);
        }
    }
    for (int32_t i = 0; i < kRatings; ++i)
    {
        if (rated != i)
            XuiElementSetBounds(ratings[i], 0.0f, 0.0f);
    }
}
} // namespace

ChallengeInfo::ChallengeInfo(int32_t sceneIndex) : UIScene(sceneIndex)
{
}

ChallengeInfoDLC::ChallengeInfoDLC() : ChallengeInfo(kChallengeInfoDLCScene)
{
}

// 0x825AB280
int32_t ChallengeInfo_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<ChallengeInfo>(object, instance, kChallengeInfoScene);
}

// 0x825AB330 is ChallengeInfo's deleting dtor, ChallengeInfoDLC's too: UIScene's, then Mem_Free.

// 0x825AB388. Fills the box with the challenge's world, name and style and, unless the params skip them, the ratings.
int32_t ChallengeInfo::OnInit(const void* data)
{
    const auto* const params = static_cast<const ChallengeInfoParams*>(data);
    XuiElementGetChildById(object, u"ChallengeInfoBox", &infoBox);
    XuiElementGetChildById(object, u"WorldName", &worldNameText);
    XuiElementGetChildById(object, u"GameName", &gameNameText);
    XuiElementGetChildById(object, u"GameStyle", &gameStyleText);
    XuiElementGetChildById(object, u"BestTimeText", &bestTimeText);
    XuiElementGetChildById(object, u"BestTimeTitleText", &bestTimeTitleText);
    XuiElementGetChildById(object, u"NotesIcon", &notesIcon);
    XuiElementGetChildById(object, u"JiggyIcon", &jiggyIcon);
    XuiElementGetChildById(object, u"TTIcon", &timeTrophyIcon);
    XuiElementGetChildById(object, u"RatingNotesIcon", &ratingNotesIcon);
    XuiElementGetChildById(object, u"RatingJiggyIcon", &ratingJiggyIcon);
    XuiElementGetChildById(object, u"RatingTTIcon", &ratingTimeTrophyIcon);
    usesSceneStacks = 0;
    entity = params->entity;
    extraHeight = params->extraHeight;
    XuiSend_XM_GET_BOUNDS(infoBox, &halfWidth, &halfHeight);
    halfWidth *= 0.5f;
    halfHeight *= 0.5f;
    opacity = 1.0f;

    auto text = std::make_unique<char16_t[]>(kTextSize);
    LocalizeText(bestTimeTitleText, text.get());
    LocalizeText(bestTimeText, text.get());
    const auto* const records = static_cast<const ChallengeGameRecord*>(Asset_Get(params->gameRecords, 1));
    GameText_GetChallenge(FindChallengeRecord(records)->worldNameKey, worldName, kNameSize, 1);
    GameText_GetChallenge(FindChallengeRecord(records)->nameKey, gameName, kNameSize, 1);
    GameText_GetChallenge(FindChallengeRecord(records)->styleKey, gameStyle, kNameSize, 1);
    XuiTextElement_SetText(worldNameText, worldName);
    XuiTextElement_SetText(gameNameText, gameName);
    XuiTextElement_SetText(gameStyleText, gameStyle);
    void* const icons[kRatings] = {notesIcon, jiggyIcon, timeTrophyIcon};
    void* const ratings[kRatings] = {ratingNotesIcon, ratingJiggyIcon, ratingTimeTrophyIcon};
    ShowRatings(records, params->skipsRatings != 0, icons, bestTimeText, ratings);
    if (records)
        Asset_Release(const_cast<ChallengeGameRecord*>(records));
    return 1;
}

// 0x825AB958. Keeps the box over its entity, inside the 90% safe area, fading in while it's on screen and out while
// it isn't.
void ChallengeInfo::Update(float frameTime)
{
    if (!entity)
        return;
    XuiSend_XM_GET_BOUNDS(infoBox, &halfWidth, &halfHeight);
    halfWidth *= 0.5f;
    halfHeight *= 0.5f;
    const ActorBody* const body = entity->body;
    Vec4 point = entity->position;
    point.y += body->entity->modelScale * body->height * body->entity->scaleY + extraHeight;
    float screen[4] = {};
    int32_t visible = 0;
    float fade;
    if (Viewport_ProjectToScreen(&point.x, screen, &visible, 0, 0, 1.0f, 1.0f, 0.0f, 0) && visible)
    {
        float x = screen[0];
        if (screen[0] - halfWidth < g_safeAreas.left90)
            x = halfWidth + g_safeAreas.left90;
        else if (halfWidth + screen[0] > g_safeAreas.right90)
            x = g_safeAreas.right90 - halfWidth;
        float y = screen[1];
        if (screen[1] - halfHeight < g_safeAreas.top90)
            y = halfHeight + g_safeAreas.top90;
        else if (halfHeight + screen[1] > g_safeAreas.bottom90)
            y = g_safeAreas.bottom90 - halfHeight;
        Vec4 position{};
        position.x = x - halfWidth - Layout_MenuCanvasLeft();
        position.y = y - halfHeight;
        XuiElement_SetPositionFromHandle(object, &position);
        fade = frameTime * kFadePerSecond + opacity;
        if (1.0f - fade < 0.0f)
            fade = 1.0f;
    }
    else
    {
        fade = opacity - frameTime * kFadePerSecond;
        if (-fade >= 0.0f)
            fade = 0.0f;
    }
    opacity = fade;
    XuiElementSetOpacity(object, fade);
}

void* ChallengeInfo::SaveState()
{
    return UIScene_SaveSceneIndex(this);
}

// 0x825ABB38
int32_t ChallengeInfoDLC_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<ChallengeInfoDLC>(object, instance);
}

// 0x825ABC08. ChallengeInfo's, then the DLC's own row: the style and the ratings from the params' dlcRecords.
int32_t ChallengeInfoDLC::OnInit(const void* data)
{
    if (!ChallengeInfo::OnInit(data))
        return 0;
    const auto* const params = static_cast<const ChallengeInfoParams*>(data);
    XuiElementGetChildById(object, u"GameStyle1", &dlcGameStyleText);
    XuiElementGetChildById(object, u"BestTimeText1", &dlcBestTimeText);
    XuiElementGetChildById(object, u"BestTimeTitleText1", &dlcBestTimeTitleText);
    XuiElementGetChildById(object, u"NotesIcon1", &dlcNotesIcon);
    XuiElementGetChildById(object, u"JiggyIcon1", &dlcJiggyIcon);
    XuiElementGetChildById(object, u"TTIcon1", &dlcTimeTrophyIcon);
    XuiElementGetChildById(object, u"RatingNotesIcon1", &dlcRatingNotesIcon);
    XuiElementGetChildById(object, u"RatingJiggyIcon1", &dlcRatingJiggyIcon);
    XuiElementGetChildById(object, u"RatingTTIcon1", &dlcRatingTimeTrophyIcon);
    ChallengeInfoDLC_c_LocalizeTexts(this);
    const auto* const records = static_cast<const ChallengeGameRecord*>(Asset_Get(params->dlcRecords, 1));
    GameText_GetChallenge(FindChallengeRecord(records)->styleKey, gameStyle, kNameSize, 1);
    XuiTextElement_SetText(dlcGameStyleText, gameStyle);
    void* const icons[kRatings] = {dlcNotesIcon, dlcJiggyIcon, dlcTimeTrophyIcon};
    void* const ratings[kRatings] = {dlcRatingNotesIcon, dlcRatingJiggyIcon, dlcRatingTimeTrophyIcon};
    ShowRatings(records, params->skipsRatings != 0, icons, dlcBestTimeText, ratings);
    if (records)
        Asset_Release(const_cast<ChallengeGameRecord*>(records));
    return 1;
}

// 0x825AC008
void ChallengeInfoDLC_c_LocalizeTexts(ChallengeInfoDLC* scene)
{
    auto text = std::make_unique<char16_t[]>(kTextSize);
    LocalizeText(scene->dlcBestTimeTitleText, text.get());
    LocalizeText(scene->dlcBestTimeText, text.get());
}
