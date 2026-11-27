#include "game/WorldCity.h"
#include "engine/core/Log.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace game {

namespace {

uint32_t RngNext(uint32_t& s) {
    s = s * 1664525u + 1013904223u;
    return s;
}

float Rng01(uint32_t& s) {
    return static_cast<float>((RngNext(s) >> 8) & 0xFFFFu) / 65535.0f;
}

std::string FindAssetsBaseDir() {
    char exePath[MAX_PATH]{};
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    std::filesystem::path exeDir = std::filesystem::path(exePath).parent_path();

    const std::filesystem::path candidates[] = {
        std::filesystem::current_path() / "assets",
        exeDir / "assets",
        exeDir.parent_path() / "assets",
        exeDir.parent_path().parent_path() / "assets"
    };
    for (const auto& c : candidates) {
        std::error_code ec;
        if (std::filesystem::exists(c / "models", ec)) return c.string();
    }
    return "assets";
}

struct BatchBuilder {
    std::vector<eng::PbrVertex> verts;
    std::vector<UINT>           indices;
};

void EmitTexturedBox(
    BatchBuilder& b,
    const eng::Vec3& center,
    const eng::Vec3& half,
    const eng::Vec3& tint,
    float uvTileMeters = 8.0f,
    bool roadStripAlongZ = false,
    bool isRoad = false,
    bool fitVerticalOnce = false,
    bool fitBothOnce = false)
{
    static const eng::Vec3 norms[6] = {
        {0, 0, 1}, {0, 0, -1}, {0, 1, 0}, {0, -1, 0}, {1, 0, 0}, {-1, 0, 0}
    };
    static const eng::Vec3 tangs[6] = {
        {1, 0, 0}, {-1, 0, 0}, {1, 0, 0}, {1, 0, 0}, {0, 0, -1}, {0, 0, 1}
    };
    static const eng::Vec3 fv[6][4] = {
        {{-1, -1,  1}, { 1, -1,  1}, { 1,  1,  1}, {-1,  1,  1}},
        {{ 1, -1, -1}, {-1, -1, -1}, {-1,  1, -1}, { 1,  1, -1}},
        {{-1,  1,  1}, { 1,  1,  1}, { 1,  1, -1}, {-1,  1, -1}},
        {{-1, -1, -1}, { 1, -1, -1}, { 1, -1,  1}, {-1, -1,  1}},
        {{ 1, -1,  1}, { 1, -1, -1}, { 1,  1, -1}, { 1,  1,  1}},
        {{-1, -1, -1}, {-1, -1,  1}, {-1,  1,  1}, {-1,  1, -1}}
    };
    static const eng::Vec2 defUv[4] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};

    for (int f = 0; f < 6; ++f) {
        UINT base = static_cast<UINT>(b.verts.size());
        float spanU = (f == 4 || f == 5) ? (half.z * 2.0f) : (half.x * 2.0f);
        float spanV = (f == 2 || f == 3) ? (half.z * 2.0f) : (half.y * 2.0f);

        for (int v = 0; v < 4; ++v) {
            eng::PbrVertex pv;
            pv.pos = {
                center.x + fv[f][v].x * half.x,
                center.y + fv[f][v].y * half.y,
                center.z + fv[f][v].z * half.z
            };
            pv.normal = norms[f];
            pv.tangent = {tangs[f].x, tangs[f].y, tangs[f].z, 1.0f};
            pv.color = {tint.x, tint.y, tint.z, 1.0f};

            if (isRoad && f == 2) {
                if (roadStripAlongZ) {
                    pv.uv = {defUv[v].x, defUv[v].y * (half.z * 2.0f / 14.0f)};
                } else {
                    pv.uv = {defUv[v].y, defUv[v].x * (half.x * 2.0f / 14.0f)};
                }
            } else if (fitBothOnce) {
                pv.uv = defUv[v];
            } else if (fitVerticalOnce) {
                float tileU = std::max(1.0f, roundf(spanU / std::max(uvTileMeters, 1.0f)));
                pv.uv = {defUv[v].x * tileU, defUv[v].y};
            } else {
                pv.uv = {defUv[v].x * (spanU / uvTileMeters), defUv[v].y * (spanV / uvTileMeters)};
            }
            b.verts.push_back(pv);
        }
        b.indices.push_back(base + 0); b.indices.push_back(base + 1); b.indices.push_back(base + 2);
        b.indices.push_back(base + 0); b.indices.push_back(base + 2); b.indices.push_back(base + 3);
    }
}

void EmitQuadSlope(
    BatchBuilder& b,
    std::vector<eng::Vec3>& colVerts,
    std::vector<uint32_t>& colIdx,
    const eng::Vec3& p0,
    const eng::Vec3& p1,
    const eng::Vec3& p2,
    const eng::Vec3& p3,
    const eng::Vec3& tint,
    float uTiles,
    float vTiles,
    bool roadMapping)
{
    eng::Vec3 n = eng::Normalize(eng::Cross(p1 - p0, p2 - p0));
    eng::Vec3 t = eng::Normalize(p1 - p0);
    UINT base = static_cast<UINT>(b.verts.size());

    eng::Vec3 pts[4] = {p0, p1, p2, p3};
    eng::Vec2 uvs[4] = {
        roadMapping ? eng::Vec2{0.0f, 0.0f} : eng::Vec2{0.0f, 0.0f},
        roadMapping ? eng::Vec2{1.0f, 0.0f} : eng::Vec2{uTiles, 0.0f},
        roadMapping ? eng::Vec2{1.0f, vTiles} : eng::Vec2{uTiles, vTiles},
        roadMapping ? eng::Vec2{0.0f, vTiles} : eng::Vec2{0.0f, vTiles}
    };

    uint32_t cb = static_cast<uint32_t>(colVerts.size());
    for (int i = 0; i < 4; ++i) {
        eng::PbrVertex pv;
        pv.pos = pts[i];
        pv.normal = n;
        pv.tangent = {t.x, t.y, t.z, 1.0f};
        pv.uv = uvs[i];
        pv.color = {tint.x, tint.y, tint.z, 1.0f};
        b.verts.push_back(pv);
        colVerts.push_back(pts[i]);
    }
    b.indices.push_back(base + 0); b.indices.push_back(base + 1); b.indices.push_back(base + 2);
    b.indices.push_back(base + 0); b.indices.push_back(base + 2); b.indices.push_back(base + 3);

    colIdx.push_back(cb + 0); colIdx.push_back(cb + 1); colIdx.push_back(cb + 2);
    colIdx.push_back(cb + 0); colIdx.push_back(cb + 2); colIdx.push_back(cb + 3);
}

eng::MeshBuffer UploadMeshBuffer(ID3D11Device* dev, const std::vector<eng::PbrVertex>& verts, const std::vector<UINT>& indices) {
    eng::MeshBuffer mb;
    if (verts.empty() || indices.empty()) return mb;

    D3D11_BUFFER_DESC vbd{};
    vbd.ByteWidth = static_cast<UINT>(verts.size() * sizeof(eng::PbrVertex));
    vbd.Usage     = D3D11_USAGE_DEFAULT;
    vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vsd{};
    vsd.pSysMem = verts.data();
    dev->CreateBuffer(&vbd, &vsd, &mb.vb);

    D3D11_BUFFER_DESC ibd{};
    ibd.ByteWidth = static_cast<UINT>(indices.size() * sizeof(UINT));
    ibd.Usage     = D3D11_USAGE_DEFAULT;
    ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA isd{};
    isd.pSysMem = indices.data();
    dev->CreateBuffer(&ibd, &isd, &mb.ib);

    mb.indexCount = static_cast<UINT>(indices.size());
    return mb;
}

const eng::Vec3 kNeonPalette[5] = {
    {0.18f, 0.92f, 1.00f}, // Electric Cyan
    {1.00f, 0.72f, 0.22f}, // Miami Gold
    {1.00f, 0.24f, 0.74f}, // Sunset Magenta
    {0.28f, 0.96f, 0.66f}, // Neon Mint
    {0.88f, 0.94f, 1.00f}, // Xenon White
};

const eng::Vec3 kAwningPalette[5] = {
    {0.78f, 0.14f, 0.18f}, // Bistro Burgundy
    {0.12f, 0.54f, 0.42f}, // Emerald Cafe
    {0.16f, 0.36f, 0.78f}, // Cobalt Lounge
    {0.84f, 0.56f, 0.14f}, // Amber Gold
    {0.14f, 0.62f, 0.68f}, // Ocean Teal
};

} // namespace

bool AssetLibrary::LoadAll(eng::Renderer& renderer) {
    ID3D11Device* dev = renderer.Device().Dev();
    ID3D11DeviceContext* ctx = renderer.Device().Ctx();
    eng::TextureFactory& tf = renderer.Textures();

    std::string base = FindAssetsBaseDir();
    std::string mdir = base + "\\models\\";
    std::string logPath = base + "\\models_loaded.log";

    FILE* lf = fopen(logPath.c_str(), "w");
    loadedCount = 0;

    auto loadOne = [&](const char* label, const char* rel, const eng::GltfLoadOptions& opts, eng::GltfAsset& dst) {
        std::string full = mdir + rel;
        bool ok = dst.Load(dev, ctx, tf, full, opts);
        if (ok) ++loadedCount;
        if (lf) {
            fprintf(lf, "%s %-22s tris=%7u subs=%2zu wheels=%d norm=%d orm=%d em=%d bounds=(%.2f, %.2f, %.2f) skin=%d rig=%d anims=%zu\n",
                ok ? "OK  " : "FAIL", label, dst.triCount, dst.submeshes.size(),
                dst.wheelCount, dst.normalTexCount, dst.ormTexCount, dst.emissiveTexCount,
                dst.boundsSize.x, dst.boundsSize.y, dst.boundsSize.z,
                dst.hasSkin ? 1 : 0, dst.humanRig.mappedCount, dst.clips.size());
            if (ok && dst.wheelCount == 4) {
                fprintf(lf, "   wheels: FL=(%.2f,%.2f,%.2f r=%.2f) FR=(%.2f,%.2f,%.2f r=%.2f) RL=(%.2f,%.2f,%.2f r=%.2f) RR=(%.2f,%.2f,%.2f r=%.2f)\n",
                    dst.wheels[0].pivot.x, dst.wheels[0].pivot.y, dst.wheels[0].pivot.z, dst.wheels[0].radius,
                    dst.wheels[1].pivot.x, dst.wheels[1].pivot.y, dst.wheels[1].pivot.z, dst.wheels[1].radius,
                    dst.wheels[2].pivot.x, dst.wheels[2].pivot.y, dst.wheels[2].pivot.z, dst.wheels[2].radius,
                    dst.wheels[3].pivot.x, dst.wheels[3].pivot.y, dst.wheels[3].pivot.z, dst.wheels[3].radius);
            }
        }
    };

    {
        eng::GltfLoadOptions o;
        o.targetSize = 4.65f; o.sizeAxis = 2; o.baseYawOffset = eng::kHalfPi;
        o.isVehicle = true; o.paintableBody = true; o.extractWheels = true;
        o.skipNodeSubstrings = {
            "Shadow_Plane", "Obj_Rim_T0B", "Headlight_Glass", "Tail_Light_Glass", "Tail_Led_Glass",
            "Interior_", "Obj_Steering", "Obj_Seat", "Obj_Dash", "Obj_Cluster",
            "Obj_Engine_Pipes", "Obj_Engine_Roll_Cage", "Obj_Engine_Room", "Obj_Engine_Seating",
            "Obj_Oil_Cap", "Obj_Wiper"
        };
        o.skipMatSubstrings = {"Shadow_Plane"};
        loadOne("aventador.glb", "vehicles\\aventador.glb", o, aventador);
    }
    {
        eng::GltfLoadOptions o;
        o.targetSize = 4.50f; o.sizeAxis = 2; o.baseYawOffset = eng::kPi;
        o.isVehicle = true; o.paintableBody = true; o.extractWheels = true;
        o.skipNodeSubstrings = {"Wiper", "Interior", "Pedal", "Floormat", "HoodInterior", "HoodUnder"};
        loadOne("car_concept.glb", "vehicles\\car_concept.glb", o, carConcept);
    }
    {
        eng::GltfLoadOptions o;
        o.targetSize = 4.45f; o.sizeAxis = 2; o.baseYawOffset = eng::kPi;
        o.isVehicle = true; o.paintableBody = true; o.extractWheels = true;
        loadOne("sport_coupe.glb", "vehicles\\sport_coupe.glb", o, sportCoupe);
    }
    {
        eng::GltfLoadOptions o;
        o.targetSize = 5.20f; o.sizeAxis = 2; o.baseYawOffset = eng::kPi;
        o.isVehicle = true; o.paintableBody = false; o.extractWheels = false;
        loadOne("milk_truck.glb", "vehicles\\milk_truck.glb", o, milkTruck);
    }

    {
        eng::GltfLoadOptions o;
        o.targetSize = 1.82f; o.sizeAxis = 1; o.baseYawOffset = 0.0f;
        loadOne("soldier.glb", "people\\soldier.glb", o, soldier);
        soldierIdleClip = soldier.FindClip("idle");
        soldierWalkClip = soldier.FindClip("walk");
        soldierRunClip  = soldier.FindClip("run");
    }
    {
        eng::GltfLoadOptions o;
        o.targetSize = 1.78f; o.sizeAxis = 1; o.baseYawOffset = eng::kPi;
        loadOne("cesium_man.glb", "people\\cesium_man.glb", o, cesiumMan);
        cesiumWalkClip = 0;
    }
    {
        eng::GltfLoadOptions o;
        o.targetSize = 1.80f; o.sizeAxis = 1; o.baseYawOffset = eng::kPi;
        o.bakeStaticRestSkin = false;
        loadOne("civilian_rpm.glb", "people\\civilian_rpm.glb", o, civilianRpm);
    }

    {
        eng::GltfLoadOptions o;
        o.targetSize = 7.6f; o.sizeAxis = 1;
        loadOne("palm.glb", "city\\palm.glb", o, palm);
    }
    {
        eng::GltfLoadOptions o;
        o.targetSize = 1.45f; o.sizeAxis = 1; o.baseYawOffset = eng::kHalfPi;
        o.isTrafficLight = true;
        loadOne("traffic_light.glb", "city\\traffic_light.glb", o, trafficLight);
    }
    {
        eng::GltfLoadOptions o;
        o.targetSize = 5.8f; o.sizeAxis = 1; o.isStreetLamp = true;
        loadOne("street_lamp.glb", "city\\street_lamp.glb", o, streetLamp);
    }

    if (lf) {
        fprintf(lf, "SUMMARY: %d / 10 real PBR models loaded.\n", loadedCount);
        fclose(lf);
    }
    eng::Log::Info("Loaded %d / 10 core .glb assets (logged to %s)", loadedCount, logPath.c_str());
    return loadedCount > 0;
}

void AssetLibrary::Release() {
    aventador.Release();
    carConcept.Release();
    sportCoupe.Release();
    milkTruck.Release();
    soldier.Release();
    cesiumMan.Release();
    civilianRpm.Release();
    palm.Release();
    trafficLight.Release();
    streetLamp.Release();
}

const char* WorldCity::GetDistrictName(float x, float z) {
    if (x > 133.4f && x < 210.0f && fabsf(z) < 105.0f) return "PLAYA SUNSET & MUELLE";
    float bestD2 = 1e12f;
    const char* name = "BAHIA CENTRAL";
    for (const auto& isl : kIslands) {
        float dx = x - isl.ox;
        float dz = z - isl.oz;
        if (fabsf(dx) <= 136.0f && fabsf(dz) <= 136.0f) return isl.name;
        float d2 = dx * dx + dz * dz;
        if (d2 < bestD2) {
            bestD2 = d2;
            name = isl.name;
        }
    }
    if (x > -20.0f && x < 20.0f && z > 130.0f && z < 250.0f) return "PUENTE NORTE";
    if (x > -398.0f && x < -358.0f && z > 130.0f && z < 250.0f) return "PUENTE NOROESTE";
    if (z > -20.0f && z < 20.0f && x < -130.0f && x > -250.0f) return "PUENTE OESTE";
    if (z > 358.0f && z < 398.0f && x < -130.0f && x > -250.0f) return "PUENTE BAHIA NORTE";
    return name;
}

bool WorldCity::IsWaterBelow(const eng::Vec3& pos) {
    return pos.y < -1.8f;
}

bool WorldCity::Build(eng::Renderer& renderer, eng::PhysicsWorld& physics, const AssetLibrary& assets) {
    Shutdown(physics);
    ID3D11Device* dev = renderer.Device().Dev();

    auto addProp = [&](const eng::GltfAsset& asset, const eng::Vec3& pos, float yaw, float sx = 1.0f, float sy = 1.0f, float sz = 1.0f, bool shadow = false) {
        if (!asset.loaded) return;
        CityPropInstance p;
        p.asset = &asset;
        p.world = eng::Mat4::Scaling(sx, sy, sz) * eng::Mat4::RotationY(yaw) * eng::Mat4::Translation(pos);
        p.center = {pos.x, pos.y + asset.boundsSize.y * sy * 0.5f, pos.z};
        p.radius = sqrtf(
            (asset.boundsSize.x * sx) * (asset.boundsSize.x * sx) +
            (asset.boundsSize.y * sy) * (asset.boundsSize.y * sy) +
            (asset.boundsSize.z * sz) * (asset.boundsSize.z * sz)) * 0.55f + 2.0f;
        p.castShadow = shadow;
        m_staticProps.push_back(p);
    };

    auto finalizeChunk = [&](std::array<BatchBuilder, static_cast<int>(eng::ProcMatId::Count)>& bbs, const eng::Vec3& center, float radius) {
        WorldChunk ch;
        ch.center = center;
        ch.radius = radius;
        for (int m = 0; m < static_cast<int>(eng::ProcMatId::Count); ++m) {
            if (bbs[m].verts.empty()) continue;
            ChunkBatch cb;
            cb.matId = static_cast<eng::ProcMatId>(m);
            cb.mesh = UploadMeshBuffer(dev, bbs[m].verts, bbs[m].indices);
            ch.batches.push_back(cb);
        }
        m_chunks.push_back(std::move(ch));
    };

    constexpr int B_ASPHALT   = static_cast<int>(eng::ProcMatId::AsphaltRoad);
    constexpr int B_SIDEWALK  = static_cast<int>(eng::ProcMatId::SidewalkConcrete);
    constexpr int B_GLASS     = static_cast<int>(eng::ProcMatId::SkyscraperGlass);
    constexpr int B_TOWER     = static_cast<int>(eng::ProcMatId::TowerConcrete);
    constexpr int B_BRICK     = static_cast<int>(eng::ProcMatId::CommercialBrick);
    constexpr int B_STEEL     = static_cast<int>(eng::ProcMatId::BridgeSteel);
    constexpr int B_SEAWALL   = static_cast<int>(eng::ProcMatId::SeawallConcrete);
    constexpr int B_GRASS     = static_cast<int>(eng::ProcMatId::UrbanGrass);
    constexpr int B_STORE     = static_cast<int>(eng::ProcMatId::StorefrontNeon);
    constexpr int B_BILLBOARD = static_cast<int>(eng::ProcMatId::BillboardSign);
    constexpr int B_NEON      = static_cast<int>(eng::ProcMatId::NeonTrim);
    constexpr int B_SAND      = static_cast<int>(eng::ProcMatId::BeachSand);

    constexpr float kRoadAxes[5] = {-84.0f, -42.0f, 0.0f, 42.0f, 84.0f};
    constexpr float kRoadHalf = 5.5f;

    // 1. Build 4 Living Islands
    for (int i = 0; i < 4; ++i) {
        const IslandDef& isl = kIslands[i];
        uint32_t seed = isl.seed;
        std::array<BatchBuilder, static_cast<int>(eng::ProcMatId::Count)> bbs;

        // Island ground slab collider + deck
        m_staticBodies.push_back(physics.CreateStaticBox(
            {isl.ox, -1.0f, isl.oz},
            {kIslandHalf, 1.0f, kIslandHalf},
            0.92f, 0.02f
        ));
        m_minimapRects.push_back({isl.ox - kIslandHalf, isl.oz - kIslandHalf, isl.ox + kIslandHalf, isl.oz + kIslandHalf, 0});

        EmitTexturedBox(bbs[B_SIDEWALK],
                        {isl.ox, -0.50f, isl.oz}, {kIslandHalf, 0.50f, kIslandHalf},
                        {0.84f, 0.84f, 0.82f}, 10.0f);

        // N-S & E-W 5x5 Avenues
        for (float ax : kRoadAxes) {
            EmitTexturedBox(bbs[B_ASPHALT],
                            {isl.ox + ax, 0.008f, isl.oz}, {kRoadHalf, 0.015f, kIslandHalf},
                            {1.0f, 1.0f, 1.0f}, 12.0f, true, true);
            EmitTexturedBox(bbs[B_ASPHALT],
                            {isl.ox, 0.010f, isl.oz + ax}, {kIslandHalf, 0.015f, kRoadHalf},
                            {1.0f, 1.0f, 1.0f}, 12.0f, false, true);
        }

        // Zebra Crosswalks + Overhead Traffic Light Gantries at major intersections
        for (int rx = 1; rx <= 3; ++rx) {
            for (int rz = 1; rz <= 3; ++rz) {
                float ix = isl.ox + kRoadAxes[rx];
                float iz = isl.oz + kRoadAxes[rz];

                // Zebra crosswalks on all 4 sides of each central intersection
                for (int s = -3; s <= 3; ++s) {
                    float off = static_cast<float>(s) * 1.35f;
                    EmitTexturedBox(bbs[B_SIDEWALK], {ix + off, 0.032f, iz + 6.9f}, {0.34f, 0.004f, 1.45f}, {0.98f, 0.98f, 0.99f}, 4.0f);
                    EmitTexturedBox(bbs[B_SIDEWALK], {ix + off, 0.032f, iz - 6.9f}, {0.34f, 0.004f, 1.45f}, {0.98f, 0.98f, 0.99f}, 4.0f);
                    EmitTexturedBox(bbs[B_SIDEWALK], {ix + 6.9f, 0.032f, iz + off}, {1.45f, 0.004f, 0.34f}, {0.98f, 0.98f, 0.99f}, 4.0f);
                    EmitTexturedBox(bbs[B_SIDEWALK], {ix - 6.9f, 0.032f, iz + off}, {1.45f, 0.004f, 0.34f}, {0.98f, 0.98f, 0.99f}, 4.0f);
                }

                // Skip overhead traffic booms on Sunset Bay's elevated overpass at x = -42
                if (i == 0 && rx == 1) continue;

                // Cantilever steel traffic signal gantry + model + HDR green/amber/red lenses
                float gxPos = ix + 6.45f;
                float gzPos = iz + 6.45f;
                EmitTexturedBox(bbs[B_STEEL], {gxPos, 2.85f, gzPos}, {0.14f, 2.85f, 0.14f}, {0.24f, 0.27f, 0.32f}, 4.0f);
                EmitTexturedBox(bbs[B_STEEL], {ix + 2.8f, 5.45f, gzPos}, {3.65f, 0.11f, 0.11f}, {0.24f, 0.27f, 0.32f}, 4.0f);
                addProp(assets.trafficLight, {ix + 2.2f, 4.35f, gzPos}, eng::kHalfPi);
                bool greenNS = ((rx + rz) & 1) == 0;
                EmitTexturedBox(bbs[B_NEON], {ix + 2.2f, 4.82f, gzPos - 0.18f}, {0.14f, 0.14f, 0.08f},
                                greenNS ? eng::Vec3{0.15f, 1.0f, 0.42f} : eng::Vec3{1.0f, 0.18f, 0.12f}, 2.0f, false, false, false, true);
                EmitTexturedBox(bbs[B_NEON], {ix + 0.6f, 5.15f, gzPos}, {0.12f, 0.12f, 0.12f},
                                greenNS ? eng::Vec3{0.18f, 1.0f, 0.45f} : eng::Vec3{1.0f, 0.62f, 0.14f}, 2.0f, false, false, false, true);
            }
        }

        // Coastal Seawalls (Sunset Bay opens East promenade x=+kIslandHalf, z in [-88, +88] onto golden Beach!)
        auto addWallSegments = [&](bool alongX, float fixedC, float spanC, float gapMin, float gapMax) {
            auto seg = [&](float s0, float s1) {
                if (s1 - s0 < 1.5f) return;
                float mid = (s0 + s1) * 0.5f;
                float hl = (s1 - s0) * 0.5f;
                if (alongX) {
                    EmitTexturedBox(bbs[B_SEAWALL], {mid, 0.35f, fixedC}, {hl, 0.55f, 0.42f}, {0.84f, 0.86f, 0.88f}, 8.0f);
                    m_staticBodies.push_back(physics.CreateStaticBox({mid, 0.35f, fixedC}, {hl, 0.55f, 0.42f}, 0.7f, 0.1f));
                } else {
                    EmitTexturedBox(bbs[B_SEAWALL], {fixedC, 0.35f, mid}, {0.42f, 0.55f, hl}, {0.84f, 0.86f, 0.88f}, 8.0f);
                    m_staticBodies.push_back(physics.CreateStaticBox({fixedC, 0.35f, mid}, {0.42f, 0.55f, hl}, 0.7f, 0.1f));
                }
            };
            if (gapMax > gapMin) {
                seg(spanC - kIslandHalf, gapMin);
                seg(gapMax, spanC + kIslandHalf);
            } else {
                seg(spanC - kIslandHalf, spanC + kIslandHalf);
            }
        };
        addWallSegments(true,  isl.oz + kIslandHalf, isl.ox, isl.connN ? (isl.ox - 6.7f) : 0.0f, isl.connN ? (isl.ox + 6.7f) : -1.0f);
        addWallSegments(true,  isl.oz - kIslandHalf, isl.ox, isl.connS ? (isl.ox - 6.7f) : 0.0f, isl.connS ? (isl.ox + 6.7f) : -1.0f);
        if (i == 0) {
            // Open east coast of Sunset Bay onto sandy Miami Beach!
            addWallSegments(false, isl.ox + kIslandHalf, isl.oz, isl.oz - 88.0f, isl.oz + 88.0f);
        } else {
            addWallSegments(false, isl.ox + kIslandHalf, isl.oz, isl.connE ? (isl.oz - 6.7f) : 0.0f, isl.connE ? (isl.oz + 6.7f) : -1.0f);
        }
        addWallSegments(false, isl.ox - kIslandHalf, isl.oz, isl.connW ? (isl.oz - 6.7f) : 0.0f, isl.connW ? (isl.oz + 6.7f) : -1.0f);

        // 2. City Blocks inside 6x6 Grid
        constexpr float kBlockCenters[6] = {-108.0f, -63.0f, -21.0f, 21.0f, 63.0f, 108.0f};
        for (int gz = 0; gz < 6; ++gz) {
            for (int gx = 0; gx < 6; ++gx) {
                float bx = isl.ox + kBlockCenters[gx];
                float bz = isl.oz + kBlockCenters[gz];
                float blockHalf = (gx == 0 || gx == 5 || gz == 0 || gz == 5) ? 14.0f : 15.2f;

                // Keep central Sunset Bay elevated overpass corridor (-42 road) clear
                if (i == 0 && fabsf(kBlockCenters[gx] + 42.0f) < 12.0f) continue;

                // Raised travertine/concrete sidewalk plaza pad
                EmitTexturedBox(bbs[B_SIDEWALK],
                                {bx, 0.06f, bz}, {blockHalf, 0.08f, blockHalf},
                                {0.88f, 0.87f, 0.85f}, 10.0f);

                // Boulevard Palms + Street Lamps with glowing HDR lantern heads
                auto addGlowingLamp = [&](float lx, float ly, float lz, float yaw) {
                    addProp(assets.streetLamp, {lx, ly, lz}, yaw);
                    EmitTexturedBox(bbs[B_NEON], {lx, ly + 5.55f, lz}, {0.26f, 0.14f, 0.26f},
                                    {1.0f, 0.82f, 0.45f}, 2.0f, false, false, false, true);
                };

                if ((gx + gz) % 2 == 0) {
                    addProp(assets.palm, {bx - blockHalf + 1.4f, 0.14f, bz - blockHalf + 1.4f}, Rng01(seed) * 6.28f);
                    addGlowingLamp(bx + blockHalf - 1.15f, 0.14f, bz + blockHalf - 1.15f, 0.0f);
                } else {
                    addProp(assets.palm, {bx + blockHalf - 1.4f, 0.14f, bz - blockHalf + 1.4f}, Rng01(seed) * 6.28f);
                    if (gx >= 1 && gx <= 4 && gz >= 1 && gz <= 4) {
                        addGlowingLamp(bx - blockHalf + 1.15f, 0.14f, bz + blockHalf - 1.15f, eng::kHalfPi);
                    }
                }

                // Bus-stop shelter & billboard along Sunset Bay central corridor (x = +-21)
                if (i == 0 && (gx == 2 || gx == 3) && (gz == 2 || gz == 4)) {
                    float sideX = (gx == 2) ? (bx + blockHalf - 1.3f) : (bx - blockHalf + 1.3f);
                    EmitTexturedBox(bbs[B_STEEL], {sideX, 1.35f, bz - 5.2f}, {0.08f, 1.20f, 1.90f}, {0.30f, 0.34f, 0.40f}, 4.0f);
                    EmitTexturedBox(bbs[B_STEEL], {sideX, 2.55f, bz - 5.2f}, {0.85f, 0.07f, 2.15f}, {0.35f, 0.38f, 0.44f}, 4.0f);
                    EmitTexturedBox(bbs[B_BILLBOARD], {sideX + ((gx == 2) ? 0.10f : -0.10f), 1.35f, bz - 5.2f},
                                    {0.05f, 0.95f, 1.45f}, {1.0f, 1.0f, 1.0f}, 4.0f, false, false, false, true);
                }

                // Urban Fountain Parks (selected coastal + downtown civic plazas)
                bool isPark = ((gx == 0 || gx == 5 || gz == 0 || gz == 5) && Rng01(seed) < 0.22f)
                           || (i == 0 && gx == 3 && gz == 1)
                           || (i == 1 && gx == 2 && gz == 3);
                if (isPark) {
                    EmitTexturedBox(bbs[B_GRASS],
                                    {bx, 0.15f, bz}, {blockHalf - 1.5f, 0.04f, blockHalf - 1.5f},
                                    {1.0f, 1.0f, 1.0f}, 9.0f);
                    // Cross pathways
                    EmitTexturedBox(bbs[B_SIDEWALK], {bx, 0.17f, bz}, {1.35f, 0.03f, blockHalf - 1.5f}, {0.88f, 0.86f, 0.82f}, 6.0f);
                    EmitTexturedBox(bbs[B_SIDEWALK], {bx, 0.17f, bz}, {blockHalf - 1.5f, 0.03f, 1.35f}, {0.88f, 0.86f, 0.82f}, 6.0f);
                    // Central Tiered Stone Fountain with Glowing Turquoise Water Basin
                    EmitTexturedBox(bbs[B_SEAWALL], {bx, 0.45f, bz}, {3.2f, 0.32f, 3.2f}, {0.88f, 0.86f, 0.82f}, 6.0f);
                    EmitTexturedBox(bbs[B_NEON],    {bx, 0.78f, bz}, {2.7f, 0.05f, 2.7f}, {0.16f, 0.86f, 0.96f}, 4.0f, false, false, false, true);
                    EmitTexturedBox(bbs[B_SEAWALL], {bx, 1.35f, bz}, {0.65f, 0.60f, 0.65f}, {0.90f, 0.88f, 0.84f}, 4.0f);
                    EmitTexturedBox(bbs[B_NEON],    {bx, 2.02f, bz}, {0.35f, 0.16f, 0.35f}, {0.42f, 0.96f, 1.00f}, 2.0f, false, false, false, true);
                    m_staticBodies.push_back(physics.CreateStaticBox({bx, 0.65f, bz}, {3.2f, 0.65f, 3.2f}));

                    addProp(assets.palm, {bx - 6.8f, 0.18f, bz - 6.5f}, Rng01(seed) * 6.28f, 1.10f, 1.10f, 1.10f);
                    addProp(assets.palm, {bx + 6.8f, 0.18f, bz + 6.5f}, Rng01(seed) * 6.28f, 1.00f, 1.00f, 1.00f);
                    addProp(assets.palm, {bx + 6.5f, 0.18f, bz - 6.8f}, Rng01(seed) * 6.28f, 0.92f, 0.92f, 0.92f);
                    continue;
                }

                // Multi-Archetype Living Skyscrapers, Miami Condos & Commercial Nightlife Blocks
                int archetype = static_cast<int>(RngNext(seed) % 3); // 0=Mirrored Glass Tower, 1=Miami Condo w/ Balconies, 2=Nightlife Commercial
                bool isDowntown = (i == 1) || (fabsf(kBlockCenters[gx]) <= 22.0f && fabsf(kBlockCenters[gz]) <= 22.0f);
                float baseW = blockHalf - 2.3f - Rng01(seed) * 1.4f;
                float baseD = blockHalf - 2.3f - Rng01(seed) * 1.4f;
                float lobbyH = 4.2f;
                float towerH = (isDowntown ? 32.0f : 17.0f) + Rng01(seed) * (isDowntown ? 38.0f : 22.0f);
                if (archetype == 2) towerH = std::min(towerH, 23.0f);

                // Single clean static Jolt bounding collider for the building footprint
                m_staticBodies.push_back(physics.CreateStaticBox(
                    {bx, 0.14f + towerH * 0.5f, bz},
                    {baseW * 0.98f, towerH * 0.5f, baseD * 0.98f},
                    0.75f, 0.05f
                ));

                // Ground-floor Illuminated Street Storefronts on EVERY building!
                float storeW = baseW * 0.96f;
                float storeD = baseD * 0.96f;
                EmitTexturedBox(bbs[B_STORE],
                                {bx, 0.14f + lobbyH * 0.5f, bz},
                                {storeW, lobbyH * 0.5f, storeD},
                                {1.0f, 1.0f, 1.0f}, 16.0f, false, false, true, false);
                // Corner architectural colonnade piers framing storefronts
                for (float sx : {-1.0f, 1.0f}) {
                    for (float sz : {-1.0f, 1.0f}) {
                        EmitTexturedBox(bbs[B_SIDEWALK],
                                        {bx + sx * (baseW - 0.35f), 0.14f + lobbyH * 0.5f, bz + sz * (baseD - 0.35f)},
                                        {0.52f, lobbyH * 0.5f + 0.05f, 0.52f}, {0.72f, 0.72f, 0.75f}, 6.0f);
                    }
                }
                // Stylish Stone Cornice / Promenade Slab separating lobby & tower shaft
                EmitTexturedBox(bbs[B_SIDEWALK],
                                {bx, 0.14f + lobbyH + 0.25f, bz},
                                {baseW + 0.18f, 0.25f, baseD + 0.18f},
                                {0.68f, 0.70f, 0.74f}, 10.0f);

                // Colorful cantilevered street-level awning canopies on road-facing walls
                const eng::Vec3 awningCol = kAwningPalette[RngNext(seed) % 5];
                const eng::Vec3 neonCol   = kNeonPalette[RngNext(seed) % 5];

                if (archetype == 0) {
                    // Archetype 0: Mirror-Glass Setback Skyscraper + Exterior Steel Fins + Neon Crown + Spire Beacon
                    float tintPick = Rng01(seed);
                    eng::Vec3 glassTint = (tintPick < 0.28f) ? eng::Vec3{0.68f, 0.88f, 1.00f}
                                        : ((tintPick < 0.56f) ? eng::Vec3{0.64f, 0.96f, 0.90f}
                                        : ((tintPick < 0.82f) ? eng::Vec3{0.84f, 0.88f, 0.96f}
                                                              : eng::Vec3{0.96f, 0.82f, 0.70f}));

                    float bodyH = std::max(8.0f, towerH - lobbyH - 0.5f);
                    float lowerH = bodyH * 0.62f;
                    float upperH = bodyH - lowerH;
                    float lowerW = baseW * 0.88f;
                    float lowerD = baseD * 0.88f;
                    float upperW = lowerW * 0.78f;
                    float upperD = lowerD * 0.78f;

                    float y0 = 0.14f + lobbyH + 0.5f;
                    EmitTexturedBox(bbs[B_GLASS], {bx, y0 + lowerH * 0.5f, bz}, {lowerW, lowerH * 0.5f, lowerD}, glassTint, 16.0f);

                    // Exterior brushed aluminum vertical architectural fins
                    for (float side : {-0.55f, 0.0f, 0.55f}) {
                        EmitTexturedBox(bbs[B_STEEL], {bx + side * lowerW, y0 + lowerH * 0.5f, bz},
                                        {0.24f, lowerH * 0.5f, lowerD + 0.16f}, {0.42f, 0.46f, 0.54f}, 8.0f);
                        EmitTexturedBox(bbs[B_STEEL], {bx, y0 + lowerH * 0.5f, bz + side * lowerD},
                                        {lowerW + 0.16f, lowerH * 0.5f, 0.24f}, {0.42f, 0.46f, 0.54f}, 8.0f);
                    }

                    // Upper tapered glass tier + glowing HDR neon crown band
                    float y1 = y0 + lowerH;
                    EmitTexturedBox(bbs[B_GLASS], {bx, y1 + upperH * 0.5f, bz}, {upperW, upperH * 0.5f, upperD}, glassTint, 16.0f);
                    EmitTexturedBox(bbs[B_NEON],  {bx, y1 + upperH - 0.45f, bz},
                                    {upperW + 0.14f, 0.22f, upperD + 0.14f}, neonCol, 4.0f, false, false, false, true);

                    // Glowing Lobby Canopy Strip
                    EmitTexturedBox(bbs[B_NEON], {bx, 0.14f + lobbyH - 0.15f, bz + baseD + 0.45f},
                                    {baseW * 0.45f, 0.10f, 0.45f}, neonCol, 4.0f, false, false, false, true);

                    // Rooftop Mechanical Penthouse + Tall Spire & Red Aviation Beacon
                    float crownY = y1 + upperH;
                    float pentH = 3.2f + Rng01(seed) * 3.0f;
                    EmitTexturedBox(bbs[B_STEEL], {bx, crownY + pentH * 0.5f, bz},
                                    {upperW * 0.52f, pentH * 0.5f, upperD * 0.52f}, {0.46f, 0.50f, 0.58f}, 6.0f);
                    if (towerH > 26.0f) {
                        float spireH = 8.0f + Rng01(seed) * 8.0f;
                        float spireBase = crownY + pentH;
                        EmitTexturedBox(bbs[B_STEEL], {bx, spireBase + spireH * 0.5f, bz},
                                        {0.18f, spireH * 0.5f, 0.18f}, {0.62f, 0.66f, 0.72f}, 4.0f);
                        EmitTexturedBox(bbs[B_NEON], {bx, spireBase + spireH + 0.22f, bz},
                                        {0.28f, 0.28f, 0.28f}, {1.0f, 0.12f, 0.10f}, 2.0f, false, false, false, true);
                    }
                } else if (archetype == 1) {
                    // Archetype 1: Miami Modernist Condo / Resort Hotel w/ 3D Protruding Balconies
                    float tintPick = Rng01(seed);
                    eng::Vec3 condoTint = (tintPick < 0.40f) ? eng::Vec3{0.98f, 0.95f, 0.90f}
                                        : ((tintPick < 0.75f) ? eng::Vec3{0.96f, 0.89f, 0.84f}
                                                              : eng::Vec3{0.88f, 0.94f, 0.96f});
                    float shaftH = std::max(8.0f, towerH - lobbyH - 0.5f);
                    float shaftW = baseW * 0.86f;
                    float shaftD = baseD * 0.86f;
                    float y0 = 0.14f + lobbyH + 0.5f;
                    EmitTexturedBox(bbs[B_TOWER], {bx, y0 + shaftH * 0.5f, bz}, {shaftW, shaftH * 0.5f, shaftD}, condoTint, 15.0f);

                    // Real 3D wrap-around resort balconies every 4.2m + dark glass railings
                    int numBalc = std::min(8, static_cast<int>(shaftH / 4.2f));
                    for (int bi = 1; bi < numBalc; ++bi) {
                        float by = y0 + static_cast<float>(bi) * 4.2f;
                        EmitTexturedBox(bbs[B_SIDEWALK], {bx, by, bz},
                                        {shaftW + 0.70f, 0.14f, shaftD + 0.70f}, {0.92f, 0.90f, 0.86f}, 8.0f);
                        EmitTexturedBox(bbs[B_GLASS], {bx, by + 0.42f, bz},
                                        {shaftW + 0.66f, 0.28f, shaftD + 0.66f}, {0.58f, 0.82f, 0.95f}, 12.0f);
                    }

                    // Hotel Roof Cornice + Warm Gold/Cyan Neon Edge Strip + Entrance Awning
                    EmitTexturedBox(bbs[B_NEON], {bx, y0 + shaftH - 0.28f, bz},
                                    {shaftW + 0.18f, 0.16f, shaftD + 0.18f}, neonCol, 4.0f, false, false, false, true);
                    EmitTexturedBox(bbs[B_STEEL], {bx, 0.14f + 3.05f, bz + baseD + 0.70f},
                                    {baseW * 0.62f, 0.12f, 0.80f}, awningCol, 4.0f);
                    EmitTexturedBox(bbs[B_STEEL], {bx, 0.14f + 3.05f, bz - baseD - 0.70f},
                                    {baseW * 0.62f, 0.12f, 0.80f}, awningCol, 4.0f);
                } else {
                    // Archetype 2: GTA Downtown Nightlife & Brick Commercial Block w/ Awnings & HDR LED Billboards
                    float shaftH = std::max(7.0f, towerH - lobbyH - 0.5f);
                    float shaftW = baseW * 0.88f;
                    float shaftD = baseD * 0.88f;
                    float y0 = 0.14f + lobbyH + 0.5f;
                    eng::Vec3 brickTint = {0.98f, 0.90f + Rng01(seed) * 0.10f, 0.86f};
                    EmitTexturedBox(bbs[B_BRICK], {bx, y0 + shaftH * 0.5f, bz}, {shaftW, shaftH * 0.5f, shaftD}, brickTint, 14.0f);

                    // Rooftop Limestone Cornice Trim
                    EmitTexturedBox(bbs[B_SIDEWALK], {bx, y0 + shaftH + 0.35f, bz},
                                    {shaftW + 0.35f, 0.35f, shaftD + 0.35f}, {0.78f, 0.76f, 0.72f}, 8.0f);

                    // 4-sided 3D Colorful Storefront Awnings
                    EmitTexturedBox(bbs[B_SIDEWALK], {bx, 0.14f + 3.02f, bz + storeD + 0.72f},
                                    {storeW * 0.78f, 0.13f, 0.78f}, awningCol, 4.0f);
                    EmitTexturedBox(bbs[B_SIDEWALK], {bx, 0.14f + 3.02f, bz - storeD - 0.72f},
                                    {storeW * 0.78f, 0.13f, 0.78f}, awningCol, 4.0f);
                    EmitTexturedBox(bbs[B_SIDEWALK], {bx + storeW + 0.72f, 0.14f + 3.02f, bz},
                                    {0.78f, 0.13f, storeD * 0.78f}, awningCol, 4.0f);
                    EmitTexturedBox(bbs[B_SIDEWALK], {bx - storeW - 0.72f, 0.14f + 3.02f, bz},
                                    {0.78f, 0.13f, storeD * 0.78f}, awningCol, 4.0f);

                    // Facade & Rooftop HDR Graphic LED Billboards!
                    float bbW = std::min(7.2f, shaftW * 0.75f);
                    float bbH = 3.2f;
                    EmitTexturedBox(bbs[B_BILLBOARD], {bx, y0 + shaftH * 0.55f, bz + shaftD + 0.22f},
                                    {bbW, bbH, 0.14f}, {1.0f, 1.0f, 1.0f}, 4.0f, false, false, false, true);
                    EmitTexturedBox(bbs[B_BILLBOARD], {bx + shaftW + 0.22f, y0 + shaftH * 0.55f, bz},
                                    {0.14f, bbH, bbW}, {1.0f, 1.0f, 1.0f}, 4.0f, false, false, false, true);

                    if (Rng01(seed) > 0.30f) {
                        // Rooftop steel billboard truss + large skyline HDR LED sign
                        float roofTop = y0 + shaftH + 0.7f;
                        EmitTexturedBox(bbs[B_STEEL], {bx - 3.6f, roofTop + 1.8f, bz}, {0.22f, 1.8f, 0.22f}, {0.32f, 0.36f, 0.42f}, 4.0f);
                        EmitTexturedBox(bbs[B_STEEL], {bx + 3.6f, roofTop + 1.8f, bz}, {0.22f, 1.8f, 0.22f}, {0.32f, 0.36f, 0.42f}, 4.0f);
                        EmitTexturedBox(bbs[B_BILLBOARD], {bx, roofTop + 3.4f, bz},
                                        {6.4f, 2.6f, 0.22f}, {1.0f, 1.0f, 1.0f}, 4.0f, false, false, false, true);
                    }
                }

                m_minimapRects.push_back({bx - baseW, bz - baseD, bx + baseW, bz + baseD, 2});
            }
        }

        // Sunset Bay Coastal Golden Sandy Beach & Ocean Boardwalk Pier!
        if (i == 0) {
            std::vector<eng::Vec3> beachColVerts;
            std::vector<uint32_t> beachColIdx;

            // Promenade sand apron behind seawall gap (x = 128..134, z in [-92, +92])
            EmitTexturedBox(bbs[B_SAND], {130.8f, -0.05f, 0.0f}, {3.0f, 0.08f, 92.0f}, {1.0f, 1.0f, 1.0f}, 12.0f);
            // Gently sloped sandy shoreline descending into ocean waves
            EmitQuadSlope(
                bbs[B_SAND], beachColVerts, beachColIdx,
                {133.4f,  0.03f, -94.0f},
                {133.4f,  0.03f,  94.0f},
                {178.0f, -0.86f,  94.0f},
                {178.0f, -0.86f, -94.0f},
                {1.0f, 1.0f, 1.0f}, 12.0f, 4.0f, false
            );
            m_staticBodies.push_back(physics.CreateStaticTriangleMesh(beachColVerts, beachColIdx, 0.85f));
            m_minimapRects.push_back({133.4f, -94.0f, 176.0f, 94.0f, 0});

            // Beachfront Palms along golden coast
            for (int pk = -4; pk <= 4; ++pk) {
                if (pk == 0) continue;
                float pz = static_cast<float>(pk) * 19.0f;
                addProp(assets.palm, {136.5f, 0.0f, pz}, static_cast<float>(pk) * 1.1f, 1.08f, 1.08f, 1.08f);
            }

            // Wooden / Concrete Coastal Boardwalk Pier extending out over the ocean (x = 132..202, z in [-4.5, +4.5])
            // Sloped approach ramp x = 132..148 -> flat ocean deck x = 148..202 at y = 0.70m
            std::vector<eng::Vec3> pierColVerts;
            std::vector<uint32_t> pierColIdx;
            EmitQuadSlope(
                bbs[B_SIDEWALK], pierColVerts, pierColIdx,
                {132.5f,  0.04f, -4.5f},
                {132.5f,  0.04f,  4.5f},
                {148.0f,  0.70f,  4.5f},
                {148.0f,  0.70f, -4.5f},
                {0.82f, 0.72f, 0.60f}, 2.0f, 3.0f, false
            );
            m_staticBodies.push_back(physics.CreateStaticTriangleMesh(pierColVerts, pierColIdx, 0.90f));

            EmitTexturedBox(bbs[B_SIDEWALK], {175.0f, 0.45f, 0.0f}, {27.0f, 0.25f, 4.5f}, {0.82f, 0.72f, 0.60f}, 8.0f);
            m_staticBodies.push_back(physics.CreateStaticBox({175.0f, 0.45f, 0.0f}, {27.0f, 0.25f, 4.5f}, 0.90f));
            m_minimapRects.push_back({133.4f, -4.5f, 202.0f, 4.5f, 1});

            // Pier Support Pilings + Side Guardrails + Glowing Ocean Lanterns
            for (float px = 152.0f; px <= 200.0f; px += 12.0f) {
                for (float sz : {-4.15f, 4.15f}) {
                    EmitTexturedBox(bbs[B_SEAWALL], {px, -0.75f, sz}, {0.28f, 1.0f, 0.28f}, {0.58f, 0.52f, 0.45f}, 4.0f);
                    EmitTexturedBox(bbs[B_STEEL],   {px,  1.25f, sz}, {0.10f, 0.55f, 0.10f}, {0.36f, 0.34f, 0.32f}, 4.0f);
                    EmitTexturedBox(bbs[B_NEON],    {px,  1.92f, sz}, {0.18f, 0.18f, 0.18f}, {1.0f, 0.76f, 0.36f}, 2.0f, false, false, false, true);
                }
            }
            EmitTexturedBox(bbs[B_STEEL], {175.0f, 1.32f, -4.15f}, {27.0f, 0.08f, 0.08f}, {0.42f, 0.38f, 0.34f}, 6.0f);
            EmitTexturedBox(bbs[B_STEEL], {175.0f, 1.32f,  4.15f}, {27.0f, 0.08f, 0.08f}, {0.42f, 0.38f, 0.34f}, 6.0f);
        }

        finalizeChunk(bbs, {isl.ox, 18.0f, isl.oz}, 240.0f);
    }

    // 2. Build 4 Suspension Bridges linking all 4 islands (+ Neon Architectural Tower Accent Strips)
    struct BridgeSpec { bool ns; float axis; float s0; float s1; };
    const BridgeSpec bridges[4] = {
        {true,  0.0f,           133.4f,  kIslandStride - 133.4f},
        {true,  -kIslandStride, 133.4f,  kIslandStride - 133.4f},
        {false, 0.0f,          -kIslandStride + 133.4f, -133.4f},
        {false, kIslandStride, -kIslandStride + 133.4f, -133.4f},
    };

    for (size_t bi = 0; bi < 4; ++bi) {
        const auto& br = bridges[bi];
        std::array<BatchBuilder, static_cast<int>(eng::ProcMatId::Count)> bbs;
        float mid = (br.s0 + br.s1) * 0.5f;
        float halfLen = (br.s1 - br.s0) * 0.5f + 1.0f;
        float t1 = br.s0 + (br.s1 - br.s0) * 0.30f;
        float t2 = br.s0 + (br.s1 - br.s0) * 0.70f;

        if (br.ns) {
            EmitTexturedBox(bbs[B_ASPHALT],
                            {br.axis, -0.35f, mid}, {6.20f, 0.35f, halfLen}, {1.0f, 1.0f, 1.0f}, 12.0f, true, true);
            EmitTexturedBox(bbs[B_SIDEWALK],
                            {br.axis - 6.35f, 0.36f, mid}, {0.26f, 0.46f, halfLen - 1.0f}, {0.78f, 0.80f, 0.84f}, 8.0f);
            EmitTexturedBox(bbs[B_SIDEWALK],
                            {br.axis + 6.35f, 0.36f, mid}, {0.26f, 0.46f, halfLen - 1.0f}, {0.78f, 0.80f, 0.84f}, 8.0f);

            m_staticBodies.push_back(physics.CreateStaticBox({br.axis, -0.35f, mid}, {6.20f, 0.35f, halfLen}, 0.92f));
            m_staticBodies.push_back(physics.CreateStaticBox({br.axis - 6.35f, 0.42f, mid}, {0.26f, 0.52f, halfLen - 1.0f}, 0.6f));
            m_staticBodies.push_back(physics.CreateStaticBox({br.axis + 6.35f, 0.42f, mid}, {0.26f, 0.52f, halfLen - 1.0f}, 0.6f));
            m_minimapRects.push_back({br.axis - 6.5f, br.s0, br.axis + 6.5f, br.s1, 1});
        } else {
            EmitTexturedBox(bbs[B_ASPHALT],
                            {mid, -0.35f, br.axis}, {halfLen, 0.35f, 6.20f}, {1.0f, 1.0f, 1.0f}, 12.0f, false, true);
            EmitTexturedBox(bbs[B_SIDEWALK],
                            {mid, 0.36f, br.axis - 6.35f}, {halfLen - 1.0f, 0.46f, 0.26f}, {0.78f, 0.80f, 0.84f}, 8.0f);
            EmitTexturedBox(bbs[B_SIDEWALK],
                            {mid, 0.36f, br.axis + 6.35f}, {halfLen - 1.0f, 0.46f, 0.26f}, {0.78f, 0.80f, 0.84f}, 8.0f);

            m_staticBodies.push_back(physics.CreateStaticBox({mid, -0.35f, br.axis}, {halfLen, 0.35f, 6.20f}, 0.92f));
            m_staticBodies.push_back(physics.CreateStaticBox({mid, 0.42f, br.axis - 6.35f}, {halfLen - 1.0f, 0.52f, 0.26f}, 0.6f));
            m_staticBodies.push_back(physics.CreateStaticBox({mid, 0.42f, br.axis + 6.35f}, {halfLen - 1.0f, 0.52f, 0.26f}, 0.6f));
            m_minimapRects.push_back({br.s0, br.axis - 6.5f, br.s1, br.axis + 6.5f, 1});
        }

        const eng::Vec3 bridgeNeon = (bi & 1u) ? eng::Vec3{1.0f, 0.72f, 0.24f} : eng::Vec3{0.18f, 0.90f, 1.0f};
        for (float tc : {t1, t2}) {
            for (float side : {-6.75f, 6.75f}) {
                eng::Vec3 p = br.ns ? eng::Vec3{br.axis + side, 12.5f, tc} : eng::Vec3{tc, 12.5f, br.axis + side};
                EmitTexturedBox(bbs[B_STEEL], p, {0.85f, 14.5f, 0.85f}, {0.58f, 0.64f, 0.72f}, 6.0f);
                // Vertical HDR bridge accent light strip
                eng::Vec3 nHalf = br.ns ? eng::Vec3{0.14f, 11.0f, 0.96f} : eng::Vec3{0.96f, 11.0f, 0.14f};
                EmitTexturedBox(bbs[B_NEON], {p.x, 14.0f, p.z}, nHalf, bridgeNeon, 4.0f, false, false, false, true);
                m_staticBodies.push_back(physics.CreateStaticBox(p, {0.85f, 14.5f, 0.85f}));
            }
            eng::Vec3 crossbar = br.ns ? eng::Vec3{br.axis, 25.4f, tc} : eng::Vec3{tc, 25.4f, br.axis};
            eng::Vec3 cbHalf   = br.ns ? eng::Vec3{6.8f, 0.85f, 0.75f} : eng::Vec3{0.75f, 0.85f, 6.8f};
            EmitTexturedBox(bbs[B_STEEL], crossbar, cbHalf, {0.58f, 0.64f, 0.72f}, 6.0f);
        }

        for (int k = 0; k < 5; ++k) {
            float s = eng::Lerp(br.s0 + 10.0f, br.s1 - 10.0f, static_cast<float>(k) / 4.0f);
            if (br.ns) {
                addProp(assets.streetLamp, {br.axis - 5.9f, 0.75f, s}, -eng::kHalfPi);
                addProp(assets.streetLamp, {br.axis + 5.9f, 0.75f, s},  eng::kHalfPi);
                EmitTexturedBox(bbs[B_NEON], {br.axis - 5.9f, 6.30f, s}, {0.22f, 0.12f, 0.22f}, {1.0f, 0.80f, 0.42f}, 2.0f, false, false, false, true);
                EmitTexturedBox(bbs[B_NEON], {br.axis + 5.9f, 6.30f, s}, {0.22f, 0.12f, 0.22f}, {1.0f, 0.80f, 0.42f}, 2.0f, false, false, false, true);
            } else {
                addProp(assets.streetLamp, {s, 0.75f, br.axis - 5.9f}, eng::kPi);
                addProp(assets.streetLamp, {s, 0.75f, br.axis + 5.9f}, 0.0f);
                EmitTexturedBox(bbs[B_NEON], {s, 6.30f, br.axis - 5.9f}, {0.22f, 0.12f, 0.22f}, {1.0f, 0.80f, 0.42f}, 2.0f, false, false, false, true);
                EmitTexturedBox(bbs[B_NEON], {s, 6.30f, br.axis + 5.9f}, {0.22f, 0.12f, 0.22f}, {1.0f, 0.80f, 0.42f}, 2.0f, false, false, false, true);
            }
        }

        eng::Vec3 chCenter = br.ns ? eng::Vec3{br.axis, 10.0f, mid} : eng::Vec3{mid, 10.0f, br.axis};
        finalizeChunk(bbs, chCenter, 85.0f);
    }

    // 3. Elevated Highway Overpass + 3 Stunt Jump Ramps
    {
        std::array<BatchBuilder, static_cast<int>(eng::ProcMatId::Count)> bbs;
        std::vector<eng::Vec3> colVerts;
        std::vector<uint32_t> colIdx;

        auto addRamp = [&](const eng::Vec3& basePos, float yaw, float width, float length, float height) {
            float hw = width * 0.5f;
            auto xform = [&](const eng::Vec3& lp) -> eng::Vec3 {
                return basePos + eng::RotateY(lp, yaw);
            };
            eng::Vec3 fl = xform({-hw, 0.0f, 0.0f});
            eng::Vec3 fr = xform({ hw, 0.0f, 0.0f});
            eng::Vec3 br = xform({ hw, height, length});
            eng::Vec3 bl = xform({-hw, height, length});
            eng::Vec3 gbr = xform({ hw, 0.0f, length});
            eng::Vec3 gbl = xform({-hw, 0.0f, length});

            auto& rb = bbs[B_ASPHALT];
            auto& sb = bbs[B_STEEL];
            EmitQuadSlope(rb, colVerts, colIdx, fl, fr, br, bl, {1.0f, 1.0f, 1.0f}, 1.0f, length / 12.0f, true);
            EmitQuadSlope(sb, colVerts, colIdx, fr, gbr, br, br, {0.85f, 0.65f, 0.25f}, 1.0f, 1.0f, false);
            EmitQuadSlope(sb, colVerts, colIdx, gbl, fl, bl, bl, {0.85f, 0.65f, 0.25f}, 1.0f, 1.0f, false);
            EmitQuadSlope(sb, colVerts, colIdx, gbl, gbr, br, bl, {0.62f, 0.66f, 0.72f}, 2.0f, 1.0f, false);
            m_minimapRects.push_back({basePos.x - hw, basePos.z, basePos.x + hw, basePos.z + length, 3});
        };

        addRamp({3.1f, 0.0f, 54.0f}, 0.0f, 5.2f, 15.0f, 3.2f);
        addRamp({-295.0f, 0.0f, 0.0f}, eng::kHalfPi, 5.5f, 14.0f, 3.0f);
        addRamp({42.0f, 0.0f, 360.0f}, 0.0f, 5.6f, 15.0f, 3.3f);

        addRamp({-42.0f, 0.0f, -95.0f}, 0.0f, 9.2f, 47.0f, 5.6f);
        addRamp({-42.0f, 0.0f,  95.0f}, eng::kPi, 9.2f, 47.0f, 5.6f);
        EmitTexturedBox(bbs[B_ASPHALT],
                        {-42.0f, 5.30f, 0.0f}, {4.6f, 0.30f, 48.0f}, {1.0f, 1.0f, 1.0f}, 12.0f, true, true);
        m_staticBodies.push_back(physics.CreateStaticBox({-42.0f, 5.30f, 0.0f}, {4.6f, 0.30f, 48.0f}, 0.92f));
        EmitTexturedBox(bbs[B_STEEL],
                        {-46.8f, 6.0f, 0.0f}, {0.20f, 0.45f, 48.0f}, {0.72f, 0.76f, 0.82f}, 8.0f);
        EmitTexturedBox(bbs[B_STEEL],
                        {-37.2f, 6.0f, 0.0f}, {0.20f, 0.45f, 48.0f}, {0.72f, 0.76f, 0.82f}, 8.0f);
        // Subtle neon safety edge strips along elevated overpass
        EmitTexturedBox(bbs[B_NEON],
                        {-46.6f, 6.46f, 0.0f}, {0.06f, 0.05f, 47.5f}, {1.0f, 0.65f, 0.18f}, 4.0f, false, false, false, true);
        EmitTexturedBox(bbs[B_NEON],
                        {-37.4f, 6.46f, 0.0f}, {0.06f, 0.05f, 47.5f}, {1.0f, 0.65f, 0.18f}, 4.0f, false, false, false, true);

        m_staticBodies.push_back(physics.CreateStaticBox({-46.8f, 6.0f, 0.0f}, {0.20f, 0.45f, 48.0f}));
        m_staticBodies.push_back(physics.CreateStaticBox({-37.2f, 6.0f, 0.0f}, {0.20f, 0.45f, 48.0f}));
        for (float pz : {-36.0f, 0.0f, 36.0f}) {
            EmitTexturedBox(bbs[B_SIDEWALK],
                            {-42.0f, 2.5f, pz}, {1.2f, 2.5f, 1.2f}, {0.65f, 0.67f, 0.70f}, 6.0f);
            m_staticBodies.push_back(physics.CreateStaticBox({-42.0f, 2.5f, pz}, {1.2f, 2.5f, 1.2f}));
        }
        m_minimapRects.push_back({-46.6f, -95.0f, -37.4f, 95.0f, 3});

        m_staticBodies.push_back(physics.CreateStaticTriangleMesh(colVerts, colIdx, 0.92f));
        finalizeChunk(bbs, {-42.0f, 3.0f, 60.0f}, 420.0f);
    }

    // 4. Unit Box Mesh (used for dynamic Jolt props + flashing Police Lightbars)
    {
        BatchBuilder bb;
        EmitTexturedBox(bb, {0.0f, 0.0f, 0.0f}, {0.5f, 0.5f, 0.5f}, {1.0f, 1.0f, 1.0f}, 2.0f, false, false, false, true);
        m_unitBoxMesh = UploadMeshBuffer(dev, bb.verts, bb.indices);
    }

    // 5. Dynamic Knockable Street Props
    auto spawnDynProp = [&](const eng::Vec3& pos, const eng::Vec3& half, float massKg, float yaw, eng::ProcMatId mat, const eng::Vec4& tint) {
        JPH::BodyID bid = physics.CreateDynamicBox({pos.x, half.y + 0.02f + pos.y, pos.z}, half, massKg, yaw);
        if (!bid.IsInvalid()) {
            m_dynamicProps.push_back({bid, half, mat, tint, false});
        }
    };

    for (int k = 0; k < 8; ++k) {
        spawnDynProp({-6.4f, 0.0f, 48.0f + k * 4.5f}, {0.65f, 0.45f, 0.22f}, 45.0f, 0.0f,
                     eng::ProcMatId::BridgeSteel, {1.0f, 0.55f, 0.12f, 1.0f});
        spawnDynProp({6.4f, 0.0f, 118.0f + k * 2.2f}, {0.25f, 0.42f, 0.25f}, 18.0f, 0.0f,
                     eng::ProcMatId::BridgeSteel, {1.0f, 0.42f, 0.05f, 1.0f});
    }
    for (int k = 0; k < 14; ++k) {
        float x = -18.0f + (k % 7) * 5.8f;
        float z = (k < 7) ? 18.0f : -22.0f;
        spawnDynProp({x, 0.0f, z}, {0.42f, 0.42f, 0.42f}, 26.0f, 0.25f * k,
                     eng::ProcMatId::CommercialBrick, {0.92f, 0.76f, 0.50f, 1.0f});
    }
    for (int k = 0; k < 14; ++k) {
        float z = 345.0f + (k % 7) * 6.0f;
        float x = (k < 7) ? 7.2f : -7.2f;
        spawnDynProp({x, 0.0f, z}, {0.55f, 0.42f, 0.22f}, 35.0f, 0.0f,
                     eng::ProcMatId::BridgeSteel, {0.95f, 0.60f, 0.14f, 1.0f});
    }

    // 6. Ocean Water Grid [-1500 .. +1500]
    {
        constexpr int kGrid = 36;
        constexpr float kHalf = 1500.0f;
        std::vector<eng::PbrVertex> wVerts;
        std::vector<UINT> wIndices;
        wVerts.reserve((kGrid + 1) * (kGrid + 1));
        for (int z = 0; z <= kGrid; ++z) {
            float pz = -kHalf + (2.0f * kHalf * z) / kGrid;
            for (int x = 0; x <= kGrid; ++x) {
                float px = -kHalf + (2.0f * kHalf * x) / kGrid;
                eng::PbrVertex pv;
                pv.pos = {px, -0.58f, pz};
                pv.normal = {0.0f, 1.0f, 0.0f};
                pv.tangent = {1.0f, 0.0f, 0.0f, 1.0f};
                pv.uv = {static_cast<float>(x), static_cast<float>(z)};
                wVerts.push_back(pv);
            }
        }
        for (int z = 0; z < kGrid; ++z) {
            for (int x = 0; x < kGrid; ++x) {
                UINT r0 = z * (kGrid + 1) + x;
                UINT r1 = (z + 1) * (kGrid + 1) + x;
                wIndices.push_back(r0); wIndices.push_back(r1); wIndices.push_back(r0 + 1);
                wIndices.push_back(r0 + 1); wIndices.push_back(r1); wIndices.push_back(r1 + 1);
            }
        }
        m_waterMesh = UploadMeshBuffer(dev, wVerts, wIndices);
    }

    eng::Log::Info("WorldCity built: 4 living cities, mirrored glass towers, neon storefronts, beach & pier, %zu city chunks, %zu dynamic props",
                   m_chunks.size(), m_dynamicProps.size());
    return true;
}

void WorldCity::Shutdown(eng::PhysicsWorld& physics) {
    for (auto id : m_staticBodies) physics.DestroyBody(id);
    m_staticBodies.clear();
    for (const auto& dp : m_dynamicProps) physics.DestroyBody(dp.bodyId);
    m_dynamicProps.clear();

    for (auto& ch : m_chunks) {
        for (auto& b : ch.batches) b.mesh.Release();
    }
    m_chunks.clear();
    m_waterMesh.Release();
    m_unitBoxMesh.Release();
    m_staticProps.clear();
    m_minimapRects.clear();
}

void WorldCity::SubmitToRenderer(eng::Renderer& renderer, eng::PhysicsWorld& physics) const {
    const auto& tf = renderer.Textures();
    for (const auto& ch : m_chunks) {
        for (const auto& b : ch.batches) {
            eng::PbrMaterial mat = tf.MakeProceduralMaterial(b.matId);
            renderer.SubmitSubMesh(b.mesh, 0, b.mesh.indexCount, mat, eng::Mat4::Identity(), ch.center, ch.radius, true);
        }
    }

    for (const auto& sp : m_staticProps) {
        if (!sp.asset) continue;
        renderer.SubmitGltf(*sp.asset, sp.world, {1.0f, 1.0f, 1.0f}, sp.center, sp.radius, sp.castShadow);
    }

    for (const auto& dp : m_dynamicProps) {
        eng::Mat4 world = eng::Mat4::Scaling(dp.halfExtents.x * 2.0f, dp.halfExtents.y * 2.0f, dp.halfExtents.z * 2.0f)
                        * physics.GetBodyTransform(dp.bodyId);
        eng::PbrMaterial mat = tf.MakeProceduralMaterial(dp.matId);
        mat.baseColor = dp.tint;
        eng::Vec3 pos{world.m[3][0], world.m[3][1], world.m[3][2]};
        renderer.SubmitSubMesh(m_unitBoxMesh, 0, m_unitBoxMesh.indexCount, mat, world, pos, 2.0f, true);
    }

    renderer.SubmitWater(m_waterMesh, eng::Mat4::Identity());
}

} // namespace game