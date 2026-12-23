#include <algorithm>
#include <cmath>
#include <list>
#include <memory>
#include <mutex>
#include <string_view>
#include <vector>

#include "core/math.h"
#include "platform/platform.h"
#include "xui/core.h"
#include "xui/object.h"

namespace
{
struct SteppingTimeline // one whose frames are being set; it's only freed once that's done
{
    XuiTimelineData* timeline;
    bool deleted = false;
    SteppingTimeline* outer;
};

std::vector<XuiTimelineData*> g_timelines;
size_t g_timelineIndex = 0; // the next one XuiTimelines_Advance steps
SteppingTimeline* g_stepping = nullptr;

struct XuiTimer
{
    void* object;
    uint32_t id;
    uint32_t elapse;
    uint32_t last;
    bool dead;
};
std::list<XuiTimer> g_timers;

float FrameTime(int32_t frame)
{
    return static_cast<float>(frame) * kXuiFrameTime;
}

void SendTimelineMessage(void* object, uint32_t id, bool bubble)
{
    XuiMessage message;
    void* data;
    XuiObject_XuiMessage_82A661E0(&message, id);
    XuiObject_XuiMessageSetData(&message, &data, sizeof(data));
    data = object;
    if (bubble)
        XuiBubbleMessage(object, &message);
    else
        XuiSendMessage(object, &message);
}

// 0x8222A358
void XuiTimeline_Notify(const XuiTimelineData* timeline, uint32_t id)
{
    if (timeline->object)
        SendTimelineMessage(timeline->object, id, true);
}

// 0x82A2C5F8
void XuiChildTimeline_Notify(const XuiChildTimeline* child, uint32_t id)
{
    if (child->target)
        SendTimelineMessage(child->target, id, false);
}

uint32_t LerpColor(uint32_t from, uint32_t to, float t)
{
    uint32_t result = 0;
    for (uint32_t shift = 0; shift < 32; shift += 8)
    {
        const float a = static_cast<float>((from >> shift) & 0xFF);
        const float b = static_cast<float>((to >> shift) & 0xFF);
        const float mixed = std::clamp(a + (b - a) * t, 0.0f, 255.0f);
        result |= static_cast<uint32_t>(mixed + 0.5f) << shift;
    }
    return result;
}

// 0x82A2C220. False for a type that has nothing between two values.
bool XuiPropVal_Interpolate(XUIElementPropVal* out, const XUIElementPropVal* from, const XUIElementPropVal* to, float t)
{
    switch (from->type)
    {
    case kXuiValueInteger:
    {
        const int32_t a = static_cast<int32_t>(XuiValue_Number(from));
        const int32_t b = static_cast<int32_t>(XuiValue_Number(to));
        XUIElementPropVal_SetInt(out, static_cast<int32_t>(static_cast<float>(b - a) * t + static_cast<float>(a)));
        return true;
    }
    case kXuiValueFloat:
    {
        const float a = XuiValue_Float(from);
        XUIElementPropVal_SetFloat(out, (XuiValue_Float(to) - a) * t + a);
        return true;
    }
    case kXuiValueColor:
        XUIElementPropVal_SetColor(out, LerpColor(XuiValue_Number(from), XuiValue_Number(to), t));
        return true;
    case kXuiValueVector:
    {
        const float* const a = XuiValue_Floats(from);
        const float* const b = XuiValue_Floats(to);
        const float mixed[3] = {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t};
        XUIElementPropVal_SetVector(out, mixed);
        return true;
    }
    case kXuiValueQuaternion:
    {
        const float* const a = XuiValue_Floats(from);
        const float* const b = XuiValue_Floats(to);
        const Vec4 mixed = Quat_Slerp(Vec4{a[0], a[1], a[2], a[3]}, Vec4{b[0], b[1], b[2], b[3]}, t);
        const float floats[4] = {mixed.x, mixed.y, mixed.z, mixed.w};
        XUIElementPropVal_SetQuaternion(out, floats);
        return true;
    }
    default:
        return false;
    }
}

float EaseTime(const XuiXurKeyframe& keyframe, float t)
{
    if (keyframe.interpolation != 2)
        return t;
    const float rest = 1.0f - t;
    return (keyframe.control1[1] * rest + keyframe.control2[1] * t) * rest * t * 3.0f + t * t * t;
}

// Sets one property to its value at the keyframe, or on the way to the next one.
void SetAnimatedProperty(const XuiChildTimeline* child, size_t index, const XuiXurKeyframe& keyframe,
                         const XuiXurKeyframe& next, float t)
{
    const XuiXurAnimatedProperty& property = child->file->properties[index];
    XUIElementPropVal mixed;
    XUIElementPropVal_Init(&mixed);
    const XUIElementPropVal* value = &keyframe.values[index];
    if (keyframe.interpolation != 1 && XuiPropVal_Interpolate(&mixed, value, &next.values[index], t))
        value = &mixed;
    if (child->objects[index])
        XuiPropObject_SetProperty(child->objects[index], property.path.back(), property.index, value);
    else
        XuiObjectSetProperty(child->target, property.id, property.index, value);
    XUIElementPropVal_Clear(&mixed);
}

// 0x82A2C730
void XuiChildTimeline_Seek(XuiChildTimeline* child, float time)
{
    const std::vector<XuiXurKeyframe>& keyframes = child->file->keyframes;
    if (keyframes.empty() || !XuiHandleIsValid(child->target))
        return;
    const float start = FrameTime(child->start);
    const float end = FrameTime(child->end < 0 ? child->lastFrame : child->end);
    const bool atEnd = child->notifyEnd >= 0 && time >= FrameTime(child->notifyEnd) - 0.1f;
    bool inside = true;
    if (time <= end + 0.1f)
    {
        child->time = time;
    }
    else if (child->loop)
    {
        child->time = std::max(start, start + time - end - kXuiFrameTime);
    }
    else
    {
        child->time = end;
        inside = false;
    }

    size_t current = keyframes.size();
    while (current > 0 && FrameTime(keyframes[current - 1].frame) - 0.1f > child->time)
        --current;
    if (current > 0)
    {
        --current;
        const XuiXurKeyframe& keyframe = keyframes[current];
        const size_t nextIndex = std::min(current + 1, keyframes.size() - 1);
        const XuiXurKeyframe& next = keyframes[nextIndex];
        const float since = child->time - FrameTime(keyframe.frame);
        float t = 0.0f;
        if (nextIndex != current)
            t = std::max(0.0f, since / FrameTime(next.frame - keyframe.frame));
        t = EaseTime(keyframe, t);
        for (size_t i = 0; i < child->file->properties.size(); ++i)
        {
            if ((child->file->properties[i].property->flags & 0x20) != 0 && (!inside || std::fabs(since) > 0.1f))
                continue;
            SetAnimatedProperty(child, i, keyframe, next, t);
        }
        if ((child->flags & 2) != 0)
        {
            XuiChildTimeline_Notify(child, 20);
            child->flags &= ~2u;
        }
    }
    if (atEnd)
        XuiChildTimeline_Notify(child, kXmTimelineEnd);
}

// 0x82A2CED0
void XuiChildTimeline_Step(XuiChildTimeline* child, float milliseconds)
{
    if ((child->flags & 1) != 0 || child->file->keyframes.empty())
        return;
    if (child->pending)
    {
        child->pending = false;
        child->time = FrameTime(child->start + child->offset);
        child->offset = 0;
    }
    XuiChildTimeline_Seek(child, child->time + milliseconds);
}

// 0x82A2CAD8
void XuiChildTimeline_ApplyFrame(XuiChildTimeline* child, int32_t frame)
{
    const std::vector<XuiXurKeyframe>& keyframes = child->file->keyframes;
    if (keyframes.empty() || !XuiHandleIsValid(child->target))
        return;
    if (child->loop)
    {
        const int32_t length = (child->end < 0 ? child->lastFrame : child->end) - child->start;
        frame = length > 0 ? frame % (length + 1) + child->start : child->start;
    }
    size_t current = keyframes.size();
    while (current > 0 && keyframes[current - 1].frame > frame)
        --current;
    if (current == 0)
        return;
    --current;
    size_t nextIndex = current + 1;
    if (nextIndex >= keyframes.size())
        nextIndex = child->loop ? 0 : keyframes.size() - 1;
    const XuiXurKeyframe& keyframe = keyframes[current];
    const XuiXurKeyframe& next = keyframes[nextIndex];
    float t = 0.0f;
    if (nextIndex != current && next.frame != keyframe.frame)
        t = static_cast<float>(frame - keyframe.frame) / static_cast<float>(next.frame - keyframe.frame);
    t = EaseTime(keyframe, t);
    for (size_t i = 0; i < child->file->properties.size(); ++i)
    {
        if ((child->file->properties[i].property->flags & 0x20) == 0 || frame == keyframe.frame)
            SetAnimatedProperty(child, i, keyframe, next, t);
    }
    if ((child->flags & 2) != 0)
    {
        if (frame == child->notifyStart)
            XuiChildTimeline_Notify(child, 20);
        child->flags &= ~2u;
    }
    if (frame == child->notifyEnd)
        XuiChildTimeline_Notify(child, kXmTimelineEnd);
}

// 0x82A2C030. The first named frame from the given one on that's after the time, or -1.
int32_t XuiTimeline_NextNamedFrame(const XuiTimelineData* timeline, int32_t from, float time)
{
    for (int32_t i = from; i < timeline->frameCount; ++i)
    {
        if (FrameTime(timeline->namedFrames[i].frame) >= time + 0.1f)
            return i;
    }
    return -1;
}

float EndTime(const XuiTimelineData* timeline)
{
    return FrameTime(timeline->end < 0 ? timeline->length : timeline->end);
}

// What a named frame that was just passed does; true when it moved the timeline elsewhere.
bool RunNamedFrame(XuiTimelineData* timeline, const XuiNamedFrame& frame)
{
    if (frame.action == 1)
    {
        if (timeline->skipStop)
            timeline->skipStop = false;
        else
            timeline->flags = 1;
        return false;
    }
    if (frame.action < 2 || frame.action > 4)
        return false;
    bool moved = false;
    if (frame.target >= 0 && frame.target < timeline->frameCount)
    {
        const int32_t target = timeline->namedFrames[frame.target].frame;
        XuiTimeline_Play(timeline, target, target, timeline->length, 1, 0);
        timeline->time = FrameTime(timeline->start);
        timeline->reachedFrame = XuiTimeline_NextNamedFrame(timeline, 0, timeline->time - 0.2f);
        timeline->pending = false;
        moved = true;
    }
    if (frame.action == 4)
        timeline->stopNext = true;
    else if (frame.action == 3)
        timeline->skipStop = true;
    return moved;
}

// 0x8222B0E8. Goes on by the time, stopping at each named frame on the way.
void XuiTimeline_Step(XuiTimelineData* timeline, float milliseconds, const SteppingTimeline& stepping)
{
    if ((timeline->flags & 1) != 0)
        return;
    if (timeline->pending)
    {
        timeline->time = FrameTime(timeline->start + timeline->offset);
        timeline->reachedFrame = XuiTimeline_NextNamedFrame(timeline, 0, timeline->time - 0.2f);
        milliseconds = 0.0f;
        timeline->pending = false;
        timeline->offset = 0;
    }
    float start = FrameTime(timeline->start);
    float end = EndTime(timeline);
    if (std::fabs(end - start) < 0.1f)
        milliseconds = 0.0f;
    bool ended = false;
    bool first = true;
    do
    {
        if (timeline->reachedFrame < 0)
            timeline->reachedFrame = XuiTimeline_NextNamedFrame(timeline, 0, timeline->time);
        float step = milliseconds;
        if (timeline->reachedFrame >= 0)
        {
            const float frameTime = FrameTime(timeline->namedFrames[timeline->reachedFrame].frame);
            if (frameTime >= timeline->time && timeline->time + milliseconds > frameTime)
            {
                step = frameTime - timeline->time;
                if (step < 0.1f)
                    step = 0.0f;
            }
        }
        const float time = timeline->time + step;
        timeline->time = time;
        if (time >= end - 0.1f)
        {
            step -= time - end;
            if (step < 0.1f)
                step = 0.0f;
            timeline->time = end;
        }
        for (XuiChildTimeline& child : timeline->children)
            XuiChildTimeline_Step(&child, step);
        if (first && (timeline->flags & 2) != 0)
        {
            XuiTimeline_Notify(timeline, 20);
            first = false;
            timeline->flags &= ~2u;
        }
        if (stepping.deleted)
            return;
        if (timeline->notifyEnd >= 0 && timeline->time >= FrameTime(timeline->notifyEnd) - 0.1f)
            ended = true;
        if (timeline->stopNext)
        {
            timeline->flags = 1;
            timeline->stopNext = false;
        }
        if (timeline->reachedFrame >= 0)
        {
            const XuiNamedFrame& frame = timeline->namedFrames[timeline->reachedFrame];
            if (timeline->time >= FrameTime(frame.frame) - 0.1f)
            {
                if (++timeline->reachedFrame >= timeline->frameCount)
                    timeline->reachedFrame = -1;
                if (RunNamedFrame(timeline, frame))
                {
                    start = timeline->time;
                    end = EndTime(timeline);
                }
            }
        }
        if (time >= end && timeline->loop)
            timeline->time = start;
        if (ended)
        {
            XuiTimeline_Notify(timeline, kXmTimelineEnd);
            return;
        }
        if ((timeline->flags & 1) != 0)
            return;
        milliseconds -= std::max(step, 0.1f);
    } while (milliseconds > 0.1f);
}

// Keeps the timeline while the function runs, even when what it does destroys the element.
template <typename Function>
void WhileStepping(XuiTimelineData* timeline, Function function)
{
    std::lock_guard lock(XuiLock());
    SteppingTimeline stepping{timeline, false, g_stepping};
    g_stepping = &stepping;
    function(stepping);
    g_stepping = stepping.outer;
    if (stepping.deleted)
        delete timeline;
}

void DeleteTimeline(XuiTimelineData* timeline)
{
    std::lock_guard lock(XuiLock());
    // The outermost step of it is the last to use it.
    SteppingTimeline* outermost = nullptr;
    for (SteppingTimeline* it = g_stepping; it; it = it->outer)
    {
        if (it->timeline == timeline)
        {
            if (outermost)
                outermost->deleted = false;
            outermost = it;
            it->deleted = true;
        }
    }
    if (!outermost)
        delete timeline;
}

// 0x82A2C0A0
void XuiScene_ProcessMessage_helper_82A2C0A0(XuiTimelineData* timeline)
{
    timeline->flags = 1;
}

bool IsVisual(const XuiElementData* element)
{
    return XuiGetObjectClass(XuiGetOuter(element->object)) == g_xuiVisualClass;
}

bool ReachesChildren(const XuiElementData* element)
{
    return (element->flags & (kElementOwnTimelines | kElementNoTimelineRecursion)) == 0;
}

// 0x82A30FE8
int32_t XuiScene_ProcessMessage_helper_82A30FE8(XuiElementData* element, int32_t recurse)
{
    if (element->timeline)
        XuiScene_ProcessMessage_helper_82A2C0A0(element->timeline);
    if (recurse && ReachesChildren(element))
    {
        for (XuiElementData* child = element->firstChild; child; child = child->next)
        {
            if (!IsVisual(child))
                XuiScene_ProcessMessage_helper_82A30FE8(child, 1);
        }
        for (XuiElementData* effect = element->firstEffect; effect; effect = effect->next)
            XuiScene_ProcessMessage_helper_82A30FE8(effect, 1);
    }
    return kXuiOk;
}

// 0x82A286F8. The child of that id, or the effect.
void* XuiTimeline_FindTarget(void* object, const std::u16string& id)
{
    void* target = nullptr;
    XuiElementGetChildById(object, id.c_str(), &target);
    if (target)
        return target;
    const XuiElementData* const element = XuiElement_FromHandle(object);
    for (const XuiElementData* it = element ? element->firstEffect : nullptr; it; it = it->next)
    {
        if (it->id && std::u16string_view(it->id) == id)
            return XuiGetOuter(it->object);
    }
    return nullptr;
}
} // namespace

std::recursive_mutex& XuiLock()
{
    static std::recursive_mutex lock;
    return lock;
}

// Timelines.

// 0x82A27808
int32_t XuiTimeline_LoadChild(void* target, const XuiXurTimeline* file, XuiChildTimeline* child)
{
    child->target = target;
    child->file = file;
    child->lastFrame = file->keyframes.empty() ? 0 : file->keyframes.back().frame;
    child->objects.assign(file->properties.size(), nullptr);
    for (size_t i = 0; i < file->properties.size(); ++i)
    {
        const XuiXurAnimatedProperty& property = file->properties[i];
        if (property.path.empty())
            continue;
        if ((property.property->flags & 8) != 0)
            return kXuiErrorArgument;
        XUIElementPropVal value;
        XUIElementPropVal_Init(&value);
        int32_t result = XuiObjectGetProperty(target, property.id, 0, &value);
        void* object = value.pointer;
        XUIElementPropVal_Clear(&value);
        for (size_t place = 0; result >= 0 && object && place + 1 < property.path.size(); ++place)
        {
            XUIElementPropVal_Init(&value);
            result = XuiPropObject_GetProperty(object, property.path[place], 0, &value);
            object = value.pointer;
            XUIElementPropVal_Clear(&value);
        }
        if (result < 0)
            return result;
        if (!object)
            return kXuiErrorArgument;
        child->objects[i] = object;
    }
    return kXuiOk;
}

// 0x82A2C648
void XuiTimeline_UpdateLength(XuiTimelineData* timeline)
{
    timeline->length = 0;
    for (const XuiChildTimeline& child : timeline->children)
        timeline->length = std::max(timeline->length, child.lastFrame);
}

// 0x82A28780
int32_t XuiTimeline_Load(void* object, const std::shared_ptr<XuiXurTimelines>& file, XuiTimelineData** timeline)
{
    auto loaded = std::make_unique<XuiTimelineData>();
    loaded->reachedFrame = -1;
    loaded->file = file;
    loaded->namedFrames = file->frames.empty() ? nullptr : file->frames.data();
    loaded->frameCount = static_cast<int32_t>(file->frames.size());
    loaded->children.resize(file->timelines.size());
    for (size_t i = 0; i < file->timelines.size(); ++i)
    {
        void* const target = XuiTimeline_FindTarget(object, file->timelines[i].target);
        if (!target)
            return kXuiErrorFail;
        const int32_t result = XuiTimeline_LoadChild(target, &file->timelines[i], &loaded->children[i]);
        if (result < 0)
            return result;
    }
    XuiTimeline_UpdateLength(loaded.get());
    *timeline = loaded.release();
    return kXuiOk;
}

// 0x8222A2A0
int32_t XuiTimeline_Play(XuiTimeline* timeline, int32_t start, int32_t initial, int32_t end, int32_t loop,
                         int32_t recurse)
{
    auto* const data = static_cast<XuiTimelineData*>(timeline);
    data->start = start;
    data->end = end;
    data->flags = 2;
    if (recurse)
    {
        data->notifyStart = start;
        data->notifyEnd = end;
    }
    data->loop = loop;
    data->pending = true;
    data->stopNext = false;
    data->reachedFrame = -1;
    data->offset = initial - start;
    data->skipStop = false;
    for (XuiChildTimeline& child : data->children)
    {
        child.flags = 2;
        child.start = start;
        child.end = end;
        if (recurse)
        {
            child.notifyStart = start;
            child.notifyEnd = end;
        }
        child.loop = loop;
        child.offset = initial - start;
        child.pending = true;
    }
    return kXuiOk;
}

int32_t XuiTimeline_ShowEnd(XuiTimeline* timeline)
{
    const auto* const data = static_cast<const XuiTimelineData*>(timeline);
    return XuiTimeline_Play(timeline, data->start, data->end, data->end, data->loop, data->notifyEnd != -1);
}

// 0x82A2CDD0
void XuiTimeline_ApplyFrame(XuiTimelineData* timeline, int32_t frame)
{
    WhileStepping(timeline,
                  [&](const SteppingTimeline&)
                  {
                      for (XuiChildTimeline& child : timeline->children)
                          XuiChildTimeline_ApplyFrame(&child, frame);
                  });
}

// 0x82A31940
void XuiScene_ProcessMessage_helper_82A31940(XuiTimelineData* timeline)
{
    if (!timeline)
        return;
    WhileStepping(timeline,
                  [&](const SteppingTimeline& stepping)
                  {
                      XuiTimeline_ApplyFrame(timeline, timeline->end < 0 ? timeline->length : timeline->end);
                      if (!stepping.deleted)
                          XuiTimeline_Notify(timeline, kXmTimelineEnd);
                  });
}

// 0x82A2CF60
void XuiTimelines_Add(XuiTimelineData* timeline)
{
    std::lock_guard lock(XuiLock());
    g_timelines.push_back(timeline);
}

// 0x82A2C690
void XuiTimelines_Remove(XuiTimelineData* timeline)
{
    std::lock_guard lock(XuiLock());
    const auto found = std::find(g_timelines.begin(), g_timelines.end(), timeline);
    if (found == g_timelines.end())
        return;
    if (static_cast<size_t>(found - g_timelines.begin()) < g_timelineIndex)
        --g_timelineIndex;
    g_timelines.erase(found);
}

// 0x8222B530
void XuiTimelines_Advance(float milliseconds)
{
    std::lock_guard lock(XuiLock());
    g_timelineIndex = 0;
    while (g_timelineIndex < g_timelines.size())
    {
        XuiTimelineData* const timeline = g_timelines[g_timelineIndex++];
        WhileStepping(timeline, [&](const SteppingTimeline& stepping)
                      { XuiTimeline_Step(timeline, milliseconds, stepping); });
    }
}

// An element's timeline.

// 0x82A30F70
int32_t XuiElementData_SetTimeline(XuiElementData* element, XuiTimelineData* timeline)
{
    if (XuiTimelineData* const old = element->timeline)
    {
        element->timeline = nullptr;
        XuiTimelines_Remove(old);
        DeleteTimeline(old);
    }
    if (!timeline)
        return kXuiOk;
    element->timeline = timeline;
    timeline->object = XuiGetOuter(element->object);
    XuiTimelines_Add(timeline);
    return kXuiOk;
}

// 0x82A254C8
int32_t XuiElementSetTimeline(void* element, XuiTimelineData* timeline)
{
    XuiElementData* const data = XuiElement_FromHandle(element);
    return data ? XuiElementData_SetTimeline(data, timeline) : kXuiErrorNoElement;
}

// 0x821CC990
int32_t Common_util_821CC990(void* element, XuiTimeline** timeline)
{
    *timeline = nullptr;
    const XuiElementData* const data = XuiElement_FromHandle(element);
    if (!data)
        return kXuiErrorNoElement;
    *timeline = data->timeline;
    return kXuiOk;
}

// 0x82A310A0
int32_t XuiTimeline_PlayTimeline(XuiElementData* element, int32_t start, int32_t initial, int32_t end, int32_t loop,
                                 int32_t recurse)
{
    if (element->timeline && (element->flags & kElementNotRunning) == 0)
        XuiTimeline_Play(element->timeline, start, initial, end, loop, 1);
    if (recurse && ReachesChildren(element))
    {
        for (XuiElementData* child = element->firstChild; child; child = child->next)
        {
            if (!IsVisual(child))
                XuiTimeline_PlayTimeline(child, start, initial, end, loop, 1);
        }
        for (XuiElementData* effect = element->firstEffect; effect; effect = effect->next)
            XuiTimeline_PlayTimeline(effect, start, initial, end, loop, 1);
    }
    return kXuiOk;
}

// 0x82A25568
int32_t XuiElementPlayTimeline(void* element, int32_t start, int32_t initial, int32_t end, int32_t loop,
                               int32_t recurse)
{
    XuiElementData* const data = XuiElement_FromHandle(element);
    return data ? XuiTimeline_PlayTimeline(data, start, initial, end, loop, recurse) : kXuiErrorNoElement;
}

// 0x82A25518
int32_t XuiElementStopTimeline(void* element, int32_t recurse)
{
    XuiElementData* const data = XuiElement_FromHandle(element);
    return data ? XuiScene_ProcessMessage_helper_82A30FE8(data, recurse) : kXuiErrorNoElement;
}

// 0x82A255C8
int32_t XuiElementFindNamedFrame(void* element, const char16_t* name, int32_t* frame)
{
    if (!frame)
        return kXuiErrorArgument;
    *frame = -1;
    const XuiElementData* const data = XuiElement_FromHandle(element);
    if (!data)
        return kXuiErrorNoElement;
    const XuiTimelineData* const timeline = data->timeline;
    for (int32_t i = 0; name && timeline && i < timeline->frameCount; ++i)
    {
        if (std::u16string_view(timeline->namedFrames[i].name) == name)
        {
            *frame = timeline->namedFrames[i].frame;
            break;
        }
    }
    return kXuiOk;
}

// 0x821DB308
int32_t XuiElementIsNotRunning(void* element)
{
    const XuiElementData* const data = XuiElement_FromHandle(element);
    return data && (data->flags & kElementNotRunning) != 0;
}

// Timers.

// 0x82A2D1E0
int32_t XuiSetTimer(void* object, uint32_t id, uint32_t milliseconds)
{
    std::lock_guard lock(XuiLock());
    const uint32_t now = platform::TickCount();
    for (XuiTimer& timer : g_timers)
    {
        if (timer.object == object && timer.id == id)
        {
            timer = {object, id, milliseconds, now, false};
            return kXuiOk;
        }
    }
    g_timers.push_front({object, id, milliseconds, now, false});
    return kXuiOk;
}

// 0x82A2D2A8
int32_t XuiKillTimer(void* object, uint32_t id)
{
    std::lock_guard lock(XuiLock());
    for (XuiTimer& timer : g_timers)
    {
        if (timer.object == object && timer.id == id)
        {
            timer.dead = true;
            return kXuiOk;
        }
    }
    return kXuiErrorArgument;
}

// 0x82A2D160
void XuiTimers_KillObject(void* object)
{
    std::lock_guard lock(XuiLock());
    for (XuiTimer& timer : g_timers)
    {
        if (timer.object == object)
            timer.dead = true;
    }
}

void XuiTimers_Clear()
{
    std::lock_guard lock(XuiLock());
    g_timers.clear();
}

// 0x821D1798
void XuiTimersRun()
{
    std::lock_guard lock(XuiLock());
    for (auto it = g_timers.begin(); it != g_timers.end();)
    {
        const uint32_t now = platform::TickCount();
        if (!it->dead && now - it->last >= it->elapse)
        {
            it->last = now;
            uint32_t id;
            XuiMessage message;
            XuiObject_XuiMessage_82A661E0(&message, kXmTimer);
            XuiObject_XuiMessageSetData(&message, &id, sizeof(id));
            id = it->id;
            XuiSendMessage(it->object, &message);
        }
        if (it->dead)
            it = g_timers.erase(it);
        else
            ++it;
    }
}
