#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace pathengine
{
// Reads a "tok" or "xml" document one element at a time. The caller walks it: Open enters the next child of the
// element it's in, or returns false and leaves that element when there is none.
class DocumentReader
{
public:
    DocumentReader(const uint8_t* data, int32_t size, bool isXml);

    bool Open();
    void Skip(); // the rest of the element it's in, which it leaves

    std::string_view Name() const { return name; }
    bool Has(std::string_view attribute) const { return Find(attribute) != nullptr; }
    int32_t Integer(std::string_view attribute, int32_t missing = 0) const;
    float Float(std::string_view attribute) const; // decimal, or "x" and the bits in hexadecimal
    std::string_view Text(std::string_view attribute) const;

    bool Good() const { return good; }

private:
    struct Attribute
    {
        std::string_view name;
        std::string_view text;
        int32_t value;
        bool isText;
    };
    struct AttributeType
    {
        uint8_t kind;
        std::string_view name;
    };

    const Attribute* Find(std::string_view attribute) const;
    std::string_view TokenString();
    uint32_t TokenBytes(int32_t count);
    bool OpenToken();
    bool OpenXml();
    void SkipXmlSpace();
    std::string_view XmlName();

    const uint8_t* read;
    const uint8_t* end;
    bool xml;
    bool good = true;
    bool closed = false; // the xml element just opened has no children
    std::string_view name;
    std::vector<Attribute> attributes;
    std::vector<std::string_view> elementNames;
    std::vector<AttributeType> attributeTypes;
};

// A comma separated list of integers.
std::vector<int32_t> IntegerList(std::string_view text);
} // namespace pathengine
