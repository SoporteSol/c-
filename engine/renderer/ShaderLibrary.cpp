#include "engine/renderer/ShaderLibrary.h"
#include "engine/renderer/VertexTypes.h"
#include "engine/core/Log.h"

#include <d3dcompiler.h>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace eng {

namespace {

template <typename T>
void ReleasePtr(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

class LocalInclude : public ID3DInclude {
public:
    explicit LocalInclude(std::string baseDir) : m_baseDir(std::move(baseDir)) {}

    HRESULT __stdcall Open(D3D_INCLUDE_TYPE, LPCSTR pFileName, LPCVOID, LPCVOID* ppData, UINT* pBytes) override {
        std::filesystem::path full = std::filesystem::path(m_baseDir) / pFileName;
        std::ifstream f(full, std::ios::binary | std::ios::ate);
        if (!f.is_open()) return E_FAIL;
        auto sz = static_cast<size_t>(f.tellg());
        f.seekg(0, std::ios::beg);
        char* buf = new char[sz + 1];
        if (!f.read(buf, static_cast<std::streamsize>(sz))) {
            delete[] buf;
            return E_FAIL;
        }
        buf[sz] = '\0';
        *ppData = buf;
        *pBytes = static_cast<UINT>(sz);
        return S_OK;
    }

    HRESULT __stdcall Close(LPCVOID pData) override {
        delete[] static_cast<const char*>(pData);
        return S_OK;
    }

private:
    std::string m_baseDir;
};

bool CompileShader(
    const std::string& dir,
    const std::string& filename,
    const char* entry,
    const char* profile,
    ID3DBlob** outBlob)
{
    std::filesystem::path full = std::filesystem::path(dir) / filename;
    std::wstring wpath = full.wstring();
    LocalInclude inc(dir);
    ID3DBlob* err = nullptr;
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;

    HRESULT hr = D3DCompileFromFile(
        wpath.c_str(), nullptr, &inc, entry, profile,
        flags, 0, outBlob, &err
    );
    if (err) {
        const char* msg = static_cast<const char*>(err->GetBufferPointer());
        if (FAILED(hr)) {
            Log::Error("HLSL error in %s (%s): %s", filename.c_str(), entry, msg);
        } else if (msg && msg[0] != '\0') {
            Log::Warn("HLSL warning in %s (%s): %s", filename.c_str(), entry, msg);
        }
        err->Release();
    }
    if (FAILED(hr) || !*outBlob) {
        Log::Error("Failed to compile HLSL %s (%s, hr=0x%08X)", filename.c_str(), entry, static_cast<unsigned>(hr));
        return false;
    }
    return true;
}

bool CreateVS(
    ID3D11Device* dev,
    const std::string& dir,
    const std::string& file,
    const char* entry,
    ID3D11VertexShader** outVS,
    ID3DBlob** outBlob = nullptr)
{
    ID3DBlob* blob = nullptr;
    if (!CompileShader(dir, file, entry, "vs_5_0", &blob)) return false;
    HRESULT hr = dev->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, outVS);
    if (outBlob) {
        *outBlob = blob;
    } else {
        blob->Release();
    }
    return SUCCEEDED(hr) && *outVS;
}

bool CreatePS(
    ID3D11Device* dev,
    const std::string& dir,
    const std::string& file,
    const char* entry,
    ID3D11PixelShader** outPS)
{
    ID3DBlob* blob = nullptr;
    if (!CompileShader(dir, file, entry, "ps_5_0", &blob)) return false;
    HRESULT hr = dev->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, outPS);
    blob->Release();
    return SUCCEEDED(hr) && *outPS;
}

} // namespace

void ShaderSet::Release() {
    ReleasePtr(pbrLayout);
    ReleasePtr(pbrVS);
    ReleasePtr(pbrPS);
    ReleasePtr(shadowVS);
    ReleasePtr(skyVS);
    ReleasePtr(skyPS);
    ReleasePtr(waterVS);
    ReleasePtr(waterPS);
    ReleasePtr(fullVS);
    ReleasePtr(ssaoPS);
    ReleasePtr(ssaoBlurPS);
    ReleasePtr(bloomBrightPS);
    ReleasePtr(bloomBlurHPS);
    ReleasePtr(bloomBlurVPS);
    ReleasePtr(compositePS);
}

std::string ShaderLibrary::FindShaderDirectory() const {
    char exePath[MAX_PATH]{};
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    std::filesystem::path exeDir = std::filesystem::path(exePath).parent_path();

    const std::filesystem::path candidates[] = {
        std::filesystem::current_path() / "shaders",
        exeDir / "shaders",
        exeDir.parent_path() / "shaders",
        exeDir.parent_path().parent_path() / "shaders"
    };
    for (const auto& c : candidates) {
        std::error_code ec;
        if (std::filesystem::exists(c / "pbr_scene.hlsl", ec)) {
            return c.string();
        }
    }
    return "shaders";
}

bool ShaderLibrary::Init(ID3D11Device* dev) {
    m_shaderDir = FindShaderDirectory();
    Log::Info("Shader directory resolved to: %s", m_shaderDir.c_str());
    return ReloadAll(dev);
}

bool ShaderLibrary::ReloadAll(ID3D11Device* dev) {
    ShaderSet next;
    ID3DBlob* pbrVSBlob = nullptr;

    bool ok = true;
    ok &= CreateVS(dev, m_shaderDir, "pbr_scene.hlsl", "VS_Main", &next.pbrVS, &pbrVSBlob);
    if (ok && pbrVSBlob) {
        static const D3D11_INPUT_ELEMENT_DESC layoutDesc[] = {
            {"POSITION",     0, DXGI_FORMAT_R32G32B32_FLOAT,    0, offsetof(PbrVertex, pos),     D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"NORMAL",       0, DXGI_FORMAT_R32G32B32_FLOAT,    0, offsetof(PbrVertex, normal),  D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TANGENT",      0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(PbrVertex, tangent), D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD",     0, DXGI_FORMAT_R32G32_FLOAT,       0, offsetof(PbrVertex, uv),      D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"COLOR",        0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(PbrVertex, color),   D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"BLENDINDICES", 0, DXGI_FORMAT_R32G32B32A32_UINT,  0, offsetof(PbrVertex, joints),  D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"BLENDWEIGHT",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(PbrVertex, weights), D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        if (FAILED(dev->CreateInputLayout(layoutDesc, 7, pbrVSBlob->GetBufferPointer(), pbrVSBlob->GetBufferSize(), &next.pbrLayout))) {
            ok = false;
        }
    }
    if (pbrVSBlob) pbrVSBlob->Release();

    ok &= CreatePS(dev, m_shaderDir, "pbr_scene.hlsl",      "PS_Main",        &next.pbrPS);
    ok &= CreateVS(dev, m_shaderDir, "shadow_depth.hlsl",   "VS_Shadow",      &next.shadowVS);
    ok &= CreateVS(dev, m_shaderDir, "sky_atmosphere.hlsl", "VS_Sky",         &next.skyVS);
    ok &= CreatePS(dev, m_shaderDir, "sky_atmosphere.hlsl", "PS_Sky",         &next.skyPS);
    ok &= CreateVS(dev, m_shaderDir, "water_ocean.hlsl",    "VS_Water",       &next.waterVS);
    ok &= CreatePS(dev, m_shaderDir, "water_ocean.hlsl",    "PS_Water",       &next.waterPS);
    ok &= CreateVS(dev, m_shaderDir, "post_process.hlsl",   "VS_Fullscreen",  &next.fullVS);
    ok &= CreatePS(dev, m_shaderDir, "ssao.hlsl",           "PS_SSAO",        &next.ssaoPS);
    ok &= CreatePS(dev, m_shaderDir, "ssao.hlsl",           "PS_SSAOBlur",    &next.ssaoBlurPS);
    ok &= CreatePS(dev, m_shaderDir, "post_process.hlsl",   "PS_BloomBright", &next.bloomBrightPS);
    ok &= CreatePS(dev, m_shaderDir, "post_process.hlsl",   "PS_BloomBlurH",  &next.bloomBlurHPS);
    ok &= CreatePS(dev, m_shaderDir, "post_process.hlsl",   "PS_BloomBlurV",  &next.bloomBlurVPS);
    ok &= CreatePS(dev, m_shaderDir, "post_process.hlsl",   "PS_Composite",   &next.compositePS);

    if (ok) {
        m_shaders.Release();
        m_shaders = next;
        Log::Info("All 7 HLSL shader modules compiled cleanly.");
        return true;
    }

    next.Release();
    return false;
}

void ShaderLibrary::Shutdown() {
    m_shaders.Release();
}

} // namespace eng
