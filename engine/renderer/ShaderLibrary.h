#pragma once

#include <d3d11.h>
#include <string>

namespace eng {

struct ShaderSet {
    ID3D11InputLayout*  pbrLayout = nullptr;
    ID3D11VertexShader* pbrVS     = nullptr;
    ID3D11PixelShader*  pbrPS     = nullptr;

    ID3D11VertexShader* shadowVS  = nullptr;

    ID3D11VertexShader* skyVS     = nullptr;
    ID3D11PixelShader*  skyPS     = nullptr;

    ID3D11VertexShader* waterVS   = nullptr;
    ID3D11PixelShader*  waterPS   = nullptr;

    ID3D11VertexShader* fullVS    = nullptr;
    ID3D11PixelShader*  ssaoPS    = nullptr;
    ID3D11PixelShader*  ssaoBlurPS = nullptr;
    ID3D11PixelShader*  bloomBrightPS = nullptr;
    ID3D11PixelShader*  bloomBlurHPS  = nullptr;
    ID3D11PixelShader*  bloomBlurVPS  = nullptr;
    ID3D11PixelShader*  compositePS   = nullptr;

    void Release();
};

class ShaderLibrary {
public:
    bool Init(ID3D11Device* dev);
    bool ReloadAll(ID3D11Device* dev);
    void Shutdown();

    const ShaderSet& Get() const { return m_shaders; }
    const std::string& ShaderDir() const { return m_shaderDir; }

private:
    std::string FindShaderDirectory() const;

    std::string m_shaderDir;
    ShaderSet   m_shaders;
};

} // namespace eng
