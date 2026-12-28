#include "pathengine/document.h"

#include <bit>
#include <charconv>
#include <cstring>

#include "core/float_text.h"

namespace pathengine
{
namespace
{
// Attribute kinds of a "tok" document.
constexpr uint8_t kText = 1;
constexpr uint8_t kSigned32 = 2;
constexpr uint8_t kSigned16 = 3;
constexpr uint8_t kSigned8 = 4;
constexpr uint8_t kUnsigned32 = 5;
constexpr uint8_t kUnsigned16 = 6;
constexpr uint8_t kUnsigned8 = 7;

constexpr size_t kWideCount = 255; // from this many names on, an index takes two bytes

int32_t ParseInteger(std::string_view text)
{
    int32_t value = 0;
    std::from_chars(text.data(), text.data() + text.size(), value);
    return value;
}

bool IsSpace(uint8_t c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}
} // namespace

DocumentReader::DocumentReader(const uint8_t* data, int32_t size, bool isXml)
    : read(data)
    , end(data + (size > 0 ? size : 0))
    , xml(isXml)
{
    if (isXml)
        return;
    while (good)
    {
        const std::string_view element = TokenString();
        if (element.empty())
            break;
        elementNames.push_back(element);
    }
    while (good)
    {
        const auto kind = static_cast<uint8_t>(TokenBytes(1));
        if (!kind)
            break;
        if (kind > kUnsigned8)
            good = false;
        attributeTypes.push_back({kind, TokenString()});
    }
}

std::string_view DocumentReader::TokenString()
{
    const auto* const zero = read < end ? static_cast<const uint8_t*>(std::memchr(read, 0, static_cast<size_t>(end - read)))
                                        : nullptr;
    if (!zero)
    {
        good = false;
        return {};
    }
    const std::string_view text(reinterpret_cast<const char*>(read), static_cast<size_t>(zero - read));
    read = zero + 1;
    return text;
}

uint32_t DocumentReader::TokenBytes(int32_t count)
{
    if (end - read < count)
    {
        good = false;
        return 0;
    }
    uint32_t value = 0;
    for (int32_t i = 0; i < count; ++i)
        value |= static_cast<uint32_t>(*read++) << (8 * i);
    return value;
}

bool DocumentReader::Open()
{
    if (!good)
        return false;
    return xml ? OpenXml() : OpenToken();
}

bool DocumentReader::OpenToken()
{
    const uint32_t element = TokenBytes(elementNames.size() >= kWideCount ? 2 : 1);
    if (!element || !good)
        return false;
    if (element > elementNames.size())
    {
        good = false;
        return false;
    }
    name = elementNames[element - 1];
    attributes.clear();
    while (good)
    {
        const uint32_t index = TokenBytes(attributeTypes.size() >= kWideCount ? 2 : 1);
        if (!index)
            break;
        if (index > attributeTypes.size())
        {
            good = false;
            break;
        }
        const AttributeType& type = attributeTypes[index - 1];
        Attribute attribute{type.name, {}, 0, type.kind == kText};
        switch (type.kind)
        {
        case kText:
            attribute.text = TokenString();
            break;
        case kSigned32:
        case kUnsigned32:
            attribute.value = static_cast<int32_t>(TokenBytes(4));
            break;
        case kSigned16:
            attribute.value = static_cast<int16_t>(TokenBytes(2));
            break;
        case kUnsigned16:
            attribute.value = static_cast<int32_t>(TokenBytes(2));
            break;
        case kSigned8:
            attribute.value = static_cast<int8_t>(TokenBytes(1));
            break;
        default:
            attribute.value = static_cast<int32_t>(TokenBytes(1));
            break;
        }
        attributes.push_back(attribute);
    }
    return good;
}

void DocumentReader::SkipXmlSpace()
{
    while (read < end && IsSpace(*read))
        ++read;
}

std::string_view DocumentReader::XmlName()
{
    const uint8_t* const start = read;
    while (read < end && !IsSpace(*read) && *read != '=' && *read != '>' && *read != '/')
        ++read;
    return {reinterpret_cast<const char*>(start), static_cast<size_t>(read - start)};
}

bool DocumentReader::OpenXml()
{
    if (closed)
    {
        closed = false;
        return false;
    }
    while (true)
    {
        while (read < end && *read != '<')
            ++read;
        if (end - read < 2)
        {
            good = false;
            return false;
        }
        ++read;
        if (*read != '?' && *read != '!')
            break;
        const bool comment = end - read >= 3 && read[0] == '!' && read[1] == '-' && read[2] == '-';
        while (read < end && !(*read == '>' && (!comment || (read[-1] == '-' && read[-2] == '-'))))
            ++read;
    }
    if (*read == '/')
    {
        while (read < end && *read != '>')
            ++read;
        if (read < end)
            ++read;
        return false;
    }
    name = XmlName();
    attributes.clear();
    while (true)
    {
        SkipXmlSpace();
        if (read >= end)
        {
            good = false;
            return false;
        }
        if (*read == '/')
        {
            closed = true;
            ++read;
            continue;
        }
        if (*read == '>')
        {
            ++read;
            return true;
        }
        const std::string_view attribute = XmlName();
        SkipXmlSpace();
        if (attribute.empty() || read >= end || *read != '=')
        {
            good = false;
            return false;
        }
        ++read;
        SkipXmlSpace();
        const uint8_t quote = read < end ? *read : 0;
        if (quote != '"' && quote != '\'')
        {
            good = false;
            return false;
        }
        const uint8_t* const start = ++read;
        while (read < end && *read != quote)
            ++read;
        const std::string_view text(reinterpret_cast<const char*>(start), static_cast<size_t>(read - start));
        attributes.push_back({attribute, text, 0, true});
        if (read < end)
            ++read;
    }
}

void DocumentReader::Skip()
{
    int32_t depth = 1;
    while (good && depth)
        depth += Open() ? 1 : -1;
}

const DocumentReader::Attribute* DocumentReader::Find(std::string_view attribute) const
{
    for (const Attribute& a : attributes)
    {
        if (a.name == attribute)
            return &a;
    }
    return nullptr;
}

int32_t DocumentReader::Integer(std::string_view attribute, int32_t missing) const
{
    const Attribute* const a = Find(attribute);
    if (!a)
        return missing;
    return a->isText ? ParseInteger(a->text) : a->value;
}

float DocumentReader::Float(std::string_view attribute) const
{
    const Attribute* const a = Find(attribute);
    if (!a)
        return 0.0f;
    if (!a->isText)
        return static_cast<float>(a->value);
    const char* const first = a->text.data();
    const char* const last = first + a->text.size();
    if (!a->text.empty() && *first == 'x')
    {
        uint32_t bits = 0;
        std::from_chars(first + 1, last, bits, 16);
        return std::bit_cast<float>(bits);
    }
    float value = 0.0f;
    Float_FromChars(first, last, &value);
    return value;
}

std::string_view DocumentReader::Text(std::string_view attribute) const
{
    const Attribute* const a = Find(attribute);
    return a && a->isText ? a->text : std::string_view();
}

std::vector<int32_t> IntegerList(std::string_view text)
{
    std::vector<int32_t> values;
    while (!text.empty())
    {
        const size_t comma = text.find(',');
        values.push_back(ParseInteger(text.substr(0, comma)));
        if (comma == std::string_view::npos)
            break;
        text.remove_prefix(comma + 1);
    }
    return values;
}
} // namespace pathengine
