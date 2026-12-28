#include "game/klungos_arcade.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <vector>

#include "core/math.h"
#include "game/audio_main.h"
#include "game/display.h"
#include "game/engine.h"
#include "game/entity_math.h"
#include "game/game_globals.h"
#include "game/global_shaders.h"
#include "game/ingame_view.h"
#include "game/loading_screen.h"
#include "game/profiles.h"
#include "game/r1_audio.h"
#include "game/scene_control_klungo.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/d3d.h"

namespace
{
constexpr uint8_t kSharedSlot = 255;
constexpr uint32_t kButtonStart = 0x10;
constexpr uint32_t kButtonA = 0x1000;
constexpr uint32_t kRenderFormat = 0x18280186;
constexpr int32_t kRenderWidth = 512;
constexpr int32_t kRenderHeight = 256;
constexpr int32_t kLevels = 5;
constexpr int32_t kBackgroundWidth = 160;
constexpr int32_t kTileSize = 32;
constexpr int32_t kArcadeLevelsCounter = 228; // in the profile's counters, at 0x390: the arcade levels won
constexpr uint32_t kLevelFlagByte = 180;      // the profile flags' byte whose bits 1 to 4 unlock the levels
constexpr float kQuarterTurn = -1.5707964f;

// Where the machine is (EntitySceneControlBanjoXKlungosArcade::currentScreen).
enum : int32_t
{
    kToSplash = 2,
    kToLevelMenu = 4,
    kToCredits = 5,
    kToPlay = 6,
};

constexpr int32_t kSceneArcadeSplash = 38;
constexpr int32_t kSceneArcadeLevelMenu = 40;
constexpr int32_t kSceneArcadeLevelWon = 42;
constexpr int32_t kSceneArcadeGamePaused = 43;

// The player's states (KlungosArcade_104::state).
enum : int32_t
{
    kPlayerFalling = 0,
    kPlayerRunning = 1,
    kPlayerDying = 2,
    kPlayerWinning = 3,
    kPlayerLastLevel = 4,
    kPlayerCredits = 5,
    kPlayerWon = 6,
    kPlayerDead = 7,
    kPlayerCrashed = 8,
};

// The last level's sprite's states (KlungosArcade_108::state).
enum : int32_t
{
    kBossThrowing = 0,
    kBossFalling = 1,
    kBossDown = 2,
};

// The tiles, by their letters in the layouts: X and T are solid, F marks the end.
enum : uint8_t
{
    kTileNone = 0,
    kTileX = 1,
    kTileT = 2,
    kTileF = 3,
};

// The sheet's rects (0x82DA3170).
constexpr D3DRect kArcadeSpriteRects[] = {
    {0, 0, 32, 32},        {32, 0, 64, 32},       {64, 0, 96, 32},       {0, 69, 32, 135},
    {32, 69, 64, 135},     {64, 69, 96, 135},     {96, 69, 128, 135},    {0, 488, 32, 554},
    {0, 152, 50, 248},     {51, 152, 102, 248},   {0, 378, 50, 474},     {153, 136, 204, 249},
    {204, 150, 249, 248},  {249, 136, 295, 164},  {249, 164, 295, 192},  {249, 193, 295, 207},
    {249, 207, 295, 221},  {352, 0, 512, 240},    {0, 256, 188, 359},    {440, 480, 760, 720},
    {768, 0, 2048, 720},
};
enum : int32_t
{
    kRectRun = 3, // four frames
    kRectWalk = 7, // the frames follow it across the sheet
    kRectBoss = 8, // two frames
    kRectBossFall = 10,
    kRectTileF = 12,
    kRectThrown = 13, // two frames
    kRectEnemy = 15,  // two frames
    kRectBackground = 17,
    kRectCrashOverlay = 18,
    kRectCrash = 19,
    kRectCabinet = 20,
};

// The levels (kArcadeLevelLayouts).
constexpr const char* kArcadeLevelLayouts[kLevels] = {
    "\n\n\n\n\n"
    "                                                         F\n"
    "TTTTTTTTTT TTTT  TTT  TTT   TT   TT   T   T   TT    TTTTTTTTTTTTTTT\n"
    "XXXXXXXXXX XXXX  XXX  XXX   XX   XX   X   X   XX    XXXXXXXXXXXXXXX\n",
    "\n\n\n\n\n"
    "           1    2    3    4   33    111    4  111   5    F\n"
    "TTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTTT\n"
    "XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX\n",
    "                                                              TTTT   TT\n"
    "                                                           TTTXXXX   XX\n"
    "                            TT   T                     TTTTXXXXXXX   XX\n"
    "             TT         T   XX   XT                 TTTXXXXXXXXXXXTTTXX  T    T\n"
    "             XXT   TT   X  TXXT  XXT     TTTT       XXXXXXXXXXXXXXXXXXX  X    X\n"
    "          TTTXXX  TXX  TX TXXXXT XXXT    XXXXT   TTTXXXXXXXXXXXXXXXXXXX  X    X   F\n"
    "TTTTTTTTTTXXXXXXTTXXXTTXXTXXXXXXTXTTTTTT TXXXXTTTXXXXXXXXXXXXXXXXXXXXXXTTXTTTTXTTTTTTTTTTTTT\n"
    "XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXTXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX\n",
    "                                                              1      1\n"
    "\n"
    "                                        TT          T             4                      TTT\n"
    "                         TT         T   XX5   TTT   X    T   TTTTTTTTTTT                 X                                                 T\n"
    "                     1  4XXT   TT  5X  TXXT765XX    X    X    XXXXXXXXX              TTT X557531                         TT            T   X\n"
    "                3    TTTXXXX  TXX56TX TXXXXTTTXX    X    X    XXXXXXXXX             TXXX XTTTTTT    33           T1111   X  88     T   X   X                 4    5     T 65   5 F\n"
    "TTTTTTTTTT   TTTTTTT XXXXXXX  XXXTTXX XXXXXXXXXXT   X    X    XXXXXXXXX   T   T   TTXXXX XXXXXXXTTTTTTTTT   TTTTTTTTTTTTTXTTTTTT   X   X   X         T    TTTT TTTT TTTTTTTTTTTTTTTTT  TTTT\n"
    "XXXXXXXXXX   XXXXXXX XXXXXXX  XXXXXXX XXXXXXXXXXX   X    X    XXXXXXXXX   X   X   XXXXXX XXXXXXXXXXXXXXXX   XXXXXXXXXXXXXXXXXXXX   X   X   X     T   X    XXXX XXXX XXXXXXXXXXXXXXXXX  XXXX\n",
    "\n\n\n\n\n"
    "          F\n"
    "TTTTTTTTTTTTTTTTTTTT\n"
    "XXXXXXXXXXXXXXXXXXXX\n",
};

Matrix44 Multiply(const Matrix44& a, const Matrix44& b)
{
    Matrix44 out;
    Matrix4_MultiplyUnaligned(&out.r[0].x, &a.r[0].x, &b.r[0].x);
    return out;
}

Matrix44 Translation(float x, float y, float z)
{
    Matrix44 out;
    Class82121B88_util_826FE130(&out, x, y, z);
    return out;
}

Matrix44 Scaling(float x, float y, float z)
{
    Matrix44 out;
    Common_util_826FE018(&out, x, y, z);
    return out;
}

float Rounded(float value)
{
    return static_cast<float>(static_cast<int32_t>(value + 0.5f));
}

void SetPosition(KlungosArcadeSprite* sprite, float x, float y)
{
    sprite->x = x;
    sprite->y = y;
    sprite->transformChanged = 1;
}

void SetScale(KlungosArcadeSprite* sprite, float x, float y)
{
    sprite->scaleX = x;
    sprite->scaleY = y;
    sprite->transformChanged = 1;
}

float Width(const KlungosArcadeSprite* sprite)
{
    return static_cast<float>(sprite->textureRect.x2 - sprite->textureRect.x1);
}

float Height(const KlungosArcadeSprite* sprite)
{
    return static_cast<float>(sprite->textureRect.y2 - sprite->textureRect.y1);
}

// Gives a sprite one of the sheet's rects, keeping its texture.
void SetRect(KlungosArcadeSprite* sprite, const EntitySceneControlBanjoXKlungosArcade* arcade, int32_t rect)
{
    KlungosArcadeSprite_SetTextureRect(sprite, sprite->texture, arcade->spriteRects[rect]);
}

KlungosArcade_CC* CurrentLevel(const EntitySceneControlBanjoXKlungosArcade* arcade)
{
    return arcade->levels[arcade->currentLevel];
}

bool IsLastLevel(const EntitySceneControlBanjoXKlungosArcade* arcade)
{
    return arcade->currentLevel == kLevels - 1;
}

// Stops the music and names the next, when the arcade has a world.
void SwitchMusic(EntitySceneControlBanjoXKlungosArcade* arcade, const uint32_t* music)
{
    if (!arcade->world)
        return;
    Common_util_8239F790(&arcade->musicEmitter, true, 1);
    arcade->currentMusic = music;
}

void PlayOn(EntitySceneControlBanjoXKlungosArcade* arcade, AudioEmitterHandle* sound, const uint32_t* cue)
{
    sound->source = -1;
    Common_util_82261608(&arcade->world->audioWorkspace, sound, cue, nullptr, 0, nullptr, nullptr, 1.0f);
}

void ShowScene(EntitySceneControlBanjoXKlungosArcade* arcade, int32_t scene)
{
    IngameView_ShowFullViewport(g_app->layoutStack, arcade, scene, g_session.players[0]);
}

// The buttons pressed since the arcade's pad's last sample.
uint32_t PadPressed(const EntitySceneControlBanjoXKlungosArcade* arcade)
{
    const PadState& state = g_controllerPads[arcade->playerSlot]->padState;
    return state.samples[state.latestIndex].pressed;
}

// A jumps, once the player has landed.
void TryJump(KlungosArcade_104* player)
{
    if (!(player->arcadeGame->pressedSinceTick & kButtonA) || !player->canJump)
        return;
    EntitySceneControlBanjoXKlungosArcade_PlaySound(player->arcadeGame, &player->arcadeGame->jumpCue);
    player->speedY = player->jumpSpeed;
    player->canJump = 0;
}

// One tick in the arcade's crashOdds crashes the machine, once.
bool TryCrash(KlungosArcade_104* player)
{
    EntitySceneControlBanjoXKlungosArcade* const arcade = player->arcadeGame;
    if (!player->canCrash || std::rand() % arcade->crashOdds)
        return false;
    SwitchMusic(arcade, nullptr);
    player->canCrash = 0;
    player->state = kPlayerCrashed;
    arcade->crashOdds = static_cast<int32_t>(arcade->crashOddsScale * static_cast<float>(arcade->crashOdds));
    return true;
}

// Has the cabinet cover the picture, so that a wider one loses some of its top and bottom. The Xbox does it once, from
// the front buffer's size.
void PlaceCabinet(EntitySceneControlBanjoXKlungosArcade* arcade)
{
    arcade->displayWidth = static_cast<int32_t>(g_displaySettings.width);
    arcade->displayHeight = static_cast<int32_t>(g_displaySettings.height);
    const float stretch = arcade->isWidescreen ? 1.0f : 1.3333334f;
    const float x = static_cast<float>(arcade->displayWidth) * 0.5f;
    const float y = static_cast<float>(arcade->displayHeight) * 0.5f;
    const float scale = Layout_CoveringScale();
    SetPosition(arcade->cabinet, x, y);
    SetScale(arcade->cabinet, scale * stretch, scale);
    SetPosition(arcade->gameSprite, x, y);
    SetScale(arcade->gameSprite, scale * stretch * 2.0f, scale * 2.0f);
    SetPosition(arcade->crashOverlay, x - static_cast<float>(arcade->screenWidth) * scale * stretch,
                y + static_cast<float>(arcade->screenHeight) * scale);
    SetScale(arcade->crashOverlay, scale, scale);
}

// A tick begins, so where things are is where they were before it.
void NotePlaces(EntitySceneControlBanjoXKlungosArcade* arcade)
{
    arcade->scrollXBefore = arcade->scrollX;
    arcade->backgroundScrollBefore = arcade->backgroundScroll;
    for (KlungosArcadeSprite* const sprite :
         {static_cast<KlungosArcadeSprite*>(arcade->player), static_cast<KlungosArcadeSprite*>(arcade->levelBoss),
          arcade->levelBoss->projectile})
        sprite->before = KlungoPlace_Of(*sprite);
}

template <typename T>
void Delete(T*& item)
{
    delete item;
    item = nullptr;
}
} // namespace

// 0x82448900
KlungosArcadeEnemy::KlungosArcadeEnemy(EntitySceneControlBanjoXKlungosArcade* arcade, D3DXVector2 position, int32_t frame,
                             D3DRect rect0, D3DRect rect1, KlungosArcadeSprite* parent)
    : KlungosArcadeSprite(arcade->spriteSheet, rect0, parent)
{
    arcadeGame = arcade;
    halfWidth = Width(this) * 0.25f;
    halfHeight = Height(this) * 0.32499999f;
    frameIndex = frame;
    frameCount = 2;
    frameTicks = 0;
    ticksPerFrame = 8;
    SetPosition(this, position.x, position.y);
    startX = position.x;
    startY = position.y;
    frameRects[0] = rect0;
    frameRects[1] = rect1;
    KlungosArcadeSprite_SetTextureRect(this, texture, frameRects[frame]);
}

// 0x82448A68 is KlungosArcadeEnemy's deleting dtor: KlungosArcadeSprite's body, then Mem_Free.

// 0x82448AC0
void KlungosArcadeEnemy::Update(float)
{
    if (++frameTicks < ticksPerFrame)
        return;
    frameTicks -= ticksPerFrame;
    frameIndex = (frameIndex + 1) % frameCount;
    KlungosArcadeSprite_SetTextureRect(this, texture, frameRects[frameIndex]);
}

// The arcade's constructor makes it in place.
KlungosArcade_108::KlungosArcade_108(EntitySceneControlBanjoXKlungosArcade* arcade)
    : KlungosArcadeSprite(arcade->spriteSheet, arcade->spriteRects[kRectBoss], nullptr)
{
    arcadeGame = arcade;
    projectile = new KlungosArcadeSprite(arcade->spriteSheet, arcade->spriteRects[kRectThrown], nullptr);
    Group82448B98(this);
}

// 0x82448B18 is KlungosArcade_108's deleting dtor: the body below, then Mem_Free.
KlungosArcade_108::~KlungosArcade_108()
{
    delete projectile;
}

// 0x82448D80
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_82448D80(KlungosArcade_108* sprite)
{
    EntitySceneControlBanjoXKlungosArcade* const arcade = sprite->arcadeGame;
    if (++sprite->bossFrameTicks >= sprite->ticksPerBossFrame)
    {
        sprite->bossFrameTicks -= sprite->ticksPerBossFrame;
        sprite->bossFrame = (sprite->bossFrame + 1) % sprite->bossFrameCount;
        SetRect(sprite, arcade, kRectBoss + sprite->bossFrame);
    }
    KlungosArcadeSprite* const own = sprite->projectile;
    if (own->isVisible)
    {
        SetPosition(own, own->x - sprite->projectileSpeed, own->y);
        if (++sprite->projectileFrameTicks >= sprite->ticksPerProjectileFrame)
        {
            sprite->projectileFrameTicks -= sprite->ticksPerProjectileFrame;
            sprite->projectileFrame = (sprite->projectileFrame + 1) % sprite->projectileFrameCount;
            SetRect(own, arcade, kRectThrown + sprite->projectileFrame);
        }
    }
    if (sprite->throwTicks < sprite->throwDelay)
    {
        if (++sprite->throwTicks >= sprite->throwDelay)
        {
            EntitySceneControlBanjoXKlungosArcade_PlaySound(arcade, &arcade->throwCue);
            own->isVisible = 1;
        }
        return;
    }
    KlungosArcade_104* const player = arcade->player;
    if (player->state == kPlayerDying)
        return;
    const float scale = std::min(own->scaleX + 0.1f, 1.0f);
    SetScale(own, scale, scale);
    if (own->x < -170.0f && own->isVisible)
    {
        EntitySceneControlBanjoXKlungosArcade_PlaySound(arcade, &arcade->projectileMissCue);
        SetRect(sprite, arcade, kRectBossFall);
        sprite->state = kBossFalling;
    }
    const float halfHeight = player->halfHeight + 9.0f;
    if (own->x < player->halfWidth + player->x && own->x > player->x - player->halfWidth &&
        own->y < halfHeight + player->y && own->y > player->y - halfHeight)
    {
        EntitySceneControlBanjoXKlungosArcade_PlaySound(arcade, &arcade->projectileHitCue);
        EntitySceneControlBanjoXKlungosArcade_util(player, kPlayerDying);
    }
}

// 0x82449010. The falling frames sit side by side on the sheet.
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_82449010(KlungosArcade_108* sprite)
{
    ++sprite->fallTicks;
    if (sprite->fallTicks >= sprite->fallFramesStartTick)
    {
        if (sprite->fallFrame >= 13)
        {
            sprite->state = kBossDown;
        }
        else if ((sprite->fallTicks - sprite->fallFramesStartTick) % 4 == 0)
        {
            ++sprite->fallFrame;
            const D3DRect& rect = sprite->textureRect;
            const D3DRect next = {rect.x2 + 1, rect.y1, rect.x2 + rect.x2 - rect.x1 + 1, rect.y2};
            KlungosArcadeSprite_SetTextureRect(sprite, sprite->texture, next);
        }
    }
    if (sprite->fallTicks < sprite->turnStartTick)
        return;
    EntitySceneControlBanjoXKlungosArcade* const arcade = sprite->arcadeGame;
    if (sprite->fallTicks == sprite->turnStartTick)
        EntitySceneControlBanjoXKlungosArcade_PlaySound(arcade, &arcade->bossTurnCue);
    sprite->turnSpeed += sprite->turnAcceleration;
    sprite->rotationAngle = std::max(sprite->turnSpeed + sprite->rotationAngle, kQuarterTurn);
    sprite->transformChanged = 1;
    if (sprite->fallTicks == sprite->playerResumeTick)
        arcade->player->state = kPlayerRunning;
}

// 0x82449158
KlungosArcade_104::KlungosArcade_104(EntitySceneControlBanjoXKlungosArcade* arcade, float speed)
    : KlungosArcadeSprite(arcade->spriteSheet, arcade->spriteRects[kRectRun], nullptr)
{
    arcadeGame = arcade;
    runSpeed = speed;
    gravity = 0.34999999f;
    speedX = 0.0f;
    speedY = 0.0f;
    canJump = 0;
    runFrameTicks = 0;
    jumpSpeed = -7.3000002f;
    walkFrame = 0;
    deathSpeedY = -4.0f;
    walkFrameTicks = 0;
    unk148 = 4.0f;
    ticksPerRunFrame = 6;
    runFrame = kRectRun;
    ticksPerWalkFrame = 2;
    walkFrameCount = 12;
    walkSpeed = 3;
    canCrash = 1;
    SetRect(this, arcade, kRectRun);
    SetPosition(this, 16.0f, 16.0f);
    SetScale(this, 1.0f, 1.0f);
    halfWidth = Width(this) * 0.25f;
    halfHeight = static_cast<float>(textureRect.y2 - textureRect.y1 - 2) * 0.5f;
    EntitySceneControlBanjoXKlungosArcade_util(this, kPlayerFalling);
}

// 0x824492E0 is KlungosArcade_104's deleting dtor: KlungosArcadeSprite's body, then Mem_Free.

// 0x824494A8
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_824494A8(KlungosArcade_104* player)
{
    if (++player->walkFrameTicks > player->ticksPerWalkFrame)
    {
        player->walkFrameTicks = 0;
        player->walkFrame = (player->walkFrame + 1) % player->walkFrameCount;
    }
    D3DRect rect = player->arcadeGame->spriteRects[kRectWalk];
    const int32_t offset = player->walkFrame * (rect.x2 - rect.x1);
    rect.x1 += offset;
    rect.x2 += offset;
    KlungosArcadeSprite_SetTextureRect(player, player->texture, rect);
    SetPosition(player, player->x + static_cast<float>(player->walkSpeed), player->y);
}

// 0x824495A0. Touching an enemy, falling behind the scroll or down a gap ends it; the level's end wins it.
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_824495A0(KlungosArcade_104* player)
{
    EntitySceneControlBanjoXKlungosArcade* const arcade = player->arcadeGame;
    player->speedX = player->runSpeed;
    TryJump(player);
    const std::vector<KlungosArcadeSprite*> enemies = CurrentLevel(arcade)->enemyRoot->children;
    for (const KlungosArcadeSprite* const child : enemies)
    {
        const auto* const enemy = static_cast<const KlungosArcadeEnemy*>(child);
        if (player->x - player->halfWidth < enemy->x + enemy->halfWidth &&
            player->y - player->halfHeight < enemy->y + enemy->halfHeight &&
            player->x + player->halfWidth > enemy->x - enemy->halfWidth &&
            player->y + player->halfHeight > enemy->y - enemy->halfHeight)
        {
            EntitySceneControlBanjoXKlungosArcade_util(player, kPlayerDying);
        }
    }
    if (TryCrash(player))
        return;
    const float left = player->x - player->pivotX;
    if (left < arcade->scrollX - arcade->scrollSpeed || player->y + player->halfHeight > static_cast<float>(arcade->screenHeight))
    {
        EntitySceneControlBanjoXKlungosArcade_util(player, kPlayerDying);
    }
    else if (left >= static_cast<float>(CurrentLevel(arcade)->width - arcade->screenWidth))
    {
        SwitchMusic(arcade, nullptr);
        PlayOn(arcade, &arcade->jingleEmitter, &arcade->levelWonCue);
        player->state = kPlayerWinning;
    }
}

// 0x824499D0
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_824499D0(KlungosArcade_104* player)
{
    TryJump(player);
    TryCrash(player);
}

// 0x82449AC8
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_82449AC8(KlungosArcade_104* player)
{
    const EntitySceneControlBanjoXKlungosArcade* const arcade = player->arcadeGame;
    const D3DXVector2 position = {player->x, player->y};
    if (++player->runFrameTicks >= player->ticksPerRunFrame)
    {
        player->runFrameTicks %= player->ticksPerRunFrame;
        if (++player->runFrame > kRectRun + 3)
            player->runFrame = kRectRun;
        SetRect(player, arcade, player->runFrame);
    }
    player->speedY += player->gravity;
    bool floor = false;
    bool ceiling = false;
    if (player->state != kPlayerDying)
    {
        D3DXVector2 moved;
        EntitySceneControlBanjoXKlungosArcade_CollideWithTiles(
            CurrentLevel(arcade), position, D3DXVector2{player->halfWidth, player->halfHeight},
            D3DXVector2{player->speedX, player->speedY}, &moved, &floor, &ceiling);
        if (player->state == kPlayerFalling && floor)
        {
            if (IsLastLevel(arcade))
            {
                player->canJump = 1;
                player->state = kPlayerLastLevel;
            }
            else
            {
                player->state = kPlayerRunning;
            }
        }
        player->speedX = moved.x;
        player->speedY = moved.y;
    }
    SetPosition(player, position.x + player->speedX, position.y + player->speedY);
    if (floor)
    {
        if (player->state != kPlayerLastLevel)
            player->canJump = 1;
        if (player->state == kPlayerFalling)
            player->state = kPlayerRunning;
        player->speedY = 0.0f;
    }
    else
    {
        player->canJump = 0;
        if (ceiling)
            player->speedY = 0.0f;
    }
}

// 0x82449C70. Dying and winning last until their sound is over.
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_82449C70(KlungosArcade_104* player)
{
    EntitySceneControlBanjoXKlungosArcade* const arcade = player->arcadeGame;
    switch (player->state)
    {
    case kPlayerRunning:
        EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_824495A0(player);
        break;
    case kPlayerDying:
        if (player->y - player->halfHeight > static_cast<float>(arcade->screenHeight) && !AudioEmitter_IsPlaying(&arcade->jingleEmitter))
            player->state = kPlayerDead;
        break;
    case kPlayerWinning:
        ++player->runFrameTicks;
        player->speedX = player->runSpeed * 2.0f;
        if (player->x - player->halfWidth > static_cast<float>(CurrentLevel(arcade)->width) &&
            !AudioEmitter_IsPlaying(&arcade->jingleEmitter))
        {
            player->state = kPlayerWon;
        }
        break;
    case kPlayerLastLevel:
        EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_824499D0(player);
        break;
    case kPlayerCredits:
        EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_824494A8(player);
        return;
    case kPlayerCrashed:
        return;
    default:
        break;
    }
    EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_82449AC8(player);
}

// 0x82449E98
EntitySceneControlBanjoXKlungosArcade* EntitySceneControlBanjoXKlungosArcade_ConstructGame(
    EntitySceneControlBanjoXKlungosArcade* arcade, D3DTexture* sheet,
    const EntitySceneControlBanjoXKlungosArcadeParams* params)
{
    *arcade = {};
    arcade->crashOdds = params->crashOdds;
    arcade->crashOddsScale = params->crashOddsScale;
    std::copy(std::begin(params->levelNotes), std::end(params->levelNotes), arcade->levelNotes);
    arcade->crashDialogDelay = params->crashDialogDelay;
    arcade->minThrowSeconds = params->minThrowSeconds;
    arcade->maxThrowSeconds = params->maxThrowSeconds;
    arcade->projectileSpeed = params->projectileSpeed;
    arcade->menuMusic = params->cues[0];
    arcade->levelMusic = params->cues[1];
    arcade->lastLevelMusic = params->cues[2];
    arcade->levelWonCue = params->cues[3];
    arcade->dyingCue = params->cues[4];
    arcade->jumpCue = params->cues[5];
    arcade->throwCue = params->cues[6];
    arcade->projectileHitCue = params->cues[7];
    arcade->projectileMissCue = params->cues[8];
    arcade->bossTurnCue = params->cues[9];
    arcade->selectionCue = params->cues[10];
    arcade->pressCue = params->cues[11];
    arcade->backCue = params->cues[12];
    arcade->levelWonDialog = params->levelWonDialog;
    arcade->crashDialog = params->crashDialog;

    const Profile* const player = g_session.players[0];
    const uint32_t flags = player->flags->data[kLevelFlagByte];
    for (int32_t i = 1; i < kLevels; ++i)
    {
        if ((flags >> i) & 1)
            arcade->lastUnlockedLevel = i;
    }
    arcade->backgroundScrollSpeed = 1.0f;
    arcade->scrollSpeed = 3.0f;
    arcade->currentLevel = 0;
    arcade->renderDevice = g_device;
    arcade->spriteSheet = sheet;
    arcade->lastWonLevel = player->counters[kArcadeLevelsCounter] - 1;
    arcade->spriteRects = kArcadeSpriteRects;
    arcade->canSkipCredits = arcade->lastWonLevel == kLevels - 1;
    arcade->musicEmitter = {nullptr, 0xFFFFFFFF, -1};
    Common_util_821ED008(arcade->musicEmitter.emitter, 1.0f);
    arcade->jingleEmitter = {nullptr, 0xFFFFFFFF, -1};
    Common_util_821ED008(arcade->jingleEmitter.emitter, 1.0f);

    arcade->screenWidth = 320;
    arcade->screenHeight = 240;
    arcade->isWidescreen = g_isWidescreen != 0;
    Group82700178(arcade->renderDevice, kRenderWidth, kRenderHeight, 1, 1, kRenderFormat, 0, &arcade->gameTexture);
    arcade->gameTarget = D3DDevice_CreateSurface(kRenderWidth, kRenderHeight, kRenderFormat, 0, nullptr);
    arcade->renderer = new KlungosArcade_C8(arcade->renderDevice);

    const D3DRect* const rects = arcade->spriteRects;
    arcade->cabinet = new KlungosArcadeSprite(sheet, rects[kRectCabinet], nullptr);
    arcade->gameSprite = new KlungosArcadeSprite(arcade->gameTexture, D3DRect{0, 0, arcade->screenWidth, arcade->screenHeight}, nullptr);
    arcade->crashOverlay = new KlungosArcadeSprite(sheet, rects[kRectCrashOverlay], nullptr);
    PlaceCabinet(arcade);
    const D3DRect& overlay = rects[kRectCrashOverlay];
    const D3DXVector2 overlayPivot = {-10.0f, static_cast<float>(overlay.y2 - overlay.y1) + 10.0f};
    KlungosArcadeSprite_SetPivot(arcade->crashOverlay, &overlayPivot);
    const D3DXVector2 corner = {0.0f, 0.0f};
    arcade->crashSprite = new KlungosArcadeSprite(sheet, rects[kRectCrash], nullptr);
    KlungosArcadeSprite_SetPivot(arcade->crashSprite, &corner);

    arcade->background = new KlungosArcadeSprite();
    for (int32_t i = 0; i < 3; ++i)
    {
        KlungosArcadeSprite* const part = new KlungosArcadeSprite(sheet, rects[kRectBackground], arcade->background);
        SetPosition(part, static_cast<float>(i) * static_cast<float>(kBackgroundWidth), 0.0f);
        KlungosArcadeSprite_SetPivot(part, &corner);
    }
    for (int32_t i = 0; i < 3; ++i)
    {
        arcade->tileSprites[i] = new KlungosArcadeSprite(sheet, rects[i], nullptr);
        KlungosArcadeSprite_SetPivot(arcade->tileSprites[i], &corner);
    }
    arcade->tileSprites[kTileF] = new KlungosArcadeSprite(sheet, rects[kRectTileF], nullptr);
    const D3DXVector2 pivotF = {0.0f, static_cast<float>(rects[kRectTileF].y2 - rects[kRectTileF].y1 - kTileSize)};
    KlungosArcadeSprite_SetPivot(arcade->tileSprites[kTileF], &pivotF);

    for (int32_t i = 0; i < kLevels; ++i)
    {
        KlungosArcade_CC* const level = new KlungosArcade_CC{};
        level->arcadeGame = arcade;
        level->tileWidth = kTileSize;
        level->tileHeight = kTileSize;
        level->enemyRoot = new KlungosArcadeSprite();
        EntitySceneControlBanjoXKlungosArcade_ParseLevelLayout(level, kArcadeLevelLayouts[i]);
        arcade->levels[i] = level;
    }
    arcade->player = new KlungosArcade_104(arcade, arcade->scrollSpeed);
    arcade->levelBoss = new KlungosArcade_108(arcade);
    arcade->requestedScreen = kToSplash;
    g_klungosArcade = arcade;
    return arcade;
}

// 0x8244A800
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_8244A800(
    EntitySceneControlBanjoXKlungosArcade* arcade)
{
    const uint32_t* const music = arcade->currentMusic;
    if (!AudioEmitter_IsPlaying(&arcade->musicEmitter) &&
        (music == &arcade->menuMusic || music == &arcade->levelMusic || music == &arcade->lastLevelMusic))
    {
        PlayOn(arcade, &arcade->musicEmitter, music);
    }
    else if (EntitySceneControlBanjoXKlungosArcade_util_82B48A08(arcade->musicEmitter.emitter))
    {
        Audio_PauseSound(arcade->musicEmitter.emitter, false);
    }
}

// 0x8244A8B8. The game is drawn at 320 by 240, then shown on the cabinet's screen.
void EntitySceneControlBanjoXKlungosArcade_RenderGame(EntitySceneControlBanjoXKlungosArcade* arcade)
{
    KlungosArcade_C8* const renderer = arcade->renderer;
    KlungosArcade_104* const player = arcade->player;
    D3DSurface* const savedTarget = arcade->renderDevice->renderTarget;
    if (savedTarget)
        D3DResource_AddRef(savedTarget);
    D3DDevice_SetRenderTarget(arcade->renderDevice, 0, arcade->gameTarget);
    EntitySceneControlBanjoXKlungosArcade_util_8244CCF8(renderer, kRenderWidth, kRenderHeight);
    // Port only: what moves is on its way between two ticks.
    const float share = arcade->ticks.Share();
    const float scrollX = Klungo_Between(arcade->scrollXBefore, arcade->scrollX, share);
    const float backgroundScroll = Klungo_Between(arcade->backgroundScrollBefore, arcade->backgroundScroll, share);
    const KlungoShownSprite shownPlayer(static_cast<KlungosArcadeSprite*>(player), share);
    const KlungoShownSprite shownBoss(static_cast<KlungosArcadeSprite*>(arcade->levelBoss), share);
    const KlungoShownSprite shownProjectile(arcade->levelBoss->projectile, share);
    const Matrix44 view = Translation(-Rounded(scrollX), 0.0f, 0.0f);
    const Matrix44 farView =
        Translation(-static_cast<float>(static_cast<int32_t>(backgroundScroll + 0.5f) % kBackgroundWidth), 0.0f, 0.0f);
    if (arcade->currentScreen == kToPlay)
    {
        EntitySceneControlBanjoXKlungosArcade_BeginSpriteRender(renderer);
        EntitySceneControlBanjoXKlungosArcade_DrawSprite(renderer, arcade->background, farView);
        EntitySceneControlBanjoXKlungosArcade_DrawLevelTiles(CurrentLevel(arcade), renderer, view);
        if (IsLastLevel(arcade))
            EntitySceneControlBanjoXKlungosArcade_DrawSprite(renderer, arcade->levelBoss, view);
        const float x = player->x;
        const float y = player->y;
        SetPosition(player, Rounded(x), Rounded(y));
        EntitySceneControlBanjoXKlungosArcade_DrawSprite(renderer, player, view);
        SetPosition(player, x, y);
        if (IsLastLevel(arcade))
            EntitySceneControlBanjoXKlungosArcade_DrawSprite(renderer, arcade->levelBoss->projectile, view);
        if (player->state == kPlayerCrashed)
            EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_8244D5C0(renderer, arcade->crashSprite);
        EntitySceneControlBanjoXKlungosArcade_EndSpriteRender(renderer);
    }
    else if (arcade->currentScreen == kToCredits)
    {
        EntitySceneControlBanjoXKlungosArcade_BeginSpriteRender(renderer);
        EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_8244D5C0(renderer, player);
        EntitySceneControlBanjoXKlungosArcade_EndSpriteRender(renderer);
    }
    else
    {
        D3DDevice_Clear(arcade->renderDevice, 0, nullptr, 0xF, 0xFF000000, 0.0f, 0, false);
    }
    D3DDevice_Resolve(arcade->renderDevice, 0, nullptr, arcade->gameTexture, nullptr, 0, 0, nullptr, 0.0f, 0, nullptr);
    D3DDevice_SetRenderTarget(arcade->renderDevice, 0, savedTarget);
    PlaceCabinet(arcade);
    EntitySceneControlBanjoXKlungosArcade_util_8244CCF8(renderer, arcade->displayWidth, arcade->displayHeight);
    EntitySceneControlBanjoXKlungosArcade_BeginSpriteRender(renderer);
    EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_8244D5C0(renderer, arcade->gameSprite);
    if (arcade->currentScreen == kToPlay && player->state == kPlayerCrashed)
        EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_8244D5C0(renderer, arcade->crashOverlay);
    EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_8244D5C0(renderer, arcade->cabinet);
    EntitySceneControlBanjoXKlungosArcade_EndSpriteRender(renderer);
}

// 0x8244AF28. The crash's dialog is over: back to the splash screen.
void EntitySceneControlBanjoXKlungosArcade_OnDialogDone(void*)
{
    EntitySceneControlBanjoXKlungosArcade* const arcade = g_klungosArcade;
    if (!arcade)
        return;
    arcade->requestedScreen = kToSplash;
    arcade->currentScreen = kToSplash;
    SwitchMusic(arcade, nullptr);
    ShowScene(arcade, kSceneArcadeSplash);
    arcade->isDialogOpen = 0;
}

// 0x8244B178
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_8244B178(
    EntitySceneControlBanjoXKlungosArcade* arcade)
{
    Profile* const player = arcade->playerSlot == kSharedSlot ? g_session.players[0] : Profile_FindLocal(arcade->playerSlot);
    arcade->isDialogOpen = 1;
    arcade->timeSinceCrash = 0.0f;
    Common_util_823F0890(g_uiWorld->level->dialogQueue, &arcade->crashDialog, nullptr, player, "", 1,
                         EntitySceneControlBanjoXKlungosArcade_OnDialogDone, 0, nullptr, 0, 0, 0, 0);
}

// Part of 0x8244B238, whose every frame is one of these.
static void EntitySceneControlBanjoXKlungosArcade_Tick(EntitySceneControlBanjoXKlungosArcade* arcade)
{
    KlungosArcade_104* const player = arcade->player;
    if (arcade->currentScreen == kToCredits && player->state == kPlayerCredits)
        EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_82449C70(player);
    if (arcade->currentScreen != kToPlay || player->state == kPlayerCrashed)
        return;
    KlungosArcade_CC* const level = CurrentLevel(arcade);
    EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_8244BD48(level, kXboxFrameTime);
    if (player->state == kPlayerRunning)
    {
        arcade->backgroundScroll += arcade->backgroundScrollSpeed;
        arcade->scrollX =
            std::min(arcade->scrollSpeed + arcade->scrollX, static_cast<float>(level->width - arcade->screenWidth));
    }
    if (IsLastLevel(arcade))
    {
        if (arcade->levelBoss->state == kBossThrowing)
            EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_82448D80(arcade->levelBoss);
        else if (arcade->levelBoss->state == kBossFalling)
            EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_82449010(arcade->levelBoss);
    }
    const int32_t before = player->state;
    EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_82449C70(player);
    if (player->state == before)
        return;
    if (player->state == kPlayerWinning)
    {
        ShowScene(arcade, kSceneArcadeLevelWon);
    }
    else if (player->state == kPlayerDead)
    {
        arcade->requestedScreen = kToLevelMenu;
        arcade->currentScreen = kToLevelMenu;
        SwitchMusic(arcade, &arcade->menuMusic);
        ShowScene(arcade, kSceneArcadeLevelMenu);
    }
}

// 0x8244B238
void EntitySceneControlBanjoXKlungosArcade_UpdateGame(EntitySceneControlBanjoXKlungosArcade* arcade, float frameTime)
{
    KlungosArcade_104* const player = arcade->player;
    if (!arcade->isPaused && arcade->currentScreen == kToPlay && !arcade->isDialogOpen && player->state != kPlayerWon &&
        player->state != kPlayerCrashed && player->state != kPlayerWinning &&
        ((PadPressed(arcade) & kButtonStart) || !(g_connectedPads & (1u << arcade->playerSlot))))
    {
        arcade->isPaused = 1;
        EntitySceneControlBanjoXKlungosArcade_PlaySound(arcade, &arcade->pressCue);
        if (arcade->currentMusic && !EntitySceneControlBanjoXKlungosArcade_util_82B48A08(arcade->musicEmitter.emitter))
            Audio_PauseSound(arcade->musicEmitter.emitter, true);
        ShowScene(arcade, kSceneArcadeGamePaused);
    }
    if (arcade->isPaused)
    {
        arcade->pressedSinceTick = 0;
        return;
    }
    EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_8244A800(arcade);
    if (arcade->requestedScreen != arcade->currentScreen)
        Common_util_8244AD20(arcade, arcade->requestedScreen);
    if (arcade->currentScreen == kToPlay && player->state == kPlayerCrashed)
    {
        if (arcade->isDialogOpen)
            return;
        arcade->timeSinceCrash += frameTime;
        if (arcade->timeSinceCrash >= arcade->crashDialogDelay)
            EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_8244B178(arcade);
        return;
    }
    arcade->pressedSinceTick |= PadPressed(arcade);
    for (int32_t due = arcade->ticks.Advance(frameTime); due > 0; --due)
    {
        NotePlaces(arcade);
        EntitySceneControlBanjoXKlungosArcade_Tick(arcade);
        arcade->pressedSinceTick = 0;
    }
}

// 0x8244B520
void EntitySceneControlBanjoXKlungosArcade_DestroyGame(EntitySceneControlBanjoXKlungosArcade* arcade)
{
    Delete(arcade->levelBoss);
    Delete(arcade->player);
    for (KlungosArcade_CC*& level : arcade->levels)
    {
        if (!level)
            continue;
        delete[] level->tiles;
        delete level->enemyRoot;
        Delete(level);
    }
    for (KlungosArcadeSprite*& tile : arcade->tileSprites)
        Delete(tile);
    Delete(arcade->background);
    Delete(arcade->crashSprite);
    Delete(arcade->cabinet);
    Delete(arcade->crashOverlay);
    Delete(arcade->gameSprite);
    Delete(arcade->renderer);
    if (arcade->gameTarget)
    {
        D3DResource_Release(arcade->gameTarget);
        arcade->gameTarget = nullptr;
    }
    if (arcade->gameTexture)
    {
        D3DResource_Release(arcade->gameTexture);
        arcade->gameTexture = nullptr;
    }
    Common_util_8239F790(&arcade->musicEmitter, true, 0);
    Common_util_8239F790(&arcade->jingleEmitter, true, 0);
    g_klungosArcade = nullptr;
}

// 0x8244B748
int32_t EntitySceneControlBanjoXKlungosArcade_ParseLevelLayout(KlungosArcade_CC* level, const char* layout)
{
    int32_t columns = 0;
    int32_t rows = 1;
    int32_t length = 0;
    for (const char* c = layout; *c; ++c)
    {
        if (*c == '\n')
        {
            ++rows;
            length = 0;
        }
        else if (*c != '\r')
        {
            columns = std::max(columns, ++length);
        }
    }
    level->tiles = new uint8_t[rows * columns]{};
    int32_t row = 0;
    int32_t column = 0;
    for (const char* c = layout; *c; ++c)
    {
        if (*c == '\n')
        {
            ++row;
            column = 0;
            continue;
        }
        if (*c == '\r')
            continue;
        uint8_t* const tile = &level->tiles[row * columns + column];
        if (*c == 'X')
        {
            *tile = kTileX;
        }
        else if (*c == 'T')
        {
            *tile = kTileT;
        }
        else if (*c == 'F')
        {
            *tile = kTileF;
        }
        else if (*c >= '1' && *c <= '9')
        {
            const D3DRect* const rects = level->arcadeGame->spriteRects;
            const D3DRect& frame = rects[kRectEnemy];
            const int32_t step = frame.y2 - frame.y1 - 1;
            const float x = static_cast<float>(static_cast<int32_t>((static_cast<float>(column) + 0.5f) *
                                                                    static_cast<float>(level->tileWidth)));
            const float y = static_cast<float>(static_cast<int32_t>(
                (static_cast<float>(row) + 1.0f) * static_cast<float>(level->tileHeight) - static_cast<float>(step >> 1)));
            for (int32_t i = 0; i < *c - '0'; ++i)
            {
                new KlungosArcadeEnemy(level->arcadeGame, D3DXVector2{x, y - static_cast<float>(i * step)}, (i + column) % 2,
                                  frame, rects[kRectEnemy + 1], level->enemyRoot);
            }
        }
        ++column;
    }
    level->columnCount = columns;
    level->rowCount = rows;
    level->width = level->tileWidth * columns;
    level->height = level->tileHeight * rows;
    return 1;
}

// 0x8244BA80
void EntitySceneControlBanjoXKlungosArcade_DrawLevelTiles(KlungosArcade_CC* level, KlungosArcade_C8* renderer,
                                                          Matrix44 view)
{
    for (int32_t row = 0; row < level->rowCount; ++row)
    {
        for (int32_t column = 0; column < level->columnCount; ++column)
        {
            const int32_t tile = static_cast<int8_t>(level->tiles[row * level->columnCount + column]);
            if (tile <= kTileNone)
                continue;
            const Matrix44 offset = Translation(static_cast<float>(column * level->tileWidth),
                                                static_cast<float>(row * level->tileHeight), 0.0f);
            EntitySceneControlBanjoXKlungosArcade_DrawSprite(renderer, level->arcadeGame->tileSprites[tile],
                                                             Multiply(offset, view));
        }
    }
    EntitySceneControlBanjoXKlungosArcade_DrawSprite(renderer, level->enemyRoot, view);
}

// 0x8244BD48
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_8244BD48(KlungosArcade_CC* level, float frameTime)
{
    for (KlungosArcadeSprite* const enemy : level->enemyRoot->children)
        KlungosArcadeSprite_UpdateTree(enemy, frameTime);
}

// 0x8244BE28. Each tile overlapped pushes the box out by the shortest of the moves against its velocity.
void EntitySceneControlBanjoXKlungosArcade_CollideWithTiles(const KlungosArcade_CC* level, D3DXVector2 position,
                                                            D3DXVector2 half, D3DXVector2 velocity,
                                                            D3DXVector2* moved, bool* floor, bool* ceiling)
{
    *moved = velocity;
    const float targetY = velocity.y + position.y;
    float x = velocity.x + position.x;
    float y = targetY;
    float left = x - half.x;
    float right = half.x + x;
    float top = y - half.y;
    float bottom = half.y + y;
    const float tileWidth = static_cast<float>(level->tileWidth);
    const float tileHeight = static_cast<float>(level->tileHeight);
    const int32_t firstColumn = static_cast<int32_t>(std::min(position.x - half.x, left) / tileWidth);
    const int32_t firstRow = static_cast<int32_t>(std::min(position.y - half.y, top) / tileHeight);
    const int32_t lastRow =
        static_cast<int32_t>((tileWidth + std::min(position.y + half.y, bottom)) / tileHeight);
    const int32_t lastColumn =
        static_cast<int32_t>((tileWidth + std::min(position.x + half.x, right)) / tileWidth);
    for (int32_t row = firstRow; row <= lastRow; ++row)
    {
        for (int32_t column = firstColumn; column <= lastColumn; ++column)
        {
            if (column < 0 || column >= level->columnCount || row < 0 || row >= level->rowCount)
                continue;
            const int32_t tile = static_cast<int8_t>(level->tiles[level->columnCount * row + column]);
            if (tile == kTileNone || tile == kTileF)
                continue;
            const float tileLeft = static_cast<float>(level->tileWidth * column);
            const float tileRight = static_cast<float>((column + 1) * level->tileWidth);
            const float tileTop = static_cast<float>(level->tileHeight * row);
            const float tileBottom = static_cast<float>((row + 1) * level->tileHeight);
            if (top > tileBottom || bottom < tileTop || right < tileLeft || left > tileRight)
                continue;
            D3DXVector2 pushes[4];
            int32_t count = 0;
            if (velocity.y > 0.0f)
                pushes[count++] = {0.0f, tileTop - bottom};
            pushes[count++] = {tileLeft - right, 0.0f};
            if (velocity.x < 0.0f)
                pushes[count++] = {tileRight - left, 0.0f};
            if (velocity.y < 0.0f)
                pushes[count++] = {0.0f, tileBottom - top};
            D3DXVector2 shortest = pushes[0];
            for (int32_t i = 1; i < count; ++i)
            {
                const D3DXVector2& push = pushes[i];
                if (push.x * push.x + push.y * push.y < shortest.x * shortest.x + shortest.y * shortest.y)
                    shortest = push;
            }
            x += shortest.x;
            y += shortest.y;
            moved->x = x - position.x;
            moved->y = y - position.y;
            left = x - half.x;
            right = half.x + x;
            top = y - half.y;
            bottom = half.y + y;
        }
    }
    *floor = y < targetY;
    *ceiling = y > targetY;
}

// 0x8244C1C8
KlungosArcadeSprite::KlungosArcadeSprite()
{
    KlungosArcadeSprite_Init(this, nullptr, D3DRect{0, 0, 0, 0}, nullptr);
}

// 0x8244C2C0
KlungosArcadeSprite::KlungosArcadeSprite(D3DTexture* texture, D3DRect rect, KlungosArcadeSprite* parent)
{
    KlungosArcadeSprite_Init(this, texture, rect, parent);
}

// 0x8244C348
void KlungosArcadeSprite_Init(KlungosArcadeSprite* sprite, D3DTexture* texture, D3DRect rect, KlungosArcadeSprite* parent)
{
    sprite->scaleX = 1.0f;
    sprite->scaleY = 1.0f;
    sprite->x = 0.0f;
    sprite->y = 0.0f;
    sprite->rotationAngle = 0.0f;
    for (float& channel : sprite->colour)
        channel = 1.0f;
    sprite->isVisible = 1;
    sprite->isActive = 1;
    sprite->transformChanged = 1;
    sprite->pivotX = static_cast<float>(rect.x2 - rect.x1) * 0.5f;
    sprite->pivotY = static_cast<float>(rect.y2 - rect.y1) * 0.5f;
    KlungosArcadeSprite_SetTextureRect(sprite, texture, rect);
    sprite->parent = parent;
    if (parent)
        parent->children.push_back(sprite);
}

// 0x8244C668
void KlungosArcadeSprite_RemoveChild(KlungosArcadeSprite* sprite, KlungosArcadeSprite* child)
{
    std::vector<KlungosArcadeSprite*>& children = sprite->children;
    const auto it = std::find(children.begin(), children.end(), child);
    if (it != children.end())
        children.erase(it);
    child->parent = nullptr;
}

// 0x8244C810. Scale, then rotation, then position.
const Matrix44* KlungosArcadeSprite_GetLocalMatrix(KlungosArcadeSprite* sprite)
{
    if (sprite->transformChanged)
    {
        Matrix44 rotation;
        Common_util_82209868(&rotation, sprite->rotationAngle);
        const Matrix44 scale = Scaling(sprite->scaleX, sprite->scaleY, 1.0f);
        const Matrix44 translation = Translation(sprite->x, sprite->y, 0.0f);
        sprite->transform = Multiply(Multiply(scale, rotation), translation);
        sprite->transformChanged = 0;
    }
    return &sprite->transform;
}

// 0x8244CA50
void KlungosArcadeSprite_UpdateTree(KlungosArcadeSprite* sprite, float frameTime)
{
    if (!sprite->isActive)
        return;
    sprite->Update(frameTime);
    for (KlungosArcadeSprite* const child : sprite->children)
        KlungosArcadeSprite_UpdateTree(child, frameTime);
}

// 0x8244C268 is KlungosArcadeSprite's deleting dtor: the body below, then Mem_Free.
// 0x8244CB48. The children go with it, and it leaves its parent's.
KlungosArcadeSprite::~KlungosArcadeSprite()
{
    for (KlungosArcadeSprite* const child : children)
    {
        child->parent = nullptr;
        delete child;
    }
    if (parent)
        KlungosArcadeSprite_RemoveChild(parent, this);
}

// The arcade's constructor makes it in place; the screen size follows the front buffer.
KlungosArcade_C8::KlungosArcade_C8(D3DDevice* device)
    : renderDevice(device), savedBlendEnable(0), savedSrcBlend(0), savedDestBlend(0), savedCullMode(0), savedHalfPixelOffset(0), savedMagFilter(0), savedVertexShader(nullptr), savedPixelShader(nullptr),
      savedDeclaration(nullptr)
{
    EntitySceneControlBanjoXKlungosArcade_util_8244CCF8(this, static_cast<int32_t>(g_displaySettings.width),
                                                        static_cast<int32_t>(g_displaySettings.height));
}

// 0x8244CCF8. Pixel centres, then pixels to clip space with y down.
void EntitySceneControlBanjoXKlungosArcade_util_8244CCF8(KlungosArcade_C8* renderer, int32_t width, int32_t height)
{
    const Matrix44 centre = Translation(-0.5f, -0.5f, 0.0f);
    const Matrix44 scale = Scaling(2.0f / static_cast<float>(width), 2.0f / static_cast<float>(height), 0.0f);
    const Matrix44 offset = Translation(-1.0f, -1.0f, 0.0f);
    const Matrix44 flip = Scaling(1.0f, -1.0f, 1.0f);
    renderer->projection = Multiply(Multiply(Multiply(centre, scale), offset), flip);
}

// 0x8244CFF0. Saves the device state it changes, then sets its shaders, blending and point filtering.
void EntitySceneControlBanjoXKlungosArcade_BeginSpriteRender(KlungosArcade_C8* renderer)
{
    D3DDevice* const device = renderer->renderDevice;
    D3DVertexDeclaration* const declaration = device->vertexDeclaration;
    if (declaration)
        D3DResource_AddRef(declaration);
    renderer->savedDeclaration = declaration;
    void* const vertexShader = device->vertexShader;
    if (vertexShader)
        D3DResource_AddRef(vertexShader);
    renderer->savedVertexShader = static_cast<D3DVertexShader*>(vertexShader);
    void* const pixelShader = device->pixelShader;
    if (pixelShader)
        D3DResource_AddRef(pixelShader);
    renderer->savedPixelShader = static_cast<D3DPixelShader*>(pixelShader);
    D3DDevice_SetVertexShader(device, g_textureVertexShader);
    D3DDevice_SetPixelShader(device, g_textureConstantPixelShader);
    device->vertexDeclaration = g_positionTextureDecl;
    device->dirtyStates |= 0x80000;
    renderer->savedBlendEnable = device->blendEnable >> 31;
    renderer->savedSrcBlend = device->blendModes & 0x1F;
    renderer->savedDestBlend = (device->blendModes >> 8) & 0x1F;
    renderer->savedCullMode = device->rasterMode & 7;
    renderer->savedHalfPixelOffset = device->halfPixelOffset & 1;
    renderer->savedMagFilter = (device->fetchConstants[0][4] >> 10) & 1 ? 4 : (device->fetchConstants[0][3] >> 19) & 3;
    D3DDevice_SetStateBit31(device, 1);
    D3DDevice_SetStateBits0(device, 6);
    D3DDevice_SetStateBits8(device, 7);
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    device->halfPixelOffset &= ~1u;
    device->dirtyMiscStates |= 1ull << 35;
    D3DDevice_SetSamplerMagFilter(device, 0, 0);
}

// 0x8244D1A8. The sprite, then its children under it.
void EntitySceneControlBanjoXKlungosArcade_DrawSpriteTree(KlungosArcade_C8* renderer, KlungosArcadeSprite* sprite,
                                                          Matrix44 parent)
{
    if (!sprite->isVisible)
        return;
    const Matrix44 world = Multiply(*KlungosArcadeSprite_GetLocalMatrix(sprite), parent);
    if (sprite->texture)
    {
        D3DDevice* const device = renderer->renderDevice;
        const Matrix44 transform = Matrix44_Transpose(Multiply(world, renderer->projection));
        D3DDevice_SetTexture(device, 0, sprite->texture, 0x80000000);
        D3DDevice_SetVertexShaderConstantF(device, 0, &transform.r[0].x, 4, 1ull << 63);
        std::memcpy(device->pixelConstant0, sprite->colour, sizeof(device->pixelConstant0));
        device->dirtyPixelConstants |= 1ull << 63;
        if (void* const vertices = D3DDevice_BeginVertices(device, 6, 4, sizeof(KlungosArcadeSpriteVertex)))
        {
            std::memcpy(vertices, sprite->vertices, sizeof(sprite->vertices));
            device->commandPosition = device->verticesEnd;
        }
    }
    for (KlungosArcadeSprite* const child : sprite->children)
        EntitySceneControlBanjoXKlungosArcade_DrawSpriteTree(renderer, child, world);
}

// 0x8244D540
void EntitySceneControlBanjoXKlungosArcade_DrawSprite(KlungosArcade_C8* renderer, KlungosArcadeSprite* sprite,
                                                      Matrix44 parent)
{
    EntitySceneControlBanjoXKlungosArcade_DrawSpriteTree(renderer, sprite, parent);
}

// 0x8244D5C0
void EntitySceneControlBanjoXKlungosArcade_GetClass_callback_helper_8244D5C0(KlungosArcade_C8* renderer,
                                                                             KlungosArcadeSprite* sprite)
{
    EntitySceneControlBanjoXKlungosArcade_DrawSpriteTree(renderer, sprite, g_identityMatrix);
}

// 0x8244D618. Puts back what EntitySceneControlBanjoXKlungosArcade_BeginSpriteRender saved.
void EntitySceneControlBanjoXKlungosArcade_EndSpriteRender(KlungosArcade_C8* renderer)
{
    D3DDevice* const device = renderer->renderDevice;
    device->vertexDeclaration = renderer->savedDeclaration;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, renderer->savedVertexShader);
    D3DDevice_SetPixelShader(device, renderer->savedPixelShader);
    if (renderer->savedVertexShader)
    {
        D3DResource_Release(renderer->savedVertexShader);
        renderer->savedVertexShader = nullptr;
    }
    if (renderer->savedPixelShader)
    {
        D3DResource_Release(renderer->savedPixelShader);
        renderer->savedPixelShader = nullptr;
    }
    if (renderer->savedDeclaration)
    {
        D3DResource_Release(renderer->savedDeclaration);
        renderer->savedDeclaration = nullptr;
    }
    D3DDevice_SetStateBit31(device, renderer->savedBlendEnable);
    D3DDevice_SetStateBits0(device, renderer->savedSrcBlend);
    D3DDevice_SetStateBits8(device, renderer->savedDestBlend);
    device->rasterMode = (device->rasterMode & ~7u) | (renderer->savedCullMode & 7);
    device->dirtyStates |= 0x40;
    device->halfPixelOffset = (device->halfPixelOffset & ~1u) | (renderer->savedHalfPixelOffset & 1);
    device->dirtyMiscStates |= 1ull << 35;
    D3DDevice_SetSamplerMagFilter(device, 0, renderer->savedMagFilter);
}
