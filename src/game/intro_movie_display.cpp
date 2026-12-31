#include "game/intro_movie_display.h"

#include <algorithm>

#include "core/asset_id.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/engine.h"
#include "game/named_assets.h"
#include "libraries/xui.h"

void* s_dlc1IntroBaseClass;           // 0x82E106D4
void* s_dlc1IntroClass;               // 0x82E106D8
void* s_terroriumIntroBaseClass;      // 0x82E106DC
void* s_terroriumIntroClass;          // 0x82E106E0
void* s_spiralMountainIntroBaseClass; // 0x82E106E4
void* s_spiralMountainIntroClass;     // 0x82E106E8
void* s_showdownTownIntroBaseClass;   // 0x82E106EC
void* s_showdownTownIntroClass;       // 0x82E106F0
void* s_worldOfSportIntroBaseClass;   // 0x82E106F4
void* s_worldOfSportIntroClass;       // 0x82E106F8
void* s_banjolandIntroBaseClass;      // 0x82E106FC
void* s_banjolandIntroClass;          // 0x82E10700
void* s_cpuIntroBaseClass;            // 0x82E10704
void* s_cpuIntroClass;                // 0x82E10708
void* s_nuttyAcresIntroBaseClass;     // 0x82E1070C
void* s_nuttyAcresIntroClass;         // 0x82E10710

namespace
{
constexpr int32_t kNuttyAcresScene = 67;
constexpr int32_t kCpuScene = 68;
constexpr int32_t kBanjolandScene = 69;
constexpr int32_t kWorldOfSportScene = 70;
constexpr int32_t kTerroriumScene = 71;
constexpr int32_t kSpiralMountainScene = 72;
constexpr int32_t kShowdownTownScene = 73;
constexpr int32_t kDlc1Scene = 74;
constexpr int32_t kTextSize = 2048;
constexpr int kGroupTexts = 5; // "welcomeGroup" has only the first two

const char16_t* const kGroups[kIntroMovieGroupCount] = {
    u"welcomeGroup", u"charGroup1", u"charGroup2", u"charGroup3", u"charGroup4", u"charGroup5", u"charGroup6",
};
const char16_t* const kTexts[kGroupTexts] = {u"text1", u"text2", u"text3", u"text4", u"text5"};

// 0x825BF130. Replaces each text element's loctext key with its text.
void IntroMovieDisplay_LocaliseTexts(IntroMovieDisplay* scene)
{
    char16_t text[kTextSize] = {};
    for (void* const element : scene->texts)
    {
        text[0] = 0;
        char key[64];
        const char16_t* const name = XuiTextElement_GetText(element); // null for a text the scene doesn't have
        WString_ToAscii(key, name ? name : u"(null)", sizeof(key));
        key[sizeof(key) - 1] = '\0';
        LocTextReader_Get(&scene->locText, key, text, kTextSize, 1);
        XuiTextElement_SetText(element, text);
    }
}

int32_t CreateIntroMovieDisplay(void* object, void** instance, int32_t sceneIndex)
{
    *instance = nullptr;
    auto* const scene = new IntroMovieDisplay_c(sceneIndex);
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}
} // namespace

// 0x825BEB40. The DLC movie's captions come from the DLC loctext once there's DLC.
IntroMovieDisplay::IntroMovieDisplay(int32_t sceneIndex) : UIScene(sceneIndex)
{
    const char* const name =
        sceneIndex == kDlc1Scene && g_loadedDlcCount > 0 ? "movie_loctext_dlc" : "movie_loctext";
    AssetId id{};
    NamedAssets_Find(name, &id);
    LocTextReader_Open(&locText, &id, "movie");
}

// 0x825BECC8
// 0x825BEC78 is IntroMovieDisplay's deleting dtor: the destructor, then Mem_Free.
IntroMovieDisplay::~IntroMovieDisplay()
{
    if (locText.data)
    {
        Asset_Release(locText.data);
        locText.data = nullptr;
    }
}

// 0x825BED20. Finds the groups and their texts and fills them in.
int32_t IntroMovieDisplay::OnInit(const void*)
{
    for (int i = 0; i < kIntroMovieGroupCount; ++i)
        XuiElementGetChildById(object, kGroups[i], &groups[i]);
    XuiElementGetChildById(groups[0], kTexts[0], &texts[0]);
    XuiElementGetChildById(groups[0], kTexts[1], &texts[1]);
    for (int group = 1; group < kIntroMovieGroupCount; ++group)
    {
        for (int i = 0; i < kGroupTexts; ++i)
            XuiElementGetChildById(groups[group], kTexts[i], &texts[2 + (group - 1) * kGroupTexts + i]);
    }
    IntroMovieDisplay_LocaliseTexts(this);
    usesSceneStacks = 0;
    movieTime = 0.0f;
    movieLength = 0.0f;
    return 1;
}

// 0x825BF010. Holds the timeline at the frame the movie's share of its length reaches.
void IntroMovieDisplay::Update(float)
{
    if (movieLength == 0.0f)
        return;
    const float share = std::max(movieTime / movieLength, 0.0f);
    XuiTimeline* timeline = nullptr;
    if (XuiElementGetTimeline(object, &timeline) < 0)
        return;
    const int32_t frame = static_cast<int32_t>(static_cast<float>(timeline->length) * std::min(share, 1.0f));
    XuiTimeline_Play(timeline, frame, frame, frame + 1, 0, 0);
}

// 0x825BF0C8
void* IntroMovieDisplay::SaveState()
{
    auto* const state = static_cast<IntroMovieDisplayState*>(Mem_Alloc(sizeof(IntroMovieDisplayState)));
    state->sceneIndex = sceneIndex;
    state->movieTime = movieTime;
    state->movieLength = movieLength;
    return state;
}

// 0x825BF118
void IntroMovieDisplay::RestoreState(const void* state)
{
    const auto* const saved = static_cast<const IntroMovieDisplayState*>(state);
    movieTime = saved->movieTime;
    movieLength = saved->movieLength;
}

// 0x825BEAE8 is IntroMovieDisplay_c's deleting dtor: the destructor, then Mem_Free.

// 0x825BE6E8
int32_t IntroMovieDisplay_NuttyAcres_c_CreateInstance(void* object, void** instance)
{
    return CreateIntroMovieDisplay(object, instance, kNuttyAcresScene);
}

// 0x825BE768
int32_t IntroMovieDisplay_CPU_c_CreateInstance(void* object, void** instance)
{
    return CreateIntroMovieDisplay(object, instance, kCpuScene);
}

// 0x825BE7E8
int32_t IntroMovieDisplay_Banjoland_c_CreateInstance(void* object, void** instance)
{
    return CreateIntroMovieDisplay(object, instance, kBanjolandScene);
}

// 0x825BE868
int32_t IntroMovieDisplay_WorldOfSport_c_CreateInstance(void* object, void** instance)
{
    return CreateIntroMovieDisplay(object, instance, kWorldOfSportScene);
}

// 0x825BE8E8
int32_t IntroMovieDisplay_ShowdownTown_c_CreateInstance(void* object, void** instance)
{
    return CreateIntroMovieDisplay(object, instance, kShowdownTownScene);
}

// 0x825BE968
int32_t IntroMovieDisplay_SpiralMountain_c_CreateInstance(void* object, void** instance)
{
    return CreateIntroMovieDisplay(object, instance, kSpiralMountainScene);
}

// 0x825BE9E8
int32_t IntroMovieDisplay_Terrorium_c_CreateInstance(void* object, void** instance)
{
    return CreateIntroMovieDisplay(object, instance, kTerroriumScene);
}

// 0x825BEA68
int32_t IntroMovieDisplay_DLC1_c_CreateInstance(void* object, void** instance)
{
    return CreateIntroMovieDisplay(object, instance, kDlc1Scene);
}

// 0x825BF9F0
void IntroMovieDisplay_NuttyAcres_c_RegisterClasses()
{
    const auto registerScene = [](const char16_t* name, int32_t (*create)(void*, void**), void*& nameClass,
                                  void*& baseClass) {
        XuiClassInfo info{};
        info.name = name;
        info.baseName = u"XuiScene";
        info.objectProc = XuiCpp_ObjectProc;
        info.create = create;
        info.destroy = XuiCppScene_DestroyInstance;
        void* handle = nullptr;
        XuiRegisterClass(&info, &handle);
        nameClass = XuiFindClass(name);
        baseClass = XuiFindClass(u"XuiScene");
    };
    registerScene(u"IntroMovieDisplay_NuttyAcres_c", IntroMovieDisplay_NuttyAcres_c_CreateInstance, s_nuttyAcresIntroClass,
                  s_nuttyAcresIntroBaseClass);
    registerScene(u"IntroMovieDisplay_CPU_c", IntroMovieDisplay_CPU_c_CreateInstance, s_cpuIntroClass,
                  s_cpuIntroBaseClass);
    registerScene(u"IntroMovieDisplay_Banjoland_c", IntroMovieDisplay_Banjoland_c_CreateInstance, s_banjolandIntroClass,
                  s_banjolandIntroBaseClass);
    registerScene(u"IntroMovieDisplay_WorldOfSport_c", IntroMovieDisplay_WorldOfSport_c_CreateInstance,
                  s_worldOfSportIntroClass, s_worldOfSportIntroBaseClass);
    registerScene(u"IntroMovieDisplay_Terrorium_c", IntroMovieDisplay_Terrorium_c_CreateInstance, s_terroriumIntroClass,
                  s_terroriumIntroBaseClass);
    registerScene(u"IntroMovieDisplay_SpiralMountain_c", IntroMovieDisplay_SpiralMountain_c_CreateInstance,
                  s_spiralMountainIntroClass, s_spiralMountainIntroBaseClass);
    registerScene(u"IntroMovieDisplay_ShowdownTown_c", IntroMovieDisplay_ShowdownTown_c_CreateInstance,
                  s_showdownTownIntroClass, s_showdownTownIntroBaseClass);
    registerScene(u"IntroMovieDisplay_DLC1_c", IntroMovieDisplay_DLC1_c_CreateInstance, s_dlc1IntroClass,
                  s_dlc1IntroBaseClass);
}
