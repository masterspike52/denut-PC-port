#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "assets/codec.h"

namespace install
{
// One Caff's bytes, all of them big-endian as the Xbox's files are. src/core/caff.h has the format.
class Caff
{
public:
    struct Section
    {
        std::string name;
        uint32_t at; // in the Caff
        uint32_t size;
        uint32_t symbol; // 1-based symbol of the section itself, or 0
    };

    struct Symbol
    {
        uint32_t id;
        uint32_t at; // in its section
        uint32_t size;
        uint32_t section; // 1-based
    };

    bool Parse(std::vector<uint8_t> data, std::string* why);

    const std::vector<Section>& Sections() const { return sections; }
    const std::vector<Symbol>& Symbols() const { return symbols; }
    std::span<const uint8_t> SectionBytes(uint32_t section) const; // 1-based
    std::span<const uint8_t> SymbolBytes(const Symbol& symbol) const;

    // The part of a symbol id in the section, or null. An id has one symbol per section it uses.
    const Symbol* Find(uint32_t id, std::string_view section) const;
    std::vector<const Symbol*> Parts(uint32_t id) const; // all of an id's symbols
    const Symbol* SymbolAt(uint32_t section, uint32_t at) const; // the first that holds the place, or null
    // What the pointer at a place holds, the target's offset counted in its section; false for null.
    bool Pointer(uint32_t section, uint32_t at, assets::RecordSource::Target* out) const;
    std::vector<uint32_t> Pointers(uint32_t section, uint32_t at, uint32_t size) const; // where they are, in order
    // A bundle's entries name symbols by ids that skip the section's own (0x829FF110).
    uint32_t EntrySymbolId(uint32_t symbol) const;

private:
    struct Link
    {
        uint32_t section;
        uint32_t at;
        assets::RecordSource::Target target;
    };

    bool ParseLinks(std::span<const uint8_t> fixups, std::string* why);

    std::vector<uint8_t> bytes;
    std::vector<Section> sections;
    std::vector<Symbol> symbols;
    std::vector<uint32_t> byId; // indices of symbols, in order of id
    std::vector<Link> links;    // in order of place
    uint32_t ownSymbolId = 0;
};
} // namespace install
