#include "game/boggys_gym.h"

#include <initializer_list>
#include <memory>
#include <string>

#include "core/asset_key.h"
#include "core/block_pool.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/string_util.h"
#include "game/achievements.h"
#include "game/challenges.h"
#include "game/entity.h"
#include "game/game_callback3.h"
#include "game/ingame_view.h"
#include "game/loading_screen.h"
#include "game/named_assets.h"
#include "game/player_stats.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/xui.h"

int32_t g_minigameButtonMenus = 64; // 0x82D8BEEC

namespace
{
constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);
constexpr int32_t kBoggysGymScene = 33;
constexpr uint32_t kMessageNotify = 14;
constexpr int32_t kNotifyFocus = 2;
constexpr int32_t kUpgrades = 3;
constexpr int32_t kMaxLevel = 3;
constexpr uint32_t kSpeed = 0;
constexpr uint32_t kStamina = 1;
constexpr uint32_t kStrength = 2;
constexpr int32_t kIdle = 0;
constexpr int32_t kWaiting = 1;
constexpr int32_t kLeaving = 2;
constexpr int32_t kNotesCounter = 90; // counters index 90, offset 0x168
constexpr int32_t kBuyCue = 0;
constexpr int32_t kFocusCue = 2;
constexpr uint32_t kAchievementGymUpgrade = 20;
constexpr int32_t kMsgActorUpgradeReceived = 178; // what the avatar is sent with the upgrade bought
constexpr int32_t kButtonMenus = 4;  // when g_minigameButtonMenus is -1
constexpr uint32_t kAllGroups = 0xFFFF;
constexpr uint8_t kAnyDatabase = 0xFF;
constexpr uint32_t kKeySize = 64;
constexpr int32_t kTextSize = 2048;
constexpr const char* kSection = "boggysgym"; // off_82D8C008[0]
// dword_820FF650: each upgrade's first game flag, one per level bought.
constexpr int32_t kUpgradeFlags[kUpgrades] = {1425, 1428, 1431};

struct UpgradeMessage : WorldMessage
{
    uint32_t upgrade; // 0x04, the upgrade
};

Profile* ScenePlayer(const UIScene* scene)
{
    return scene->userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

// The player's avatar, or null when the player isn't a local one.
Entity* PlayerAvatar(const Profile* player)
{
    if (!player || player->isAI || static_cast<uint32_t>(player->padIndex) >= 4)
        return nullptr;
    return g_uiWorld->players[player->padIndex].entity;
}

// The upgrade's price at the level, 0 for an unknown upgrade.
int32_t Price(const BoggysGymSettings* settings, uint32_t kind, int32_t level)
{
    if (kind == kSpeed)
        return static_cast<int32_t>(settings->speedPrices[level]);
    if (kind == kStamina)
        return static_cast<int32_t>(settings->staminaPrices[level]);
    if (kind == kStrength)
        return static_cast<int32_t>(settings->strengthPrices[level]);
    return 0;
}

RingQueueHolder* DialogQueue(const BoggysGym* scene)
{
    return scene->app->activeWorld->level->dialogQueue;
}

// Takes input again, greeting the player unless a dialog is being waited on.
void Resume(BoggysGym* scene)
{
    if (scene->state != kWaiting)
        BoggysGym_c_QueueDialog(scene, &scene->settings->speedDialog);
    scene->usesSceneStacks = 1;
    XuiElement_FocusForUser(scene->object, scene->userIndex);
}

// The Xbox prints "<section>_<text>" into 64 bytes with "%s_%ls"; the texts are ASCII, narrowed one by one here.
void LocalizeText(BoggysGym* scene, void* element, char16_t* text)
{
    std::string key = std::string(kSection) + "_";
    for (const char16_t* c = XuiTextElement_GetText(element); *c; ++c)
        key += static_cast<char>(*c);
    if (key.size() > kKeySize - 1)
        key.resize(kKeySize - 1);
    text[0] = 0;
    LocTextReader_Get(&scene->texts, key.c_str(), text, kTextSize, 1);
    XuiTextElement_SetText(element, text);
}
} // namespace

// 0x825CBE38
int32_t BoggysGym_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new BoggysGym();
    if (!scene)
        return kEOutOfMemory;
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825CBEE0. Opens the loctext and raises the frontend world's groups.
BoggysGym::BoggysGym() : UIScene(kBoggysGymScene)
{
    AssetId id = 0;
    NamedAssets_Find("showdowntown_loctext", &id);
    LocTextReader_Open(&texts, &id, "showdowntown");
    EntityGroupPauses_HoldOrRelease(&g_uiWorld->holds, kAllGroups, 0);
}

// 0x825CBFC8 is BoggysGym's deleting dtor: the body below, then Mem_Free.
// 0x825CC018. Lets go of the notes display, its camera, the world's groups and its assets.
BoggysGym::~BoggysGym()
{
    if (UIScene* const notes = IngameView_GetNotesDisplayScene(g_app->layoutStack, ScenePlayer(this)))
        --static_cast<NotesDisplay*>(notes)->holdCount;
    CameraSystem_RemoveCamera(&camera);
    if (g_uiWorld)
        EntityGroupPauses_HoldOrRelease(&g_uiWorld->holds, kAllGroups, 1);
    Asset_Release(const_cast<BoggysGymSettings*>(settings));
    if (texts.data)
    {
        Asset_Release(texts.data);
        texts.data = nullptr;
    }
}

// 0x825CBEB8. A focus notify goes to BoggysGym_c_OnFocusMoved.
int32_t BoggysGym::ProcessMessage(XuiMessage* message)
{
    if (message->id == kMessageNotify)
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        if (notify->kind == kNotifyFocus)
            return BoggysGym_c_OnFocusMoved(this, notify->source);
    }
    return UIScene::ProcessMessage(message);
}

// 0x825CC0F8. Finds the elements, shows the levels bought, frames Boggy and greets the player.
int32_t BoggysGym::OnInit(const void*)
{
    static constexpr const char16_t* kIds[kUpgrades] = {u"speed", u"stamina", u"strength"};
    for (int32_t i : {0, 2, 1})
    {
        BoggysGymUpgrade& upgrade = upgrades[i];
        const std::u16string name = kIds[i];
        XuiElementGetChildById(object, (name + u"Cursor").c_str(), &upgrade.cursor);
        XuiElementGetChildById(object, (name + u"Price").c_str(), &upgrade.price);
        XuiElementGetChildById(object, (name + u"Button").c_str(), &upgrade.button);
        for (int32_t j = 0; j < kMaxLevel; ++j)
        {
            const std::u16string indicator = name + u"Indicator" + static_cast<char16_t>(u'1' + j);
            XuiElementGetChildById(object, (indicator + u"Off").c_str(), &upgrade.indicatorsOff[j]);
        }
        for (int32_t j = 0; j < kMaxLevel; ++j)
        {
            const std::u16string indicator = name + u"Indicator" + static_cast<char16_t>(u'1' + j);
            XuiElementGetChildById(object, (indicator + u"On").c_str(), &upgrade.indicatorsOn[j]);
        }
        XuiElementGetChildById(object, (name + u"SoldOut").c_str(), &upgrade.soldOut);
    }
    XuiElementGetChildById(object, u"backButton", &backButton);
    XuiElementGetChildById(object, u"titleText", &titleText);
    XuiElementGetChildById(object, u"strengthLabel", &strengthLabel);
    XuiElementGetChildById(object, u"staminaLabel", &staminaLabel);
    XuiElementGetChildById(object, u"speedLabel", &speedLabel);
    BoggysGym_c_SetLocalizedText(this);

    AssetId id = 0;
    NamedAssets_Find("showdowntownsettings_boggysgym", &id);
    settings = static_cast<const BoggysGymSettings*>(Asset_Get(&id, 1));

    Profile* const player = ScenePlayer(this);
    // The Xbox doesn't check for no avatar.
    const ActorBody* const body = PlayerAvatar(player)->body;
    BoggysGym_c_UpdateUpgradeDisplay(this, kSpeed, body->gymLevels[kSpeed]);
    BoggysGym_c_UpdateUpgradeDisplay(this, kStrength, body->gymLevels[kStrength]);
    BoggysGym_c_UpdateUpgradeDisplay(this, kStamina, body->gymLevels[kStamina]);

    usesSceneStacks = 1;
    Camera_Init(&camera, "BoggysGymCamera", 2);
    CameraSystem_AddCamera(Player_SlotFromController(player), &camera, 1);
    needsFraming = 1;
    Resume(this);
    state = kIdle;

    const int32_t notes = g_session.players[0]->counters[kNotesCounter];
    IngameView_ShowNotesDisplay(player, 0, 9, 1, -1, -1, -1, notes, notes, 0.0f, 0.0f, 0.2f, 0);
    buttonMenus = g_minigameButtonMenus == -1 ? kButtonMenus : g_minigameButtonMenus;
    IngameView_ShowButtonMenu(player, buttonMenus);
    FullButtonMenu_SetALabel(player, "buy");
    FullButtonMenu_SetBLabel(player, "back");
    return 1;
}

// 0x825CC5A0. The back button leaves; an upgrade's button buys it.
int32_t BoggysGym::OnPressing(void* source, int32_t, uint8_t)
{
    if (source == backButton)
    {
        if (state != kLeaving)
            BoggysGym_c_SetState(this, kLeaving);
        return 0;
    }
    for (uint32_t i = 0; i < kUpgrades; ++i)
    {
        if (source == upgrades[i].button)
            BoggysGym_c_PurchaseUpgrade(this, i);
    }
    return 0;
}

// 0x825CC618. Puts the cursor on the focused upgrade and has Boggy talk about it.
int32_t BoggysGym_c_OnFocusMoved(BoggysGym* scene, void* source)
{
    // The Xbox doesn't check for no avatar.
    const ActorBody* const body = PlayerAvatar(ScenePlayer(scene))->body;
    if (scene->hadSelectionChange)
        Audio_PlayCueFromTable(g_frontendSounds, kFocusCue);
    const BoggysGymSettings* const settings = scene->settings;
    for (int32_t i = 0; i < kUpgrades; ++i)
    {
        if (source != scene->upgrades[i].button)
            continue;
        for (int32_t j = 0; j < kUpgrades; ++j)
            XuiElementSetShow(scene->upgrades[j].cursor, j == i);
        const bool soldOut = body->gymLevels[i] >= kMaxLevel;
        const AssetId* dialog = nullptr;
        if (i == static_cast<int32_t>(kSpeed))
            dialog = soldOut ? &settings->speedSoldOutDialog : &settings->speedDialog;
        else if (i == static_cast<int32_t>(kStamina))
            dialog = soldOut ? &settings->staminaSoldOutDialog : &settings->staminaDialog;
        else
            dialog = soldOut ? &settings->strengthSoldOutDialog : &settings->strengthDialog;
        BoggysGym_c_QueueDialog(scene, dialog);
    }
    return 0;
}

// 0x825CC780. Once the dialog queue empties, takes input again; when leaving, closes the full viewport first.
void BoggysGym::Update(float)
{
    if (transitionState != 0)
        return;
    if (state != kWaiting && state != kLeaving)
        return;
    if (RingQueue_Count(DialogQueue(this)))
        return;
    if (state == kLeaving)
        IngameView_HideFullViewport(g_app->layoutStack, ScenePlayer(this));
    Resume(this);
    state = kIdle;
}

// 0x825CC9D0. Buys the upgrade's next level if the first player has the notes, then has Boggy say so.
void BoggysGym_c_PurchaseUpgrade(BoggysGym* scene, uint32_t kind)
{
    Profile* const first = g_session.players[0];
    Profile* const player = ScenePlayer(scene);
    // The Xbox doesn't check for no avatar.
    Entity* const avatar = PlayerAvatar(player);
    ActorBody* const body = avatar->body;
    const BoggysGymSettings* const settings = scene->settings;
    const int32_t level = body->gymLevels[kind];
    if (level < kMaxLevel)
    {
        const int32_t price = Price(settings, kind, level);
        if (first->counters[kNotesCounter] < price)
        {
            BoggysGym_c_QueueDialog(scene, &settings->notEnoughNotesDialog);
            scene->state = kWaiting;
        }
        else
        {
            actorBody_SetGymLevel(body, kind, level + 1);
            Player_SetFlag(g_session.players[0], 0, static_cast<uint32_t>(kUpgradeFlags[kind] + level), true);
            Player_SpendNotes(g_session.players[0], price);
            Audio_PlayCueFromTable(g_frontendSounds, kBuyCue);
            BoggysGym_c_UpdateUpgradeDisplay(scene, kind, body->gymLevels[kind]);
            Player_AwardAchievement(player, kAchievementGymUpgrade);
            UpgradeMessage message;
            WorldMessage_Init(&message, kMsgActorUpgradeReceived);
            message.upgrade = kind;
            reinterpret_cast<WorldEntityObject*>(avatar)->HandleMessage(&message);
        }
    }
    if (kind >= kUpgrades)
        return;
    const AssetId* dialog = nullptr;
    if (level == kMaxLevel)
    {
        dialog = kind == kSpeed ? &settings->speedSoldOutDialog : kind == kStamina ? &settings->staminaSoldOutDialog : &settings->strengthSoldOutDialog;
    }
    else
    {
        if (scene->state == kWaiting)
            return;
        dialog = kind == kSpeed ? &settings->speedBoughtDialog : kind == kStamina ? &settings->staminaBoughtDialog : &settings->strengthBoughtDialog;
    }
    BoggysGym_c_QueueDialog(scene, dialog);
}

// 0x825CCC40. Queues the dialog unless the scene is leaving or the asset isn't there; nonzero once queued.
int32_t BoggysGym_c_QueueDialog(BoggysGym* scene, const AssetId* dialog)
{
    RingQueueHolder* const queue = DialogQueue(scene);
    if (scene->isLeaving || !*dialog)
        return 0;
    AssetKey key(*dialog);
    if (!FileManager_Contains(&key, kAnyDatabase))
        return 0;
    return Dialog_QueueAsset(queue, dialog, nullptr, ScenePlayer(scene), "", 1, nullptr, 0, nullptr, 0, 0, 0,
                                0) != 0;
}

// 0x825CCD28. Switches mode: 0 greets and takes input, 1 says the notes fall short, 2 says goodbye and leaves.
void BoggysGym_c_SetState(BoggysGym* scene, int32_t mode)
{
    if (mode == kIdle)
    {
        Resume(scene);
    }
    else if (mode == kWaiting)
    {
        BoggysGym_c_QueueDialog(scene, &scene->settings->notEnoughNotesDialog);
    }
    else if (mode == kLeaving && scene->state != kLeaving)
    {
        IngameView_HideButtonMenu(ScenePlayer(scene), scene->buttonMenus, 0);
        XuiElementSetShow(scene->object, 0);
        scene->usesSceneStacks = 0;
        UIScene_UnregisterFocus(scene);
        BoggysGym_c_QueueDialog(scene, &scene->settings->leaveDialog);
        scene->isLeaving = 1;
    }
    scene->state = mode;
}

// 0x825CCE18. Lights an indicator per level bought, and shows the next level's price or "sold out".
void BoggysGym_c_UpdateUpgradeDisplay(BoggysGym* scene, uint32_t kind, int32_t level)
{
    auto text = std::make_unique<char16_t[]>(kTextSize);
    BoggysGymUpgrade& upgrade = scene->upgrades[kind];
    for (int32_t i = 0; i < level; ++i)
    {
        XuiElementSetShow(upgrade.indicatorsOff[i], 0);
        XuiElementSetShow(upgrade.indicatorsOn[i], 1);
    }
    for (int32_t i = level < 0 ? 0 : level; i < kMaxLevel; ++i)
    {
        XuiElementSetShow(upgrade.indicatorsOff[i], 1);
        XuiElementSetShow(upgrade.indicatorsOn[i], 0);
    }
    if (level == kMaxLevel)
    {
        XuiElementSetShow(upgrade.price, 0);
        XuiElementSetShow(upgrade.soldOut, 1);
        return;
    }
    WString_Printf(text.get(), kTextSize, u"%d", Price(scene->settings, kind, level));
    XuiTextElement_SetText(upgrade.price, text.get());
    XuiElementSetShow(upgrade.soldOut, 0);
}

// 0x825CCF88. The title and the three labels, from "boggysgym_<text>".
void BoggysGym_c_SetLocalizedText(BoggysGym* scene)
{
    auto text = std::make_unique<char16_t[]>(kTextSize);
    for (void* const element : {scene->titleText, scene->strengthLabel, scene->staminaLabel, scene->speedLabel})
        LocalizeText(scene, element, text.get());
}
