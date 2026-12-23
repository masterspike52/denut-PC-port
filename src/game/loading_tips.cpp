#include "game/loading_tips.h"

#include "core/io/file_requests.h"
#include "core/string_util.h"
#include "game/html_text.h"
#include "game/localization.h"
#include "game/named_assets.h"
#include "game/speech_bubble.h"
#include "game/transitions.h"
#include "libraries/xui.h"
#include "platform/platform.h"

namespace
{
constexpr int32_t kLoadingTipsScene = 101;
constexpr int32_t kStyleSize = 256;
constexpr int32_t kTextSize = 2048;
constexpr uint32_t kLocaleUnitedStates = 36; // by the XDK's numbering
constexpr uint32_t kLastEnglishLanguage = 1;
} // namespace

void* g_speechBubbleClass;     // 0x82E0BC54
void* g_speechBubbleBaseClass; // 0x82E0BC50

// 0x82565A40
SpeechBubble* SpeechBubble_FromObject(void* object)
{
    if (!g_speechBubbleClass)
    {
        g_speechBubbleClass = XuiFindClass(u"XuiClass_SpeechBubble");
        g_speechBubbleBaseClass = XuiFindClass(u"XuiHtmlControl");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<SpeechBubble*>(instance);
}

// 0x82565AB8
int32_t LoadingTips_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new LoadingTips();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x82565B38. Reads the tip and online notice's surrounding styles from the stylesheet.
LoadingTips::LoadingTips() : UIScene(kLoadingTipsScene)
{
    AssetId id = 0;
    NamedAssets_Find("htmlstylesheet", &id);
    void* const sheet = Asset_Get(&id, 0);
    HtmlText_ReadStyle(sheet, "loadingtip_prefix", tipPrefix, kStyleSize);
    HtmlText_ReadStyle(sheet, "loadingtip_postfix", tipPostfix, kStyleSize);
    HtmlText_ReadStyle(sheet, "onlinenotice_prefix", noticePrefix, kStyleSize);
    HtmlText_ReadStyle(sheet, "onlinenotice_postfix", noticePostfix, kStyleSize);
    Asset_Release(sheet);
    skipsDisabledControls = 1;
}

// 0x82565C28 is the deleting form: ends the multiplayer launch, then UIScene's destructor and Mem_Free.
LoadingTips::~LoadingTips()
{
    g_usesMultiplayerTips = 0;
}

// 0x82565C90. Captions the scene, shows the online notice for a multiplayer launch in the United States in English,
// and shows the first tip.
int32_t LoadingTips::OnInit(const void*)
{
    XuiElementGetChildById(object, u"tipsText", &tipsText);
    XuiElementGetChildById(object, u"loadingText", &loadingText);
    XuiElementGetChildById(object, u"onlineNotice", &onlineNotice);
    speechBubble = SpeechBubble_FromObject(tipsText);
    const SpeechBubbleText start = {0, 0, u"", 5};
    const SpeechBubbleTyping typing = {0.0f, 2.0f, 2.0f, 0};
    SpeechBubble_SetTyping(speechBubble, &start, &typing);

    char16_t caption[kStyleSize];
    char16_t text[kTextSize];
    GameText_GetFrontEnd("loadingtips_caption", caption, kStyleSize, 1);
    WString_CopyS(text, kTextSize, tipPrefix);
    WString_AppendS(text, kTextSize, caption);
    WString_AppendS(text, kTextSize, tipPostfix);
    XuiControlSetText_Inline(loadingText, text);

    const bool notice =
        platform::GetLocale() == kLocaleUnitedStates && static_cast<uint32_t>(g_languageIndex) <= kLastEnglishLanguage;
    if (g_usesMultiplayerTips && notice)
    {
        GameText_GetFrontEnd("onlinenotice", caption, kStyleSize, 1);
        WString_CopyS(text, kTextSize, noticePrefix);
        WString_AppendS(text, kTextSize, caption);
        WString_AppendS(text, kTextSize, noticePostfix);
        XuiControlSetText_Inline(onlineNotice, text);
        XuiElementSetShow(onlineNotice, 1);
    }
    LoadingTips_NextTip(this);
    return 1;
}
