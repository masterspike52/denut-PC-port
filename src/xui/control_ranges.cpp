#include <algorithm>
#include <charconv>
#include <iterator>

#include "xui/controls.h"

// The controls that show a value in a range as a frame of their visual's timeline: progress bars and sliders.

void* g_xuiSliderClass = nullptr;      // 0x82DAA850
void* g_xuiProgressBarClass = nullptr; // 0x82DAA854

namespace
{
constexpr uint32_t kSliderTimer = 0xAABBCCDD;
constexpr uint32_t kVertical = 1;
constexpr uint32_t kRepeats = 2;     // while the slider's timer runs
constexpr size_t kNumberLength = 12;
constexpr int32_t kValueAssociation = 1;
constexpr int32_t kScrollEndScrolling = 2;

struct XuiProgressBarData // 44 bytes on the Xbox
{
    void* object = nullptr;   // 0x00
    void* body = nullptr;     // 0x04, "ProgressBody"
    int32_t rangeMin = 0;     // 0x08, "RangeMin"
    int32_t rangeMax = 100;   // 0x0C, "RangeMax"
    int32_t currentValue = 0; // 0x10, "Value"
    char16_t valueText[kNumberLength] = u"0"; // 0x14, the value as text
};

struct XuiSliderData // 76 bytes on the Xbox
{
    void* object = nullptr;     // 0x00
    void* body = nullptr;       // 0x04, "SliderBody"
    void* scrollMin = nullptr;  // 0x08, "ScrollMin"
    void* scrollMax = nullptr;  // 0x0C, "ScrollMax"
    int32_t rangeMin = 0;       // 0x10, "RangeMin"
    int32_t rangeMax = 100;     // 0x14, "RangeMax"
    int32_t currentValue = 0;   // 0x18, "Value"
    int32_t step = 1;           // 0x1C, "Step"
    int32_t accelIncrement = 0; // 0x20, "AccelInc"
    uint32_t accelTime = 0;     // 0x24, "AccelTime"
    int32_t currentStep = 0;    // 0x28, the step now
    int32_t direction = 0;      // 0x2C, its direction, 1 or -1
    char16_t valueText[kNumberLength] = u"0"; // 0x30, the value as text
    uint32_t flags = 0;    // 0x48, kVertical and kRepeats
};

void FormatNumber(char16_t (&text)[kNumberLength], int32_t number)
{
    char digits[kNumberLength] = {};
    const auto end = std::to_chars(digits, digits + kNumberLength - 1, number).ptr;
    std::copy(digits, end, text);
    text[end - digits] = 0;
}

// The frame of the value between the range's two, or the last one of an empty range.
int32_t FrameOf(int32_t value, int32_t least, int32_t most, int32_t start, int32_t end)
{
    if (least == most)
        return end;
    return start + static_cast<int32_t>(static_cast<int64_t>(value - least) * (end - start) / (most - least));
}

// 0x82A2E3F8. Has the element and all below it scale their children with their size.
void XuiElement_EnableChildScaling(void* element)
{
    XuiElementData* const data = XuiElement_FromHandle(element);
    if (!data)
        return;
    data->flags |= kElementScalesChildren;
    void* child = nullptr;
    XuiElementGetFirstChild(element, &child);
    while (child)
    {
        XuiElement_EnableChildScaling(child);
        void* next = nullptr;
        XuiElementGetNext(child, &next);
        child = next;
    }
}

// Has the base class take the skin's new visual, which is given back.
void* NewVisual(void* object, XuiMessage* message)
{
    void* base = nullptr;
    XuiGetBaseObject(object, &base);
    if (!base)
        return nullptr;
    XuiSendMessage(base, message);
    message->isHandled = 1;
    void* visual = nullptr;
    XuiControlGetVisual(object, &visual);
    return visual;
}

// The value's text is association 1 of the control's; the others are XuiControl's.
void GetValueText(XuiMessage* message, const char16_t* number)
{
    auto* const data = static_cast<XuiGetTextData*>(message->payload);
    if (data->itemIndex != 0 || data->association != kValueAssociation)
        return;
    data->text = number;
    message->isHandled = 1;
}

// Progress bar.

// 0x82A34998
void XuiProgressBar_UpdateBody(const XuiProgressBarData* bar)
{
    if (!bar->body)
        return;
    XuiTimeline* timeline = nullptr;
    XuiElementGetTimeline(bar->body, &timeline);
    if (!timeline)
        return;
    const int32_t frame = FrameOf(bar->currentValue, bar->rangeMin, bar->rangeMax, 0, timeline->length);
    XuiElementPlayTimeline(bar->body, frame, frame, frame, 1, 1);
}

// 0x82A39E30
void XuiProgressBarData_SetValue(XuiProgressBarData* bar, int32_t value)
{
    bar->currentValue = std::min(std::max(value, bar->rangeMin), bar->rangeMax);
    FormatNumber(bar->valueText, bar->currentValue);
    XuiProgressBar_UpdateBody(bar);
}

// 0x82A39E98
int32_t XuiProgressBar_ProcessMessage(void* object, XuiMessage* message, void* instance)
{
    auto* const bar = static_cast<XuiProgressBarData*>(instance);
    switch (message->id)
    {
    case kXmSkinChanged:
    {
        bar->body = nullptr;
        void* const visual = NewVisual(object, message);
        if (!visual)
            break;
        XuiElementGetChildById(visual, u"ProgressBody", &bar->body);
        XuiElement_EnableChildScaling(bar->body);
        // Another size and back lays the body out again.
        float width = 0.0f;
        float height = 0.0f;
        XuiElementGetBounds(object, &width, &height);
        XuiElementSetBounds(object, width + 1.0f, height);
        XuiElementSetBounds(object, width, height);
        XuiProgressBar_UpdateBody(bar);
        break;
    }
    case kXmWantFocus:
        message->isHandled = 1;
        *static_cast<int32_t*>(message->payload) = 0;
        break;
    case kXmInit:
        XuiProgressBarData_SetValue(bar, bar->currentValue);
        break;
    case kXmShowVisualState:
        message->isHandled = 1;
        XuiProgressBar_UpdateBody(bar);
        break;
    case kXmControlGetText:
        GetValueText(message, bar->valueText);
        break;
    default:
        break;
    }
    return 0;
}

// Slider.

// 0x82A34A98
void XuiSlider_UpdateScrollEnds(const XuiSliderData* slider)
{
    if (slider->scrollMin)
        XuiHtmlControl_SetScrollEndState(slider->scrollMin, slider->currentValue > slider->rangeMin);
    if (slider->scrollMax)
        XuiHtmlControl_SetScrollEndState(slider->scrollMax, slider->currentValue < slider->rangeMax);
}

// 0x82A2E480. The frames an element of the visual shows the state with; "Normal" when it hasn't got them.
bool XuiSlider_FindStateFrames(void* element, bool enabled, bool focus, int32_t* start, int32_t* end)
{
    const char16_t* startName = focus ? u"Focus" : u"Normal";
    const char16_t* endName = focus ? u"EndFocus" : u"EndNormal";
    if (!enabled)
    {
        const char16_t* const disabled = focus ? u"FocusDisable" : u"NormalDisable";
        int32_t frame = -1;
        XuiElementFindNamedFrame(element, disabled, &frame);
        if (frame >= 0)
        {
            startName = disabled;
            endName = focus ? u"EndFocusDisable" : u"EndNormalDisable";
        }
    }
    *start = -1;
    *end = -1;
    XuiElementFindNamedFrame(element, startName, start);
    XuiElementFindNamedFrame(element, endName, end);
    if (*start < 0 || *end < 0)
    {
        XuiElementFindNamedFrame(element, u"Normal", start);
        XuiElementFindNamedFrame(element, u"EndNormal", end);
    }
    return *start >= 0 && *end >= 0;
}

// 0x82A34B18. The body's frames run from the least value to the most, once for each state; the thumb's are played.
void XuiSlider_UpdateThumb(const XuiSliderData* slider, bool playThumb, const XuiShowStateData* data)
{
    if (!slider->body)
        return;
    const bool focus = data && data->focusChanged ? data->hasFocus != 0 : XuiElementContainsFocus(slider->object);
    const bool enabled = XuiControlIsEnabled(slider->object) != 0;
    int32_t start = -1;
    int32_t end = -1;
    XuiTimeline* timeline = nullptr;
    XuiElementGetTimeline(slider->body, &timeline);
    if (timeline && XuiSlider_FindStateFrames(slider->body, enabled, focus, &start, &end))
    {
        const int32_t frame = FrameOf(slider->currentValue, slider->rangeMin, slider->rangeMax, start, end);
        XuiElementPlayTimeline(slider->body, frame, frame, frame, 1, 0);
    }
    if (!playThumb)
        return;
    void* thumb = nullptr;
    XuiElementGetChildById(slider->body, u"SliderThumb", &thumb);
    if (thumb && XuiSlider_FindStateFrames(thumb, enabled, focus, &start, &end))
        XuiElementPlayTimeline(thumb, start, start, end, 1, 1);
}

// 0x82A3A008. The parents can have another value before the slider takes it.
void XuiSliderData_SetValue(XuiSliderData* slider, int32_t value)
{
    value = std::min(std::max(value, slider->rangeMin), slider->rangeMax);
    if (value < slider->currentValue && slider->scrollMin)
    {
        if (slider->currentValue == slider->rangeMax && slider->scrollMax)
            XuiHtmlControl_SetScrollEndState(slider->scrollMax, 0);
        XuiHtmlControl_SetScrollEndState(slider->scrollMin, kScrollEndScrolling);
    }
    else if (value > slider->currentValue && slider->scrollMax)
    {
        if (slider->currentValue == slider->rangeMin && slider->scrollMin)
            XuiHtmlControl_SetScrollEndState(slider->scrollMin, 0);
        XuiHtmlControl_SetScrollEndState(slider->scrollMax, kScrollEndScrolling);
    }

    XuiMessage message{};
    XuiNotifyData notify;
    if (value != slider->currentValue)
    {
        int32_t change[2];
        void* const outer = XuiGetOuter(slider->object);
        XuiMessage_InitValueChangingNotify(&message, &notify, change, outer, slider->currentValue, value);
        XuiBubbleMessage(outer, &message);
        value = change[1];
    }
    const bool changed = value != slider->currentValue;
    slider->currentValue = value;
    FormatNumber(slider->valueText, value);
    XuiSlider_UpdateThumb(slider, false, nullptr);
    if (changed)
    {
        int32_t now = 0;
        void* const outer = XuiGetOuter(slider->object);
        XuiMessage_InitValueChangedNotify(&message, &notify, &now, outer, slider->currentValue);
        XuiBubbleMessage(outer, &message);
    }
}

// 0x82A2D5A8. Starts the timer that repeats a held key, which moves faster and faster; nonzero while it runs.
bool XuiSlider_StartRepeat(XuiSliderData* slider, int32_t direction)
{
    if (!slider->accelTime)
        return false;
    if (slider->flags & kRepeats)
        return true;
    slider->flags |= kRepeats;
    slider->direction = direction;
    slider->currentStep = slider->step;
    XuiSetTimer(slider->object, kSliderTimer, slider->accelTime);
    return false;
}

// 0x82A2D618
void XuiSlider_StopRepeat(XuiSliderData* slider)
{
    if (!slider->accelTime)
        return;
    XuiKillTimer(slider->object, kSliderTimer);
    slider->flags &= ~kRepeats;
}

// Message 36: a key along the slider moves it; at the end it goes on to the navigation.
void OnSliderKey(XuiSliderData* slider, XuiMessage* message)
{
    if (!XuiControlIsEnabled(slider->object))
        return;
    const bool vertical = (slider->flags & kVertical) != 0;
    const int32_t key = XuiInput_GetNavDirection(message->payload, 0);
    int32_t direction = 0;
    if (key == (vertical ? kXuiKeyDown : kXuiKeyLeft))
        direction = -1;
    else if (key == (vertical ? kXuiKeyUp : kXuiKeyRight))
        direction = 1;
    if (!direction || !slider->step)
        return;
    const bool up = (slider->step > 0) == (direction > 0);
    if (slider->currentValue == (up ? slider->rangeMax : slider->rangeMin))
        return;
    if (!XuiSlider_StartRepeat(slider, direction))
        XuiSliderData_SetValue(slider, slider->currentValue + direction * slider->step);
    message->isHandled = 1;
}

// 0x82A3A178
int32_t XuiSlider_ProcessMessage(void* object, XuiMessage* message, void* instance)
{
    auto* const slider = static_cast<XuiSliderData*>(instance);
    switch (message->id)
    {
    case kXmSkinChanged:
    {
        slider->body = nullptr;
        slider->scrollMin = nullptr;
        slider->scrollMax = nullptr;
        void* const visual = NewVisual(object, message);
        if (!visual)
            break;
        XuiElementGetChildById(visual, u"SliderBody", &slider->body);
        XuiElementGetChildById(visual, u"ScrollMin", &slider->scrollMin);
        XuiElementGetChildById(visual, u"ScrollMax", &slider->scrollMax);
        XuiElement_EnableChildScaling(slider->body);
        XuiSlider_UpdateThumb(slider, true, nullptr);
        XuiSlider_UpdateScrollEnds(slider);
        break;
    }
    case kXmKillFocus:
        if (slider->flags & kRepeats)
            XuiSlider_StopRepeat(slider);
        break;
    case kXmNotify:
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        if (notify->kind != kXnScrollEnd)
            break;
        message->isHandled = 1;
        if (notify->source == slider->scrollMin || notify->source == slider->scrollMax)
            XuiSlider_UpdateScrollEnds(slider);
        break;
    }
    case kXmInit:
        XuiSliderData_SetValue(slider, slider->currentValue);
        break;
    case kXmKeyDown:
        OnSliderKey(slider, message);
        break;
    case kXmKeyUp:
    {
        if (!(slider->flags & kRepeats))
            break;
        const bool vertical = (slider->flags & kVertical) != 0;
        const int32_t key = XuiInput_GetNavDirection(message->payload, 0);
        if (key == (vertical ? kXuiKeyUp : kXuiKeyLeft) || key == (vertical ? kXuiKeyDown : kXuiKeyRight))
        {
            message->isHandled = 1;
            XuiSlider_StopRepeat(slider);
        }
        break;
    }
    case kXmTimer:
        if (*static_cast<const uint32_t*>(message->payload) != kSliderTimer)
            break;
        message->isHandled = 1;
        slider->currentStep += slider->accelIncrement;
        XuiSliderData_SetValue(slider, slider->currentValue + slider->direction * slider->currentStep);
        break;
    case kXmShowVisualState:
    {
        void* base = nullptr;
        XuiGetBaseObject(object, &base);
        if (!base)
            break;
        XuiSendMessage(base, message);
        message->isHandled = 1;
        XuiSlider_UpdateThumb(slider, true, static_cast<const XuiShowStateData*>(message->payload));
        XuiSlider_UpdateScrollEnds(slider);
        break;
    }
    case kXmControlGetText:
        GetValueText(message, slider->valueText);
        break;
    default:
        break;
    }
    return 0;
}

// The setters give a number to a function of the instance.
template <typename Data, void (*Set)(Data*, int32_t)>
int32_t SetInteger(uint32_t, void* object, const XUIElementPropVal* value)
{
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    if (!instance || value->type != kXuiValueInteger)
        return kXuiErrorArgument;
    Set(static_cast<Data*>(instance), static_cast<int32_t>(XuiValue_Number(value)));
    return 0;
}

// 0x82A16DE8
int32_t XuiSlider_GetVertical(uint32_t, void* object, XUIElementPropVal* value)
{
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    if (!instance)
        return kXuiErrorArgument;
    XUIElementPropVal_SetBool(value, (static_cast<const XuiSliderData*>(instance)->flags & kVertical) != 0);
    return 0;
}

// 0x82A16D78
int32_t XuiSlider_SetVertical(uint32_t, void* object, const XUIElementPropVal* value)
{
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    if (!instance || value->type != kXuiValueBool)
        return kXuiErrorArgument;
    auto* const slider = static_cast<XuiSliderData*>(instance);
    slider->flags = (slider->flags & ~kVertical) | (XuiValue_Number(value) ? kVertical : 0);
    return 0;
}
} // namespace

// 0x82A25868
int32_t XuiSliderSetValue(void* slider, int32_t value)
{
    auto* const data = static_cast<XuiSliderData*>(XuiObject_XuiGetInstance(slider, g_xuiSliderClass));
    if (!data)
        return kXuiErrorNoElement;
    XuiSliderData_SetValue(data, value);
    return 0;
}

int32_t XuiRangeControls_Register()
{
    using Bar = XuiProgressBarData;
    using Slider = XuiSliderData;
    const void* const zero = XuiDefault_Integer(0);
    const void* const hundred = XuiDefault_Integer(100);
    static const XuiPropDef kBar[] = {
        XuiMakeProp(u"RangeMin", kXuiValueInteger, offsetof(Bar, rangeMin), zero, 8),
        XuiMakeProp(u"RangeMax", kXuiValueInteger, offsetof(Bar, rangeMax), hundred, 8),
        XuiMakeProp(u"Value", kXuiValueInteger, offsetof(Bar, currentValue), zero, 0,
                    SetInteger<Bar, XuiProgressBarData_SetValue>),
    };
    static const XuiPropDef kSlider[] = {
        XuiMakeProp(u"RangeMin", kXuiValueInteger, offsetof(Slider, rangeMin), zero, 8),
        XuiMakeProp(u"RangeMax", kXuiValueInteger, offsetof(Slider, rangeMax), hundred, 8),
        XuiMakeProp(u"Value", kXuiValueInteger, offsetof(Slider, currentValue), zero, 0,
                    SetInteger<Slider, XuiSliderData_SetValue>),
        XuiMakeProp(u"Step", kXuiValueInteger, offsetof(Slider, step), XuiDefault_Integer(1)),
        XuiMakeProp(u"Vertical", kXuiValueBool, offsetof(Slider, flags), XuiDefault_False(), 0, XuiSlider_SetVertical,
                    XuiSlider_GetVertical),
        XuiMakeProp(u"AccelInc", kXuiValueInteger, offsetof(Slider, accelIncrement), zero),
        XuiMakeProp(u"AccelTime", kXuiValueUnsigned, offsetof(Slider, accelTime), XuiDefault_Unsigned(0)),
    };

    int32_t result = XuiClass_Register(u"XuiProgressBar", u"XuiControl", XuiProgressBar_ProcessMessage,
                                       XuiInstance_Create<Bar>, XuiInstance_Delete<Bar>, kBar,
                                       static_cast<uint32_t>(std::size(kBar)), &g_xuiProgressBarClass);
    if (result >= 0)
        result = XuiClass_Register(u"XuiSlider", u"XuiControl", XuiSlider_ProcessMessage, XuiInstance_Create<Slider>,
                                   XuiInstance_Delete<Slider>, kSlider, static_cast<uint32_t>(std::size(kSlider)),
                                   &g_xuiSliderClass);
    return result;
}
