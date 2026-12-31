#include <cmath>
#include <cstddef>
#include <cstring>
#include <iterator>

#include "core/asset_id.h"
#include "core/frame_timer.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/math.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/app.h"
#include "game/asset_handlers.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/entity_math.h"
#include "game/hud_indicators.h"
#include "game/named_assets.h"
#include "game/ui.h"
#include "game/ui_controls.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "libraries/xui.h"

namespace
{
constexpr float kPi = 3.1415927f;
constexpr float kTwoPi = 6.2831855f;
constexpr uint32_t kDialFormat = 0x18280186;
constexpr uint32_t kMessagePropertiesSet = 19;
constexpr uint32_t kMessageGetImage = 2017;
constexpr uint32_t kMessageUpdate = 0x08000001;
constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);

enum DialState : int32_t
{
    kDialNormal,
    kDialLow,
    kDialEmpty,
};

// A dial type of the "statusdials" asset, 64 bytes.
struct StatusDialType
{
    char name[0x10];       // 0x00, its name
    float thresholds[6];   // 0x10, its thresholds
    AssetId dialTexture;   // 0x28, the dial's texture
    AssetId needleTexture; // 0x2C, the needle's
    int32_t easesNeedle;   // 0x30, set for a needle that eases
    int32_t hasLowLevel;   // 0x34, set when it has a low level
    float lowLevel;        // 0x38, that in percent
    int32_t showsEmpty;    // 0x3C, set when it shows being empty
};
static_assert(sizeof(StatusDialType) == 64);

int32_t s_statusDialTypesLoaded;         // 0x82E19ABC, set while the types are loaded
int32_t s_statusDialCount;               // 0x82E19AC0, how many dials there are
const StatusDialType* s_statusDialTypes; // 0x82E19AC4, the types

// off_82D90C2C: the visual's named frames, a start, loop or end and done for each state.
const char16_t* const kFrameNames[kStatusDialFrameCount] = {
    u"DoNothing",    u"NormalStart", u"NormalEnd", u"LowLevelStart", u"LowLevelLoop",
    u"LowLevelDone", u"EmptyStart",  u"EmptyEnd",  u"EmptyDone"};

// Takes the next place for what XUI knows a texture by; the Xbox doesn't check for more than it has room for.
void** NextHandle(StatusDial* dial)
{
    return &dial->textureHandles[dial->textureHandleCount++];
}

const StatusDialType* FindType(const char* name)
{
    const uint32_t count = Asset_GetSize(const_cast<StatusDialType*>(s_statusDialTypes)) / sizeof(StatusDialType);
    for (uint32_t i = 0; i < count; ++i)
    {
        if (std::strcmp(s_statusDialTypes[i].name, name) == 0)
            return &s_statusDialTypes[i];
    }
    return nullptr;
}
} // namespace

void* StatusDial::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void StatusDial::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x823B46D8. The first dial loads the types.
StatusDial::StatusDial()
{
    if (!s_statusDialTypesLoaded)
    {
        s_statusDialTypesLoaded = 1;
        AssetId id;
        NamedAssets_Find("statusdials", &id);
        s_statusDialTypes = static_cast<const StatusDialType*>(Asset_Get(&id, 0));
    }
    ++s_statusDialCount;
}

// 0x823B47D8 is the deleting form: this, then operator delete's Mem_Free.
// 0x823B4828
StatusDial::~StatusDial()
{
    for (int32_t i = 0; i < textureHandleCount; ++i)
        XuiTextureCache_Release(textureHandles[i], 1);
    if (dialTexture)
        Asset_Release(dialTexture);
    if (needleTexture)
        Asset_Release(needleTexture);
    if (--s_statusDialCount == 0)
    {
        s_statusDialTypesLoaded = 0;
        Asset_Release(const_cast<StatusDialType*>(s_statusDialTypes));
    }
    if (compositeTexture)
        Resource_UnbindAndRelease(&compositeTexture);
    if (compositeSurface)
        D3DResource_Release(compositeSurface);
}

// The vtable holds UIScene's ObjectProc, which hands the message to HandleMessage.
int32_t StatusDial::ObjectProc(XuiMessage* message)
{
    return HandleMessage(message);
}

// 0x823B4670. The visual's first image is the drawn dial, any other its needle.
int32_t StatusDial::HandleMessage(XuiMessage* message)
{
    switch (message->id)
    {
    case kMessagePropertiesSet:
        return 0;
    case kMessageUpdate:
        return StatusDial_UpdateNeedle(this);
    case kMessageGetImage:
    {
        auto* const data = static_cast<XuiImageData*>(message->payload);
        if (data->imageIndex)
            data->path = needleTexture ? needleTextureName : nullptr;
        else
            data->path = compositeTextureName;
        message->isHandled = 1;
        return 0;
    }
    default:
        return 0;
    }
}

// 0x823B4900
int32_t StatusDial_PlayTimeline(StatusDial* dial, int32_t start, int32_t end, int32_t loop)
{
    if (!dial->framesFound)
        return 0;
    void* visual = nullptr;
    XuiControlGetVisual(dial->object, &visual);
    XuiElementPlayTimeline(visual, dial->frames[start], dial->frames[start], dial->frames[end], loop, 0);
    return 1;
}

// 0x823B4978. The drawn dial's texture and surface are made once, the size of the first type's texture.
int32_t StatusDial_SetDialType(uint32_t, void* object, const XUIElementPropVal* value)
{
    StatusDial* const dial = StatusDial_FromHandle(object);
    const auto* const name = static_cast<const char16_t*>(value->pointer);
    WString_ToAscii(dial->typeName, name, sizeof(dial->typeName));
    const StatusDialType* const type = FindType(dial->typeName);
    if (!type)
        return 0;

    dial->dialTexture = static_cast<TextureAsset*>(Asset_Get(&type->dialTexture, 0));
    if (!dial->compositeTexture)
    {
        const auto* const texture = reinterpret_cast<const TextureRecord*>(dial->dialTexture);
        dial->width = static_cast<float>(TextureRecord_GetWidth(texture));
        dial->height = static_cast<float>(TextureRecord_GetHeight(texture));
        dial->diagonal = std::sqrt(dial->width * dial->width + dial->height * dial->height);
        const auto width = static_cast<uint32_t>(dial->width);
        const auto height = static_cast<uint32_t>(dial->height);
        dial->compositeTexture = D3DDevice_CreateTexture(width, height, 1, 1, 0, kDialFormat, 0, 3);
        WString_Printf(dial->compositeTextureName, std::size(dial->compositeTextureName), u"tex://%scompositetexture%08x", name,
                       static_cast<uint32_t>(reinterpret_cast<uintptr_t>(dial)));
        XuiTextureInfo info{};
        info.width = width;
        info.height = height;
        info.depth = 24;
        info.levelCount = 1;
        info.format = kDialFormat;
        info.resourceType = 3;
        XuiTextureCache_Add(dial->compositeTextureName, dial->compositeTexture, &info, NextHandle(dial));
        const D3DSurfaceParameters parameters{};
        dial->compositeSurface = D3DDevice_CreateSurface(width, height, kDialFormat, 0, &parameters);
    }

    dial->needleTexture = static_cast<TextureAsset*>(Asset_Get(&type->needleTexture, 0));
    dial->easesNeedle = type->easesNeedle;
    dial->hasLowLevel = type->hasLowLevel != 0;
    dial->lowLevel = (type->hasLowLevel ? type->lowLevel : 0.0f) * 0.01f;
    dial->showsEmpty = type->showsEmpty;
    WString_Printf(dial->needleTextureName, std::size(dial->needleTextureName), u"tex://%sneedletexture", name);
    if (dial->needleTexture)
        StatusDial_RegisterNeedleTexture(dial, dial->needleTexture, dial->needleTextureName);
    dial->thresholdCount = static_cast<int32_t>(std::size(dial->thresholds));
    for (int32_t i = 0; i < dial->thresholdCount; ++i)
        dial->thresholds[i] = type->thresholds[i];
    StatusDial_SetBandForValue(dial, 0.0f, false);
    return 0;
}

// 0x823B4C98
void StatusDial_RegisterNeedleTexture(StatusDial* dial, const TextureAsset* texture, const char16_t* name)
{
    const auto* const record = reinterpret_cast<const TextureRecord*>(texture);
    XuiTextureInfo info{};
    info.width = TextureRecord_GetWidth(record);
    info.height = TextureRecord_GetHeight(record);
    info.depth = 24;
    info.levelCount = 1;
    info.resourceType = 3;
    uint32_t format = 0;
    TextureRecord_GetFormat(record, &format);
    info.format = format;
    const auto frames = static_cast<uint8_t>(TextureAsset_GetFrameCount(texture));
    D3DTexture* d3dTexture = nullptr;
    if (frames == 1)
    {
        void** const handle = NextHandle(dial);
        TextureResource_D3DTexture(texture, &d3dTexture);
        XuiTextureCache_Add(name, d3dTexture, &info, handle);
        return;
    }
    for (int32_t i = 0; i < frames; ++i)
    {
        char16_t numbered[256];
        WString_Printf(numbered, std::size(numbered), u"%s%d", name, i);
        void** const handle = NextHandle(dial);
        TextureResource_D3DTexture(texture, &d3dTexture);
        XuiTextureCache_Add(numbered, d3dTexture + i, &info, handle);
    }
}

// 0x821DF1A8. An eased needle covers a twentieth of the way each sixtieth of a second.
int32_t StatusDial_UpdateNeedle(StatusDial* dial)
{
    constexpr float kEmptyLevel = 0.01f; // flt_821051C0
    void* visual = nullptr;
    XuiControlGetVisual(dial->object, &visual);
    if (!dial->framesFound)
    {
        dial->framesFound = 1;
        void* frames = nullptr;
        XuiControlGetVisual(dial->object, &frames);
        for (int i = 0; i < kStatusDialFrameCount; ++i)
        {
            if (XuiElementFindNamedFrame(frames, kFrameNames[i], &dial->frames[i]) < 0)
            {
                dial->framesFound = 0;
                break;
            }
        }
    }
    void* needle = nullptr;
    XuiElementGetChildById(visual, u"Needle", &needle);

    const float target = dial->targetNeedle;
    if (dial->easesNeedle)
        dial->needle += (1.0f - Math_PowFast(0.95f, g_frameTime * 60.0f)) * (target - dial->needle);
    else
        dial->needle = target;
    const float value = dial->needle;
    if (value >= target * 0.999f || value < dial->previousNeedle)
        dial->pulses = 0;
    dial->previousNeedle = value;

    if (dial->showsEmpty && value < kEmptyLevel)
        dial->state = kDialEmpty;
    else
        dial->state = dial->hasLowLevel && value < dial->lowLevel ? kDialLow : kDialNormal;
    if (dial->state != dial->shownState && dial->framesFound)
    {
        switch (dial->state)
        {
        case kDialNormal:
            StatusDial_PlayTimeline(dial, 1, 2, 0);
            break;
        case kDialLow:
            StatusDial_PlayTimeline(dial, 3, 4, 1);
            break;
        case kDialEmpty:
            StatusDial_PlayTimeline(dial, 6, 7, 0);
            break;
        default:
            break;
        }
        dial->shownState = dial->state;
    }

    Vec4 rotation;
    Quat_FromPitchYawRoll(&rotation, 0.0f, 0.0f, dial->needle * kTwoPi - kPi);
    XuiElement_SetRotationFromHandle(needle, &rotation);
    if (const GameWorld* const world = g_uiWorld)
        dial->shownTime += world->clock.stopTime <= 0.0f ? world->clock.timeScale * g_frameTime : 0.0f;
    StatusDial_ComposeTexture(dial);
    return 0;
}

// 0x823AF2E0
int32_t XuiClass_StatusDial_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const dial = new StatusDial();
    if (!dial)
        return kEOutOfMemory;
    dial->object = object;
    *instance = dial;
    return 0;
}

// 0x823AF1D0
int32_t XuiClass_StatusDial_c_RegisterClass()
{
    static const XuiPropDef kProperties[] = {
        {0, 0, static_cast<uint32_t>(offsetof(StatusDial, dialType)), 0, u"DialType", kXuiPropString, nullptr, 0,
         [](uint32_t, void*, XUIElementPropVal*) -> int32_t { return 0; }, StatusDial_SetDialType, 0}};
    XuiClassInfo info{};
    info.name = u"XuiClass_StatusDial_c";
    info.baseName = u"XuiControl";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = XuiClass_StatusDial_c_CreateInstance;
    info.destroy = XuiCppControl_DestroyInstance;
    info.properties = kProperties;
    info.propertyCount = static_cast<uint32_t>(std::size(kProperties));
    void* handle = nullptr;
    const int32_t result = XuiRegisterClass(&info, &handle);
    return result < 0 ? result : 0;
}
