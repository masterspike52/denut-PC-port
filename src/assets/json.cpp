#include "assets/json.h"

#include <bit>
#include <charconv>
#include <cmath>

#include "core/float_text.h"

namespace assets
{
namespace
{
constexpr int kMaxDepth = 64;

void DumpString(std::string_view value, std::string& out)
{
    constexpr char kHex[] = "0123456789abcdef";
    out += '"';
    for (const char c : value)
    {
        const auto byte = static_cast<uint8_t>(c);
        if (c == '"' || c == '\\')
        {
            out += '\\';
            out += c;
        }
        else if (c == '\n')
        {
            out += "\\n";
        }
        else if (byte < 0x20)
        {
            out += "\\u00";
            out += kHex[byte >> 4];
            out += kHex[byte & 15];
        }
        else
        {
            out += c;
        }
    }
    out += '"';
}

void AppendUtf8(uint32_t c, std::string& out)
{
    if (c < 0x80)
    {
        out += static_cast<char>(c);
    }
    else if (c < 0x800)
    {
        out += static_cast<char>(0xC0 | (c >> 6));
        out += static_cast<char>(0x80 | (c & 0x3F));
    }
    else if (c < 0x10000)
    {
        out += static_cast<char>(0xE0 | (c >> 12));
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (c & 0x3F));
    }
    else
    {
        out += static_cast<char>(0xF0 | (c >> 18));
        out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (c & 0x3F));
    }
}

template <typename T>
bool ParseWhole(const std::string& text, T* out, int base = 10)
{
    const char* const end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, *out, base);
    return result.ec == std::errc() && result.ptr == end;
}
} // namespace

Json Json::Bool(bool value)
{
    Json json;
    json.kind = Kind::Bool;
    json.boolean = value;
    return json;
}

Json Json::Unsigned(uint64_t value)
{
    Json json;
    json.kind = Kind::Number;
    json.text = std::to_string(value);
    return json;
}

Json Json::Signed(int64_t value)
{
    Json json;
    json.kind = Kind::Number;
    json.text = std::to_string(value);
    return json;
}

Json Json::Float(float value)
{
    char buffer[32];
    if (!std::isfinite(value))
    {
        const auto end =
            std::to_chars(buffer, buffer + sizeof(buffer), std::bit_cast<uint32_t>(value), 16).ptr;
        return String("0x" + std::string(buffer, end));
    }
    Json json;
    json.kind = Kind::Number;
    json.text.assign(buffer, std::to_chars(buffer, buffer + sizeof(buffer), value).ptr);
    return json;
}

Json Json::Number(std::string_view value)
{
    Json json;
    json.kind = Kind::Number;
    json.text = value;
    return json;
}

Json Json::String(std::string_view value)
{
    Json json;
    json.kind = Kind::String;
    json.text = value;
    return json;
}

Json Json::Array()
{
    Json json;
    json.kind = Kind::Array;
    return json;
}

Json Json::Object()
{
    Json json;
    json.kind = Kind::Object;
    return json;
}

bool Json::GetBool(bool* out) const
{
    *out = boolean;
    return kind == Kind::Bool;
}

bool Json::GetUnsigned(uint64_t* out) const
{
    return kind == Kind::Number && ParseWhole(text, out);
}

bool Json::GetSigned(int64_t* out) const
{
    return kind == Kind::Number && ParseWhole(text, out);
}

bool Json::GetFloat(float* out) const
{
    if (kind == Kind::String && text.starts_with("0x"))
    {
        uint32_t bits = 0;
        if (!ParseWhole(text.substr(2), &bits, 16))
            return false;
        *out = std::bit_cast<float>(bits);
        return true;
    }
    if (kind != Kind::Number)
        return false;
    const char* const end = text.data() + text.size();
    const auto result = Float_FromChars(text.data(), end, out);
    return result.ec == std::errc() && result.ptr == end;
}

const Json* Json::Find(std::string_view key, size_t* hint) const
{
    const size_t start = hint && *hint < members.size() ? *hint : 0;
    for (size_t i = 0; i < members.size(); ++i)
    {
        const size_t index = (start + i) % members.size();
        if (members[index].first == key)
        {
            if (hint)
                *hint = index + 1;
            return &members[index].second;
        }
    }
    return nullptr;
}

Json& Json::Add(Json value)
{
    items.push_back(std::move(value));
    return items.back();
}

Json& Json::Set(std::string_view key, Json value)
{
    members.emplace_back(std::string(key), std::move(value));
    return members.back().second;
}

bool Json::IsFlat() const
{
    for (const Json& item : items)
    {
        if (item.kind == Kind::Array || item.kind == Kind::Object)
            return false;
    }
    for (const auto& member : members)
    {
        if (member.second.kind == Kind::Array || member.second.kind == Kind::Object)
            return false;
    }
    return true;
}

void Json::DumpTo(std::string& out, int depth) const
{
    switch (kind)
    {
    case Kind::Null:
        out += "null";
        return;
    case Kind::Bool:
        out += boolean ? "true" : "false";
        return;
    case Kind::Number:
        out += text;
        return;
    case Kind::String:
        DumpString(text, out);
        return;
    case Kind::Array:
    case Kind::Object:
        break;
    }

    const bool object = kind == Kind::Object;
    const bool flat = IsFlat();
    out += object ? '{' : '[';
    for (size_t i = 0; i < Count(); ++i)
    {
        if (i)
            out += flat ? ", " : ",";
        if (!flat)
        {
            out += '\n';
            out.append(static_cast<size_t>(depth) + 1, ' ');
        }
        if (object)
        {
            DumpString(members[i].first, out);
            out += ": ";
        }
        (object ? members[i].second : items[i]).DumpTo(out, depth + 1);
    }
    if (!flat)
    {
        out += '\n';
        out.append(static_cast<size_t>(depth), ' ');
    }
    out += object ? '}' : ']';
}

std::string Json::Dump() const
{
    std::string out;
    DumpTo(out, 0);
    out += '\n';
    return out;
}

namespace
{
class Parser
{
public:
    explicit Parser(std::string_view text_) : text(text_) {}

    bool Run(Json* out, std::string* why)
    {
        if (text.starts_with("\xEF\xBB\xBF"))
            at = 3;
        bool ok = Value(out, 0);
        SkipSpace();
        if (ok && at != text.size())
            ok = Fail("text after the value");
        if (!ok)
            *why = problem + " at byte " + std::to_string(at);
        return ok;
    }

private:
    bool Fail(const char* what)
    {
        if (problem.empty())
            problem = what;
        return false;
    }

    void SkipSpace()
    {
        while (at < text.size() && (text[at] == ' ' || text[at] == '\n' || text[at] == '\r' || text[at] == '\t'))
            ++at;
    }

    bool Take(char c)
    {
        SkipSpace();
        if (at >= text.size() || text[at] != c)
            return false;
        ++at;
        return true;
    }

    bool Word(std::string_view word)
    {
        if (text.substr(at, word.size()) != word)
            return Fail("not a value");
        at += word.size();
        return true;
    }

    bool HexDigits(uint32_t* out)
    {
        if (at + 4 > text.size())
            return Fail("a cut short escape");
        const char* const end = text.data() + at + 4;
        const auto result = std::from_chars(text.data() + at, end, *out, 16);
        if (result.ec != std::errc() || result.ptr != end)
            return Fail("a bad escape");
        at += 4;
        return true;
    }

    bool Escape(std::string& out)
    {
        if (at >= text.size())
            return Fail("a cut short escape");
        const char c = text[at++];
        switch (c)
        {
        case '"':
        case '\\':
        case '/':
            out += c;
            return true;
        case 'b':
            out += '\b';
            return true;
        case 'f':
            out += '\f';
            return true;
        case 'n':
            out += '\n';
            return true;
        case 'r':
            out += '\r';
            return true;
        case 't':
            out += '\t';
            return true;
        case 'u':
            break;
        default:
            return Fail("a bad escape");
        }

        uint32_t code = 0;
        if (!HexDigits(&code))
            return false;
        if (code >= 0xD800 && code < 0xDC00 && text.substr(at, 2) == "\\u")
        {
            at += 2;
            uint32_t low = 0;
            if (!HexDigits(&low))
                return false;
            code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
        }
        AppendUtf8(code, out);
        return true;
    }

    bool String(std::string* out)
    {
        if (!Take('"'))
            return Fail("a string expected");
        while (at < text.size())
        {
            const char c = text[at++];
            if (c == '"')
                return true;
            if (c != '\\')
                *out += c;
            else if (!Escape(*out))
                return false;
        }
        return Fail("a string without its end");
    }

    bool Number(Json* out)
    {
        const size_t start = at;
        bool whole = true;
        while (at < text.size())
        {
            const char c = text[at];
            if (c == '.' || c == 'e' || c == 'E' || c == '+')
                whole = false;
            else if (c != '-' && (c < '0' || c > '9'))
                break;
            ++at;
        }
        const std::string token(text.substr(start, at - start));
        float number = 0.0f;
        const auto result = Float_FromChars(token.data(), token.data() + token.size(), &number);
        const bool tooBig = result.ec == std::errc::result_out_of_range;
        if ((result.ec != std::errc() && !(whole && tooBig)) || result.ptr != token.data() + token.size())
            return Fail("a bad number");
        *out = Json::Number(token);
        return true;
    }

    bool Value(Json* out, int depth)
    {
        if (depth > kMaxDepth)
            return Fail("values nested too deep");
        SkipSpace();
        if (at >= text.size())
            return Fail("a value expected");
        switch (text[at])
        {
        case '{':
            return Members(out, depth);
        case '[':
            return Items(out, depth);
        case '"':
        {
            std::string string;
            if (!String(&string))
                return false;
            *out = Json::String(string);
            return true;
        }
        case 't':
            *out = Json::Bool(true);
            return Word("true");
        case 'f':
            *out = Json::Bool(false);
            return Word("false");
        case 'n':
            *out = Json();
            return Word("null");
        default:
            return Number(out);
        }
    }

    bool Members(Json* out, int depth)
    {
        *out = Json::Object();
        ++at;
        if (Take('}'))
            return true;
        do
        {
            std::string key;
            if (!String(&key))
                return false;
            if (!Take(':'))
                return Fail("a colon expected");
            if (!Value(&out->Set(key, Json()), depth + 1))
                return false;
        } while (Take(','));
        return Take('}') || Fail("a comma or the object's end expected");
    }

    bool Items(Json* out, int depth)
    {
        *out = Json::Array();
        ++at;
        if (Take(']'))
            return true;
        do
        {
            if (!Value(&out->Add(Json()), depth + 1))
                return false;
        } while (Take(','));
        return Take(']') || Fail("a comma or the array's end expected");
    }

    std::string_view text;
    size_t at = 0;
    std::string problem;
};
} // namespace

bool Json::Parse(std::string_view text, Json* out, std::string* why)
{
    return Parser(text).Run(out, why);
}
} // namespace assets
