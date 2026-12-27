#include <windows.h>

#include <d3dcompiler.h>
#include <dxc/dxcapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include "assets/json.h"
#include "render/material.h"

// Compiles model.hlsl once for every structure that the materials of the installed models have, while the game is built:
//   denut_materials <model.hlsl> <the content folder> <what to write, for the exe to have as a resource>
//       [<the Vulkan SDK's dxcompiler.dll> <a file with what to tell it, a word a line>], for Vulkan
namespace
{
using Microsoft::WRL::ComPtr;
using Bytes = std::vector<uint8_t>;
using assets::Json;
using render::MaterialStructure;

constexpr const char* kGeneralShader = "model";
constexpr const char* kVariants[] = {nullptr, "ALPHA_TEST"};

// The bundles in the order that the game comes to them, which is the order the versions get. The others come after these.
constexpr const char* kBundles[] = {
    "banjox_ui_frontend_startscreen", "banjox_ui_frontend_main",      "banjox_ui_frontend_houseinterior",
    "banjox_spiralmountain_startofgame", "banjox_spiralmountain_common", "banjox_showdowntown_common",
    "banjox_showdowntown_morning",    "banjox_showdowntown_carpark",  "banjox_nuttyacres_common",
    "banjox_nuttyacres_act1_main",    "banjox_banjoland_common",      "banjox_cpu_common",
    "banjox_worldofsport_common",     "banjox_terrorium_common"};
constexpr uint32_t kFirstBundles = 3; // the title's and the menu's

struct Version
{
    MaterialStructure structure;
    uint32_t bundle; // the first in kBundles that has it, or how many those are
    Bytes code[std::size(kVariants)];
};

struct ModelMaterials
{
    std::string asset; // its id, as the bundles write it
    std::vector<MaterialStructure> structures;
};

uint32_t WordAt(const Bytes& bytes, size_t at)
{
    uint32_t word = 0;
    if (at + sizeof(word) <= bytes.size())
        std::memcpy(&word, bytes.data() + at, sizeof(word));
    return word;
}

uint64_t NumberOf(const Json* value)
{
    uint64_t number = UINT32_MAX;
    return value && value->GetUnsigned(&number) ? number : UINT32_MAX;
}

bool ReadFile(const std::filesystem::path& path, Bytes* out)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file)
        return false;
    out->resize(static_cast<size_t>(file.tellg()));
    file.seekg(0);
    return static_cast<bool>(file.read(reinterpret_cast<char*>(out->data()), static_cast<std::streamsize>(out->size())));
}

bool ParseText(const uint8_t* text, size_t size, Json* out)
{
    std::string why;
    return Json::Parse({reinterpret_cast<const char*>(text), size}, out, &why);
}

// The materials are among the buffer views of the .glb next to the model's .json, which names them.
bool CollectMaterials(const std::filesystem::path& path, ModelMaterials* out)
{
    constexpr size_t kTextAt = 20; // after the file's header and its first chunk's
    constexpr size_t kChunkHeaderBytes = 8;
    Bytes text;
    Json model;
    if (!ReadFile(path, &text) || !ParseText(text.data(), text.size(), &model))
        return false;
    const Json* const asset = model.Find("asset");
    const Json* const shaders = model.Find("shaders");
    if (asset)
        out->asset = asset->Text();
    if (!shaders)
        return true;

    Bytes file;
    Json document;
    const size_t length = ReadFile(std::filesystem::path(path).replace_extension(".glb"), &file) ? WordAt(file, 12) : 0;
    if (!length || kTextAt + length + kChunkHeaderBytes > file.size() || !ParseText(&file[kTextAt], length, &document))
        return false;
    const Json* const views = document.Find("bufferViews");
    const size_t binary = kTextAt + length + kChunkHeaderBytes;
    for (size_t i = 0; i < shaders->Count(); ++i)
    {
        const Json* const name = shaders->At(i).Find("shader");
        const uint64_t index = NumberOf(shaders->At(i).Find("view"));
        if (!name || name->Text() != kGeneralShader)
            continue;
        if (!views || index >= views->Count())
            return false;
        const uint64_t at = binary + NumberOf(views->At(index).Find("byteOffset"));
        render::MaterialData material;
        if (NumberOf(views->At(index).Find("byteLength")) != sizeof(material) || at + sizeof(material) > file.size())
            return false;
        std::memcpy(&material, &file[at], sizeof(material));
        out->structures.push_back(render::StructureOf(material));
    }
    return true;
}

// The first of kBundles that each asset is in, counting those a bundle depends on as part of it.
std::map<std::string, uint32_t> OrderAssets(const std::filesystem::path& content)
{
    std::map<std::string, Json> bundles; // by their ids
    std::map<std::string, std::string> ids;
    std::error_code none;
    for (const auto& entry : std::filesystem::directory_iterator(content / "bundle", none))
    {
        Bytes text;
        Json bundle;
        if (!ReadFile(entry.path(), &text) || !ParseText(text.data(), text.size(), &bundle) || !bundle.Find("asset"))
            continue;
        const std::string id = bundle.Find("asset")->Text();
        ids[entry.path().stem().string()] = id;
        bundles[id] = std::move(bundle);
    }

    std::map<std::string, uint32_t> order;
    for (uint32_t i = 0; i < std::size(kBundles); ++i)
    {
        std::vector<std::string> left = {ids[kBundles[i]]};
        std::set<std::string> seen;
        while (!left.empty())
        {
            const std::string id = std::move(left.back());
            left.pop_back();
            const auto bundle = bundles.find(id);
            if (bundle == bundles.end() || !seen.insert(id).second)
                continue;
            const Json* const assets = bundle->second.Find("assets");
            const Json* const needs = bundle->second.Find("dependencies");
            for (size_t n = 0; assets && n < assets->Count(); ++n)
                order.try_emplace(assets->At(n).Text(), i);
            for (size_t n = 0; needs && n < needs->Count(); ++n)
                left.push_back(needs->At(n).Text());
        }
    }
    return order;
}

// Calls work with each number below count, on every processor but one.
template <typename Work>
void ForEach(size_t count, Work work)
{
    std::atomic<size_t> next{0};
    std::vector<std::jthread> threads;
    for (uint32_t i = 0; i < std::max(2u, std::thread::hardware_concurrency()) - 1; ++i)
    {
        threads.emplace_back(
            [&]
            {
                for (size_t at = next++; at < count; at = next++)
                    work(at);
            });
    }
}

// Dxc, which writes Vulkan's shaders. Null in what isn't for Vulkan.
struct VulkanCompiler
{
    DxcCreateInstanceProc create = nullptr;
    std::vector<std::wstring> flags;
};

bool LoadVulkanCompiler(const wchar_t* library, const wchar_t* flagsPath, VulkanCompiler* out)
{
    const HMODULE module = ::LoadLibraryW(library);
    out->create = module ? reinterpret_cast<DxcCreateInstanceProc>(::GetProcAddress(module, "DxcCreateInstance"))
                         : nullptr;
    std::wifstream file(flagsPath);
    for (std::wstring flag; file >> flag;)
        out->flags.push_back(flag);
    return out->create && !out->flags.empty();
}

// Without the names of things, which are half of it.
Bytes WithoutNames(const uint32_t* words, size_t count)
{
    constexpr size_t kHeaderWords = 5;
    constexpr uint32_t kDebugOperations[] = {2, 3, 4, 5, 6, 7, 8, 317, 330};
    std::vector<uint32_t> kept(words, words + std::min(count, kHeaderWords));
    for (size_t at = kHeaderWords; at < count;)
    {
        const uint32_t operation = words[at] & 0xFFFF;
        const size_t length = std::max(words[at] >> 16, 1u);
        if (std::ranges::find(kDebugOperations, operation) == std::end(kDebugOperations))
            kept.insert(kept.end(), words + at, words + std::min(at + length, count));
        at += length;
    }
    const auto* const bytes = reinterpret_cast<const uint8_t*>(kept.data());
    return {bytes, bytes + kept.size() * sizeof(uint32_t)};
}

struct Macro
{
    const char* name;
    std::string value;
};

// The structure's words, as material.hlsli takes them.
std::vector<Macro> MacrosOf(const MaterialStructure& structure)
{
    const auto listOf = [](const uint32_t* words, size_t count)
    {
        std::string list;
        for (size_t i = 0; i < count; ++i)
            list += std::format("{}{}u", i ? "," : "", words[i]);
        return list;
    };
    constexpr size_t kPartsAt = std::size(structure.header) - render::kMaterialParts;
    return {{"MATERIAL_HEADER", listOf(structure.header, kPartsAt)},
            {"MATERIAL_PARTS", listOf(structure.header + kPartsAt, render::kMaterialParts)},
            {"MATERIAL_READS", listOf(structure.reads[0], sizeof(structure.reads) / sizeof(uint32_t))},
            {"MATERIAL_LAYERS", listOf(structure.layers[0], sizeof(structure.layers) / sizeof(uint32_t))}};
}

bool CompileForVulkan(const VulkanCompiler& compiler, const std::wstring& path, const std::vector<Macro>& macros,
                      Bytes* out, std::string* why)
{
    *why = "dxc failed";
    ComPtr<IDxcUtils> utils;
    ComPtr<IDxcCompiler3> dxc;
    ComPtr<IDxcIncludeHandler> includes;
    ComPtr<IDxcBlobEncoding> source;
    if (FAILED(compiler.create(CLSID_DxcUtils, IID_PPV_ARGS(&utils))) ||
        FAILED(compiler.create(CLSID_DxcCompiler, IID_PPV_ARGS(&dxc))) ||
        FAILED(utils->CreateDefaultIncludeHandler(&includes)) || FAILED(utils->LoadFile(path.c_str(), nullptr, &source)))
        return false;

    std::vector<std::wstring> words = {path, L"-T", L"ps_6_0", L"-E", L"main"};
    for (const Macro& macro : macros)
    {
        const std::string text = macro.name + ("=" + macro.value);
        words.insert(words.end(), {L"-D", std::wstring(text.begin(), text.end())});
    }
    words.insert(words.end(), compiler.flags.begin(), compiler.flags.end());
    std::vector<const wchar_t*> arguments;
    for (const std::wstring& word : words)
        arguments.push_back(word.c_str());

    const DxcBuffer buffer = {source->GetBufferPointer(), source->GetBufferSize(), DXC_CP_ACP};
    ComPtr<IDxcResult> result;
    HRESULT status = E_FAIL;
    if (FAILED(dxc->Compile(&buffer, arguments.data(), static_cast<UINT32>(arguments.size()), includes.Get(),
                            IID_PPV_ARGS(&result))) ||
        FAILED(result->GetStatus(&status)))
        return false;
    ComPtr<IDxcBlob> code;
    if (FAILED(status) || FAILED(result->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&code), nullptr)) || !code)
    {
        ComPtr<IDxcBlobUtf8> messages;
        if (SUCCEEDED(result->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&messages), nullptr)) && messages)
            *why = messages->GetStringPointer();
        return false;
    }
    *out = WithoutNames(static_cast<const uint32_t*>(code->GetBufferPointer()), code->GetBufferSize() / sizeof(uint32_t));
    return true;
}

bool Compile(const VulkanCompiler& vulkan, const std::wstring& path, const MaterialStructure& structure,
             const char* variant, Bytes* out, std::string* why)
{
    std::vector<Macro> macros = MacrosOf(structure);
    if (variant)
        macros.push_back({variant, "1"});
    if (vulkan.create)
        return CompileForVulkan(vulkan, path, macros, out, why);

    std::vector<D3D_SHADER_MACRO> defines;
    for (const Macro& macro : macros)
        defines.push_back({macro.name, macro.value.c_str()});
    defines.push_back({nullptr, nullptr});
    ComPtr<ID3DBlob> code;
    ComPtr<ID3DBlob> messages;
    const HRESULT result =
        D3DCompileFromFile(path.c_str(), defines.data(), D3D_COMPILE_STANDARD_FILE_INCLUDE, "main", "ps_5_0",
                           D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_WARNINGS_ARE_ERRORS, 0, &code, &messages);
    if (FAILED(result))
    {
        *why = messages ? static_cast<const char*>(messages->GetBufferPointer()) : "the compiler failed";
        return false;
    }
    const auto* const bytes = static_cast<const uint8_t*>(code->GetBufferPointer());
    out->assign(bytes, bytes + code->GetBufferSize());
    return true;
}

bool Fail(const std::string& why)
{
    std::fprintf(stderr, "denut_materials: error: %s\n", why.c_str());
    return false;
}

bool FindVersions(const std::filesystem::path& content, std::vector<Version>* out)
{
    std::vector<std::filesystem::path> models;
    std::error_code none; // without the content there are no versions, and the game draws everything the slow way
    for (const auto& entry : std::filesystem::directory_iterator(content / "model", none))
    {
        if (entry.path().extension() == ".json")
            models.push_back(entry.path());
    }
    std::vector<ModelMaterials> found(models.size());
    std::atomic<size_t> damaged{models.size()};
    ForEach(models.size(),
            [&](size_t i)
            {
                if (!CollectMaterials(models[i], &found[i]))
                    damaged = i;
            });
    if (damaged < models.size())
        return Fail("a damaged model: " + models[damaged].string());

    const std::map<std::string, uint32_t> order = OrderAssets(content);
    std::map<uint64_t, Version> versions;
    for (const ModelMaterials& model : found)
    {
        const auto place = order.find(model.asset);
        const uint32_t bundle = place == order.end() ? static_cast<uint32_t>(std::size(kBundles)) : place->second;
        for (const MaterialStructure& structure : model.structures)
        {
            Version& version = versions.try_emplace(render::HashOf(structure), Version{structure, bundle, {}}).first->second;
            if (version.structure != structure)
                return Fail("two materials with the same hash");
            version.bundle = std::min(version.bundle, bundle);
        }
    }
    for (auto& [hash, version] : versions)
        out->push_back(std::move(version));
    std::ranges::stable_sort(*out, {}, &Version::bundle);
    return true;
}

bool CompileVersions(const VulkanCompiler& vulkan, const std::wstring& path, std::vector<Version>* versions)
{
    std::mutex mutex;
    std::set<std::string> problems;
    ForEach(versions->size() * std::size(kVariants),
            [&](size_t i)
            {
                Version& version = (*versions)[i / std::size(kVariants)];
                const size_t variant = i % std::size(kVariants);
                std::string why;
                if (Compile(vulkan, path, version.structure, kVariants[variant], &version.code[variant], &why))
                    return;
                const std::lock_guard lock(mutex);
                problems.insert(why);
            });
    for (const std::string& why : problems)
        Fail(why);
    return problems.empty();
}

// Versions often come out the same, so each bytecode is there once.
bool Write(const std::filesystem::path& path, const std::vector<Version>& versions)
{
    const size_t start = sizeof(render::MaterialShadersHeader) + versions.size() * sizeof(render::MaterialShader);
    std::vector<render::MaterialShader> table;
    std::map<Bytes, uint32_t> places;
    Bytes code;
    const auto place = [&](const Bytes& bytes)
    {
        const auto [found, added] = places.try_emplace(bytes, static_cast<uint32_t>(start + code.size()));
        if (added)
            code.insert(code.end(), bytes.begin(), bytes.end());
        return found->second;
    };
    for (const Version& version : versions)
    {
        table.push_back({render::HashOf(version.structure), place(version.code[0]),
                         static_cast<uint32_t>(version.code[0].size()), place(version.code[1]),
                         static_cast<uint32_t>(version.code[1].size())});
    }
    const auto first = std::ranges::count_if(versions, [](const Version& version) { return version.bundle < kFirstBundles; });
    const render::MaterialShadersHeader header{render::kMaterialShadersMagic, static_cast<uint32_t>(table.size()),
                                               static_cast<uint32_t>(first), 0};
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(&header), sizeof(header));
    file.write(reinterpret_cast<const char*>(table.data()), static_cast<std::streamsize>(table.size() * sizeof(table[0])));
    file.write(reinterpret_cast<const char*>(code.data()), static_cast<std::streamsize>(code.size()));
    file.close();
    if (!file)
        return Fail("can't write " + path.string());
    std::printf("%zu materials, %u of them the title's and the menu's, %zu shaders, %zu KB\n", versions.size(),
                header.firstCount, places.size(), code.size() / 1024);
    return true;
}
} // namespace

int wmain(int count, wchar_t** arguments)
{
    if (count != 4 && count != 6)
    {
        Fail("needs the shader, the content folder and the file to write, and for Vulkan the compiler and its flags");
        return 1;
    }
    VulkanCompiler vulkan;
    if (count == 6 && !LoadVulkanCompiler(arguments[4], arguments[5], &vulkan))
    {
        Fail("the Vulkan SDK's shader compiler can't be used");
        return 1;
    }
    ::SetPriorityClass(::GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    std::vector<Version> versions;
    const bool done = FindVersions(arguments[2], &versions) && CompileVersions(vulkan, arguments[1], &versions) &&
                      Write(arguments[3], versions);
    return done ? 0 : 1;
}
