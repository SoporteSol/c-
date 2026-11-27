#pragma once

#include "engine/core/Math.h"
#include "engine/physics/PhysicsWorld.h"
#include "engine/renderer/GltfAsset.h"
#include "engine/renderer/Renderer.h"
#include "engine/renderer/TextureFactory.h"

#include <d3d11.h>
#include <string>
#include <vector>

namespace game {

struct IslandDef {
    const char* name;
    float       ox, oz;
    uint32_t    seed;
    bool        connN, connS, connE, connW;
};

constexpr float kIslandStride = 378.0f;
constexpr float kIslandHalf   = 133.4f;

constexpr IslandDef kIslands[4] = {
    {"SUNSET BAY",          0.0f,           0.0f,          4242u, true,  false, false, true },
    {"METROPOLIS DOWNTOWN", 0.0f,           kIslandStride, 7711u, false, true,  false, true },
    {"PALM HARBOR",        -kIslandStride,  0.0f,          9182u, true,  false, true,  false},
    {"BAYSIDE PORT",       -kIslandStride,  kIslandStride, 3355u, false, true,  true,  false},
};

struct AssetLibrary {
    eng::GltfAsset aventador;
    eng::GltfAsset carConcept;
    eng::GltfAsset sportCoupe;
    eng::GltfAsset milkTruck;

    eng::GltfAsset soldier;
    eng::GltfAsset cesiumMan;
    eng::GltfAsset civilianRpm;

    eng::GltfAsset palm;
    eng::GltfAsset trafficLight;
    eng::GltfAsset streetLamp;

    int soldierIdleClip = -1;
    int soldierWalkClip = -1;
    int soldierRunClip  = -1;
    int cesiumWalkClip  = -1;
    int loadedCount     = 0;

    bool LoadAll(eng::Renderer& renderer);
    void Release();
};

struct CityPropInstance {
    const eng::GltfAsset* asset = nullptr;
    eng::Mat4             world = eng::Mat4::Identity();
    eng::Vec3             center = {0.0f, 0.0f, 0.0f};
    float                 radius = 5.0f;
    bool                  castShadow = false;
};

struct DynamicWorldProp {
    JPH::BodyID          bodyId;
    eng::Vec3            halfExtents = {0.5f, 0.5f, 0.5f};
    eng::ProcMatId       matId = eng::ProcMatId::BridgeSteel;
    eng::Vec4            tint = {1.0f, 1.0f, 1.0f, 1.0f};
    bool                 emissive = false;
};

struct MinimapRect {
    float minX, minZ, maxX, maxZ;
    int   kind; // 0 = island, 1 = bridge, 2 = building, 3 = ramp/overpass
};

class WorldCity {
public:
    bool Build(eng::Renderer& renderer, eng::PhysicsWorld& physics, const AssetLibrary& assets);
    void Shutdown(eng::PhysicsWorld& physics);
    void SubmitToRenderer(eng::Renderer& renderer, eng::PhysicsWorld& physics) const;

    static const char* GetDistrictName(float x, float z);
    static bool        IsWaterBelow(const eng::Vec3& pos);

    const std::vector<MinimapRect>& MinimapGeometry() const { return m_minimapRects; }
    const eng::MeshBuffer&          UnitBoxMesh() const { return m_unitBoxMesh; }

private:
    struct ChunkBatch {
        eng::MeshBuffer mesh;
        eng::ProcMatId  matId = eng::ProcMatId::SidewalkConcrete;
    };
    struct WorldChunk {
        std::vector<ChunkBatch> batches;
        eng::Vec3               center = {0.0f, 0.0f, 0.0f};
        float                   radius = 200.0f;
    };

    std::vector<WorldChunk>        m_chunks;
    eng::MeshBuffer                m_waterMesh;
    eng::MeshBuffer                m_unitBoxMesh;
    std::vector<CityPropInstance>  m_staticProps;
    std::vector<DynamicWorldProp>  m_dynamicProps;
    std::vector<JPH::BodyID>       m_staticBodies;
    std::vector<MinimapRect>       m_minimapRects;
};

} // namespace game
