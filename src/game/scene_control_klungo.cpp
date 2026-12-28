#include "game/scene_control_klungo.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "game/asset_handlers.h"
#include "game/audio_main.h"
#include "game/display.h"
#include "game/engine.h"
#include "game/game_callback3.h"
#include "game/game_mode.h"
#include "game/global_shaders.h"
#include "game/klungos_arcade.h"
#include "game/klungos_dlc_game.h"
#include "game/level_load.h"
#include "game/loading_screen.h"
#include "game/scene_control_common.h"
#include "libraries/d3d.h"

using namespace scene_control;

namespace
{
constexpr int32_t kGameplayPaused = 2; // g_gameplayState while the game is paused
constexpr uint32_t kBlack = 0xFF000000;

constexpr float kBlockSize = 32.0f;
constexpr float kHalfBlock = 16.0f;
constexpr float kHalfWidth = 1280.0f;
constexpr float kHalfHeight = 720.0f;
constexpr float kWallY = 534.0f; // where the ball bounces off the top and bottom rows
constexpr float kPaddleY = 550.0f;
constexpr float kTopSpeed = 70.0f;
constexpr int32_t kLastScore = 9;
constexpr int32_t kDigitSize = 6;

// The scores' digits, 6 rows of 6 blocks each (kScoreDigits).
constexpr char kScoreDigits[10][kDigitSize][kDigitSize + 1] = {
    {"111111", "100001", "100001", "100001", "100001", "111111"},
    {"001100", "000100", "000100", "000100", "000100", "001110"},
    {"111111", "000001", "111111", "100000", "100000", "111111"},
    {"111111", "000001", "111111", "000001", "000001", "111111"},
    {"100001", "100001", "111111", "000001", "000001", "000001"},
    {"111111", "100000", "111111", "000001", "000001", "111111"},
    {"111111", "100000", "111111", "100001", "100001", "111111"},
    {"011111", "000001", "000001", "000001", "000001", "000001"},
    {"111111", "100001", "111111", "100001", "100001", "111111"},
    {"111111", "100001", "111111", "000001", "000001", "111111"},
};

void NormaliseDirection(EntitySceneControlBanjoXKlungoPong* self)
{
    const float inverse = 1.0f / std::sqrt(self->ballDirectionX * self->ballDirectionX + self->ballDirectionY * self->ballDirectionY);
    self->ballDirectionX *= inverse;
    self->ballDirectionY *= inverse;
}

// The ball got past a paddle: the other side scores, and past 9 both start again.
void ScorePoint(EntitySceneControlBanjoXKlungoPong* self, int32_t side)
{
    if (++self->paddles[side].score > kLastScore)
    {
        self->paddles[0].score = 0;
        self->paddles[1].score = 0;
    }
    EntitySceneControlBanjoXKlungoPong_ResetBall(self);
}

// Whether the ball meets a paddle rather than going past it.
bool Meets(const EntitySceneControlBanjoXKlungoPong* self, const EntitySceneControlBanjoXKlungoPong::Paddle& paddle)
{
    return self->ballY >= paddle.y - paddle.halfHeight && self->ballY < paddle.halfHeight + paddle.y;
}

// Sends the ball back from a paddle's face, which adds some of its speed.
void Bounce(EntitySceneControlBanjoXKlungoPong* self, const EntitySceneControlBanjoXKlungoPong::Paddle& paddle,
            float face)
{
    self->ballX = face * 2.0f - self->ballX;
    self->ballDirectionX = -self->ballDirectionX;
    self->ballDirectionY += paddle.speed * 0.014285714f * 0.2f;
    NormaliseDirection(self);
}

void DrawBlock(float x, float y)
{
    const float centre[2] = {x, y};
    EntitySceneControlBanjoXKlungoPong_GetClass_callback_helper_824484E0(centre);
}

void ClearScreen(uint32_t colour)
{
    D3DDevice_Clear(g_device, 0, nullptr, 0x3F, colour, g_usesReversedDepth ? 0.0f : 1.0f, 0, false);
}
} // namespace

// 0x82447980. The Xbox gives its own 224 bytes.
void EntitySceneControlBanjoXKlungoPong_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlBanjoXKlungoPong);
    sizes->paramsSize = sizeof(SceneControlObjParams);
}

// 0x82447A28
int32_t EntitySceneControlBanjoXKlungoPong_Init(Object* object, const ObjCreateParams*)
{
    auto* const self = static_cast<EntitySceneControlBanjoXKlungoPong*>(object);
    for (int32_t i = 0; i < 2; ++i)
    {
        EntitySceneControlBanjoXKlungoPong::Paddle& paddle = self->paddles[i];
        paddle.x = i ? 1000.0f : -1000.0f;
        paddle.y = 0.0f;
        paddle.scoreX = i ? 300.0f : -300.0f;
        paddle.scoreY = 500.0f;
        paddle.halfHeight = 128.0f;
        paddle.blockCount = 7;
        paddle.stickX = 0.0f;
        paddle.stickY = 0.0f;
        paddle.speed = 0.0f;
        paddle.score = 0;
        paddle.isComputer = 1;
        paddle.yBefore = 0.0f;
    }
    EntitySceneControlBanjoXKlungoPong_ResetBall(self);
    self->movingPaddleCount = 2;
    self->ticks = {};
    return 1;
}

// Part of 0x82447AF0, whose every frame is one of these.
static void EntitySceneControlBanjoXKlungoPong_Tick(EntitySceneControlBanjoXKlungoPong* self)
{
    self->ballXBefore = self->ballX;
    self->ballYBefore = self->ballY;
    for (EntitySceneControlBanjoXKlungoPong::Paddle& paddle : self->paddles)
        paddle.yBefore = paddle.y;
    for (int32_t i = 0; i < 2; ++i)
    {
        EntitySceneControlBanjoXKlungoPong::Paddle& paddle = self->paddles[i];
        const bool coming = i == 0 ? paddle.isComputer && self->ballDirectionX < 0.0f : self->ballDirectionX > 0.0f;
        if (!coming)
            continue;
        if (self->ballY > paddle.halfHeight + paddle.y)
            paddle.stickY = 1.0f;
        else if (self->ballY < paddle.y - paddle.halfHeight)
            paddle.stickY = -1.0f;
        else
            paddle.stickY = 0.0f;
    }
    for (int32_t i = 0; i < self->movingPaddleCount; ++i)
    {
        EntitySceneControlBanjoXKlungoPong::Paddle& paddle = self->paddles[i];
        if (!paddle.isComputer)
        {
            const PadState& state = g_controllerPads[i]->padState;
            const PadSample& sample = state.samples[state.latestIndex];
            paddle.stickX = sample.leftX;
            paddle.stickY = sample.leftY;
        }
        if (paddle.stickY == 0.0f)
            paddle.speed *= 0.80000001f;
        else
            paddle.speed = std::clamp(paddle.stickY * 8.0f + paddle.speed, -kTopSpeed, kTopSpeed);
        paddle.y = std::clamp(paddle.y + paddle.speed, -kPaddleY, kPaddleY);
    }
    EntitySceneControlBanjoXKlungoPong_UpdateBall(self);
}

// 0x82447AF0. The computer follows the ball while it's coming; the right paddle always does.
void EntitySceneControlBanjoXKlungoPong_Slot5(Object* object, GameWorld*, float frameTime)
{
    auto* const self = static_cast<EntitySceneControlBanjoXKlungoPong*>(object);
    for (int32_t due = self->ticks.Advance(frameTime); due > 0; --due)
        EntitySceneControlBanjoXKlungoPong_Tick(self);
    self->age += frameTime;
}

// 0x82447CA8. Each bounce makes it a tenth faster.
void EntitySceneControlBanjoXKlungoPong_UpdateBall(EntitySceneControlBanjoXKlungoPong* self)
{
    self->ballX += self->ballDirectionX * self->ballSpeed;
    self->ballY += self->ballDirectionY * self->ballSpeed;
    bool bounced = false;
    if (self->ballY < -kWallY || self->ballY > kWallY)
    {
        self->ballY = (self->ballY < 0.0f ? -kWallY : kWallY) * 2.0f - self->ballY;
        self->ballDirectionY = -self->ballDirectionY;
        bounced = true;
    }
    const float leftFace = self->paddles[0].x + kHalfBlock;
    if (self->ballX < leftFace)
    {
        if (Meets(self, self->paddles[0]))
        {
            Bounce(self, self->paddles[0], leftFace);
            bounced = true;
        }
        else
        {
            ScorePoint(self, 1);
        }
    }
    const float rightFace = self->paddles[1].x - kHalfBlock;
    if (self->ballX > rightFace)
    {
        if (Meets(self, self->paddles[1]))
        {
            Bounce(self, self->paddles[1], rightFace);
            bounced = true;
        }
        else
        {
            ScorePoint(self, 0);
        }
    }
    if (bounced)
        self->ballSpeed = std::clamp(self->ballSpeed * 1.1f, 0.0f, kTopSpeed);
}

// 0x82447EF0
void EntitySceneControlBanjoXKlungoPong_ResetBall(EntitySceneControlBanjoXKlungoPong* self)
{
    self->ballX = 0.0f;
    self->ballY = 0.0f;
    self->ballXBefore = 0.0f;
    self->ballYBefore = 0.0f;
    self->ballDirectionX = Random() >= 0.5f ? 1.0f : -1.0f;
    self->ballDirectionY = Random() * 0.5f;
    NormaliseDirection(self);
    self->ballSpeed = 35.0f;
}

// 0x82447FE0
void EntitySceneControlBanjoXKlungoPong_Slot7(Object* object, const RenderFrameMessage*)
{
    EntitySceneControlBanjoXKlungoPong_Draw(static_cast<EntitySceneControlBanjoXKlungoPong*>(object));
}

// 0x82447FE8
void EntitySceneControlBanjoXKlungoPong_HandleMessage(Object* object, void* message)
{
    if (MessageType(message) == kObjMsgSceneBegin)
        ++g_klungoPongScenes;
    else if (MessageType(message) == kObjMsgSceneEnd)
        --g_klungoPongScenes;
    sceneControlObj_HandleMessage(object, message);
}

// 0x82448020. The two walls, the dotted line, the paddles and scores, then the ball.
void EntitySceneControlBanjoXKlungoPong_Draw(EntitySceneControlBanjoXKlungoPong* self)
{
    const float share = self->ticks.Share();
    EntitySceneControlBanjoXKlungoPong_BeginDraw(self);
    for (float x = -kHalfWidth; x < kHalfWidth; x += kBlockSize)
    {
        DrawBlock(x, 650.0f);
        DrawBlock(x, -650.0f);
    }
    for (float y = -kHalfHeight; y < kHalfHeight; y += kBlockSize * 4.0f)
        DrawBlock(0.0f, y);
    for (int32_t i = 0; i < self->movingPaddleCount; ++i)
    {
        const EntitySceneControlBanjoXKlungoPong::Paddle& paddle = self->paddles[i];
        float y = Klungo_Between(paddle.yBefore, paddle.y, share) - static_cast<float>(16 * paddle.blockCount);
        for (int32_t block = 0; block < paddle.blockCount; ++block, y += kBlockSize)
            DrawBlock(paddle.x, y);
        for (int32_t row = 0; row < kDigitSize; ++row)
        {
            for (int32_t column = 0; column < kDigitSize; ++column)
            {
                if (kScoreDigits[paddle.score][row][column] != '1')
                    continue;
                DrawBlock(paddle.scoreX - 96.0f + static_cast<float>(column) * kBlockSize,
                          paddle.scoreY + 96.0f - static_cast<float>(row) * kBlockSize);
            }
        }
    }
    DrawBlock(Klungo_Between(self->ballXBefore, self->ballX, share), Klungo_Between(self->ballYBefore, self->ballY, share));
}

// 0x824481E0. A layout unit is two of the game's, with the origin in the middle.
void EntitySceneControlBanjoXKlungoPong_BeginDraw(EntitySceneControlBanjoXKlungoPong*)
{
    D3DDevice* const device = g_device;
    device->fetchConstants[0][0] = (device->fetchConstants[0][0] & ~0xFC00u) | 2u << 10 | 2u << 13;
    device->dirtyFetchConstants |= 0x80000000;
    D3DDevice_SetSamplerMagFilter(device, 0, 1);
    D3DDevice_SetSamplerMinFilter(device, 0, 1);
    ClearScreen(0);
    const float scale[4][4] = {
        {1.0f / Layout_Width(), 0.0f, 0.0f, 0.0f},
        {0.0f, 1.0f / static_cast<float>(kLayoutHeight), 0.0f, 0.0f},
        {0.0f, 0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 0.0f, 1.0f},
    };
    D3DDevice_SetVertexShaderConstantF(device, 0, scale[0], 4, 1ull << 63);
    std::fill(std::begin(device->pixelConstant0), std::end(device->pixelConstant0), 1.0f);
    device->dirtyPixelConstants |= 1ull << 63;
    D3DDevice_SetStateBit31(device, 1);
    D3DDevice_SetStateBit30(device, 0);
    D3DDevice_SetStateBits0(device, 6);
    D3DDevice_SetStateBits8(device, 7);
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    device->colourWriteMask = 0xF;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | (device->renderTarget ? 0xFu : 0u);
    device->dirtyStates |= 1ull << 37;
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    device->depthEnabled = 0;
    device->depthStencil &= ~2u;
    device->dirtyStates |= 0x20800;
    Common_util_8225D188(device, 0);
    device->vertexDeclaration = g_position2ColourDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, g_diffuseVertexShader);
    D3DDevice_SetPixelShader(device, g_solidPixelShader);
}

// 0x824484E0
void EntitySceneControlBanjoXKlungoPong_GetClass_callback_helper_824484E0(const float* centre)
{
    struct Vertex
    {
        float x, y;
        uint32_t colour;
    };
    D3DDevice* const device = g_device;
    void* const vertices = D3DDevice_BeginVertices(device, 13, 4, sizeof(Vertex));
    if (!vertices)
        return;
    const float left = centre[0] - kHalfBlock;
    const float right = centre[0] + kHalfBlock;
    const float top = centre[1] + kHalfBlock;
    const float bottom = centre[1] - kHalfBlock;
    const Vertex quad[4] = {
        {left, top, 0xFFFFFFFF},
        {right, top, 0xFFFFFFFF},
        {right, bottom, 0xFFFFFFFF},
        {left, bottom, 0xFFFFFFFF},
    };
    std::memcpy(vertices, quad, sizeof(quad));
    device->commandPosition = device->verticesEnd;
}

// 0x82447998
const ObjectClass* EntitySceneControlBanjoXKlungoPong_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlBanjoXKlungoPong_GetSize;
        table.init = EntitySceneControlBanjoXKlungoPong_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntitySceneControlBanjoXKlungoPong_HandleMessage;
        table.step = EntitySceneControlBanjoXKlungoPong_Slot5;
        table.renderFrame = EntitySceneControlBanjoXKlungoPong_Slot7;
        return table;
    }();
    return &objectClass;
}

// 0x82448598. The Xbox gives its own 336 bytes.
void EntitySceneControlBanjoXKlungosArcade_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlBanjoXKlungosArcadeObject);
    sizes->paramsSize = sizeof(EntitySceneControlBanjoXKlungosArcadeParams);
}

// 0x82448640
int32_t EntitySceneControlBanjoXKlungosArcade_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntitySceneControlBanjoXKlungosArcadeObject*>(object);
    const auto* const own = static_cast<const EntitySceneControlBanjoXKlungosArcadeParams*>(params);
    self->spriteSheet = static_cast<TextureAsset*>(Asset_Get(&own->spriteSheet, 0));
    D3DTexture* sheet = nullptr;
    TextureResource_D3DTexture(self->spriteSheet, &sheet);
    self->game.arcade =
        EntitySceneControlBanjoXKlungosArcade_ConstructGame(new EntitySceneControlBanjoXKlungosArcade{}, sheet, own);
    Camera_Init(&self->arcadeCamera, "KlungoArcadeCam", 2);
    CameraSystem_AddCamera(0, &self->arcadeCamera, 1);
    return 1;
}

// 0x82448758
void EntitySceneControlBanjoXKlungosArcade_Destroy(Object* object)
{
    auto* const self = static_cast<EntitySceneControlBanjoXKlungosArcadeObject*>(object);
    Asset_Release(self->spriteSheet);
    if (self->game.arcade)
    {
        EntitySceneControlBanjoXKlungosArcade_DestroyGame(self->game.arcade);
        delete self->game.arcade;
    }
    CameraSystem_RemoveCamera(&self->arcadeCamera);
}

// 0x824487B8. While the game is paused only its music is.
void EntitySceneControlBanjoXKlungosArcade_Slot5(Object* object, GameWorld* world, float frameTime)
{
    auto* const self = static_cast<EntitySceneControlBanjoXKlungosArcadeObject*>(object);
    EntitySceneControlBanjoXKlungosArcade* const arcade = self->game.arcade;
    if (g_gameplayState == kGameplayPaused)
    {
        if (arcade->currentMusic && !EntitySceneControlBanjoXKlungosArcade_util_82B48A08(arcade->musicEmitter.emitter))
            Audio_PauseSound(arcade->musicEmitter.emitter, true);
        return;
    }
    if (!arcade->world)
        arcade->world = world;
    EntitySceneControlBanjoXKlungosArcade_UpdateGame(arcade, frameTime);
    if (arcade->hasQuit)
        Level_Unload(reinterpret_cast<uintptr_t>(world), 0);
    self->age += frameTime;
}

// 0x82448880
void EntitySceneControlBanjoXKlungosArcade_Slot7(Object* object, const RenderFrameMessage*)
{
    ClearScreen(kBlack);
    EntitySceneControlBanjoXKlungosArcade_RenderGame(
        static_cast<EntitySceneControlBanjoXKlungosArcadeObject*>(object)->game.arcade);
}

// 0x8244DB28
void EntitySceneControlBanjoXKlungosArcade_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntitySceneControlBanjoXKlungosArcadeObject*>(object);
    if (MessageType(message) == kObjMsgSceneBegin)
    {
        Common_util_82383B88(&self->world->holds, 0xFFFF, 0);
        g_drawsBloom = 0;
    }
    else if (MessageType(message) == kObjMsgSceneEnd)
    {
        Common_util_82383B88(&self->world->holds, 0xFFFF, 1);
        g_drawsBloom = 1;
    }
    sceneControlObj_HandleMessage(object, message);
}

// 0x824485B0
const ObjectClass* EntitySceneControlBanjoXKlungosArcade_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlBanjoXKlungosArcade_GetSize;
        table.init = EntitySceneControlBanjoXKlungosArcade_Init;
        table.destroy = EntitySceneControlBanjoXKlungosArcade_Destroy;
        table.handleMessage = EntitySceneControlBanjoXKlungosArcade_HandleMessage;
        table.step = EntitySceneControlBanjoXKlungosArcade_Slot5;
        table.renderFrame = EntitySceneControlBanjoXKlungosArcade_Slot7;
        return table;
    }();
    return &objectClass;
}

// 0x8244D740. The Xbox gives its own 336 bytes.
void EntitySceneControlBanjoXKlungosDLC_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlBanjoXKlungosArcadeObject);
    sizes->paramsSize = sizeof(EntitySceneControlBanjoXKlungosDLCParams);
}

// 0x8244D7E8
int32_t EntitySceneControlBanjoXKlungosDLC_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntitySceneControlBanjoXKlungosArcadeObject*>(object);
    const auto* const own = static_cast<const EntitySceneControlBanjoXKlungosDLCParams*>(params);
    self->spriteSheet = static_cast<TextureAsset*>(Asset_Get(&own->spriteSheet, 0));
    D3DTexture* sheet = nullptr;
    TextureResource_D3DTexture(self->spriteSheet, &sheet);
    const AssetId* levels[8];
    for (int32_t i = 0; i < 8; ++i)
        levels[i] = &own->levels[i];
    self->game.dlc =
        new KlungosDLC(sheet, levels, &own->dialogs[0], &own->dialogs[1], &own->dialogs[2], &own->dialogs[3], own->cues);
    Camera_Init(&self->arcadeCamera, "KlungoArcadeCam", 2);
    CameraSystem_AddCamera(0, &self->arcadeCamera, 1);
    return 1;
}

// 0x8244D968
void EntitySceneControlBanjoXKlungosDLC_Destroy(Object* object)
{
    auto* const self = static_cast<EntitySceneControlBanjoXKlungosArcadeObject*>(object);
    Asset_Release(self->spriteSheet);
    delete self->game.dlc;
    CameraSystem_RemoveCamera(&self->arcadeCamera);
}

// 0x8244D9C0. While the game is paused only its music is.
void EntitySceneControlBanjoXKlungosDLC_Slot5(Object* object, GameWorld* world, float frameTime)
{
    auto* const self = static_cast<EntitySceneControlBanjoXKlungosArcadeObject*>(object);
    KlungosDLC* const dlc = self->game.dlc;
    if (g_gameplayState == kGameplayPaused)
    {
        if (dlc->currentMusic && !EntitySceneControlBanjoXKlungosArcade_util_82B48A08(dlc->musicEmitter.emitter))
            Audio_PauseSound(dlc->musicEmitter.emitter, true);
        return;
    }
    if (!dlc->world)
        dlc->world = world;
    dlc->Update(frameTime);
    if (dlc->vf2())
        Level_Unload(reinterpret_cast<uintptr_t>(world), 0);
    self->age += frameTime;
}

// 0x8244DAA0
void EntitySceneControlBanjoXKlungosDLC_Slot7(Object* object, const RenderFrameMessage*)
{
    ClearScreen(kBlack);
    static_cast<EntitySceneControlBanjoXKlungosArcadeObject*>(object)->game.dlc->vf1();
}

// 0x8244D758
const ObjectClass* EntitySceneControlBanjoXKlungosDLC_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlBanjoXKlungosDLC_GetSize;
        table.init = EntitySceneControlBanjoXKlungosDLC_Init;
        table.destroy = EntitySceneControlBanjoXKlungosDLC_Destroy;
        table.handleMessage = EntitySceneControlBanjoXKlungosArcade_HandleMessage;
        table.step = EntitySceneControlBanjoXKlungosDLC_Slot5;
        table.renderFrame = EntitySceneControlBanjoXKlungosDLC_Slot7;
        return table;
    }();
    return &objectClass;
}
