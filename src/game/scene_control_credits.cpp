#include "game/scene_control_credits.h"

#include <cstring>

#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/app.h"
#include "game/cutscene.h"
#include "game/display.h"
#include "game/engine.h"
#include "game/font_renderer.h"
#include "game/game_hooks.h"
#include "game/global_shaders.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/profiles.h"
#include "game/scene_control_common.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/water_query.h"
#include "libraries/d3d.h"

using namespace scene_control;

namespace
{
using Record = EntitySceneControlBanjoXCredits::Record;
using Line = EntitySceneControlBanjoXCredits::Line;

enum RecordKind : int32_t
{
    kRecordTitle = 1,
    kRecordHeading,
    kRecordName,
    kRecordTwoNames,
    kRecordThreeNames,
    kRecordDialog,
    kRecordSpeed,
    kRecordGap,
};

enum TributeStep : uint32_t
{
    kTributeFadeIn,
    kTributeHold,
    kTributeFadeOut,
};

constexpr uint32_t kWhite = 0xFFFFFF;
constexpr float kFadeDistance = 70.0f;

const Record* NextRecord(const Record* record)
{
    return reinterpret_cast<const Record*>(reinterpret_cast<const uint8_t*>(record) + record->size);
}

void PlaceLine(Line* line, float y, int32_t texts, float scale, uint32_t colour)
{
    line->y = y;
    line->textCount = texts;
    line->scale = scale;
    line->colour = colour;
}

// Sets which colours are written; the hardware's copy follows only while a render target is set.
void SetColourWrite(uint32_t value)
{
    D3DDevice* const device = g_device;
    device->colourWriteMask = value;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | (device->renderTarget ? value : 0u);
    device->dirtyStates |= 1ull << 37;
}

D3DViewport FullViewport()
{
    return D3DViewport{0, 0, g_displaySettings.width, g_displaySettings.height, 0.0f, 1.0f};
}
} // namespace

// 0x824446D0. The Xbox gives its own 1936 bytes.
void EntitySceneControlBanjoXCredits_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlBanjoXCredits);
    sizes->paramsSize = sizeof(EntitySceneControlBanjoXCreditsParams);
}

// 0x82444778. The line after the last is cleared here; the Xbox leaves it as allocated.
int32_t EntitySceneControlBanjoXCredits_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntitySceneControlBanjoXCredits*>(object);
    const auto* const own = static_cast<const EntitySceneControlBanjoXCreditsParams*>(params);
    self->cutsceneAsset = own->cutsceneAsset;
    self->displayWidth = static_cast<int32_t>(Layout_Width());
    self->displayHeight = kLayoutHeight;
    self->scrollSpeed = 1.0f;
    self->wantedScrollSpeed = 1.0f;
    self->backdropAlpha = 1.0f;
    self->isOver = 0;
    self->topY = 150.0f;
    self->cutscene = nullptr;
    self->tributeAlpha = 0.0f;
    self->creditsPart = 0;
    self->tributePhase = kTributeFadeIn;
    self->bottomY = static_cast<float>(self->displayHeight) - 50.0f;

    LocTextReader reader;
    LocTextReader_Open(&reader, &own->textAsset, "credits");
    LocTextReader_Get(&reader, "tributeline1", self->tributeLines[0], 256, 1);
    LocTextReader_Get(&reader, "tributeline2", self->tributeLines[1], 256, 1);
    LocTextReader_Get(&reader, "tributeline3", self->tributeLines[2], 256, 1);

    self->records = static_cast<const Record*>(Asset_Get(&own->recordsAsset, 0));
    self->lineCount = 0;
    int32_t records = 0;
    for (const Record* record = self->records; record->kind; record = NextRecord(record))
    {
        if (record->kind > 0 && record->kind < kRecordGap)
            ++self->lineCount;
        ++records;
    }
    self->lines = static_cast<Line*>(Mem_AllocZeroed(sizeof(Line) * (self->lineCount + 1)));

    const float middle = static_cast<float>(self->displayWidth) * 0.5f;
    float y = self->bottomY + 20.0f;
    Line* line = self->lines;
    const Record* record = self->records;
    for (int32_t i = 0; i < records; ++i, record = NextRecord(record))
    {
        if (record->kind == kRecordGap)
        {
            y += record->value;
            continue;
        }
        line->kind = record->kind;
        line->alpha = 0.0f;
        line->isUsed = 0;
        line->textCount = 0;
        switch (record->kind)
        {
        case kRecordTitle:
            y += 60.0f;
            PlaceLine(line, y, 1, 2.0f, 0xFF8000);
            line->textX[0] = middle;
            LocTextReader_Get(&reader, record->keys[0], line->texts[0], 256, 1);
            y += 60.0f;
            break;
        case kRecordHeading:
            y += 50.0f;
            PlaceLine(line, y, 1, 1.8f, 0xFFFF00);
            line->textX[0] = middle;
            LocTextReader_Get(&reader, record->keys[0], line->texts[0], 256, 1);
            y += 50.0f;
            break;
        case kRecordName:
            PlaceLine(line, y, 1, 1.6f, kWhite);
            line->textX[0] = middle;
            LocTextReader_Get(&reader, record->keys[0], line->texts[0], 256, 1);
            y += 30.0f;
            break;
        case kRecordTwoNames:
            PlaceLine(line, y, 1, 1.6f, kWhite);
            line->textX[0] = middle - 200.0f;
            line->textX[1] = middle + 200.0f;
            LocTextReader_Get(&reader, record->keys[0], line->texts[0], 256, 1);
            if (record->keys[1][0])
            {
                LocTextReader_Get(&reader, record->keys[1], line->texts[1], 256, 1);
                line->textCount = 2;
            }
            y += 30.0f;
            if (std::strcmp(record->keys[1], "mstestkecjstrom") == 0)
            {
                ++line;
                WString_CopyS(line->texts[0], 256, u"CHRIS LIU");
                PlaceLine(line, y, 1, 1.6f, kWhite);
                line->textX[0] = middle - 200.0f;
                line->textX[1] = middle + 200.0f;
                y += 30.0f;
            }
            break;
        case kRecordThreeNames:
            PlaceLine(line, y, 1, 1.6f, kWhite);
            line->textX[0] = middle - 310.0f;
            line->textX[1] = middle;
            line->textX[2] = middle + 310.0f;
            LocTextReader_Get(&reader, record->keys[0], line->texts[0], 256, 1);
            if (record->keys[1][0])
            {
                LocTextReader_Get(&reader, record->keys[1], line->texts[1], 256, 1);
                line->textCount = 2;
            }
            if (record->keys[2][0])
            {
                LocTextReader_Get(&reader, record->keys[2], line->texts[2], 256, 1);
                line->textCount = 3;
            }
            y += 30.0f;
            break;
        case kRecordDialog:
            line->y = y;
            line->dialog = record->dialog;
            break;
        case kRecordSpeed:
            line->y = y;
            line->scrollSpeed = record->value;
            break;
        }
        ++line;
    }
    ++self->lineCount;
    if (reader.data)
        Asset_Release(reader.data);

    const XuiTypeface typeface{u"Common Arial", u"assetMan://aid_xuifont_common_arial", nullptr, 0.0f, nullptr};
    GameFontRenderer_CreateFont(UISystem_Get(), &typeface, 12.0f, 0, 0, &self->font);
    g_probeDragEnabled = 0;
    g_probeLiftEnabled = 0;
    g_probeBuoyancyEnabled = 0;
    self->showsSkipPrompt = 0;
    return 1;
}

// 0x82444DF0
void EntitySceneControlBanjoXCredits_Destroy(Object* object)
{
    auto* const self = static_cast<EntitySceneControlBanjoXCredits*>(object);
    if (self->lines)
    {
        Asset_Release(const_cast<Record*>(self->records));
        Mem_Free(self->lines);
        self->lines = nullptr;
    }
    GameFontRenderer_ReleaseFont(UISystem_Get(), self->font);
    g_probeDragEnabled = 1;
    g_probeLiftEnabled = 1;
    g_probeBuoyancyEnabled = 1;
    if (self->showsSkipPrompt && g_session.hasFirstPlayer)
    {
        IngameView_HideReturnUI(g_app->layoutStack, g_session.players[0], 0);
        self->showsSkipPrompt = 0;
    }
}

// 0x82444EC0
void EntitySceneControlBanjoXCredits_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntitySceneControlBanjoXCredits*>(object);
    GameWorld* const world = self->world;
    const int32_t type = MessageType(message);
    if (type == kObjMsgSceneBegin)
    {
        Camera_Init(&self->stillCamera, "Credits Still Camera", 0);
        self->stillCamera.aspectMode = 3;
        self->cutscene = Cutscene_Begin(world->cutscenePlayer, &self->cutsceneAsset, 0, &self->stillCamera);
        if (const uint16_t id = LevelElements_FindIdByType(world->elementLists, 51, true, 0, true))
        {
            Vec4 position;
            LevelElements_GetPosition(world->elementLists, id, &position);
            CameraSystem_AddCamera(0, &self->stillCamera, 0);
        }
    }
    else if (type == kObjMsgSceneEnd)
    {
        if (self->cutscene)
        {
            Cutscene_End(self->cutscene, world->cutscenePlayer);
            self->cutscene = nullptr;
        }
        CameraSystem_RemoveCamera(&self->stillCamera);
    }
    sceneControlObj_HandleMessage(object, message);
}

// 0x82444FA8
void EntitySceneControlBanjoXCredits_Step(Object* object, GameWorld* world, float frameTime)
{
    auto* const self = static_cast<EntitySceneControlBanjoXCredits*>(object);
    if (self->creditsPart == 0)
        EntitySceneControlBanjoXCredits_UpdateTribute(self, frameTime);
    else if (self->creditsPart == 1)
        EntitySceneControlBanjoXCredits_UpdateScroll(self, world, frameTime);
    self->age += frameTime;
}

// 0x82445010
void EntitySceneControlBanjoXCredits_UpdateTribute(EntitySceneControlBanjoXCredits* self, float frameTime)
{
    Cutscene_Step(self->cutscene, &self->stillCamera, 0.0f);
    switch (self->tributePhase)
    {
    case kTributeFadeIn:
        self->tributeAlpha += frameTime * 0.3f;
        if (self->tributeAlpha > 1.0f)
        {
            self->tributeAlpha = 1.0f;
            self->tributeTimeLeft = 5.0f;
            self->tributePhase = kTributeHold;
        }
        break;
    case kTributeHold:
        self->tributeTimeLeft -= frameTime;
        if (self->tributeTimeLeft <= 0.0f)
            self->tributePhase = kTributeFadeOut;
        break;
    case kTributeFadeOut:
        self->backdropAlpha -= frameTime * 0.3f;
        self->tributeAlpha -= frameTime * 0.3f;
        if (self->backdropAlpha <= 0.0f)
        {
            self->creditsPart = 1;
            if (g_session.hasFirstPlayer)
                self->showsSkipPrompt = IngameView_ShowSkipPrompt(g_session.players[0]);
        }
        break;
    }
}

// 0x82445138. The cutscene loops, and Y ends the credits early.
void EntitySceneControlBanjoXCredits_UpdateScroll(EntitySceneControlBanjoXCredits* self, GameWorld* world,
                                                  float frameTime)
{
    if (Cutscene* const cutscene = self->cutscene)
    {
        Cutscene_Step(cutscene, &self->stillCamera, frameTime);
        if (!cutscene->isHeldByDialog && (cutscene->isSkipped || cutscene->time >= cutscene->length))
            Cutscene_SeekNormalized(cutscene, 0.0f, false);
    }

    const float speed = self->wantedScrollSpeed;
    if (self->scrollSpeed < speed)
    {
        self->scrollSpeed += frameTime * 0.5f;
        if (self->scrollSpeed > speed)
            self->scrollSpeed = speed;
    }
    else if (self->scrollSpeed > speed)
    {
        self->scrollSpeed -= frameTime * 0.5f;
        if (self->scrollSpeed < speed)
            self->scrollSpeed = speed;
    }

    bool over = true;
    for (int32_t i = 0; i < self->lineCount; ++i)
    {
        Line& line = self->lines[i];
        line.y -= frameTime * self->scrollSpeed * 30.0f;
        const float y = line.y;
        if (y <= self->topY || y >= self->bottomY)
            line.alpha = 0.0f;
        else if (y > self->bottomY - kFadeDistance)
            line.alpha = (self->bottomY - y) * (1.0f / kFadeDistance);
        else if (y < self->topY + kFadeDistance)
            line.alpha = (y - self->topY) * (1.0f / kFadeDistance);
        else
            line.alpha = 1.0f;

        if (line.alpha == 1.0f && !line.isUsed)
        {
            if (line.kind == kRecordDialog)
            {
                line.isUsed = 1;
                Dialog_QueueAsset(world->level->dialogQueue, &line.dialog, nullptr, g_session.players[0], "", 1,
                                     nullptr, 0, nullptr, 0, 0, 0, 1);
            }
            else if (line.kind == kRecordSpeed)
            {
                line.isUsed = 1;
                self->wantedScrollSpeed = line.scrollSpeed;
            }
        }
        if (line.y > self->topY)
            over = false;
    }
    if (g_session.hasFirstPlayer)
    {
        const PadState& state = g_controllerPads[g_session.players[0]->padIndex]->padState;
        if (state.samples[state.latestIndex].pressed & 0x8000)
            over = true;
    }
    if (over && !self->isOver)
    {
        self->isOver = 1;
        Cutscene_End(self->cutscene, self->world->cutscenePlayer);
        self->cutscene = nullptr;
        Game_GoToFrontend();
    }
}

// 0x82445408
void EntitySceneControlBanjoXCredits_RenderFrame(Object* object, const RenderFrameMessage*)
{
    auto* const self = static_cast<EntitySceneControlBanjoXCredits*>(object);
    if (self->creditsPart == 0)
    {
        if (self->backdropAlpha > 0.0f)
            EntitySceneControlBanjoXCredits_DrawTribute(self);
    }
    else if (self->creditsPart == 1)
    {
        EntitySceneControlBanjoXCredits_DrawLines(self);
    }
}

// 0x82445438. A black backdrop over the whole display, then the three lines.
void EntitySceneControlBanjoXCredits_DrawTribute(EntitySceneControlBanjoXCredits* self)
{
    SetColourWrite(7);
    D3DDevice* const device = g_device;
    D3DDevice_SetVertexShader(device, g_positionVertexShader);
    D3DDevice_SetPixelShader(device, g_solidConstantPixelShader);
    device->depthEnabled = 0;
    device->depthStencil &= ~2u;
    device->dirtyStates |= 0x20800;
    D3DDevice_SetAlphaBlendEnable(device, 1);
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    D3DDevice_SetBlendOp(device, 0);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    device->pixelConstant0[0] = 0.0f;
    device->pixelConstant0[1] = 0.0f;
    device->pixelConstant0[2] = 0.0f;
    device->pixelConstant0[3] = self->backdropAlpha;
    device->dirtyPixelConstants |= 1ull << 63;
    Render_DrawFullscreenTriangleUnitUV(g_displaySettings.width, g_displaySettings.height, device);

    D3DViewport saved;
    D3DDevice_GetViewport(device, &saved);
    const D3DViewport full = FullViewport();
    D3DDevice_SetViewport(device, &full);
    const float x = Layout_Width() * 0.5f;
    const float height = static_cast<float>(self->displayHeight);
    EntitySceneControlBanjoXCredits_DrawCenteredText(self, self->tributeLines[0], x, height * 0.25f, 3.0f, kWhite,
                                                     self->tributeAlpha);
    EntitySceneControlBanjoXCredits_DrawCenteredText(self, self->tributeLines[1], x, height * 0.5f, 3.0f, kWhite,
                                                     self->tributeAlpha);
    EntitySceneControlBanjoXCredits_DrawCenteredText(self, self->tributeLines[2], x, height * 3.0f * 0.25f, 3.0f, kWhite,
                                                     self->tributeAlpha);
    D3DDevice_SetViewport(device, &saved);
    SetColourWrite(15);
}

namespace
{
// Keeps the lines in the middle when the picture gets another shape.
void FollowLayout(EntitySceneControlBanjoXCredits* self)
{
    const auto width = static_cast<int32_t>(Layout_Width());
    if (width == self->displayWidth)
        return;
    const float moved = static_cast<float>(width - self->displayWidth) * 0.5f;
    self->displayWidth = width;
    for (int32_t i = 0; i < self->lineCount; ++i)
    {
        for (float& x : self->lines[i].textX)
            x += moved;
    }
}
} // namespace

// 0x82445728
void EntitySceneControlBanjoXCredits_DrawLines(EntitySceneControlBanjoXCredits* self)
{
    FollowLayout(self);
    D3DViewport saved;
    D3DDevice_GetViewport(g_device, &saved);
    const D3DViewport full = FullViewport();
    D3DDevice_SetViewport(g_device, &full);
    SetColourWrite(7);
    for (int32_t i = 0; i < self->lineCount; ++i)
    {
        const Line& line = self->lines[i];
        if (line.y <= 0.0f || line.y >= static_cast<float>(self->displayHeight))
            continue;
        for (int32_t text = 0; text < line.textCount; ++text)
        {
            EntitySceneControlBanjoXCredits_DrawCenteredText(self, line.texts[text], line.textX[text], line.y,
                                                             line.scale, line.colour, line.alpha);
        }
    }
    D3DDevice_SetViewport(g_device, &saved);
    SetColourWrite(15);
}

// 0x82445918
void EntitySceneControlBanjoXCredits_DrawCenteredText(EntitySceneControlBanjoXCredits* self, const char16_t* text,
                                                      float x, float y, float scale, uint32_t colour, float alpha)
{
    GameFontRenderer* const renderer = UISystem_Get();
    const uint32_t argb = static_cast<uint32_t>(static_cast<int64_t>(alpha * 255.0f)) << 24 | colour;
    const size_t length = WString_Length(text);
    const float inverseScale = 1.0f / scale;
    float left = inverseScale * x;
    const float top = inverseScale * y;
    float width = 0.0f;
    GameFontChar characters[256];
    for (size_t i = 0; i < length; ++i)
    {
        characters[i] = GameFontChar{text[i], 0x401, argb, left, top};
        XuiCharMetrics metrics;
        GameFontRenderer_GetCharMetrics(renderer, self->font, text[i], &metrics);
        left += metrics.advance;
        width += metrics.advance;
    }
    for (size_t i = 0; i < length; ++i)
        characters[i].x -= width * 0.5f;

    Matrix44 matrix;
    const float toPixels = scale * Layout_PixelsPerUnit();
    D3DXMatrixScaling(&matrix, toPixels, toPixels, 1.0f);
    const D3DRect rect{0, 0, static_cast<int32_t>(Layout_Width()), self->displayHeight};
    GameFontRenderer_DrawCharacters(renderer, self->font, characters, static_cast<uint32_t>(length), &rect,
                              g_app->deviceContext, &matrix);
}

// 0x824446E8
const ObjectClass* EntitySceneControlBanjoXCredits_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlBanjoXCredits_GetSize;
        table.init = EntitySceneControlBanjoXCredits_Init;
        table.destroy = EntitySceneControlBanjoXCredits_Destroy;
        table.handleMessage = EntitySceneControlBanjoXCredits_HandleMessage;
        table.step = EntitySceneControlBanjoXCredits_Step;
        table.renderFrame = EntitySceneControlBanjoXCredits_RenderFrame;
        return table;
    }();
    return &objectClass;
}
