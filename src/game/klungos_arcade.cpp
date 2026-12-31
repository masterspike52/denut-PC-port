#include "game/klungos_arcade.h"

#include <algorithm>
#include <cstdlib>
#include <string>

#include "core/math.h"
#include "core/string_util.h"
#include "game/achievements.h"
#include "game/audio.h"
#include "game/engine.h"
#include "game/game_mode.h"
#include "game/ingame_view.h"
#include "game/input.h"
#include "game/level_script.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "libraries/xui.h"

EntitySceneControlBanjoXKlungosArcade* g_klungosArcade; // 0x82E19AE8
KlungosDLC* g_klungosDLC;                               // 0x82E19AD8
KlungosDLCCredits* g_klungosDLCCredits;                 // 0x82E1A904

namespace
{
constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);
constexpr int32_t kTextSize = 2048;
constexpr size_t kKeySize = 64;
constexpr const char* kArcadeSection = "klungosarcade"; // off_82D8BFFC[0]
constexpr const char* kDlcSection = "klungosdlc";       // off_82D8C014[0]
constexpr uint8_t kSharedSlot = 255;
constexpr uint32_t kMessageNotify = 14;
constexpr int32_t kNotifyFocus = 2;
constexpr uint32_t kButtonStart = 0x10;
constexpr uint32_t kButtonA = 0x1000;
constexpr uint32_t kButtonB = 0x2000;
constexpr int32_t kGameplayPaused = 2; // g_gameplayState while the game is paused
constexpr uint8_t kStorageBoxUp = 1;   // g_storageBoxState while the storage device box is up
constexpr int32_t kArcadeGameWon = 6;  // KlungosArcadePlayer::state once a level is won
constexpr int32_t kDlcGameWon = 14;    // KlungosDLCShip::state once a level is won
constexpr int32_t kArcadeLevels = 5;
constexpr int32_t kDlcLevels = 8;
constexpr int32_t kDlcAllWon = 9; // KlungosDLC::openLevelCount once every level is won
constexpr int32_t kCreditLines = 16;
constexpr float kCreditsFadeTime = 120.0f;      // the end's text fades out over this much (the DLC's: of the ship's x)
constexpr float kArcadeCreditsEndTime = 150.0f; // and the arcade's credits close after this much
constexpr float kDlcCreditsEndTime = 149.0f;    // and the DLC's, unless its overlays come first
constexpr float kDlcOverlaysAt = 0.96f; // the DLC's overlays show once the ship's x passes this much of the width
constexpr float kDlcShipResetX = -200.0f;

// What a scene closes with: where the machine goes next (KlungosArcade_ShowScreen, KlungosDLC_SetState).
enum : int32_t
{
    kToQuit = 1,
    kToSplash = 2,
    kToMainMenu = 3,
    kToLevelMenu = 4,
    kToCredits = 5,
    kToPlay = 6,
};

// The DLC credits' steps (KlungosDLCCredits::creditsStep).
enum : int32_t
{
    kCreditsScrolling = 0,
    kCreditsEnd = 1,
    kCreditsOverlays = 2,
    kCreditsDialog = 3,
    kCreditsAfterDialog = 4,
    kCreditsFading = 5,
};

// The DLC machine's game states the credits set (KlungosDLCShip_SetState).
constexpr int32_t kDlcGameCreditsEnd = 13;
constexpr int32_t kDlcGameOverlays = 16;

// The arcade player's states KlungosArcadePlayer_SetState places it for.
constexpr int32_t kPlayerStart = 0;
constexpr int32_t kPlayerDying = 2;
constexpr int32_t kPlayerCredits = 5;

// The arcade's scenes IngameView_ShowFullViewport opens.
constexpr int32_t kSceneArcadeSplash = 38;
constexpr int32_t kSceneArcadeMainMenu = 39;
constexpr int32_t kSceneArcadeLevelMenu = 40;
constexpr int32_t kSceneArcadeCredits = 41;

constexpr float kFramesPerSecond = 30.0f;
constexpr int32_t kArcadeLevelsCounter = 228; // in the profile's counters, at 0x390: the arcade levels won
constexpr uint32_t kAchievementArcade = 0x26; // for winning the last level

template <typename Scene>
int32_t CreateScene(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new Scene();
    if (!scene)
        return kEOutOfMemory;
    scene->object = object;
    *instance = scene;
    return 0;
}

Profile* Owner(const UIScene* scene)
{
    return scene->userIndex == kSharedSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

// The buttons pressed since the pad's last sample.
uint32_t PadPressed(uint8_t slot)
{
    const PadState& state = g_controllerPads[slot]->padState;
    return state.samples[state.latestIndex].pressed;
}

void PlayCue(const EntitySceneControlBanjoXKlungosArcade* arcade, const uint32_t* cue)
{
    EntitySceneControlBanjoXKlungosArcade_PlaySound(arcade, cue);
}

void PlayCue(const KlungosDLC* dlc, const uint32_t* cue)
{
    KlungosDLC_PlaySoundCue(dlc, cue);
}

// Plays a cue on a world's audio workspace.
void PlayCueOn(const GameWorld* world, const uint32_t* cue)
{
    const uint32_t workspace = world->audioWorkspace;
    Audio_PlayCueHash(cue, workspace, 1.0f);
    LevelScript_RecordCue(nullptr, cue, nullptr, nullptr, workspace, false, nullptr, 1.0f);
}

void Close(UIScene* scene)
{
    IngameView_HideFullViewport(g_app->layoutStack, Owner(scene));
}

// On a 4:3 display the scene is stretched across it.
void FitDisplay(UIScene* scene, bool wide)
{
    if (wide)
        return;
    const float scale[3] = {1.3333334f, 1.0f, 1.0f};
    XuiElementSetScale(scene->object, scale);
}

// The "<section>_<text>" key, narrowed and cut to 63 characters as the Xbox's 64-byte printf does.
std::string Key(const char* section, const char16_t* text)
{
    std::string key = std::string(section) + "_";
    for (const char16_t* c = text; *c; ++c)
        key += static_cast<char>(*c);
    if (key.size() > kKeySize - 1)
        key.resize(kKeySize - 1);
    return key;
}

// Looks a key up in the in-game texts, or in the DLC's own.
void LookUp(const char16_t* key, char16_t* text, bool dlc)
{
    text[0] = 0;
    if (dlc)
        LocTextReader_Get(&g_klungosDlcText, Key(kDlcSection, key).c_str(), text, kTextSize, 1);
    else
        GameText_GetIngame(Key(kArcadeSection, key).c_str(), text, kTextSize, 1);
}

// Replaces a text element's key with the text it names.
void LocalizeText(void* element, char16_t* text, bool dlc = false)
{
    LookUp(XuiTextElement_GetText(element), text, dlc);
    XuiTextElement_SetText(element, text);
}

// The same for a control's own text.
void LocalizeControl(void* control, char16_t* text, bool dlc = false)
{
    LookUp(XuiSend_XM_CONTROL_GET_TEXT(control), text, dlc);
    XuiControlSetText_Inline(control, text);
}

// A focused button that's disabled.
bool FocusedDisabled(void* button)
{
    return XuiElementHasFocus(button) && !XuiControlIsEnabled(button);
}

// 0x825D4C10, both main menus' OnPressing: each button closes the menu with where it leads.
template <typename Menu>
int32_t PressMainMenuButton(Menu& menu, void* source)
{
    int32_t result = 0;
    if (source == menu.levelsButton)
        result = kToLevelMenu;
    else if (source == menu.creditsButton)
        result = kToCredits;
    else if (source == menu.quitButton)
        result = kToQuit;
    else
        return 0;
    menu.nextScreen = result;
    menu.isClosing = 1;
    return 1;
}

bool IsFocusNotify(const XuiMessage* message)
{
    return message->id == kMessageNotify && static_cast<const XuiNotifyData*>(message->payload)->kind == kNotifyFocus;
}

// Stops the music and names the next, when the arcade has a world.
void SwitchMusic(EntitySceneControlBanjoXKlungosArcade* arcade, const uint32_t* music)
{
    if (!arcade->world)
        return;
    AudioEmitter_Release(&arcade->musicEmitter, true, 1);
    arcade->currentMusic = music;
}

void ShowScene(EntitySceneControlBanjoXKlungosArcade* arcade, int32_t scene)
{
    IngameView_ShowFullViewport(g_app->layoutStack, arcade, scene, g_session.players[0]);
}
} // namespace

// 0x82448B98
void KlungosArcadeBoss_Reset(KlungosArcadeBoss* sprite)
{
    EntitySceneControlBanjoXKlungosArcade* const arcade = sprite->arcadeGame;
    KlungosArcadeSprite* const own = sprite->projectile;
    sprite->transformChanged = 1;
    sprite->turnSpeed = -0.2f;
    sprite->turnAcceleration = -0.3f;
    sprite->x = 294.0f;
    sprite->y = 144.0f;
    sprite->rotationAngle = 0.0f;
    own->transformChanged = 1;
    own->x = 285.0f;
    own->y = 135.0f;
    const D3DXVector2 pivot = {13.0f, static_cast<float>(sprite->textureRect.y2 - sprite->textureRect.y1)};
    KlungosArcadeSprite_SetPivot(sprite, &pivot);
    sprite->fallFramesStartTick = 83;
    sprite->transformChanged = 1;
    sprite->turnStartTick = 53;
    sprite->playerResumeTick = 73;
    sprite->fallTicks = 0;
    sprite->fallFrame = 0;
    sprite->projectileFrame = 0;
    sprite->projectileFrameTicks = 0;
    sprite->ticksPerProjectileFrame = 2;
    sprite->projectileFrameCount = 2;
    const float width = static_cast<float>(sprite->textureRect.x2 - sprite->textureRect.x1);
    const float height = static_cast<float>(sprite->textureRect.y2 - sprite->textureRect.y1);
    sprite->y = height * 0.5f + 144.0f;
    sprite->x = -(width * 0.5f - 294.0f);
    own->isVisible = 0;
    own->scaleX = 0.0f;
    own->scaleY = 0.0f;
    own->transformChanged = 1;
    sprite->before.isKnown = false;
    own->before.isKnown = false;
    sprite->throwTicks = 0;
    sprite->bossFrame = 0;
    sprite->projectileSpeed = arcade->projectileSpeed;
    sprite->bossFrameTicks = 0;
    sprite->ticksPerBossFrame = 9;
    sprite->bossFrameCount = 2;
    sprite->state = 0;
    sprite->minThrowTicks = static_cast<int32_t>(arcade->minThrowSeconds * kFramesPerSecond);
    sprite->maxThrowTicks = static_cast<int32_t>(arcade->maxThrowSeconds * kFramesPerSecond);
    sprite->throwDelay = std::rand() % (sprite->maxThrowTicks - sprite->minThrowTicks) + sprite->minThrowTicks;
}

// 0x82449338. State 2 stops the music, plays dyingCue and flips the player upside down.
void KlungosArcadePlayer_SetState(KlungosArcadePlayer* player, int32_t state)
{
    player->state = state;
    if (state == kPlayerStart)
    {
        player->x = 24.0f;
        player->y = -32.0f;
        player->scaleX = 1.0f;
        player->scaleY = 1.0f;
        player->transformChanged = 1;
        player->speedX = 0.0f;
        player->speedY = 0.0f;
        player->canJump = 0;
        player->before.isKnown = false;
    }
    if (state == kPlayerDying)
    {
        EntitySceneControlBanjoXKlungosArcade* const arcade = player->arcadeGame;
        SwitchMusic(arcade, nullptr);
        arcade->jingleEmitter.source = -1;
        AudioEmitter_PlayCue(&arcade->world->audioWorkspace, &arcade->jingleEmitter, &arcade->dyingCue, nullptr, 0, nullptr, nullptr,
                             1.0f);
        player->scaleX = 1.0f;
        player->scaleY = -1.0f;
        player->transformChanged = 1;
        player->speedX = 0.0f;
        player->speedY = player->deathSpeedY;
    }
    if (state == kPlayerCredits)
    {
        const EntitySceneControlBanjoXKlungosArcade* const arcade = player->arcadeGame;
        player->walkFrame = 0;
        player->walkFrameTicks = 0;
        player->x = -32.0f;
        player->y = static_cast<float>(arcade->screenHeight) * 0.5f;
        player->scaleX = 1.0f;
        player->scaleY = 1.0f;
        player->transformChanged = 1;
        KlungosArcadeSprite_SetTextureRect(player, player->texture, arcade->spriteRects[7]);
        player->before.isKnown = false;
    }
}

// 0x8244A7A8
void EntitySceneControlBanjoXKlungosArcade_PlaySound(const EntitySceneControlBanjoXKlungosArcade* arcade,
                                                     const uint32_t* cue)
{
    PlayCueOn(arcade->world, cue);
}

// 0x8244AD20
void KlungosArcade_ShowScreen(EntitySceneControlBanjoXKlungosArcade* arcade, int32_t result)
{
    arcade->requestedScreen = result;
    arcade->currentScreen = result;
    switch (result)
    {
    case kToSplash:
        SwitchMusic(arcade, nullptr);
        ShowScene(arcade, kSceneArcadeSplash);
        return;
    case kToMainMenu:
        SwitchMusic(arcade, &arcade->menuMusic);
        ShowScene(arcade, kSceneArcadeMainMenu);
        return;
    case kToLevelMenu:
        SwitchMusic(arcade, &arcade->menuMusic);
        ShowScene(arcade, kSceneArcadeLevelMenu);
        return;
    case kToCredits:
        KlungosArcadePlayer_SetState(arcade->player, kPlayerCredits);
        arcade->player->x = static_cast<float>(arcade->screenWidth + 100);
        arcade->player->transformChanged = 1;
        SwitchMusic(arcade, &arcade->levelMusic);
        ShowScene(arcade, kSceneArcadeCredits);
        return;
    case kToPlay:
        if (arcade->currentLevel == kArcadeLevels - 1)
        {
            KlungosArcadeBoss_Reset(arcade->levelBoss);
            SwitchMusic(arcade, &arcade->lastLevelMusic);
        }
        else
        {
            SwitchMusic(arcade, &arcade->levelMusic);
        }
        arcade->scrollX = 0.0f;
        arcade->backgroundScroll = 0.0f;
        arcade->scrollXBefore = 0.0f;
        arcade->backgroundScrollBefore = 0.0f;
        KlungosArcadePlayer_SetState(arcade->player, kPlayerStart);
        return;
    case kToQuit:
        SwitchMusic(arcade, nullptr);
        arcade->hasQuit = 1;
        return;
    default:
        return;
    }
}

// 0x8244AFB0
void KlungosArcade_OnLevelWonDialogDone(void*)
{
    g_klungosArcade->isDialogOpen = 0;
}

// 0x8244AFC8
void KlungosArcade_GoToNextLevel(EntitySceneControlBanjoXKlungosArcade* arcade)
{
    const int32_t next = arcade->currentLevel + 1;
    if (next >= kArcadeLevels)
    {
        arcade->currentLevel = 0;
        KlungosArcade_ShowScreen(arcade, kToCredits);
        return;
    }
    arcade->currentLevel = next;
    arcade->requestedScreen = kToLevelMenu;
    arcade->currentScreen = kToLevelMenu;
    SwitchMusic(arcade, &arcade->menuMusic);
    ShowScene(arcade, kSceneArcadeLevelMenu);
}

// 0x8244B070
void KlungosArcade_AwardLevelWin(EntitySceneControlBanjoXKlungosArcade* arcade)
{
    if (arcade->currentLevel <= arcade->lastWonLevel)
        return;
    arcade->lastWonLevel = arcade->currentLevel;
    Profile* const player = arcade->playerSlot == kSharedSlot ? g_session.players[0] : Profile_FindLocal(arcade->playerSlot);
    arcade->isDialogOpen = 1;
    Dialog_QueueAsset(g_uiWorld->level->dialogQueue, &arcade->levelWonDialog, nullptr, player, "", 1,
                         KlungosArcade_OnLevelWonDialogDone, 0, nullptr, 0, 0, 0, 0);
    Profile* const first = g_session.players[0];
    Player_AddNotes(first, arcade->levelNotes[arcade->currentLevel], 0, 0);
    int32_t& won = first->counters[kArcadeLevelsCounter];
    if (won != arcade->currentLevel + 1)
    {
        won = arcade->currentLevel + 1;
        Player_NoteProgressTime(first);
    }
    if (arcade->currentLevel == kArcadeLevels - 1)
        Player_AwardAchievement(first, kAchievementArcade);
}

// 0x8244C498
void KlungosArcadeSprite_SetTextureRect(KlungosArcadeSprite* sprite, D3DTexture* texture, D3DRect rect)
{
    sprite->texture = texture;
    sprite->textureRect = rect;
    if (!texture)
        return;
    D3DSurfaceDesc desc;
    D3DTexture_GetLevelDesc(texture, 0, &desc);
    const float width = static_cast<float>(desc.width);
    const float height = static_cast<float>(desc.height);
    const float w = static_cast<float>(rect.x2 - rect.x1);
    const float h = static_cast<float>(rect.y2 - rect.y1);
    const float left = static_cast<float>(rect.x1) / width;
    const float right = static_cast<float>(rect.x2) / width;
    const float top = static_cast<float>(rect.y1) / height;
    const float bottom = static_cast<float>(rect.y2) / height;
    const float px = sprite->pivotX;
    const float py = sprite->pivotY;
    sprite->vertices[0] = {-px, -py, 0.0f, left, top};
    sprite->vertices[1] = {w - px, -py, 0.0f, right, top};
    sprite->vertices[2] = {-px, h - py, 0.0f, left, bottom};
    sprite->vertices[3] = {w - px, h - py, 0.0f, right, bottom};
}

// 0x8244C788
void KlungosArcadeSprite_SetPivot(KlungosArcadeSprite* sprite, const D3DXVector2* pivot)
{
    for (KlungosArcadeSpriteVertex& vertex : sprite->vertices)
    {
        vertex.x += sprite->pivotX;
        vertex.y += sprite->pivotY;
    }
    sprite->pivotX = pivot->x;
    sprite->pivotY = pivot->y;
    for (KlungosArcadeSpriteVertex& vertex : sprite->vertices)
    {
        vertex.x -= sprite->pivotX;
        vertex.y -= sprite->pivotY;
    }
    KlungosArcadeSprite_SetTextureRect(sprite, sprite->texture, sprite->textureRect);
}

// 0x823C51F8
void KlungosDLC_PlaySoundCue(const KlungosDLC* dlc, const uint32_t* cue)
{
    PlayCueOn(dlc->world, cue);
}

// 0x825C1BE8
int32_t UIScene_ProcessMessageExceptFocus(UIScene* scene, XuiMessage* message)
{
    if (IsFocusNotify(message))
        return 0;
    return scene->UIScene::ProcessMessage(message);
}

// 0x825D3458
int32_t KlungosArcadeCredits_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<KlungosArcadeCredits>(object, instance);
}

// 0x825D3510 is KlungosArcadeCredits's deleting dtor: the body below, then Mem_Free.
// 0x825D3560. Once closed, the credits can be skipped next time.
KlungosArcadeCredits::~KlungosArcadeCredits()
{
    if (nextScreen)
    {
        arcadeGame->canSkipCredits = 1;
        KlungosArcade_ShowScreen(arcadeGame, nextScreen);
    }
}

// The vtable holds UIScene_ProcessMessageExceptFocus itself here.
int32_t KlungosArcadeCredits::ProcessMessage(XuiMessage* message)
{
    return UIScene_ProcessMessageExceptFocus(this, message);
}

// 0x825D35C0
int32_t KlungosArcadeCredits::OnInit(const void* data)
{
    arcadeGame = static_cast<EntitySceneControlBanjoXKlungosArcade*>(const_cast<void*>(data));
    FitDisplay(this, arcadeGame->isWidescreen != 0);
    XuiElementGetChildById(object, u"CreditsWindow", &creditsWindow);
    XuiElementGetChildById(creditsWindow, u"CreditsScroll", &creditsScroll);
    XuiElementGetChildById(creditsWindow, u"TheEndWindow", &theEndWindow);
    XuiElementGetChildById(creditsScroll, u"titleText", &titleText);
    XuiElementGetChildById(theEndWindow, u"theEndText", &theEndText);
    for (int32_t i = 0; i < kCreditLines; ++i)
    {
        char16_t id[32];
        WString_Printf(id, 32, u"creditsText%d", i + 1);
        XuiElementGetChildById(creditsScroll, id, &creditsTexts[i]);
    }
    KlungosArcadeCredits_c_SetLocalizedText(this);
    usesSceneStacks = 1;
    return 1;
}

// 0x825D36D8
void KlungosArcadeCredits_c_SetLocalizedText(KlungosArcadeCredits* scene)
{
    char16_t text[kTextSize] = {};
    for (void* const line : scene->creditsTexts)
        LocalizeText(line, text);
    LocalizeText(scene->titleText, text);
    LocalizeText(scene->theEndText, text);
}

// 0x825D37F8. Scrolls the credits up; past their end the end window widens and its text fades out.
void KlungosArcadeCredits::Update(float frameTime)
{
    if (g_gameplayState == kGameplayPaused)
        return;
    EntitySceneControlBanjoXKlungosArcade* const arcade = arcadeGame;
    if (arcade->canSkipCredits && (PadPressed(userIndex) & kButtonB))
    {
        nextScreen = kToMainMenu;
        PlayCue(arcade, &arcade->pressCue);
        Close(this);
        return;
    }
    Vec4 position;
    XuiElementGetPosition(creditsScroll, &position);
    float width = 0.0f;
    float height = 0.0f;
    XuiSend_XM_GET_BOUNDS(creditsScroll, &width, &height);
    const float top = -height;
    if (position.y < top)
    {
        float endWidth = 0.0f;
        float endHeight = 0.0f;
        XuiSend_XM_GET_BOUNDS(theEndWindow, &endWidth, &endHeight);
        const float playerX = KlungoPlace_Shown(*arcade->player, arcade->ticks.Share()).x;
        const float grown = playerX * 2.0f - 28.0f;
        if (grown > endWidth)
            XuiElementSetBounds(theEndWindow, grown, endHeight);
        const float elapsed = playerX - static_cast<float>(arcade->screenWidth);
        if (elapsed > 0.0f)
            XuiElementSetOpacity(theEndText, 1.0f - std::min(elapsed, kCreditsFadeTime) / kCreditsFadeTime);
        if (elapsed > kArcadeCreditsEndTime)
        {
            nextScreen = kToMainMenu;
            Close(this);
        }
        return;
    }
    position.y -= scrollSpeed * frameTime;
    XuiElement_SetPositionFromHandle(creditsScroll, &position);
    if (position.y < top)
        KlungosArcadePlayer_SetState(arcade->player, 5);
}

// 0x825D3A28
int32_t KlungosArcadeGamePaused_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<KlungosArcadeGamePaused>(object, instance);
}

// 0x825D3AB0 is KlungosArcadeGamePaused's deleting dtor: the body below, then Mem_Free.
// 0x825D3B00. Unpauses the arcade being played.
KlungosArcadeGamePaused::~KlungosArcadeGamePaused()
{
    if (EntitySceneControlBanjoXKlungosArcade* const arcade = g_klungosArcade)
    {
        arcade->isPaused = 0;
        EntitySceneControlBanjoXKlungosArcade_PlaySound(arcade, &arcade->pressCue);
    }
}

// The vtable holds UIScene_ProcessMessageExceptFocus itself here.
int32_t KlungosArcadeGamePaused::ProcessMessage(XuiMessage* message)
{
    return UIScene_ProcessMessageExceptFocus(this, message);
}

// 0x825D3B60
int32_t KlungosArcadeGamePaused::OnInit(const void* data)
{
    arcadeGame = static_cast<EntitySceneControlBanjoXKlungosArcade*>(const_cast<void*>(data));
    unkC4 = 0;
    FitDisplay(this, arcadeGame->isWidescreen != 0);
    XuiElementGetChildById(object, u"pausedText1", &pausedText1);
    XuiElementGetChildById(object, u"pausedText2", &pausedText2);
    char16_t text[kTextSize] = {};
    LocalizeText(pausedText1, text);
    LocalizeText(pausedText2, text);
    usesSceneStacks = 1;
    return 1;
}

// 0x825D3CA0. Start unpauses, once a frame has gone by without it.
void KlungosArcadeGamePaused::Update(float)
{
    const bool start = (PadPressed(userIndex) & kButtonStart) != 0;
    if (!start)
        canUnpause = 1;
    if (start && canUnpause)
    {
        PlayCue(arcadeGame, &arcadeGame->pressCue);
        Close(this);
    }
}

// 0x825D3DA0
int32_t KlungosArcadeLevelMenu_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<KlungosArcadeLevelMenu>(object, instance);
}

// 0x825D3E58. A moved selection plays the move cue, unless it was the menu's own focus.
int32_t KlungosArcadeLevelMenu::ProcessMessage(XuiMessage* message)
{
    if (!IsFocusNotify(message))
        return UIScene::ProcessMessage(message);
    if (hadSelectionChange)
    {
        if (!skipsSelectionCue)
            PlayCue(arcadeGame, &arcadeGame->selectionCue);
        skipsSelectionCue = 0;
    }
    return 0;
}

// 0x825D3F00 is KlungosArcadeLevelMenu's deleting dtor: the body below, then Mem_Free.
// 0x825D3F50
KlungosArcadeLevelMenu::~KlungosArcadeLevelMenu()
{
    if (nextScreen)
        KlungosArcade_ShowScreen(arcadeGame, nextScreen);
}

// 0x825D3FA0
int32_t KlungosArcadeLevelMenu::OnInit(const void* data)
{
    arcadeGame = static_cast<EntitySceneControlBanjoXKlungosArcade*>(const_cast<void*>(data));
    FitDisplay(this, arcadeGame->isWidescreen != 0);
    XuiElementGetChildById(object, u"titleText", &titleText);
    XuiElementGetChildById(object, u"acceptText", &acceptText);
    XuiElementGetChildById(object, u"backText", &backText);
    for (int32_t i = 0; i < kArcadeLevels; ++i)
    {
        char16_t button[64];
        char16_t status[64];
        WString_Printf(button, 64, u"menuButton%d", i + 1);
        WString_Printf(status, 64, u"statusText%d", i + 1);
        XuiElementGetChildById(object, status, &statusTexts[i]);
        XuiElementGetChildById(object, button, &levelButtons[i]);
    }
    KlungosArcadeLevelMenu_c_SetupLevelButtons(this);
    usesSceneStacks = 1;
    return 1;
}

// 0x825D40B8. Only the next level to win, and those won, can be picked; locked ones show "unknown<n>".
void KlungosArcadeLevelMenu_c_SetupLevelButtons(KlungosArcadeLevelMenu* scene)
{
    char16_t text[kTextSize] = {};
    LocalizeText(scene->titleText, text);
    LocalizeText(scene->acceptText, text);
    LocalizeText(scene->backText, text);
    for (int32_t i = 0; i < kArcadeLevels; ++i)
    {
        const EntitySceneControlBanjoXKlungosArcade* const arcade = scene->arcadeGame;
        void* const button = scene->levelButtons[i];
        void* const status = scene->statusTexts[i];
        if (arcade->lastWonLevel >= i)
        {
            XuiTextElement_SetText(status, u"won");
        }
        else if (arcade->lastUnlockedLevel >= i)
        {
            if (i != arcade->lastWonLevel + 1)
            {
                XuiSend_XM_CONTROL_SET_ENABLE(button, 0);
                XuiElementSetOpacity(status, 0.6f);
            }
            XuiTextElement_SetText(status, u"notwon");
        }
        else
        {
            char16_t label[64];
            WString_Printf(label, 64, u"unknown%d", i + 1);
            XuiSend_XM_CONTROL_SET_ENABLE(button, 0);
            XuiElementSetOpacity(status, 0.5f);
            XuiTextElement_SetText(status, u"lock");
            XuiControlSetText_Inline(button, label);
        }
        LocalizeControl(button, text);
        LocalizeText(status, text);
    }
    scene->skipsSelectionCue = 1;
    XuiElement_FocusForUser(scene->levelButtons[scene->arcadeGame->currentLevel], kSharedSlot);
}

// 0x825D4368. Picks the pressed level.
int32_t KlungosArcadeLevelMenu::OnPressing(void* source, int32_t, uint8_t)
{
    int32_t level = 0;
    while (source != levelButtons[level])
    {
        if (++level >= kArcadeLevels)
            return 0;
    }
    PlayCue(arcadeGame, &arcadeGame->pressCue);
    arcadeGame->currentLevel = level;
    nextScreen = kToPlay;
    isClosing = 1;
    return 1;
}

// 0x825D4410
void KlungosArcadeLevelMenu::Update(float)
{
    if (PadPressed(userIndex) & kButtonB)
    {
        PlayCue(arcadeGame, &arcadeGame->backCue);
        nextScreen = kToMainMenu;
        isClosing = 1;
    }
    if (isClosing)
        Close(this);
}

// 0x825D44F8
int32_t KlungosArcadeLevelWon_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<KlungosArcadeLevelWon>(object, instance);
}

// 0x825D4578 is KlungosArcadeLevelWon's deleting dtor: the body below, then Mem_Free.
// 0x825D45C8
KlungosArcadeLevelWon::~KlungosArcadeLevelWon()
{
    if (g_klungosArcade)
        KlungosArcade_GoToNextLevel(arcadeGame);
}

// The vtable holds UIScene_ProcessMessageExceptFocus itself here.
int32_t KlungosArcadeLevelWon::ProcessMessage(XuiMessage* message)
{
    return UIScene_ProcessMessageExceptFocus(this, message);
}

// 0x825D4620
int32_t KlungosArcadeLevelWon::OnInit(const void* data)
{
    arcadeGame = static_cast<EntitySceneControlBanjoXKlungosArcade*>(const_cast<void*>(data));
    hasReportedWin = 0;
    FitDisplay(this, arcadeGame->isWidescreen != 0);
    XuiElementGetChildById(object, u"congratulationsText", &congratulationsText);
    char16_t text[kTextSize] = {};
    LocalizeText(congratulationsText, text);
    usesSceneStacks = 1;
    return 1;
}

// 0x825D4718. Once the level is won it tells the arcade, then closes when the arcade lets it.
void KlungosArcadeLevelWon::Update(float)
{
    if (arcadeGame->player->state != kArcadeGameWon)
        return;
    if (!hasReportedWin)
    {
        hasReportedWin = 1;
        KlungosArcade_AwardLevelWin(arcadeGame);
    }
    if (!arcadeGame->isDialogOpen)
        Close(this);
}

// 0x825D47B8
int32_t KlungosArcadeMainMenu_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<KlungosArcadeMainMenu>(object, instance);
}

// 0x825D4850. A moved selection plays the move cue.
int32_t KlungosArcadeMainMenu::ProcessMessage(XuiMessage* message)
{
    if (!IsFocusNotify(message))
        return UIScene::ProcessMessage(message);
    if (hadSelectionChange)
        PlayCue(arcadeGame, &arcadeGame->selectionCue);
    return 0;
}

// 0x825D48E0 is KlungosArcadeMainMenu's deleting dtor: the body below, then Mem_Free.
// 0x825D4930
KlungosArcadeMainMenu::~KlungosArcadeMainMenu()
{
    if (nextScreen)
        KlungosArcade_ShowScreen(arcadeGame, nextScreen);
}

// 0x825D4980
int32_t KlungosArcadeMainMenu::OnInit(const void* data)
{
    arcadeGame = static_cast<EntitySceneControlBanjoXKlungosArcade*>(const_cast<void*>(data));
    FitDisplay(this, arcadeGame->isWidescreen != 0);
    XuiElementGetChildById(object, u"titleText", &titleText);
    XuiElementGetChildById(object, u"acceptText", &acceptText);
    XuiElementGetChildById(object, u"menuButton1", &levelsButton);
    XuiElementGetChildById(object, u"menuButton2", &creditsButton);
    XuiElementGetChildById(object, u"menuButton3", &quitButton);
    KlungosArcadeMainMenu_c_SetLocalizedText(this);
    XuiSend_XM_CONTROL_SET_ENABLE(creditsButton, arcadeGame->lastWonLevel == kArcadeLevels - 1);
    usesSceneStacks = 1;
    return 1;
}

// 0x825D4A78
void KlungosArcadeMainMenu_c_SetLocalizedText(KlungosArcadeMainMenu* scene)
{
    char16_t text[kTextSize] = {};
    LocalizeText(scene->titleText, text);
    LocalizeText(scene->acceptText, text);
    LocalizeControl(scene->levelsButton, text);
    LocalizeControl(scene->creditsButton, text);
    LocalizeControl(scene->quitButton, text);
}

// The vtable holds PressMainMenuButton's 0x825D4C10 here.
int32_t KlungosArcadeMainMenu::OnPressing(void* source, int32_t, uint8_t)
{
    return PressMainMenuButton(*this, source);
}

// 0x825D4C78
void KlungosArcadeMainMenu::Update(float)
{
    if (!isClosing)
        return;
    PlayCue(arcadeGame, &arcadeGame->pressCue);
    Close(this);
}

// 0x825D4D18
int32_t KlungosArcadeSplashScreen_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<KlungosArcadeSplashScreen>(object, instance);
}

// 0x825D4DA0 is KlungosArcadeSplashScreen's deleting dtor: the body below, then Mem_Free.
// 0x825D4DF0
KlungosArcadeSplashScreen::~KlungosArcadeSplashScreen()
{
    if (nextScreen)
        KlungosArcade_ShowScreen(arcadeGame, nextScreen);
}

// The vtable holds UIScene_ProcessMessageExceptFocus itself here.
int32_t KlungosArcadeSplashScreen::ProcessMessage(XuiMessage* message)
{
    return UIScene_ProcessMessageExceptFocus(this, message);
}

// 0x825D4E40. The arcade is played from the slot the splash screen opened for.
int32_t KlungosArcadeSplashScreen::OnInit(const void* data)
{
    arcadeGame = static_cast<EntitySceneControlBanjoXKlungosArcade*>(const_cast<void*>(data));
    arcadeGame->playerSlot = userIndex;
    FitDisplay(this, arcadeGame->isWidescreen != 0);
    XuiElementGetChildById(object, u"titleText", &titleText);
    XuiElementGetChildById(object, u"copyrightText", &copyrightText);
    XuiElementGetChildById(object, u"pressStartText", &pressStartText);
    KlungosArcadeSplashScreen_c_SetLocalizedText(this);
    usesSceneStacks = 1;
    return 1;
}

// 0x825D4F00
void KlungosArcadeSplashScreen_c_SetLocalizedText(KlungosArcadeSplashScreen* scene)
{
    char16_t text[kTextSize] = {};
    LocalizeText(scene->titleText, text);
    LocalizeText(scene->copyrightText, text);
    LocalizeText(scene->pressStartText, text);
}

// 0x825D5010
void KlungosArcadeSplashScreen::Update(float)
{
    if (!(PadPressed(userIndex) & kButtonStart))
        return;
    PlayCue(arcadeGame, &arcadeGame->pressCue);
    nextScreen = kToMainMenu;
    Close(this);
}

// 0x825BFE30
int32_t KlungosDLCCredits_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<KlungosDLCCredits>(object, instance);
}

KlungosDLCCredits::KlungosDLCCredits() : UIScene(47)
{
    g_klungosDLCCredits = this;
}

// 0x825BFF18 is KlungosDLCCredits's deleting dtor: the body below, then Mem_Free.
// 0x825BFF68. Once closed, the credits can be skipped next time.
KlungosDLCCredits::~KlungosDLCCredits()
{
    g_klungosDLCCredits = nullptr;
    if (nextScreen)
    {
        dlcGame->canSkipCredits = 1;
        KlungosDLC_SetState(dlcGame, nextScreen);
    }
}

// The vtable holds UIScene_ProcessMessageExceptFocus itself here.
int32_t KlungosDLCCredits::ProcessMessage(XuiMessage* message)
{
    return UIScene_ProcessMessageExceptFocus(this, message);
}

// 0x825BFFD8. The two overlays start hidden.
int32_t KlungosDLCCredits::OnInit(const void* data)
{
    dlcGame = static_cast<KlungosDLC*>(const_cast<void*>(data));
    FitDisplay(this, dlcGame->isWidescreen != 0);
    XuiElementGetChildById(object, u"CreditsWindow", &creditsWindow);
    XuiElementGetChildById(creditsWindow, u"CreditsScroll", &creditsScroll);
    XuiElementGetChildById(creditsWindow, u"crashOverlay", &crashOverlay);
    XuiElementSetShow(crashOverlay, 0);
    XuiElementSetOpacity(crashOverlay, 0.0f);
    XuiElementGetChildById(creditsWindow, u"assertionOverlay", &assertionOverlay);
    XuiElementSetShow(assertionOverlay, 0);
    XuiElementSetOpacity(assertionOverlay, 0.0f);
    XuiElementGetChildById(creditsWindow, u"TheEndWindow", &theEndWindow);
    XuiElementGetChildById(creditsScroll, u"titleText", &titleText);
    XuiElementGetChildById(theEndWindow, u"theEndText", &theEndText);
    for (int32_t i = 0; i < kCreditLines; ++i)
    {
        char16_t id[32];
        WString_Printf(id, 32, u"creditsText%d", i + 1);
        XuiElementGetChildById(creditsScroll, id, &creditsTexts[i]);
    }
    KlungosDLCCredits_c_LocalizeTexts(this);
    usesSceneStacks = 1;
    return 1;
}

// 0x825C0158. The credit lines come from the DLC's texts, the title and the end from the in-game ones.
void KlungosDLCCredits_c_LocalizeTexts(KlungosDLCCredits* scene)
{
    char16_t text[kTextSize] = {};
    for (void* const line : scene->creditsTexts)
        LocalizeText(line, text, true);
    LocalizeText(scene->titleText, text);
    LocalizeText(scene->theEndText, text);
}

// 0x825C0280
void KlungosDLCCredits_OnDialogDone(void*)
{
    g_klungosDLCCredits->creditsStep = kCreditsAfterDialog;
}

// 0x825C0298. Scrolls the credits, widens the end, shows the overlays, queues the end dialog and fades out.
void KlungosDLCCredits::Update(float frameTime)
{
    if (g_gameplayState == kGameplayPaused || g_storageBoxState == kStorageBoxUp)
        return;
    KlungosDLC* const dlc = dlcGame;
    if (dlc->canSkipCredits && (PadPressed(userIndex) & kButtonB))
    {
        nextScreen = kToMainMenu;
        PlayCue(dlc, &dlc->pressCue);
        Close(this);
        return;
    }
    switch (creditsStep)
    {
    case kCreditsScrolling:
    {
        Vec4 position;
        XuiElementGetPosition(creditsScroll, &position);
        float width = 0.0f;
        float height = 0.0f;
        XuiSend_XM_GET_BOUNDS(creditsScroll, &width, &height);
        position.y -= scrollSpeed * frameTime;
        XuiElement_SetPositionFromHandle(creditsScroll, &position);
        if (position.y < -height)
        {
            KlungosDLCShip_SetState(dlcGame->ship, kDlcGameCreditsEnd);
            creditsStep = kCreditsEnd;
        }
        return;
    }
    case kCreditsEnd:
    {
        float width = 0.0f;
        float height = 0.0f;
        XuiSend_XM_GET_BOUNDS(theEndWindow, &width, &height);
        const bool isAtOverlays = dlcGame->ship->x > static_cast<float>(dlcGame->screenWidth) * kDlcOverlaysAt;
        const float shipX =
            isAtOverlays ? dlcGame->ship->x : KlungoPlace_Shown(*dlcGame->ship, dlcGame->ticks.Share()).x;
        const float grown = shipX * 2.0f - 28.0f;
        if (grown > width)
            XuiElementSetBounds(theEndWindow, grown, height);
        const float elapsed = shipX - static_cast<float>(dlcGame->screenWidth);
        if (elapsed > 0.0f)
            XuiElementSetOpacity(theEndText, 1.0f - std::min(elapsed, kCreditsFadeTime) / kCreditsFadeTime);
        if (isAtOverlays)
        {
            stepTime = 0.0f;
            creditsStep = kCreditsOverlays;
            KlungosDLCShip_SetState(dlcGame->ship, kDlcGameOverlays);
            XuiElementSetShow(crashOverlay, 1);
            XuiElementSetOpacity(crashOverlay, 1.0f);
            XuiElementSetShow(assertionOverlay, 1);
            XuiElementSetOpacity(assertionOverlay, 1.0f);
            return;
        }
        if (elapsed > kDlcCreditsEndTime)
        {
            nextScreen = kToMainMenu;
            Close(this);
        }
        return;
    }
    case kCreditsOverlays:
        stepTime += frameTime;
        if (stepTime > static_cast<float>(overlayFrames) * kXboxFrameTime)
        {
            creditsStep = kCreditsDialog;
            stepTime = 0.0f;
            Dialog_QueueAsset(g_uiWorld->level->dialogQueue, &dlcGame->creditsDialog, nullptr, Owner(this), "", 1,
                                 KlungosDLCCredits_OnDialogDone, 0, nullptr, 0, 0, 0, 0);
        }
        return;
    case kCreditsAfterDialog:
        stepTime += frameTime;
        if (stepTime > static_cast<float>(fadeDelayFrames) * kXboxFrameTime)
        {
            dlc->haveCreditsEnded = 1;
            KlungosDLCShip* const game = dlcGame->ship;
            game->x = kDlcShipResetX;
            game->transformChanged = 1;
            game->before.isKnown = false;
            XuiElementSetOpacity(theEndText, 0.0f);
            XuiElementSetOpacity(crashOverlay, 0.0f);
            XuiElementSetOpacity(assertionOverlay, 0.0f);
            stepTime = 0.0f;
            creditsStep = kCreditsFading;
        }
        return;
    case kCreditsFading:
        stepTime += frameTime;
        if (!nextScreen && stepTime >= static_cast<float>(closeDelayFrames) * kXboxFrameTime)
        {
            nextScreen = kToSplash;
            Close(this);
        }
        return;
    default:
        return;
    }
}

// 0x825C06B8
int32_t KlungosDLCGamePaused_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<KlungosDLCGamePaused>(object, instance);
}

// 0x825C0740 is KlungosDLCGamePaused's deleting dtor: the body below, then Mem_Free.
// 0x825C0790. Unpauses the machine being played.
KlungosDLCGamePaused::~KlungosDLCGamePaused()
{
    if (KlungosDLC* const dlc = g_klungosDLC)
    {
        dlc->isPaused = 0;
        KlungosDLC_PlaySoundCue(dlc, &dlc->pressCue);
    }
}

// The vtable holds UIScene_ProcessMessageExceptFocus itself here.
int32_t KlungosDLCGamePaused::ProcessMessage(XuiMessage* message)
{
    return UIScene_ProcessMessageExceptFocus(this, message);
}

// 0x825C07F0
int32_t KlungosDLCGamePaused::OnInit(const void* data)
{
    dlcGame = static_cast<KlungosDLC*>(const_cast<void*>(data));
    unkC4 = 0;
    FitDisplay(this, dlcGame->isWidescreen != 0);
    XuiElementGetChildById(object, u"pausedText1", &pausedText1);
    XuiElementGetChildById(object, u"pausedText2", &pausedText2);
    char16_t text[kTextSize] = {};
    LocalizeText(pausedText1, text);
    LocalizeText(pausedText2, text);
    usesSceneStacks = 1;
    return 1;
}

// 0x825C0930. Start unpauses, once a frame has gone by without it.
void KlungosDLCGamePaused::Update(float)
{
    if (g_storageBoxState == kStorageBoxUp)
        return;
    const bool start = (PadPressed(userIndex) & kButtonStart) != 0;
    if (!start)
        canUnpause = 1;
    if (start && canUnpause)
    {
        PlayCue(dlcGame, &dlcGame->pressCue);
        Close(this);
    }
}

// 0x825C0A38
int32_t KlungosDLCLevelMenu_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<KlungosDLCLevelMenu>(object, instance);
}

// 0x825C0B00. A moved selection goes to KlungosDLCLevelMenu_OnFocusMoved.
int32_t KlungosDLCLevelMenu::ProcessMessage(XuiMessage* message)
{
    if (!IsFocusNotify(message))
        return UIScene::ProcessMessage(message);
    return KlungosDLCLevelMenu_OnFocusMoved(this, static_cast<const XuiNotifyData*>(message->payload)->source);
}

// 0x825C0B28 is KlungosDLCLevelMenu's deleting dtor: the body below, then Mem_Free.
// 0x825C0B78
KlungosDLCLevelMenu::~KlungosDLCLevelMenu()
{
    if (nextScreen)
        KlungosDLC_SetState(dlcGame, nextScreen);
}

// 0x825C0BC8
int32_t KlungosDLCLevelMenu::OnInit(const void* data)
{
    dlcGame = static_cast<KlungosDLC*>(const_cast<void*>(data));
    FitDisplay(this, dlcGame->isWidescreen != 0);
    XuiElementGetChildById(object, u"titleText", &titleText);
    XuiElementGetChildById(object, u"acceptText", &acceptText);
    XuiElementGetChildById(object, u"backText", &backText);
    for (int32_t i = 0; i < kDlcLevels; ++i)
    {
        char16_t button[64];
        char16_t status[64];
        WString_Printf(button, 64, u"menuButton%d", i + 1);
        WString_Printf(status, 64, u"statusText%d", i + 1);
        XuiElementGetChildById(object, status, &statusTexts[i]);
        XuiElementGetChildById(object, button, &levelButtons[i]);
    }
    KlungosDLCLevelMenu_c_SetupTexts(this);
    usesSceneStacks = 1;
    return 1;
}

// 0x825C0CE0
void KlungosDLCLevelMenu_c_UpdateLevelButtons(KlungosDLCLevelMenu* scene)
{
    char16_t text[kTextSize] = {};
    for (int32_t i = 0; i < kDlcLevels; ++i)
    {
        const int32_t open = scene->dlcGame->openLevelCount;
        const char16_t* status = u"lock";
        if (open <= i)
        {
            XuiSend_XM_CONTROL_SET_ENABLE(scene->levelButtons[i], 0);
        }
        else
        {
            XuiSend_XM_CONTROL_SET_ENABLE(scene->levelButtons[i], 1);
            status = i + 1 == open ? u"notwon" : u"won";
        }
        XuiTextElement_SetText(scene->statusTexts[i], status);
        LocalizeText(scene->statusTexts[i], text, true);
    }
}

// 0x825C0E00
void KlungosDLCLevelMenu_c_SetupTexts(KlungosDLCLevelMenu* scene)
{
    char16_t text[kTextSize] = {};
    LocalizeText(scene->titleText, text);
    LocalizeText(scene->acceptText, text);
    LocalizeText(scene->backText, text);
    for (void* const button : scene->levelButtons)
        LocalizeControl(button, text, true);
    KlungosDLCLevelMenu_c_UpdateLevelButtons(scene);
    scene->skipsSelectionCue = 1;
    XuiElement_FocusForUser(scene->levelButtons[scene->dlcGame->currentLevel], kSharedSlot);
}

// 0x825C0F98. Starts the pressed level.
int32_t KlungosDLCLevelMenu::OnPressing(void* source, int32_t, uint8_t)
{
    int32_t level = 0;
    while (source != levelButtons[level])
    {
        if (++level >= kDlcLevels)
            return 0;
    }
    PlayCue(dlcGame, &dlcGame->pressCue);
    KlungosDLC_LoadLevel(dlcGame, level);
    nextScreen = kToPlay;
    isClosing = 1;
    return 1;
}

// 0x825C1040
int32_t KlungosDLCLevelMenu_OnFocusMoved(KlungosDLCLevelMenu* scene, void* source)
{
    for (int32_t i = 0; i < kDlcLevels; ++i)
    {
        XuiElementSetOpacity(scene->statusTexts[i], 0.5f);
        if (source == scene->levelButtons[i] && i < scene->dlcGame->openLevelCount)
            XuiElementSetOpacity(scene->statusTexts[i], 1.0f);
    }
    if (scene->hadSelectionChange)
    {
        if (!scene->skipsSelectionCue)
            PlayCue(scene->dlcGame, &scene->dlcGame->selectionCue);
        scene->skipsSelectionCue = 0;
    }
    return 0;
}

// 0x825C1120. A press on a locked level plays its cue; B goes back to the main menu.
void KlungosDLCLevelMenu::Update(float)
{
    if (g_storageBoxState == kStorageBoxUp)
        return;
    if (PadPressed(userIndex) & kButtonA)
    {
        for (void* const button : levelButtons)
        {
            if (FocusedDisabled(button))
                PlayCue(dlcGame, &dlcGame->disabledPressCue);
        }
    }
    if (PadPressed(userIndex) & kButtonB)
    {
        PlayCue(dlcGame, &dlcGame->backCue);
        nextScreen = kToMainMenu;
        isClosing = 1;
    }
    if (isClosing)
        Close(this);
}

// 0x825C12B0
int32_t KlungosDLCLevelWon_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<KlungosDLCLevelWon>(object, instance);
}

// 0x825C1330 is KlungosDLCLevelWon's deleting dtor: the body below, then Mem_Free.
// 0x825C1380
KlungosDLCLevelWon::~KlungosDLCLevelWon()
{
    if (g_klungosDLC)
        KlungosDLC_AdvanceToNextLevel(dlcGame);
}

// The vtable holds UIScene_ProcessMessageExceptFocus itself here.
int32_t KlungosDLCLevelWon::ProcessMessage(XuiMessage* message)
{
    return UIScene_ProcessMessageExceptFocus(this, message);
}

// 0x825C13D8
int32_t KlungosDLCLevelWon::OnInit(const void* data)
{
    dlcGame = static_cast<KlungosDLC*>(const_cast<void*>(data));
    hasReportedWin = 0;
    FitDisplay(this, dlcGame->isWidescreen != 0);
    XuiElementGetChildById(object, u"congratulationsText", &congratulationsText);
    char16_t text[kTextSize] = {};
    LocalizeText(congratulationsText, text);
    usesSceneStacks = 1;
    return 1;
}

// 0x825C14D0. Once the level is won it awards it, then closes when the machine lets it.
void KlungosDLCLevelWon::Update(float)
{
    if (dlcGame->ship->state != kDlcGameWon)
        return;
    if (!hasReportedWin)
    {
        hasReportedWin = 1;
        KlungosDLCLevelWon_c_AwardLevelProgress(dlcGame);
    }
    if (!dlcGame->isDialogOpen)
        Close(this);
}

// 0x825C1570
int32_t KlungosDLCMainMenu_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<KlungosDLCMainMenu>(object, instance);
}

// 0x825C1608. A moved selection plays the move cue.
int32_t KlungosDLCMainMenu::ProcessMessage(XuiMessage* message)
{
    if (!IsFocusNotify(message))
        return UIScene::ProcessMessage(message);
    if (hadSelectionChange)
        PlayCue(dlcGame, &dlcGame->selectionCue);
    return 0;
}

// 0x825C1698 is KlungosDLCMainMenu's deleting dtor: the body below, then Mem_Free.
// 0x825C16E8
KlungosDLCMainMenu::~KlungosDLCMainMenu()
{
    if (nextScreen)
        KlungosDLC_SetState(dlcGame, nextScreen);
}

// 0x825C1738. The credits open once every level is won.
int32_t KlungosDLCMainMenu::OnInit(const void* data)
{
    dlcGame = static_cast<KlungosDLC*>(const_cast<void*>(data));
    FitDisplay(this, dlcGame->isWidescreen != 0);
    XuiElementGetChildById(object, u"titleText", &titleText);
    XuiElementGetChildById(object, u"acceptText", &acceptText);
    XuiElementGetChildById(object, u"menuButton1", &levelsButton);
    XuiElementGetChildById(object, u"menuButton2", &creditsButton);
    XuiElementGetChildById(object, u"menuButton3", &quitButton);
    KlungosDLCMainMenu_c_LocalizeTexts(this);
    XuiSend_XM_CONTROL_SET_ENABLE(creditsButton, dlcGame->openLevelCount == kDlcAllWon);
    usesSceneStacks = 1;
    return 1;
}

// 0x825C1830. The title comes from the DLC's texts, the rest from the in-game ones.
void KlungosDLCMainMenu_c_LocalizeTexts(KlungosDLCMainMenu* scene)
{
    char16_t text[kTextSize] = {};
    LocalizeText(scene->titleText, text, true);
    LocalizeText(scene->acceptText, text);
    LocalizeControl(scene->levelsButton, text);
    LocalizeControl(scene->creditsButton, text);
    LocalizeControl(scene->quitButton, text);
}

// The vtable holds PressMainMenuButton's 0x825D4C10 here.
int32_t KlungosDLCMainMenu::OnPressing(void* source, int32_t, uint8_t)
{
    return PressMainMenuButton(*this, source);
}

// 0x825C19D0. The Xbox checks the three buttons eight times over,
// so a press on a disabled one plays its cue eight times.
void KlungosDLCMainMenu::Update(float)
{
    if (g_storageBoxState == kStorageBoxUp)
        return;
    if (PadPressed(userIndex) & kButtonA)
    {
        for (int32_t i = 0; i < 8; ++i)
        {
            if (FocusedDisabled(levelsButton) || FocusedDisabled(creditsButton) || FocusedDisabled(quitButton))
                PlayCue(dlcGame, &dlcGame->disabledPressCue);
        }
    }
    if (!isClosing)
        return;
    PlayCue(dlcGame, &dlcGame->pressCue);
    Close(this);
}

// 0x825C1B60
int32_t KlungosDLCSplashScreen_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<KlungosDLCSplashScreen>(object, instance);
}

// 0x825C1C10 is KlungosDLCSplashScreen's deleting dtor: the body below, then Mem_Free.
// 0x825C1C60
KlungosDLCSplashScreen::~KlungosDLCSplashScreen()
{
    if (nextScreen)
        KlungosDLC_SetState(dlcGame, nextScreen);
}

// The vtable holds UIScene_ProcessMessageExceptFocus itself here.
int32_t KlungosDLCSplashScreen::ProcessMessage(XuiMessage* message)
{
    return UIScene_ProcessMessageExceptFocus(this, message);
}

// 0x825C1CB0. The machine is played from the slot the splash screen opened for.
int32_t KlungosDLCSplashScreen::OnInit(const void* data)
{
    dlcGame = static_cast<KlungosDLC*>(const_cast<void*>(data));
    dlcGame->playerSlot = userIndex;
    FitDisplay(this, dlcGame->isWidescreen != 0);
    XuiElementGetChildById(object, u"titleText", &titleText);
    XuiElementGetChildById(object, u"copyrightText", &copyrightText);
    XuiElementGetChildById(object, u"pressStartText", &pressStartText);
    KlungosDLCSplashScreen_c_LocalizeTexts(this);
    usesSceneStacks = 1;
    return 1;
}

// 0x825C1D70. The title and copyright come from the DLC's texts, the prompt from the in-game ones.
void KlungosDLCSplashScreen_c_LocalizeTexts(KlungosDLCSplashScreen* scene)
{
    char16_t text[kTextSize] = {};
    LocalizeText(scene->titleText, text, true);
    LocalizeText(scene->copyrightText, text, true);
    LocalizeText(scene->pressStartText, text);
}

// 0x825C1E90
void KlungosDLCSplashScreen::Update(float)
{
    if (g_storageBoxState == kStorageBoxUp || !(PadPressed(userIndex) & kButtonStart))
        return;
    PlayCue(dlcGame, &dlcGame->startCue);
    nextScreen = kToMainMenu;
    Close(this);
}
