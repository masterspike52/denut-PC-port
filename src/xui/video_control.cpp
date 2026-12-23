#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <iterator>

#include "libraries/xaudio.h"
#include "libraries/xmedia.h"
#include "render/d3dx_shader.h"
#include "video/movie_player.h"
#include "xui/controls.h"
#include "xui/core.h"
#include "xui/render_dc.h"

// XuiVideo, an element that shows a movie: the file it's given, or what a player of the game's plays.

void* g_xuiVideoClass = nullptr;

namespace
{
constexpr uint32_t kGetVolume = 2041; // float, in decibels
constexpr uint32_t kSetVolume = 2042;
constexpr uint32_t kGetMute = 2044;   // int32_t
constexpr uint32_t kSetMute = 2045;
constexpr uint32_t kSetPause = 2053;  // int32_t

constexpr uint32_t kFrameTimer = 0xAABBCCDD;
constexpr uint32_t kDiscardDrawing = 1;
constexpr int32_t kXnVideoEnded = 8;
constexpr float kLowestVolume = -96.0f;
constexpr float kHighestVolume = 6.0f;
constexpr float kOwnVolume = FLT_MAX; // for XuiVideo_ObjectProc_helper_82A66D50

constexpr uint32_t kPlanes = 3; // Y, U and V
constexpr uint32_t kSets = 2;   // one is shown while the other's filled
constexpr uint32_t kFormatL8 = 0x28000002;
constexpr uint32_t kTypeTexture = 3; // D3DRTYPE_TEXTURE
constexpr uint32_t kMostLinesOfBt601 = 576;
constexpr uint32_t kTriangleStrip = 1; // of Common_util_82A534C8

// "SizeMode"; 0 cuts the movie's own size off at the element's.
constexpr uint32_t kSizeElement = 1; // the element gets the movie's size
constexpr uint32_t kSizeCenter = 2;
constexpr uint32_t kSizeStretch = 4;
constexpr uint32_t kSizeAspect = 8;
constexpr uint32_t kSizeAspectCenter = 0x10;

struct XuiVideoData // 104 bytes on the Xbox
{
    void* object = nullptr;       // 0x00
    char16_t* filePath = nullptr; // 0x04, "File"
    uint32_t flags = 0;           // 0x0C, the flags below
    uint32_t sizeMode = 0;        // 0x10, "SizeMode"
    D3DTexture* textures[kPlanes][kSets] = {}; // 0x14
    int32_t texturesMade = 0;   // 0x2C, set once the textures are made
    int32_t needsPlacement = 1; // 0x30, set when shownRect has to be found again
    int32_t shownTextures = -1; // 0x34, the textures shown, or -1 before the first frame
    uint32_t width = 0;         // 0x38, the movie's width
    uint32_t height = 0;        // 0x3C, and height
    void* player = nullptr;     // 0x4C, the player
    float shownRect[4] = {};    // 0x50, the left, top, right and bottom it's shown at
    float volume = -12.0f;      // 0x60, "Volume"
    int32_t isMuted = 0;        // 0x64, whether it's silent
};
constexpr uint32_t kVideoPaused = 1;
constexpr uint32_t kVideoLoops = 2;

// Made with the first movie and kept for good. They're unk_8206B620 and unk_8206B820.
D3DPixelShader* VideoShader(uint32_t height)
{
    static D3DPixelShader* const bt601 = render::MakePixelShader("picture_pixel.MenuMovie601");
    static D3DPixelShader* const bt709 = render::MakePixelShader("picture_pixel.MenuMovie709");
    return height <= kMostLinesOfBt601 ? bt601 : bt709;
}

// 0x82A66348. Lets the player and the textures go.
void XuiVideo_util_82A66348(XuiVideoData* video)
{
    if (video->player)
        XMedia2Player_Release(video->player);
    video->player = nullptr;
    for (auto& plane : video->textures)
    {
        for (D3DTexture*& texture : plane)
        {
            if (texture)
                D3DResource_Release(texture);
            texture = nullptr;
        }
    }
    video->texturesMade = 0;
    std::fill(std::begin(video->shownRect), std::end(video->shownRect), 0.0f);
    video->needsPlacement = 1;
    video->shownTextures = -1;
    video->width = 0;
    video->height = 0;
    XuiKillTimer(video->object, kFrameTimer);
}

// 0x82A667E0
int32_t XuiVideo_shared(XuiVideoData* video)
{
    for (uint32_t plane = 0; plane < kPlanes; ++plane)
    {
        const uint32_t shift = plane ? 1 : 0;
        for (D3DTexture*& texture : video->textures[plane])
        {
            texture = D3DDevice_CreateTexture(video->width >> shift, video->height >> shift, 1, 1, 0, kFormatL8, 0,
                                              kTypeTexture);
            if (texture)
                continue;
            XuiVideo_util_82A66348(video);
            return kXuiErrorMemory;
        }
    }
    if (!VideoShader(video->height))
    {
        XuiVideo_util_82A66348(video);
        return kXuiErrorFail;
    }
    video->texturesMade = 1;
    return 0;
}

// 0x82A668F8. Has the player fill the textures that aren't shown, and asks for the frame after it in time.
int32_t XuiVideo_shared_82A668F8(XuiVideoData* video)
{
    if (!video->texturesMade || !video->player)
        return 0;
    const int32_t next = video->shownTextures == 0 ? 1 : 0;
    XMediaVideoFrame frame{};
    frame.format = 1;
    frame.flags = kMovieNoSync;
    if (video->flags & kVideoLoops)
        frame.flags |= kMovieLoop;
    for (uint32_t plane = 0; plane < kPlanes; ++plane)
    {
        D3DLockedRect locked{};
        D3DTexture_LockRect(video->textures[plane][next], 0, &locked, nullptr, 0);
        frame.planes[plane] = locked.bits;
        frame.planePitches[plane] = static_cast<uint32_t>(locked.pitch);
        frame.planeSizes[plane] = (video->height * frame.planePitches[plane]) >> (plane ? 1 : 0);
    }
    const int32_t result = XuiVideo_shared_helper(video->player, &frame);
    for (auto& plane : video->textures)
        Common_util_8263E888(plane[next], 0);

    if (result < 0)
    {
        XuiVideo_util_82A66348(video);
    }
    else if (result == kMovieEnded)
    {
        XuiKillTimer(video->object, kFrameTimer);
        XuiHtmlPresenter_NotifyParents(video->object, kXnVideoEnded);
    }
    else
    {
        if (!result)
            video->shownTextures = next;
        XuiSetTimer(video->object, kFrameTimer,
                    result ? 0u : static_cast<uint32_t>(std::max(frame.timeUntilDue, 0)));
    }
    return result;
}

void SetPlayer(XuiVideoData* video, void* player)
{
    XMediaVideoDescriptor descriptor{};
    XMedia2Player_Release_82A67BF8(player, &descriptor);
    video->player = player;
    video->width = descriptor.width;
    video->height = descriptor.height;
}

// 0x82A66E90. Opens the file, whose data the player has no use for after that.
int32_t XuiVideo_ObjectProc_helper_82A66E90(XuiVideoData* video, D3DDevice* device)
{
    XuiVideo_util_82A66348(video);
    char16_t* locator = nullptr;
    int32_t result = XuiImage_ComposePath(&locator, video->object, video->filePath);
    if (result < 0)
        return result;
    void* data = nullptr;
    uint32_t size = 0;
    result = XuiResource_Load(locator, &data, &size);
    XuiFree(locator);
    if (result < 0)
        return result;
    void* player = nullptr;
    result = XMedia2CreateXmvPlayerFromMemory(device, data, size, &player);
    XuiFree(data);
    if (result < 0)
        return result;
    SetPlayer(video, player);
    result = XuiVideo_shared(video);
    return result < 0 ? result : XuiVideo_shared_82A668F8(video);
}

// 0x82A66450. Where the movie goes in the element.
void XuiVideo_ObjectProc_helper_82A66450(XuiVideoData* video)
{
    if (!video->width || !video->height)
        return;
    float width = 0.0f;
    float height = 0.0f;
    XuiElementGetBounds(video->object, &width, &height);
    const auto movieWidth = static_cast<float>(video->width);
    const auto movieHeight = static_cast<float>(video->height);
    float x = 0.0f;
    float y = 0.0f;
    float shownWidth = std::min(width, movieWidth);
    float shownHeight = std::min(height, movieHeight);
    if (video->sizeMode & kSizeElement)
    {
        XuiElementSetBounds(video->object, movieWidth, movieHeight);
        shownWidth = movieWidth;
        shownHeight = movieHeight;
    }
    else if (video->sizeMode & kSizeCenter)
    {
        x = (width - movieWidth) * 0.5f;
        y = (height - movieHeight) * 0.5f;
        shownWidth = movieWidth;
        shownHeight = movieHeight;
    }
    else if (video->sizeMode & kSizeStretch)
    {
        shownWidth = width;
        shownHeight = height;
    }
    else if (video->sizeMode & (kSizeAspect | kSizeAspectCenter))
    {
        const bool centered = (video->sizeMode & kSizeAspectCenter) != 0;
        if (movieWidth / movieHeight <= width / height)
        {
            shownWidth = height / movieHeight * movieWidth;
            shownHeight = height;
            if (centered)
                x = (width - shownWidth) * 0.5f;
        }
        else
        {
            shownWidth = width;
            shownHeight = width / movieWidth * movieHeight;
            if (centered)
                y = (height - shownHeight) * 0.5f;
        }
    }
    video->shownRect[0] = x;
    video->shownRect[1] = y;
    video->shownRect[2] = x + shownWidth;
    video->shownRect[3] = y + shownHeight;
}

// 0x82A66C78
float XuiVideo_ObjectProc_helper_82A66C78(void* object)
{
    XuiMessage message{};
    float volume = 0.0f;
    XuiObject_XuiMessage_82A661E0(&message, kGetVolume);
    XuiObject_XuiMessageSetData(&message, &volume, sizeof(volume));
    return XuiSendMessage(XuiGetOuter(object), &message) >= 0 ? volume : 0.0f;
}

// 0x82A66C10
int32_t XuiVideo_ObjectProc_helper_82A66C10(void* object)
{
    XuiMessage message{};
    int32_t mute = 0;
    XuiObject_XuiMessage_82A661E0(&message, kGetMute);
    XuiObject_XuiMessageSetData(&message, &mute, sizeof(mute));
    return XuiSendMessage(XuiGetOuter(object), &message) >= 0 ? mute : 0;
}

// 0x82A66D50. The player's voice stays its own here, so there's no reference to give back.
int32_t XuiVideo_ObjectProc_helper_82A66D50(XuiVideoData* video, float decibels)
{
    if (decibels == kOwnVolume)
        decibels = XuiVideo_ObjectProc_helper_82A66C78(video->object);
    if (decibels < kLowestVolume || decibels > kHighestVolume)
        return kXuiErrorArgument;
    const int32_t mute = XuiVideo_ObjectProc_helper_82A66C10(video->object);
    if (!video->player)
        return 0;
    void* voice = nullptr;
    Class8206C208_vf26(video->player, &voice);
    return voice ? Object_util(voice, mute ? 0.0f : std::pow(10.0f, decibels * 0.05f)) : 0;
}

// 0x82A66AC8
int32_t XuiVideo_shared_82A66AC8(void* object, int32_t pause)
{
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    auto* const video = static_cast<XuiVideoData*>(instance);
    if (!video)
        return kXuiErrorArgument;
    if (pause)
        video->flags |= kVideoPaused;
    else
        video->flags &= ~kVideoPaused;
    if (!video->player)
        return 0;
    if (pause)
    {
        XuiVideo_util(video->player);
    }
    else
    {
        XuiVideo_util_8269BD38(video->player);
        XuiSetTimer(video->object, kFrameTimer, 0);
    }
    return 0;
}

void DrawVideo(XuiVideoData* video, XuiRenderData* data)
{
    void* const dc = data->deviceContext;
    D3DDevice* const device = xui::ContextOf(dc)->device;
    XuiRenderSavedState saved{};
    Common_util_8223F9D8(video->object, data, &saved);
    if (video->needsPlacement)
    {
        XuiVideo_ObjectProc_helper_82A66450(video);
        video->needsPlacement = 0;
    }
    for (uint32_t plane = 0; plane < kPlanes; ++plane)
    {
        D3DDevice_SetTexture(device, plane, video->textures[plane][video->shownTextures], 0x80000000ull >> plane);
        device->fetchConstants[plane][0] = (device->fetchConstants[plane][0] & ~0xFC00u) | 0x4800u; // clamps
        device->dirtyFetchConstants |= 0x80000000ull >> plane;
        D3DDevice_SetSamplerMinFilter(device, plane, 1);
        D3DDevice_SetSamplerMagFilter(device, plane, 1);
    }
    D3DDevice_SetPixelShader(device, VideoShader(video->height));
    float colour[4];
    xui::ColourOf(static_cast<uint32_t>(data->colour), colour);
    D3DDevice_SetPixelShaderConstantF(device, 0, colour, 1, 0);

    const float center = Common_util_82A53530(dc);
    const float left = video->shownRect[0] - center;
    const float top = video->shownRect[1] - center;
    const float right = video->shownRect[2] - center;
    const float bottom = video->shownRect[3] - center;
    const XuiTexturedVertex vertices[] = {
        {left, bottom, 0.0f, 1.0f}, {left, top, 0.0f, 0.0f}, {right, bottom, 1.0f, 1.0f}, {right, top, 1.0f, 0.0f}};
    Common_util_82A534C8(dc, kTriangleStrip, 2, vertices, static_cast<uint32_t>(std::size(vertices)));
    // The Xbox leaves the U and V planes selected; here they'd be filled and released while they are.
    for (uint32_t plane = 0; plane < kPlanes; ++plane)
        D3DDevice_SetTexture(device, plane, nullptr, 0x80000000ull >> plane);
    XuiElement_util_82A52FA0(dc);
    XuiImagePresenter_Forward8222AFF8(video->object, data, &saved);
}

int32_t OnRender(XuiVideoData* video, XuiRenderData* data)
{
    if (!data->deviceContext)
        return kXuiErrorArgument;
    int32_t result = 0;
    if (!video->texturesMade)
    {
        if (video->filePath)
        {
            result = XuiVideo_ObjectProc_helper_82A66E90(video, xui::ContextOf(data->deviceContext)->device);
            XuiVideo_ObjectProc_helper_82A66D50(video, kOwnVolume);
        }
        else if (video->player)
        {
            result = XuiVideo_shared(video);
            if (result >= 0)
                result = XuiVideo_shared_82A668F8(video);
        }
        else
        {
            result = kXuiErrorFail;
        }
    }
    if (video->shownTextures == -1)
        return result;
    if (!result)
        DrawVideo(video, data);
    return 0;
}

// 0x82A67378
int32_t XuiVideo_ObjectProc(void*, XuiMessage* message, void* instance)
{
    auto* const video = static_cast<XuiVideoData*>(instance);
    void* const data = message->payload;
    switch (message->id)
    {
    case kXmRender:
        message->isHandled = 1;
        return OnRender(video, static_cast<XuiRenderData*>(data));
    case kXmDestroy:
        XuiVideo_util_82A66348(video);
        return 0;
    case kXmSize:
        message->isHandled = 1;
        video->needsPlacement = 1;
        return 0;
    case kXmTimer:
        if (*static_cast<const uint32_t*>(data) == kFrameTimer)
        {
            message->isHandled = 1;
            XuiVideo_shared_82A668F8(video);
        }
        return 0;
    case kXmDiscardResources:
        if (*static_cast<const uint32_t*>(data) & kDiscardDrawing)
            XuiVideo_util_82A66348(video);
        return 0;
    case kGetVolume:
        message->isHandled = 1;
        *static_cast<float*>(data) = video->volume;
        return 0;
    case kSetVolume:
    {
        message->isHandled = 1;
        const float volume = *static_cast<const float*>(data);
        if (!(volume >= kLowestVolume && volume <= kHighestVolume))
            return kXuiErrorArgument;
        video->volume = volume;
        XuiVideo_ObjectProc_helper_82A66D50(video, volume);
        return 0;
    }
    case kGetMute:
        message->isHandled = 1;
        *static_cast<int32_t*>(data) = video->isMuted;
        return 0;
    case kSetMute:
        message->isHandled = 1;
        video->isMuted = *static_cast<const int32_t*>(data);
        return std::min(XuiVideo_ObjectProc_helper_82A66D50(video, kOwnVolume), 0);
    case kSetPause:
        XuiVideo_shared_82A66AC8(video->object, *static_cast<const int32_t*>(data));
        return 0;
    default:
        return 0;
    }
}

// 0x82A67058
int32_t XuiVideo_DestroyInstance(void* instance)
{
    if (auto* const video = static_cast<XuiVideoData*>(instance))
    {
        XuiVideo_util_82A66348(video);
        XuiFree(video->filePath);
    }
    return XuiInstance_Delete<XuiVideoData>(instance);
}

XuiVideoData* VideoOf(void* object)
{
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<XuiVideoData*>(instance);
}

// 0x82A666F8
int32_t XuiVideo_SetFile(uint32_t, void* object, const XUIElementPropVal* value)
{
    XuiVideoData* const video = VideoOf(object);
    if (!video || value->type != kXuiValueString)
        return kXuiErrorArgument;
    XuiVideo_util_82A66348(video);
    return std::min(XuiSetStringProp(&video->filePath, value), 0);
}

// 0x82A66770
int32_t XuiVideo_SetSizeMode(uint32_t, void* object, const XUIElementPropVal* value)
{
    XuiVideoData* const video = VideoOf(object);
    if (!video || value->type != kXuiValueUnsigned)
        return kXuiErrorArgument;
    video->needsPlacement = 1;
    video->sizeMode = XuiValue_Number(value);
    return 0;
}

// 0x82A66E68
int32_t XuiVideo_SetPause(uint32_t, void* object, const XUIElementPropVal* value)
{
    return value->type == kXuiValueBool
               ? XuiVideo_shared_82A66AC8(object, static_cast<int32_t>(XuiValue_Number(value)))
               : kXuiErrorArgument;
}

// 0x82A662E8
int32_t XuiVideo_SetVolume(uint32_t, void* object, const XUIElementPropVal* value)
{
    if (value->type != kXuiValueFloat)
        return kXuiErrorArgument;
    XuiMessage message{};
    float volume = XuiValue_Float(value);
    XuiObject_XuiMessage_82A661E0(&message, kSetVolume);
    XuiObject_XuiMessageSetData(&message, &volume, sizeof(volume));
    return XuiSendMessage(XuiGetOuter(object), &message);
}
} // namespace

// 0x82A66B70. The game gives a null player when it has no movie; the Xbox would crash on it.
int32_t CommonSharedVideo_vf4_helper(void* element, void* player)
{
    XuiVideoData* const video = VideoOf(element);
    if (!video || !player)
        return kXuiErrorArgument;
    XuiVideo_util_82A66348(video);
    XuiFree(video->filePath);
    video->filePath = nullptr;
    CommonSharedVideo_vf4_helper_82A67AD0(player);
    SetPlayer(video, player);
    return 0;
}

// 0x82A67AC8, which jumps to 0x82A67A20
int32_t j_XuiVideo_Register()
{
    using Data = XuiVideoData;
    static const XuiPropDef kProperties[] = {
        XuiMakeProp(u"File", kXuiValueString, offsetof(Data, filePath), XuiDefault_EmptyString(), 0x10, XuiVideo_SetFile),
        XuiMakeProp(u"SizeMode", kXuiValueUnsigned, offsetof(Data, sizeMode), XuiDefault_Unsigned(0), 0,
                    XuiVideo_SetSizeMode),
        XuiMakeBoolProp(u"Pause", offsetof(Data, flags), kVideoPaused, XuiDefault_False(), XuiVideo_SetPause),
        XuiMakeBoolProp(u"Loop", offsetof(Data, flags), kVideoLoops, XuiDefault_False(), nullptr, 8),
        XuiMakeProp(u"Volume", kXuiValueFloat, offsetof(Data, volume), XuiDefault_Float(-12.0f), 0,
                    XuiVideo_SetVolume),
    };
    return XuiClass_Register(u"XuiVideo", u"XuiElement", XuiVideo_ObjectProc, XuiInstance_Create<Data>,
                             XuiVideo_DestroyInstance, kProperties, static_cast<uint32_t>(std::size(kProperties)),
                             &g_xuiVideoClass);
}

// 0x82A67048
int32_t XuiVideo_Unregister()
{
    return XuiClass_Unregister(u"XuiVideo", &g_xuiVideoClass);
}
