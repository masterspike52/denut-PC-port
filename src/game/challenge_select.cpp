#include "game/challenge_select.h"

#include <cstring>
#include <memory>
#include <string>

#include "core/string_util.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "game/entity.h"
#include "game/frontend.h"
#include "game/game_callback3.h"
#include "game/level_load.h"
#include "game/level_script.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kChallengeSelectScene = 28;
constexpr const char* kTitleSection = "challengeselect"; // off_82D8C060[0]
constexpr int32_t kKeySize = 64;
constexpr int32_t kCaptionSize = 2048;
constexpr int32_t kNameSize = 80;
constexpr int32_t kBackSound = 1; // frontend sound 1
constexpr int32_t kMoveSound = 2; // frontend sound 2
constexpr uint32_t kMessageNotify = 14;
constexpr int32_t kNotifyFocusMoved = 4;

XuiClassList* ListFromHandle(void* object, void*& listClass, void*& baseClass, const char16_t* name)
{
    if (!listClass)
    {
        listClass = XuiFindClass(name);
        baseClass = XuiFindClass(u"XuiList");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<XuiClassList*>(instance);
}

// The challenge's first type 1 record, which names it; the records end at a type 0 one.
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

std::u16string::size_type Length(const char16_t* text)
{
    return std::char_traits<char16_t>::length(text);
}
} // namespace

void* g_challengeSelectClass;         // 0x82E10280
void* g_challengeSelectBaseClass;     // 0x82E1027C
void* g_challengeSelectListClass;     // 0x82E10278
void* g_challengeSelectListBaseClass; // 0x82E10274

// 0x8255E5F8
int32_t ChallengeSelect_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new ChallengeSelect();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

ChallengeSelect::ChallengeSelect() : UIScene(kChallengeSelectScene)
{
    AssetId id = 0;
    NamedAssets_Find("frontend_loctext", &id);
    LocTextReader_Open(&locText, &id, "frontend");
    skipsDisabledControls = 1;
}

// 0x8255E6A8
int32_t ChallengeSelect_ListChallenges_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new ChallengeSelect_ListChallenges();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x8255E728
void ChallengeSelect::OnDestroy()
{
    if (locText.data)
    {
        Asset_Release(locText.data);
        locText.data = nullptr;
    }
}

// 0x8255E768. Fills the list from the autobegin list and looks the title up by its own text. The Xbox prints the
// key with "%s_%ls" into 64 bytes; the texts are ASCII, narrowed one by one here.
int32_t ChallengeSelect::OnInit(const void*)
{
    XuiElementGetChildById(object, u"backButton", &backButton);
    XuiElementGetChildById(object, u"yButton", &yButton);
    XuiElementGetChildById(object, u"challengeSelectTitleText", &titleText);
    XuiElementGetChildById(object, u"challengeList", &challengeList);
    auto* const list = static_cast<ChallengeSelect_ListChallenges*>(
        ListFromHandle(challengeList, g_challengeSelectListClass, g_challengeSelectListBaseClass, u"ChallengeSelect_ListChallenges"));
    AssetId id = 0;
    NamedAssets_Find("challenge_autobegin_list", &id);
    if (id)
    {
        list->autobeginList = Asset_Get(&id, 0);
        list->itemCount = static_cast<int32_t>(Asset_GetSize(list->autobeginList) / sizeof(ChallengeAutobeginEntry));
    }
    XuiClassList_InsertItemsAtTop(list, list->itemCount);

    std::string key = std::string(kTitleSection) + "_";
    for (const char16_t* c = XuiTextElement_GetText(titleText); *c; ++c)
        key += static_cast<char>(*c);
    if (key.size() > kKeySize - 1)
        key.resize(kKeySize - 1);
    auto caption = std::make_unique<char16_t[]>(kCaptionSize);
    LocTextReader_Get(&locText, key.c_str(), caption.get(), kCaptionSize, 1);
    XuiTextElement_SetText(titleText, caption.get());
    return 1;
}

// 0x8255E8E0. Pauses the worlds while it's up.
void ChallengeSelect::OnTransitionIn()
{
    UI_AddPauseHold();
    UIScene::OnTransitionIn();
}

// 0x8255E910. Lets the worlds go on once it's gone.
void ChallengeSelect::OnTransitionedOut()
{
    if (g_uiPauseHolds > 0 && --g_uiPauseHolds == 0)
        Worlds_Resume();
}

// 0x8255E938. Back goes back; the list starts its challenge, from the first player's avatar when its scene is
// the frontend world's, else by loading it.
int32_t ChallengeSelect::OnPressing(void* source, int32_t, uint8_t)
{
    if (source == backButton)
    {
        Audio_PlayCueFromTable(g_frontendSounds, kBackSound);
        UIScene_GoBack(this);
        return 0;
    }
    if (source != challengeList)
        return 0;

    const int32_t index = XuiList_GetCurrentItem(challengeList);
    AssetId id = 0;
    NamedAssets_Find("challenge_autobegin_list", &id);
    if (!id)
        return 1;
    void* const list = Asset_Get(&id, 0);
    const auto* const entry = static_cast<const ChallengeAutobeginEntry*>(list) + index;
    if (entry)
    {
        GameWorld* const world = g_uiWorld;
        const bool here = Movie_SameAsset(world, &entry->scene);
        const LevelScript* const script = here ? Level_CurrentScript() : nullptr;
        if (!here || (script && script->isReplay))
        {
            Level_LeaveForScene(&entry->scene, world, 0, nullptr);
            std::memcpy(&g_pendingLevelLoad, entry, sizeof(g_pendingLevelLoad));
            g_showsFinishedGame = 0;
        }
        else if (const Profile* const player = g_session.players[0]; player && !player->isAI)
        {
            const auto pad = static_cast<uint32_t>(player->padIndex);
            Entity* const avatar = pad < 4 ? world->players[pad].entity : nullptr;
            if (avatar)
            {
                std::memcpy(&g_pendingLevelLoad, entry, sizeof(g_pendingLevelLoad));
                g_showsFinishedGame = 0;
                Entity_ArriveForPendingChallenge(avatar);
                UIScene_Close(this);
            }
        }
    }
    Asset_Release(list);
    return 1;
}

// 0x8255EAD0 is the deleting form: lets the autobegin list go, then the base's destructor and Mem_Free.
ChallengeSelect_ListChallenges::~ChallengeSelect_ListChallenges()
{
    itemCount = 0;
    if (autobeginList)
    {
        Asset_Release(autobeginList);
        autobeginList = nullptr;
    }
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t ChallengeSelect_ListChallenges::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x8255EB30. "World : challenge" from the challenge's type 1 record, or nothing when either is missing.
int32_t ChallengeSelect_ListChallenges::FillItem(int32_t index, GameListItem* item)
{
    auto text = std::make_unique<char16_t[]>(kCaptionSize);
    const auto* const entries = static_cast<const ChallengeAutobeginEntry*>(autobeginList);
    const auto* const records = static_cast<const ChallengeGameRecord*>(Asset_Get(&entries[index].challenge, 1));
    // The Xbox reads the keys from a null record when the challenge has no type 1 one.
    const ChallengeGameRecord* const record = FindChallengeRecord(records);
    char16_t world[kNameSize] = {};
    char16_t name[kNameSize] = {};
    GameText_GetChallenge(record ? record->worldNameKey : "", world, kNameSize, 1);
    GameText_GetChallenge(record ? record->nameKey : "", name, kNameSize, 1);
    if (Length(world) > 0 && Length(name) > 0)
        WString_Printf(text.get(), kCaptionSize, u"%s : %s", world, name);
    ListItem_SetText(item, 0, text.get());
    if (records)
        Asset_Release(const_cast<ChallengeGameRecord*>(records));
    return 1;
}

// 0x82CC58A8, shared
int32_t ChallengeSelect_ListChallenges::GetItemCount()
{
    return itemCount;
}

// 0x8255EC70
void ChallengeSelect_RegisterClasses()
{
    XuiClassInfo info{};
    info.name = u"ChallengeSelect";
    info.baseName = u"XuiScene";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = ChallengeSelect_CreateInstance;
    info.destroy = XuiCppScene_DestroyInstance;
    void* handle = nullptr;
    XuiRegisterClass(&info, &handle);
    g_challengeSelectClass = XuiFindClass(u"ChallengeSelect");
    g_challengeSelectBaseClass = XuiFindClass(u"XuiScene");

    info = XuiClassInfo{};
    info.name = u"ChallengeSelect_ListChallenges";
    info.baseName = u"XuiList";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = ChallengeSelect_ListChallenges_CreateInstance;
    info.destroy = XuiCppList_DestroyInstance;
    XuiRegisterClass(&info, &handle);
    g_challengeSelectListClass = XuiFindClass(u"ChallengeSelect_ListChallenges");
    g_challengeSelectListBaseClass = XuiFindClass(u"XuiList");
}

// The vtable holds UIScene_ProcessMessageWithMoveSound itself here.
int32_t ChallengeSelect::ProcessMessage(XuiMessage* message)
{
    return UIScene_ProcessMessageWithMoveSound(this, message);
}

// 0x825660F8
int32_t UIScene_ProcessMessageWithMoveSound(UIScene* scene, XuiMessage* message)
{
    if (message->id != kMessageNotify ||
        static_cast<const XuiNotifyData*>(message->payload)->kind != kNotifyFocusMoved)
        return scene->UIScene::ProcessMessage(message);
    if (scene->hadSelectionChange)
        Audio_PlayCueFromTable(g_frontendSounds, kMoveSound);
    else
        scene->hadSelectionChange = 1;
    return 0;
}
