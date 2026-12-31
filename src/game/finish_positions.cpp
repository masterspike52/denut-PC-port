#include "game/finish_positions.h"

#include <algorithm>
#include <string>

#include "core/math.h"
#include "core/string_util.h"
#include "game/ingame_scenes.h"
#include "game/ingame_view.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/profiles.h"
#include "game/ui.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);
constexpr int32_t kNameSize = 16;
constexpr int32_t kPlaceSize = 0x800;
constexpr int32_t kTextCapacity = 2048;
constexpr int kRows = 8;
constexpr float kInactiveOpacity = 0.5f;
constexpr float kNameMargin = 5.0f;

constexpr const char16_t* kRowIds[kRows] = {u"first", u"second", u"third",   u"fourth",
                                            u"fifth", u"sixth",  u"seventh", u"eighth"};
constexpr const char16_t* kRowIdsNoScore[kRows] = {
    u"firstNoScore", u"secondNoScore", u"thirdNoScore",   u"fourthNoScore",
    u"fifthNoScore", u"sixthNoScore",  u"seventhNoScore", u"eighthNoScore"};

float Opacity(bool active)
{
    return active ? 1.0f : kInactiveOpacity;
}
} // namespace

// 0x825B4520
int32_t FinishPositions_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new FinishPositions();
    if (!scene)
        return kEOutOfMemory;
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825B45A0
FinishPositions::FinishPositions() : UIScene(90) {}

// 0x825B46B0
FinishPositions::~FinishPositions() = default;

// 0x825B4660 is the deleting form: the dtor, then Mem_Free.

// 0x825B4700. Finds each row's elements, all hidden, under the scored or unscored row names.
int32_t FinishPositions::OnInit(const void* data)
{
    const auto* const params = static_cast<const FinishPositionsParams*>(data);
    rowCount = static_cast<uint32_t>(params->rowCount);
    showsScores = params->showsScores;
    XuiElementGetChildById(object, showsScores ? u"background" : u"backgroundNoScore", &background);
    for (int i = 0; i < kRows; ++i)
    {
        void* row = nullptr;
        XuiElementGetChildById(object, showsScores ? kRowIds[i] : kRowIdsNoScore[i], &row);
        XuiElementGetChildById(row, u"finished", &finishedMarks[i]);
        XuiElementGetChildById(row, u"position", &placeTexts[i]);
        XuiElementGetChildById(row, u"name", &nameTexts[i]);
        if (showsScores)
            XuiElementGetChildById(row, u"score", &scoreTexts[i]);
        XuiElementSetShow(finishedMarks[i], 0);
    }
    char16_t text[kTextCapacity] = {};
    LocTextReader_Get(&g_multiplayerText, "mpmenus_ResultsBoard_Quit", text, kTextCapacity, 1);
    quitText.assign(text);
    return 1;
}

// 0x825B4878. Once, widens the box by how far the longest name overruns the name box, moving the scores right and
// the scene left by as much.
void FinishPositions::Update(float)
{
    if (isWidened)
        return;
    float width = 0.0f;
    float height = 0.0f;
    XuiSend_XM_GET_BOUNDS(nameTexts[0], &width, &height);
    float longest = 0.0f;
    for (uint32_t i = 0; i < rowCount; ++i)
    {
        float rect[4];
        XuiTextElement_MeasureText(nameTexts[i], XuiTextElement_GetText(nameTexts[i]), rect);
        longest = std::max(longest, rect[2] - rect[0]);
    }
    const float extra = longest + kNameMargin - width;

    float boxWidth = 0.0f;
    float boxHeight = 0.0f;
    XuiSend_XM_GET_BOUNDS(background, &boxWidth, &boxHeight);
    XuiElementSetBounds(background, boxWidth + extra, boxHeight);
    if (showsScores)
    {
        for (uint32_t i = 0; i < rowCount; ++i)
        {
            Vec4 position;
            XuiElementGetPosition(scoreTexts[i], &position);
            position.x += extra;
            XuiElement_SetPositionFromHandle(scoreTexts[i], &position);
        }
    }
    Vec4 position;
    XuiElementGetPosition(object, &position);
    position.x -= extra;
    XuiElement_SetPositionFromHandle(object, &position);
    isWidened = 1;
}

// The vtable holds UIScene_SaveSceneIndex itself.
void* FinishPositions::SaveState()
{
    return UIScene_SaveSceneIndex(this);
}

// 0x825B49F0. Only a scene showing scores takes it; an inactive row is dimmed.
void FinishPositions_c_SetRowScore(UIScene* base, uint32_t row, bool active, int32_t score)
{
    auto* const scene = static_cast<FinishPositions*>(base);
    if (!scene->showsScores)
        return;
    const std::string digits = std::to_string(score);
    const std::u16string text(digits.begin(), digits.end());
    void* const element = scene->scoreTexts[row];
    XuiTextElement_SetText(element, text.c_str());
    XuiElementSetOpacity(element, Opacity(active));
}

// 0x825551B0
void IngameView_SetFinishPositionsRow(Profile* player, uint32_t row, bool show, int32_t place,
                                                   uint32_t colour, const char* name, int32_t score, bool active)
{
    UIScene* const base = IngameView_GetFinishPositionsScene(g_app->layoutStack, player);
    if (!base)
        return;
    auto* const scene = static_cast<FinishPositions*>(base);
    char16_t nameText[kNameSize] = {};
    WString_Printf(nameText, kNameSize, u"%hs", name);

    void* const finished = scene->finishedMarks[row];
    XuiElementSetShow(finished, show);
    XuiElementSetOpacity(finished, Opacity(active));

    char16_t placeText[kPlaceSize] = {};
    char key[32];
    String_Printf(key, sizeof(key), "position%d", place + 1);
    GameText_GetChallenge(key, placeText, kPlaceSize, 1);
    void* const placeElement = scene->placeTexts[row];
    XuiTextElement_SetText(placeElement, placeText);
    XuiElementSetOpacity(placeElement, Opacity(active));

    void* const* const nameElement = &scene->nameTexts[row];
    XuiElement_SetTextColor(nameElement, colour);
    XuiTextElement_SetText(*nameElement, nameText);
    XuiElementSetOpacity(*nameElement, Opacity(active));
    FinishPositions_c_SetRowScore(scene, row, active, score);
}
