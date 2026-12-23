#include "assets/codec.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cstring>
#include <format>

namespace assets
{
namespace
{
// A field's position while reading: its region above, its offset in it below.
constexpr uint32_t kRegionShift = 28;
constexpr uint32_t kOffsetMask = (1u << kRegionShift) - 1;
constexpr uint32_t kPointerAlignment = 16;
constexpr uint32_t kPointerBytes = 4;

std::string HexOf(std::span<const uint8_t> bytes)
{
    constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (const uint8_t byte : bytes)
    {
        out += kHex[byte >> 4];
        out += kHex[byte & 15];
    }
    return out;
}

bool BytesOf(std::string_view hex, uint8_t* out, size_t count)
{
    if (hex.size() != count * 2)
        return false;
    for (size_t i = 0; i < count; ++i)
    {
        const char* const start = hex.data() + i * 2;
        const auto result = std::from_chars(start, start + 2, out[i], 16);
        if (result.ec != std::errc() || result.ptr != start + 2)
            return false;
    }
    return true;
}

bool IsPlainText(std::span<const uint8_t> bytes)
{
    return std::all_of(bytes.begin(), bytes.end(), [](uint8_t byte) { return byte >= 0x20 && byte < 0x7F; });
}
} // namespace

Codec::Codec(const RecordSource& source_, Json* out, uint32_t id_) : source(&source_), id(id_)
{
    const auto root = source->Region(0);
    size = static_cast<uint32_t>(root.size());
    visited.assign(root.size(), false);
    *out = Json::Object();
    levels.push_back({out, nullptr, 0});
}

Codec::Codec(const Json& in, uint32_t size_, RecordBlob* out, uint32_t id_) : blob(out), size(size_), id(id_)
{
    blob->bytes.assign(size, 0);
    blob->pointers.clear();
    levels.push_back({nullptr, &in, 0});
}

void Codec::Fail(std::string_view why)
{
    if (problem.empty())
        problem = why.empty() ? "failed" : why;
}

const uint8_t* Codec::Input(uint32_t at, uint32_t bytes)
{
    if (!Ok())
        return nullptr;
    const uint32_t region = at >> kRegionShift;
    const uint32_t offset = at & kOffsetMask;
    const auto data = source->Region(region);
    if (offset > data.size() || bytes > data.size() - offset)
    {
        Fail(std::format("{} bytes at +0x{:X} of part {} run past its {}", bytes, offset, region, data.size()));
        return nullptr;
    }
    if (!region)
        std::fill_n(visited.begin() + offset, bytes, true);
    return data.data() + offset;
}

uint8_t* Codec::Output(uint32_t at, uint32_t bytes)
{
    if (!Ok())
        return nullptr;
    if (at > blob->bytes.size() || bytes > blob->bytes.size() - at)
    {
        Fail(std::format("{} bytes at +0x{:X} run past the record's {}", bytes, at, blob->bytes.size()));
        return nullptr;
    }
    return blob->bytes.data() + at;
}

const Json* Codec::Member(const char* name)
{
    if (!Ok())
        return nullptr;
    Level& level = levels.back();
    const Json* const found = level.in->Find(name, &level.next);
    if (!found)
        Fail(std::format("no \"{}\"", name));
    return found;
}

Json Codec::LoadWord(uint32_t at, uint32_t bytes, Word word, uint32_t* value)
{
    const uint8_t* const data = Input(at, bytes);
    if (!data)
        return Json();

    uint32_t bits = 0;
    for (uint32_t i = 0; i < bytes; ++i)
        bits = bits << 8 | data[i];
    *value = bits;
    switch (word)
    {
    case Word::Signed:
    {
        const uint32_t shift = 32 - bytes * 8;
        const int32_t number = static_cast<int32_t>(bits << shift) >> shift;
        *value = static_cast<uint32_t>(number);
        return Json::Signed(number);
    }
    case Word::Float:
        return Json::Float(std::bit_cast<float>(bits));
    case Word::Aid:
        return bits ? Json::String(std::format("0x{:08x}", bits)) : Json();
    case Word::Unsigned:
        break;
    }
    return Json::Unsigned(bits);
}

bool Codec::StoreWord(const Json& json, uint32_t at, uint32_t bytes, Word word, uint32_t* value)
{
    uint8_t* const data = Output(at, bytes);
    if (!data)
        return false;

    const uint32_t bitCount = bytes * 8;
    bool ok = false;
    switch (word)
    {
    case Word::Unsigned:
    {
        uint64_t number = 0;
        ok = json.GetUnsigned(&number) && number <= 0xFFFFFFFFu >> (32 - bitCount);
        *value = static_cast<uint32_t>(number);
        break;
    }
    case Word::Signed:
    {
        int64_t number = 0;
        const int64_t limit = int64_t{1} << (bitCount - 1);
        ok = json.GetSigned(&number) && number >= -limit && number < limit;
        *value = static_cast<uint32_t>(number);
        break;
    }
    case Word::Float:
    {
        float number = 0.0f;
        ok = json.GetFloat(&number);
        *value = std::bit_cast<uint32_t>(number);
        break;
    }
    case Word::Aid:
    {
        const std::string& text = json.Text();
        const char* const end = text.data() + text.size();
        *value = 0;
        if (json.IsNull())
        {
            ok = true;
        }
        else if (json.GetKind() == Json::Kind::String && text.starts_with("0x"))
        {
            const auto result = std::from_chars(text.data() + 2, end, *value, 16);
            ok = result.ec == std::errc() && result.ptr == end;
        }
        break;
    }
    }
    if (ok)
        std::memcpy(data, value, bytes); // little endian, so the low bytes come first
    return ok;
}

uint32_t Codec::Scalar(const char* name, uint32_t at, uint32_t bytes, Word word)
{
    uint32_t value = 0;
    if (Reading())
    {
        Json json = LoadWord(at, bytes, word, &value);
        if (Ok())
            levels.back().out->Set(name, std::move(json));
    }
    else if (const Json* const json = Member(name))
    {
        if (!StoreWord(*json, at, bytes, word, &value))
            Fail(std::format("\"{}\" doesn't hold a value of its type", name));
    }
    return Ok() ? value : 0;
}

void Codec::Scalars(const char* name, uint32_t at, uint32_t count, uint32_t bytes, Word word)
{
    uint32_t value = 0;
    if (Reading())
    {
        Json list = Json::Array();
        for (uint32_t i = 0; i < count && Ok(); ++i)
            list.Add(LoadWord(at + i * bytes, bytes, word, &value));
        if (Ok())
            levels.back().out->Set(name, std::move(list));
        return;
    }

    const Json* const list = Member(name);
    if (!list)
        return;
    if (list->GetKind() != Json::Kind::Array || list->Count() != count)
    {
        Fail(std::format("\"{}\" isn't a list of {}", name, count));
        return;
    }
    for (uint32_t i = 0; i < count; ++i)
    {
        if (!StoreWord(list->At(i), at + i * bytes, bytes, word, &value))
        {
            Fail(std::format("\"{}\"[{}] doesn't hold a value of its type", name, i));
            return;
        }
    }
}

uint8_t Codec::U8(const char* name, uint32_t at)
{
    return static_cast<uint8_t>(Scalar(name, at, 1, Word::Unsigned));
}

int8_t Codec::I8(const char* name, uint32_t at)
{
    return static_cast<int8_t>(Scalar(name, at, 1, Word::Signed));
}

uint16_t Codec::U16(const char* name, uint32_t at)
{
    return static_cast<uint16_t>(Scalar(name, at, 2, Word::Unsigned));
}

int16_t Codec::I16(const char* name, uint32_t at)
{
    return static_cast<int16_t>(Scalar(name, at, 2, Word::Signed));
}

uint32_t Codec::U32(const char* name, uint32_t at)
{
    return Scalar(name, at, 4, Word::Unsigned);
}

int32_t Codec::I32(const char* name, uint32_t at)
{
    return static_cast<int32_t>(Scalar(name, at, 4, Word::Signed));
}

float Codec::F32(const char* name, uint32_t at)
{
    return std::bit_cast<float>(Scalar(name, at, 4, Word::Float));
}

uint32_t Codec::Aid(const char* name, uint32_t at)
{
    return Scalar(name, at, 4, Word::Aid);
}

uint32_t Codec::Bits(const char* name, uint32_t at, uint32_t shift, uint32_t count)
{
    const uint32_t mask = 0xFFFFFFFFu >> (32 - count);
    uint32_t word = 0;
    if (Reading())
    {
        LoadWord(at, sizeof(word), Word::Unsigned, &word);
        if (!Ok())
            return 0;
        levels.back().out->Set(name, Json::Unsigned(word >> shift & mask));
        return word >> shift & mask;
    }

    const Json* const json = Member(name);
    uint8_t* const data = json ? Output(at, sizeof(word)) : nullptr;
    uint64_t value = 0;
    if (!data)
        return 0;
    if (!json->GetUnsigned(&value) || value > mask)
    {
        Fail(std::format("\"{}\" doesn't fit {} bits", name, count));
        return 0;
    }
    std::memcpy(&word, data, sizeof(word));
    word |= static_cast<uint32_t>(value) << shift;
    std::memcpy(data, &word, sizeof(word));
    return static_cast<uint32_t>(value);
}

// Bytes after the text's zero, or text that isn't plain ASCII, make the value the whole array in hex under "bytes".
std::string Codec::Text(const char* name, uint32_t at, uint32_t bytes)
{
    if (Reading())
    {
        const uint8_t* const data = Input(at, bytes);
        if (!data)
            return {};
        const std::span<const uint8_t> array(data, bytes);
        const auto end = std::find(array.begin(), array.end(), uint8_t{0});
        const auto length = static_cast<size_t>(end - array.begin());
        const bool clean = IsPlainText(array.first(length)) &&
                           std::all_of(end, array.end(), [](uint8_t byte) { return byte == 0; });
        std::string text(array.begin(), end);
        if (clean)
        {
            levels.back().out->Set(name, Json::String(text));
        }
        else
        {
            Json& json = levels.back().out->Set(name, Json::Object());
            json.Set("bytes", Json::String(HexOf(array)));
        }
        return text;
    }

    const Json* const json = Member(name);
    uint8_t* const data = json ? Output(at, bytes) : nullptr;
    if (!data)
        return {};
    if (json->GetKind() == Json::Kind::Object)
    {
        const Json* const raw = json->Find("bytes");
        if (!raw || !BytesOf(raw->Text(), data, bytes))
        {
            Fail(std::format("\"{}\" isn't {} bytes of hex", name, bytes));
            return {};
        }
        const auto* const text = reinterpret_cast<const char*>(data);
        return std::string(text, std::find(text, text + bytes, '\0'));
    }
    if (json->GetKind() != Json::Kind::String || json->Text().size() > bytes)
    {
        Fail(std::format("\"{}\" isn't text of at most {} bytes", name, bytes));
        return {};
    }
    std::memcpy(data, json->Text().data(), json->Text().size());
    return json->Text();
}

void Codec::Bytes(const char* name, uint32_t at, uint32_t bytes)
{
    if (Reading())
    {
        if (const uint8_t* const data = Input(at, bytes))
            levels.back().out->Set(name, Json::String(HexOf({data, bytes})));
        return;
    }
    const Json* const json = Member(name);
    uint8_t* const data = json ? Output(at, bytes) : nullptr;
    if (data && !BytesOf(json->Text(), data, bytes))
        Fail(std::format("\"{}\" isn't {} bytes of hex", name, bytes));
}

void Codec::U8s(const char* name, uint32_t at, uint32_t count)
{
    Scalars(name, at, count, 1, Word::Unsigned);
}

void Codec::I8s(const char* name, uint32_t at, uint32_t count)
{
    Scalars(name, at, count, 1, Word::Signed);
}

void Codec::U16s(const char* name, uint32_t at, uint32_t count)
{
    Scalars(name, at, count, 2, Word::Unsigned);
}

void Codec::I16s(const char* name, uint32_t at, uint32_t count)
{
    Scalars(name, at, count, 2, Word::Signed);
}

void Codec::U32s(const char* name, uint32_t at, uint32_t count)
{
    Scalars(name, at, count, 4, Word::Unsigned);
}

void Codec::I32s(const char* name, uint32_t at, uint32_t count)
{
    Scalars(name, at, count, 4, Word::Signed);
}

void Codec::F32s(const char* name, uint32_t at, uint32_t count)
{
    Scalars(name, at, count, 4, Word::Float);
}

void Codec::Aids(const char* name, uint32_t at, uint32_t count)
{
    Scalars(name, at, count, 4, Word::Aid);
}

void Codec::BeginRecord(const char* name)
{
    if (!Ok())
        return;
    if (Reading())
    {
        levels.push_back({&levels.back().out->Set(name, Json::Object()), nullptr, 0});
        return;
    }
    const Json* const json = Member(name);
    if (!json)
        return;
    if (json->GetKind() != Json::Kind::Object)
        Fail(std::format("\"{}\" isn't a record", name));
    else
        levels.push_back({nullptr, json, 0});
}

void Codec::EndRecord()
{
    if (Ok())
        levels.pop_back();
}

void Codec::BeginList(const char* name)
{
    if (!Ok())
        return;
    if (Reading())
    {
        levels.push_back({&levels.back().out->Set(name, Json::Array()), nullptr, 0});
        return;
    }
    const Json* const json = Member(name);
    if (!json)
        return;
    if (json->GetKind() != Json::Kind::Array)
        Fail(std::format("\"{}\" isn't a list", name));
    else
        levels.push_back({nullptr, json, 0});
}

void Codec::BeginItem()
{
    if (!Ok())
        return;
    if (Reading())
    {
        levels.push_back({&levels.back().out->Add(Json::Object()), nullptr, 0});
        return;
    }
    Level& list = levels.back();
    if (list.next >= list.in->Count())
    {
        Fail(std::format("a list ends after {} items", list.in->Count()));
        return;
    }
    const Json* const item = &list.in->At(list.next++);
    levels.push_back({nullptr, item, 0});
}

void Codec::EndItem()
{
    if (Ok())
        levels.pop_back();
}

void Codec::EndList()
{
    if (!Ok())
        return;
    const Level list = levels.back();
    levels.pop_back();
    if (!Reading() && list.next != list.in->Count())
        Fail(std::format("a list holds {} items, not {}", list.in->Count(), list.next));
}

void Codec::Record(const char* name, uint32_t at, Visitor visit)
{
    BeginRecord(name);
    if (Ok())
        visit(*this, at);
    EndRecord();
}

void Codec::List(const char* name, uint32_t at, uint32_t count, uint32_t stride, Visitor visit)
{
    BeginList(name);
    for (uint32_t i = 0; i < count && Ok(); ++i)
    {
        BeginItem();
        if (Ok())
            visit(*this, at + i * stride);
        EndItem();
    }
    EndList();
}

uint32_t Codec::BeginPointer(const char* name, uint32_t slot, uint32_t bytes)
{
    if (Reading())
    {
        const uint8_t* const data = Input(slot, kPointerBytes);
        if (!data)
            return 0;
        RecordSource::Target target;
        if (!source->Pointer(slot >> kRegionShift, slot & kOffsetMask, &target))
        {
            if (data[0] | data[1] | data[2] | data[3])
                Fail(std::format("\"{}\" holds a value but isn't a pointer", name));
            else
                levels.back().out->Set(name, Json());
            return 0;
        }
        const uint32_t at = target.region << kRegionShift | target.offset;
        if (!at)
            Fail(std::format("\"{}\" points at the asset's start", name));
        return Ok() ? at : 0;
    }

    const Json* const json = Member(name);
    if (!json || json->IsNull() || !Output(slot, kPointerBytes))
        return 0;
    const auto at = static_cast<uint32_t>((blob->bytes.size() + kPointerAlignment - 1) & ~size_t{kPointerAlignment - 1});
    blob->bytes.resize(size_t{at} + bytes);
    std::memcpy(blob->bytes.data() + slot, &at, kPointerBytes);
    blob->pointers.push_back(slot);
    return at;
}

void Codec::PointerRecord(const char* name, uint32_t slot, uint32_t bytes, Visitor visit)
{
    if (const uint32_t at = BeginPointer(name, slot, bytes))
        Record(name, at, visit);
}

void Codec::PointerList(const char* name, uint32_t slot, uint32_t count, uint32_t stride, Visitor visit)
{
    if (const uint32_t at = BeginPointer(name, slot, count * stride))
        List(name, at, count, stride, visit);
}

void Codec::PointerScalars(const char* name, uint32_t slot, uint32_t count, uint32_t bytes, Word word)
{
    if (const uint32_t at = BeginPointer(name, slot, count * bytes))
        Scalars(name, at, count, bytes, word);
}

void Codec::PointerU8s(const char* name, uint32_t slot, uint32_t count)
{
    PointerScalars(name, slot, count, 1, Word::Unsigned);
}

void Codec::PointerU16s(const char* name, uint32_t slot, uint32_t count)
{
    PointerScalars(name, slot, count, 2, Word::Unsigned);
}

void Codec::PointerU32s(const char* name, uint32_t slot, uint32_t count)
{
    PointerScalars(name, slot, count, 4, Word::Unsigned);
}

void Codec::PointerF32s(const char* name, uint32_t slot, uint32_t count)
{
    PointerScalars(name, slot, count, 4, Word::Float);
}

void Codec::PointerAids(const char* name, uint32_t slot, uint32_t count)
{
    PointerScalars(name, slot, count, 4, Word::Aid);
}

void Codec::PointerText(const char* name, uint32_t slot)
{
    if (Reading())
    {
        const uint32_t at = BeginPointer(name, slot, 0);
        if (!at)
            return;
        const auto data = source->Region(at >> kRegionShift);
        const uint32_t offset = at & kOffsetMask;
        uint32_t bytes = 0;
        while (offset + bytes < data.size() && data[offset + bytes])
            ++bytes;
        const uint8_t* const text = Input(at, bytes + 1);
        if (!text)
            return;
        if (!IsPlainText({text, bytes}))
            Fail(std::format("\"{}\" isn't plain text", name));
        else
            levels.back().out->Set(name, Json::String({reinterpret_cast<const char*>(text), bytes}));
        return;
    }

    const Json* const json = Member(name);
    if (!json || json->IsNull())
        return;
    const std::string& text = json->Text();
    if (const uint32_t at = BeginPointer(name, slot, static_cast<uint32_t>(text.size()) + 1))
        std::memcpy(blob->bytes.data() + at, text.data(), text.size());
}

void Codec::CheckCoverage()
{
    const auto root = source->Region(0);
    for (size_t i = 0; i < root.size() && Ok(); ++i)
    {
        if (!visited[i] && root[i])
            Fail(std::format("the byte at +0x{:X} is 0x{:02x}, which no field holds", i, root[i]));
    }
}
} // namespace assets
