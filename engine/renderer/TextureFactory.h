#pragma once

#include "engine/renderer/VertexTypes.h"

#include <d3d11.h>
#include <cstdint>
#include <string>

namespace eng {

enum class ProcMatId : int {
    AsphaltRoad      = 0,
    SidewalkConcrete = 1,
    SkyscraperGlass  = 2,
    TowerConcrete    = 3,
    CommercialBrick  = 4,
    BridgeSteel      = 5,
    SeawallConcrete  = 6,
    UrbanGrass       = 7,
    StorefrontNeon   = 8,
    BillboardSign    = 9,
    NeonTrim         = 10,
    BeachSand        = 11,
    Count            = 12
};

struct TexturePack {
    ID3D11ShaderResourceView* albedo   = nullptr;
    ID3D11ShaderResourceView* normal   = nullptr;
    ID3D11ShaderResourceView* orm      = nullptr;
    ID3D11ShaderResourceView* emissive = nullptr;

    void Release();
};

class TextureFactory {
public:
    bool Init(ID3D11Device* dev, ID3D11DeviceContext* ctx);
    void Shutdown();

    ID3D11ShaderResourceView* CreateFromRGBA(const uint8_t* rgba, int w, int h, bool generateMips = true);
    ID3D11ShaderResourceView* CreateFromEncodedMemory(const uint8_t* bytes, size_t len, int maxDim = 1024);

    ID3D11ShaderResourceView* DefaultWhite() const { return m_white; }
    ID3D11ShaderResourceView* DefaultNormal() const { return m_flatNormal; }
    ID3D11ShaderResourceView* DefaultORM() const { return m_defaultOrm; }
    ID3D11ShaderResourceView* DefaultBlack() const { return m_black; }

    PbrMaterial MakeProceduralMaterial(ProcMatId id) const;
    const TexturePack& GetPack(ProcMatId id) const { return m_packs[static_cast<int>(id)]; }

private:
    TexturePack BuildHeightPBRPack(
        int size,
        float normalStrength,
        const class ProcSamplerBase& sampler);

    ID3D11Device*             m_dev = nullptr;
    ID3D11DeviceContext*      m_ctx = nullptr;
    ID3D11ShaderResourceView* m_white = nullptr;
    ID3D11ShaderResourceView* m_flatNormal = nullptr;
    ID3D11ShaderResourceView* m_defaultOrm = nullptr;
    ID3D11ShaderResourceView* m_black = nullptr;

    TexturePack m_packs[static_cast<int>(ProcMatId::Count)];
};

} // namespace eng
