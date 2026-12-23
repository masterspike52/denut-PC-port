#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "game/app.h"
#include "libraries/xui.h"
#include "xui/object.h"
#include "xui/render.h"

// What the files of XUI's core share with each other. Offsets in comments are the Xbox's.

constexpr int32_t kXuiOk = 0;
constexpr float kXuiFrameTime = 16.666666f; // a timeline's frame in milliseconds

// Held while timelines and timers run and visuals are made. One for all, as each of them can start the others.
std::recursive_mutex& XuiLock();

int32_t XuiUninit(); // 0x82A22218, 1 when XUI isn't initialised

// Objects.
void XuiObject_DestroyAll();
void XuiClasses_Clear(); // lets go of every class still registered, once the objects are gone

// Properties of an instance or a property object at their place in it.
int32_t XuiProperty_SetAtOffset(void* instance, uint32_t index, const XuiPropDef* property, void* object,
                                const XUIElementPropVal* value); // 0x821C01B8
int32_t XuiObjectGetProperty_util(void* instance, uint32_t index, const XuiPropDef* property, void* object,
                                  XUIElementPropVal* value); // 0x8226FFE8
int32_t XuiObject_FindPropDefById(void* object, uint32_t id, const XuiPropDef** property,
                                  XuiObjectRecord** owner); // 0x82A18548

// A .xur file's objects once read. Everything they hold is the PC's; strings point into the file's table.
using XuiXurStrings = std::shared_ptr<const std::vector<std::u16string>>;

struct XuiXurProperty // a value an object gets
{
    const XuiPropDef* property = nullptr;
    uint32_t id = 0; // the class's property's id, or the place in a property object's table
    uint32_t index = 0;
    XUIElementPropVal value{};
    std::vector<XuiXurProperty> children; // a property object's
    float size[2] = {};                   // a figure's: what its points were made for
    std::vector<XuiFigurePoint> points;
};

struct XuiXurKeyframe
{
    int32_t frame = 0;
    uint32_t interpolation = 0; // 0 straight, 1 holds the value, 2 eased by the controls
    float control1[2] = {};
    float control2[2] = {};
    std::vector<XUIElementPropVal> values;
};
struct XuiXurAnimatedProperty
{
    const XuiPropDef* property = nullptr;
    uint32_t id = 0;            // the target's property
    std::vector<uint32_t> path; // the places in the tables of the property objects below it, when it has any
    uint32_t index = 0;
};
struct XuiXurTimeline // one child's keyframes
{
    std::u16string target;
    std::vector<XuiXurAnimatedProperty> properties;
    std::vector<XuiXurKeyframe> keyframes;
};
struct XuiXurTimelines // an object's, which every timeline made from it shares
{
    XuiXurStrings strings;
    std::vector<XuiNamedFrame> frames;
    std::vector<XuiXurTimeline> timelines;
};

struct XuiXurObject
{
    XuiClassRecord* objectClass = nullptr;
    std::vector<XuiXurProperty> properties;
    std::vector<XuiXurObject> children;
    std::shared_ptr<XuiXurTimelines> timelines; // null without any
    bool busy = false;                          // set while a visual is made from it, as it can't hold itself
};
struct XuiXurFile
{
    XuiXurStrings strings;
    XuiXurObject root;
};
// Reads a whole file; kXuiErrorBadFile when it isn't one, and the classes it names have to be registered.
int32_t XuiXur_Read(const uint8_t* data, size_t size, std::shared_ptr<XuiXurFile>* file);
int32_t XuiXur_Load(const char16_t* path, std::shared_ptr<XuiXurFile>* file); // 0x82A45F68
// Makes a file's objects; with init set they're told they're loaded, and flags' 1 leaves their timelines stopped.
int32_t XuiLoadFromXur(const char16_t* path, void** object, int32_t init, uint32_t flags); // 0x82A225D8

// Timelines. The part one child's keyframes play.
struct XuiChildTimeline
{
    uint32_t flags = 1;      // 0x00, 1 stopped, 2 has to tell its target that it started
    int32_t start = 0;       // 0x04, the first frame
    int32_t end = 0;         // 0x08, the last one, or -1 for them all
    int32_t loop = 0;        // 0x0C, whether it loops
    int32_t notifyStart = 0; // 0x10, the frames its target was told it plays
    int32_t notifyEnd = 0;   // 0x14
    void* target = nullptr; // 0x18, the target
    int32_t lastFrame = 0; // 0x24, the last keyframe's frame
    bool pending = true;   // 0x28, set until it's at its first frame
    int32_t offset = 0;    // 0x2C, how far past the first frame it starts
    float time = 0.0f;     // 0x30, its time in milliseconds
    std::vector<void*> objects;          // the property objects of file's properties, or null for the target's own
    const XuiXurTimeline* file = nullptr;
};
struct XuiTimelineData : XuiTimeline
{
    void* object = nullptr;  // the element whose children it moves
    uint32_t flags = 1;      // 1 stopped, 2 has to tell the element that it started
    int32_t start = 0;
    int32_t end = 0;         // -1 for the timeline's whole length
    int32_t loop = 0;
    int32_t notifyStart = 0; // the frames as Play gave them, for its notifies
    int32_t notifyEnd = 0;
    bool pending = true;     // set until it's at its first frame
    int32_t offset = 0;      // how far past the first frame it starts
    bool stopNext = false;   // stops at the next step
    bool skipStop = false;   // doesn't stop at the next stopping frame
    float time = 0.0f;
    int32_t frameCount = 0;  // how many named frames the file has
    std::vector<XuiChildTimeline> children;
    std::shared_ptr<XuiXurTimelines> file;
};
int32_t XuiTimeline_Load(void* object, const std::shared_ptr<XuiXurTimelines>& file,
                         XuiTimelineData** timeline); // 0x82A28780
// Points a child timeline at the object it moves; the file's part has to outlive it.
int32_t XuiTimeline_LoadChild(void* target, const XuiXurTimeline* file, XuiChildTimeline* child); // 0x82A27808
void XuiTimeline_UpdateLength(XuiTimelineData* timeline);                                         // 0x82A2C648
void XuiTimeline_ApplyFrame(XuiTimelineData* timeline, int32_t frame); // 0x82A2CDD0, sets a whole frame's values
void XuiScene_ProcessMessage_helper_82A31940(XuiTimelineData* timeline); // 0x82A31940, jumps to its end
void XuiTimelines_Add(XuiTimelineData* timeline);
void XuiTimelines_Remove(XuiTimelineData* timeline);
void XuiTimers_Clear();

// Elements.
int32_t XuiElementNotifyAttached(void* object, int32_t attached, void* oldParent, void* newParent); // 0x82A30A78
void XuiElementData_Unlink(XuiElementData* element, int32_t destroying);                            // 0x82A3BDD8
int32_t XuiElementData_InsertChild(XuiElementData* element, void* child); // 0x82A3BF50, as the last one
void XuiElement_ReleaseRenderCache(XuiElementData* element);                                        // 0x82A3B948
int32_t XuiElementData_SetTimeline(XuiElementData* element, XuiTimelineData* timeline);             // 0x82A30F70
int32_t XuiTimeline_PlayTimeline(XuiElementData* element, int32_t start, int32_t initial, int32_t end, int32_t loop,
                                 int32_t recurse); // 0x82A310A0

// Figures: 0x04 of the instance, given a file's points.
int32_t XuiFigure_SetPoints(void* figure, const float* size, const XuiFigurePoint* points, size_t count);

// Scenes. XuiSceneCreate with flags: 1 leaves its timelines stopped and 2 has it load its resources at once.
int32_t XuiSceneCreateEx(const char16_t* basePath, const char16_t* scenePath, void* initData, void** scene,
                         uint32_t flags); // 0x82A294C0

// Focus.
void XuiFocus_Init();
void XuiFocus_Uninit();

// Resources. A whole file by its locator; the block is the caller's to XuiFree.
int32_t XuiResource_Load(const char16_t* locator, void** data, uint32_t* size);
void XuiResource_Uninit();
void XuiVisuals_Uninit();
void XuiTypefaces_Uninit();
const char16_t* XuiSkinLocator(const char16_t* prefix); // 0x82A28680, the skin's path for base paths, or null
// Joins and loads: a figure's or an image's file relative to the element's base path, or the skin's without one.
int32_t XuiImage_ComposePath(char16_t** out, void* element, const char16_t* path); // 0x82A331E8

// The classes, each set and cleared with its global.
int32_t XuiElement_Register();
int32_t XuiCanvas_Register();
int32_t XuiFigure_Register();
int32_t XuiText_Register();
int32_t XuiVisual_Register();
int32_t XuiGroup_Register();
int32_t XuiSound_Register();
int32_t XuiTransition_Register();
int32_t XuiEffects_Register();
int32_t XuiScene_Register();
void XuiEffects_Unregister();
