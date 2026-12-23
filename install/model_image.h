#pragma once

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <vector>

#include "install/source_file.h"

namespace install
{
// A model's parts, shaders, textures and texts one after another as region 0 (assets/types/model_record.h), so that
// nothing of the bundle it was in is left. The words at its pointers hold their targets' places in it.
class ModelImage : public assets::RecordSource
{
public:
    enum Part
    {
        Data,
        Stream,
        Gpu,
        PartCount,
    };

    // One of its shaders. Several objects can be the same shader, but their literals and microcode are here once.
    struct Shader
    {
        bool isVertex;
        std::vector<uint8_t> header;
        std::vector<uint8_t> code; // the literals, then the microcode
        uint32_t at;               // where the code is
        std::vector<uint32_t> objects; // where the headers are
    };
    struct Texture // a record of its own, whose pixels aren't in the image
    {
        uint32_t at;
        uint32_t size;
        Target source; // in the asset
    };

    bool Build(const SourceAsset& asset, std::string* why);

    std::span<const uint8_t> Region(uint32_t region) const override;
    bool Pointer(uint32_t region, uint32_t offset, Target* out) const override;

    uint32_t Word(uint32_t at) const; // 0 past the end
    std::string Text(uint32_t at) const;
    uint32_t Chunk(uint32_t id) const; // 0 for none
    uint32_t PartAt(Part part) const { return partAt[part]; }
    uint32_t PartSize(Part part) const { return partSize[part]; }
    uint32_t RecordSize() const { return recordSize; } // up to the texts
    const std::vector<Shader>& Shaders() const { return shaders; }
    const std::vector<Texture>& Textures() const { return textures; }
    const std::map<uint32_t, uint32_t>& Slots() const { return slots; } // every pointer's place and target

private:
    struct Range
    {
        uint32_t region;
        uint32_t offset;
        uint32_t size;
        uint32_t at;
    };

    uint32_t Add(std::span<const uint8_t> bytes);
    uint32_t AddRange(const SourceAsset& asset, const SourceAsset::Place& place);
    bool PlaceOf(Target target, uint32_t* out) const;
    bool PlaceInAsset(uint32_t at, Target* out) const;
    bool Follow(const SourceAsset& asset, uint32_t at, uint32_t* out) const;
    bool AddShaders(const SourceAsset& asset, std::string* why);
    bool AddPointers(const SourceAsset& asset, std::string* why);
    bool AddTexture(const SourceAsset& asset, Target target, uint32_t* at, std::string* why);

    std::vector<uint8_t> data;
    std::map<uint32_t, uint32_t> slots;
    std::vector<Range> ranges; // the parts, then the textures
    size_t ownRanges = 0;
    uint32_t partAt[PartCount] = {};
    uint32_t partSize[PartCount] = {};
    uint32_t recordSize = 0;
    std::vector<Shader> shaders;
    std::map<uint32_t, uint32_t> codeAt; // by the place of the pointer to it
    std::vector<Texture> textures;
};
} // namespace install
