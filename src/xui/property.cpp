#include <cstring>
#include <deque>
#include <mutex>
#include <string_view>

#include "xui/core.h"
#include "xui/object.h"

namespace
{
void SetNumber(XUIElementPropVal* value, uint32_t type, uint32_t number)
{
    XUIElementPropVal_Clear(value);
    value->pointer = nullptr;
    std::memcpy(&value->pointer, &number, sizeof(number));
    value->type = type;
}

// XuiPropDef::defaultValue's values, which live as long as the program.
const XUIElementPropVal* KeepDefault(const XUIElementPropVal& value)
{
    static std::deque<XUIElementPropVal> defaults;
    static std::mutex lock;
    const std::scoped_lock held(lock);
    return &defaults.emplace_back(value);
}

const void* MakeNumber(uint32_t type, uint32_t number)
{
    XUIElementPropVal value;
    XUIElementPropVal_Init(&value);
    SetNumber(&value, type, number);
    return KeepDefault(value);
}

// The definition's place in a property object's table, or null when it has no such property.
const XuiPropDef* ObjectProperty(void* object, uint32_t id)
{
    uint32_t count = 0;
    const XuiPropDef* const properties = static_cast<const XuiPropObject*>(object)->getDefinitions(&count);
    return id < count ? &properties[id] : nullptr;
}
} // namespace

// 0x821CB250
void XUIElementPropVal_Init(XUIElementPropVal* value)
{
    *value = {};
}

// 0x8226FF50
void XUIElementPropVal_Clear(XUIElementPropVal* value)
{
    if (value->type == kXuiValueString)
    {
        XuiFree(value->pointer);
        value->pointer = nullptr;
    }
    value->type = kXuiValueNone;
}

// 0x82A23C68
void XUIElementPropVal_SetBool(XUIElementPropVal* value, int32_t set)
{
    SetNumber(value, kXuiValueBool, static_cast<uint32_t>(set));
}

// 0x82A23CB0
void XUIElementPropVal_SetInt(XUIElementPropVal* value, int32_t number)
{
    SetNumber(value, kXuiValueInteger, static_cast<uint32_t>(number));
}

// 0x82A23CF8
void XUIElementPropVal_SetUint(XUIElementPropVal* value, uint32_t number)
{
    SetNumber(value, kXuiValueUnsigned, number);
}

// 0x821B8120
void XUIElementPropVal_SetFloat(XUIElementPropVal* value, float number)
{
    uint32_t bits;
    std::memcpy(&bits, &number, sizeof(bits));
    SetNumber(value, kXuiValueFloat, bits);
}

// 0x82A23D40
void XUIElementPropVal_SetColor(XUIElementPropVal* value, uint32_t colour)
{
    SetNumber(value, kXuiValueColor, colour);
}

// 0x82A23D88. Alpha, red, green and blue.
void XUIElementPropVal_SetColorARGB(XUIElementPropVal* value, uint8_t alpha, uint8_t red, uint8_t green, uint8_t blue)
{
    SetNumber(value, kXuiValueColor,
              static_cast<uint32_t>(alpha) << 24 | static_cast<uint32_t>(red) << 16 | static_cast<uint32_t>(green) << 8 |
                  blue);
}

// 0x82A23DD0
void XUIElementPropVal_SetString(XUIElementPropVal* value, const char16_t* text)
{
    char16_t* copy = nullptr;
    if (XuiClass_XuiCopyString(&copy, text) < 0)
        return;
    XUIElementPropVal_Clear(value);
    value->pointer = copy;
    value->type = kXuiValueString;
}

// 0x8226FEF8
void XUIElementPropVal_SetVector(XUIElementPropVal* value, const float* vector)
{
    float floats[3];
    std::memcpy(floats, vector, sizeof(floats));
    XUIElementPropVal_Clear(value);
    std::memcpy(value->bytes, floats, sizeof(floats));
    value->type = kXuiValueVector;
}

// 0x82A23E60
void XUIElementPropVal_SetQuaternion(XUIElementPropVal* value, const float* floats)
{
    float copy[4];
    std::memcpy(copy, floats, sizeof(copy));
    XUIElementPropVal_Clear(value);
    std::memcpy(value->bytes, copy, sizeof(copy));
    value->type = kXuiValueQuaternion;
}

// 0x8226FFA0
void XUIElementPropVal_SetObject(XUIElementPropVal* value, void* object)
{
    XUIElementPropVal_Clear(value);
    value->pointer = object;
    value->type = kXuiValueObject;
}

// 0x82A23EF8
int32_t XUIElementPropVal_Copy(XUIElementPropVal* out, const XUIElementPropVal* value)
{
    if (value->type < kXuiValueBool || value->type > kXuiValueObject)
        return kXuiErrorType;
    if (value->type == kXuiValueString)
    {
        XUIElementPropVal_SetString(out, static_cast<const char16_t*>(value->pointer));
        return kXuiOk;
    }
    const XUIElementPropVal copy = *value;
    XUIElementPropVal_Clear(out);
    *out = copy;
    return kXuiOk;
}

uint32_t XuiValue_Number(const XUIElementPropVal* value)
{
    uint32_t number;
    std::memcpy(&number, &value->pointer, sizeof(number));
    return number;
}

float XuiValue_Float(const XUIElementPropVal* value)
{
    float number;
    std::memcpy(&number, &value->pointer, sizeof(number));
    return number;
}

const float* XuiValue_Floats(const XUIElementPropVal* value)
{
    return reinterpret_cast<const float*>(value->bytes);
}

const char16_t* XuiValue_String(const XUIElementPropVal* value)
{
    return static_cast<const char16_t*>(value->pointer);
}

// 0x82A1BCC0
const void* XuiDefault_EmptyString()
{
    static const void* const value = MakeNumber(kXuiValueString, 0);
    return value;
}

// 0x82A1BD30
const void* XuiDefault_False()
{
    static const void* const value = MakeNumber(kXuiValueBool, 0);
    return value;
}

// 0x82A1BDA0
const void* XuiDefault_True()
{
    static const void* const value = MakeNumber(kXuiValueBool, 1);
    return value;
}

const void* XuiDefault_Integer(int32_t number)
{
    return MakeNumber(kXuiValueInteger, static_cast<uint32_t>(number));
}

const void* XuiDefault_Unsigned(uint32_t number)
{
    return MakeNumber(kXuiValueUnsigned, number);
}

const void* XuiDefault_Float(float number)
{
    uint32_t bits;
    std::memcpy(&bits, &number, sizeof(bits));
    return MakeNumber(kXuiValueFloat, bits);
}

const void* XuiDefault_Color(uint32_t colour)
{
    return MakeNumber(kXuiValueColor, colour);
}

const void* XuiDefault_Vector(float x, float y, float z)
{
    const float floats[3] = {x, y, z};
    XUIElementPropVal value;
    XUIElementPropVal_Init(&value);
    XUIElementPropVal_SetVector(&value, floats);
    return KeepDefault(value);
}

const void* XuiDefault_Quaternion(float x, float y, float z, float w)
{
    const float floats[4] = {x, y, z, w};
    XUIElementPropVal value;
    XUIElementPropVal_Init(&value);
    XUIElementPropVal_SetQuaternion(&value, floats);
    return KeepDefault(value);
}

// 0x821C01B8. A setter gets the caller's index, not the property's place in its table.
int32_t XuiProperty_SetAtOffset(void* instance, uint32_t index, const XuiPropDef* property, void* object,
                                const XUIElementPropVal* value)
{
    if (!instance || !property || !value)
        return kXuiErrorArgument;
    if (property->setter)
        return property->setter(index, object, value);
    if ((property->flags & kXuiPropIndexed) != 0)
        return kXuiErrorType;
    if (value->type != property->type)
        return kXuiErrorPropertyType;
    uint8_t* const place = static_cast<uint8_t*>(instance) + property->offset;
    switch (property->type)
    {
    case kXuiValueBool:
    {
        uint32_t number = XuiValue_Number(value);
        if (property->bit)
        {
            uint32_t bits;
            std::memcpy(&bits, place, sizeof(bits));
            number = number ? bits | property->bit : bits & ~property->bit;
        }
        std::memcpy(place, &number, sizeof(number));
        return kXuiOk;
    }
    case kXuiValueInteger:
    case kXuiValueUnsigned:
    case kXuiValueFloat:
    case kXuiValueColor:
        std::memcpy(place, &value->pointer, sizeof(uint32_t));
        return kXuiOk;
    case kXuiValueString:
        return XuiClass_XuiCopyString(reinterpret_cast<char16_t**>(place), XuiValue_String(value));
    case kXuiValueVector:
        std::memcpy(place, value->bytes, 3 * sizeof(float));
        return kXuiOk;
    case kXuiValueQuaternion:
        std::memcpy(place, value->bytes, 4 * sizeof(float));
        return kXuiOk;
    default:
        return kXuiErrorType;
    }
}

// 0x8226FFE8
int32_t XuiObjectGetProperty_util(void* instance, uint32_t index, const XuiPropDef* property, void* object,
                                  XUIElementPropVal* value)
{
    if (!instance || !property || !value)
        return kXuiErrorArgument;
    if (property->getter)
        return property->getter(index, object, value);
    if ((property->flags & kXuiPropIndexed) != 0)
        return kXuiErrorType;
    uint8_t* const place = static_cast<uint8_t*>(instance) + property->offset;
    switch (property->type)
    {
    case kXuiValueBool:
    case kXuiValueInteger:
    case kXuiValueUnsigned:
    case kXuiValueFloat:
    case kXuiValueColor:
    {
        uint32_t number;
        std::memcpy(&number, place, sizeof(number));
        if (property->type == kXuiValueBool && property->bit)
            number = (number & property->bit) == property->bit;
        SetNumber(value, property->type, number);
        return kXuiOk;
    }
    case kXuiValueString:
        XUIElementPropVal_SetString(value, *reinterpret_cast<const char16_t* const*>(place));
        return kXuiOk;
    case kXuiValueVector:
        XUIElementPropVal_SetVector(value, reinterpret_cast<const float*>(place));
        return kXuiOk;
    case kXuiValueQuaternion:
        XUIElementPropVal_SetQuaternion(value, reinterpret_cast<const float*>(place));
        return kXuiOk;
    case kXuiValueObject:
        XUIElementPropVal_SetObject(value, place);
        return kXuiOk;
    case kXuiValueCustom:
        XUIElementPropVal_SetObject(value, place);
        value->type = kXuiValueCustom;
        return kXuiOk;
    default:
        return kXuiErrorType;
    }
}

// 0x82A18548
int32_t XuiObject_FindPropDefById(void* object, uint32_t id, const XuiPropDef** property, XuiObjectRecord** owner)
{
    *property = nullptr;
    *owner = nullptr;
    XuiObjectRecord* record = XuiObject_RecordFromHandle(object);
    if (!record)
        return kXuiErrorNoObject;
    for (; record; record = record->base)
    {
        const XuiClassRecord* const objectClass = record->objectClass;
        if (objectClass->propertyCount && id >= objectClass->firstPropertyId && id - objectClass->firstPropertyId < objectClass->propertyCount)
        {
            *property = &objectClass->properties[id - objectClass->firstPropertyId];
            *owner = record;
            return kXuiOk;
        }
    }
    return kXuiErrorNoProperty;
}

// 0x821CB260
int32_t XuiObjectGetPropertyId(void* object, const char16_t* name, uint32_t* id)
{
    if (!name || !id)
        return kXuiErrorArgument;
    const XuiObjectRecord* const record = XuiObject_RecordFromHandle(object);
    if (!record)
        return kXuiErrorNoObject;
    for (const XuiClassRecord* objectClass = record->objectClass; objectClass; objectClass = objectClass->base)
    {
        for (uint32_t i = 0; i < objectClass->propertyCount; ++i)
        {
            if (std::u16string_view(objectClass->properties[i].name) == name)
            {
                *id = objectClass->firstPropertyId + i;
                return kXuiOk;
            }
        }
    }
    return kXuiErrorNoProperty;
}

// 0x82270150
int32_t XuiObjectGetProperty(void* object, uint32_t id, uint32_t index, XUIElementPropVal* value)
{
    const XuiPropDef* property;
    XuiObjectRecord* owner;
    const int32_t result = XuiObject_FindPropDefById(object, id, &property, &owner);
    return result < 0 ? result : XuiObjectGetProperty_util(owner->instance, index, property, owner->handle, value);
}

// 0x82A18700
int32_t XuiObjectSetProperty(void* object, uint32_t id, uint32_t index, const XUIElementPropVal* value)
{
    const XuiPropDef* property;
    XuiObjectRecord* owner;
    const int32_t result = XuiObject_FindPropDefById(object, id, &property, &owner);
    return result < 0 ? result : XuiProperty_SetAtOffset(owner->instance, index, property, owner->handle, value);
}

// A property object's ids are the places in its table; the Xbox numbers them along with the classes' own.
int32_t XuiPropObject_GetPropertyId(void* object, const char16_t* name, uint32_t* id)
{
    *id = 0;
    if (!object)
        return kXuiErrorArgument;
    uint32_t count = 0;
    const XuiPropDef* const properties = static_cast<const XuiPropObject*>(object)->getDefinitions(&count);
    for (uint32_t i = 0; i < count; ++i)
    {
        if (std::u16string_view(properties[i].name) == name)
        {
            *id = i;
            return kXuiOk;
        }
    }
    return kXuiErrorNoProperty;
}

int32_t XuiPropObject_GetProperty(void* object, uint32_t id, uint32_t index, XUIElementPropVal* value)
{
    if (!object)
        return kXuiErrorArgument;
    const XuiPropDef* const property = ObjectProperty(object, id);
    return property ? XuiObjectGetProperty_util(object, index, property, object, value) : kXuiErrorPropertyId;
}

int32_t XuiPropObject_SetProperty(void* object, uint32_t id, uint32_t index, const XUIElementPropVal* value)
{
    if (!object)
        return kXuiErrorArgument;
    const XuiPropDef* const property = ObjectProperty(object, id);
    return property ? XuiProperty_SetAtOffset(object, index, property, object, value) : kXuiErrorPropertyId;
}
