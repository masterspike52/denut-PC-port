#include "install/caff.h"

#include <algorithm>
#include <cstring>
#include <tuple>

#include "install/big_endian.h"

namespace install
{
namespace
{
constexpr size_t kHeaderBytes = 120;
constexpr size_t kSectionBytes = 33;
constexpr size_t kSymbolBytes = 14;
constexpr size_t kRelocBytes = 12;

// Reads big-endian values in order; past the end it gives zeros and Ok turns false.
class Reader
{
public:
    Reader(std::span<const uint8_t> data_, size_t at_) : data(data_), at(at_) {}

    uint32_t U32()
    {
        const uint8_t* from = Take(4);
        return from ? BigU32(from) : 0;
    }
    uint8_t U8()
    {
        const uint8_t* from = Take(1);
        return from ? *from : uint8_t{0};
    }
    void Skip(uint64_t count) { Take(count); }
    bool Ok() const { return ok; }

private:
    const uint8_t* Take(uint64_t count)
    {
        if (!ok || at > data.size() || count > data.size() - at)
        {
            ok = false;
            return nullptr;
        }
        const uint8_t* const from = data.data() + at;
        at += count;
        return from;
    }

    std::span<const uint8_t> data;
    size_t at;
    bool ok = true;
};
} // namespace

bool Caff::Parse(std::vector<uint8_t> data, std::string* why)
{
    bytes = std::move(data);
    *why = "a damaged Caff";
    if (bytes.size() < kHeaderBytes || std::memcmp(bytes.data(), "CAFF", 4) != 0)
        return false;

    const std::span<const uint8_t> all(bytes);
    const uint32_t namedCount = BigU32(&bytes[0x1C]);
    const uint32_t symbolCount = BigU32(&bytes[0x20]);
    const uint32_t swapCount = BigU32(&bytes[0x24]) + BigU32(&bytes[0x34]);
    const uint32_t sectionCount = bytes[0x49];
    const uint32_t namesSize = BigU32(&bytes[0x4C]);
    const uint64_t infoSize = BigU32(&bytes[0x50 + 16]);
    const uint64_t fixupSize = BigU32(&bytes[0x64 + 16]);
    if (!(bytes[0x48] & 1) || swapCount)
    {
        *why = "a Caff that isn't plain big-endian data";
        return false;
    }
    if (kHeaderBytes + infoSize + fixupSize > bytes.size())
        return false;
    const auto info = all.subspan(kHeaderBytes, infoSize);

    const uint64_t namesAt = uint64_t{sectionCount} * kSectionBytes;
    if (namesAt + namesSize > info.size())
        return false;
    const auto names = info.subspan(namesAt, namesSize);

    uint64_t at = kHeaderBytes + infoSize + fixupSize;
    Reader sectionReader(info, 0);
    for (uint32_t i = 0; i < sectionCount; ++i)
    {
        const uint32_t name = sectionReader.U32();
        sectionReader.Skip(1); // the alignment
        const uint32_t symbol = sectionReader.U32();
        const uint32_t size = sectionReader.U32();
        sectionReader.Skip(16);
        const uint32_t storedSize = sectionReader.U32();
        if (storedSize != size)
        {
            *why = "a Caff with a packed section";
            return false;
        }
        if (name >= names.size() || at + size > bytes.size())
            return false;
        const auto nameEnd = std::find(names.begin() + name, names.end(), uint8_t{0});
        sections.push_back({std::string(names.begin() + name, nameEnd), static_cast<uint32_t>(at), size, symbol});
        at += size;
    }

    // Two sized tables sit between the names and the symbols: the symbols' names, then one no game file fills.
    Reader reader(info, namesAt + namesSize);
    if (const uint32_t size = reader.U32())
        reader.Skip(uint64_t{namedCount} * 4 + size);
    reader.Skip(reader.U32());
    if (uint64_t{symbolCount} * kSymbolBytes > info.size())
        return false;
    symbols.reserve(symbolCount);
    for (uint32_t i = 0; i < symbolCount; ++i)
    {
        Symbol symbol;
        symbol.id = reader.U32();
        symbol.at = reader.U32();
        symbol.size = reader.U32();
        symbol.section = reader.U8();
        reader.Skip(1);
        if (!reader.Ok() || !symbol.section || symbol.section > sectionCount)
            return false;
        const uint32_t room = sections[symbol.section - 1].size;
        if (symbol.at > room || symbol.size > room - symbol.at)
            return false;
        symbols.push_back(symbol);
    }
    for (const Section& section : sections)
    {
        if (section.symbol && section.symbol <= symbolCount && !ownSymbolId)
            ownSymbolId = symbols[section.symbol - 1].id;
    }

    byId.resize(symbols.size());
    for (uint32_t i = 0; i < byId.size(); ++i)
        byId[i] = i;
    std::stable_sort(byId.begin(), byId.end(), [this](uint32_t a, uint32_t b) { return symbols[a].id < symbols[b].id; });
    if (!ParseLinks(all.subspan(kHeaderBytes + infoSize, fixupSize), why))
        return false;
    why->clear();
    return true;
}

// Two groups, each its records and then the offsets of every record; the swap tables between them are empty.
bool Caff::ParseLinks(std::span<const uint8_t> fixups, std::string* why)
{
    size_t at = 0;
    for (const size_t group : {size_t{0x2C}, size_t{0x3C}})
    {
        const uint64_t recordCount = BigU32(&bytes[group]);
        const uint64_t offsetCount = BigU32(&bytes[group + 4]);
        if (recordCount * kRelocBytes + offsetCount * 4 > fixups.size() - at)
            return false;
        Reader records(fixups, at);
        Reader offsets(fixups, at + recordCount * kRelocBytes);
        at += recordCount * kRelocBytes + offsetCount * 4;

        for (uint64_t i = 0; i < recordCount; ++i)
        {
            const uint32_t from = records.U32();
            const uint32_t to = records.U32();
            const uint32_t count = records.U32();
            if (!from || from > symbols.size() || !to || to > symbols.size() || count > offsetCount)
                return false;
            const Symbol& source = symbols[from - 1];
            const Symbol& target = symbols[to - 1];
            const auto data = SectionBytes(source.section);
            const uint32_t room = sections[target.section - 1].size;
            for (uint32_t j = 0; j < count; ++j)
            {
                const uint64_t slot = uint64_t{source.at} + offsets.U32();
                if (slot + 4 > data.size())
                    return false;
                const uint64_t offset = uint64_t{target.at} + BigU32(&data[slot]);
                if (offset > room)
                {
                    *why = "a Caff with a pointer out of its section";
                    return false;
                }
                links.push_back({source.section, static_cast<uint32_t>(slot),
                                 {target.section, static_cast<uint32_t>(offset)}});
            }
        }
        if (!offsets.Ok())
            return false;
    }
    std::sort(links.begin(), links.end(),
              [](const Link& a, const Link& b) { return std::tie(a.section, a.at) < std::tie(b.section, b.at); });
    return true;
}

std::span<const uint8_t> Caff::SectionBytes(uint32_t section) const
{
    if (!section || section > sections.size())
        return {};
    return std::span(bytes).subspan(sections[section - 1].at, sections[section - 1].size);
}

std::span<const uint8_t> Caff::SymbolBytes(const Symbol& symbol) const
{
    return SectionBytes(symbol.section).subspan(symbol.at, symbol.size);
}

const Caff::Symbol* Caff::Find(uint32_t id, std::string_view section) const
{
    auto it = std::lower_bound(byId.begin(), byId.end(), id,
                               [this](uint32_t index, uint32_t value) { return symbols[index].id < value; });
    for (; it != byId.end() && symbols[*it].id == id; ++it)
    {
        if (sections[symbols[*it].section - 1].name == section)
            return &symbols[*it];
    }
    return nullptr;
}

bool Caff::Pointer(uint32_t section, uint32_t at, assets::RecordSource::Target* out) const
{
    const auto it = std::lower_bound(links.begin(), links.end(), std::tie(section, at), [](const Link& link, const auto& key) {
        return std::tie(link.section, link.at) < key;
    });
    if (it == links.end() || it->section != section || it->at != at)
        return false;
    *out = it->target;
    return true;
}

std::vector<uint32_t> Caff::Pointers(uint32_t section, uint32_t at, uint32_t size) const
{
    std::vector<uint32_t> out;
    auto it = std::lower_bound(links.begin(), links.end(), std::tie(section, at), [](const Link& link, const auto& key) {
        return std::tie(link.section, link.at) < key;
    });
    for (; it != links.end() && it->section == section && it->at - at < size; ++it)
        out.push_back(it->at);
    return out;
}

std::vector<const Caff::Symbol*> Caff::Parts(uint32_t id) const
{
    std::vector<const Symbol*> out;
    auto it = std::lower_bound(byId.begin(), byId.end(), id,
                               [this](uint32_t index, uint32_t value) { return symbols[index].id < value; });
    for (; it != byId.end() && symbols[*it].id == id; ++it)
        out.push_back(&symbols[*it]);
    return out;
}

const Caff::Symbol* Caff::SymbolAt(uint32_t section, uint32_t at) const
{
    const auto it = std::find_if(symbols.begin(), symbols.end(), [section, at](const Symbol& symbol) {
        return symbol.section == section && at >= symbol.at && at - symbol.at < symbol.size;
    });
    return it == symbols.end() ? nullptr : &*it;
}

uint32_t Caff::EntrySymbolId(uint32_t symbol) const
{
    return ownSymbolId && symbol >= ownSymbolId ? symbol + 1 : symbol;
}
} // namespace install
