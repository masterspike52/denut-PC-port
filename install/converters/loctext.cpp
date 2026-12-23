#include <cstring>
#include <format>
#include <optional>

#include "assets/json.h"
#include "install/big_endian.h"
#include "install/converters/converters.h"

namespace install
{
namespace
{
constexpr size_t kAssetBytes = 12;       // LocTextAsset
constexpr size_t kEntryBytes = 8;        // LocTextEntry
constexpr size_t kTableHeaderBytes = 28; // "LSBL"
constexpr size_t kTextBytes = 6;         // id, then where it starts in characters
constexpr size_t kNameBytes = 8;         // id, its place in the source file, then where it starts

// The table was built for a PC, so it's little-endian. Past the end it gives zeros and ok turns false.
struct TableReader
{
    std::span<const uint8_t> data;
    bool ok = true;

    uint32_t Word(size_t at, size_t bytes)
    {
        if (at > data.size() || bytes > data.size() - at)
        {
            ok = false;
            return 0;
        }
        uint32_t value = 0;
        for (size_t i = bytes; i-- > 0;)
            value = value << 8 | data[at + i];
        return value;
    }
    uint32_t U16(size_t at) { return Word(at, 2); }
    uint32_t U32(size_t at) { return Word(at, 4); }
};

void AppendUtf8(uint32_t code, std::string* out)
{
    if (code < 0x80)
    {
        *out += static_cast<char>(code);
        return;
    }
    const int more = code < 0x800 ? 1 : code < 0x10000 ? 2 : 3;
    constexpr uint8_t kLead[] = {0, 0xC0, 0xE0, 0xF0};
    *out += static_cast<char>(kLead[more] | code >> (6 * more));
    for (int i = more - 1; i >= 0; --i)
        *out += static_cast<char>(0x80 | (code >> (6 * i) & 0x3F));
}

// UTF-16 up to its zero.
std::optional<std::string> TextAt(TableReader& table, size_t at)
{
    std::string text;
    while (uint32_t code = table.U16(at))
    {
        at += 2;
        if (code >= 0xD800 && code < 0xE000)
        {
            const uint32_t low = table.U16(at);
            at += 2;
            if (code >= 0xDC00 || low < 0xDC00 || low >= 0xE000)
                return std::nullopt;
            code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
        }
        AppendUtf8(code, &text);
    }
    return table.ok ? std::optional(text) : std::nullopt;
}

std::optional<std::string> NameAt(std::span<const uint8_t> data, size_t at)
{
    if (at >= data.size())
        return std::nullopt;
    const auto* const start = reinterpret_cast<const char*>(data.data()) + at;
    const void* const end = std::memchr(start, 0, data.size() - at);
    if (!end)
        return std::nullopt;
    return std::string(start, static_cast<const char*>(end));
}
} // namespace

// The strings by id, which is the hash of their name; "keys" are the names whose hash another name had taken.
bool ConvertLocText(const SourceAsset& asset, std::vector<Output>* out, std::string* why)
{
    const auto data = asset.Part(".data");
    *why = "a damaged text asset";
    if (data.size() < kAssetBytes)
        return false;
    const uint32_t tableAt = BigU32(&data[0]);
    const uint32_t entriesAt = BigU32(&data[4]);
    const uint32_t entryCount = BigU16(&data[8]);
    if (tableAt > data.size() || data.size() - tableAt < kTableHeaderBytes ||
        std::memcmp(&data[tableAt], "LSBL", 4) != 0)
        return false;

    TableReader table{data.subspan(tableAt)};
    const size_t texts = table.U32(12);
    const size_t names = table.U32(16);
    const size_t count = table.U32(texts + 4);
    if (count > data.size() || table.U32(names + 4) != count)
        return false;
    const size_t characters = texts + 8 + (count + 1) * kTextBytes; // one more record closes the list
    const size_t nameText = names + 8 + count * kNameBytes;

    assets::Json document = assets::Json::Object();
    document.Set("asset", assets::Json::String(std::format("0x{:08x}", asset.Id())));
    document.Set("type", assets::Json::String("loctext"));
    assets::Json& strings = document.Set("strings", assets::Json::Array());
    for (size_t i = 0; i < count; ++i)
    {
        const size_t record = texts + 8 + i * kTextBytes;
        const size_t nameRecord = names + 8 + i * kNameBytes;
        const uint32_t id = table.U16(record);
        const auto text = TextAt(table, characters + size_t{table.U32(record + 2)} * 2);
        const auto name = NameAt(table.data, nameText + table.U32(nameRecord + 4));
        if (!text || !name || table.U16(nameRecord) != id)
            return false;
        assets::Json& string = strings.Add(assets::Json::Object());
        string.Set("id", assets::Json::Unsigned(id));
        string.Set("name", assets::Json::String(*name));
        string.Set("text", assets::Json::String(*text));
    }

    if (entryCount && (entriesAt > data.size() || data.size() - entriesAt < entryCount * kEntryBytes))
        return false;
    assets::Json& keys = document.Set("keys", assets::Json::Array());
    for (uint32_t i = 0; i < entryCount; ++i)
    {
        const uint8_t* const entry = &data[entriesAt + i * kEntryBytes];
        const auto name = NameAt(data, BigU32(entry));
        if (!name)
            return false;
        assets::Json& key = keys.Add(assets::Json::Object());
        key.Set("name", assets::Json::String(*name));
        key.Set("hash", assets::Json::Unsigned(BigU16(entry + 4)));
        key.Set("id", assets::Json::Unsigned(BigU16(entry + 6)));
    }
    if (!table.ok)
        return false;
    why->clear();
    out->push_back({".json", TextBytes(document.Dump())});
    return true;
}
} // namespace install
