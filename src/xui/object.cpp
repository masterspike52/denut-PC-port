#include "xui/object.h"

#include <atomic>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <string_view>

#include "core/xmem.h"
#include "game/xui_list.h"
#include "xui/core.h"

void* g_xuiElementClass; // 0x82DA3488

namespace
{
// A handle's low half is its slot and its high half how often the slot was used; both fit the Xbox's 32 bits.
struct HandleSlot
{
    std::atomic<XuiObjectRecord*> record;
    std::atomic<uint16_t> generation;
};
constexpr uint32_t kXuiMemAttributes = 0x248E0000;
constexpr uint32_t kMaxHandles = 0xFFFF;
constexpr uint32_t kHandleBlock = 512;

HandleSlot g_handles[kMaxHandles];
uint32_t g_handleCount = 0;           // the slots made so far, dword_82DA92C0
std::deque<uint32_t> g_freeHandles;   // the slot free the longest is used first
std::recursive_mutex g_objectLock;    // stru_82DA9038

std::map<std::u16string, XuiClassRecord*, std::less<>> g_classes; // dword_82DA92D0
std::recursive_mutex g_classLock;                                 // stru_82DA9000
uint32_t g_nextPropertyId = 0;                                    // dword_82DA8FFC

XuiClassRecord* FindClass(const char16_t* name)
{
    if (!name)
        return nullptr;
    const std::scoped_lock lock(g_classLock);
    const auto found = g_classes.find(std::u16string_view(name));
    return found == g_classes.end() ? nullptr : found->second;
}

void* AllocHandle(XuiObjectRecord* record)
{
    const std::scoped_lock lock(g_objectLock);
    if (g_freeHandles.empty())
    {
        for (uint32_t i = 0; i < kHandleBlock && g_handleCount < kMaxHandles; ++i, ++g_handleCount)
        {
            g_handles[g_handleCount].generation = 1;
            g_freeHandles.push_back(g_handleCount);
        }
        if (g_freeHandles.empty())
            return nullptr;
    }
    const uint32_t slot = g_freeHandles.front();
    g_freeHandles.pop_front();
    g_handles[slot].record = record;
    const uintptr_t generation = g_handles[slot].generation.load();
    return reinterpret_cast<void*>((generation << 16) | slot);
}

void FreeHandle(void* object)
{
    const std::scoped_lock lock(g_objectLock);
    HandleSlot& slot = g_handles[reinterpret_cast<uintptr_t>(object) & 0xFFFF];
    slot.record = nullptr;
    const uint16_t next = static_cast<uint16_t>(slot.generation + 1);
    slot.generation = next ? next : uint16_t{1};
    g_freeHandles.push_back(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(object) & 0xFFFF));
}

void AddUse(XuiClassRecord* record, int32_t change)
{
    const std::scoped_lock lock(g_classLock);
    record->useCount += static_cast<uint32_t>(change);
}

// 0x82A18458
void DestroyChain(XuiObjectRecord* record)
{
    while (record)
    {
        XuiTimers_KillObject(record->handle);
        FreeHandle(record->handle);
        XuiClassRecord* const objectClass = record->objectClass;
        objectClass->destroy(record->instance);
        XuiObjectRecord* const base = record->base;
        AddUse(objectClass, -1);
        delete record;
        record = base;
    }
}

// Messages keep an object they're sent to: one destroyed meanwhile goes once the last of them is through.
struct ObjectHold
{
    explicit ObjectHold(XuiObjectRecord* object) : outer(object)
    {
        const std::scoped_lock lock(g_objectLock);
        ++outer->messageDepth;
    }
    ~ObjectHold()
    {
        bool destroy;
        {
            const std::scoped_lock lock(g_objectLock);
            destroy = --outer->messageDepth == 0 && (outer->flags & 1) != 0;
        }
        if (destroy)
            DestroyChain(outer);
    }
    ObjectHold(const ObjectHold&) = delete;
    ObjectHold& operator=(const ObjectHold&) = delete;

    XuiObjectRecord* outer;
};

int32_t SendFrom(XuiObjectRecord* record, XuiMessage* message)
{
    const ObjectHold hold(record->outer);
    int32_t result = kXuiOk;
    for (; record; record = record->base)
    {
        result = record->objectProc(record->handle, message, record->instance);
        if (result < 0 || (message->isHandled && message->id != kXmDestroy))
            break;
    }
    return result;
}

// 0x82A1EE80. Makes a class's record on its base class's; a chain starts at the existing record if that's of the class.
int32_t CreateRecord(const char16_t* className, XuiObjectRecord* derived, XuiObjectRecord* outer,
                     XuiObjectRecord* existing, XuiObjectRecord** out)
{
    *out = nullptr;
    XuiClassRecord* const objectClass = FindClass(className);
    if (!objectClass)
        return kXuiErrorNoClass;
    if (existing && existing->objectClass == objectClass)
    {
        existing->derived = derived;
        for (XuiObjectRecord* record = existing; record; record = record->base)
            record->outer = outer;
        *out = existing;
        return kXuiOk;
    }
    auto* const record = new XuiObjectRecord;
    record->handle = AllocHandle(record);
    if (!record->handle)
    {
        delete record;
        return kXuiErrorMemory;
    }
    if (!outer)
        outer = record;
    record->derived = derived;
    record->outer = outer;
    record->objectClass = objectClass;
    record->objectProc = objectClass->objectProc;
    if (objectClass->base)
    {
        const int32_t result =
            CreateRecord(objectClass->base->name.c_str(), record, outer, existing, &record->base);
        if (result < 0)
        {
            FreeHandle(record->handle);
            delete record;
            return result;
        }
    }
    const int32_t result = objectClass->create(record->handle, &record->instance);
    if (result < 0)
    {
        DestroyChain(record->base);
        FreeHandle(record->handle);
        delete record;
        return result;
    }
    AddUse(objectClass, 1);
    *out = record;
    return result;
}

void BroadcastToTree(XuiObjectRecord* element, XuiMessage* message)
{
    XuiSendMessage(element->outer->handle, message);
    const XuiElementData* const first = static_cast<const XuiElementData*>(element->instance)->firstChild;
    void* child = first ? first->object : nullptr;
    while (XuiObjectRecord* const record = XuiObject_RecordFromHandle(child))
    {
        const ObjectHold hold(record->outer);
        const XuiElementData* const next = static_cast<const XuiElementData*>(record->instance)->next;
        child = next ? next->object : nullptr;
        BroadcastToTree(record, message);
    }
}

// The start of every instance of the game's C++ classes: their message function, then the control ones' destructor.
struct CppControl
{
    virtual int32_t ObjectProc(XuiMessage* message) = 0;
    virtual int32_t HandleMessage(XuiMessage* message) = 0;
    virtual ~CppControl() = default;
};
} // namespace

// 0x82A23B40
void* XuiAlloc(size_t size)
{
    return XMemAlloc(static_cast<uint32_t>(size), kXuiMemAttributes);
}

// 0x82A23B68
void XuiFree(void* block)
{
    if (block)
        XMemFree(block, kXuiMemAttributes);
}

// 0x82A15590
int32_t XuiClass_XuiCopyString(char16_t** string, const char16_t* text)
{
    char16_t* copy = nullptr;
    if (text && *text)
    {
        const size_t size = (std::char_traits<char16_t>::length(text) + 1) * sizeof(char16_t);
        copy = static_cast<char16_t*>(XuiAlloc(size));
        if (!copy)
            return kXuiErrorMemory;
        std::memcpy(copy, text, size);
    }
    XuiFree(*string);
    *string = copy;
    return kXuiOk;
}

// 0x82A1F350
int32_t XuiRegisterClass(const XuiClassInfo* info, void** handle)
{
    if (!info || !handle || !info->name || !*info->name)
        return kXuiErrorArgument;
    if (FindClass(info->name))
        return kXuiErrorClassExists;
    if (!info->objectProc || !info->create || !info->destroy)
        return kXuiErrorArgument;
    XuiClassRecord* base = nullptr;
    if (info->baseName)
    {
        base = FindClass(info->baseName);
        if (!base)
            return kXuiErrorNoBaseClass;
        AddUse(base, 1);
    }
    auto* const record = new XuiClassRecord{};
    record->name = info->name;
    if (info->baseName)
        record->baseName = info->baseName;
    record->objectProc = info->objectProc;
    record->create = info->create;
    record->destroy = info->destroy;
    record->base = base;
    record->firstPropertyId = 0xFFFFFFFF;
    const std::scoped_lock lock(g_classLock);
    if (info->properties && info->propertyCount)
    {
        record->properties = static_cast<const XuiPropDef*>(info->properties);
        record->propertyCount = info->propertyCount;
        record->firstPropertyId = g_nextPropertyId;
        g_nextPropertyId += info->propertyCount;
    }
    g_classes.emplace(record->name, record);
    *handle = record;
    return kXuiOk;
}

// 0x82A1F5C8
int32_t XuiUnregisterClass(const char16_t* name)
{
    if (!name)
        return kXuiErrorArgument;
    const std::scoped_lock lock(g_classLock);
    const auto found = g_classes.find(std::u16string_view(name));
    if (found == g_classes.end())
        return kXuiErrorNoClass;
    XuiClassRecord* const record = found->second;
    if (record->useCount)
        return kXuiErrorClassInUse;
    if (record->base)
        --record->base->useCount;
    g_classes.erase(found);
    delete record;
    return kXuiOk;
}

int32_t XuiClass_Register(const char16_t* name, const char16_t* base,
                          int32_t (*proc)(void* object, XuiMessage* message, void* instance),
                          int32_t (*create)(void* object, void** instance), int32_t (*destroy)(void* instance),
                          const XuiPropDef* properties, uint32_t propertyCount, void** objectClass)
{
    XuiClassInfo info{};
    info.name = name;
    info.baseName = base;
    info.objectProc = proc;
    info.create = create;
    info.destroy = destroy;
    info.properties = properties;
    info.propertyCount = propertyCount;
    return XuiRegisterClass(&info, objectClass);
}

int32_t XuiClass_Unregister(const char16_t* name, void** objectClass)
{
    *objectClass = nullptr;
    return XuiUnregisterClass(name);
}

void XuiClasses_Clear()
{
    const std::scoped_lock lock(g_classLock);
    for (const auto& entry : g_classes)
        delete entry.second;
    g_classes.clear();
    g_nextPropertyId = 0;
}

// 0x822023C0
void* XuiFindClass(const char16_t* name)
{
    return FindClass(name);
}

// 0x82A15178
void* XuiClass_GetBase(void* objectClass)
{
    return objectClass ? static_cast<XuiClassRecord*>(objectClass)->base : nullptr;
}

// 0x82228F48
bool XuiClassDerivesFrom(void* objectClass, void* baseClass)
{
    const auto* record = static_cast<const XuiClassRecord*>(objectClass);
    while (record && record != baseClass)
        record = record->base;
    return record == baseClass;
}

XuiObjectRecord* XuiObject_RecordFromHandle(void* object)
{
    const auto value = reinterpret_cast<uintptr_t>(object);
    const uintptr_t slot = value & 0xFFFF;
    if (!object || slot >= kMaxHandles || value >> 32 || g_handles[slot].generation != value >> 16)
        return nullptr;
    return g_handles[slot].record;
}

// 0x82229048
bool XuiHandleIsValid(void* object)
{
    return XuiObject_RecordFromHandle(object) != nullptr;
}

// 0x82229010
void* XuiGetObjectClass(void* object)
{
    const XuiObjectRecord* const record = XuiObject_RecordFromHandle(object);
    return record ? record->objectClass : nullptr;
}

// 0x82229AD0
void* XuiGetOuter(void* object)
{
    const XuiObjectRecord* const record = XuiObject_RecordFromHandle(object);
    return record ? record->outer->handle : nullptr;
}

// 0x8223B6E8
int32_t XuiGetBaseObject(void* object, void** base)
{
    if (!base)
        return kXuiErrorArgument;
    *base = nullptr;
    const XuiObjectRecord* const record = XuiObject_RecordFromHandle(object);
    if (!record)
        return kXuiErrorNoObject;
    if (record->base)
        *base = record->base->handle;
    return kXuiOk;
}

// 0x82229B48
void* XuiGetClassObject(void* object, void* objectClass)
{
    if (!objectClass)
        return nullptr;
    const XuiObjectRecord* record = XuiObject_RecordFromHandle(object);
    while (record && record->objectClass != objectClass)
        record = record->base;
    return record ? record->handle : nullptr;
}

// 0x82229BE8
int32_t XuiCpp_InstanceFromHandle(void* object, void** instance)
{
    if (!instance)
        return kXuiErrorArgument;
    const XuiObjectRecord* const record = XuiObject_RecordFromHandle(object);
    *instance = record ? record->instance : nullptr;
    return *instance ? kXuiOk : kXuiErrorNoObject;
}

// 0x82A07970
void* XuiObject_XuiGetInstance(void* object, void* objectClass)
{
    const XuiObjectRecord* const record = XuiObject_RecordFromHandle(XuiGetClassObject(object, objectClass));
    return record ? record->instance : nullptr;
}

// 0x82A1F6B8
int32_t XuiCreateObject(const char16_t* className, void** object)
{
    if (!className || !object)
        return kXuiErrorArgument;
    *object = nullptr;
    XuiObjectRecord* record = nullptr;
    const int32_t result = CreateRecord(className, nullptr, nullptr, nullptr, &record);
    if (record)
        *object = record->handle;
    return result;
}

// 0x82A1F168
int32_t XuiObject_CreateDerived(const char16_t* className, void* object, void** derived)
{
    *derived = nullptr;
    XuiObjectRecord* const existing = XuiObject_RecordFromHandle(object);
    if (!existing)
        return kXuiErrorNoObject;
    XuiObjectRecord* record = nullptr;
    const int32_t result = CreateRecord(className, nullptr, nullptr, existing, &record);
    if (record)
        *derived = record->handle;
    return result;
}

// 0x82A1F728
void XuiDestroyObject(void* object)
{
    XuiObjectRecord* const record = XuiObject_RecordFromHandle(XuiGetOuter(object));
    if (!record || (record->flags & 1) != 0)
        return;
    XuiMessage message;
    XuiObject_XuiMessage_82A661E0(&message, kXmDestroy);
    if (XuiSendMessage(record->handle, &message) < 0)
        return;
    {
        const std::scoped_lock lock(g_objectLock);
        record->flags |= 1;
        if (record->messageDepth)
            return;
    }
    DestroyChain(record);
}

void XuiObject_DestroyAll()
{
    for (uint32_t slot = 0; slot < g_handleCount; ++slot)
    {
        XuiObjectRecord* const record = g_handles[slot].record;
        if (record)
            XuiDestroyObject(record->handle);
    }
}

// 0x82A661E0
void XuiObject_XuiMessage_82A661E0(XuiMessage* message, uint32_t id)
{
    *message = {};
    message->size = 0x14; // the Xbox's size of the part XUI knows
    message->id = id;
}

// 0x823B14E8. The data starts zeroed.
void XuiObject_XuiMessageSetData(XuiMessage* message, void* data, uint32_t size)
{
    std::memset(data, 0, size);
    message->dataSize = size;
    message->payload = data;
}

// 0x82229DB0
int32_t XuiSendMessage(void* object, XuiMessage* message)
{
    if (!message)
        return kXuiErrorArgument;
    message->isHandled = 0;
    XuiObjectRecord* const record = XuiObject_RecordFromHandle(object);
    return record ? SendFrom(record, message) : kXuiErrorNoObject;
}

// 0x82229F68
int32_t XuiSendMessage_NoCheck(void* object, XuiMessage* message)
{
    message->isHandled = 0;
    XuiObjectRecord* const record = XuiObject_RecordFromHandle(object);
    return record ? SendFrom(record->outer, message) : kXuiErrorNoObject;
}

// 0x82229D08
int32_t XuiBubbleMessage(void* object, XuiMessage* message)
{
    int32_t result = kXuiOk;
    while (object)
    {
        result = XuiSendMessage(object, message);
        if (result < 0 || message->isHandled)
            break;
        void* parent = nullptr;
        XuiElementGetParent(object, &parent);
        object = parent;
    }
    return result;
}

// 0x82A1F818
int32_t XuiBroadcastMessage(void* object, XuiMessage* message)
{
    XuiObjectRecord* const record = XuiObject_RecordFromHandle(XuiGetClassObject(object, g_xuiElementClass));
    if (!record)
        return kXuiErrorNoElement;
    const ObjectHold hold(record->outer);
    BroadcastToTree(record, message);
    return kXuiOk;
}

// 0x82229F50. The object is the instance's own.
int32_t XuiCpp_ObjectProc(void*, XuiMessage* message, void* instance)
{
    return static_cast<CppControl*>(instance)->ObjectProc(message);
}

// 0x825B9C48
int32_t XuiCppScene_DestroyInstance(void* instance)
{
    delete static_cast<UIScene*>(instance);
    return kXuiOk;
}

// 0x825B9D38
int32_t XuiCppList_DestroyInstance(void* instance)
{
    delete static_cast<XuiClassList*>(instance);
    return kXuiOk;
}

// 0x825D1148
int32_t XuiCppControl_DestroyInstance(void* instance)
{
    delete static_cast<CppControl*>(instance);
    return kXuiOk;
}
