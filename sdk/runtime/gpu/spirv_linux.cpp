// HLSL to SPIR-V for the Vulkan renderer on Linux, with DXC's libdxcompiler.so beside the executable. DXC's headers
// bring their own Windows types, so this file includes none of the runtime's: CompileSpirv in backend_common.cpp wraps
// the bytes it returns.
#include <dlfcn.h>

#include <cstdint>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

#include <dxc/dxcapi.h>

namespace gpu {

namespace {

DxcCreateInstanceProc Dxc() {
    static DxcCreateInstanceProc create = [] {
        void* lib = dlopen("libdxcompiler.so", RTLD_NOW);  // the executable's folder is on its library path
        return reinterpret_cast<DxcCreateInstanceProc>(lib ? dlsym(lib, "DxcCreateInstance") : nullptr);
    }();
    return create;
}

std::wstring Wide(const std::string& s) { return std::wstring(s.begin(), s.end()); }

}  // namespace

// textures and samplers: the binding their t and s registers start from; false with the compiler's errors
bool CompileSpirvBytes(const std::string& src, const std::string& entry, const std::string& profile, uint32_t textures,
                       uint32_t samplers, std::vector<uint8_t>& code, std::string& errors) {
    // a compiler is not to be shared between threads: one per build thread
    thread_local CComPtr<IDxcCompiler3> compiler;
    if (!compiler && (!Dxc() || FAILED(Dxc()(CLSID_DxcCompiler, IID_PPV_ARGS(&compiler))))) {
        errors = "libdxcompiler.so not found";
        return false;
    }
    std::wstring target = Wide(profile), main = Wide(entry);
    std::wstring texture_shift = std::to_wstring(textures), sampler_shift = std::to_wstring(samplers);
    // HLSL 2018 reads vectors in && and ?: as the Direct3D compiler does; SV_Position.w in pixel shaders as 1 / w;
    // every module's entry point is main, whatever the HLSL calls it
    const wchar_t* args[] = {L"-spirv", L"-T", target.c_str(), L"-E", main.c_str(), L"-HV", L"2018",
                             L"-fspv-target-env=vulkan1.1", L"-fspv-entrypoint-name=main", L"-fvk-use-dx-position-w",
                             L"-fvk-b-shift", L"0", L"0", L"-fvk-t-shift", texture_shift.c_str(), L"0",
                             L"-fvk-s-shift", sampler_shift.c_str(), L"0"};
    DxcBuffer buf{src.data(), src.size(), DXC_CP_UTF8};
    CComPtr<IDxcResult> result;
    HRESULT status = E_FAIL;
    HRESULT hr = compiler->Compile(&buf, args, uint32_t(std::size(args)), nullptr, IID_PPV_ARGS(&result));
    if (SUCCEEDED(hr) && result) result->GetStatus(&status);
    if (FAILED(status)) {
        CComPtr<IDxcBlobUtf8> err;
        if (result) result->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&err), nullptr);
        errors = err && err->GetStringLength() ? err->GetStringPointer() : "no compiler output";
        return false;
    }
    CComPtr<IDxcBlob> spirv;
    result->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&spirv), nullptr);
    if (!spirv || !spirv->GetBufferSize()) {
        errors = "no SPIR-V out";
        return false;
    }
    const uint8_t* bytes = static_cast<const uint8_t*>(spirv->GetBufferPointer());
    code.assign(bytes, bytes + spirv->GetBufferSize());
    return true;
}

}  // namespace gpu
