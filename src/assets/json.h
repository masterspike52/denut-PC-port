#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace assets
{
// A JSON value. Objects keep the order they were written in, and numbers keep their text so floats read back exactly.
class Json
{
public:
    enum class Kind : uint8_t
    {
        Null,
        Bool,
        Number,
        String,
        Array,
        Object,
    };

    Json() = default;
    static Json Bool(bool value);
    static Json Unsigned(uint64_t value);
    static Json Signed(int64_t value);
    static Json Float(float value); // a string of its bits ("0x7fc00000") when it isn't finite
    static Json Number(std::string_view value); // a number as written
    static Json String(std::string_view value);
    static Json Array();
    static Json Object();

    Kind GetKind() const { return kind; }
    bool IsNull() const { return kind == Kind::Null; }

    // Each returns false when the value isn't of that type or doesn't fit it.
    bool GetBool(bool* out) const;
    bool GetUnsigned(uint64_t* out) const;
    bool GetSigned(int64_t* out) const;
    bool GetFloat(float* out) const;
    const std::string& Text() const { return text; } // a string's text, or a number's as written

    size_t Count() const { return kind == Kind::Object ? members.size() : items.size(); }
    const Json& At(size_t index) const { return items[index]; }
    const std::string& KeyAt(size_t index) const { return members[index].first; }
    const Json& ValueAt(size_t index) const { return members[index].second; }

    // Looks from *hint on first, then from the start; leaves *hint after the member found.
    const Json* Find(std::string_view key, size_t* hint = nullptr) const;

    Json& Add(Json value);                       // to an array
    Json& Set(std::string_view key, Json value); // to an object; the key must be new

    // Containers holding only plain values go on one line.
    std::string Dump() const;
    static bool Parse(std::string_view text, Json* out, std::string* why);

private:
    void DumpTo(std::string& out, int depth) const;
    bool IsFlat() const;

    Kind kind = Kind::Null;
    bool boolean = false;
    std::string text;
    std::vector<Json> items;
    std::vector<std::pair<std::string, Json>> members;
};
} // namespace assets
