#include "compiler.h"

#include <windows.h>

#include <d3dcompiler.h>
#include <wrl/client.h>

namespace materials
{
namespace
{
using Microsoft::WRL::ComPtr;

class Direct3DCompiler : public Compiler
{
public:
    bool Compile(const std::filesystem::path& shader, const std::vector<Macro>& macros, Bytes* out,
                 std::string* why) const override
    {
        std::vector<D3D_SHADER_MACRO> defines;
        for (const Macro& macro : macros)
            defines.push_back({macro.name, macro.value.c_str()});
        defines.push_back({nullptr, nullptr});
        ComPtr<ID3DBlob> code;
        ComPtr<ID3DBlob> messages;
        const HRESULT result =
            D3DCompileFromFile(shader.c_str(), defines.data(), D3D_COMPILE_STANDARD_FILE_INCLUDE, "main", "ps_5_0",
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
};
} // namespace

std::unique_ptr<Compiler> MakeDirect3DCompiler()
{
    return std::make_unique<Direct3DCompiler>();
}

void RunInBackground()
{
    ::SetPriorityClass(::GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
}

void* FindInLibrary(const std::filesystem::path& library, const char* name)
{
    const HMODULE module = ::LoadLibraryW(library.c_str());
    return module ? reinterpret_cast<void*>(::GetProcAddress(module, name)) : nullptr;
}
} // namespace materials
