#include "game/graphics_options.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <iterator>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "assets/json.h"
#include "core/string_util.h"
#include "game/display.h"
#include "game/fur.h"
#include "game/graphics_quality.h"
#include "game/mods_menu.h"
#include "game/speech_bubble.h"
#include "platform/platform.h"
#include "platform/storage.h"
#include "platform/window.h"
#include "render/picture_rate.h"
#include "render/quality.h"
#include "render/renderer.h"

namespace
{
using assets::Json;

struct OptionValue
{
    uint32_t value; // as it's kept
    const char16_t* text;
};

struct GraphicsOption
{
    const char* key; // in the file
    const char16_t* name;
    const OptionValue* values;
    int32_t valueCount;
    std::atomic<int32_t> current; // of the values, at first the default
    void (*apply)(uint32_t value);
    const char16_t* (*note)(uint32_t value) = nullptr; // why the value doesn't show yet, or an empty text
    bool sizesWindow = false;
};

constexpr OptionValue kFrameCaps[] = {
    {30, u"30"}, {60, u"60"}, {120, u"120"}, {240, u"240"}, {500, u"500"}, {0, u"UNLIMITED"},
};

constexpr OptionValue kOffOn[] = {{0, u"OFF"}, {1, u"ON"}};

constexpr OptionValue kResolutions[] = {{720, u"720P"}, {1080, u"1080P"}, {1440, u"1440P"}, {2160, u"4K"}};

constexpr OptionValue kShapes[] = {{0, u"16:9"}, {1, u"21:9"}};

// In percent of the game's own.
constexpr OptionValue kFieldsOfView[] = {{100, u"GAME"}, {110, u"110%"}, {120, u"120%"},
                                         {130, u"130%"}, {140, u"140%"}, {150, u"150%"}};

constexpr OptionValue kTimesOfDay[] = {
    {0, u"GAME"}, {1, u"MORNING"}, {2, u"AFTERNOON"}, {3, u"EVENING"}, {4, u"NIGHT"}};

constexpr OptionValue kDetailDistances[] = {{1, u"1X"}, {2, u"2X"}, {4, u"4X"}, {0, u"MAX"}};

constexpr OptionValue kGrassDistances[] = {{1, u"1X"}, {2, u"2X"}, {4, u"4X"}, {8, u"8X"}};

constexpr OptionValue kStrengths[] = {{0, u"OFF"}, {50, u"HALF"}, {100, u"GAME"}}; // in percent

constexpr OptionValue kLightAmounts[] = {
    {0, u"OFF"},    {10, u"10%"},   {20, u"20%"},   {30, u"30%"},   {40, u"40%"},   {50, u"50%"},   {60, u"60%"},
    {70, u"70%"},   {80, u"80%"},   {90, u"90%"},   {100, u"GAME"}, {110, u"110%"}, {120, u"120%"}, {130, u"130%"},
    {140, u"140%"}, {150, u"150%"}, {160, u"160%"}, {170, u"170%"}, {180, u"180%"}, {190, u"190%"}, {200, u"200%"},
    {250, u"250%"}, {300, u"300%"}, {400, u"400%"},
};
constexpr int32_t kGamesLight = 10; // the value that's the game's own

constexpr OptionValue kEffectLevels[] = {{0, u"OFF"}, {1, u"LOW"}, {2, u"MEDIUM"}, {3, u"HIGH"}};

constexpr OptionValue kEdgeSmoothings[] = {{0, u"OFF"}, {1, u"FXAA"}, {2, u"SMAA"}};

constexpr OptionValue kSampleCounts[] = {{1, u"OFF"}, {2, u"2X"}, {4, u"4X"}, {8, u"8X"}};

constexpr OptionValue kAnisotropies[] = {{0, u"GAME"}, {2, u"2X"}, {4, u"4X"}, {8, u"8X"}, {16, u"16X"}};

constexpr OptionValue kShadowScales[] = {
    {0, u"AS RESOLUTION"}, {1, u"1X"}, {2, u"2X"}, {3, u"3X"}, {4, u"4X"}};

constexpr OptionValue kShadowSoftnesses[] = {{0, u"GAME"}, {1, u"SOFT"}, {2, u"SOFTER"}, {3, u"SOFTEST"}};

constexpr OptionValue kFurs[] = {{0, u"GAME"}, {1, u"HIGH"}};

constexpr OptionValue kReflections[] ={{4, u"GAME"}, {2, u"2X"}}; // the picture's size over theirs

constexpr OptionValue kRayQualities[] = {{3, u"OFF"}, {0, u"LOW"}, {1, u"MEDIUM"}, {2, u"HIGH"}}; // a render::RayQuality

constexpr OptionValue kRayViews[] = {
    {0, u"OFF"}, // a render::RayView
    {11, u"LIGHTING"},
    {1, u"CORNERS"}, // short, or the note behind it would be cut off
    {2, u"SUN SHADOWS"},
    {3, u"LAMPS"},
    {4, u"BOUNCE"},
    {5, u"GLOW"},
    {6, u"REFLECTIONS"},
    {7, u"WATER"},
    {8, u"GLASS"},
    {9, u"SURFACES"},
    {10, u"RAY SCENE"},
};

constexpr auto kBackends = []
{
    constexpr const char16_t* kNames[] = {u"D3D12", u"VULKAN", u"METAL"}; // by BackendKind
    std::array<OptionValue, std::size(render::kBackendKinds)> values{};
    for (size_t i = 0; i < values.size(); ++i)
    {
        const auto kind = static_cast<uint32_t>(render::kBackendKinds[i]);
        values[i] = {kind, kNames[kind]};
    }
    return values;
}();

const char16_t* TimeNote(uint32_t value)
{
    return value ? u" (WHEN TOWN LOADS)" : u"";
}

const char16_t* CutOutsNote(uint32_t value)
{
    return value && !g_graphicsQuality.multiSample ? u" (NEEDS MSAA)" : u"";
}

const char16_t* RaysAreOffNote(uint32_t value)
{
    return value && g_graphicsQuality.rayQuality.load() == render::RayQuality::Off ? u" (RTX OFF)" : u"";
}

// In full screen the picture has the display's own shape.
const char16_t* ShapeNote(uint32_t value)
{
    const bool isOther = platform::IsGameWindowFullScreen() && (value != 0) != Display_IsUltrawide();
    return isOther ? u" (IN A WINDOW)" : u"";
}

const char16_t* BackendNote(uint32_t value)
{
    const auto kind = static_cast<render::BackendKind>(value);
    if (render::HasBackendFailed(kind))
        return u" (DOESN'T WORK HERE)";
    return kind != render::StartedBackend() ? u" (AFTER RESTART)" : u"";
}

constexpr size_t kFullScreenOption = 0;

GraphicsOption s_options[] = {
    {"fullScreen", u"FULL SCREEN", kOffOn, static_cast<int32_t>(std::size(kOffOn)), 1,
     [](uint32_t value) { platform::SetGameWindowFullScreen(value != 0); }},
    {"resolution", u"RESOLUTION", kResolutions, static_cast<int32_t>(std::size(kResolutions)), 0,
     [](uint32_t value) { Display_SetWantedLines(value); }, nullptr, true},
    {"widescreen", u"WIDESCREEN", kShapes, static_cast<int32_t>(std::size(kShapes)), 0,
     [](uint32_t value) { Display_SetWantedShape(value != 0); }, ShapeNote, true},
    {"frameCap", u"FRAME CAP", kFrameCaps, static_cast<int32_t>(std::size(kFrameCaps)),
     static_cast<int32_t>(std::size(kFrameCaps)) - 1, [](uint32_t value) { render::g_mostPicturesPerSecond = value; }},
    {"vsync", u"VSYNC", kOffOn, static_cast<int32_t>(std::size(kOffOn)), 0,
     [](uint32_t value) { render::g_waitsForVerticalBlank = value != 0; }},
    {"fieldOfView", u"FIELD OF VIEW", kFieldsOfView, static_cast<int32_t>(std::size(kFieldsOfView)), 0,
     [](uint32_t value) { g_graphicsQuality.fieldOfView = static_cast<float>(value) / 100.0f; }},
    {"detailDistance", u"DETAIL DISTANCE", kDetailDistances, static_cast<int32_t>(std::size(kDetailDistances)), 1,
     [](uint32_t value) { g_graphicsQuality.detailDistance = static_cast<float>(value); }},
    {"grassDistance", u"GRASS DISTANCE", kGrassDistances, static_cast<int32_t>(std::size(kGrassDistances)), 1,
     [](uint32_t value) { g_graphicsQuality.grassDistance = static_cast<float>(value); }},
    {"fur", u"FUR", kFurs, static_cast<int32_t>(std::size(kFurs)), 0, [](uint32_t value) { Fur_SetFull(value != 0); }},
    {"depthOfField", u"DEPTH OF FIELD", kStrengths, static_cast<int32_t>(std::size(kStrengths)), 2,
     [](uint32_t value) { g_graphicsQuality.depthOfField = static_cast<float>(value) / 100.0f; }},
    {"bloom", u"BLOOM", kStrengths, static_cast<int32_t>(std::size(kStrengths)), 2,
     [](uint32_t value) { g_graphicsQuality.bloom = static_cast<float>(value) / 100.0f; }},
    {"ambientOcclusion", u"AMBIENT OCCLUSION", kEffectLevels, static_cast<int32_t>(std::size(kEffectLevels)), 0,
     [](uint32_t value) { g_graphicsQuality.occlusion = static_cast<EffectLevel>(value); }},
    {"antiAliasing", u"ANTI-ALIASING", kEdgeSmoothings, static_cast<int32_t>(std::size(kEdgeSmoothings)), 0,
     [](uint32_t value) { g_graphicsQuality.edgeSmoothing = static_cast<EdgeSmoothing>(value); }},
    {"msaa", u"MSAA", kSampleCounts, static_cast<int32_t>(std::size(kSampleCounts)), 1,
     [](uint32_t value) { g_graphicsQuality.multiSample = static_cast<uint32_t>(std::countr_zero(value)); }},
    {"smoothCutOuts", u"SMOOTH CUT-OUTS", kOffOn, static_cast<int32_t>(std::size(kOffOn)), 0,
     [](uint32_t value) { render::g_smoothsCutOuts = value != 0; }, CutOutsNote},
    {"anisotropicFiltering", u"ANISOTROPIC FILTERING", kAnisotropies, static_cast<int32_t>(std::size(kAnisotropies)),
     0, [](uint32_t value) { render::g_leastAnisotropy = value; }},
    {"sunlight", u"SUNLIGHT", kLightAmounts, static_cast<int32_t>(std::size(kLightAmounts)), kGamesLight,
     [](uint32_t value) { g_graphicsQuality.sunlight = static_cast<float>(value) / 100.0f; }},
    {"skyLight", u"SKY LIGHT", kLightAmounts, static_cast<int32_t>(std::size(kLightAmounts)), kGamesLight,
     [](uint32_t value) { g_graphicsQuality.skyLight = static_cast<float>(value) / 100.0f; }},
    {"shadowResolution", u"SHADOW RESOLUTION", kShadowScales, static_cast<int32_t>(std::size(kShadowScales)), 0,
     [](uint32_t value) { g_graphicsQuality.shadowScale = value; }},
    {"shadowSoftness", u"SHADOW SOFTNESS", kShadowSoftnesses, static_cast<int32_t>(std::size(kShadowSoftnesses)), 0,
     [](uint32_t value) { render::g_shadowSoftness = static_cast<render::ShadowSoftness>(value); }},
    {"reflections", u"WATER REFLECTIONS", kReflections, static_cast<int32_t>(std::size(kReflections)), 0,
     [](uint32_t value) { g_graphicsQuality.reflectionShare = value; }},
    {"screenReflections", u"SCREEN-SPACE REFLECTIONS", kEffectLevels, static_cast<int32_t>(std::size(kEffectLevels)),
     0, [](uint32_t value) { g_graphicsQuality.screenReflections = static_cast<EffectLevel>(value); }},
    {"backend", u"BACKEND", kBackends.data(), static_cast<int32_t>(kBackends.size()), 0,
     [](uint32_t value) { render::SetWantedBackend(static_cast<render::BackendKind>(value)); }, BackendNote},
};

template <render::RayEffect Effect>
void SetRayEffect(uint32_t value)
{
    if (value)
        g_graphicsQuality.rayEffects |= Effect;
    else
        g_graphicsQuality.rayEffects &= ~static_cast<uint32_t>(Effect);
}

constexpr int32_t kOffOnCount = static_cast<int32_t>(std::size(kOffOn));

GraphicsOption s_rayOptions[] = {
    {"rtxQuality", u"QUALITY", kRayQualities, static_cast<int32_t>(std::size(kRayQualities)), 0,
     [](uint32_t value) { g_graphicsQuality.rayQuality = static_cast<render::RayQuality>(value); }},
    {"rtxLightingOverhaul", u"LIGHTING OVERHAUL", kOffOn, kOffOnCount, 0, SetRayEffect<render::kRaysForOverhaul>,
     RaysAreOffNote},
    {"rtxCornerShading", u"CORNER SHADING", kOffOn, kOffOnCount, 1, SetRayEffect<render::kRaysForCorners>},
    {"rtxSunShadows", u"SUN SHADOWS", kOffOn, kOffOnCount, 1, SetRayEffect<render::kRaysForSun>},
    {"rtxLightShadows", u"LAMP AND HEADLIGHT SHADOWS", kOffOn, kOffOnCount, 1, SetRayEffect<render::kRaysForLights>},
    {"rtxBouncedLight", u"BOUNCED LIGHT", kOffOn, kOffOnCount, 1, SetRayEffect<render::kRaysForBounce>},
    {"rtxGlow", u"LIGHT FROM GLOWING THINGS", kOffOn, kOffOnCount, 1, SetRayEffect<render::kRaysForGlow>},
    {"rtxReflections", u"REFLECTIONS", kOffOn, kOffOnCount, 1, SetRayEffect<render::kRaysForReflections>},
    {"rtxWater", u"WATER", kOffOn, kOffOnCount, 1, SetRayEffect<render::kRaysForWater>},
    {"rtxGlass", u"GLASS", kOffOn, kOffOnCount, 1, SetRayEffect<render::kRaysForGlass>},
    {"rtxDebugView", u"DEBUG VIEW", kRayViews, static_cast<int32_t>(std::size(kRayViews)), 0,
     [](uint32_t value) { g_graphicsQuality.rayView = static_cast<render::RayView>(value); }, RaysAreOffNote},
};

constexpr size_t kFrameRateOption = 0;

GraphicsOption s_gameOptions[] = {
    {"fpsCounter", u"FPS COUNTER", kOffOn, kOffOnCount, 1,
     [](uint32_t value) { platform::SetShowsFrameRate(value != 0); }},
    {"timeOfDay", u"TIME OF DAY", kTimesOfDay, static_cast<int32_t>(std::size(kTimesOfDay)), 0,
     [](uint32_t value) { g_graphicsQuality.timeOfDay = value; }, TimeNote},
};

constexpr int32_t kRtxRow = static_cast<int32_t>(std::size(s_options));
constexpr int32_t kSpeechSizeRow = 0; // the options follow it

GraphicsOption& OptionOf(GraphicsPage page, int32_t index)
{
    if (page == GraphicsPage::Game)
        return s_gameOptions[index - kSpeechSizeRow - 1];
    return page == GraphicsPage::Rtx ? s_rayOptions[index] : s_options[index];
}

bool IsSpeechSize(GraphicsPage page, int32_t index)
{
    return page == GraphicsPage::Game && index == kSpeechSizeRow;
}

std::string OptionsPath()
{
    return platform::UserFolder() + "\\graphics.json";
}

void Save()
{
    static std::mutex s_mutex; // so that the file ends up with the last change, whichever thread makes it
    const std::lock_guard lock(s_mutex);
    Json file = Json::Object();
    const auto keep = [&](const GraphicsOption& option)
    { file.Set(option.key, Json::Unsigned(option.values[option.current].value)); };
    std::for_each(std::begin(s_options), std::end(s_options), keep);
    std::for_each(std::begin(s_rayOptions), std::end(s_rayOptions), keep);
    std::for_each(std::begin(s_gameOptions), std::end(s_gameOptions), keep);
    platform::DoOnDiskThread([text = file.Dump()]
                             { platform::WriteWholeFile(OptionsPath(), text.data(), text.size()); });
}

// On the window's thread, which may be long before the game's own loop runs.
void KeepFullScreen(bool isFullScreen)
{
    s_options[kFullScreenOption].current = isFullScreen ? 1 : 0;
    Save();
}

void KeepFrameRate(bool shows)
{
    s_gameOptions[kFrameRateOption].current = shows ? 1 : 0;
    Save();
}
} // namespace

void GraphicsOptions_Load()
{
    std::vector<uint8_t> text;
    Json file;
    std::string why;
    if (platform::ReadWholeFile(OptionsPath(), &text))
        Json::Parse({reinterpret_cast<const char*>(text.data()), text.size()}, &file, &why);
    const auto take = [&](GraphicsOption& option)
    {
        uint64_t kept = 0;
        const Json* const value = file.GetKind() == Json::Kind::Object ? file.Find(option.key) : nullptr;
        if (value && value->GetUnsigned(&kept))
        {
            const OptionValue* const end = option.values + option.valueCount;
            const OptionValue* const found =
                std::find_if(option.values, end, [&](const OptionValue& each) { return each.value == kept; });
            if (found != end)
                option.current = static_cast<int32_t>(found - option.values);
        }
        option.apply(option.values[option.current].value);
    };
    std::for_each(std::begin(s_options), std::end(s_options), take);
    std::for_each(std::begin(s_rayOptions), std::end(s_rayOptions), take);
    std::for_each(std::begin(s_gameOptions), std::end(s_gameOptions), take);
    uint32_t width = 0;
    uint32_t height = 0;
    Display_GetWindowSize(&width, &height);
    render::SetWantedWindowSize(width, height);
    platform::SetFullScreenKeyHandler(KeepFullScreen);
    platform::SetFrameRateKeyHandler(KeepFrameRate);
}

const char16_t* GraphicsOptions_Title(GraphicsPage page)
{
    switch (page)
    {
    case GraphicsPage::Rtx: return u"RTX";
    case GraphicsPage::Mods: return kModsTitle;
    case GraphicsPage::Game: return u"GAME SETTINGS";
    default: return u"GRAPHICS";
    }
}

int32_t GraphicsOptions_Count(GraphicsPage page)
{
    switch (page)
    {
    case GraphicsPage::Rtx: return static_cast<int32_t>(std::size(s_rayOptions));
    case GraphicsPage::Mods: return ModsMenu_Count();
    case GraphicsPage::Game: return kSpeechSizeRow + 1 + static_cast<int32_t>(std::size(s_gameOptions));
    default: return kRtxRow + 1;
    }
}

bool GraphicsOptions_OpensRtx(GraphicsPage page, int32_t index)
{
    return page == GraphicsPage::Options && index == kRtxRow;
}

void GraphicsOptions_GetText(GraphicsPage page, int32_t index, char16_t* text, int32_t size)
{
    if (page == GraphicsPage::Mods)
    {
        ModsMenu_GetText(index, text, size);
        return;
    }
    if (GraphicsOptions_OpensRtx(page, index))
    {
        const char16_t* const note = render::TracesRays() ? u"" : u" (NEEDS D3D12 AND A CARD WITH RAY TRACING)";
        WString_Printf(text, size, u"RTX%s", note);
        return;
    }
    if (IsSpeechSize(page, index))
    {
        WString_Printf(text, size, u"LARGE DIALOGUE TEXT: %s", SpeechBubble_IsSpeechBig() ? u"ON" : u"OFF");
        return;
    }
    const GraphicsOption& option = OptionOf(page, index);
    const OptionValue& current = option.values[option.current];
    WString_Printf(text, size, u"%s: %s%s", option.name, current.text,
                   option.note ? option.note(current.value) : u"");
}

void GraphicsOptions_Step(GraphicsPage page, int32_t index, int32_t direction)
{
    if (page == GraphicsPage::Mods)
    {
        ModsMenu_Step(index);
        return;
    }
    if (GraphicsOptions_OpensRtx(page, index))
        return;
    if (IsSpeechSize(page, index))
    {
        SpeechBubble_SetSpeechBig(!SpeechBubble_IsSpeechBig());
        return;
    }
    GraphicsOption& option = OptionOf(page, index);
    option.current = (option.current + (direction < 0 ? option.valueCount - 1 : 1)) % option.valueCount;
    option.apply(option.values[option.current].value);
    if (option.sizesWindow)
    {
        uint32_t width = 0;
        uint32_t height = 0;
        Display_GetWindowSize(&width, &height);
        platform::ResizeGameWindow(width, height);
    }
    Save();
}
