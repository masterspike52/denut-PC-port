#include <cstring>

#include "assets/loader.h"
#include "game/asset_handlers.h"

namespace assets
{
namespace
{
constexpr uint32_t kTableHeaderBytes = 28;
constexpr uint16_t kLastId = 0xFFFF; // of the record that closes the list
constexpr char16_t kReplacement = 0xFFFD;

template <typename T>
void Append(std::vector<uint8_t>* out, T value)
{
    const auto* const bytes = reinterpret_cast<const uint8_t*>(&value);
    out->insert(out->end(), bytes, bytes + sizeof(value));
}

std::u16string ToUtf16(std::string_view text)
{
    std::u16string out;
    for (size_t i = 0; i < text.size();)
    {
        const auto lead = static_cast<uint8_t>(text[i++]);
        const int more = lead < 0x80 ? 0 : lead >= 0xF0 ? 3 : lead >= 0xE0 ? 2 : lead >= 0xC0 ? 1 : -1;
        uint32_t code = more > 0 ? lead & (0x3F >> more) : lead;
        bool good = more >= 0;
        for (int j = 0; j < more && good; ++j)
        {
            good = i < text.size() && (static_cast<uint8_t>(text[i]) & 0xC0) == 0x80;
            if (good)
                code = code << 6 | (static_cast<uint8_t>(text[i++]) & 0x3F);
        }
        if (!good || code > 0x10FFFF)
            out += kReplacement;
        else if (code < 0x10000)
            out += static_cast<char16_t>(code);
        else
        {
            out += static_cast<char16_t>(0xD800 + ((code - 0x10000) >> 10));
            out += static_cast<char16_t>(0xDC00 + ((code - 0x10000) & 0x3FF));
        }
    }
    return out;
}

bool GetU16(const Json* value, uint16_t* out)
{
    uint64_t number = 0;
    if (!value || !value->GetUnsigned(&number) || number > 0xFFFF)
        return false;
    *out = static_cast<uint16_t>(number);
    return true;
}
} // namespace

// Rebuilds the asset with offsets in it, which LocTextAsset_OnLoad turns into addresses. LocTextReader_LookUp only
// uses the table's list of strings, so the list of their names is left out.
bool LoadLocText(const InstalledFile& file, LoadedAsset* out)
{
    Json document;
    if (!file.ReadJson(&document))
        return false;
    const Json* const strings = document.Find("strings");
    const Json* const keys = document.Find("keys");
    if (!strings || !keys || strings->GetKind() != Json::Kind::Array || keys->GetKind() != Json::Kind::Array ||
        keys->Count() > 0xFFFF)
        return false;

    std::vector<LocTextEntry> entries(keys->Count());
    std::vector<uint8_t> names;
    const size_t namesAt = sizeof(LocTextAsset) + entries.size() * sizeof(LocTextEntry);
    for (size_t i = 0; i < entries.size(); ++i)
    {
        const Json& key = keys->At(i);
        const Json* const name = key.Find("name");
        if (!name || !GetU16(key.Find("hash"), &entries[i].nameHash) || !GetU16(key.Find("id"), &entries[i].stringId))
            return false;
        entries[i].name = static_cast<uint32_t>(namesAt + names.size());
        names.insert(names.end(), name->Text().begin(), name->Text().end());
        names.push_back(0);
    }

    std::vector<uint8_t> records;
    std::u16string characters;
    for (size_t i = 0; i < strings->Count(); ++i)
    {
        const Json* const text = strings->At(i).Find("text");
        uint16_t id = 0;
        if (!text || !GetU16(strings->At(i).Find("id"), &id))
            return false;
        Append(&records, id);
        Append(&records, static_cast<uint32_t>(characters.size()));
        characters += ToUtf16(text->Text());
        characters += u'\0';
    }
    Append(&records, kLastId);
    Append(&records, static_cast<uint32_t>(characters.size()));
    characters += u'\0';

    const size_t characterBytes = characters.size() * sizeof(char16_t);
    const size_t textBytes = 8 + records.size() + characterBytes;
    std::vector<uint8_t> table = {'L', 'S', 'B', 'L'};
    Append(&table, kTableHeaderBytes);
    Append(&table, uint32_t{4});
    Append(&table, kTableHeaderBytes); // where the strings start
    Append(&table, static_cast<uint32_t>(kTableHeaderBytes + textBytes)); // where the names would
    Append(&table, uint64_t{0});
    Append(&table, static_cast<uint32_t>(textBytes));
    Append(&table, static_cast<uint32_t>(strings->Count()));
    table.insert(table.end(), records.begin(), records.end());
    const auto* const first = reinterpret_cast<const uint8_t*>(characters.data());
    table.insert(table.end(), first, first + characterBytes);

    // The characters land on an even address, as the header's 28, 8 and 6 byte parts all keep them there.
    RecordBlob blob;
    const size_t tableAt = (namesAt + names.size() + 3) & ~size_t{3};
    blob.bytes.assign(tableAt + table.size(), 0);
    LocTextAsset header = {};
    header.stringTable = static_cast<uint32_t>(tableAt);
    header.entries = entries.empty() ? 0 : static_cast<uint32_t>(sizeof(LocTextAsset));
    header.entryCount = static_cast<uint16_t>(entries.size());
    std::memcpy(blob.bytes.data(), &header, sizeof(header));
    if (!entries.empty())
        std::memcpy(blob.bytes.data() + sizeof(header), entries.data(), entries.size() * sizeof(LocTextEntry));
    std::copy(names.begin(), names.end(), blob.bytes.begin() + static_cast<ptrdiff_t>(namesAt));
    std::copy(table.begin(), table.end(), blob.bytes.begin() + static_cast<ptrdiff_t>(tableAt));

    out->address = PlaceRecord(blob, 16);
    out->size = static_cast<uint32_t>(blob.bytes.size());
    return out->address != nullptr;
}
} // namespace assets
