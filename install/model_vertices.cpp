#include "install/model_vertices.h"

#include <algorithm>
#include <string_view>

#include "assets/types/model_record.h"

// The structs read here are those of game/model_instance.h and game/draw_context.cpp. tools/assets/check_model.py does
// the same in Python, and compares what each fetch gives with the Xbox's.
namespace install
{
namespace
{
constexpr uint32_t kGraphChunk = 30;
constexpr uint32_t kPassesChunk = 10;
constexpr uint32_t kPassCount = 8;
constexpr uint32_t kOpEnd = 0x1D; // of a RenderStateProgram
constexpr uint32_t kOpDraw = 0x2E;
constexpr uint32_t kOpDrawTargets = 0x2F;

struct FormatKind
{
    ShaderFormat format;
    uint32_t bytes;
    uint32_t components;
    bool isSigned; // how every shader fetches it; floats have both set
    bool integer;
    bool hasPairs; // of 16-bit values
};
constexpr FormatKind kFormats[] = {
    {ShaderFormat_8_8_8_8, 4, 4, false, false, false},
    {ShaderFormat_2_10_10_10, 4, 4, true, false, false},
    {ShaderFormat_16_16_16_16, 8, 4, true, true, true},
    {ShaderFormat_16_16_Float, 4, 2, true, true, true},
    {ShaderFormat_16_16_16_16_Float, 8, 4, true, true, true},
    {ShaderFormat_32_32_32_Float, 12, 3, true, true, false},
};

const FormatKind* FindFormat(uint32_t format)
{
    for (const FormatKind& kind : kFormats)
    {
        if (kind.format == format)
            return &kind;
    }
    return nullptr;
}

struct Fetch
{
    ShaderVertexFetch vertex;
    uint32_t swizzle;
    bool isDeclared; // by the shader's elements
};

struct Stream
{
    uint32_t header;
    uint32_t stride;
};

class VertexReader
{
public:
    VertexReader(const ModelImage& image_, std::map<uint32_t, VertexBuffer>* buffers_, std::string* why_)
        : image(image_), buffers(*buffers_), why(why_)
    {
    }

    bool Run()
    {
        const uint32_t graph = image.Word(image.Chunk(kGraphChunk));
        const uint32_t resources = image.Word(graph + 0xFC);
        const uint32_t count = image.Word(resources + 0x2C);
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint32_t at = image.Word(resources + 0x24) + i * 0x0C;
            buffers[image.Word(image.Word(at))] = {image.Word(at + 0x04), image.Word(at + 0x08)};
        }
        return ReadShaders() && ReadItems(image.Chunk(kPassesChunk)) && ReadProgram(image.Word(graph + 0xEC)) &&
               CheckBuffers();
    }

private:
    bool Fail(std::string_view problem)
    {
        *why = problem;
        return false;
    }

    uint32_t Half(uint32_t at) const { return image.Word(at) >> 16; }

    bool ReadShaders()
    {
        for (const ModelImage::Shader& shader : image.Shaders())
        {
            if (!shader.isVertex)
                continue;
            std::vector<uint8_t> whole = shader.header;
            whole.insert(whole.end(), shader.code.begin(), shader.code.end());
            ShaderCode code;
            std::string problem;
            if (!DecodeShader(whole, &code, &problem))
                return Fail("a model's shader: " + problem);
            if (!code.bound)
                return Fail("a model with a shader that no vertex layout was bound to");
            std::vector<Fetch> fetches;
            for (size_t i = 0; i < code.instructions.size(); ++i)
            {
                const ShaderInstruction& instruction = code.instructions[i];
                if (instruction.kind != ShaderInstructionKind_VertexFetch)
                    continue;
                const bool isDeclared =
                    std::any_of(code.elements.begin(), code.elements.end(),
                                [i](const ShaderElement& element) { return element.instruction == i; });
                fetches.push_back({instruction.vertex, instruction.swizzle, isDeclared});
            }
            for (const uint32_t at : shader.objects)
                shaders[at - assets::kVertexShaderBytes] = fetches;
        }
        return true;
    }

    bool ReadItems(uint32_t passes)
    {
        for (uint32_t pass = 0; pass < kPassCount; ++pass)
        {
            const uint32_t entries = image.Word(passes + pass * 8 + 0x04);
            for (uint32_t i = 0; i < entries; ++i)
            {
                const uint32_t entry = image.Word(passes + pass * 8) + i * 0x10;
                const uint32_t items = image.Word(entry + 0x08);
                for (uint32_t j = 0; j < items; ++j)
                {
                    const uint32_t item = image.Word(entry + 0x0C) + j * 0x20;
                    const uint32_t first = image.Word(item);
                    const uint32_t morphs = image.Word(item + 0x04);
                    std::vector<Stream> targets;
                    for (uint32_t k = 0; k < image.Word(morphs); ++k)
                        targets.push_back({image.Word(morphs + 0x10 + k * 8), image.Word(morphs + 0x14 + k * 8)});
                    if (!AddDraw(image.Word(image.Word(item + 0x08)), {image.Word(first), image.Word(first + 0x04)},
                                 image.Word(morphs + 0x04), targets))
                        return false;
                }
            }
        }
        return true;
    }

    // The draws of the model's state program, some of whose shaders read more of a vertex than the items' do.
    bool ReadProgram(uint32_t program)
    {
        uint32_t at = program ? image.Word(program) : 0;
        while (at)
        {
            const uint32_t size = Half(at);
            const uint32_t op = image.Word(at) >> 8 & 0xFF;
            if (op == kOpEnd)
                break;
            if (!size)
                return Fail("a model with a state program without an end");
            if ((op == kOpDraw || op == kOpDrawTargets) && !ReadProgramDraw(at, op == kOpDrawTargets))
                return false;
            at += size;
        }
        return true;
    }

    bool ReadProgramDraw(uint32_t at, bool hasTargets)
    {
        const uint32_t table = image.Word(at + 0x08);
        const uint32_t count = hasTargets ? Half(at + 0x1C) + 1 : Half(at + 0x0C);
        std::vector<Stream> streams;
        for (uint32_t i = 0; i < count; ++i)
            streams.push_back({image.Word(table + i * 0x10 + 0x04), image.Word(table + i * 0x10)});
        // A later stream without a buffer gets one while the game runs, but no element is in it.
        if (streams.empty() || (!hasTargets && std::any_of(streams.begin() + 1, streams.end(),
                                                           [](const Stream& stream) { return stream.header != 0; })))
            return Fail("a model with a draw whose streams are of another kind");
        const Stream first = streams.front();
        streams.erase(streams.begin());
        if (!hasTargets)
            streams.clear();
        return AddDraw(image.Word(at + (hasTargets ? 0x24 : 0x14)), first, hasTargets ? Half(at + 0x1A) : 0, streams);
    }

    // Stream 0 is the first buffer, and each of the used streams after it can be any of the targets.
    bool AddDraw(uint32_t shader, const Stream& first, uint32_t used, std::span<const Stream> targets)
    {
        const uint32_t count = targets.empty() ? 0 : used;
        const auto found = shaders.find(shader);
        if (found == shaders.end())
            return Fail("a model that draws with an unknown shader");
        // What isn't declared can read a stream that isn't the model's, such as the instance's bone matrices.
        for (const Fetch& fetch : found->second)
        {
            if (fetch.vertex.stream > count && fetch.isDeclared)
                return Fail("a model with a shader that reads a stream nothing sets");
        }
        if (!AddStream(found->second, first, 0, 0))
            return false;
        for (const Stream& target : targets)
        {
            if (!AddStream(found->second, target, 1, count))
                return false;
        }
        return true;
    }

    // Adds what the shader fetches from these streams to what the buffer holds.
    bool AddStream(std::span<const Fetch> fetches, const Stream& stream, uint32_t firstStream, uint32_t lastStream)
    {
        const auto found = buffers.find(stream.header);
        if (found == buffers.end())
            return Fail("a model that draws an unknown vertex buffer");
        VertexBuffer& buffer = found->second;
        if (!stream.stride || (buffer.stride && buffer.stride != stream.stride))
            return Fail("a model with a vertex buffer of two strides or none");
        buffer.stride = stream.stride;
        for (const Fetch& fetch : fetches)
        {
            const ShaderVertexFetch& vertex = fetch.vertex;
            if (vertex.stream < firstStream || vertex.stream > lastStream)
                continue;
            const FormatKind* const kind = FindFormat(vertex.format);
            if (!kind || vertex.isSigned != kind->isSigned || vertex.integer != kind->integer || vertex.offset < 0 ||
                vertex.stride != stream.stride)
                return Fail("a model with a vertex fetch of another kind");
            for (uint32_t i = 0; i < 4; ++i)
            {
                const uint32_t component = fetch.swizzle >> i * 3 & 7;
                if (component >= kind->components && component < kFetchZero)
                    return Fail("a model with a vertex fetch of a component that isn't there");
            }
            const auto [it, isNew] = buffer.formats.try_emplace(static_cast<uint32_t>(vertex.offset), kind->format);
            if (!isNew && it->second != kind->format)
                return Fail("a model with two formats for the same vertex data");
        }
        return true;
    }

    // Bytes that nothing reads could be 16-bit values, whose order would be a guess, so there must be none.
    bool CheckBuffers()
    {
        std::map<uint32_t, uint32_t> places;
        for (const auto& [header, buffer] : buffers)
        {
            if (!buffer.size)
                continue;
            uint32_t end = 0;
            for (const auto& [offset, format] : buffer.formats)
            {
                if (offset != end)
                    return Fail("a model with vertex bytes that no shader reads, or that two values share");
                end += VertexFormatBytes(format);
            }
            if (!end || end != buffer.stride || buffer.size % end)
                return Fail("a model with vertex bytes that no shader reads");
            if (!places.try_emplace(buffer.at, header).second)
                return Fail("a model with two vertex buffers in one place");
        }
        return true;
    }

    const ModelImage& image;
    std::map<uint32_t, VertexBuffer>& buffers;
    std::string* why;
    std::map<uint32_t, std::vector<Fetch>> shaders; // by the place of the object
};
} // namespace

bool ReadVertexBuffers(const ModelImage& image, std::map<uint32_t, VertexBuffer>* out, std::string* why)
{
    return VertexReader(image, out, why).Run();
}

uint32_t VertexFormatBytes(ShaderFormat format)
{
    const FormatKind* const kind = FindFormat(format);
    return kind ? kind->bytes : 0;
}

std::vector<uint8_t> VerticesForPc(const ModelImage& image, const VertexBuffer& buffer)
{
    const auto data = image.Region(0).subspan(buffer.at, buffer.size);
    std::vector<uint8_t> out(data.begin(), data.end());
    for (size_t vertex = 0; vertex < out.size(); vertex += buffer.stride)
    {
        for (const auto& [offset, format] : buffer.formats)
        {
            const FormatKind& kind = *FindFormat(format);
            const uint32_t valueBytes = kind.hasPairs ? 2 : 4;
            uint8_t* const value = &out[vertex + offset];
            for (uint32_t i = 0; i < kind.bytes; i += valueBytes)
                std::reverse(value + i, value + i + valueBytes);
        }
    }
    return out;
}
} // namespace install
