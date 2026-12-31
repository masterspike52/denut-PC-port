#include <iterator>

#include "xui/controls.h"
#include "xui/core.h"
#include "xui/object.h"

// XuiSound and the effects. No .xur file of the game has any: they keep their properties, but don't play or draw.

void* g_xuiSoundClass = nullptr;  // 0x82DA8F98
void* g_xuiEffectClass = nullptr; // 0x82DA8FD8

namespace
{
void* g_xuiTextureEffectClass = nullptr;    // 0x82DA8FDC, XuiTextureEffect
void* g_xuiGrayscaleEffectClass = nullptr;  // 0x82DA8FE0, XuiGrayscaleEffect
void* g_xuiRecolorEffectClass = nullptr;    // 0x82DA8FE4, XuiRecolorEffect
void* g_xuiBrightPassEffectClass = nullptr; // 0x82DA8FE8, XuiBrightPassEffect
void* g_xuiEdgeEffectClass = nullptr;       // 0x82DA8FEC, XuiEdgeEffect
void* g_xuiHVBlurEffectClass = nullptr;     // 0x82DA8FF0, XuiHVBlurEffect
void* g_xuiHBlurEffectClass = nullptr;      // 0x82DA8FF4, XuiHBlurEffect
void* g_xuiVBlurEffectClass = nullptr;      // 0x82DA3498, XuiVBlurEffect

constexpr uint32_t kGetVolume = 2041; // float, a sound's volume
constexpr uint32_t kSetVolume = 2042; // float, changes it

struct XuiSoundData // 16 bytes on the Xbox
{
    void* object = nullptr; // 0x00
    uint32_t state = 2;     // 0x04, "State", 2 stopped
    uint32_t flags = 0;     // 0x08, 4 "Loop" and 8 "Finish"
    float volume = -12.0f;  // 0x0C, "Volume" in decibels
};

// 0x82A46698
int32_t XuiSound_ProcessMessage(void*, XuiMessage* message, void* instance)
{
    auto* const sound = static_cast<XuiSoundData*>(instance);
    switch (message->id)
    {
    case kXmParentChanged:
    case kXmInit:
        message->isHandled = 1;
        return kXuiOk;
    case kGetVolume:
        message->isHandled = 1;
        *static_cast<float*>(message->payload) = sound->volume;
        return kXuiOk;
    case kSetVolume:
    {
        const float volume = *static_cast<const float*>(message->payload);
        message->isHandled = 1;
        if (volume < -96.0f || volume > 6.0f)
            return kXuiErrorArgument;
        sound->volume = volume;
        return kXuiOk;
    }
    default:
        return kXuiOk;
    }
}

// 0x82A1D948
int32_t XuiSound_SetVolume(uint32_t, void* object, const XUIElementPropVal* value)
{
    if (value->type != kXuiValueFloat)
        return kXuiErrorArgument;
    XuiMessage message{};
    float volume = 0.0f;
    XuiMessage_Init(&message, kSetVolume);
    XuiObject_XuiMessageSetData(&message, &volume, sizeof(volume));
    volume = XuiValue_Float(value);
    return XuiSendMessage(XuiGetOuter(object), &message);
}

struct XuiEffectData // 12 bytes on the Xbox
{
    void* object = nullptr; // 0x00
    char16_t* id = nullptr; // 0x04, "Id"

    XuiEffectData() = default;
    XuiEffectData(const XuiEffectData&) = delete;
    XuiEffectData& operator=(const XuiEffectData&) = delete;
    ~XuiEffectData() { XuiFree(id); }
};

// 0x82A36358. An effect is as big as its element.
int32_t XuiEffect_ProcessMessage(void*, XuiMessage* message, void* instance)
{
    const auto* const effect = static_cast<const XuiEffectData*>(instance);
    if (message->id == kXmSetShowState)
    {
        message->isHandled = 1;
        return kXuiOk;
    }
    if (message->id != kXmGetBounds)
        return kXuiOk;
    void* parent = nullptr;
    if (XuiElementGetParent(effect->object, &parent) < 0)
        return kXuiOk;
    message->isHandled = 1;
    auto* const bounds = static_cast<float*>(message->payload);
    return XuiElementGetBounds(parent, &bounds[0], &bounds[1]);
}

// 0x82A17670. The element part's id is the same.
int32_t XuiEffect_SetId(uint32_t, void* object, const XUIElementPropVal* value)
{
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    if (!instance)
        return kXuiErrorArgument;
    const int32_t result = XuiSetStringProp(&static_cast<XuiEffectData*>(instance)->id, value);
    if (result < 0)
        return result;
    XuiElementData* const element = XuiElement_FromHandle(object);
    return element ? XuiSetStringProp(&element->id, value) : kXuiOk;
}

struct XuiTextureEffectData
{
    void* object = nullptr; // 0x00
    char16_t* fileName = nullptr;
    float translation[3] = {};
    float scale[3] = {1.0f, 1.0f, 1.0f};
    float rotation = 0.0f;
    float colorFactor[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    uint32_t sourceBlend = 4;
    uint32_t destinationBlend = 5;
    uint32_t wrapX = 2;
    uint32_t wrapY = 2;
    uint32_t brushFlags = 0;

    XuiTextureEffectData() = default;
    XuiTextureEffectData(const XuiTextureEffectData&) = delete;
    XuiTextureEffectData& operator=(const XuiTextureEffectData&) = delete;
    ~XuiTextureEffectData() { XuiFree(fileName); }
};

struct XuiFilterEffectData // of the ones that only have numbers
{
    void* object = nullptr; // 0x00
    float colorFactor[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float threshold = 0.75f;
    float amount = 1.0f; // "GrayAmount" and "Brightness"
    float blurAmount = 0.0f;
};

int32_t NoMessages(void*, XuiMessage*, void*)
{
    return kXuiOk;
}

int32_t RegisterFilter(const char16_t* name, const XuiPropDef* properties, uint32_t count, void** objectClass)
{
    return XuiClass_Register(name, u"XuiEffect", NoMessages, XuiInstance_Create<XuiFilterEffectData>,
                             XuiInstance_Delete<XuiFilterEffectData>, properties, count, objectClass);
}
} // namespace

// 0x82A20210
int32_t XuiSound_Register()
{
    static const XuiPropDef properties[] = {
        XuiMakeProp(u"State", kXuiValueUnsigned, offsetof(XuiSoundData, state), XuiDefault_Unsigned(2)),
        XuiMakeBoolProp(u"Loop", offsetof(XuiSoundData, flags), 4, XuiDefault_False(), nullptr, 8),
        XuiMakeBoolProp(u"Finish", offsetof(XuiSoundData, flags), 8, XuiDefault_False(), nullptr, 8),
        XuiMakeProp(u"Volume", kXuiValueFloat, offsetof(XuiSoundData, volume), XuiDefault_Float(-12.0f), 0,
                    XuiSound_SetVolume),
    };
    return XuiClass_Register(u"XuiSound", u"XuiElement", XuiSound_ProcessMessage, XuiInstance_Create<XuiSoundData>,
                             XuiInstance_Delete<XuiSoundData>, properties, static_cast<uint32_t>(std::size(properties)),
                             &g_xuiSoundClass);
}

int32_t XuiEffects_Register()
{
    static const XuiPropDef effect[] = {
        XuiMakeProp(u"Id", kXuiValueString, offsetof(XuiEffectData, id), XuiDefault_EmptyString(), 0,
                    XuiEffect_SetId),
    };
    static const XuiPropDef texture[] = {
        XuiMakeProp(u"TextureFileName", kXuiValueString, offsetof(XuiTextureEffectData, fileName),
                    XuiDefault_EmptyString(), 8),
        XuiMakeProp(u"Translation", kXuiValueVector, offsetof(XuiTextureEffectData, translation),
                    XuiDefault_Vector(0.0f, 0.0f, 0.0f)),
        XuiMakeProp(u"Scale", kXuiValueVector, offsetof(XuiTextureEffectData, scale),
                    XuiDefault_Vector(1.0f, 1.0f, 1.0f)),
        XuiMakeProp(u"Rotation", kXuiValueFloat, offsetof(XuiTextureEffectData, rotation), XuiDefault_Float(0.0f)),
        XuiMakeProp(u"ColorFactor", kXuiValueQuaternion, offsetof(XuiTextureEffectData, colorFactor),
                    XuiDefault_Quaternion(1.0f, 1.0f, 1.0f, 1.0f)),
        XuiMakeProp(u"SrcBlendFactor", kXuiValueUnsigned, offsetof(XuiTextureEffectData, sourceBlend),
                    XuiDefault_Unsigned(4), 8),
        XuiMakeProp(u"DstBlendFactor", kXuiValueUnsigned, offsetof(XuiTextureEffectData, destinationBlend),
                    XuiDefault_Unsigned(5), 8),
        XuiMakeProp(u"WrapX", kXuiValueUnsigned, offsetof(XuiTextureEffectData, wrapX), XuiDefault_Unsigned(2)),
        XuiMakeProp(u"WrapY", kXuiValueUnsigned, offsetof(XuiTextureEffectData, wrapY), XuiDefault_Unsigned(2)),
        XuiMakeProp(u"BrushFlags", kXuiValueUnsigned, offsetof(XuiTextureEffectData, brushFlags),
                    XuiDefault_Unsigned(0)),
    };
    static const XuiPropDef grayscale[] = {
        XuiMakeProp(u"GrayAmount", kXuiValueFloat, offsetof(XuiFilterEffectData, amount), XuiDefault_Float(1.0f)),
    };
    static const XuiPropDef recolor[] = {
        XuiMakeProp(u"ColorFactor", kXuiValueQuaternion, offsetof(XuiFilterEffectData, colorFactor),
                    XuiDefault_Quaternion(1.0f, 1.0f, 1.0f, 1.0f)),
    };
    static const XuiPropDef brightPass[] = {
        XuiMakeProp(u"Threshold", kXuiValueFloat, offsetof(XuiFilterEffectData, threshold), XuiDefault_Float(0.75f)),
    };
    static const XuiPropDef blur[] = {
        XuiMakeProp(u"Brightness", kXuiValueFloat, offsetof(XuiFilterEffectData, amount), XuiDefault_Float(1.0f)),
        XuiMakeProp(u"BlurAmount", kXuiValueFloat, offsetof(XuiFilterEffectData, blurAmount), XuiDefault_Float(0.0f)),
    };
    int32_t result = XuiClass_Register(u"XuiEffect", u"XuiElement", XuiEffect_ProcessMessage,
                                       XuiInstance_Create<XuiEffectData>, XuiInstance_Delete<XuiEffectData>, effect,
                                       static_cast<uint32_t>(std::size(effect)), &g_xuiEffectClass);
    if (result >= 0)
        result = XuiClass_Register(u"XuiTextureEffect", u"XuiEffect", NoMessages,
                                   XuiInstance_Create<XuiTextureEffectData>, XuiInstance_Delete<XuiTextureEffectData>,
                                   texture, static_cast<uint32_t>(std::size(texture)), &g_xuiTextureEffectClass);
    if (result >= 0)
        result = RegisterFilter(u"XuiGrayscaleEffect", grayscale, 1, &g_xuiGrayscaleEffectClass);
    if (result >= 0)
        result = RegisterFilter(u"XuiRecolorEffect", recolor, 1, &g_xuiRecolorEffectClass);
    if (result >= 0)
        result = RegisterFilter(u"XuiBrightPassEffect", brightPass, 1, &g_xuiBrightPassEffectClass);
    if (result >= 0)
        result = RegisterFilter(u"XuiEdgeEffect", nullptr, 0, &g_xuiEdgeEffectClass);
    if (result >= 0)
        result = RegisterFilter(u"XuiHVBlurEffect", blur, 2, &g_xuiHVBlurEffectClass);
    if (result >= 0)
        result = RegisterFilter(u"XuiHBlurEffect", blur, 2, &g_xuiHBlurEffectClass);
    if (result >= 0)
        result = RegisterFilter(u"XuiVBlurEffect", blur, 2, &g_xuiVBlurEffectClass);
    return result;
}

void XuiEffects_Unregister()
{
    XuiClass_Unregister(u"XuiVBlurEffect", &g_xuiVBlurEffectClass);
    XuiClass_Unregister(u"XuiHBlurEffect", &g_xuiHBlurEffectClass);
    XuiClass_Unregister(u"XuiHVBlurEffect", &g_xuiHVBlurEffectClass);
    XuiClass_Unregister(u"XuiEdgeEffect", &g_xuiEdgeEffectClass);
    XuiClass_Unregister(u"XuiBrightPassEffect", &g_xuiBrightPassEffectClass);
    XuiClass_Unregister(u"XuiRecolorEffect", &g_xuiRecolorEffectClass);
    XuiClass_Unregister(u"XuiGrayscaleEffect", &g_xuiGrayscaleEffectClass);
    XuiClass_Unregister(u"XuiTextureEffect", &g_xuiTextureEffectClass);
    XuiClass_Unregister(u"XuiEffect", &g_xuiEffectClass);
}
