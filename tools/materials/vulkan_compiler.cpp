#include "compiler.h"

#ifdef _WIN32
#include <windows.h>

#include <unknwn.h>
#endif

#include <dxc/dxcapi.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <utility>

namespace materials
{
namespace
{
// Lets go of one of dxc's objects.
template <typename Object>
class Owned
{
public:
    Owned() = default;
    ~Owned()
    {
        if (object)
            object->Release();
    }
    Owned(const Owned&) = delete;
    Owned& operator=(const Owned&) = delete;

    Object** operator&() { return &object; } // to be filled in, once
    Object* operator->() const { return object; }
    Object* Get() const { return object; }
    explicit operator bool() const { return object != nullptr; }

private:
    Object* object = nullptr;
};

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

class VulkanCompiler : public Compiler
{
public:
    VulkanCompiler(DxcCreateInstanceProc create_, std::vector<std::wstring> flags_)
        : create(create_), flags(std::move(flags_))
    {
    }

    bool Compile(const std::filesystem::path& shader, const std::vector<Macro>& macros, Bytes* out,
                 std::string* why) const override
    {
        *why = "dxc failed";
        const std::wstring path = shader.wstring();
        Owned<IDxcUtils> utils;
        Owned<IDxcCompiler3> dxc;
        Owned<IDxcIncludeHandler> includes;
        Owned<IDxcBlobEncoding> source;
        if (FAILED(create(CLSID_DxcUtils, IID_PPV_ARGS(&utils))) ||
            FAILED(create(CLSID_DxcCompiler, IID_PPV_ARGS(&dxc))) ||
            FAILED(utils->CreateDefaultIncludeHandler(&includes)) ||
            FAILED(utils->LoadFile(path.c_str(), nullptr, &source)))
            return false;

        std::vector<std::wstring> words = {path, L"-T", L"ps_6_0", L"-E", L"main"};
        for (const Macro& macro : macros)
        {
            const std::string text = macro.name + ("=" + macro.value);
            words.insert(words.end(), {L"-D", std::wstring(text.begin(), text.end())});
        }
        words.insert(words.end(), flags.begin(), flags.end());
        std::vector<const wchar_t*> arguments;
        for (const std::wstring& word : words)
            arguments.push_back(word.c_str());

        const DxcBuffer buffer = {source->GetBufferPointer(), source->GetBufferSize(), DXC_CP_ACP};
        Owned<IDxcResult> result;
        HRESULT status = E_FAIL;
        if (FAILED(dxc->Compile(&buffer, arguments.data(), static_cast<uint32_t>(arguments.size()), includes.Get(),
                                IID_PPV_ARGS(&result))) ||
            FAILED(result->GetStatus(&status)))
            return false;
        Owned<IDxcBlob> code;
        if (FAILED(status) || FAILED(result->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&code), nullptr)) || !code)
        {
            Owned<IDxcBlobUtf8> messages;
            if (SUCCEEDED(result->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&messages), nullptr)) && messages)
                *why = messages->GetStringPointer();
            return false;
        }
        *out = WithoutNames(static_cast<const uint32_t*>(code->GetBufferPointer()),
                            code->GetBufferSize() / sizeof(uint32_t));
        return true;
    }

private:
    const DxcCreateInstanceProc create;
    const std::vector<std::wstring> flags;
};
} // namespace

std::unique_ptr<Compiler> MakeVulkanCompiler(const std::filesystem::path& library, const std::filesystem::path& flags)
{
    const auto create = reinterpret_cast<DxcCreateInstanceProc>(FindInLibrary(library, "DxcCreateInstance"));
    std::vector<std::wstring> words;
    std::wifstream file(flags);
    for (std::wstring word; file >> word;)
        words.push_back(word);
    if (!create || words.empty())
        return nullptr;
    return std::make_unique<VulkanCompiler>(create, std::move(words));
}
} // namespace materials
