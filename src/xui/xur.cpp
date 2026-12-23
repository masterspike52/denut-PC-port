#include <array>
#include <cmath>
#include <cstring>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "libraries/xui.h"
#include "xui/core.h"
#include "xui/object.h"

namespace
{
constexpr uint32_t kFileMagic = 0x58554942; // "XUIB"
constexpr uint32_t kFileVersion = 5;
constexpr uint32_t kFileHeadWord = 12;
constexpr uint32_t kSectionStrings = 0x5354524E;     // "STRN"
constexpr uint32_t kSectionVectors = 0x56454354;     // "VECT"
constexpr uint32_t kSectionQuaternions = 0x51554154; // "QUAT"
constexpr uint32_t kSectionCustom = 0x43555354;      // "CUST"
constexpr uint32_t kSectionData = 0x44415441;        // "DATA"

constexpr uint32_t kNodeProperties = 1;
constexpr uint32_t kNodeChildren = 2;
constexpr uint32_t kNodeTimelines = 4;

// Big-endian values from a block; past its end it gives zeroes and stays failed.
struct Cursor
{
    const uint8_t* at = nullptr;
    const uint8_t* end = nullptr;
    bool failed = false;

    bool Has(size_t size) const { return static_cast<size_t>(end - at) >= size; }
    uint32_t Take(size_t size)
    {
        if (!Has(size))
        {
            failed = true;
            at = end;
            return 0;
        }
        uint32_t value = 0;
        for (; size; --size)
            value = value << 8 | *at++;
        return value;
    }
    float TakeFloat()
    {
        const uint32_t bits = Take(sizeof(uint32_t));
        float value;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }
};

// 0x82A26570. The points a timeline eases between; the three numbers are percentages.
void EaseControls(int8_t in, int8_t out, int8_t scale, float* control1, float* control2)
{
    constexpr float kQuarterTurnHalf = 0.78539819f;
    const float size = static_cast<float>(scale) * 0.01f;
    const float angle1 = (1.0f - static_cast<float>(in) * 0.01f) * kQuarterTurnHalf;
    const float angle2 = (1.0f - static_cast<float>(out) * 0.01f) * kQuarterTurnHalf;
    control1[0] = size * std::cos(angle1);
    control1[1] = size * std::sin(angle1);
    control2[0] = 1.0f - size * std::cos(angle2);
    control2[1] = 1.0f - size * std::sin(angle2);
}

class FileReader
{
public:
    int32_t Read(const uint8_t* data, size_t size, XuiXurFile* file)
    {
        const int32_t result = ReadSections(data, size);
        if (result < 0)
            return result;
        file->strings = m_strings;
        ReadObject(&file->root);
        return m_error < 0 ? m_error : m_data.failed ? kXuiErrorBadFile : kXuiOk;
    }

private:
    int32_t ReadSections(const uint8_t* data, size_t size)
    {
        Cursor head{data, data + size};
        if (head.Take(4) != kFileMagic || head.Take(4) != kFileVersion)
            return kXuiErrorBadFile;
        const uint32_t flags = head.Take(4);
        if (head.Take(2) != kFileHeadWord || head.Take(4) != size)
            return kXuiErrorBadFile;
        const uint32_t sectionCount = head.Take(2);
        if ((flags & 1) != 0)
        {
            constexpr size_t kCountsSize = 40; // how much of everything there is, for the Xbox's one block
            if (!head.Has(kCountsSize))
                return kXuiErrorBadFile;
            head.at += kCountsSize;
        }
        Cursor strings;
        for (uint32_t i = 0; i < sectionCount; ++i)
        {
            const uint32_t kind = head.Take(4);
            const uint32_t offset = head.Take(4);
            const uint32_t length = head.Take(4);
            if (head.failed || offset > size || length > size - offset)
                return kXuiErrorBadFile;
            const Cursor section{data + offset, data + offset + length};
            if (kind == kSectionStrings)
                strings = section;
            else if (kind == kSectionVectors)
                ReadFloats(section, &m_vectors);
            else if (kind == kSectionQuaternions)
                ReadFloats(section, &m_quaternions);
            else if (kind == kSectionCustom)
                m_custom = section;
            else if (kind == kSectionData)
                m_data = section;
        }
        if (!strings.at || !m_data.at)
            return kXuiErrorBadFile;
        ReadStrings(strings);
        return kXuiOk;
    }

    template <size_t Count>
    static void ReadFloats(Cursor section, std::vector<std::array<float, Count>>* out)
    {
        while (section.Has(Count * sizeof(float)))
        {
            std::array<float, Count>& entry = out->emplace_back();
            for (float& number : entry)
                number = section.TakeFloat();
        }
    }

    void ReadStrings(Cursor section)
    {
        auto strings = std::make_shared<std::vector<std::u16string>>();
        while (section.Has(sizeof(uint16_t)))
        {
            const uint32_t length = section.Take(2);
            std::u16string& text = strings->emplace_back();
            for (uint32_t i = 0; i < length && section.Has(sizeof(uint16_t)); ++i)
                text += static_cast<char16_t>(section.Take(2));
        }
        m_strings = std::move(strings);
    }

    void Fail(int32_t error)
    {
        if (m_error >= 0)
            m_error = error;
        m_data.failed = true;
        m_data.at = m_data.end;
    }

    const char16_t* ReadString()
    {
        const uint32_t index = m_data.Take(2);
        if (!index)
            return nullptr;
        if (index > m_strings->size())
        {
            Fail(kXuiErrorBadFile);
            return nullptr;
        }
        return (*m_strings)[index - 1].c_str();
    }

    uint32_t ReadPacked()
    {
        const uint32_t value = m_data.Take(1);
        return (value & 0x80) != 0 ? m_data.Take(value & 0x7F) : value;
    }

    void ReadValue(uint32_t type, XUIElementPropVal* value)
    {
        XUIElementPropVal_Init(value);
        switch (type)
        {
        case kXuiValueBool:
            XUIElementPropVal_SetBool(value, static_cast<int32_t>(m_data.Take(1)));
            break;
        case kXuiValueInteger:
            XUIElementPropVal_SetInt(value, static_cast<int32_t>(m_data.Take(4)));
            break;
        case kXuiValueUnsigned:
            XUIElementPropVal_SetUint(value, m_data.Take(4));
            break;
        case kXuiValueFloat:
            XUIElementPropVal_SetFloat(value, m_data.TakeFloat());
            break;
        case kXuiValueColor:
            XUIElementPropVal_SetColor(value, m_data.Take(4));
            break;
        case kXuiValueString:
            value->pointer = const_cast<char16_t*>(ReadString());
            value->type = kXuiValueString;
            break;
        case kXuiValueVector:
            if (const uint32_t index = m_data.Take(4); index < m_vectors.size())
                XUIElementPropVal_SetVector(value, m_vectors[index].data());
            else
                Fail(kXuiErrorBadFile);
            break;
        case kXuiValueQuaternion:
            if (const uint32_t index = m_data.Take(4); index < m_quaternions.size())
                XUIElementPropVal_SetQuaternion(value, m_quaternions[index].data());
            else
                Fail(kXuiErrorBadFile);
            break;
        default:
            Fail(kXuiErrorBadFile);
            break;
        }
    }

    // A figure's points: the size they're for, then each with its two controls.
    void ReadPoints(XuiXurProperty* property)
    {
        constexpr size_t kPointSize = 24;
        const uint32_t offset = m_data.Take(4);
        if (!m_custom.at || offset > static_cast<size_t>(m_custom.end - m_custom.at))
        {
            Fail(kXuiErrorBadFile);
            return;
        }
        Cursor block{m_custom.at + offset, m_custom.end};
        block.Take(4); // its size
        property->size[0] = block.TakeFloat();
        property->size[1] = block.TakeFloat();
        const uint32_t count = block.Take(4);
        if (block.failed || !block.Has(count * kPointSize))
        {
            Fail(kXuiErrorBadFile);
            return;
        }
        property->points.resize(count);
        for (XuiFigurePoint& point : property->points)
        {
            point.x = block.TakeFloat();
            point.y = block.TakeFloat();
            point.control1X = block.TakeFloat();
            point.control1Y = block.TakeFloat();
            point.control2X = block.TakeFloat();
            point.control2Y = block.TakeFloat();
            point.unk18 = 0;
        }
    }

    // A mask of the properties that are set, then their values. Ids start at firstId.
    void ReadProperties(const XuiPropDef* definitions, uint32_t count, uint32_t firstId,
                        std::vector<XuiXurProperty>* out)
    {
        const uint32_t maskSize = m_data.Take(1) & 7;
        const uint32_t mask = m_data.Take(maskSize);
        for (uint32_t i = 0; i < count && i < 32 && !m_data.failed; ++i)
        {
            if ((mask >> i & 1) == 0)
                continue;
            const XuiPropDef* const definition = &definitions[i];
            const uint32_t values = (definition->flags & kXuiPropIndexed) != 0 ? ReadPacked() : 1;
            for (uint32_t index = 0; index < values && !m_data.failed; ++index)
            {
                XuiXurProperty& property = out->emplace_back();
                property.property = definition;
                property.id = firstId + i;
                property.index = index;
                if (definition->type == kXuiValueObject)
                {
                    m_data.Take(2); // how many values follow
                    uint32_t childCount = 0;
                    const XuiPropDef* const children = definition->getDefinitions ? definition->getDefinitions(&childCount) : nullptr;
                    ReadProperties(children, childCount, 0, &property.children);
                }
                else if (definition->type == kXuiValueCustom)
                {
                    ReadPoints(&property);
                }
                else
                {
                    ReadValue(definition->type, &property.value);
                }
            }
        }
    }

    void ReadClassProperties(const XuiClassRecord* objectClass, std::vector<XuiXurProperty>* out)
    {
        if (objectClass->base)
            ReadClassProperties(objectClass->base, out);
        ReadProperties(objectClass->properties, objectClass->propertyCount, objectClass->firstPropertyId, out);
    }

    void ReadObject(XuiXurObject* object)
    {
        const char16_t* const name = ReadString();
        const uint32_t flags = m_data.Take(1);
        object->objectClass = static_cast<XuiClassRecord*>(XuiFindClass(name));
        if (!object->objectClass)
        {
            Fail(kXuiErrorNoClass);
            return;
        }
        if ((flags & kNodeProperties) != 0)
        {
            m_data.Take(2); // how many values follow
            ReadClassProperties(object->objectClass, &object->properties);
        }
        if ((flags & kNodeChildren) != 0)
        {
            const uint32_t count = m_data.Take(4);
            for (uint32_t i = 0; i < count && !m_data.failed; ++i)
                ReadObject(&object->children.emplace_back());
        }
        if ((flags & kNodeTimelines) != 0)
            ReadTimelines(object);
    }

    void ReadTimelines(XuiXurObject* object)
    {
        auto timelines = std::make_shared<XuiXurTimelines>();
        timelines->strings = m_strings;
        ReadNamedFrames(&timelines->frames);
        if (!object->children.empty())
        {
            const uint32_t count = m_data.Take(4);
            for (uint32_t i = 0; i < count && !m_data.failed; ++i)
                ReadTimeline(*object, &timelines->timelines.emplace_back());
        }
        object->timelines = std::move(timelines);
    }

    void ReadNamedFrames(std::vector<XuiNamedFrame>* frames)
    {
        const uint32_t count = m_data.Take(4);
        std::vector<const char16_t*> targets;
        for (uint32_t i = 0; i < count && !m_data.failed; ++i)
        {
            XuiNamedFrame& frame = frames->emplace_back();
            const char16_t* const name = ReadString();
            frame.name = name ? name : u"";
            frame.frame = static_cast<int32_t>(m_data.Take(4));
            frame.action = m_data.Take(1);
            frame.target = -1;
            targets.push_back(ReadString());
        }
        for (size_t i = 0; i < targets.size(); ++i)
        {
            XuiNamedFrame& frame = (*frames)[i];
            if (frame.action < 2 || !targets[i])
                continue;
            for (size_t target = 0; target < frames->size() && frame.target < 0; ++target)
            {
                if (std::u16string_view((*frames)[target].name) == targets[i])
                    frame.target = static_cast<int32_t>(target);
            }
        }
    }

    // An animated property is given by the class it's from, counted up from the target's, and its place there.
    bool ReadAnimatedProperty(const XuiClassRecord* objectClass, XuiXurAnimatedProperty* out)
    {
        const uint32_t head = m_data.Take(1);
        uint32_t levels = m_data.Take(1);
        uint32_t place = m_data.Take(1);
        for (; levels && objectClass; --levels)
            objectClass = objectClass->base;
        if (!objectClass || place >= objectClass->propertyCount)
            return false;
        out->property = &objectClass->properties[place];
        out->id = objectClass->firstPropertyId + place;
        for (uint32_t i = 1; i < (head & 0x7F); ++i)
        {
            uint32_t count = 0;
            const XuiPropDef* const definitions = out->property->getDefinitions ? out->property->getDefinitions(&count) : nullptr;
            place = m_data.Take(1);
            if (place >= count)
                return false;
            out->property = &definitions[place];
            out->path.push_back(place);
        }
        if ((head & 0x80) != 0)
            out->index = m_data.Take(4);
        return true;
    }

    void ReadTimeline(const XuiXurObject& object, XuiXurTimeline* timeline)
    {
        const char16_t* const target = ReadString();
        const XuiClassRecord* targetClass = nullptr;
        for (const XuiXurObject& child : object.children)
        {
            const XUIElementPropVal* const id = XuiXurObject_Property(&child, u"Id");
            if (!targetClass && target && id && id->pointer && std::u16string_view(XuiValue_String(id)) == target)
                targetClass = child.objectClass;
        }
        if (!targetClass)
        {
            Fail(kXuiErrorBadFile);
            return;
        }
        timeline->target = target;
        const uint32_t propertyCount = m_data.Take(4);
        for (uint32_t i = 0; i < propertyCount && !m_data.failed; ++i)
        {
            if (!ReadAnimatedProperty(targetClass, &timeline->properties.emplace_back()))
            {
                Fail(kXuiErrorNoProperty);
                return;
            }
        }
        const uint32_t keyframeCount = m_data.Take(4);
        for (uint32_t i = 0; i < keyframeCount && !m_data.failed; ++i)
        {
            XuiXurKeyframe& keyframe = timeline->keyframes.emplace_back();
            keyframe.frame = static_cast<int32_t>(m_data.Take(4));
            keyframe.interpolation = m_data.Take(1);
            const auto in = static_cast<int8_t>(m_data.Take(1));
            const auto out = static_cast<int8_t>(m_data.Take(1));
            const auto scale = static_cast<int8_t>(m_data.Take(1));
            EaseControls(in, out, scale, keyframe.control1, keyframe.control2);
            keyframe.values.resize(propertyCount);
            for (uint32_t p = 0; p < propertyCount; ++p)
                ReadValue(timeline->properties[p].property->type, &keyframe.values[p]);
        }
    }

    Cursor m_data;
    Cursor m_custom;
    XuiXurStrings m_strings;
    std::vector<std::array<float, 3>> m_vectors;
    std::vector<std::array<float, 4>> m_quaternions;
    int32_t m_error = kXuiOk;
};

// The object a property object's value is, or null.
void* ObjectOf(const XUIElementPropVal& value)
{
    return value.type == kXuiValueObject ? value.pointer : nullptr;
}

int32_t ApplyToPropObject(void* object, const XuiXurProperty& property)
{
    if (property.property->type != kXuiValueObject)
        return XuiPropObject_SetProperty(object, property.id, property.index, &property.value);
    XUIElementPropVal value;
    XUIElementPropVal_Init(&value);
    int32_t result = XuiPropObject_GetProperty(object, property.id, property.index, &value);
    if (result < 0)
        return result;
    void* const inner = ObjectOf(value);
    if (!inner)
        return kXuiErrorType;
    for (const XuiXurProperty& child : property.children)
    {
        result = ApplyToPropObject(inner, child);
        if (result < 0)
            return result;
    }
    return kXuiOk;
}

// 0x82A26340
int32_t ApplyProperty(void* object, const XuiXurProperty& property, const char16_t** classOverride)
{
    const uint32_t type = property.property->type;
    if (type != kXuiValueObject && type != kXuiValueCustom)
    {
        const int32_t result = XuiObjectSetProperty(object, property.id, property.index, &property.value);
        if (result >= 0 && std::u16string_view(property.property->name) == u"ClassOverride")
            *classOverride = XuiValue_String(&property.value);
        return result;
    }
    if (type == kXuiValueCustom)
        return XuiFigure_SetPoints(object, property.size, property.points.data(), property.points.size());

    XUIElementPropVal value;
    XUIElementPropVal_Init(&value);
    int32_t result = XuiObjectGetProperty(object, property.id, property.index, &value);
    if (result < 0)
        return result;
    void* const inner = ObjectOf(value);
    if (!inner)
        return kXuiErrorType;
    for (const XuiXurProperty& child : property.children)
    {
        result = ApplyToPropObject(inner, child);
        if (result < 0)
            return result;
    }
    return kXuiOk;
}

int32_t CreateTree(const XuiXurObject& node, void** out, bool play, int32_t* number);

// 0x82A28AF8, once the object exists; it may become one of a derived class.
int32_t FillObject(const XuiXurObject& node, void** object, bool play, int32_t* number)
{
    if (XuiElementData* const element = XuiElement_FromHandle(*object); element && !play)
        element->flags |= kElementNotRunning;
    const char16_t* classOverride = nullptr;
    for (const XuiXurProperty& property : node.properties)
    {
        const int32_t result = ApplyProperty(*object, property, &classOverride);
        if (result < 0)
            return result;
    }

    void* const objectClass = XuiGetObjectClass(*object);
    void* const derivedClass = classOverride ? XuiFindClass(classOverride) : nullptr;
    if (derivedClass && derivedClass != objectClass)
    {
        if (!XuiClassDerivesFrom(derivedClass, objectClass))
            return kXuiErrorNoElement;
        void* derived = nullptr;
        const int32_t result = XuiObject_CreateDerived(classOverride, *object, &derived);
        if (result < 0)
            return result;
        *object = derived;
    }

    for (const XuiXurObject& childNode : node.children)
    {
        void* child = nullptr;
        int32_t result = CreateTree(childNode, &child, play, number);
        if (result < 0)
            return result;
        XuiElementData* const element = XuiElement_FromHandle(*object);
        result = element ? XuiElementData_InsertChild(element, child) : kXuiErrorNoElement;
        if (result < 0)
        {
            XuiDestroyObject(child);
            return result;
        }
        if (XuiElementData* const childElement = XuiElement_FromHandle(child))
            childElement->loadNumber = (*number)++;
    }

    if (!node.timelines || (node.timelines->frames.empty() && node.timelines->timelines.empty()))
        return kXuiOk;
    XuiTimelineData* timeline = nullptr;
    int32_t result = XuiTimeline_Load(*object, node.timelines, &timeline);
    if (result < 0)
        return result;
    if (play)
        XuiTimeline_Play(timeline, 0, 0, -1, 1, 1);
    result = XuiElementSetTimeline(*object, timeline);
    if (result < 0)
        delete timeline;
    return result;
}

int32_t CreateTree(const XuiXurObject& node, void** out, bool play, int32_t* number)
{
    *out = nullptr;
    void* object = nullptr;
    int32_t result = XuiCreateObject(node.objectClass->name.c_str(), &object);
    if (result < 0)
        return result;
    result = FillObject(node, &object, play, number);
    if (result < 0)
    {
        XuiDestroyObject(object);
        return result;
    }
    *out = object;
    return result;
}
} // namespace

int32_t XuiXur_Read(const uint8_t* data, size_t size, std::shared_ptr<XuiXurFile>* file)
{
    auto read = std::make_shared<XuiXurFile>();
    const int32_t result = FileReader().Read(data, size, read.get());
    if (result >= 0)
        *file = std::move(read);
    return result;
}

// 0x82A45F68
int32_t XuiXur_Load(const char16_t* path, std::shared_ptr<XuiXurFile>* file)
{
    void* data = nullptr;
    uint32_t size = 0;
    int32_t result = XuiResource_Load(path, &data, &size);
    if (result < 0)
        return result;
    result = XuiXur_Read(static_cast<const uint8_t*>(data), size, file);
    XuiFree(data);
    return result;
}

// 0x82A29780
int32_t XuiLoad_XuiCreateFromNode_82A29780(XuiXurObject* node, void** object, int32_t init, int32_t play, int32_t)
{
    if (!node || !object)
        return kXuiErrorArgument;
    int32_t number = 1;
    XuiSetLoading(1);
    int32_t result = CreateTree(*node, object, play != 0, &number);
    XuiSetLoading(0);
    if (result < 0)
        return result;
    if (XuiElementData* const element = XuiElement_FromHandle(*object))
        element->loadNumber = number;
    if (init)
    {
        result = XuiElementInit(*object, nullptr);
        if (result < 0)
        {
            XuiDestroyObject(*object);
            *object = nullptr;
        }
    }
    return result;
}

// 0x82A225D8. The Xbox also puts in the texts of the language set for XUI, which the game never sets.
int32_t XuiLoadFromXur(const char16_t* path, void** object, int32_t init, uint32_t flags)
{
    if (!path || !object)
        return kXuiErrorArgument;
    *object = nullptr;
    std::shared_ptr<XuiXurFile> file;
    int32_t result = XuiXur_Load(path, &file);
    if (result < 0)
        return result;
    void* root = nullptr;
    result = XuiLoad_XuiCreateFromNode_82A29780(&file->root, &root, 0, (flags & 1) == 0, 0);
    if (result < 0)
        return result;
    result = XuiElement_SendSetBasePath(root, path);
    if (result >= 0 && init)
        result = XuiElementInit(root, nullptr);
    if (result < 0)
    {
        XuiDestroyObject(root);
        return result;
    }
    *object = root;
    return result;
}

uint32_t XuiXurObject_ChildCount(const XuiXurObject* node)
{
    return static_cast<uint32_t>(node->children.size());
}

XuiXurObject* XuiXurObject_Child(XuiXurObject* node, uint32_t index)
{
    return index < node->children.size() ? &node->children[index] : nullptr;
}

const char16_t* XuiXurObject_ClassName(const XuiXurObject* node)
{
    return node->objectClass->name.c_str();
}

const XUIElementPropVal* XuiXurObject_Property(const XuiXurObject* node, const char16_t* name)
{
    for (const XuiXurProperty& property : node->properties)
    {
        if (std::u16string_view(property.property->name) == name)
            return &property.value;
    }
    return nullptr;
}
