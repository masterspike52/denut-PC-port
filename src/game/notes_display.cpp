#include <cmath>

#include "core/string_util.h"
#include "game/health_indicator.h"
#include "game/ingame_scenes.h"
#include "game/ingame_view.h"
#include "game/loading_screen.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kItemIcons = 13;   // the first 13 of icons, then 9 world icons; 13 shows none
constexpr int32_t kNoWorldIcon = 9;
constexpr int32_t kTokenIcon = 22;   // the last
constexpr int32_t kNoTokenIcon = 1;
constexpr int32_t kStepSound = 15;   // frontend sound 15
constexpr float kFastSpeed = 1.5f;   // flt_821080B4
constexpr float kSlowSpeed = 0.66f;  // flt_8210A0E4
constexpr float kMinSpeed = 1.0f;
constexpr int32_t kTextSize = 32;

void ShowCount(const NotesDisplay* scene)
{
    char16_t text[kTextSize];
    if (scene->total == -1)
        WString_Printf(text, kTextSize, u"%d", scene->count);
    else
        WString_Printf(text, kTextSize, u"%d / %d", scene->count, scene->total);
    XuiTextElement_SetText(scene->countText, text);
}
} // namespace

// 0x825CABD0
int32_t NotesDisplay_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new NotesDisplay();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825CAC88 is NotesDisplay's deleting dtor: UIScene's, then Mem_Free.

// 0x825CACE0
int32_t NotesDisplay::OnInit(const void* data)
{
    static const char16_t* const kIconNames[] = {
        u"notesImage", u"jiggyImage", u"jinjoBlueImage", u"jinjoGreenImage", u"jinjoOrangeImage",
        u"jinjoPinkImage", u"jinjoRedImage", u"jinjoYellowImage", u"jiggyNoQuartImage", u"jiggyOneQuartImage",
        u"jiggyTwoQuartImage", u"jiggyThreeQuartImage", u"jiggyFourQuartImage", u"banjolandImage", u"cpuImage",
        u"jollyJiggyImage", u"nuttyAcresImage", u"spiralMountainImage", u"terroriumImage", u"thomasJiggyImage",
        nullptr, u"worldOfSportImage", u"thomasTokenImage",
    };
    const auto* const params = static_cast<const NotesDisplayParams*>(data);
    XuiElementGetChildById(object, u"numNotes", &countText);
    for (int32_t i = 0; i < kTokenIcon + 1; ++i)
    {
        if (kIconNames[i])
            XuiElementGetChildById(object, kIconNames[i], &icons[i]);
    }
    usesSceneStacks = 0;
    count = params->before;
    holdCount = 0;
    stepTimer = params->startDelay;
    speed = 1.0f;
    itemIcon = params->itemIcon;
    worldIcon = params->worldIcon;
    tokenIcon = params->tokenIcon;
    cycleStep = params->cycleStep;
    cycleLength = params->cycleLength;
    total = params->total;
    if (itemIcon != kItemIcons)
        XuiElementSetShow(icons[itemIcon], 1);
    if (worldIcon != kNoWorldIcon)
        XuiElementSetShow(icons[kItemIcons + worldIcon], 1);
    if (tokenIcon != kNoTokenIcon)
        XuiElementSetShow(icons[kTokenIcon + tokenIcon], 1);
    ShowCount(this);

    firstCycleIcon = cycleStep <= -1 ? kItemIcons : itemIcon - cycleStep;
    stepInterval = params->stepInterval;
    stayTime = params->stayTime;
    targetCount = params->after;
    halfwayCount = static_cast<int32_t>(std::nearbyint(static_cast<float>(targetCount - count) * 0.5f +
                                                 static_cast<float>(count)));
    if (!params->closesItself)
        ++holdCount;
    return 1;
}

// The vtable holds UIScene_SaveSceneIndex itself.
void* NotesDisplay::SaveState()
{
    return UIScene_SaveSceneIndex(this);
}

// 0x8225A920. Shows only while the health gauge is hidden; steps the count each interval, cycling the item icon,
// and once done and unheld closes after stayTime.
void NotesDisplay::Update(float frameTime)
{
    Profile* const first = Session_GetLocalPlayerInSlot(0, false);
    const auto* const gauge =
        static_cast<const BanjoHealthIndicator*>(IngameView_GetBanjoHealthIndicatorScene(g_app->layoutStack, first));
    XuiElementSetShow(object, gauge && gauge->state == 2);
    if (stepTimer > 0.0f)
    {
        stepTimer -= frameTime;
        return;
    }
    if (targetCount == count)
    {
        if (holdCount)
            return;
        if (stayTime > 0.0f)
        {
            stayTime -= frameTime;
            return;
        }
        Profile* const player = userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(userIndex);
        IngameView_HideNotesDisplay(player, 1);
        return;
    }

    Audio_PlayCueFromTable(g_frontendSounds, kStepSound);
    bool firstHalf;
    if (count < targetCount)
    {
        firstHalf = count < halfwayCount;
        ++count;
        if (cycleStep > -1)
            cycleStep = (cycleStep + 1) % cycleLength;
    }
    else
    {
        firstHalf = count >= halfwayCount;
        --count;
        if (cycleStep > -1)
            cycleStep = (cycleStep - 1) % cycleLength;
    }
    const float speed = this->speed * (firstHalf ? kFastSpeed : kSlowSpeed);
    this->speed = speed - kMinSpeed >= 0.0f ? speed : kMinSpeed;
    ShowCount(this);

    if (cycleStep > -1)
    {
        XuiElementSetShow(icons[itemIcon], 0);
        if (itemIcon == cycleLength + firstCycleIcon - 1 && cycleStep == 0)
            itemIcon = itemIcon + 1;
        else
            itemIcon = cycleStep + firstCycleIcon;
        XuiElementSetShow(icons[itemIcon], 1);
    }
    if (count != targetCount)
        stepTimer = stepInterval / this->speed;
}
