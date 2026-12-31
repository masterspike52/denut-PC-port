#include "game/chal_score_time.h"

#include <bit>
#include <initializer_list>
#include <memory>

#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/entity_math.h"
#include "game/hud_draw.h"
#include "game/hud_indicators.h"
#include "game/ingame_view.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/replay_recorder.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kTextSize = 0x800;

constexpr uint32_t kFirstElement = 0xC0;
constexpr float kHalf = 0.5f;
constexpr uint32_t kWhite = 0xFFFFFFFFu;

// The element at the Xbox offset.
void* Element(const ChalScoreTime* scene, uint32_t offset)
{
    return scene->elements[(offset - kFirstElement) / 4];
}

void** Slot(ChalScoreTime* scene, uint32_t offset)
{
    return &scene->elements[(offset - kFirstElement) / 4];
}

void Show(const ChalScoreTime* scene, uint32_t offset, bool show)
{
    XuiElementSetShow(Element(scene, offset), show ? 1 : 0);
}

// An element OnInit looks up: its parent's offset (0 for the scene), its id and its own offset.
struct ChildEntry
{
    uint32_t parent;
    const char16_t* id;
    uint32_t offset;
};

constexpr uint32_t kTime = 0x130;
constexpr uint32_t kScore = 0x134;
constexpr uint32_t kRanking = 0x138;
constexpr uint32_t kMultiplayer = 0x13C;
constexpr uint32_t kMultiplayerNoScore = 0x140;
constexpr uint32_t kPointless = 0x144;

// In the Xbox's order.
constexpr ChildEntry kChildren[] = {
    {0, u"time", kTime},
    {0, u"score", kScore},
    {0, u"ranking", kRanking},
    {0, u"multiplayer", kMultiplayer},
    {0, u"multiplayernoscore", kMultiplayerNoScore},
    {0, u"pointlessCollecting", kPointless},
    {kTime, u"currentTime", 0xC8},
    {kTime, u"clockIcon", 0x160},
    {kTime, u"timeBack", 0x164},
    {kScore, u"currentScore", 0xC0},
    {kScore, u"targetScore", 0xC4},
    {kScore, u"currentScoreIcon", 0x150},
    {kScore, u"targetScoreIconJiggy", 0x154},
    {kScore, u"targetScoreIconToken", 0x158},
    {kScore, u"scoreIcon", 0x14C},
    {kScore, u"scoreBack", 0x168},
    {kScore, u"health", 0x15C},
    {kRanking, u"notesIcon", 0xF4},
    {kRanking, u"jiggyIcon", 0xF8},
    {kRanking, u"ttIcon", 0xFC},
    {kRanking, u"rankingBar", 0x104},
    {kRanking, u"rankingBarNotes", 0x108},
    {kRanking, u"rankingBarJiggy", 0x10C},
    {kRanking, u"rankingBarTT", 0x110},
    {kRanking, u"leftArrow", 0x114},
    {kRanking, u"rightArrow", 0x118},
    {kRanking, u"rankingArrow", 0x11C},
    {kRanking, u"rankingBack", 0x148},
    {kRanking, u"border", 0x100},
    {kMultiplayer, u"name1", 0xCC},
    {kMultiplayer, u"name2", 0xD0},
    {kMultiplayer, u"score1", 0xD4},
    {kMultiplayer, u"score2", 0xD8},
    {kMultiplayer, u"position1", 0xDC},
    {kMultiplayer, u"position2", 0xE0},
    {kMultiplayer, u"nameBack1", 0x120},
    {kMultiplayer, u"nameBack2", 0x124},
    {kMultiplayer, u"scoreBack", 0x16C},
    {kMultiplayerNoScore, u"name1", 0xE4},
    {kMultiplayerNoScore, u"name2", 0xE8},
    {kMultiplayerNoScore, u"position1", 0xEC},
    {kMultiplayerNoScore, u"position2", 0xF0},
    {kMultiplayerNoScore, u"nameBack1", 0x128},
    {kMultiplayerNoScore, u"nameBack2", 0x12C},
    {kMultiplayerNoScore, u"scoreBack", 0x170},
    {kPointless, u"pointlessBanjoScore", 0x174},
    {kPointless, u"pointlessGruntyScore", 0x178},
    {kPointless, u"pointlessTimer", 0x17C},
};
} // namespace

// 0x825AEA28
int32_t ChalScoreTime_c_CreateInstance(void* object, void** instance)
{
    constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);
    *instance = nullptr;
    auto* const scene = new ChalScoreTime();
    if (!scene)
        return kEOutOfMemory;
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825AEB20
ChalScoreTime::ChalScoreTime() : UIScene(52)
{
}

// 0x825AEC38 is ChalScoreTime's deleting dtor: the body below, then Mem_Free.
// 0x825AEC88
ChalScoreTime::~ChalScoreTime()
{
    if (scoreIcon)
        XuiTextureCache_Release(scoreIconTexture, 1);
    if (healthIcon)
    {
        Asset_Release(const_cast<TextureRecord*>(healthIcon));
        healthIcon = nullptr;
    }
    if (scoreIcon)
    {
        Asset_Release(const_cast<TextureRecord*>(scoreIcon));
        scoreIcon = nullptr;
    }
}

// 0x825AEAA8. A render it doesn't skip draws the health icon.
int32_t ChalScoreTime::ProcessMessage(XuiMessage* message)
{
    constexpr uint32_t kMessageRender = 0;
    if (message->id != kMessageRender)
        return UIScene::ProcessMessage(message);
    if (isReady)
        UIScene_SkipRender(this, &message->isHandled);
    else
        message->isHandled = 1;
    if (message->isHandled)
        return 0;
    return ChalScoreTime_c_DrawHealthIcon(this, &message->isHandled);
}

// 0x825AED10. Shows the parts the params ask for: the time, the score with its target (or the health icon), the
// ranking bar, and online the two players' rows with or without scores.
int32_t ChalScoreTime::OnInit(const void* data)
{
    constexpr int32_t kRankByScore = 1;
    const auto* const params = static_cast<const ChalScoreTimeParams*>(data);
    auto text = std::make_unique<char16_t[]>(kTextSize);
    auto narrow = std::make_unique<char[]>(kTextSize);
    for (const ChildEntry& child : kChildren)
        XuiElementGetChildById(child.parent ? Element(this, child.parent) : object, child.id, Slot(this, child.offset));

    barShowsScore = params->rankMode == kRankByScore && !params->isOnline;
    lowerIsBetter = static_cast<int32_t>(params->lowerIsBetter);
    rowsHaveNoScores = params->isOnline && !params->showsScore;
    showsPosition = static_cast<int32_t>(params->scoreIsPosition);
    tracksHealth = static_cast<int32_t>(params->showsHealth);
    const bool time = params->showsTime || !barShowsScore;
    Show(this, 0xC8, time);
    Show(this, 0x160, time);
    Show(this, 0x164, time);

    const bool score = params->showsScore || barShowsScore;
    const bool health = tracksHealth && barShowsScore;
    if (health)
    {
        AssetId id;
        NamedAssets_Find("challenge_health_icon", &id);
        healthIcon = static_cast<const TextureRecord*>(Asset_Get(&id, 0));
    }
    bool icon = false;
    if (params->scoreIcon)
    {
        const AssetId id = static_cast<AssetId>(params->scoreIcon);
        scoreIcon = static_cast<const TextureRecord*>(Asset_Get(&id, 0));
        WString_Printf(text.get(), kTextSize, u"tex://scoreicon_%d", userIndex);
        XuiTextureCache_AddTextureRecord(scoreIcon, text.get(), &scoreIconTexture, 0);
        XuiImageElement_SetImagePath(Element(this, 0x14C), text.get());
        icon = score;
    }
    Show(this, 0x14C, icon);
    const bool target = score && !health;
    Show(this, 0xC0, target);
    Show(this, 0x150, target);
    Show(this, 0xC4, target);
    Show(this, 0x158, target && !params->showsRanking);
    Show(this, 0x154, target && params->showsRanking);
    Show(this, 0x168, score);
    this->health = 1.0f;
    Show(this, 0x15C, health);

    const bool ranking = params->showsRanking != 0;
    for (const uint32_t offset : {0xF4u, 0xF8u, 0xFCu})
        Show(this, offset, ranking);
    Show(this, 0x104, false);
    for (const uint32_t offset : {0x108u, 0x10Cu, 0x110u})
        Show(this, offset, ranking);
    Show(this, 0x114, ranking && barShowsScore);
    Show(this, 0x118, ranking && !barShowsScore);
    for (const uint32_t offset : {0x11Cu, 0x148u, 0x100u})
        Show(this, offset, ranking);

    const bool scores = params->isOnline && params->showsScore;
    const bool noScores = params->isOnline && !params->showsScore;
    for (uint32_t row = 0; row < 2; ++row)
    {
        const uint32_t step = row * 4;
        Show(this, 0xCC + step, scores);
        Show(this, 0xD4 + step, scores);
        Show(this, 0xDC + step, scores);
        Show(this, 0x120 + step, scores);
        Show(this, 0xE4 + step, noScores);
        Show(this, 0xEC + step, noScores);
        Show(this, 0x128 + step, noScores);
        XuiElement_SetTextColor(Slot(this, 0xCC + step), kWhite);
        XuiElement_SetTextColor(Slot(this, 0xE4 + step), kWhite);
    }
    Show(this, 0x16C, scores);
    Show(this, 0x170, noScores);

    String_AppendTimeMinSec(narrow.get(), kTextSize, params->time, 0);
    WString_Printf(text.get(), kTextSize, u"%hs", narrow.get());
    XuiTextElement_SetText(Element(this, 0xC8), text.get());
    if (showsPosition)
        GameText_GetChallenge("position1", text.get(), kTextSize, 1);
    else
        WString_Printf(text.get(), kTextSize, u"%d", params->score);
    XuiTextElement_SetText(Element(this, 0xC4), text.get());
    barRightValue = std::bit_cast<float>(params->barValues[0]);
    barFirstMark = std::bit_cast<float>(params->barValues[1]);
    barSecondMark = std::bit_cast<float>(params->barValues[2]);
    barLeftValue = std::bit_cast<float>(params->barValues[3]);
    ChalScoreTime_c_LayoutProgressBar(this);
    usesSceneStacks = 0;
    return 1;
}

// 0x825AF730. Its saved state is 68 bytes with only the scene index set.
void* ChalScoreTime::SaveState()
{
    constexpr uint32_t kStateSize = 68;
    auto* const state = static_cast<int32_t*>(Mem_Alloc(kStateSize));
    *state = sceneIndex;
    return state;
}

// 0x825AF770
int32_t ChalScoreTime_c_DrawHealthIcon(ChalScoreTime* scene, int32_t* handled)
{
    if (scene->tracksHealth && scene->barShowsScore && !scene->hideCount)
    {
        void* const element = Element(scene, 0x15C);
        float position[2];
        float width = 0.0f;
        float height = 0.0f;
        XuiElement_GetAbsolutePosition(element, position);
        XuiSend_XM_GET_BOUNDS(element, &width, &height);
        const float y = height * kHalf + position[1];
        const float x = width * kHalf + position[0] + Layout_MenuCanvasLeft();
        const float scale = width / static_cast<float>(TextureRecord_GetWidth(scene->healthIcon));
        float opacity = 0.0f;
        if (XuiElementGetOpacity(element, &opacity) >= 0 && opacity > 0.0f)
        {
            const auto alpha = static_cast<uint8_t>(static_cast<int64_t>(opacity * 255.0f));
            Render_DrawHealthIcon(x, y, scale, alpha, scene->health, scene->healthIcon);
        }
    }
    *handled = 0;
    return 0;
}

// 0x825AFE10
void ChalScoreTime_c_LayoutProgressBar(ChalScoreTime* scene)
{
    Vec4 first;
    Vec4 second;
    Vec4 third;
    Vec4 last;
    ChalScoreTime_c_ValueToBarPosition(scene, scene->barRightValue, 0.0f, &first);
    ChalScoreTime_c_ValueToBarPosition(scene, scene->barFirstMark, 0.0f, &second);
    ChalScoreTime_c_ValueToBarPosition(scene, scene->barSecondMark, 0.0f, &third);
    ChalScoreTime_c_ValueToBarPosition(scene, scene->barLeftValue, 0.0f, &last);
    float width = 0.0f;
    float height = 0.0f;
    XuiSend_XM_GET_BOUNDS(Element(scene, 0x104), &width, &height);
    XuiElement_SetPositionFromHandle(Element(scene, 0x108), &last);
    XuiElementSetBounds(Element(scene, 0x108), third.x - last.x, height);
    XuiElement_SetPositionFromHandle(Element(scene, 0x10C), &third);
    XuiElementSetBounds(Element(scene, 0x10C), second.x - third.x, height);
    XuiElement_SetPositionFromHandle(Element(scene, 0x110), &second);
    XuiElementSetBounds(Element(scene, 0x110), first.x - second.x, height);
    ChalScoreTime_c_UpdateProgressMarker(scene, scene->barRightValue);
}

// 0x825AF8B0. Shows the time, negative as 0, as mm:ss; the bar follows it unless barShowsScore is set.
void ChalScoreTime_c_SetTime(UIScene* base, float seconds)
{
    auto* const scene = static_cast<ChalScoreTime*>(base);
    char16_t text[kTextSize] = {};
    char time[kTextSize];
    time[0] = 0;
    String_AppendTimeMinSec(time, sizeof(time), seconds >= 0.0f ? seconds : 0.0f, 0);
    WString_Printf(text, kTextSize, u"%hs", time);
    XuiTextElement_SetText(Element(scene, 0xC8), text);
    XuiTextElement_SetText(Element(scene, 0x17C), text);
    if (!scene->barShowsScore)
        ChalScoreTime_c_UpdateProgressMarker(scene, seconds);
}

// 0x825AF970. Shows the score, as "position%d" text when showsPosition is set, else as a number with negatives shown as
// 0; the bar follows it while barShowsScore is set.
void ChalScoreTime_c_SetScore(UIScene* base, int32_t score)
{
    auto* const scene = static_cast<ChalScoreTime*>(base);
    char16_t text[kTextSize] = {};
    if (scene->showsPosition)
    {
        char key[32];
        String_Printf(key, sizeof(key), "position%d", score + 1);
        GameText_GetChallenge(key, text, kTextSize, 1);
    }
    else
    {
        WString_Printf(text, kTextSize, u"%d", score < 0 ? 0 : score);
    }
    XuiTextElement_SetText(Element(scene, 0xC0), text);
    if (!scene->barShowsScore)
        return;
    const auto value = static_cast<float>(score);
    ChalScoreTime_c_UpdateProgressMarker(scene, value);
    if (scene->tracksHealth)
        scene->health = value / (scene->barRightValue > 0.0f ? scene->barRightValue : scene->barLeftValue);
}

// 0x825AFD98. Moves the marker at 0x11C to the value's place on the bar.
void ChalScoreTime_c_UpdateProgressMarker(ChalScoreTime* scene, float value)
{
    float width = 0.0f;
    float height = 0.0f;
    XuiSend_XM_GET_BOUNDS(Element(scene, 0x11C), &width, &height);
    Vec4 position;
    ChalScoreTime_c_ValueToBarPosition(scene, value, width, &position);
    XuiElement_SetPositionFromHandle(Element(scene, 0x11C), &position);
}

// 0x825AFF28. The bar at 0x104's position, moved across by the value's place between barRightValue and barLeftValue,
// less half the marker's width.
void ChalScoreTime_c_ValueToBarPosition(ChalScoreTime* scene, float value, float markerWidth, Vec4* out)
{
    float width = 0.0f;
    float height = 0.0f;
    XuiSend_XM_GET_BOUNDS(Element(scene, 0x104), &width, &height);
    float place;
    if (scene->barLeftValue >= scene->barRightValue)
        place = Math_Remap(value, scene->barLeftValue, scene->barRightValue, 0.0f, width);
    else
        place = Math_Remap(value, scene->barRightValue, scene->barLeftValue, width, 0.0f);
    XuiElementGetPosition(Element(scene, 0x104), out);
    out->x -= markerWidth * 0.5f - place;
}

// 0x825AFA90. Lights one of the three medals at 0xF4 to 0xFC: 0xFC for 0 and 1, 0xF8 for 2, 0xF4 for 3.
void ChalScoreTime_c_LightMedal(UIScene* base, uint32_t medal)
{
    auto* const scene = static_cast<ChalScoreTime*>(base);
    XuiElementSetOpacity(Element(scene, 0xF4), medal == 3 ? 1.0f : 0.0f);
    XuiElementSetOpacity(Element(scene, 0xF8), medal == 2 ? 1.0f : 0.0f);
    XuiElementSetOpacity(Element(scene, 0xFC), medal < 2 ? 1.0f : 0.0f);
}

// 0x825AFCD8. Hides the row's elements of the set rowsHaveNoScores picks.
void ChalScoreTime_c_HideRow(UIScene* base, uint32_t row)
{
    auto* const scene = static_cast<ChalScoreTime*>(base);
    const uint32_t step = row * 4;
    if (scene->rowsHaveNoScores)
    {
        XuiElementSetShow(Element(scene, 0xE4 + step), 0);
        XuiElementSetShow(Element(scene, 0xEC + step), 0);
        XuiElementSetShow(Element(scene, 0x128 + step), 0);
    }
    else
    {
        XuiElementSetShow(Element(scene, 0xCC + step), 0);
        XuiElementSetShow(Element(scene, 0xD4 + step), 0);
        XuiElementSetShow(Element(scene, 0xDC + step), 0);
        XuiElementSetShow(Element(scene, 0x120 + step), 0);
    }
}

// 0x825AFB40. Shows the row's fill and sets its gradient's two stop colours. The Xbox also builds and clears a
// property value it never uses.
void ChalScoreTime_c_SetRowFillColours(ChalScoreTime* scene, uint32_t row, uint32_t color, uint32_t color2)
{
    XUIElementPropVal fill;
    XUIElementPropVal gradient;
    XUIElementPropVal first;
    XUIElementPropVal second;
    XUIElementPropVal_Init(&fill);
    XUIElementPropVal_Init(&gradient);
    XUIElementPropVal_Init(&first);
    XUIElementPropVal_Init(&second);

    void* const element = Element(scene, (scene->rowsHaveNoScores ? 0x128 : 0x120) + row * 4);
    XuiElementSetShow(element, 1);
    XUIElementPropVal_SetColorARGB(&first, color & 0xFF, color >> 24, (color >> 16) & 0xFF, (color >> 8) & 0xFF);
    XUIElementPropVal_SetColorARGB(&second, color2 & 0xFF, color2 >> 24, (color2 >> 16) & 0xFF,
                                   (color2 >> 8) & 0xFF);
    uint32_t id = 0;
    XuiObjectGetPropertyId(element, u"Fill", &id);
    XuiObjectGetProperty(element, id, 0, &fill);
    uint32_t gradientId = 0;
    XuiPropObject_GetPropertyId(fill.pointer, u"Gradient", &gradientId);
    XuiPropObject_GetProperty(fill.pointer, gradientId, 0, &gradient);
    uint32_t stopId = 0;
    XuiPropObject_GetPropertyId(gradient.pointer, u"StopColor", &stopId);
    XuiPropObject_SetProperty(gradient.pointer, stopId, 0, &first);
    XuiPropObject_SetProperty(gradient.pointer, stopId, 1, &second);

    XUIElementPropVal_Clear(&second);
    XUIElementPropVal_Clear(&first);
    XUIElementPropVal_Clear(&gradient);
    XUIElementPropVal_Clear(&fill);
}

// 0x82553FC8. Fills a row of the player's score and time scene: the score, the "position%d" text, the name and the
// fill's colours; rowsHaveNoScores picks the set of elements.
void ChalScoreTime_c_ShowRowForPlayer(Profile* player, uint32_t row, int32_t score, int32_t position, uint32_t color,
                              uint32_t color2, const char16_t* name)
{
    auto* const scene = static_cast<ChalScoreTime*>(IngameView_GetChallengeScoreTimeScene(g_app->layoutStack, player));
    if (!scene)
        return;
    const uint32_t step = row * 4;
    char16_t text[kTextSize] = {};
    XuiElementSetShow(Element(scene, 0xD4 + step), 1);
    WString_Printf(text, kTextSize, u"%d", score);
    XuiTextElement_SetText(Element(scene, 0xD4 + step), text);

    char16_t place[kTextSize] = {};
    char key[32];
    String_Printf(key, sizeof(key), "position%d", position + 1);
    GameText_GetChallenge(key, place, kTextSize, 1);
    void* const placeElement = Element(scene, (scene->rowsHaveNoScores ? 0xEC : 0xDC) + step);
    XuiElementSetShow(placeElement, 1);
    XuiTextElement_SetText(placeElement, place);

    void* const nameElement = Element(scene, (scene->rowsHaveNoScores ? 0xE4 : 0xCC) + step);
    XuiElementSetShow(nameElement, 1);
    XuiTextElement_SetText(nameElement, name);
    ChalScoreTime_c_SetRowFillColours(scene, row, color, color2);
}

// 0x82554128. Shows or hides the time and the two elements at 0x160 and 0x164 on the player's score and time
// scene, recording it with event 111.
void ChalScoreTime_c_ShowTimeForPlayer(Profile* player, bool show)
{
    auto* const scene = static_cast<ChalScoreTime*>(IngameView_GetChallengeScoreTimeScene(g_app->layoutStack, player));
    if (!scene)
        return;
    XuiElementSetShow(Element(scene, 0xC8), show);
    XuiElementSetShow(Element(scene, 0x160), show);
    XuiElementSetShow(Element(scene, 0x164), show);
    LevelScript_RecordScoreSceneShown(player, show);
}
