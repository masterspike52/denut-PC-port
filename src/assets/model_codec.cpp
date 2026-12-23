#include "assets/model_codec.h"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <format>

namespace assets
{
namespace
{
constexpr uint32_t kSlotBytes = 4;

bool ReadPlace(const Json& json, uint32_t* out)
{
    const std::string& text = json.Text();
    if (json.GetKind() != Json::Kind::String || !text.starts_with("0x"))
        return false;
    const char* const end = text.data() + text.size();
    const auto result = std::from_chars(text.data() + 2, end, *out, 16);
    return result.ec == std::errc() && result.ptr == end;
}
} // namespace

ModelCodec::ModelCodec(const RecordSource& source_, std::span<const Kind> kinds_, Json* out)
    : Codec(source_, out), kinds(kinds_)
{
}

ModelCodec::ModelCodec(const Json& in, std::span<const Kind> kinds_, uint32_t size_, RecordBlob* out)
    : Codec(in, size_, out), kinds(kinds_)
{
}

const ModelCodec::Kind* ModelCodec::FindKind(std::string_view name)
{
    for (const Kind& kind : kinds)
    {
        if (kind.name == name)
            return &kind;
    }
    Fail(std::format("no kind \"{}\"", name));
    return nullptr;
}

void ModelCodec::VisitObjects(const char* name, const char* firstKind)
{
    BeginList(name);
    if (Reading())
    {
        Reach(0, firstKind, 1);
        for (size_t i = 0; i < queue.size() && Ok(); ++i)
        {
            const Found object = queue[i]; // a copy, as the queue grows
            Visit(object);
        }
        VisitPlain();
    }
    else
    {
        BuildObjects();
    }
    EndList();
}

void ModelCodec::BuildObjects()
{
    const size_t items = Ok() ? levels.back().in->Count() : 0;
    for (size_t i = 0; i < items && Ok(); ++i)
    {
        BeginItem();
        const Json* const place = Member("at");
        const Json* const type = Member("type");
        const Json* const number = Member("count");
        if (!Ok())
            return;
        uint32_t at = 0;
        uint64_t count = 0;
        if (!ReadPlace(*place, &at) || !number->GetUnsigned(&count) || count > size)
        {
            Fail("an object without a place or a count");
            return;
        }
        if (const Kind* const kind = FindKind(type->Text()))
            kind->visit(*this, at, static_cast<uint32_t>(count));
        EndItem();
    }
}

void ModelCodec::Skip(uint32_t at, uint32_t bytes)
{
    Input(at, bytes);
}

uint32_t ModelCodec::Peek(uint32_t at)
{
    const auto data = Reading() && Ok() ? source->Region(0) : std::span<const uint8_t>();
    if (at > data.size() || data.size() - at < kSlotBytes)
        return 0;
    return static_cast<uint32_t>(data[at]) << 24 | static_cast<uint32_t>(data[at + 1]) << 16 |
           static_cast<uint32_t>(data[at + 2]) << 8 | data[at + 3];
}

void ModelCodec::Reach(uint32_t at, const char* name, uint32_t count)
{
    const Kind* const kind = FindKind(name);
    if (!kind)
        return;
    if (kind->unit)
    {
        plain.push_back({kind, at, count});
        return;
    }
    const auto [it, isNew] = counts.try_emplace({at, kind}, count);
    if (isNew)
        queue.push_back({kind, at, count});
    else if (it->second != count)
        Fail(std::format("the {} at +0x{:X} has both {} items and {}", name, at, it->second, count));
}

void ModelCodec::Visit(const Found& object)
{
    BeginItem();
    if (!Ok())
        return;
    Json& item = *levels.back().out;
    item.Set("at", Json::String(std::format("0x{:08x}", object.at)));
    item.Set("type", Json::String(object.kind->name));
    item.Set("count", Json::Unsigned(object.count));
    object.kind->visit(*this, object.at, object.count);
    EndItem();
}

// Those of a kind that overlap are visited as one.
void ModelCodec::VisitPlain()
{
    std::stable_sort(plain.begin(), plain.end(), [](const Found& a, const Found& b) {
        return a.kind != b.kind ? a.kind < b.kind : a.at < b.at;
    });
    for (size_t i = 0; i < plain.size() && Ok();)
    {
        Found whole = plain[i++];
        const uint32_t unit = whole.kind->unit;
        for (; i < plain.size() && plain[i].kind == whole.kind && plain[i].at < whole.at + whole.count * unit; ++i)
        {
            const uint32_t from = plain[i].at - whole.at;
            if (from % unit)
                Fail(std::format("two {} overlap out of step at +0x{:X}", whole.kind->name, plain[i].at));
            whole.count = std::max(whole.count, from / unit + plain[i].count);
        }
        Visit(whole);
    }
}

// The word at the slot has been visited as an id: it must be a pointer, or null.
uint32_t ModelCodec::CheckLink(const char* name, uint32_t slot)
{
    if (!Ok())
        return 0;
    if (Reading())
    {
        RecordSource::Target target{};
        const bool isPointer = source->Pointer(0, slot, &target);
        const uint8_t* const word = Input(slot, kSlotBytes);
        if (!word)
            return 0;
        if (isPointer != ((word[0] | word[1] | word[2] | word[3]) != 0))
            Fail(std::format("\"{}\" at +0x{:X} isn't a pointer, or points at the asset's start", name, slot));
        else if (isPointer)
            slots.insert(slot);
        return Ok() && isPointer ? target.offset : 0;
    }
    uint32_t at;
    std::memcpy(&at, blob->bytes.data() + slot, kSlotBytes);
    if (at >= size)
        Fail(std::format("\"{}\" at +0x{:X} points past the record", name, slot));
    else if (at)
        blob->pointers.push_back(slot);
    return Ok() ? at : 0;
}

uint32_t ModelCodec::Link(const char* name, uint32_t slot)
{
    Aid(name, slot);
    return CheckLink(name, slot);
}

uint32_t ModelCodec::Object(const char* name, uint32_t slot, const char* kind, uint32_t count)
{
    const uint32_t at = Link(name, slot);
    if (at && count && Reading())
        Reach(at, kind, count);
    return at;
}

void ModelCodec::Objects(const char* name, uint32_t at, uint32_t count, const char* kind)
{
    Aids(name, at, count);
    for (uint32_t i = 0; i < count && Ok(); ++i)
    {
        const uint32_t target = CheckLink(name, at + i * kSlotBytes);
        if (target && Reading())
            Reach(target, kind, 1);
    }
}

void ModelCodec::Links(const char* name, uint32_t at, uint32_t count)
{
    Aids(name, at, count);
    for (uint32_t i = 0; i < count && Ok(); ++i)
        CheckLink(name, at + i * kSlotBytes);
}

std::string ModelCodec::Name(const char* name, uint32_t slot)
{
    if (Reading())
    {
        RecordSource::Target target;
        PointerText(name, slot);
        if (!Ok() || !source->Pointer(0, slot, &target))
            return {};
        slots.insert(slot);
        return reinterpret_cast<const char*>(source->Region(0).data() + target.offset);
    }
    const Json* const json = Member(name);
    if (!json || json->IsNull())
        return {};
    const auto it = texts.find(json->Text());
    if (it != texts.end())
    {
        if (uint8_t* const data = Output(slot, kSlotBytes))
        {
            std::memcpy(data, &it->second, kSlotBytes);
            blob->pointers.push_back(slot);
        }
        return json->Text();
    }
    PointerText(name, slot);
    if (!Ok())
        return {};
    uint32_t at;
    std::memcpy(&at, blob->bytes.data() + slot, kSlotBytes);
    texts.emplace(json->Text(), at);
    return json->Text();
}

void ModelCodec::List(const char* name, uint32_t at, uint32_t count, uint32_t stride, ItemVisitor visit)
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
} // namespace assets
